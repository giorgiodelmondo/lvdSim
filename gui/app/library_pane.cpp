// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/library_pane.hpp"

#include <QContextMenuEvent>
#include <QHeaderView>
#include <QMenu>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace lvd::gui {

namespace {

constexpr int kUnitRole = Qt::UserRole;     // "library.unit" on unit rows and their architecture rows
constexpr int kArchRole = Qt::UserRole + 1; // the architecture name on architecture rows
constexpr int kLibRole = Qt::UserRole + 2;  // the library name, on every row

} // namespace

LibraryPane::LibraryPane(QWidget* parent)
    : QWidget(parent) {
    tree_ = new QTreeWidget(this);
    tree_->setColumnCount(2);
    tree_->setHeaderLabels({tr("Library / unit"), tr("Details")});
    tree_->setUniformRowHeights(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < tree_->columnCount(); ++c)
        tree_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    // A double click on a unit shows its source, on a library it expands or collapses. It never simulates:
    // that is explicit (context menu "Simulate" or the vsim command).
    tree_->setExpandsOnDoubleClick(false);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this,
            [this](QTreeWidgetItem* item, int) { itemDoubleClicked(item); });
    tree_->setContextMenuPolicy(Qt::NoContextMenu); // the pane's own contextMenuEvent builds the menu

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(tree_);
}

void LibraryPane::setLibraries(const std::vector<lvd::tools::LibraryInfo>& libraries) {
    tree_->clear();
    libraries_ = units_ = 0;

    for (const lvd::tools::LibraryInfo& lib : libraries) {
        auto* libItem = new QTreeWidgetItem(tree_);
        libItem->setText(0, QString::fromStdString(lib.name));
        libItem->setText(1, tr("%n unit(s)", "", static_cast<int>(lib.units.size())));
        libItem->setToolTip(0, QString::fromStdString(lib.path));
        libItem->setData(0, kLibRole, QString::fromStdString(lib.name));
        ++libraries_;

        for (const lvd::tools::LibraryUnit& u : lib.units) {
            const QString id = QString::fromStdString(lib.name + "." + u.name);
            auto* unitItem = new QTreeWidgetItem(libItem);
            unitItem->setText(0, QString::fromStdString(u.name));
            unitItem->setText(1, u.elaborated
                                     ? tr("elaborated")
                                     : (u.architectures.empty() ? tr("entity or package") : tr("entity")));
            unitItem->setData(0, kUnitRole, id);
            unitItem->setData(0, kLibRole, QString::fromStdString(lib.name));
            ++units_;

            for (const std::string& a : u.architectures) {
                auto* archItem = new QTreeWidgetItem(unitItem);
                archItem->setText(0, QString::fromStdString(a));
                archItem->setText(1, tr("architecture"));
                archItem->setData(0, kUnitRole, id);
                archItem->setData(0, kLibRole, QString::fromStdString(lib.name));
                archItem->setData(0, kArchRole, QString::fromStdString(a));
            }
        }
    }
    tree_->expandToDepth(0);
}

void LibraryPane::itemDoubleClicked(QTreeWidgetItem* item) {
    if (item == nullptr)
        return;
    const QString unit = item->data(0, kUnitRole).toString();
    if (unit.isEmpty()) {
        item->setExpanded(!item->isExpanded());
        return;
    }
    const QString arch = item->data(0, kArchRole).toString();
    if (sourceGate_ && !sourceGate_(unit, arch).isEmpty())
        return;
    emit viewSourceRequested(unit, arch);
}

QMenu* LibraryPane::createContextMenu(QTreeWidgetItem* item) {
    auto* menu = new QMenu(this);
    menu->setToolTipsVisible(true); // why an entry is disabled
    menu->setObjectName("libraryContextMenu");
    const QString unit = item ? item->data(0, kUnitRole).toString() : QString();
    const QString arch = item ? item->data(0, kArchRole).toString() : QString();
    QAction* view = menu->addAction(tr("View Source"));
    view->setObjectName("viewSource");
    const QString why = unit.isEmpty() ? tr("Select a design unit")
                        : sourceGate_  ? sourceGate_(unit, arch)
                                       : QString();
    view->setEnabled(why.isEmpty());
    view->setToolTip(why);
    connect(view, &QAction::triggered, this, [this, unit, arch] { emit viewSourceRequested(unit, arch); });
    const QString lib = item ? item->data(0, kLibRole).toString() : QString();
    const QString name = unit.mid(lib.size() + 1); // the name of a library can have dots
    const auto add = [&](const QString& text, const char* action, bool needsUnit) {
        QAction* a = menu->addAction(text);
        a->setObjectName(action);
        const QString key = QString::fromLatin1(action);
        const QString why = needsUnit && unit.isEmpty() ? tr("Select a design unit")
                            : actionGate_               ? actionGate_(key, lib, name)
                                                        : QString();
        a->setEnabled(why.isEmpty());
        a->setToolTip(why);
        connect(a, &QAction::triggered, this,
                [this, key, lib, name] { emit actionRequested(key, lib, name); });
    };
    add(tr("Simulate..."), "simulateWith", true);
    QAction* sim = menu->addAction(tr("Simulate now"));
    sim->setObjectName("simulate");
    sim->setEnabled(!unit.isEmpty());
    connect(sim, &QAction::triggered, this, [this, unit] { emit simulateRequested(unit); });
    add(tr("Compile again"), "recompileUnit", true);
    add(tr("Delete unit"), "deleteUnit", true);
    menu->addSeparator();
    add(tr("Compile files..."), "compileFiles", false);
    add(tr("New library..."), "newLibrary", false);
    add(tr("Map library..."), "mapLibrary", false);
    add(tr("Remove the mapping"), "unmapLibrary", false);
    add(tr("Delete library..."), "deleteLibrary", false);
    menu->addSeparator();
    QAction* refresh = menu->addAction(tr("Refresh"));
    refresh->setObjectName("refresh");
    connect(refresh, &QAction::triggered, this, &LibraryPane::refreshRequested);
    return menu;
}

void LibraryPane::contextMenuEvent(QContextMenuEvent* e) {
    QTreeWidgetItem* item = nullptr;
    QPoint at = e->globalPos();
    if (e->reason() == QContextMenuEvent::Keyboard) { // the menu key is about the current row
        item = tree_->currentItem();
        if (item)
            at = tree_->viewport()->mapToGlobal(tree_->visualItemRect(item).bottomLeft());
    } else {
        item = tree_->itemAt(tree_->viewport()->mapFromGlobal(at));
        if (item)
            tree_->setCurrentItem(item);
    }
    QMenu* menu = createContextMenu(item);
    menu->exec(at);
    delete menu;
}

} // namespace lvd::gui
