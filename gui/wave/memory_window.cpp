// SPDX-License-Identifier: GPL-3.0-or-later
#include "wave/memory_window.hpp"

#include "wave/icons.hpp"
#include "wave/view_state.hpp"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableView>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace lvd::gui {

using namespace lvd::wave;

namespace {

void fillRadixBox(QComboBox* box, std::initializer_list<std::pair<const char*, Radix>> items) {
    for (const auto& [text, r] : items)
        box->addItem(QObject::tr(text), static_cast<int>(r));
}

void selectRadix(QComboBox* box, Radix r) {
    const int i = box->findData(static_cast<int>(r));
    if (i >= 0)
        box->setCurrentIndex(i);
}

QString rangeText(std::int64_t left, std::int64_t right) {
    return left <= right ? QStringLiteral("%1 to %2").arg(left).arg(right)
                         : QStringLiteral("%1 downto %2").arg(left).arg(right);
}

/// A path for comparing: "/ram/m(0)", "ram.m[0]" and "RAM/m(0)" are the same.
QString comparable(QString path) {
    path = path.trimmed();
    while (path.startsWith(QLatin1Char('/')))
        path.remove(0, 1);
    return path.replace(QLatin1Char('/'), QLatin1Char('.'))
        .replace(QLatin1Char('('), QLatin1Char('['))
        .replace(QLatin1Char(')'), QLatin1Char(']'));
}

} // namespace

struct MemoryWindow::Scan {
    LiveMemory memory;
    std::size_t done = 0; ///< words looked at
    // find
    std::optional<ValuePattern> pattern;
    QString text;
    int dir = 1;
    std::size_t start = 0;           ///< the word looked at first
    std::optional<std::size_t> from; ///< the word that was selected
    // save
    std::unique_ptr<QSaveFile> file;
    Radix radix = Radix::Hex;
    std::size_t perLine = 16;

    static constexpr std::size_t kWords = 4096;
    /// The next words to read, of those after `done` in the direction of the search, up to an end.
    std::pair<std::size_t, std::size_t> next() const {
        const std::size_t n = memory.depth();
        if (dir > 0) {
            const std::size_t first = (start + done) % n;
            return {first, std::min({kWords, n - first, n - done})};
        }
        const std::size_t last = (start + n - done) % n;
        const std::size_t count = std::min({kWords, last + 1, n - done});
        return {last + 1 - count, count};
    }
};

MemoryWindow::~MemoryWindow() = default;

MemoryWindow::MemoryWindow(QWidget* parent)
    : QWidget(parent) {
    setObjectName("memoryWindow");
    model_ = new MemoryModel(this);
    connect(model_, &MemoryModel::wordsWanted, this, &MemoryWindow::readWords);

    list_ = new QTreeWidget(this);
    list_->setObjectName("memoryList");
    list_->setColumnCount(3);
    list_->setHeaderLabels({tr("Memory"), tr("Range"), tr("Width")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    connect(list_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem* item) { selectMemoryRow(item ? list_->indexOfTopLevelItem(item) : -1); });

    hint_ = new QLabel(this);
    hint_->setObjectName("memoryHint");
    hint_->setWordWrap(true);

    words_ = new QSpinBox(this);
    words_->setObjectName("wordsBox");
    words_->setRange(1, 256);
    words_->setValue(model_->wordsPerLine());
    words_->setToolTip(tr("Words per line"));
    connect(words_, &QSpinBox::valueChanged, this, [this](int n) { setWordsPerLine(n); });

    addressRadix_ = new QComboBox(this);
    addressRadix_->setObjectName("addressRadixBox");
    fillRadixBox(addressRadix_, {{"hex", Radix::Hex},
                                 {"decimal", Radix::Unsigned},
                                 {"octal", Radix::Octal},
                                 {"binary", Radix::Binary}});
    addressRadix_->setToolTip(tr("Address radix"));
    connect(addressRadix_, &QComboBox::currentIndexChanged, this,
            [this] { setAddressRadix(static_cast<Radix>(addressRadix_->currentData().toInt())); });

    dataRadix_ = new QComboBox(this);
    dataRadix_->setObjectName("dataRadixBox");
    fillRadixBox(dataRadix_, {{"hex", Radix::Hex},
                              {"binary", Radix::Binary},
                              {"octal", Radix::Octal},
                              {"unsigned", Radix::Unsigned},
                              {"signed", Radix::Signed},
                              {"ascii", Radix::Ascii}});
    dataRadix_->setToolTip(tr("Data radix"));
    connect(dataRadix_, &QComboBox::currentIndexChanged, this,
            [this] { setDataRadix(static_cast<Radix>(dataRadix_->currentData().toInt())); });

    time_ = new QComboBox(this);
    time_->setObjectName("timeBox");
    time_->addItem(tr("latest"), static_cast<int>(TimeSource::Latest));
    time_->addItem(tr("at wave cursor"), static_cast<int>(TimeSource::Cursor));
    time_->setToolTip(
        tr("Show the memory at the end of the recorded data (updated while the simulation runs) "
           "or at the active wave cursor"));
    connect(time_, &QComboBox::currentIndexChanged, this,
            [this] { setTimeSource(static_cast<TimeSource>(time_->currentData().toInt())); });

    prevWrite_ = new QToolButton(this);
    prevWrite_->setObjectName("prevWrite");
    prevWrite_->setIcon(makeIcon(Icon::PrevEdge));
    prevWrite_->setToolTip(tr("Previous write to this memory (moves the wave cursor)"));
    connect(prevWrite_, &QToolButton::clicked, this, [this] { stepWrite(-1); });
    nextWrite_ = new QToolButton(this);
    nextWrite_->setObjectName("nextWrite");
    nextWrite_->setIcon(makeIcon(Icon::NextEdge));
    nextWrite_->setToolTip(tr("Next write to this memory (moves the wave cursor)"));
    connect(nextWrite_, &QToolButton::clicked, this, [this] { stepWrite(1); });

    goto_ = new QLineEdit(this);
    goto_->setObjectName("gotoEdit");
    goto_->setPlaceholderText(tr("Go to address"));
    goto_->setClearButtonEnabled(true);
    goto_->setToolTip(
        tr("An address in the address radix, or with a prefix: 0x1F, 16#1F#, x\"1F\", 0b101, 42 "
           "in decimal radix"));
    connect(goto_, &QLineEdit::returnPressed, this, [this] { goToAddress(goto_->text()); });

    find_ = new QLineEdit(this);
    find_->setObjectName("findEdit");
    find_->setPlaceholderText(tr("Find value"));
    find_->setClearButtonEnabled(true);
    find_->setToolTip(tr("A value in the data radix; ? or - match any digit"));
    connect(find_, &QLineEdit::returnPressed, this, [this] { findValue(find_->text(), 1); });
    auto* findPrev = new QToolButton(this);
    findPrev->setObjectName("findPrev");
    findPrev->setArrowType(Qt::UpArrow);
    findPrev->setToolTip(tr("Find the previous word with this value"));
    connect(findPrev, &QToolButton::clicked, this, [this] { findValue(find_->text(), -1); });
    auto* findNext = new QToolButton(this);
    findNext->setObjectName("findNext");
    findNext->setArrowType(Qt::DownArrow);
    findNext->setToolTip(tr("Find the next word with this value"));
    connect(findNext, &QToolButton::clicked, this, [this] { findValue(find_->text(), 1); });

    auto* save = new QToolButton(this);
    save->setObjectName("saveMemory");
    save->setText(tr("Save..."));
    save->setToolTip(tr("Write the memory as shown to a $readmemh file ($readmemb for .bin or .memb)"));
    connect(save, &QToolButton::clicked, this, [this] { saveDialog(); });

    table_ = new QTableView(this);
    table_->setObjectName("memoryTable");
    table_->setModel(model_);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setSelectionBehavior(QAbstractItemView::SelectItems);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    table_->verticalHeader()->setDefaultSectionSize(table_->fontMetrics().height() + 4);
    table_->verticalHeader()->setDefaultAlignment(Qt::AlignRight | Qt::AlignVCenter);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_, &QTableView::customContextMenuRequested, this, &MemoryWindow::showContextMenu);

    status_ = new QLabel(this);
    status_->setObjectName("memoryStatus");
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    auto* bar1 = new QHBoxLayout;
    bar1->setContentsMargins(4, 2, 4, 0);
    bar1->addWidget(new QLabel(tr("Words/line"), this));
    bar1->addWidget(words_);
    bar1->addWidget(new QLabel(tr("Address"), this));
    bar1->addWidget(addressRadix_);
    bar1->addWidget(new QLabel(tr("Data"), this));
    bar1->addWidget(dataRadix_);
    bar1->addStretch(1);
    auto* bar2 = new QHBoxLayout;
    bar2->setContentsMargins(4, 0, 4, 2);
    bar2->addWidget(time_);
    bar2->addWidget(prevWrite_);
    bar2->addWidget(nextWrite_);
    bar2->addWidget(goto_, 1);
    bar2->addWidget(find_, 1);
    bar2->addWidget(findPrev);
    bar2->addWidget(findNext);
    bar2->addWidget(save);

    auto* gridPart = new QWidget(this);
    auto* gl = new QVBoxLayout(gridPart);
    gl->setContentsMargins(0, 0, 0, 0);
    gl->setSpacing(2);
    gl->addLayout(bar1);
    gl->addLayout(bar2);
    gl->addWidget(table_, 1);
    gl->addWidget(status_);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    layout->addWidget(hint_);
    layout->addWidget(list_); // as high as its lines (setStore), up to six
    layout->addWidget(gridPart, 1);
    setStore(nullptr);
}

void MemoryWindow::setStore(std::shared_ptr<const WaveStore> store) {
    endScan({});
    store_ = std::move(store);
    model_->setStore(store_);
    memories_ = store_ ? findMemories(*store_) : std::vector<MemoryInfo>{};
    fillList({});
}

void MemoryWindow::fillList(const QString& select) {
    rows_.clear();
    for (std::size_t i = 0; i < memories_.size(); ++i)
        rows_.push_back({false, i});
    // What the waveform has is not listed twice. It names the top level, the simulator does not.
    const auto recorded = [this](const LiveMemory& m) {
        const QString full = comparable(m.path), shell = comparable(m.shellPath);
        return std::any_of(memories_.begin(), memories_.end(), [&](const MemoryInfo& r) {
            const QString p = comparable(QString::fromStdString(r.path));
            return p.compare(full, Qt::CaseInsensitive) == 0 || p.compare(shell, Qt::CaseInsensitive) == 0;
        });
    };
    for (qsizetype i = 0; i < live_.size(); ++i)
        if (!recorded(live_[i]))
            rows_.push_back({true, static_cast<std::size_t>(i)});
    const auto pathOf = [this](const Row& r) {
        return r.live ? live_[static_cast<qsizetype>(r.index)].path
                      : QString::fromStdString(memories_[r.index].path);
    };
    std::stable_sort(rows_.begin(), rows_.end(),
                     [&](const Row& a, const Row& b) { return pathOf(a) < pathOf(b); });
    {
        const QSignalBlocker block(list_);
        list_->clear();
        for (const Row& r : rows_) {
            auto* item = new QTreeWidgetItem(list_);
            item->setText(0, pathOf(r));
            const LiveMemory* live = r.live ? &live_[static_cast<qsizetype>(r.index)] : nullptr;
            const MemoryInfo* m = r.live ? nullptr : &memories_[r.index];
            item->setText(1, live ? rangeText(live->left, live->right) : rangeText(m->left, m->right));
            item->setText(2, QString::number(live ? live->width : m->width));
            QString tip = tr("%1: %2 words of %3 bits")
                              .arg(item->text(0))
                              .arg(live ? live->depth() : m->depth())
                              .arg(item->text(2));
            if (live)
                tip += tr("\nnot in the waveform: the present contents are read from the simulator");
            item->setToolTip(0, tip);
        }
    }
    updateHint();
    // The list is as high as a few of its lines (it scrolls beyond six); the grid gets the rest.
    const int lines = std::clamp(static_cast<int>(rows_.size()), 1, 6);
    list_->setMaximumHeight(list_->header()->sizeHint().height() +
                            lines * (list_->fontMetrics().height() + 6) + 2 * list_->frameWidth() + 4);
    message_.clear();
    if (rows_.empty()) {
        selectMemoryRow(-1);
        return;
    }
    const int row = select.isEmpty() ? 0 : std::max(0, rowOf(select));
    list_->setCurrentItem(list_->topLevelItem(row)); // shows it
}

void MemoryWindow::updateHint() {
    hint_->setVisible(store_ != nullptr && rows_.empty());
    switch (liveState_) {
    case LiveState::Waiting:
        hint_->setText(tr("The memories of the design are listed at the next pause of the simulation."));
        break;
    case LiveState::Listed:
        hint_->setText(tr("This design has no memories (arrays of words)."));
        break;
    case LiveState::None:
        hint_->setText(tr("No memories in the waveform. Arrays of words are recorded when the simulation is "
                          "started with Simulation > Record memories turned on (vsim option -lvdarrays)."));
        break;
    }
}

void MemoryWindow::clearLiveMemories(LiveState state) {
    endScan({});
    request_.reset();
    liveState_ = state;
    const bool had = !live_.isEmpty();
    const QString shown = currentMemory();
    live_.clear();
    if (had)
        fillList(shown);
    else
        updateHint();
}

void MemoryWindow::setLiveMemories(const QVector<LiveMemory>& memories) {
    liveState_ = LiveState::Listed;
    live_ = memories;
    const bool keep = model_->image() != nullptr;
    const QString shown = currentMemory();
    if (!keep) {
        fillList(shown);
    } else {
        // The recorded memory on view stays as it is, with its selection.
        const QModelIndex cell = table_->currentIndex();
        const int word = model_->wordAt(cell);
        fillList(shown);
        if (word >= 0)
            table_->setCurrentIndex(model_->indexOfWord(static_cast<std::size_t>(word)));
    }
    if (const auto request = std::exchange(request_, std::nullopt)) {
        QString error;
        if (!applyRequest(*request, &error))
            emit requestFailed(error);
    }
}

void MemoryWindow::liveValuesOutdated() {
    if (model_->liveMemory() == nullptr)
        return;
    model_->liveOutdated();
    updateStatus(message_);
}

void MemoryWindow::readWords(std::size_t first, std::size_t count) {
    const LiveMemory* m = model_->liveMemory();
    if (m == nullptr || !reader_)
        return;
    // Without an answer the cells keep what they show until liveValuesOutdated().
    const QPointer<MemoryWindow> self(this);
    reader_(*m, first, count, [self, first, path = m->shellPath](const LiveWords& words) {
        if (!self || !words)
            return;
        const LiveMemory* now = self->model_->liveMemory();
        if (now == nullptr || now->shellPath != path)
            return; // another memory was chosen meanwhile
        self->model_->setLiveWords(first, *words);
        self->updateStatus(self->message_);
    });
}

void MemoryWindow::refresh() {
    if (!store_)
        return;
    applyTime();
    model_->refresh();
    updateStatus(message_);
}

QStringList MemoryWindow::memoryPaths() const {
    QStringList out;
    for (int i = 0; i < list_->topLevelItemCount(); ++i)
        out << list_->topLevelItem(i)->text(0);
    return out;
}

void MemoryWindow::selectMemoryRow(int row) {
    endScan({});
    message_.clear();
    if (row < 0 || row >= static_cast<int>(rows_.size()))
        model_->setMemory(std::nullopt);
    else if (const Row r = rows_[static_cast<std::size_t>(row)]; r.live)
        model_->setLiveMemory(live_[static_cast<qsizetype>(r.index)]);
    else
        model_->setMemory(memories_[r.index]);
    const bool live = model_->liveMemory() != nullptr;
    time_->setEnabled(!live);
    applyTime();
    fitColumns();
    updateStatus();
    emit memorySelected();
}

int MemoryWindow::rowOf(const QString& path) const {
    const QString p = comparable(path);
    // Verilog names can differ only in case: the one with this spelling first. A path may leave out the top
    // level, as the simulator does.
    for (const bool shell : {false, true})
        for (const Qt::CaseSensitivity cs : {Qt::CaseSensitive, Qt::CaseInsensitive})
            for (std::size_t i = 0; i < rows_.size(); ++i) {
                const Row& r = rows_[i];
                QString name = comparable(r.live ? live_[static_cast<qsizetype>(r.index)].path
                                                 : QString::fromStdString(memories_[r.index].path));
                if (shell)
                    name = r.live ? comparable(live_[static_cast<qsizetype>(r.index)].shellPath)
                                  : name.section(QLatin1Char('.'), 1);
                if (name.compare(p, cs) == 0)
                    return static_cast<int>(i);
            }
    return -1;
}

bool MemoryWindow::showMemory(const QString& path) {
    if (!store_)
        return false;
    const int row = rowOf(path);
    if (row < 0)
        return false;
    if (list_->currentItem() != list_->topLevelItem(row))
        list_->setCurrentItem(list_->topLevelItem(row));
    return true;
}

QString MemoryWindow::currentMemory() const {
    return model_->memoryPath();
}

bool MemoryWindow::applyRequest(const AddMemRequest& request, QString* error) {
    QString bad;
    QString found;
    for (const std::string& p : request.paths) {
        const QString q = QString::fromStdString(p);
        if (showMemory(q))
            found = q;
        else
            bad += (bad.isEmpty() ? QString() : QStringLiteral(", ")) + q;
    }
    if (!bad.isEmpty() && liveState_ == LiveState::Waiting) {
        request_ = request;
        return true;
    }
    if (!found.isEmpty()) {
        if (request.wordsPerLine)
            setWordsPerLine(static_cast<int>(*request.wordsPerLine));
        if (request.addressRadix)
            setAddressRadix(*request.addressRadix);
        if (request.dataRadix)
            setDataRadix(*request.dataRadix);
    }
    if (!bad.isEmpty() && error)
        *error = rows_.empty() && liveState_ == LiveState::None
                     ? tr("no memory %1 (the waveform has no memories; Simulation > Record memories or "
                          "-lvdarrays records them)")
                           .arg(bad)
                     : tr("no memory %1").arg(bad);
    return bad.isEmpty() && !request.paths.empty();
}

void MemoryWindow::setTimeSource(TimeSource source) {
    source_ = source;
    {
        const QSignalBlocker block(time_);
        time_->setCurrentIndex(time_->findData(static_cast<int>(source)));
    }
    applyTime();
    updateStatus();
}

void MemoryWindow::showCursorTime(std::optional<double> t) {
    cursor_ = t;
    if (source_ == TimeSource::Cursor) {
        applyTime();
        updateStatus();
    }
}

Time MemoryWindow::shownTime() const {
    const Time end = store_ ? store_->endTime() : 0;
    if (source_ == TimeSource::Cursor && cursor_ && *cursor_ >= 0.0)
        return std::min(end, static_cast<Time>(std::llround(*cursor_)));
    return end;
}

void MemoryWindow::applyTime() {
    model_->setTime(shownTime());
}

void MemoryWindow::fitColumns() {
    if (!model_->hasMemory())
        return;
    // From the form of a word, not from the words: Qt would look at every line of a table that is not on
    // view.
    const std::size_t bits = model_->wordWidth();
    std::size_t widest = 1;
    for (const std::string& word :
         {std::string(bits, '0'), std::string(bits, '1'), "1" + std::string(bits - 1, '0')})
        widest = std::max(widest, formatBits(word, model_->dataRadix()).size());
    const QString last =
        model_->headerData(std::max(0, model_->columnCount() - 1), Qt::Horizontal, Qt::DisplayRole)
            .toString();
    const QFontMetrics fm(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    const int digits =
        std::max(static_cast<int>(std::min<std::size_t>(widest, 4096)), static_cast<int>(last.size()));
    table_->horizontalHeader()->setDefaultSectionSize(digits * fm.horizontalAdvance(QLatin1Char('0')) +
                                                      fm.horizontalAdvance(QLatin1Char('0')) + 10);
}

void MemoryWindow::setWordsPerLine(int n) {
    const QModelIndex cur = table_->currentIndex();
    const int word = model_->wordAt(cur);
    model_->setWordsPerLine(n);
    {
        const QSignalBlocker block(words_);
        words_->setValue(model_->wordsPerLine());
    }
    fitColumns();
    if (word >= 0) {
        const QModelIndex idx = model_->indexOfWord(static_cast<std::size_t>(word));
        table_->setCurrentIndex(idx);
        table_->scrollTo(idx);
    }
}

void MemoryWindow::setAddressRadix(Radix r) {
    model_->setAddressRadix(r);
    const QSignalBlocker block(addressRadix_);
    selectRadix(addressRadix_, r == Radix::Signed ? Radix::Unsigned : r);
    fitColumns();
}

void MemoryWindow::setDataRadix(Radix r) {
    if (r == Radix::Default)
        r = Radix::Hex;
    model_->setDataRadix(r);
    {
        const QSignalBlocker block(dataRadix_);
        selectRadix(dataRadix_, r);
    }
    fitColumns();
}

void MemoryWindow::showWord(std::size_t word) {
    const QModelIndex idx = model_->indexOfWord(word);
    table_->setCurrentIndex(idx);
    table_->scrollTo(idx, QAbstractItemView::PositionAtCenter);
}

bool MemoryWindow::goToAddress(const QString& text) {
    if (!model_->hasMemory())
        return false;
    const auto a = parseAddress(text.toStdString(), model_->addressRadix());
    if (!a || *a < model_->low() || *a > model_->high()) {
        updateStatus(tr("%1 is not an address of %2 (%3 to %4)")
                         .arg(text, model_->memoryPath(),
                              QString::fromStdString(formatAddress(model_->low(), model_->addressRadix())),
                              QString::fromStdString(formatAddress(model_->high(), model_->addressRadix()))));
        return false;
    }
    showWord(static_cast<std::size_t>(*a - model_->low()));
    updateStatus();
    return true;
}

bool MemoryWindow::findValue(const QString& text, int dir) {
    if (!model_->hasMemory() || text.trimmed().isEmpty())
        return false;
    const auto pattern = ValuePattern::parse(text.trimmed().toStdString(), model_->dataRadix(),
                                             SignalKind::Logic, model_->wordWidth());
    if (!pattern.ok()) {
        updateStatus(tr("Find: %1").arg(QString::fromStdString(pattern.error())));
        return false;
    }
    const int cur = model_->wordAt(table_->currentIndex());
    if (const LiveMemory* live = model_->liveMemory()) {
        auto scan = std::make_unique<Scan>();
        scan->memory = *live;
        scan->pattern = pattern.value();
        scan->text = text.trimmed();
        scan->dir = dir < 0 ? -1 : 1;
        const std::size_t n = live->depth();
        if (cur >= 0)
            scan->from = static_cast<std::size_t>(cur);
        // After the selected word; that one comes last.
        scan->start =
            cur < 0 ? (dir < 0 ? n - 1 : 0) : (static_cast<std::size_t>(cur) + (dir < 0 ? n - 1 : 1)) % n;
        startScan(std::move(scan));
        return scanning();
    }
    const MemoryImage* img = model_->image();
    const std::optional<std::size_t> from =
        cur >= 0 ? std::optional<std::size_t>(static_cast<std::size_t>(cur)) : std::nullopt;
    const auto hit = img->findWord(pattern.value(), model_->time(), from,
                                   dir < 0 ? SearchDirection::Backward : SearchDirection::Forward, true);
    if (!hit) {
        updateStatus(tr("Find: no word is %1").arg(text.trimmed()));
        return false;
    }
    showWord(*hit);
    const bool wrapped = from && (dir < 0 ? *hit >= *from : *hit <= *from);
    updateStatus(tr("Found %1 at address %2%3")
                     .arg(text.trimmed(), model_->addressText(*hit), wrapped ? tr(" (wrapped)") : QString()));
    return true;
}

// ---- find and save in a memory that is read from the simulator -------------------------------------------

void MemoryWindow::startScan(std::unique_ptr<Scan> scan) {
    scan_ = std::move(scan);
    ++scanSerial_;
    scanNext();
}

void MemoryWindow::endScan(const QString& message) {
    ++scanSerial_;
    if (!scan_)
        return;
    scan_.reset(); // a file that is not complete goes with it
    updateStatus(message);
}

void MemoryWindow::scanNext() {
    const auto [first, count] = scan_->next();
    const QPointer<MemoryWindow> self(this);
    const auto got = [self, first, count, serial = scanSerial_](const LiveWords& words) {
        if (!self || serial != self->scanSerial_ || !self->scan_)
            return;
        MemoryWindow& w = *self;
        Scan& s = *w.scan_;
        if (!words || words->size() != count)
            return w.endScan(tr("Stopped: the simulator did not answer"));
        if (s.pattern) {
            for (std::size_t k = 0; k < count; ++k) {
                const std::size_t at = s.dir > 0 ? k : count - 1 - k;
                if ((*words)[at].empty() || !s.pattern->matchesBits((*words)[at]))
                    continue;
                const std::size_t word = first + at;
                const bool wrapped = s.from && (s.dir > 0 ? word <= *s.from : word >= *s.from);
                const QString text = s.text;
                w.showWord(word);
                return w.endScan(
                    tr("Found %1 at address %2%3")
                        .arg(text, w.model_->addressText(word), wrapped ? tr(" (wrapped)") : QString()));
            }
        } else {
            std::string out;
            for (std::size_t k = 0; k < count; ++k) {
                const std::size_t word = first + k;
                out += memoryFileWord((*words)[k], s.memory.width, s.radix);
                out += (word + 1) % s.perLine == 0 || word + 1 == s.memory.depth() ? '\n' : ' ';
            }
            s.file->write(out.data(), static_cast<qint64>(out.size()));
        }
        s.done += count;
        if (s.done < s.memory.depth()) {
            const auto percent = static_cast<int>(100 * s.done / s.memory.depth());
            w.updateStatus(s.pattern ? tr("Looking for %1: %2 %").arg(s.text).arg(percent)
                                     : tr("Saving: %1 %").arg(percent));
            return w.scanNext();
        }
        if (s.pattern)
            return w.endScan(tr("Find: no word is %1").arg(s.text));
        const QString name = s.file->fileName();
        const bool ok = s.file->commit();
        w.endScan(ok ? tr("Saved %1").arg(name) : tr("cannot write %1: %2").arg(name, s.file->errorString()));
    };
    if (!reader_ || !reader_(scan_->memory, first, count, got))
        endScan(tr("Not while the simulation runs"));
}

QString MemoryWindow::nowText() const {
    return QString::fromStdString(formatTime(store_ ? static_cast<double>(store_->endTime()) : 0.0,
                                             store_ ? store_->timescaleExponent() : -15));
}

bool MemoryWindow::stepWrite(int dir) {
    const MemoryImage* img = model_->image();
    if (img == nullptr)
        return false;
    const Time now = shownTime();
    const auto t = dir < 0 ? img->previousWriteTime(now) : img->nextWriteTime(now);
    if (!t) {
        updateStatus(dir < 0 ? tr("No earlier write to this memory") : tr("No later write to this memory"));
        return false;
    }
    cursor_ = static_cast<double>(*t);
    setTimeSource(TimeSource::Cursor);
    emit timeSelected(static_cast<double>(*t));
    // Show the first word written there.
    const auto w = img->wordsWrittenAt(*t);
    if (!w.empty()) {
        const QModelIndex idx = model_->indexOfWord(w.front());
        table_->setCurrentIndex(idx);
        table_->scrollTo(idx);
    }
    return true;
}

std::vector<std::size_t> MemoryWindow::selectedWords() const {
    std::vector<std::size_t> out;
    for (const QModelIndex& i : table_->selectionModel()->selectedIndexes()) {
        const int w = model_->wordAt(i);
        if (w >= 0)
            out.push_back(static_cast<std::size_t>(w));
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

QString MemoryWindow::memoryFileText(Radix radix) const {
    const MemoryImage* img = model_->image();
    if (img == nullptr)
        return {};
    const int exp = store_ ? store_->timescaleExponent() : -15;
    const std::string when = formatTime(static_cast<double>(model_->time()), exp);
    return QString::fromStdString(
        img->memoryFileText(model_->time(), radix, static_cast<unsigned>(model_->wordsPerLine()), when));
}

bool MemoryWindow::saveMemoryFile(const QString& path, QString* error) {
    if (!model_->hasMemory()) {
        if (error)
            *error = tr("no memory is shown");
        return false;
    }
    const QString lower = path.toLower();
    const Radix radix = lower.endsWith(".bin") || lower.endsWith(".memb") ? Radix::Binary : Radix::Hex;
    if (const LiveMemory* live = model_->liveMemory()) {
        auto scan = std::make_unique<Scan>();
        scan->memory = *live;
        scan->radix = radix;
        scan->perLine = static_cast<std::size_t>(model_->wordsPerLine());
        scan->file = std::make_unique<QSaveFile>(path);
        if (!scan->file->open(QIODevice::WriteOnly | QIODevice::Text)) {
            if (error)
                *error = tr("cannot write %1: %2").arg(path, scan->file->errorString());
            return false;
        }
        const std::string head = memoryFileHeader(live->path.toStdString(), live->low(), live->high(),
                                                  live->width, radix, nowText().toStdString());
        scan->file->write(head.data(), static_cast<qint64>(head.size()));
        startScan(std::move(scan));
        if (!scanning() && error)
            *error = message_;
        return scanning();
    }
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        if (error)
            *error = tr("cannot write %1: %2").arg(path, f.errorString());
        return false;
    }
    f.write(memoryFileText(radix).toUtf8());
    updateStatus(tr("Saved %1").arg(path));
    return true;
}

bool MemoryWindow::saveDialog() {
    if (!model_->hasMemory())
        return false;
    const QString path =
        filePrompt_
            ? filePrompt_()
            : QFileDialog::getSaveFileName(this, tr("Save memory"), {},
                                           tr("Hex memory file (*.mem *.hex);;Binary memory file (*.memb "
                                              "*.bin);;All files (*)"));
    if (path.isEmpty())
        return false;
    QString err;
    if (!saveMemoryFile(path, &err)) {
        updateStatus(err);
        return false;
    }
    return true;
}

QString MemoryWindow::statusText() const {
    return status_->text();
}

void MemoryWindow::updateStatus(const QString& message) {
    message_ = message;
    const MemoryImage* img = model_->image();
    prevWrite_->setEnabled(img != nullptr);
    nextWrite_->setEnabled(img != nullptr);
    if (const LiveMemory* live = model_->liveMemory()) {
        QString s =
            tr("%1: %2 x %3 bits, now (not recorded)").arg(live->path).arg(live->depth()).arg(live->width);
        if (const std::size_t n = model_->highlightedWords().size(); n != 0)
            s += n == 1 ? tr("; 1 word on view changed") : tr("; %1 words on view changed").arg(n);
        if (!message.isEmpty())
            s += QStringLiteral("  |  ") + message;
        status_->setText(s);
        status_->setToolTip(tr("%1\nThe words are read from the simulator when the simulation waits. "
                               "Simulation > Record memories keeps the history of memories that are not "
                               "too large, from the next start on.")
                                .arg(s));
        return;
    }
    if (img == nullptr) {
        status_->setText(message);
        return;
    }
    const int exp = store_ ? store_->timescaleExponent() : -15;
    const auto fmt = [exp](Time t) {
        return QString::fromStdString(formatTime(static_cast<double>(t), exp));
    };
    const MemoryInfo& m = img->info();
    QString s = tr("%1: %2 x %3 bits, at %4")
                    .arg(QString::fromStdString(m.path))
                    .arg(m.depth())
                    .arg(m.width)
                    .arg(fmt(model_->time()));
    if (const auto ht = model_->highlightTime()) {
        const std::size_t n = model_->highlightedWords().size();
        s += tr("; last write %1: %2").arg(fmt(*ht), n == 1 ? tr("1 word") : tr("%1 words").arg(n));
    } else {
        s += tr("; not written yet");
    }
    if (const std::size_t n = img->notRecordedCount(model_->time()); n != 0)
        s += n == img->depth() ? tr("; not recorded at this time")
                               : tr("; %1 words not recorded at this time").arg(n);
    if (!message.isEmpty())
        s += QStringLiteral("  |  ") + message;
    status_->setText(s);
    status_->setToolTip(s);
}

void MemoryWindow::showContextMenu(const QPoint& pos) {
    if (!model_->hasMemory())
        return;
    const bool live = model_->liveMemory() != nullptr;
    const std::vector<std::size_t> words = selectedWords();
    QMenu menu(this);
    QAction* add = menu.addAction(words.size() == 1 ? tr("Add word to wave") : tr("Add words to wave"));
    add->setEnabled(!words.empty() && !live);
    if (live) {
        menu.setToolTipsVisible(true);
        add->setToolTip(tr("This memory is not in the waveform (Simulation > Record memories)"));
    }
    connect(add, &QAction::triggered, this, [this, words] {
        QString base = model_->memoryPath();
        base.replace('.', '/');
        QStringList paths;
        for (std::size_t w : words)
            paths << QStringLiteral("/%1[%2]").arg(base).arg(model_->low() + static_cast<std::int64_t>(w));
        emit addToWave(paths);
    });
    QAction* copy = menu.addAction(tr("Copy"));
    copy->setEnabled(!words.empty());
    connect(copy, &QAction::triggered, this, [this, words] {
        QStringList lines;
        for (std::size_t w : words)
            lines << model_->addressText(w) + QLatin1Char('\t') + model_->valueText(w);
        QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')) + QLatin1Char('\n'));
    });
    menu.addSeparator();
    connect(menu.addAction(tr("Save...")), &QAction::triggered, this, [this] { saveDialog(); });
    menu.exec(table_->viewport()->mapToGlobal(pos));
}

} // namespace lvd::gui
