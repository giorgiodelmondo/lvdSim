// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/breakpoint_pane.hpp"

#include <QComboBox>
#include <QContextMenuEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>

namespace lvd::gui {

namespace {

constexpr int kLineRole = Qt::UserRole + 1; // the line of a line breakpoint row (0 for a time row)
constexpr int kFileRole = Qt::UserRole + 2;
constexpr int kKeyRole = Qt::UserRole + 3; // the key of a condition row

QString idsText(const QVector<int>& ids) {
    QStringList l;
    for (int id : ids)
        l << QString::number(id);
    return l.isEmpty() ? QStringLiteral("-") : l.join(QLatin1Char(','));
}

/// The status column of a line breakpoint or a condition.
QTableWidgetItem* statusItem(bool enabled, LineBreakpoint::State state, const QString& note,
                             const QString& active) {
    QString status = active;
    if (!enabled)
        status = BreakpointPane::tr("disabled");
    else if (state == LineBreakpoint::State::Planned)
        status = BreakpointPane::tr("set when a simulation starts");
    else if (state == LineBreakpoint::State::Pending)
        status = BreakpointPane::tr("sending...");
    else if (state == LineBreakpoint::State::Rejected)
        status = BreakpointPane::tr("not set: %1").arg(note);
    auto* st = new QTableWidgetItem(status);
    if (enabled && state == LineBreakpoint::State::Rejected) {
        st->setForeground(QColor(0xb0, 0x30, 0x30));
        st->setToolTip(note);
    }
    return st;
}

} // namespace

BreakpointPane::BreakpointPane(QWidget* parent)
    : QWidget(parent) {
    table_ = new QTableWidget(0, 5, this);
    table_->setHorizontalHeaderLabels(
        {tr("Id"), tr("Time / Line"), tr("Hits"), tr("Status"), tr("Properties")});
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setDefaultSectionSize(qMax(18, fontMetrics().height() + 4));
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->setColumnWidth(1, 170); // "when <condition>"
    table_->setShowGrid(false);
    table_->setToolTip(tr("Time breakpoints stop once at their time. Line breakpoints (set in the Source "
                          "gutter) stop every process that reaches the line; conditions (when) act when they "
                          "become true. The check box enables them."));

    time_ = new QLineEdit(this);
    time_->setPlaceholderText(tr("time"));
    time_->setFixedWidth(90);
    time_->setToolTip(tr("Absolute simulation time, for example 250 or 1.5"));
    unit_ = new QComboBox(this);
    unit_->addItems({"fs", "ps", "ns", "us", "ms"});
    unit_->setCurrentText("ns");
    auto* add = new QPushButton(tr("Add"), this);
    add->setToolTip(tr("Stop the simulation when this time is reached (once)"));
    auto* condition = new QPushButton(tr("Add condition..."), this);
    condition->setObjectName("addCondition");
    condition->setToolTip(tr("End the run, or run commands, when a condition on signals becomes true"));
    properties_ = new QPushButton(tr("Properties..."), this);
    properties_->setObjectName("breakpointProperties");
    delete_ = new QPushButton(tr("Delete"), this);
    deleteAll_ = new QPushButton(tr("Delete all"), this);
    hint_ = new QLabel(this);

    auto* row = new QHBoxLayout;
    row->addWidget(time_);
    row->addWidget(unit_);
    row->addWidget(add);
    row->addWidget(condition);
    row->addStretch(1);
    row->addWidget(properties_);
    row->addWidget(delete_);
    row->addWidget(deleteAll_);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->addWidget(table_, 1);
    layout->addLayout(row);
    layout->addWidget(hint_);

    connect(add, &QPushButton::clicked, this, [this] { submitAdd(); });
    connect(time_, &QLineEdit::returnPressed, this, [this] { submitAdd(); });
    connect(condition, &QPushButton::clicked, this, &BreakpointPane::conditionAddRequested);
    connect(properties_, &QPushButton::clicked, this, &BreakpointPane::requestPropertiesOfSelected);
    connect(delete_, &QPushButton::clicked, this, [this] { requestDeleteSelected(); });
    connect(deleteAll_, &QPushButton::clicked, this, &BreakpointPane::deleteAllRequested);
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this] { updateButtons(); });
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* it) {
        if (rebuilding_ || it->column() != 0)
            return;
        if (const int key = it->data(kKeyRole).toInt(); key > 0) {
            emit conditionEnableRequested(key, it->checkState() == Qt::Checked);
            return;
        }
        if (it->data(kLineRole).toInt() <= 0)
            return;
        emit lineEnableRequested(it->data(kFileRole).toString(), it->data(kLineRole).toInt(),
                                 it->checkState() == Qt::Checked);
    });
    connect(table_, &QTableWidget::cellActivated, this, [this](int r, int) {
        const QTableWidgetItem* it = table_->item(r, 0);
        if (it != nullptr && it->data(kLineRole).toInt() > 0)
            emit lineActivated(it->data(kFileRole).toString(), it->data(kLineRole).toInt());
        else if (it != nullptr && it->data(kKeyRole).toInt() > 0)
            emit conditionPropertiesRequested(it->data(kKeyRole).toInt());
    });
    rebuild();
}

void BreakpointPane::setBreakpoints(const QVector<BreakpointInfo>& breakpoints) {
    breakpoints_ = breakpoints;
    rebuild();
}

void BreakpointPane::setLineBreakpoints(const QVector<LineBreakpoint>& breakpoints) {
    lines_ = breakpoints;
    rebuild();
}

void BreakpointPane::setConditions(const QVector<WhenCondition>& conditions) {
    conditions_ = conditions;
    rebuild();
}

int BreakpointPane::rowOfCondition(int key) const {
    for (int r = 0; r < table_->rowCount(); ++r)
        if (table_->item(r, 0) != nullptr && table_->item(r, 0)->data(kKeyRole).toInt() == key)
            return r;
    return -1;
}

void BreakpointPane::requestPropertiesOfSelected() {
    const int r = selectedRow();
    if (r < 0)
        return;
    const QTableWidgetItem* it = table_->item(r, 0);
    if (const int key = it->data(kKeyRole).toInt(); key > 0)
        emit conditionPropertiesRequested(key);
    else if (const int line = it->data(kLineRole).toInt(); line > 0)
        emit linePropertiesRequested(it->data(kFileRole).toString(), line);
}

QMenu* BreakpointPane::createContextMenu() {
    auto* menu = new QMenu(this);
    menu->setObjectName("breakpointsContextMenu");
    QAction* props = menu->addAction(tr("Properties..."), this, [this] { requestPropertiesOfSelected(); });
    props->setObjectName("breakpointProperties");
    props->setEnabled(properties_->isEnabled());
    props->setToolTip(properties_->toolTip());
    menu->addAction(tr("Delete"), this, [this] { requestDeleteSelected(); })->setEnabled(selectedRow() >= 0);
    menu->addSeparator();
    menu->addAction(tr("Add condition..."), this, [this] { emit conditionAddRequested(); });
    return menu;
}

void BreakpointPane::contextMenuEvent(QContextMenuEvent* e) {
    QMenu* menu = createContextMenu();
    menu->exec(e->globalPos());
    delete menu;
}

void BreakpointPane::rebuild() {
    // Keep the selection on the same breakpoint across a refresh.
    QString selFile;
    int selLine = 0, selId = 0, selKey = 0;
    if (const int r = selectedRow(); r >= 0) {
        selFile = table_->item(r, 0)->data(kFileRole).toString();
        selLine = table_->item(r, 0)->data(kLineRole).toInt();
        selId = table_->item(r, 0)->data(Qt::UserRole).toInt();
        selKey = table_->item(r, 0)->data(kKeyRole).toInt();
    }
    rebuilding_ = true;
    table_->clearSelection();
    const int timeRows = static_cast<int>(breakpoints_.size());
    table_->setRowCount(timeRows + static_cast<int>(lines_.size() + conditions_.size()));
    int select = -1;
    for (int i = 0; i < timeRows; ++i) {
        const BreakpointInfo& b = breakpoints_[i];
        auto* id = new QTableWidgetItem(QString::number(b.id));
        id->setData(Qt::UserRole, b.id);
        id->setData(kLineRole, 0);
        table_->setItem(i, 0, id);
        table_->setItem(i, 1, new QTableWidgetItem(formatFemtoseconds(b.timeFs)));
        table_->setItem(i, 2, new QTableWidgetItem());
        table_->setItem(i, 3, new QTableWidgetItem(tr("time, once")));
        table_->setItem(i, 4, new QTableWidgetItem());
        if (selLine == 0 && selId != 0 && b.id == selId)
            select = i;
    }
    for (int j = 0; j < lines_.size(); ++j) {
        const LineBreakpoint& b = lines_[j];
        const int r = timeRows + j;
        auto* id = new QTableWidgetItem(idsText(b.ids));
        id->setFlags(id->flags() | Qt::ItemIsUserCheckable);
        id->setCheckState(b.enabled ? Qt::Checked : Qt::Unchecked);
        id->setData(Qt::UserRole, 0);
        id->setData(kLineRole, b.line);
        id->setData(kFileRole, b.file);
        id->setToolTip(tr("Enable or disable this line breakpoint"));
        table_->setItem(r, 0, id);
        auto* where =
            new QTableWidgetItem(QStringLiteral("%1:%2").arg(QFileInfo(b.file).fileName()).arg(b.line));
        where->setToolTip(b.file);
        table_->setItem(r, 1, where);
        table_->setItem(r, 2, new QTableWidgetItem(b.hits > 0 ? QString::number(b.hits) : QString()));
        auto* st = statusItem(b.enabled, b.state, b.note, tr("line"));
        table_->setItem(r, 3, st);
        auto* props = new QTableWidgetItem(b.propertiesText());
        props->setToolTip(props->text());
        table_->setItem(r, 4, props);
        if (selLine > 0 && b.line == selLine && sameSourceFile(b.file, selFile))
            select = r;
    }
    for (int j = 0; j < conditions_.size(); ++j) {
        const WhenCondition& c = conditions_[j];
        const int r = timeRows + static_cast<int>(lines_.size()) + j;
        auto* id = new QTableWidgetItem(c.id > 0 ? QString::number(c.id) : QStringLiteral("-"));
        id->setFlags(id->flags() | Qt::ItemIsUserCheckable);
        id->setCheckState(c.enabled ? Qt::Checked : Qt::Unchecked);
        id->setData(Qt::UserRole, 0);
        id->setData(kLineRole, 0);
        id->setData(kKeyRole, c.key);
        id->setToolTip(tr("Enable or disable this condition"));
        table_->setItem(r, 0, id);
        auto* what = new QTableWidgetItem(tr("when %1").arg(c.condition));
        what->setToolTip(c.condition);
        table_->setItem(r, 1, what);
        table_->setItem(r, 2, new QTableWidgetItem(c.hits > 0 ? QString::number(c.hits) : QString()));
        table_->setItem(r, 3, statusItem(c.enabled, c.state, c.note, tr("condition")));
        auto* props = new QTableWidgetItem(c.script.isEmpty() ? tr("ends the run")
                                                              : tr("runs %1").arg(c.script.simplified()));
        props->setToolTip(c.script);
        table_->setItem(r, 4, props);
        if (selKey > 0 && c.key == selKey)
            select = r;
    }
    if (select >= 0)
        table_->selectRow(select);
    rebuilding_ = false;
    updateButtons();
}

int BreakpointPane::rowOfLine(const QString& file, int line) const {
    for (int r = 0; r < table_->rowCount(); ++r) {
        const QTableWidgetItem* it = table_->item(r, 0);
        if (it != nullptr && it->data(kLineRole).toInt() == line &&
            sameSourceFile(it->data(kFileRole).toString(), file))
            return r;
    }
    return -1;
}

int BreakpointPane::selectedRow() const {
    const auto rows = table_->selectionModel()->selectedRows();
    if (rows.isEmpty() || table_->item(rows.first().row(), 0) == nullptr)
        return -1;
    return rows.first().row();
}

void BreakpointPane::updateButtons() {
    deleteAll_->setEnabled(!breakpoints_.isEmpty() || !lines_.isEmpty() || !conditions_.isEmpty());
    const int r = selectedRow();
    const bool time = r >= 0 && table_->item(r, 0)->data(Qt::UserRole).toInt() != 0;
    properties_->setEnabled(r >= 0 && !time);
    properties_->setToolTip(time ? tr("A time breakpoint stops once and has no properties")
                                 : tr("Condition, hit count and commands"));
    delete_->setEnabled(selectedRow() >= 0);
}

int BreakpointPane::selectedId() const {
    const int r = selectedRow();
    if (r < 0)
        return 0;
    return table_->item(r, 0)->data(Qt::UserRole).toInt();
}

void BreakpointPane::setTimeText(const QString& text, const QString& unit) {
    time_->setText(text);
    unit_->setCurrentText(unit);
}

bool BreakpointPane::submitAdd() {
    const QString t = time_->text().trimmed();
    static const QRegularExpression number(QStringLiteral("^([0-9]+\\.?[0-9]*|\\.[0-9]+)$"));
    if (!number.match(t).hasMatch() || t.toDouble() <= 0.0) {
        hint_->setText(tr("Enter a positive time, for example 250"));
        return false;
    }
    hint_->clear();
    emit addRequested(t, unit_->currentText());
    return true;
}

void BreakpointPane::requestDeleteSelected() {
    const int r = selectedRow();
    if (r < 0)
        return;
    const QTableWidgetItem* it = table_->item(r, 0);
    if (const int line = it->data(kLineRole).toInt(); line > 0)
        emit lineDeleteRequested(it->data(kFileRole).toString(), line);
    else if (const int key = it->data(kKeyRole).toInt(); key > 0)
        emit conditionDeleteRequested(key);
    else if (const int id = it->data(Qt::UserRole).toInt(); id != 0)
        emit deleteRequested(id);
}

} // namespace lvd::gui
