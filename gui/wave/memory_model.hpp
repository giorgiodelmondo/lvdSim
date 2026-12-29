// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "wave/live_memory.hpp"

#include <lvdwave/memory.hpp>
#include <lvdwave/store.hpp>

#include <QAbstractTableModel>

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace lvd::gui {

/// One memory as an address/data grid: a line per wordsPerLine() words, the address of the line's first word
/// in the vertical header, the word offsets in the horizontal header. Values come from a
/// lvd::wave::MemoryImage at time(); only the cells Qt asks for are formatted (a screen is a few thousand
/// O(log n) lookups).
///
/// The words written at the latest write time at or before time() are marked (kWrittenRole, a background
/// colour): at a write time they are the words that changed there, between writes the last ones written.
///
/// A LiveMemory is not in the waveform. Its words come from the simulator: a cell that is asked for and not
/// known yet shows dots, and wordsWanted() asks for it and those around it. liveOutdated() says that the
/// simulation went on: the words on view are asked for again, and those that differ are marked.
class MemoryModel : public QAbstractTableModel {
    Q_OBJECT
public:
    static constexpr int kWordRole = Qt::UserRole;        ///< word number (int), -1 past the end
    static constexpr int kWrittenRole = Qt::UserRole + 1; ///< bool: written at highlightTime()

    explicit MemoryModel(QObject* parent = nullptr);

    /// The store the memories are read from; clears the memory shown.
    void setStore(std::shared_ptr<const lvd::wave::WaveStore> store);
    const lvd::wave::WaveStore* store() const noexcept { return store_.get(); }
    /// Shows a memory; nullopt shows none.
    void setMemory(std::optional<lvd::wave::MemoryInfo> info);
    /// The recorded memory shown; nullptr when there is none or a live one is shown.
    const lvd::wave::MemoryImage* image() const noexcept { return image_.get(); }

    void setLiveMemory(const LiveMemory& memory);
    const LiveMemory* liveMemory() const noexcept { return live_ ? &*live_ : nullptr; }
    /// Words of the live memory from word number `first` on, as bits (empty: cannot be read).
    void setLiveWords(std::size_t first, const std::vector<std::string>& words);
    void liveOutdated();
    /// The bits of a word of the live memory; nothing when they are not known yet.
    std::optional<std::string> liveBits(std::size_t word) const;

    // ---- of the memory shown, recorded or live ----
    bool hasMemory() const noexcept { return image_ != nullptr || live_.has_value(); }
    QString memoryPath() const;
    std::size_t depth() const noexcept;
    std::int64_t low() const noexcept;
    std::int64_t high() const noexcept { return low() + static_cast<std::int64_t>(depth()) - 1; }
    std::uint32_t wordWidth() const noexcept;

    /// Reads what the store gained (live runs) and redraws.
    void refresh();

    void setTime(lvd::wave::Time t);
    lvd::wave::Time time() const noexcept { return time_; }
    void setWordsPerLine(int n);
    int wordsPerLine() const noexcept { return wordsPerLine_; }
    void setAddressRadix(lvd::wave::Radix r);
    lvd::wave::Radix addressRadix() const noexcept { return addressRadix_; }
    void setDataRadix(lvd::wave::Radix r);
    lvd::wave::Radix dataRadix() const noexcept { return dataRadix_; }

    /// The time whose writes are marked, and those words (ascending).
    std::optional<lvd::wave::Time> highlightTime() const noexcept { return highlightTime_; }
    const std::vector<std::size_t>& highlightedWords() const noexcept { return highlighted_; }

    int wordAt(const QModelIndex& index) const;
    QModelIndex indexOfWord(std::size_t word) const;
    /// Address of a word (low + word) as the headers write it.
    QString addressText(std::size_t word) const;
    /// Value text of a word at time(), "-" before its first value.
    QString valueText(std::size_t word) const;

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

signals:
    /// Live words are needed for the cells on view. Sent later than the look at the cell, once for all.
    void wordsWanted(std::size_t first, std::size_t count);

private:
    struct Block {
        std::vector<std::string> words;
        bool fresh = false; ///< read since the last liveOutdated()
        bool asked = false;
        bool used = false; ///< looked at since the last liveOutdated()
    };
    static constexpr std::size_t kBlockWords = 256;

    const Block* liveBlock(std::size_t word) const;
    void askForWords();
    QVariant liveData(std::size_t word, int role) const;
    void updateHighlight();
    void allChanged();

    std::shared_ptr<const lvd::wave::WaveStore> store_;
    std::unique_ptr<lvd::wave::MemoryImage> image_;
    lvd::wave::Time time_ = 0;
    int wordsPerLine_ = 8;
    lvd::wave::Radix addressRadix_ = lvd::wave::Radix::Hex;
    lvd::wave::Radix dataRadix_ = lvd::wave::Radix::Hex;
    std::optional<lvd::wave::Time> highlightTime_;
    std::vector<std::size_t> highlighted_;
    std::optional<LiveMemory> live_;
    mutable std::map<std::size_t, Block> blocks_; ///< words / kBlockWords -> what is known of them
    mutable std::set<std::size_t> wanted_;        ///< blocks to ask for
};

} // namespace lvd::gui
