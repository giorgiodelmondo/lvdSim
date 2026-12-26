// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/watch_pane.hpp"

#include "sim/value_text.hpp"

#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QShortcut>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace lvd::gui {

using lvd::wave::Radix;

namespace {
enum Column { kPath, kValue, kRadix, kType, kColumns };
const QColor kChanged(0xc8, 0x28, 0x28); // as in the Locals pane
} // namespace

WatchPane::WatchPane(QWidget* parent)
    : QWidget(parent) {
    tree_ = new QTreeWidget(this);
    tree_->setRootIsDecorated(false);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setHeaderLabels({tr("Object"), tr("Value"), tr("Radix"), tr("Type")});
    tree_->header()->resizeSection(kPath, 150);
    tree_->header()->resizeSection(kValue, 130);
    tree_->header()->resizeSection(kRadix, 70);

    path_ = new QLineEdit(this);
    path_->setPlaceholderText(tr("Add a path, for example /dut/count or /dut/mem(3)"));
    path_->setClearButtonEnabled(true);
    connect(path_, &QLineEdit::returnPressed, this, [this] { submitPath(); });

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(2);
    layout->addWidget(tree_, 1);
    layout->addWidget(path_);

    auto* del = new QShortcut(QKeySequence::Delete, tree_);
    del->setContext(Qt::WidgetShortcut);
    connect(del, &QShortcut::activated, this, &WatchPane::removeSelected);
}

int WatchPane::indexOf(const QString& path) const {
    for (int i = 0; i < items_.size(); ++i)
        if (items_[i].path == path)
            return i;
    return -1;
}

int WatchPane::addPaths(const QStringList& paths) {
    int added = 0;
    for (const QString& p : paths) {
        if (p.isEmpty() || indexOf(p) >= 0)
            continue;
        Item item;
        item.path = p;
        items_.push_back(item);
        ++added;
    }
    if (added > 0) {
        rebuild();
        emit itemsChanged();
        emit valuesWanted();
    }
    return added;
}

bool WatchPane::submitPath() {
    QString p = path_->text().trimmed();
    if (p.isEmpty())
        return false;
    if (!p.startsWith(QLatin1Char('/')))
        p.prepend(QLatin1Char('/'));
    if (addPaths({p}) == 0) {
        QToolTip::showText(path_->mapToGlobal(QPoint(0, -30)), tr("%1 is in the list").arg(p), path_);
        return false;
    }
    path_->clear();
    return true;
}

QVector<int> WatchPane::selectedIndexes() const {
    QVector<int> out;
    for (const QModelIndex& i : tree_->selectionModel()->selectedRows())
        out << i.row();
    std::sort(out.begin(), out.end());
    return out;
}

void WatchPane::removeSelected() {
    const QVector<int> rows = selectedIndexes();
    if (rows.isEmpty())
        return;
    for (auto it = rows.crbegin(); it != rows.crend(); ++it)
        items_.remove(*it);
    rebuild();
    emit itemsChanged();
}

QStringList WatchPane::paths() const {
    QStringList l;
    for (const Item& i : items_)
        l << i.path;
    return l;
}

void WatchPane::setRadixOfSelected(Radix radix) {
    for (const int i : selectedIndexes()) {
        items_[i].radix = radix;
        showItem(i);
    }
    emit itemsChanged();
}

QVector<bool> WatchPane::typesWanted() const {
    QVector<bool> l;
    for (const Item& i : items_)
        l << i.type.isEmpty();
    return l;
}

void WatchPane::setValues(const QStringList& asked, const QVector<WatchedValue>& values) {
    note_.clear();
    for (int i = 0; i < asked.size() && i < values.size(); ++i) {
        const int k = indexOf(asked[i]);
        if (k < 0)
            continue;
        Item& item = items_[k];
        const WatchedValue& v = values[i];
        const bool differs = item.value && v.value && *item.value != *v.value;
        item.changed = differs || (item.changed && item.serial == serial_);
        item.serial = serial_;
        item.value = v.value;
        item.error = v.error;
        if (!v.type.isEmpty())
            item.type = v.type;
        showItem(k);
    }
}

void WatchPane::clearValues(const QString& note) {
    note_ = note;
    for (int i = 0; i < items_.size(); ++i) {
        items_[i].value.reset();
        items_[i].error.clear();
        items_[i].type.clear();
        items_[i].changed = false;
        showItem(i);
    }
}

void WatchPane::rebuild() {
    tree_->clear();
    for (int i = 0; i < items_.size(); ++i) {
        new QTreeWidgetItem(tree_);
        showItem(i);
    }
}

void WatchPane::showItem(int index) {
    const Item& i = items_[index];
    QTreeWidgetItem* row = tree_->topLevelItem(index);
    row->setText(kPath, i.path);
    row->setToolTip(kPath, i.path);
    row->setText(kValue, i.value              ? valueInRadix(*i.value, i.type, i.radix)
                         : !i.error.isEmpty() ? tr("(not available)")
                                              : QString());
    row->setToolTip(kValue, i.value             ? valueWithReadings(*i.value).left(400)
                            : i.error.isEmpty() ? note_
                                                : i.error);
    row->setText(kRadix, valueRadixText(i.radix));
    row->setText(kType, i.type);
    QFont f = tree_->font();
    f.setBold(i.changed);
    row->setFont(kValue, f);
    row->setForeground(kValue, i.changed ? QBrush(kChanged)
                               : i.value ? QBrush()
                                         : palette().brush(QPalette::Disabled, QPalette::Text));
}

QString WatchPane::valueOf(const QString& path) const {
    const int i = indexOf(path);
    return i < 0 ? QString() : tree_->topLevelItem(i)->text(kValue);
}

QStringList WatchPane::changedPaths() const {
    QStringList l;
    for (const Item& i : items_)
        if (i.changed)
            l << i.path;
    return l;
}

QMenu* WatchPane::createContextMenu() {
    auto* menu = new QMenu(this);
    menu->setObjectName("watchContextMenu");
    const QVector<int> rows = selectedIndexes();
    QMenu* radix = menu->addMenu(tr("Radix"));
    radix->setObjectName("watchRadix");
    radix->setEnabled(!rows.isEmpty());
    auto* group = new QActionGroup(radix);
    for (const Radix r : kValueRadices) {
        QAction* a = radix->addAction(valueRadixText(r));
        a->setCheckable(true);
        a->setChecked(rows.size() == 1 && items_[rows.first()].radix == r);
        group->addAction(a);
        connect(a, &QAction::triggered, this, [this, r] { setRadixOfSelected(r); });
    }
    QAction* copy = menu->addAction(tr("Copy Value"));
    copy->setEnabled(rows.size() == 1);
    connect(copy, &QAction::triggered, this, [this, rows] {
        QApplication::clipboard()->setText(tree_->topLevelItem(rows.first())->text(kValue));
    });
    QAction* remove = menu->addAction(tr("Remove"));
    remove->setObjectName("watchRemove");
    remove->setEnabled(!rows.isEmpty());
    connect(remove, &QAction::triggered, this, &WatchPane::removeSelected);
    return menu;
}

void WatchPane::contextMenuEvent(QContextMenuEvent* e) {
    QMenu* menu = createContextMenu();
    menu->exec(e->globalPos());
    delete menu;
}

void WatchPane::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    if (!items_.isEmpty())
        emit valuesWanted();
}

QStringList WatchPane::serialize() const {
    QStringList l;
    for (const Item& i : items_)
        l << QString::fromLatin1(lvd::wave::radixName(i.radix)) + QLatin1Char('|') + i.path;
    return l;
}

void WatchPane::load(const QStringList& entries) {
    items_.clear();
    addEntries(entries);
}

void WatchPane::addEntries(const QStringList& entries) {
    for (const QString& e : entries) {
        const qsizetype bar = e.indexOf(QLatin1Char('|'));
        Item i;
        if (bar <= 0 || !lvd::wave::parseRadix(e.left(bar).toStdString(), i.radix))
            continue;
        i.path = e.mid(bar + 1);
        if (!i.path.isEmpty() && indexOf(i.path) < 0)
            items_.push_back(i);
    }
    rebuild();
}

} // namespace lvd::gui
