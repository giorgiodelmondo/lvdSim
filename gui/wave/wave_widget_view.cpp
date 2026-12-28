// SPDX-License-Identifier: GPL-3.0-or-later
// The view of a WaveWidget: zoom to a range and its history, named and locked cursors, how much of a path the
// name column shows, the commands and the saved setup for all of that.
#include "wave/view_state.hpp"
#include "wave/wave_widget.hpp"

#include <QActionGroup>
#include <QInputDialog>
#include <QMenu>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace lvd::gui {

using namespace lvd::wave;

// ---------------------------------------------------------------------------------------------
// Zoom

void WaveWidget::rememberZoom(bool step) {
    constexpr std::size_t kMaxZooms = 50;
    const bool sameGesture =
        step && !zoomBack_.empty() && lastZoomStep_.isValid() && !lastZoomStep_.hasExpired(700);
    if (step)
        lastZoomStep_.start();
    else
        lastZoomStep_.invalidate();
    if (sameGesture)
        return;
    zoomBack_.push_back(zoomState());
    if (zoomBack_.size() > kMaxZooms)
        zoomBack_.erase(zoomBack_.begin());
    zoomForth_.clear();
}

void WaveWidget::showZoomState(const ZoomState& s) {
    lastZoomStep_.invalidate();
    viewPannedByUser();
    if (s.fit) {
        fitAll();
        return;
    }
    view_.widthPx = waveWidth();
    view_.startTime = s.startTime;
    view_.timePerPixel = s.timePerPixel;
    clampView();
    emitViewChanged();
}

bool WaveWidget::zoomPrevious() {
    if (zoomBack_.empty())
        return false;
    const ZoomState s = zoomBack_.back();
    zoomBack_.pop_back();
    zoomForth_.push_back(zoomState());
    showZoomState(s);
    return true;
}

bool WaveWidget::zoomNext() {
    if (zoomForth_.empty())
        return false;
    const ZoomState s = zoomForth_.back();
    zoomForth_.pop_back();
    zoomBack_.push_back(zoomState());
    showZoomState(s);
    return true;
}

void WaveWidget::setViewRange(double t0, double t1) {
    if (t1 < t0)
        std::swap(t0, t1);
    rememberZoom();
    viewPannedByUser();
    holdRange_ = true;
    view_.widthPx = waveWidth();
    view_.fit(std::max(0.0, t0), std::max(0.0, t1));
    clampView();
    emitViewChanged();
}

bool WaveWidget::zoomToCursors() {
    const std::optional<double> active = activeCursorTime();
    if (!active)
        return false;
    std::optional<double> before, after;
    for (const double t : cursors_) {
        if (t > *active && (!after || t < *after))
            after = t;
        if (t < *active && (!before || t > *before))
            before = t;
    }
    if (!before && !after)
        return false;
    const double t0 = after ? *active : *before, t1 = after ? *after : *active;
    const double margin = (t1 - t0) * 0.02; // both cursor lines stay in view
    setViewRange(std::max(0.0, t0 - margin), t1 + margin);
    return true;
}

std::optional<std::pair<double, double>> WaveWidget::zoomBand() const {
    if (drag_ != Drag::Zoom || !zoomBandOn_)
        return std::nullopt;
    const auto timeAt = [&](int x) {
        return std::max(0.0, view_.timeAt(std::clamp(x - waveLeft(), 0, view_.widthPx)));
    };
    const double a = timeAt(pressPos_.x()), b = timeAt(lastMouse_.x());
    return std::pair{std::min(a, b), std::max(a, b)};
}

void WaveWidget::drawZoomBand(QPainter& p) const {
    const auto band = zoomBand();
    if (!band || !store_)
        return;
    const int x0 = waveLeft() + static_cast<int>(std::lround(view_.xAt(band->first)));
    const int x1 = waveLeft() + static_cast<int>(std::lround(view_.xAt(band->second)));
    p.save();
    p.fillRect(QRect(x0, kRowsTop, x1 - x0 + 1, rowsBottom() - kRowsTop), QColor(0x60, 0xa0, 0xff, 60));
    p.setPen(QColor(0x90, 0xc0, 0xff));
    p.drawLine(x0, kRulerHeight, x0, rowsBottom());
    p.drawLine(x1, kRulerHeight, x1, rowsBottom());
    const QString text = timeText(band->first) + QStringLiteral(" - ") + timeText(band->second);
    const QFontMetrics fm(font());
    const int w = fm.horizontalAdvance(text) + 12;
    const int x =
        std::clamp((x0 + x1 - w) / 2, waveLeft() + 2, std::max(waveLeft() + 2, effectiveWaveRight() - w - 2));
    const QRect box(x, kRowsTop + 4, w, fm.height() + 4);
    p.fillRect(box, QColor(0x20, 0x30, 0x48));
    p.drawText(box, Qt::AlignCenter, text);
    p.restore();
}

// ---------------------------------------------------------------------------------------------
// Cursors

QString WaveWidget::cursorName(int which) const {
    return which >= 0 && which < cursorCount() ? cursorInfo_[static_cast<std::size_t>(which)].name
                                               : QString();
}

void WaveWidget::setCursorName(int which, const QString& name) {
    if (which < 0 || which >= cursorCount())
        return;
    cursorInfo_[static_cast<std::size_t>(which)].name = name.simplified();
    update();
    emit cursorsChanged();
}

bool WaveWidget::cursorLocked(int which) const {
    return which >= 0 && which < cursorCount() && cursorInfo_[static_cast<std::size_t>(which)].locked;
}

void WaveWidget::setCursorLocked(int which, bool locked) {
    if (which < 0 || which >= cursorCount())
        return;
    cursorInfo_[static_cast<std::size_t>(which)].locked = locked;
    update();
    emit cursorsChanged();
}

int WaveWidget::cursorToMove() const {
    if (cursorCount() == 0 || !cursorLocked(activeCursor_))
        return cursorCount() == 0 ? 0 : activeCursor_;
    for (int i = 0; i < cursorCount(); ++i)
        if (!cursorLocked(i))
            return i;
    return cursorCount() < kMaxCursors ? cursorCount() : activeCursor_;
}

void WaveWidget::placeCursor(double t) {
    const int c = cursorToMove();
    if (c < cursorCount() && c != activeCursor_)
        setActiveCursor(c);
    setCursorTime(c, t);
}

void WaveWidget::clickWaveArea(const QPoint& pos, bool shift, bool ctrl) {
    // Select first: the cursor snaps to the edges of the selected rows, so a click near an edge of a
    // signal puts the cursor exactly on it.
    const int row = rowAtY(pos.y());
    if (row >= 0 && pos.y() >= kRowsTop && !shift)
        selectRow(row, ctrl);
    const double t = snapToEdge(view_.timeAt(pos.x() - waveLeft()));
    const int near = cursorNear(pos.x());
    if (near >= 0 && !shift) {
        setActiveCursor(near);
        dragCursor_ = near;
    } else if (shift) {
        const int idx = addCursor(t);
        dragCursor_ = idx >= 0 ? idx : activeCursor_;
    } else {
        placeCursor(t);
        dragCursor_ = activeCursor_;
    }
}

int WaveWidget::findCursor(const std::string& text) const {
    if (text.empty())
        return cursorCount() > 0 ? activeCursor_ : -1;
    bool number = false;
    const QString t = QString::fromStdString(text);
    const int n = t.toInt(&number);
    if (number)
        return n >= 1 && n <= cursorCount() ? n - 1 : -1;
    for (int i = 0; i < cursorCount(); ++i)
        if (cursorName(i).compare(t, Qt::CaseInsensitive) == 0)
            return i;
    return -1;
}

QString WaveWidget::deltaText(double delta, int exponent) {
    QString text = QString::fromStdString(formatTime(delta, exponent));
    const double hertz = 1.0 / (std::fabs(delta) * std::pow(10.0, exponent));
    if (!(delta != 0.0) || !std::isfinite(hertz))
        return text;
    static constexpr const char* kUnits[] = {"mHz", "Hz", "kHz", "MHz", "GHz", "THz"};
    int unit = 0;
    double v = hertz * 1e3;
    while (v >= 999.95 && unit < 5) {
        v /= 1e3;
        ++unit;
    }
    return text + QStringLiteral(", ") + QString::number(v, 'g', 4) + QLatin1Char(' ') +
           QLatin1String(kUnits[unit]);
}

// ---------------------------------------------------------------------------------------------
// Commands, saved setup

QString WaveWidget::runViewCommand(const ViewCommand& c) {
    using Kind = ViewCommand::Kind;
    if (c.kind == Kind::Columns) {
        applyColumnWidths(c.nameWidth.value_or(0), c.valueWidth.value_or(0));
        if (c.nameLevels)
            applyNameLevels(*c.nameLevels); // for this session: the setting is the user's
        return {};
    }
    if (!store_)
        return tr("wave: no waveform is shown yet");
    const int exp = store_->timescaleExponent();
    const auto badTime = [&](const std::string& t) {
        return tr("wave: '%1' is not a time").arg(QString::fromStdString(t));
    };
    const auto noCursor = [&] {
        return c.cursor.empty()
                   ? tr("wave cursor: there is no cursor")
                   : tr("wave cursor: there is no cursor %1").arg(QString::fromStdString(c.cursor));
    };
    switch (c.kind) {
    case Kind::ZoomFull:
        zoomFull();
        return {};
    case Kind::ZoomRange: {
        const auto from = parseTime(c.from, exp), to = parseTime(c.to, exp);
        if (!from || !to)
            return badTime(from ? c.to : c.from);
        if (*from == *to)
            return tr("wave zoom range: the range is empty");
        setViewRange(*from, *to);
        return {};
    }
    case Kind::ZoomIn:
        zoomBy(c.factor);
        return {};
    case Kind::ZoomOut:
        zoomBy(1.0 / c.factor);
        return {};
    case Kind::ZoomPrevious:
        zoomPrevious();
        return {};
    case Kind::ZoomNext:
        zoomNext();
        return {};
    case Kind::ZoomCursors:
        return zoomToCursors() ? QString() : tr("wave zoom cursors needs two cursors at different times");
    case Kind::CursorAdd:
    case Kind::CursorConfigure: {
        std::optional<double> t;
        if (c.time && !(t = parseTime(*c.time, exp)))
            return badTime(*c.time);
        const bool add = c.kind == Kind::CursorAdd;
        const int which = add ? addCursor(t) : findCursor(c.cursor);
        if (which < 0)
            return add ? tr("wave cursor add: there are %1 cursors already").arg(kMaxCursors) : noCursor();
        if (!add && t) { // the command names the cursor: a lock is no obstacle
            const bool locked = cursorLocked(which);
            cursorInfo_[static_cast<std::size_t>(which)].locked = false;
            setCursorTime(which, t);
            cursorInfo_[static_cast<std::size_t>(which)].locked = locked;
        }
        if (c.name)
            setCursorName(which, QString::fromStdString(*c.name));
        if (c.lock)
            setCursorLocked(which, *c.lock);
        return {};
    }
    case Kind::CursorActive:
    case Kind::CursorSee: {
        const int which = findCursor(c.cursor);
        if (which < 0)
            return noCursor();
        if (c.kind == Kind::CursorActive)
            setActiveCursor(which);
        else
            ensureVisible(*cursorTime(which));
        return {};
    }
    case Kind::CursorDelete: {
        const int which = findCursor(c.cursor);
        if (which < 0)
            return noCursor();
        removeCursor(which);
        return {};
    }
    case Kind::CursorDeleteAll:
        while (cursorCount() > 0)
            removeCursor(cursorCount() - 1);
        return {};
    case Kind::Columns:
        break;
    }
    return {};
}

ViewSetup WaveWidget::viewSetup() const {
    ViewSetup s;
    for (int i = 0; i < cursorCount(); ++i)
        s.cursors.push_back(
            {cursors_[static_cast<std::size_t>(i)], cursorName(i).toStdString(), cursorLocked(i)});
    s.active = activeCursor_;
    if (store_ && !autoFit_)
        s.range = {{view_.startTime, view_.endTime()}};
    s.nameWidth = std::max(nameWidth_, wantedNameWidth_);
    s.valueWidth = std::max(valueWidth_, wantedValueWidth_);
    return s;
}

void WaveWidget::applyViewSetup(const ViewSetup& s) {
    applyColumnWidths(s.nameWidth, s.valueWidth);
    cursors_.clear();
    cursorInfo_.clear();
    activeCursor_ = 0;
    for (const ViewSetup::Cursor& c : s.cursors) {
        if (cursorCount() >= kMaxCursors)
            break;
        cursors_.push_back(std::max(0.0, c.time));
        cursorInfo_.push_back({QString::fromStdString(c.name), c.locked});
    }
    activeCursor_ = std::clamp(s.active, 0, std::max(0, cursorCount() - 1));
    if (s.range)
        setViewRange(s.range->first, s.range->second);
    else
        zoomFull();
    emit cursorsChanged();
}

QString WaveWidget::viewScript() const {
    return store_ ? QString::fromStdString(exportViewScript(viewSetup(), store_->timescaleExponent()))
                  : QString();
}

void WaveWidget::runViewScript(const QString& script) {
    restoredRange_.reset();
    for (const QString& line : script.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const std::vector<std::string> words = parseTclList(line.toStdString());
        if (!isViewCommand(words))
            continue;
        const auto commands = parseViewCommand(words);
        if (commands.ok())
            for (const ViewCommand& c : commands.value()) {
                runViewCommand(c);
                if (c.kind == ViewCommand::Kind::ZoomRange)
                    restoredRange_ = {view_, {view_.startTime, view_.endTime()}};
            }
    }
}

void WaveWidget::fitWantedWidths() {
    if (wantedNameWidth_ > 0)
        nameWidth_ = std::clamp(wantedNameWidth_, 80, std::max(80, width() / 2));
    if (wantedValueWidth_ > 0)
        valueWidth_ = std::clamp(wantedValueWidth_, 40, std::max(40, width() / 3));
}

void WaveWidget::applyColumnWidths(int nameWidth, int valueWidth) {
    if (nameWidth > 0)
        wantedNameWidth_ = nameWidth;
    if (valueWidth > 0)
        wantedValueWidth_ = valueWidth;
    fitWantedWidths();
    if (editor_ != nullptr)
        positionEditor();
    layoutBars();
    updateGpuGeometry();
    view_.widthPx = waveWidth();
    if (autoFit_)
        fitAll();
    else if (follow_)
        pinToEnd();
    else
        updateHBar();
    update();
}

bool WaveWidget::rowsFitWaveform() const {
    const auto here = [this](const std::string& path) {
        return !path.empty() && WaveSpace::split(path).dataset.empty() &&
               store_->findSignal(path) != kNoSignal;
    };
    const std::function<bool(const DisplayItem&)> any = [&](const DisplayItem& it) {
        return here(it.path) ||
               std::any_of(it.members.begin(), it.members.end(),
                           [&](const BusMember& m) { return here(m.path); }) ||
               std::any_of(it.children.begin(), it.children.end(), any);
    };
    return store_ != nullptr && any(model_.root());
}

void WaveWidget::replaceStore(std::shared_ptr<const WaveStore> store) {
    if (!store || !store_) {
        setStore(std::move(store));
        return;
    }
    // Times are counted in the unit of the file, and the new file may have another one.
    const double scale = std::pow(10.0, store_->timescaleExponent() - store->timescaleExponent());
    const auto rescale = [scale](ZoomState& z) {
        z.startTime *= scale;
        z.timePerPixel *= scale;
    };
    auto cursors = cursors_;
    auto info = cursorInfo_;
    const int active = activeCursor_;
    auto selection = selected_;
    auto back = zoomBack_, forth = zoomForth_;
    ZoomState now = zoomState();
    const bool hold = holdRange_;
    keepRename_ = true; // the rows stay the same: a name that is being typed too
    setStore(std::move(store));
    keepRename_ = false;

    for (double& t : cursors)
        t = std::round(t * scale);
    for (ZoomState& z : back)
        rescale(z);
    for (ZoomState& z : forth)
        rescale(z);
    rescale(now);
    cursors_ = std::move(cursors);
    cursorInfo_ = std::move(info);
    activeCursor_ = active;
    selected_ = std::move(selection); // by item id: the rows are the same
    zoomBack_ = std::move(back);
    zoomForth_ = std::move(forth);
    if (!now.fit && !follow_) {
        autoFit_ = false;
        holdRange_ = hold;
        view_.startTime = now.startTime;
        view_.timePerPixel = now.timePerPixel;
        clampView();
        emitViewChanged();
    }
    update();
    emit cursorsChanged();
    emit selectionChanged();
}

// ---------------------------------------------------------------------------------------------
// Names of the rows

void WaveWidget::setNameLevels(int levels) {
    if (applyNameLevels(levels))
        emit nameLevelsChanged(nameLevels_);
}

bool WaveWidget::applyNameLevels(int levels) {
    levels = std::clamp(levels, 0, kMaxNameLevels);
    if (levels == nameLevels_)
        return false;
    nameLevels_ = levels;
    update();
    return true;
}

QString WaveWidget::shownRowName(int rowIndex) const {
    const Row& row = rows_.at(static_cast<std::size_t>(rowIndex));
    const std::string full = nameOf(row);
    if (nameLevels_ == 0 || row.item->kind != ItemKind::Signal || !row.item->label.empty())
        return QString::fromStdString(full);
    const WaveSpace::Split s = WaveSpace::split(full);
    std::size_t from = s.path.size();
    for (int level = 0; level < nameLevels_ && from != std::string_view::npos && from > 0; ++level)
        from = s.path.rfind('.', from - 1);
    if (from == std::string_view::npos || from == 0)
        return QString::fromStdString(full);
    return QString::fromStdString(WaveSpace::join(s.dataset, s.path.substr(from + 1)));
}

QString WaveWidget::gapText(int rowIndex, double t) const {
    if (rowIndex < 0 || rowIndex >= rowCount())
        return {};
    const Row& row = rows_[static_cast<std::size_t>(rowIndex)];
    if (!row.source || row.source->gaps().empty() || t < 0.0 || t > static_cast<double>(row.dataEnd))
        return {};
    const auto gap = row.source->gaps().at(static_cast<Time>(t));
    if (!gap)
        return {};
    const bool own = row.item->kind == ItemKind::Signal;
    if (gap->from == 0 && gap->open())
        return own ? tr("not recorded") : tr("not recorded: a signal of this row is not");
    const QString from = timeText(static_cast<double>(gap->from == 0 ? 0 : gap->from - 1));
    const QString when =
        gap->open()      ? tr("not recorded after %1").arg(from)
        : gap->from == 0 ? tr("not recorded before %1").arg(timeText(static_cast<double>(gap->to)))
                         : tr("not recorded from %1 to %2").arg(from, timeText(static_cast<double>(gap->to)));
    return own ? when : when + tr(" (a signal of this row was not)");
}

QString WaveWidget::rowToolTip(int rowIndex) const {
    const Row& row = rows_.at(static_cast<std::size_t>(rowIndex));
    const DisplayItem& it = *row.item;
    QStringList lines;
    const auto add = [&lines](const std::string& s) {
        if (!s.empty())
            lines << QString::fromStdString(s);
    };
    switch (it.kind) {
    case ItemKind::Signal:
        add(row.bit >= 0 ? it.path + "[" + std::to_string(row.bit) + "]" : it.path);
        break;
    case ItemKind::Expression:
        add(it.expr);
        break;
    case ItemKind::VirtualBus:
    case ItemKind::Compare: {
        constexpr std::size_t kShown = 16;
        for (std::size_t i = 0; i < std::min(it.members.size(), kShown); ++i)
            add(it.members[i].path +
                (it.members[i].bit >= 0 ? "[" + std::to_string(it.members[i].bit) + "]" : std::string()));
        if (it.members.size() > kShown)
            lines << tr("... and %1 more").arg(it.members.size() - kShown);
        break;
    }
    case ItemKind::Group:
    case ItemKind::Divider:
        break;
    }
    if (!row.error.isEmpty())
        lines << row.error;
    if (const auto cursor = activeCursorTime())
        if (const QString gap = gapText(rowIndex, *cursor); !gap.isEmpty())
            lines << gap;
    return lines.join(QLatin1Char('\n'));
}

// ---------------------------------------------------------------------------------------------
// Menu

void WaveWidget::populateViewMenu(QMenu* menu) {
    const auto add = [this](QMenu* to, const char* name, const QString& text, bool enabled, auto fn) {
        QAction* a = to->addAction(text);
        a->setObjectName(name);
        a->setEnabled(enabled);
        connect(a, &QAction::triggered, this, fn);
        return a;
    };
    const bool data = store_ != nullptr;

    QMenu* zoom = menu->addMenu(tr("Zoom"));
    zoom->setObjectName("zoomMenu");
    add(zoom, "zoomFull", tr("Whole run\tF"), data, [this] { zoomFull(); });
    add(zoom, "zoomCursors", tr("Between the cursors\tC"), data && cursorCount() > 1,
        [this] { zoomToCursors(); });
    add(zoom, "zoomPrevious", tr("Previous zoom\tBackspace"), canZoomPrevious(), [this] { zoomPrevious(); });
    add(zoom, "zoomNext", tr("Next zoom\tShift+Backspace"), canZoomNext(), [this] { zoomNext(); });

    QMenu* cursors = menu->addMenu(tr("Cursors"));
    cursors->setObjectName("cursorMenu");
    for (int i = 0; i < cursorCount(); ++i) {
        const QString name = cursorName(i).isEmpty() ? QStringLiteral("C%1").arg(i + 1) : cursorName(i);
        QAction* a =
            add(cursors, "cursor", tr("%1 at %2").arg(name, timeText(*cursorTime(i))), true, [this, i] {
                setActiveCursor(i);
                if (const auto t = cursorTime(i))
                    ensureVisible(*t);
            });
        a->setCheckable(true);
        a->setChecked(i == activeCursor_);
    }
    cursors->addSeparator();
    const bool any = cursorCount() > 0;
    add(cursors, "nameCursor", tr("Name the active cursor..."), any, [this] {
        const int c = activeCursor_;
        if (const auto name = promptText(tr("Cursor"), tr("Name (empty for none):"), cursorName(c)))
            setCursorName(c, *name);
    });
    QAction* lock = add(cursors, "lockCursor", tr("Lock the active cursor"), any, [] {});
    lock->setCheckable(true);
    lock->setChecked(cursorLocked(activeCursor_));
    connect(lock, &QAction::toggled, this, [this](bool on) { setCursorLocked(activeCursor_, on); });
    add(cursors, "removeCursor", tr("Remove the active cursor"), any,
        [this] { removeCursor(activeCursor_); });

    QMenu* names = menu->addMenu(tr("Row names"));
    names->setObjectName("rowNamesMenu");
    auto* group = new QActionGroup(names);
    for (const int levels : {0, 1, 2, 3, 4}) {
        QAction* a = add(names, "",
                         levels == 0   ? tr("Full path")
                         : levels == 1 ? tr("Name only")
                                       : tr("Last %1 levels").arg(levels),
                         true, [this, levels] { setNameLevels(levels); });
        a->setObjectName(QStringLiteral("names_%1").arg(levels));
        a->setCheckable(true);
        a->setChecked(levels == nameLevels_);
        group->addAction(a);
    }

    add(menu, "selectAll", tr("Select all rows\tCtrl+A"), rowCount() > 0, [this] { selectAllRows(); });
    add(menu, "copyRows", tr("Copy rows\tCtrl+C"), !selectedItemIds().empty(), [this] { copyRows(); });
    add(menu, "pasteRows", tr("Paste rows\tCtrl+V"), clipboardHasRows(), [this] { pasteRows(); });
    add(menu, "findRow", tr("Find a row by name...\t/"), rowCount() > 0, [this] { showRowSearch(); });
    add(menu, "exportImage", tr("Export image..."), data && rowCount() > 0, [this] { showExportDialog(); });
}

} // namespace lvd::gui
