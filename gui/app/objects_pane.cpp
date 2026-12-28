// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/objects_pane.hpp"

#include "app/declaration_locator.hpp"
#include "app/objects_rows.hpp"
#include "app/port_icons.hpp"
#include "wave/signal_mime.hpp"

#include <lvdwave/memory.hpp>

#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QRegularExpression>
#include <QTreeWidget>

#include <functional>

namespace lvd::gui {

using namespace lvd::wave;
using namespace objects_rows;

namespace {

/// The tree of the pane. A drag is started by the pane (it knows what a scope stands for and draws the
/// picture).
class ObjectsTree : public QTreeWidget {
public:
    ObjectsTree(ObjectsPane* owner, QWidget* parent)
        : QTreeWidget(parent)
        , owner_(owner) {}

protected:
    void startDrag(Qt::DropActions) override { owner_->startSignalDrag(); }
    void resizeEvent(QResizeEvent* e) override {
        QTreeWidget::resizeEvent(e);
        owner_->fitNameColumn();
    }
    void keyPressEvent(QKeyEvent* e) override {
        if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && e->modifiers() == Qt::NoModifier) {
            owner_->activateSelection();
            return;
        }
        QTreeWidget::keyPressEvent(e);
    }

private:
    ObjectsPane* owner_;
};

/// The pane has no icon for linkage ports; they keep the neutral one.
PortMode portModeFromDirection(PortDirection d) {
    switch (d) {
    case PortDirection::In:
        return PortMode::In;
    case PortDirection::Out:
        return PortMode::Out;
    case PortDirection::InOut:
        return PortMode::InOut;
    case PortDirection::Buffer:
        return PortMode::Buffer;
    case PortDirection::Internal:
        return PortMode::Internal;
    case PortDirection::Linkage:
    case PortDirection::Unknown:
        break;
    }
    return PortMode::Unknown;
}

const char* kindName(SignalKind k) {
    switch (k) {
    case SignalKind::Logic:
        return "logic";
    case SignalKind::Real:
        return "real";
    case SignalKind::String:
        return "text";
    }
    return "";
}

} // namespace

ObjectsPane::ObjectsPane(QWidget* parent)
    : QWidget(parent) {
    filter_ = new QLineEdit(this);
    filter_->setPlaceholderText(tr("Filter signals (* and ? allowed)"));
    filter_->setClearButtonEnabled(true);
    connect(filter_, &QLineEdit::textChanged, this, [this](const QString& t) { setFilter(t); });

    tree_ = new ObjectsTree(this, this);
    tree_->setDragEnabled(true);
    tree_->setDragDropMode(QAbstractItemView::DragOnly);
    tree_->setIconSize(QSize(16, 16));
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setUniformRowHeights(true);
    // Double-click shows the declaration; Return adds to the wave (ObjectsTree::keyPressEvent). itemActivated
    // is not used: platforms emit it for double-clicks too.
    connect(tree_, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem* item, int) { itemDoubleClicked(item); });

    buildLiveUi();
}

void ObjectsPane::setStore(const WaveStore* store) {
    store_ = store;
    modes_.clear();
    regions_.clear();
    markRecorded_ = someUnrecorded();
    rebuild();
}

bool ObjectsPane::someUnrecorded() const {
    if (store_ == nullptr)
        return false;
    for (SignalId id = 0; id < store_->signalCount(); ++id)
        if (!store_->recording(id))
            return true;
    return false;
}

void ObjectsPane::recordingChanged() {
    markRecorded_ = someUnrecorded();
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* item) {
        if (item->data(0, kIsSignalRole).toBool() && item->data(0, kPathRole).isValid())
            applyMode(item, static_cast<PortMode>(item->data(0, kModeRole).toInt()));
        for (int i = 0; i < item->childCount(); ++i)
            walk(item->child(i));
    };
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        walk(tree_->topLevelItem(i));
}

void ObjectsPane::setScope(const QString& dottedPath) {
    if (scope_ == dottedPath)
        return;
    scope_ = dottedPath;
    rebuild();
}

void ObjectsPane::rebuild() {
    tree_->clear();
    scopes_ = signals_ = 0;
    memoryOf_.clear();
    memoryItems_.clear();
    regionItems_.clear();
    regionRows_.clear();
    byShellPath_.clear();
    byFoldedPath_.clear();
    byObjectPath_.clear();
    ambiguous_.clear();
    nextOrder_ = 0;
    if (store_ == nullptr)
        return;
    for (const MemoryInfo& m : findMemories(*store_))
        for (SignalId id : m.words)
            if (id != kNoSignal)
                memoryOf_.insert(id, QString::fromStdString(m.path));

    const ScopeId id = scope_.isEmpty() ? kNoScope : store_->findScope(scope_.toStdString());
    if (id == kNoScope) {
        populate(nullptr, kRootScope, false); // the whole hierarchy
        tree_->expandToDepth(1);
    } else {
        regionItems_.insert(regionOf(*store_, id), nullptr);
        populate(nullptr, id, true); // the signals of one scope, with its sub-scopes below
        tree_->expandToDepth(0);
    }
    for (QTreeWidgetItem* m : std::as_const(memoryItems_))
        m->setExpanded(false); // thousands of elements stay out of the way until asked for
    regionItems_.remove(QString());
    for (auto it = regionItems_.constBegin(); it != regionItems_.constEnd(); ++it)
        if (regions_.contains(it.key()))
            attachRegion(it.key());
    filterAll();
    resort();
    scheduleAsking();
}

void ObjectsPane::populate(QTreeWidgetItem* parent, ScopeId scope, bool ownSignals) {
    const Scope& sc = store_->scope(scope);
    for (ScopeId c : sc.children) {
        auto* item = parent != nullptr ? new ObjectsItem(parent) : new ObjectsItem(tree_);
        item->setText(0, QString::fromStdString(store_->scope(c).name));
        item->setText(1, tr("scope"));
        item->setData(0, kIsSignalRole, false);
        item->setData(0, kOrderRole, nextOrder_++);
        const QString region = regionOf(*store_, c);
        if (region.endsWith(QLatin1Char('/'))) { // a record belongs to the region it is declared in
            item->setData(0, kRegionRole, region);
            regionItems_.insert(region, item);
        }
        ++scopes_;
        populate(item, c, true);
    }
    if (parent == nullptr && !ownSignals)
        return; // the unnamed root holds no signals
    for (SignalId id : sc.signalIds) {
        const Signal& s = store_->signal(id);
        QTreeWidgetItem* under = parent;
        if (const auto mem = memoryOf_.constFind(id); mem != memoryOf_.constEnd()) {
            QTreeWidgetItem*& group = memoryItems_[mem.value()];
            if (group == nullptr) {
                group = parent != nullptr ? new ObjectsItem(parent) : new ObjectsItem(tree_);
                const qsizetype dot = mem.value().lastIndexOf('.');
                group->setText(0, dot < 0 ? mem.value() : mem.value().mid(dot + 1));
                group->setText(1, tr("memory"));
                group->setData(0, kIsSignalRole, false);
                group->setData(0, kMemoryRole, mem.value());
                const PortMode mode = portModeFromDirection(store_->entry(id).direction());
                group->setIcon(0, portModeIcon(mode));
                group->setData(0, kModeRole, static_cast<int>(mode));
                group->setData(0, kOrderRole, nextOrder_++);
                insertRow(shellPathOfStoreSignal(mem.value()), group);
            }
            under = group;
        }
        auto* item = under != nullptr ? new ObjectsItem(under) : new ObjectsItem(tree_);
        item->setText(0, QString::fromStdString(store_->entry(id).name()));
        item->setText(1, kindName(s.kind()));
        item->setText(2, s.kind() == SignalKind::Logic ? QString::number(s.width()) : QString());
        item->setData(0, kPathRole, QString::fromStdString(store_->pathOf(id)));
        item->setData(0, kIsSignalRole, true);
        item->setData(0, kOrderRole, nextOrder_++);
        if (under == parent) // not a word of a memory
            insertRow(shellPathOfStoreSignal(item->data(0, kPathRole).toString()), item);
        applyMode(item, portModeOf(item->data(0, kPathRole).toString()));
        ++signals_;
    }
    for (QTreeWidgetItem* group : std::as_const(memoryItems_)) {
        if (group->parent() != parent || !group->text(2).isEmpty())
            continue;
        group->setText(2, QStringLiteral("%1 x %2").arg(group->childCount()).arg(group->child(0)->text(2)));
        const QString tip = tr("%1: memory of %2 words, %3 bits each; context menu: Open in Memory window")
                                .arg(group->data(0, kMemoryRole).toString())
                                .arg(group->childCount())
                                .arg(group->child(0)->text(2));
        for (int c = 0; c < group->columnCount(); ++c)
            group->setToolTip(c, tip);
    }
}

QString ObjectsPane::memoryPathOf(const QTreeWidgetItem* item) const {
    for (; item != nullptr; item = item->parent()) {
        const QString m = item->data(0, kMemoryRole).toString();
        if (!m.isEmpty())
            return m;
        if (!item->data(0, kIsSignalRole).toBool())
            return {}; // a scope
    }
    return {};
}

QString ObjectsPane::currentMemoryPath() const {
    return memoryPathOf(tree_->currentItem());
}

QTreeWidgetItem* ObjectsPane::memoryItem(const QString& dottedPath) const {
    return memoryItems_.value(dottedPath, nullptr);
}

void ObjectsPane::applyMode(QTreeWidgetItem* item, PortMode mode) const {
    item->setData(0, kModeRole, static_cast<int>(mode));
    // The marks tell something only while some signals are not recorded.
    const SignalId id = markRecorded_ && store_ != nullptr
                            ? store_->findSignal(item->data(0, kPathRole).toString().toStdString())
                            : kNoSignal;
    const bool recorded = id != kNoSignal && store_->recording(id);
    item->setIcon(0, portModeIcon(mode, recorded));
    QString tip = tr("%1: %2").arg(item->text(0), portModeText(mode));
    const QString kind = item->text(1);
    if (!kind.isEmpty()) {
        tip += tr(", %1").arg(kind);
        if (!item->text(2).isEmpty())
            tip += tr(" (%1 bits)").arg(item->text(2));
    }
    if (id != kNoSignal)
        tip += recorded ? tr(", recorded") : tr(", not recorded (context menu: Log)");
    for (int c = 0; c < item->columnCount(); ++c)
        item->setToolTip(c, tip);
}

void ObjectsPane::setPortModes(const QHash<QString, PortMode>& modes) {
    for (auto it = modes.begin(); it != modes.end(); ++it)
        modes_.insert(it.key(), it.value());
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* item) {
        if (item->data(0, kIsSignalRole).toBool()) {
            const auto it = modes.constFind(item->data(0, kPathRole).toString());
            if (it != modes.constEnd())
                applyMode(item, it.value());
        }
        for (int i = 0; i < item->childCount(); ++i)
            walk(item->child(i));
    };
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        walk(tree_->topLevelItem(i));
}

PortMode ObjectsPane::portModeOf(const QString& dottedPath) const {
    const auto it = modes_.constFind(dottedPath);
    if (it != modes_.constEnd())
        return it.value();
    if (store_ == nullptr)
        return PortMode::Unknown;
    const SignalId id = store_->findSignal(dottedPath.toStdString());
    return id == kNoSignal ? PortMode::Unknown : portModeFromDirection(store_->entry(id).direction());
}

QMimeData* ObjectsPane::mimeDataForSelection() const {
    const QStringList dotted = selectedSignalPaths();
    if (dotted.isEmpty())
        return nullptr;
    QStringList paths;
    for (const QString& d : dotted)
        paths << addWavePathFromStorePath(d);
    return makeSignalMime(paths);
}

QPixmap ObjectsPane::dragPixmap(const QStringList& names, qreal dpr) {
    constexpr int kMaxLines = 4;
    const QFont font = QApplication::font();
    const QFontMetrics fm(font);
    const int shown = static_cast<int>(std::min<qsizetype>(names.size(), kMaxLines));
    QStringList lines;
    for (int i = 0; i < shown; ++i)
        lines << fm.elidedText(names.at(i), Qt::ElideMiddle, 260);
    if (names.size() > shown)
        lines << tr("... and %1 more").arg(names.size() - shown);
    int w = 0;
    for (const QString& l : lines)
        w = std::max(w, fm.horizontalAdvance(l));
    const QString count = names.size() == 1 ? tr("1 signal") : tr("%1 signals").arg(names.size());
    w = std::max(w, fm.horizontalAdvance(count));
    const int pad = 6;
    const int lineH = fm.height() + 1;
    const QSize size(w + 2 * pad, static_cast<int>(lines.size() + 1) * lineH + 2 * pad);

    QPixmap pm(size * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPalette pal = QApplication::palette();
    QColor bg = pal.color(QPalette::ToolTipBase);
    bg.setAlpha(225);
    p.setPen(QPen(QColor(0x4a, 0xa8, 0xff), 1.5));
    p.setBrush(bg);
    p.drawRoundedRect(QRectF(0.75, 0.75, size.width() - 1.5, size.height() - 1.5), 4, 4);
    p.setFont(font);
    p.setPen(pal.color(QPalette::ToolTipText));
    int y = pad;
    for (const QString& l : lines) {
        p.drawText(QRect(pad, y, w, lineH), Qt::AlignVCenter | Qt::AlignLeft, l);
        y += lineH;
    }
    p.setPen(QColor(0x4a, 0xa8, 0xff));
    p.drawText(QRect(pad, y, w, lineH), Qt::AlignVCenter | Qt::AlignLeft, count);
    return pm;
}

bool ObjectsPane::startSignalDrag() {
    const QStringList dotted = selectedSignalPaths();
    QMimeData* mime = mimeDataForSelection();
    if (mime == nullptr)
        return false;
    QStringList names;
    for (const QString& d : dotted) {
        const qsizetype dot = d.lastIndexOf('.');
        names << (dot < 0 ? d : d.mid(dot + 1));
    }
    auto* drag = new QDrag(tree_);
    drag->setMimeData(mime);
    const qreal dpr = tree_->devicePixelRatioF();
    const QPixmap pm = dragPixmap(names, dpr);
    drag->setPixmap(pm);
    drag->setHotSpot(QPoint(8, 8));
    if (dragRunner_)
        dragRunner_(drag);
    else
        drag->exec(Qt::CopyAction, Qt::CopyAction);
    return true;
}

void ObjectsPane::collect(const QTreeWidgetItem* item, QStringList& out, bool shellPaths) const {
    if (item->isHidden())
        return;
    if (shellPaths && !shellPathOf(item).isEmpty()) {
        out << shellPathOf(item);
        return;
    }
    if (item->data(0, kIsSignalRole).toBool()) {
        out << item->data(0, kPathRole).toString();
        return;
    }
    for (int i = 0; i < item->childCount(); ++i)
        collect(item->child(i), out, shellPaths);
}

QStringList ObjectsPane::selectedSignalPaths() const {
    QStringList out;
    // Selecting a scope and one of its signals would list that signal twice.
    for (QTreeWidgetItem* it : tree_->selectedItems()) {
        QStringList part;
        collect(it, part);
        for (const QString& p : part)
            if (!out.contains(p))
                out << p;
    }
    return out;
}

bool ObjectsPane::applyFilter(QTreeWidgetItem* item, const QRegularExpression* pattern) {
    const bool signal = item->data(0, kIsSignalRole).toBool();
    if (signal || item->data(0, kObjectRole).isValid()) {
        const bool match =
            kindShown(item) && (pattern == nullptr || pattern->match(item->text(0)).hasMatch());
        item->setHidden(!match);
        return match;
    }
    bool any = false;
    for (int i = 0; i < item->childCount(); ++i)
        any = applyFilter(item->child(i), pattern) || any;
    const bool filtered = pattern != nullptr || kinds_ != kAllKinds;
    // An instance whose objects are not known yet stays: once it is on view they are asked for.
    const QString region = item->data(0, kRegionRole).toString();
    const bool open = live_ && !region.isEmpty() && !regions_.contains(region);
    item->setHidden(filtered && !any && !open);
    if (pattern != nullptr && any)
        item->setExpanded(true);
    return any || open;
}

void ObjectsPane::filterAll() {
    const QString text = filter_->text().trimmed();
    const QRegularExpression pattern = QRegularExpression::fromWildcard(
        text, Qt::CaseInsensitive, QRegularExpression::UnanchoredWildcardConversion);
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        applyFilter(tree_->topLevelItem(i), text.isEmpty() ? nullptr : &pattern);
}

void ObjectsPane::setFilter(const QString& text) {
    if (filter_->text() != text)
        filter_->setText(text); // comes back here
    filterAll();
    scheduleAsking();
}

int ObjectsPane::visibleSignalCount() const {
    int n = 0;
    std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
        if (it->isHidden())
            return;
        if (it->data(0, kIsSignalRole).toBool())
            ++n;
        for (int i = 0; i < it->childCount(); ++i)
            walk(it->child(i));
    };
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        walk(tree_->topLevelItem(i));
    return n;
}

void ObjectsPane::activate(const QStringList& paths) {
    if (!paths.isEmpty())
        emit addToWave(paths);
}

QString ObjectsPane::declarationPathOf(const QTreeWidgetItem* item) const {
    if (item == nullptr)
        return {};
    const QString mem = item->data(0, kMemoryRole).toString();
    if (!mem.isEmpty())
        return mem;
    if (item->data(0, kIsSignalRole).toBool())
        return item->data(0, kPathRole).toString();
    return {};
}

void ObjectsPane::itemDoubleClicked(QTreeWidgetItem* item) {
    const QString path = declarationPathOf(item);
    const QString object = path.isEmpty() ? shellPathOf(item) : QString();
    if (path.isEmpty() && object.isEmpty())
        return; // a scope: the tree expands or collapses it
    if (declarationGate_ && !declarationGate_().isEmpty())
        return;
    if (path.isEmpty())
        emit viewObjectDeclarationRequested(object);
    else
        emit viewDeclarationRequested(path);
}

void ObjectsPane::contextMenuEvent(QContextMenuEvent* e) {
    if (QTreeWidgetItem* item = tree_->itemAt(tree_->viewport()->mapFromGlobal(e->globalPos()));
        item != nullptr && !item->isSelected()) {
        tree_->clearSelection();
        item->setSelected(true);
        tree_->setCurrentItem(item);
    }
    QMenu* menu = createContextMenu();
    menu->exec(e->globalPos());
    delete menu;
}

} // namespace lvd::gui
