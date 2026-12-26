// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/forces_pane.hpp"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace lvd::gui {

ForcesPane::ForcesPane(QWidget* parent)
    : QWidget(parent) {
    tree_ = new QTreeWidget(this);
    tree_->setRootIsDecorated(false);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    tree_->setHeaderLabels({tr("Signal"), tr("Value"), tr("Still to come")});
    tree_->header()->resizeSection(0, 140);
    release_ = new QPushButton(tr("Release"), this);
    release_->setObjectName("releaseForce");
    releaseAll_ = new QPushButton(tr("Release all"), this);
    releaseAll_->setObjectName("releaseAllForces");
    note_ = new QLabel(this);
    auto* row = new QHBoxLayout;
    row->addWidget(note_, 1);
    row->addWidget(release_);
    row->addWidget(releaseAll_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->addWidget(tree_, 1);
    layout->addLayout(row);
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, &ForcesPane::updateButtons);
    connect(release_, &QPushButton::clicked, this, &ForcesPane::releaseSelected);
    connect(releaseAll_, &QPushButton::clicked, this, &ForcesPane::releaseAllRequested);
    setForces({});
}

QString ForcesPane::scheduleText(const ForceInfo& f) {
    QStringList parts;
    constexpr int kShown = 4;
    for (int i = 0; i < f.pending.size() && i < kShown; ++i)
        parts << tr("%1 at %2").arg(f.pending[i].value, formatFemtoseconds(f.pending[i].timeFs));
    if (f.pending.size() > kShown)
        parts << tr("%1 more").arg(f.pending.size() - kShown);
    if (f.repeatFs)
        parts << tr("every %1").arg(formatFemtoseconds(*f.repeatFs));
    if (f.cancelFs)
        parts << tr("until %1").arg(formatFemtoseconds(*f.cancelFs));
    return parts.join(QStringLiteral(", "));
}

void ForcesPane::setForces(const QVector<ForceInfo>& forces) {
    QStringList selected;
    for (const QTreeWidgetItem* i : tree_->selectedItems())
        selected << i->text(0);
    forces_ = forces;
    tree_->clear();
    for (const ForceInfo& f : forces) {
        auto* item = new QTreeWidgetItem(tree_, {f.name, f.value.value_or(tr("(not yet)")), scheduleText(f)});
        for (int c = 0; c < 3; ++c)
            item->setToolTip(c, item->text(c));
        item->setSelected(selected.contains(f.name));
    }
    updateButtons();
}

void ForcesPane::setBlocked(const QString& why) {
    if (blocked_ == why)
        return;
    blocked_ = why;
    updateButtons();
}

void ForcesPane::updateButtons() {
    note_->setText(forces_.isEmpty() ? tr("No signal is forced.") : QString());
    release_->setEnabled(blocked_.isEmpty() && !tree_->selectedItems().isEmpty());
    releaseAll_->setEnabled(blocked_.isEmpty() && !forces_.isEmpty());
    release_->setToolTip(blocked_);
    releaseAll_->setToolTip(blocked_);
}

void ForcesPane::releaseSelected() {
    QStringList l;
    for (const QTreeWidgetItem* i : tree_->selectedItems())
        l << i->text(0);
    if (!l.isEmpty())
        emit releaseRequested(l);
}

} // namespace lvd::gui
