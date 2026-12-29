// SPDX-License-Identifier: GPL-3.0-or-later
// The Objects pane with a simulator behind it: objects that are not in the waveform, values, kinds, columns.
#include "app/declaration_locator.hpp"
#include "app/log_names.hpp"
#include "app/objects_pane.hpp"
#include "app/objects_rows.hpp"
#include "app/port_icons.hpp"
#include "sim/parsers/memory_replies.hpp"
#include "sim/value_text.hpp"
#include "wave/signal_mime.hpp"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCollator>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QScrollBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace lvd::gui {

using namespace lvd::wave;
using namespace objects_rows;

namespace {

const QColor kChanged(0xc8, 0x28, 0x28); // as in the Locals pane

struct KindEntry {
    ObjectsPane::KindFilter bit;
    const char* text;
    const char* name;
};
constexpr KindEntry kKindEntries[] = {
    {ObjectsPane::kPorts, QT_TRANSLATE_NOOP("lvd::gui::ObjectsPane", "Ports"), "kindPorts"},
    {ObjectsPane::kSignals, QT_TRANSLATE_NOOP("lvd::gui::ObjectsPane", "Internal signals"), "kindSignals"},
    {ObjectsPane::kGenerics, QT_TRANSLATE_NOOP("lvd::gui::ObjectsPane", "Generics and parameters"),
     "kindGenerics"},
    {ObjectsPane::kConstants, QT_TRANSLATE_NOOP("lvd::gui::ObjectsPane", "Constants and localparams"),
     "kindConstants"},
    {ObjectsPane::kVariables, QT_TRANSLATE_NOOP("lvd::gui::ObjectsPane", "Variables"), "kindVariables"},
};

unsigned kindBit(SimObject::Kind kind) {
    switch (kind) {
    case SimObject::Kind::Generic:
    case SimObject::Kind::Parameter:
        return ObjectsPane::kGenerics;
    case SimObject::Kind::Constant:
    case SimObject::Kind::Localparam:
        return ObjectsPane::kConstants;
    case SimObject::Kind::Variable:
        return ObjectsPane::kVariables;
    case SimObject::Kind::Signal:
    case SimObject::Kind::Other:
        break;
    }
    return ObjectsPane::kSignals;
}

QString typeText(const SimObject& o) {
    if (o.ranges.isEmpty() || o.type.contains(QLatin1Char('['))) // Verilog types show their range already
        return o.type;
    return QStringLiteral("%1(%2)").arg(o.type, o.ranges.join(QStringLiteral(")(")));
}

/// A name of the simulator as it reads in the pane: variables with their process.
QString nameText(const SimObject& o) {
    return o.process.isEmpty() ? o.name : QStringLiteral("%1/%2").arg(o.process, o.name);
}

} // namespace

namespace objects_rows {

bool ObjectsItem::operator<(const QTreeWidgetItem& other) const {
    const QHeaderView* header = treeWidget() != nullptr ? treeWidget()->header() : nullptr;
    const bool descending = header != nullptr && header->sortIndicatorSection() >= 0 &&
                            header->sortIndicatorOrder() == Qt::DescendingOrder;
    const auto group = [](const QTreeWidgetItem& i) {
        return !i.data(0, kIsSignalRole).toBool() && !i.data(0, kObjectRole).isValid() &&
               !i.data(0, kMemoryRole).isValid();
    };
    if (group(*this) != group(other))
        return group(*this) != descending;
    const int column = header != nullptr ? header->sortIndicatorSection() : -1; // -1: order of the source
    if (column >= 0) {
        static const QCollator order = [] {
            QCollator c;
            c.setNumericMode(true);
            c.setCaseSensitivity(Qt::CaseInsensitive);
            return c;
        }();
        const QString a = text(column), b = other.text(column);
        bool okA = false, okB = false;
        const double x = a.toDouble(&okA), y = b.toDouble(&okB);
        if (okA && okB && x != y)
            return x < y;
        if (const int c = order.compare(a, b); c != 0)
            return c < 0;
    }
    return data(0, kOrderRole).toInt() < other.data(0, kOrderRole).toInt();
}

QString regionOf(const WaveStore& store, ScopeId scope) {
    // Scope types as in StructurePane: 10 and 21 are packages, 6 and 15 records.
    const int type = store.scope(scope).type;
    if (type == 10 || type == 21)
        return {};
    QString path = shellPathOfStoreScope(QString::fromStdString(store.scopePath(scope)));
    if ((type == 6 || type == 15) && path.size() > 1)
        path.chop(1);
    return path;
}

} // namespace objects_rows

ObjectsPane::~ObjectsPane() {
    // The tree reports its last scroll range while it is destroyed: it goes while the timer is still there.
    delete tree_;
}

void ObjectsPane::buildLiveUi() {
    filter_->setMinimumWidth(60);
    kindButton_ = new QToolButton(this);
    kindButton_->setObjectName("objectsKinds");
    kindButton_->setPopupMode(QToolButton::InstantPopup);
    kindButton_->setToolTip(tr("Kinds of objects shown"));
    auto* kinds = new QMenu(kindButton_);
    for (const KindEntry& k : kKindEntries) {
        QAction* a = kinds->addAction(tr(k.text));
        a->setObjectName(QLatin1String(k.name));
        a->setCheckable(true);
        a->setData(static_cast<unsigned>(k.bit));
        connect(a, &QAction::triggered, this, [this, bit = static_cast<unsigned>(k.bit)](bool on) {
            setKindFilter(on ? kinds_ | bit : kinds_ & ~bit);
            emit viewSettingsChanged();
        });
    }
    kinds->addSeparator();
    connect(kinds->addAction(tr("All")), &QAction::triggered, this, [this] {
        setKindFilter(kAllKinds);
        emit viewSettingsChanged();
    });
    kindButton_->setMenu(kinds);

    radixButton_ = new QToolButton(this);
    radixButton_->setObjectName("objectsRadix");
    radixButton_->setPopupMode(QToolButton::InstantPopup);
    radixButton_->setToolTip(tr("Radix of the values"));
    auto* radices = new QMenu(radixButton_);
    auto* group = new QActionGroup(radices);
    for (const Radix r : kValueRadices) {
        QAction* a = radices->addAction(valueRadixText(r));
        a->setCheckable(true);
        a->setData(static_cast<int>(r));
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, r] {
            setRadix(r);
            emit viewSettingsChanged();
        });
    }
    radixButton_->setMenu(radices);

    tree_->setColumnCount(kColumnCount);
    tree_->setHeaderLabels({tr("Name"), tr("Type"), tr("Width"), tr("Value"), tr("Kind")});
    QHeaderView* h = tree_->header();
    h->moveSection(h->visualIndex(kValueColumn), 1);
    h->moveSection(h->visualIndex(kKindColumn), 2);
    h->setStretchLastSection(false);
    h->setSectionsClickable(true);
    h->setSectionResizeMode(QHeaderView::Interactive);
    h->setSectionResizeMode(kNameColumn, QHeaderView::Fixed); // see fitNameColumn
    h->setSectionResizeMode(kWidthColumn, QHeaderView::ResizeToContents);
    h->resizeSection(kTypeColumn, 60);
    h->resizeSection(kValueColumn, 90);
    h->resizeSection(kKindColumn, 70);
    connect(h, &QHeaderView::sectionResized, this, [this](int column, int, int) {
        if (column != kNameColumn)
            fitNameColumn();
    });
    // The title sorts: ascending, descending, order of the source. The tree's own sorting would move rows at
    // every value that is set.
    h->setSortIndicatorClearable(true);
    h->setSortIndicatorShown(true);
    h->setSortIndicator(-1, Qt::AscendingOrder);
    connect(h, &QHeaderView::sortIndicatorChanged, this, [this](int column, Qt::SortOrder order) {
        if (column == sortColumn_ && order == sortOrder_)
            return;
        sortColumn_ = column;
        sortOrder_ = order;
        resort();
        emit viewSettingsChanged();
    });
    h->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(h, &QHeaderView::customContextMenuRequested, this, [this, h](const QPoint& at) {
        QMenu menu(this);
        for (int v = 1; v < kColumnCount; ++v) {
            const auto c = static_cast<Column>(h->logicalIndex(v));
            QAction* a = menu.addAction(tree_->headerItem()->text(c));
            a->setCheckable(true);
            a->setChecked(!hiddenColumns_.contains(c));
            a->setEnabled(live_ || (c != kValueColumn && c != kKindColumn));
            connect(a, &QAction::triggered, this, [this, c](bool on) {
                setColumnShown(c, on);
                emit viewSettingsChanged();
            });
        }
        menu.exec(h->mapToGlobal(at));
    });

    connect(tree_, &QTreeWidget::itemExpanded, this, [this] { scheduleAsking(); });
    connect(tree_, &QTreeWidget::itemCollapsed, this, [this] { scheduleAsking(); });
    connect(tree_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { scheduleAsking(); });
    connect(tree_->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this] { scheduleAsking(); });
    askTimer_.setSingleShot(true);
    askTimer_.setInterval(50);
    connect(&askTimer_, &QTimer::timeout, this, &ObjectsPane::askNow);

    auto* top = new QHBoxLayout;
    top->setSpacing(2);
    top->addWidget(filter_, 1);
    top->addWidget(kindButton_);
    top->addWidget(radixButton_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    layout->addLayout(top);
    layout->addWidget(tree_, 1);
    updateFilterButtons();
    setLiveObjects(false);
}

void ObjectsPane::fitNameColumn() {
    // The names take the room the other columns leave, but never so little that a nested name is cut to
    // nothing: a narrow pane scrolls sideways instead.
    constexpr int kLeastNameWidth = 160;
    QHeaderView* h = tree_->header();
    int others = 0;
    for (int c = 0; c < h->count(); ++c)
        if (c != kNameColumn)
            others += h->sectionSize(c);
    h->resizeSection(kNameColumn, std::max(kLeastNameWidth, tree_->viewport()->width() - others));
}

void ObjectsPane::updateFilterButtons() {
    for (QAction* a : kindButton_->menu()->actions())
        if (a->isCheckable())
            a->setChecked((kinds_ & a->data().toUInt()) != 0);
    kindButton_->setText(kinds_ == kAllKinds ? tr("All kinds") : tr("Some kinds"));
    for (QAction* a : radixButton_->menu()->actions())
        a->setChecked(a->data().toInt() == static_cast<int>(radix_));
    radixButton_->setText(radix_ == Radix::Default ? tr("Radix") : valueRadixText(radix_));
}

void ObjectsPane::setLiveObjects(bool available) {
    live_ = available;
    regions_.clear();
    filter_->setPlaceholderText(live_ ? tr("Filter objects (* and ? allowed)")
                                      : tr("Filter signals (* and ? allowed)"));
    radixButton_->setVisible(live_);
    for (int c = 1; c < kColumnCount; ++c)
        tree_->setColumnHidden(c, !columnShown(static_cast<Column>(c)));
    rebuild();
}

void ObjectsPane::setPaused(bool paused) {
    paused_ = paused;
    if (!paused)
        scheduleAsking();
}

void ObjectsPane::valuesOutdated() {
    ++valuesSerial_;
    for (Region& r : regions_)
        r.asked = false;
    askNow();
}

void ObjectsPane::scheduleAsking() {
    if (live_ && !paused_ && !askTimer_.isActive())
        askTimer_.start();
}

void ObjectsPane::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    scheduleAsking();
}

QStringList ObjectsPane::regionsOnView() const {
    QStringList out;
    for (auto it = regionItems_.constBegin(); it != regionItems_.constEnd(); ++it)
        if (it.value() == nullptr)
            out << it.key(); // the selected instance: its objects show without scrolling to them
    const int bottom = tree_->viewport()->height();
    for (QTreeWidgetItem* item = tree_->itemAt(QPoint(0, 0)); item != nullptr;
         item = tree_->itemBelow(item)) {
        if (tree_->visualItemRect(item).top() > bottom)
            break;
        // The row of an open instance, or the instance a row belongs to.
        const QTreeWidgetItem* owner = item;
        while (owner != nullptr && !owner->data(0, kRegionRole).isValid())
            owner = owner->parent();
        if (owner == nullptr || (owner == item && !item->isExpanded() && item->childCount() > 0))
            continue;
        const QString region = owner->data(0, kRegionRole).toString();
        if (!out.contains(region))
            out << region;
    }
    return out;
}

void ObjectsPane::askNow() {
    askTimer_.stop();
    if (!live_ || paused_ || store_ == nullptr || !isVisible())
        return;
    for (const QString& region : regionsOnView()) {
        const auto known = regions_.constFind(region);
        if (known != regions_.constEnd() && (known->asked || known->serial == valuesSerial_))
            continue;
        const bool first = known == regions_.constEnd() || known->serial < 0;
        if (known == regions_.constEnd())
            regions_.insert(region, {});
        regions_[region].asked = true;
        if (first)
            emit regionWanted(region);
        else if (!regions_[region].objects.isEmpty())
            emit valuesWanted(region);
    }
}

void ObjectsPane::setRegionFailed(const QString& region) {
    if (const auto it = regions_.find(region); it != regions_.end())
        it->serial = it->objects.isEmpty() ? -1 : valuesSerial_; // what was never known is asked for again
    filterAll();
}

void ObjectsPane::setRegionObjects(const QString& region, const QVector<SimObject>& objects) {
    Region r;
    r.objects = objects;
    r.serial = valuesSerial_;
    regions_.insert(region, r);
    if (!regionItems_.contains(region))
        return; // another instance was selected meanwhile
    attachRegion(region);
    filterAll();
    resort();
    scheduleAsking();
}

void ObjectsPane::attachRegion(const QString& region) {
    if (regionRows_.contains(region)) { // asked again: the rows made for it before go
        for (QTreeWidgetItem* row : regionRows_.take(region))
            if (row != nullptr && row->data(0, kObjectRole).isValid()) {
                const QString path = comparablePath(row->data(0, kRowRole).toString());
                byObjectPath_.remove(comparablePath(row->data(0, kShellRole).toString()));
                if (byShellPath_.value(path) == row)
                    byShellPath_.remove(path);
                if (byFoldedPath_.value(path.toLower()) == row)
                    byFoldedPath_.remove(path.toLower());
                delete row;
            }
    }
    QTreeWidgetItem* parent = regionItems_.value(region);
    QVector<QTreeWidgetItem*> rows;
    QList<QTreeWidgetItem*> added;
    const Region& r = regions_[region];
    // Every object has a row of its own. One of the waveform takes the first object of its path; the next one
    // with the same path (elements of an array of records, Verilog names that differ in case) gets another
    // row.
    QSet<const QTreeWidgetItem*> taken;
    QSet<QString> all, seen;
    const auto rowPath = [&region](const SimObject& o) {
        return o.inside.isEmpty() ? o.path : region + o.inside;
    };
    const auto pathOfRow = [this](const QTreeWidgetItem* item) {
        const QString p = item->data(0, kRowRole).toString();
        return p.isEmpty() ? shellPathOf(item) : p;
    };
    for (const SimObject& o : r.objects)
        all.insert(comparablePath(rowPath(o)));
    for (const SimObject& o : r.objects) {
        const QString key = comparablePath(rowPath(o));
        const QString object = comparablePath(o.path);
        QTreeWidgetItem* known = byShellPath_.value(key);
        if (known == nullptr) { // the row of a name that differs in case, unless that is another object
            known = byFoldedPath_.value(key.toLower());
            if (known != nullptr && all.contains(comparablePath(pathOfRow(known))))
                known = nullptr;
        }
        if (seen.contains(object))
            ambiguous_.insert(o.path);
        seen.insert(object);
        QTreeWidgetItem* item = known;
        if (item != nullptr && (item->data(0, kObjectRole).isValid() || taken.contains(item)))
            item = nullptr;
        if (item == nullptr) {
            item = new ObjectsItem;
            item->setText(kNameColumn, nameText(o));
            item->setText(kWidthColumn, o.width > 0 ? QString::number(o.width) : QString());
            item->setData(0, kObjectRole, static_cast<int>(o.kind));
            item->setData(0, kShellRole, o.path);
            item->setData(0, kArrayRole, mayBeMemory(o));
            item->setData(0, kModeRole, static_cast<int>(o.mode));
            item->setData(0, kOrderRole, nextOrder_++);
            item->setIcon(0, o.isSignal() ? portModeIcon(o.mode) : objectKindIcon(o.kind));
            if (known == nullptr)
                insertRow(rowPath(o), item);
            added << item;
        } else {
            item->setData(0, kShellRole, o.path); // as the simulator spells it
        }
        item->setData(0, kRowRole, rowPath(o));
        if (!byObjectPath_.contains(object))
            byObjectPath_.insert(object, item);
        if (known == item && item->data(0, kIsSignalRole).toBool() && o.mode != PortMode::Unknown) {
            applyMode(item, o.mode);
        }
        item->setText(kTypeColumn, typeText(o));
        QString kind = o.isSignal() ? portModeText(o.mode) : simObjectKindName(o.kind);
        if (o.shared)
            kind = tr("shared variable");
        item->setText(kKindColumn, kind);
        QString tip = QStringLiteral("%1: %2, %3").arg(o.path, kind, typeText(o));
        if (o.isSignal() && item->data(0, kObjectRole).isValid())
            tip += tr("\nnot recorded in the waveform");
        item->setData(0, kTipRole, tip);
        rows << item;
        taken.insert(item);
    }
    if (parent != nullptr)
        parent->addChildren(added);
    else
        tree_->addTopLevelItems(added);
    regionRows_.insert(region, rows);
    showValues(region);
}

bool ObjectsPane::setRegionValues(const QString& region, const QVector<std::optional<QString>>& values) {
    const auto it = regions_.find(region);
    if (it == regions_.end())
        return true;
    if (it->objects.size() != values.size()) {
        regions_.erase(it);
        scheduleAsking();
        return false;
    }
    it->changed.clear();
    for (int i = 0; i < values.size(); ++i) {
        if (it->objects[i].value != values[i])
            it->changed.insert(i);
        it->objects[i].value = values[i];
    }
    it->serial = valuesSerial_;
    it->asked = false;
    if (regionRows_.contains(region)) {
        showValues(region);
        if (sortColumn_ == kValueColumn)
            resort();
    }
    return true;
}

void ObjectsPane::showValues(const QString& region) {
    const Region r = regions_.value(region);
    const QVector<QTreeWidgetItem*> rows = regionRows_.value(region);
    if (rows.size() != r.objects.size())
        return; // forgotten: the objects are asked for again
    tree_->setUpdatesEnabled(false);
    for (int i = 0; i < rows.size(); ++i)
        showValue(rows[i], r.objects[i], r.changed.contains(i));
    tree_->setUpdatesEnabled(true);
}

void ObjectsPane::showValue(QTreeWidgetItem* item, const SimObject& o, bool changed) {
    const QString text = o.value ? valueInRadix(*o.value, o.type, radix_) : tr("(not available)");
    if (item->text(kValueColumn) != text)
        item->setText(kValueColumn, text);
    if (changed != item->font(kValueColumn).bold() || !o.value) {
        QFont f = tree_->font();
        f.setBold(changed);
        item->setFont(kValueColumn, f);
        item->setForeground(kValueColumn, changed   ? QBrush(kChanged)
                                          : o.value ? QBrush()
                                                    : palette().brush(QPalette::Disabled, QPalette::Text));
    }
    constexpr int kTipLength = 400;
    const QString tip = item->data(0, kTipRole).toString() + QLatin1Char('\n') +
                        (o.value ? valueWithReadings(*o.value).left(kTipLength)
                                 : tr("The simulator cannot show values of this type"));
    for (int c = 0; c < kColumnCount; ++c)
        item->setToolTip(c, tip);
}

void ObjectsPane::setRadix(Radix radix) {
    radix_ = radix;
    updateFilterButtons();
    for (auto it = regionRows_.constBegin(); it != regionRows_.constEnd(); ++it)
        showValues(it.key());
    if (sortColumn_ == kValueColumn)
        resort();
}

void ObjectsPane::setKindFilter(unsigned kinds) {
    kinds_ = kinds & kAllKinds;
    updateFilterButtons();
    filterAll();
    scheduleAsking();
}

bool ObjectsPane::kindShown(const QTreeWidgetItem* item) const {
    if (kinds_ == kAllKinds)
        return true;
    if (const QVariant kind = item->data(0, kObjectRole);
        kind.isValid() && kind.toInt() != static_cast<int>(SimObject::Kind::Signal))
        return (kinds_ & kindBit(static_cast<SimObject::Kind>(kind.toInt()))) != 0;
    const auto mode = static_cast<PortMode>(item->data(0, kModeRole).toInt());
    return (kinds_ & (mode == PortMode::Internal || mode == PortMode::Unknown ? kSignals : kPorts)) != 0;
}

void ObjectsPane::setColumnShown(Column column, bool shown) {
    if (column == kNameColumn)
        return;
    if (shown)
        hiddenColumns_.remove(column);
    else
        hiddenColumns_.insert(column);
    tree_->setColumnHidden(column, !columnShown(column));
}

bool ObjectsPane::columnShown(Column column) const {
    // Without the simulator's objects the pane has names, types and widths only.
    return !hiddenColumns_.contains(column) && (live_ || (column != kValueColumn && column != kKindColumn));
}

void ObjectsPane::sortBy(int column, Qt::SortOrder order) {
    tree_->header()->setSortIndicator(column, order); // sortIndicatorChanged does the rest
}

void ObjectsPane::resort() {
    // Column -1 cannot be sorted by; the invisible root sorts its children by ObjectsItem::operator<, which
    // then compares the creation order.
    tree_->invisibleRootItem()->sortChildren(std::max(0, sortColumn_),
                                             sortColumn_ < 0 ? Qt::AscendingOrder : sortOrder_);
}

QVariantMap ObjectsPane::viewSettings() const {
    QVariantList hidden;
    for (int c = 1; c < kColumnCount; ++c)
        if (hiddenColumns_.contains(c))
            hidden << c;
    return {{"hidden", hidden},
            {"sort", sortColumn_},
            {"descending", sortOrder_ == Qt::DescendingOrder},
            {"kinds", kinds_},
            {"radix", QString::fromLatin1(radixName(radix_))}};
}

void ObjectsPane::applyViewSettings(const QVariantMap& s) {
    if (s.isEmpty())
        return;
    const QVariantList hidden = s.value("hidden").toList();
    for (int c = 1; c < kColumnCount; ++c)
        setColumnShown(
            static_cast<Column>(c),
            !std::any_of(hidden.begin(), hidden.end(), [c](const QVariant& v) { return v.toInt() == c; }));
    const int column = s.value("sort", -1).toInt();
    sortBy(column < kColumnCount ? column : -1,
           s.value("descending").toBool() ? Qt::DescendingOrder : Qt::AscendingOrder);
    setKindFilter(s.value("kinds", static_cast<unsigned>(kAllKinds)).toUInt());
    Radix r = Radix::Default;
    if (parseRadix(s.value("radix").toString().toStdString(), r))
        setRadix(r);
}

void ObjectsPane::insertRow(const QString& shellPath, QTreeWidgetItem* item) {
    const QString key = comparablePath(shellPath);
    byShellPath_.insert(key, item);
    if (const QString folded = key.toLower(); !byFoldedPath_.contains(folded))
        byFoldedPath_.insert(folded, item);
}

QTreeWidgetItem* ObjectsPane::rowOf(const QString& shellPath) const {
    const QString key = comparablePath(shellPath);
    if (QTreeWidgetItem* row = byObjectPath_.value(key))
        return row;
    if (QTreeWidgetItem* row = byShellPath_.value(key))
        return row;
    return byFoldedPath_.value(key.toLower());
}

QTreeWidgetItem* ObjectsPane::itemOfObject(const QString& shellPath) const {
    return rowOf(shellPath);
}

QString ObjectsPane::valueOf(const QString& shellPath) const {
    const QTreeWidgetItem* item = itemOfObject(shellPath);
    return item == nullptr ? QString() : item->text(kValueColumn);
}

QStringList ObjectsPane::changedObjects() const {
    QStringList out;
    for (auto it = regionRows_.constBegin(); it != regionRows_.constEnd(); ++it)
        for (const int i : regions_.value(it.key()).changed)
            out << regions_.value(it.key()).objects.at(i).path;
    out.sort();
    return out;
}

QString ObjectsPane::shellPathOf(const QTreeWidgetItem* item) const {
    if (item == nullptr)
        return {};
    if (const QString p = item->data(0, kShellRole).toString(); !p.isEmpty())
        return p;
    const QString stored = declarationPathOf(item);
    if (stored.isEmpty())
        return {};
    // A word of a memory keeps its index.
    const bool word = item->parent() != nullptr && item->parent()->data(0, kMemoryRole).isValid();
    return word ? shellElementOfStoreSignal(stored).path : shellPathOfStoreSignal(stored);
}

QStringList ObjectsPane::selectedShellPaths(bool signalsOnly) const {
    QStringList out;
    for (const QTreeWidgetItem* it : tree_->selectedItems()) {
        const QVariant kind = it->data(0, kObjectRole);
        if (signalsOnly && kind.isValid() && kind.toInt() != static_cast<int>(SimObject::Kind::Signal))
            continue;
        QStringList part;
        if (signalsOnly && shellPathOf(it).isEmpty())
            continue; // an instance is not forced as a whole
        collect(it, part, true);
        for (const QString& p : part)
            if (!out.contains(p))
                out << p;
    }
    return out;
}

QMenu* ObjectsPane::createContextMenu() {
    auto* menu = new QMenu(this);
    menu->setObjectName("objectsContextMenu");
    menu->setToolTipsVisible(true); // the reasons of the disabled entries
    const auto add = [menu](const QString& text, const char* name, const QString& whyNot) {
        QAction* a = menu->addAction(text);
        a->setObjectName(QLatin1String(name));
        a->setEnabled(whyNot.isEmpty());
        a->setToolTip(whyNot);
        return a;
    };
    const QTreeWidgetItem* current = tree_->currentItem();
    const QStringList selected = selectedSignalPaths();
    const QString declPath = declarationPathOf(current);
    const QString objectPath = shellPathOf(current);
    const QStringList objects = selectedShellPaths(false);
    const auto shared = [this](const QStringList& paths) {
        return std::any_of(paths.begin(), paths.end(),
                           [this](const QString& p) { return ambiguous_.contains(p); });
    };
    const QString several = tr("Several objects have this path in the simulator: it cannot tell them apart");

    QString why = declarationGate_ ? declarationGate_() : QString();
    if (declPath.isEmpty() && objectPath.isEmpty())
        why = tr("Select a signal");
    connect(add(tr("View Declaration"), "viewDeclaration", why), &QAction::triggered, this,
            [this, declPath, objectPath] {
                if (declPath.isEmpty())
                    emit viewObjectDeclarationRequested(objectPath);
                else
                    emit viewDeclarationRequested(declPath);
            });
    menu->addSeparator();

    const QVariant kind = current != nullptr ? current->data(0, kObjectRole) : QVariant();
    const bool unrecorded = kind.isValid() && kind.toInt() == static_cast<int>(SimObject::Kind::Signal);
    const QString noWave =
        !selected.isEmpty() ? QString()
        : unrecorded        ? tr("This signal is not in the waveform. Add to Memory shows what an "
                                        "array of words holds now; Simulation > Record memories "
                                        "records those that are not too large")
        : kind.isValid()    ? tr("Only signals are recorded in the waveform; add this to Watch")
                            : tr("Select a signal");
    connect(add(tr("Add to Wave"), "addToWave", noWave), &QAction::triggered, this,
            [this] { activate(selectedSignalPaths()); });
    connect(add(tr("Add to List"), "addToList", noWave), &QAction::triggered, this, [this] {
        const QStringList paths = selectedSignalPaths();
        if (!paths.isEmpty())
            emit addToList(paths);
    });
    QString mem = currentMemoryPath();
    if (mem.isEmpty() && current != nullptr && current->data(0, kArrayRole).toBool())
        mem = objectPath; // not in the waveform: the Memory window reads it from the simulator
    if (logGate_) {
        bool on = false, off = false;
        for (const QString& p : selected) {
            const auto id = store_ != nullptr ? store_->findSignal(p.toStdString()) : lvd::wave::kNoSignal;
            if (id != lvd::wave::kNoSignal)
                (store_->recording(id) ? on : off) = true;
        }
        addLogActions(menu, noWave.isEmpty() ? logGate_() : noWave, on, off,
                      [this, selected](bool start) { emit logRequested(selected, start); });
    }
    QAction* open = add(tr("Add to Memory"), "openMemory",
                        mem.isEmpty() ? tr("Only for memories (arrays of words)") : QString());
    if (!mem.isEmpty())
        open->setToolTip(tr("Show %1 in the Memory window").arg(mem));
    connect(open, &QAction::triggered, this, [this, mem] { emit openMemory(mem); });
    connect(add(tr("Add to Watch"), "addToWatch",
                objects.isEmpty() ? tr("Select an object")
                : shared(objects) ? several
                                  : QString()),
            &QAction::triggered, this, [this, objects] { emit addToWatch(objects); });
    menu->addSeparator();

    const QStringList forced = selectedShellPaths(true);
    const QString gate = forceGate_ ? forceGate_() : tr("Needs a running simulation");
    const QString one = forced.size() == 1 ? forced.first() : QString();
    const QString noForce = forced.isEmpty() ? tr("Only signals can be forced")
                            : shared(forced) ? several
                            : one.isEmpty()  ? tr("Select one signal")
                                             : gate;
    connect(add(tr("Force..."), "force", noForce), &QAction::triggered, this,
            [this, one] { emit forceRequested(one); });
    const QTreeWidgetItem* row = one.isEmpty() ? nullptr : itemOfObject(one);
    const bool wide =
        row != nullptr && row->text(kWidthColumn) != QLatin1String("1") && !row->text(kWidthColumn).isEmpty();
    connect(
        add(tr("Clock..."), "clock", noForce.isEmpty() && wide ? tr("Only for signals of one bit") : noForce),
        &QAction::triggered, this, [this, one] { emit clockRequested(one); });
    connect(add(tr("Release"), "release",
                forced.isEmpty() ? tr("Only signals can be forced")
                : shared(forced) ? several
                                 : gate),
            &QAction::triggered, this, [this, forced] { emit releaseRequested(forced); });
    menu->addSeparator();

    const QString path = !declPath.isEmpty() ? addWavePathFromStorePath(declPath) : objectPath;
    QAction* copy = add(tr("Copy Path"), "copyPath", {});
    copy->setEnabled(!selected.isEmpty() || !path.isEmpty());
    connect(copy, &QAction::triggered, this, [this, path] {
        QStringList paths;
        for (const QTreeWidgetItem* it : tree_->selectedItems()) {
            const QString d = declarationPathOf(it);
            const QString p = d.isEmpty() ? shellPathOf(it) : addWavePathFromStorePath(d);
            if (!p.isEmpty() && !paths.contains(p))
                paths << p;
        }
        if (paths.isEmpty() && !path.isEmpty())
            paths << path;
        QApplication::clipboard()->setText(paths.join(QLatin1Char('\n')));
    });
    menu->addSeparator();
    connect(menu->addAction(tr("Expand all")), &QAction::triggered, tree_, &QTreeWidget::expandAll);
    connect(menu->addAction(tr("Collapse all")), &QAction::triggered, tree_, &QTreeWidget::collapseAll);
    return menu;
}

} // namespace lvd::gui
