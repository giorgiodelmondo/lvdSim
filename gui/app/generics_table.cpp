// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/generics_table.hpp"

#include <QHeaderView>
#include <QKeyEvent>

#include <algorithm>
#include <text_util.hpp>
#include <utility>

namespace lvd::gui {

namespace scan = lvd::tools::scan;
using lvd::tools::text::lower;

namespace {

/// "/tb/WIDTH" and "WIDTH" both mean a generic of the top level; "/tb/dut/WIDTH" does not.
std::string topLevelName(const std::string& name) {
    if (name.find_first_of("/.") == std::string::npos)
        return lvd::tools::text::lower(name);
    if (name.front() == '/' && std::count(name.begin(), name.end(), '/') == 2 &&
        name.find('.') == std::string::npos)
        return lvd::tools::text::lower(name.substr(name.rfind('/') + 1));
    return {};
}

} // namespace

GenericsTable::GenericsTable(QWidget* parent)
    : QTableWidget(0, 4, parent) {
    setHorizontalHeaderLabels({tr("Name"), tr("Type"), tr("Default"), tr("Value")});
    horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    horizontalHeader()->setStretchLastSection(true);
    verticalHeader()->hide();
    verticalHeader()->setDefaultSectionSize(fontMetrics().lineSpacing() + 10);
    setTabKeyNavigation(false); // Tab leaves the table, the arrow keys move in it
    setSelectionMode(QAbstractItemView::SingleSelection);
    setEditTriggers(QAbstractItemView::AllEditTriggers);
    setAccessibleName(tr("Generics and parameters"));
    connect(this, &QTableWidget::itemChanged, this, [this](QTableWidgetItem* it) {
        if (filling_)
            return;
        check(it->row());
        emit changed();
    });
}

int GenericsTable::rowOf(const std::string& name) const {
    for (std::size_t i = 0; i < rows_.size(); ++i)
        if (rows_[i].declared && lvd::tools::text::lower(rows_[i].decl.name) == lvd::tools::text::lower(name))
            return static_cast<int>(i);
    return -1;
}

void GenericsTable::fillRow(int row, const QString& value) {
    const Row& r = rows_[static_cast<std::size_t>(row)];
    const auto cell = [&](int column, const QString& text, bool editable) {
        auto* it = new QTableWidgetItem(text);
        it->setFlags(editable ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable
                              : Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        setItem(row, column, it);
    };
    cell(NameColumn, QString::fromStdString(r.decl.name), !r.declared);
    cell(TypeColumn, QString::fromStdString(r.decl.type), false);
    cell(DefaultColumn,
         r.declared && r.decl.defaultValue.empty() ? tr("(none)")
                                                   : QString::fromStdString(r.decl.defaultValue),
         false);
    cell(ValueColumn, value, r.editable);
    check(row);
}

void GenericsTable::setDeclared(const std::vector<scan::GenericDecl>& generics, bool editable) {
    // Values of generics that the new unit does not have are dropped; rows made by hand stay.
    auto keep = assignments();
    for (const Row& r : rows_)
        if (r.declared && std::none_of(generics.begin(), generics.end(), [&](const scan::GenericDecl& g) {
                return lvd::tools::text::lower(g.name) == lvd::tools::text::lower(r.decl.name);
            }))
            std::erase_if(keep,
                          [&](const auto& a) { return a.first == r.decl.name || a.first == r.givenName; });
    filling_ = true;
    rows_.clear();
    setRowCount(0);
    for (const scan::GenericDecl& g : generics) {
        Row r;
        r.decl = g;
        r.declared = true;
        r.editable = editable;
        rows_.push_back(std::move(r));
        insertRow(rowCount());
        fillRow(rowCount() - 1, {});
    }
    filling_ = false;
    setAssignments(keep);
    for (const int c : {NameColumn, TypeColumn, DefaultColumn}) {
        resizeColumnToContents(c);
        setColumnWidth(c, std::min(columnWidth(c), fontMetrics().averageCharWidth() * 32));
    }
}

void GenericsTable::setAssignments(const std::vector<std::pair<std::string, std::string>>& assignments) {
    filling_ = true;
    for (std::size_t i = rows_.size(); i-- > 0;) { // rows by hand are built again
        if (rows_[i].declared) {
            rows_[i].givenName.clear();
            item(static_cast<int>(i), ValueColumn)->setText({});
        } else {
            rows_.erase(rows_.begin() + static_cast<std::ptrdiff_t>(i));
            removeRow(static_cast<int>(i));
        }
    }
    for (const auto& [name, value] : assignments) {
        const std::string top = topLevelName(name);
        const int row = top.empty() ? -1 : rowOf(top);
        // "WIDTH" also reaches instances below the top, "/tb/WIDTH" does not: both given are two rows.
        const auto taken = [&] {
            const std::string& given = rows_[static_cast<std::size_t>(row)].givenName;
            return !given.empty() && lvd::tools::text::lower(given) != lvd::tools::text::lower(name);
        };
        if (row >= 0 && rows_[static_cast<std::size_t>(row)].editable && !taken()) {
            Row& r = rows_[static_cast<std::size_t>(row)];
            r.givenName = name;
            item(row, ValueColumn)->setText(QString::fromStdString(scan::genericText(r.decl.kind, value)));
            check(row);
            continue;
        }
        Row r;
        r.decl.name = name;
        rows_.push_back(std::move(r));
        insertRow(rowCount());
        fillRow(rowCount() - 1, QString::fromStdString(value));
    }
    for (int i = 0; i < rowCount(); ++i)
        check(i);
    filling_ = false;
    emit changed();
}

std::vector<std::pair<std::string, std::string>> GenericsTable::assignments() const {
    std::vector<std::pair<std::string, std::string>> out;
    for (int i = 0; i < rowCount(); ++i) {
        const Row& r = rows_[static_cast<std::size_t>(i)];
        const std::string typed = item(i, ValueColumn)->text().toStdString();
        if (typed.empty() || !r.editable)
            continue;
        if (!r.declared) {
            const std::string name = item(i, NameColumn)->text().trimmed().toStdString();
            if (!name.empty())
                out.emplace_back(name, typed);
            continue;
        }
        const scan::GenericWord w = scan::genericWord(r.decl, typed);
        out.emplace_back(r.givenName.empty() ? r.decl.name : r.givenName, w.ok() ? w.value : typed);
    }
    return out;
}

void GenericsTable::check(int row) {
    const Row& r = rows_[static_cast<std::size_t>(row)];
    QTableWidgetItem* it = item(row, ValueColumn);
    if (it == nullptr)
        return;
    const std::string typed = it->text().toStdString();
    QString why;
    if (!r.editable)
        why = tr("nvc cannot change the parameters of a Verilog top level: the default is used");
    else if (!typed.empty() && r.declared)
        why = QString::fromStdString(scan::genericWord(r.decl, typed).error);
    else if (typed.empty() && r.declared && r.decl.defaultValue.empty())
        why = tr("this generic has no default: a value is needed");
    else if (!r.declared && (typed.empty() || item(row, NameColumn)->text().trimmed().isEmpty()))
        why = item(row, NameColumn)->text().trimmed().isEmpty() && typed.empty()
                  ? QString()
                  : tr("a name and a value are needed");
    const bool was = std::exchange(filling_, true);
    it->setToolTip(why);
    it->setForeground(why.isEmpty() || !r.editable ? QBrush() : QBrush(QColor(0xc0, 0x20, 0x20)));
    if (!why.isEmpty() && typed.empty() && r.editable)
        it->setBackground(QColor(0xff, 0xe8, 0xe0));
    else
        it->setBackground(QBrush());
    filling_ = was;
}

QString GenericsTable::problem() const {
    for (int i = 0; i < rowCount(); ++i) {
        const Row& r = rows_[static_cast<std::size_t>(i)];
        const QString why = item(i, ValueColumn)->toolTip();
        if (r.editable && !why.isEmpty())
            return item(i, NameColumn)->text() + QStringLiteral(": ") + why;
    }
    return {};
}

bool GenericsTable::setValue(const QString& name, const QString& text) {
    const int row = rowOf(name.toStdString());
    if (row < 0 || !rows_[static_cast<std::size_t>(row)].editable)
        return false;
    item(row, ValueColumn)->setText(text);
    return true;
}

QString GenericsTable::value(const QString& name) const {
    for (int i = 0; i < rowCount(); ++i)
        if (item(i, NameColumn)->text().compare(name, Qt::CaseInsensitive) == 0)
            return item(i, ValueColumn)->text();
    return {};
}

void GenericsTable::addRow() {
    const bool was = std::exchange(filling_, true);
    rows_.push_back({});
    insertRow(rowCount());
    fillRow(rowCount() - 1, {});
    filling_ = was;
    setCurrentCell(rowCount() - 1, NameColumn);
    setFocus();
    editItem(item(rowCount() - 1, NameColumn));
}

void GenericsTable::clearCurrent() {
    const int row = currentRow();
    if (row < 0)
        return;
    if (rows_[static_cast<std::size_t>(row)].declared) {
        item(row, ValueColumn)->setText({});
        return;
    }
    rows_.erase(rows_.begin() + row);
    removeRow(row);
    emit changed();
}

} // namespace lvd::gui
