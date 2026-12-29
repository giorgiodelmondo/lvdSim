// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "wave/memory_model.hpp"

#include <lvdwave/memory.hpp>

#include <QWidget>

#include <functional>
#include <memory>
#include <optional>

class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;
class QTableView;
class QToolButton;
class QTreeWidget;

namespace lvd::gui {

/// The Memory window: the memories of the design (arrays of words, see lvd::wave::findMemories) in a list,
/// and the selected one as an address/data grid (MemoryModel), for a dock of the simulation window.
///
/// - Memories that are not in the waveform are listed too when the simulator is asked (setLiveMemories()):
///   the words on view are read from it whenever the simulation waits. There is no history of them. Finding
///   a value and saving read the memory piece by piece while the window stays usable.
/// - The grid shows a recorded memory at one time: the end of the recorded data ("Latest", updated while the
///   simulation runs, refresh()) or the active wave cursor (showCursorTime()), which makes it possible to go
///   back in time through everything recorded. Previous / next write move the wave cursor to the time of the
///   next write to this memory (timeSelected()) and switch to the cursor.
/// - The words written at the last write time at or before the shown time are marked.
/// - Words per line, the address radix and the data radix are set in the bar above the grid; `add mem`
/// options
///   set them too (applyRequest()).
/// - "Go to" selects the word at an address (typed in the address radix, or with a 0x, 16#..#, x"..", 0b
///   prefix); "Find" searches the words for a value in the data radix (the rules of the wave window's Find
///   Value), from the selected word, wrapping at the end.
/// - "Save..." writes the memory at the shown time as a $readmemh file ($readmemb when the name ends in .bin
/// or
///   .memb).
/// - The context menu of the grid adds the selected words to the wave window (addToWave()) or copies them.
///
/// Object names, for tests: memoryList, memoryTable, wordsBox, addressRadixBox, dataRadixBox, timeBox,
/// prevWrite, nextWrite, gotoEdit, findEdit, findPrev, findNext, saveMemory, memoryStatus, memoryHint.
class MemoryWindow : public QWidget {
    Q_OBJECT
public:
    enum class TimeSource { Latest, Cursor };

    /// What is known of the memories that the simulator has.
    enum class LiveState {
        None,    ///< no simulation, or one that cannot tell
        Waiting, ///< they are asked for at the next pause
        Listed,
    };

    explicit MemoryWindow(QWidget* parent = nullptr);
    ~MemoryWindow() override;

    MemoryModel* model() const noexcept { return model_; }
    QTableView* table() const noexcept { return table_; }
    QTreeWidget* memoryList() const noexcept { return list_; }

    /// Lists the memories of the store (nullptr: none).
    void setStore(std::shared_ptr<const lvd::wave::WaveStore> store);
    /// How words of memories that are not recorded are read.
    void setLiveReader(LiveMemoryReader reader) { reader_ = std::move(reader); }
    LiveState liveState() const noexcept { return liveState_; }
    /// A simulation started (Waiting) or ended (None): the live memories go.
    void clearLiveMemories(LiveState state);
    /// The memories the simulator has; those of the waveform keep their place in the list.
    void setLiveMemories(const QVector<LiveMemory>& memories);
    /// The simulation waits again after it went on: what is on view is read again.
    void liveValuesOutdated();
    /// A find or a save of a live memory is still going on.
    bool scanning() const noexcept { return scan_ != nullptr; }
    /// Someone wants to see a memory (applyRequest()) and the list is not there yet.
    bool requestWaiting() const noexcept { return request_.has_value(); }
    /// The store gained data (live run): the grid is updated.
    void refresh();
    /// Dotted paths of the memories listed.
    QStringList memoryPaths() const;
    /// Shows a memory by path (dotted, or `/top/mem` as `add mem` writes it). False if there is no such
    /// memory.
    bool showMemory(const QString& path);
    QString currentMemory() const;
    /// `add mem` with its options: every path is checked, the last one found is shown with the options
    /// applied. Returns false (and the message in *error) if a path is not a memory. While the memories of
    /// the simulator are not known yet, the request waits for them; requestFailed() tells when it fails then.
    bool applyRequest(const lvd::wave::AddMemRequest& request, QString* error = nullptr);

    void setTimeSource(TimeSource source);
    TimeSource timeSource() const noexcept { return source_; }
    /// The active wave cursor moved (timescale units); used when the time source is Cursor.
    void showCursorTime(std::optional<double> t);
    /// The time the grid shows.
    lvd::wave::Time shownTime() const;

    void setWordsPerLine(int n);
    void setAddressRadix(lvd::wave::Radix r);
    void setDataRadix(lvd::wave::Radix r);

    /// Selects and shows the word at an address. False (and a status message) if the text is no address of
    /// the memory.
    bool goToAddress(const QString& text);
    /// Finds the next (dir > 0) or previous word with this value, from the selected word, wrapping. False if
    /// there is none or the value is not valid (see statusText()). True for a live memory when the search
    /// starts: the status line tells how it goes and ends.
    bool findValue(const QString& text, int dir);
    /// Moves to the next / previous write time of the memory: switches to the cursor and emits
    /// timeSelected().
    bool stepWrite(int dir);
    /// Words currently selected, ascending.
    std::vector<std::size_t> selectedWords() const;

    QString memoryFileText(lvd::wave::Radix radix) const;
    /// A live memory is written piece by piece: true when that begins, see scanning() and statusText().
    bool saveMemoryFile(const QString& path, QString* error = nullptr);
    /// Asks for a file name (replaceable for tests), then saveMemoryFile().
    bool saveDialog();
    using FilePrompt = std::function<QString()>;
    void setFilePrompt(FilePrompt prompt) { filePrompt_ = std::move(prompt); }

    /// The status line under the grid: memory, time, last write, or the result of the last go to / find.
    QString statusText() const;

signals:
    /// Move the wave cursor to this time (timescale units).
    void timeSelected(double time);
    /// Another memory is shown, chosen by the user or by a new waveform.
    void memorySelected();
    /// `add wave` paths of words to add to the wave window ("/top/mem[3]").
    void addToWave(const QStringList& paths);
    /// An `add mem` that waited for the list of memories names none.
    void requestFailed(const QString& error);

private:
    /// A line of the list: a recorded memory (an index into memories_) or a live one (into live_).
    struct Row {
        bool live = false;
        std::size_t index = 0;
    };
    /// Reading a live memory from one end to the other.
    struct Scan;

    void fillList(const QString& select);
    int rowOf(const QString& path) const;
    void updateHint();
    void readWords(std::size_t first, std::size_t count);
    void startScan(std::unique_ptr<Scan> scan);
    void scanNext();
    void endScan(const QString& message);
    QString nowText() const;
    void showWord(std::size_t word);
    void fitColumns();
    void selectMemoryRow(int row);
    void applyTime();
    void updateStatus(const QString& message = {});
    void showContextMenu(const QPoint& pos);

    std::shared_ptr<const lvd::wave::WaveStore> store_;
    std::vector<lvd::wave::MemoryInfo> memories_;
    QVector<LiveMemory> live_;
    std::vector<Row> rows_;
    LiveState liveState_ = LiveState::None;
    LiveMemoryReader reader_;
    std::optional<lvd::wave::AddMemRequest> request_;
    std::unique_ptr<Scan> scan_;
    int scanSerial_ = 0;
    MemoryModel* model_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QTableView* table_ = nullptr;
    QSpinBox* words_ = nullptr;
    QComboBox* addressRadix_ = nullptr;
    QComboBox* dataRadix_ = nullptr;
    QComboBox* time_ = nullptr;
    QToolButton* prevWrite_ = nullptr;
    QToolButton* nextWrite_ = nullptr;
    QLineEdit* goto_ = nullptr;
    QLineEdit* find_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* hint_ = nullptr;
    TimeSource source_ = TimeSource::Latest;
    std::optional<double> cursor_;
    QString message_;
    FilePrompt filePrompt_;
};

} // namespace lvd::gui
