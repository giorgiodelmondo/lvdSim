// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QTableWidget>

#include <hdl_generics.hpp>
#include <string>
#include <utility>
#include <vector>

namespace lvd::gui {

/// The generics of the top level: name, type, default and the value to use (empty: the default). Rows for
/// names the source does not declare (a generic of an instance: /tb/dut/WIDTH) are added at the end and keep
/// what the user typed. A value that cannot be given to vsim -g is marked and explained.
class GenericsTable : public QTableWidget {
    Q_OBJECT
public:
    enum Column { NameColumn, TypeColumn, DefaultColumn, ValueColumn };
    explicit GenericsTable(QWidget* parent = nullptr);

    /// The declared generics; values already typed for the same names stay. With editable false (parameters
    /// of a Verilog module, which nvc cannot set) the rows are shown for information only.
    void setDeclared(const std::vector<lvd::tools::scan::GenericDecl>& generics, bool editable = true);
    /// Names and values as vsim -g has them.
    void setAssignments(const std::vector<std::pair<std::string, std::string>>& assignments);
    std::vector<std::pair<std::string, std::string>> assignments() const;
    /// The first value that cannot be used, "WIDTH: a whole number is needed ..."; empty when all can.
    QString problem() const;

    /// What is typed as the value of a declared generic (tests; the user types into the cell).
    bool setValue(const QString& name, const QString& text);
    QString value(const QString& name) const;
    /// A new row for a name the source does not declare, ready for typing.
    void addRow();
    /// Removes the current row when it is not a declared generic, else clears its value.
    void clearCurrent();

signals:
    void changed();

private:
    struct Row {
        lvd::tools::scan::GenericDecl decl;
        bool declared = false;
        bool editable = true;
        std::string givenName; ///< the name as it was in the assignment, for example /tb/WIDTH
    };
    void fillRow(int row, const QString& value);
    int rowOf(const std::string& name) const;
    void check(int row);

    std::vector<Row> rows_;
    bool filling_ = false;
};

} // namespace lvd::gui
