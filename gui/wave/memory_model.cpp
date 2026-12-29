// SPDX-License-Identifier: GPL-3.0-or-later
#include "wave/memory_model.hpp"

#include "wave/view_state.hpp"

#include <QBrush>
#include <QColor>
#include <QFontDatabase>
#include <QTimer>

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace lvd::gui {

using namespace lvd::wave;

MemoryModel::MemoryModel(QObject* parent)
    : QAbstractTableModel(parent) {}

void MemoryModel::setStore(std::shared_ptr<const WaveStore> store) {
    beginResetModel();
    image_.reset();
    live_.reset();
    blocks_.clear();
    wanted_.clear();
    store_ = std::move(store);
    highlightTime_.reset();
    highlighted_.clear();
    endResetModel();
}

void MemoryModel::setMemory(std::optional<MemoryInfo> info) {
    beginResetModel();
    image_.reset();
    live_.reset();
    blocks_.clear();
    wanted_.clear();
    if (info && store_)
        image_ = std::make_unique<MemoryImage>(*store_, std::move(*info));
    updateHighlight();
    endResetModel();
}

void MemoryModel::setLiveMemory(const LiveMemory& memory) {
    beginResetModel();
    image_.reset();
    live_ = memory;
    blocks_.clear();
    wanted_.clear();
    updateHighlight();
    endResetModel();
}

QString MemoryModel::memoryPath() const {
    return live_ ? live_->path : image_ ? QString::fromStdString(image_->info().path) : QString();
}

std::size_t MemoryModel::depth() const noexcept {
    return live_ ? live_->depth() : image_ ? image_->depth() : 0;
}

std::int64_t MemoryModel::low() const noexcept {
    return live_ ? live_->low() : image_ ? image_->info().low : 0;
}

std::uint32_t MemoryModel::wordWidth() const noexcept {
    return live_ ? live_->width : image_ ? image_->info().width : 1;
}

const MemoryModel::Block* MemoryModel::liveBlock(std::size_t word) const {
    const std::size_t number = word / kBlockWords;
    Block& b = blocks_[number];
    b.used = true;
    if (!b.fresh && !b.asked && wanted_.insert(number).second && wanted_.size() == 1)
        QTimer::singleShot(0, this, [self = const_cast<MemoryModel*>(this)] { self->askForWords(); });
    return &b;
}

void MemoryModel::askForWords() {
    const std::set<std::size_t> wanted = std::exchange(wanted_, {});
    if (!live_)
        return;
    for (auto it = wanted.begin(); it != wanted.end();) {
        const std::size_t first = *it;
        std::size_t end = first;
        while (it != wanted.end() && *it == end) {
            blocks_[end].asked = true;
            ++end;
            ++it;
        }
        emit wordsWanted(first * kBlockWords, std::min(depth(), end * kBlockWords) - first * kBlockWords);
    }
}

void MemoryModel::setLiveWords(std::size_t first, const std::vector<std::string>& words) {
    if (!live_ || first % kBlockWords != 0 || words.empty())
        return;
    for (std::size_t at = 0; at < words.size(); at += kBlockWords) {
        Block& b = blocks_[(first + at) / kBlockWords];
        const std::vector<std::string> now(
            words.begin() + static_cast<std::ptrdiff_t>(at),
            words.begin() + static_cast<std::ptrdiff_t>(std::min(words.size(), at + kBlockWords)));
        if (b.words.size() == now.size())
            for (std::size_t i = 0; i < now.size(); ++i)
                if (b.words[i] != now[i])
                    highlighted_.push_back(first + at + i);
        b.words = now;
        b.fresh = true;
        b.asked = false;
    }
    std::sort(highlighted_.begin(), highlighted_.end());
    highlighted_.erase(std::unique(highlighted_.begin(), highlighted_.end()), highlighted_.end());
    allChanged();
}

void MemoryModel::liveOutdated() {
    if (!live_)
        return;
    // What was read stays for comparing; after a long way through a large memory only what is still in use.
    constexpr std::size_t kKeep = 64;
    const bool many = blocks_.size() > kKeep;
    std::erase_if(blocks_,
                  [many](const auto& b) { return b.second.words.empty() || (many && !b.second.used); });
    for (auto& [number, b] : blocks_)
        b.fresh = b.asked = b.used = false;
    highlighted_.clear();
    allChanged();
}

std::optional<std::string> MemoryModel::liveBits(std::size_t word) const {
    if (!live_ || word >= depth())
        return std::nullopt;
    const Block* b = liveBlock(word);
    if (b->words.size() <= word % kBlockWords)
        return std::nullopt;
    return b->words[word % kBlockWords];
}

void MemoryModel::refresh() {
    if (!image_)
        return;
    image_->update();
    updateHighlight();
    allChanged();
}

void MemoryModel::setTime(Time t) {
    if (t == time_)
        return;
    time_ = t;
    if (live_)
        return; // its words and marks come with setLiveWords()
    updateHighlight();
    allChanged();
}

void MemoryModel::setWordsPerLine(int n) {
    n = std::clamp(n, 1, 256);
    if (n == wordsPerLine_)
        return;
    beginResetModel();
    wordsPerLine_ = n;
    endResetModel();
}

void MemoryModel::setAddressRadix(Radix r) {
    if (r == addressRadix_)
        return;
    addressRadix_ = r;
    emit headerDataChanged(Qt::Vertical, 0, std::max(0, rowCount() - 1));
    emit headerDataChanged(Qt::Horizontal, 0, std::max(0, columnCount() - 1));
}

void MemoryModel::setDataRadix(Radix r) {
    if (r == dataRadix_)
        return;
    dataRadix_ = r;
    allChanged();
}

void MemoryModel::updateHighlight() {
    highlighted_.clear();
    highlightTime_.reset();
    if (!image_)
        return;
    highlightTime_ = image_->lastWriteTime(time_);
    if (highlightTime_) {
        highlighted_ = image_->wordsWrittenAt(*highlightTime_);
        // Not those that were not recorded for a time since then: what they hold may be of a later write
        std::erase_if(highlighted_, [this](std::size_t w) { return !image_->lastWrite(w, time_); });
    }
}

void MemoryModel::allChanged() {
    if (rowCount() > 0)
        emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
}

int MemoryModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid() || !hasMemory())
        return 0;
    return static_cast<int>((depth() + static_cast<std::size_t>(wordsPerLine_) - 1) /
                            static_cast<std::size_t>(wordsPerLine_));
}

int MemoryModel::columnCount(const QModelIndex& parent) const {
    if (parent.isValid() || !hasMemory())
        return 0;
    return static_cast<int>(std::min<std::size_t>(static_cast<std::size_t>(wordsPerLine_), depth()));
}

int MemoryModel::wordAt(const QModelIndex& index) const {
    if (!index.isValid() || !hasMemory())
        return -1;
    const std::size_t w = static_cast<std::size_t>(index.row()) * static_cast<std::size_t>(wordsPerLine_) +
                          static_cast<std::size_t>(index.column());
    return w < depth() ? static_cast<int>(w) : -1;
}

QModelIndex MemoryModel::indexOfWord(std::size_t word) const {
    if (!hasMemory() || word >= depth())
        return {};
    const auto per = static_cast<std::size_t>(wordsPerLine_);
    return index(static_cast<int>(word / per), static_cast<int>(word % per));
}

QString MemoryModel::addressText(std::size_t word) const {
    if (!hasMemory())
        return {};
    const std::int64_t widest = std::max(std::abs(low()), std::abs(high()));
    const int digits = static_cast<int>(formatAddress(widest, addressRadix_).size());
    return QString::fromStdString(
        formatAddress(low() + static_cast<std::int64_t>(word), addressRadix_, digits));
}

QString MemoryModel::valueText(std::size_t word) const {
    if (live_) {
        if (word >= depth())
            return {};
        const std::optional<std::string> bits = liveBits(word);
        if (!bits) // as wide as a value, so that the columns do not jump
            return QString(
                static_cast<qsizetype>(formatBits(std::string(live_->width, '0'), dataRadix_).size()),
                QLatin1Char('.'));
        return bits->empty() ? QStringLiteral("-") : QString::fromStdString(formatBits(*bits, dataRadix_));
    }
    if (!image_ || word >= image_->depth())
        return {};
    if (image_->wordSignal(word) == nullptr)
        return QString();
    return QString::fromStdString(image_->format(word, time_, dataRadix_));
}

QVariant MemoryModel::liveData(std::size_t word, int role) const {
    const bool changed = std::binary_search(highlighted_.begin(), highlighted_.end(), word);
    switch (role) {
    case Qt::DisplayRole:
        return valueText(word);
    case Qt::TextAlignmentRole:
        return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
    case Qt::FontRole:
        return QFontDatabase::systemFont(QFontDatabase::FixedFont);
    case Qt::BackgroundRole:
        return changed ? QVariant(QBrush(QColor(255, 214, 102))) : QVariant();
    case Qt::ForegroundRole:
        return changed ? QVariant(QBrush(QColor(20, 20, 20))) : QVariant();
    case kWordRole:
        return static_cast<int>(word);
    case kWrittenRole:
        return changed;
    case Qt::ToolTipRole:
        return QStringLiteral("%1(%2) = %3")
                   .arg(live_->shellPath)
                   .arg(low() + static_cast<std::int64_t>(word))
                   .arg(valueText(word)) +
               (changed ? tr("\nchanged since the pause before") : QString());
    default:
        return {};
    }
}

QVariant MemoryModel::data(const QModelIndex& index, int role) const {
    const int w = wordAt(index);
    if (w < 0)
        return role == kWordRole ? QVariant(-1) : QVariant();
    const auto word = static_cast<std::size_t>(w);
    if (live_)
        return liveData(word, role);
    const bool written = std::binary_search(highlighted_.begin(), highlighted_.end(), word);
    switch (role) {
    case Qt::DisplayRole:
        return valueText(word);
    case Qt::TextAlignmentRole:
        return QVariant::fromValue(Qt::AlignRight | Qt::AlignVCenter);
    case Qt::FontRole:
        return QFontDatabase::systemFont(QFontDatabase::FixedFont);
    case Qt::BackgroundRole:
        return written ? QVariant(QBrush(QColor(255, 214, 102))) : QVariant();
    case Qt::ForegroundRole:
        // written now: dark on the marker colour; never written up to time(): grey (still the initial value)
        if (written)
            return QBrush(QColor(20, 20, 20));
        return image_->writeCount(word, time_) == 0 ? QVariant(QBrush(QColor(128, 128, 128))) : QVariant();
    case kWordRole:
        return w;
    case kWrittenRole:
        return written;
    case Qt::ToolTipRole: {
        const MemoryInfo& m = image_->info();
        const int exp = store_ ? store_->timescaleExponent() : -15;
        QString tip = QStringLiteral("%1[%2] = %3")
                          .arg(QString::fromStdString(m.path))
                          .arg(m.low + static_cast<std::int64_t>(word))
                          .arg(valueText(word));
        if (image_->wordSignal(word) != nullptr && !image_->recordedAt(word, time_))
            return tip + tr("\nnot recorded at %1")
                             .arg(QString::fromStdString(formatTime(static_cast<double>(time_), exp)));
        const std::size_t n = image_->writeCount(word, time_);
        if (const auto lw = image_->lastWrite(word, time_))
            tip += tr("\nlast written at %1 (%2 write(s) up to %3)")
                       .arg(QString::fromStdString(formatTime(static_cast<double>(*lw), exp)))
                       .arg(n)
                       .arg(QString::fromStdString(formatTime(static_cast<double>(time_), exp)));
        else if (n != 0)
            tip += tr("\nnot recorded all the time since its last recorded write");
        else
            tip += tr("\nnot written up to %1 (initial value)")
                       .arg(QString::fromStdString(formatTime(static_cast<double>(time_), exp)));
        return tip;
    }
    default:
        return {};
    }
}

QVariant MemoryModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (!hasMemory())
        return {};
    if (role == Qt::FontRole)
        return QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (role != Qt::DisplayRole)
        return QAbstractTableModel::headerData(section, orientation, role);
    if (orientation == Qt::Vertical)
        return addressText(static_cast<std::size_t>(section) * static_cast<std::size_t>(wordsPerLine_));
    const Radix r = addressRadix_ == Radix::Signed ? Radix::Unsigned : addressRadix_;
    return QStringLiteral("+") + QString::fromStdString(formatAddress(section, r));
}

} // namespace lvd::gui
