// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "app/unit_finder.hpp"

#include <QDialog>
#include <QStringList>

#include <functional>
#include <libraries.hpp>
#include <run_choices.hpp>
#include <vector>

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTabWidget;
class QTimer;
class QTreeWidget;

namespace lvd::gui {

class CheckList;
class GenericsTable;
class LinesEdit;
class PathEdit;

/// Simulation > Start simulation: the design units, their generics and the other choices of a start, with the
/// vsim command they stand for. The dialog runs nothing: it gives the words after `vsim` to its owner.
class StartSimDialog : public QDialog {
    Q_OBJECT
public:
    struct Services {
        std::vector<lvd::tools::LibraryInfo> libraries;
        UnitFinder* finder = nullptr; ///< kinds and generics; without one every unit is listed
        /// Why vsim would refuse these words (empty: it takes them).
        std::function<QString(const QStringList& words)> check;
        /// The words of the last start of these units ({} if they were never started).
        std::function<QStringList(const QString& library, const QStringList& tops)> remembered;
        /// Libraries that are searched without being chosen here (library folders, the open project).
        QStringList alwaysSearched;
    };

    explicit StartSimDialog(Services services, QWidget* parent = nullptr);

    /// Fills every field from the words of an earlier start.
    void setWords(const QStringList& vsimWords);
    /// Other libraries or units to choose from (after a compilation); the choices stay.
    void setLibraries(const std::vector<lvd::tools::LibraryInfo>& libraries,
                      const QStringList& alwaysSearched);
    /// Chooses one unit ("library.unit"), with what was chosen for it the last time.
    void chooseUnit(const QString& designUnit);
    /// The words after `vsim` for what is shown.
    QStringList words() const;
    lvd::tools::SimChoices choices() const;
    /// Why Start is disabled; empty when it is not.
    QString problem() const;
    /// Asks nvc for the unit kinds and the generics now instead of a moment later (tests, screenshots).
    bool settle(int timeoutMs = 30000);

    QComboBox* libraryCombo() const noexcept { return library_; }
    QTreeWidget* unitList() const noexcept { return units_; }
    QLineEdit* unitFilter() const noexcept { return filter_; }
    QLineEdit* topsEdit() const noexcept { return tops_; }
    GenericsTable* generics() const noexcept { return generics_; }
    QTableWidget* sdfTable() const noexcept { return sdf_; }
    QTabWidget* pages() const noexcept { return pages_; }
    QPushButton* startButton() const noexcept { return start_; }
    QPlainTextEdit* command() const noexcept { return command_; }
    QLineEdit* startupEdit() const;
    LinesEdit* plusargs() const noexcept { return plusargs_; }
    QLineEdit* extraEdit() const noexcept { return extra_; }

signals:
    void startRequested(const QStringList& vsimWords);

private:
    QWidget* designPage();
    QWidget* timingPage();
    QWidget* librariesPage();
    QWidget* scriptPage();
    void listUnits();
    void filterUnits();
    void markTops();
    void toggleTop(const QString& unit, bool on);
    void topsEdited();
    void readGenerics();
    void addSdfRow(const lvd::tools::SdfChoice& c);
    void refresh();
    QStringList topNames() const;
    /// A name of the list of top units with its library: the chosen one unless it names another.
    lvd::tools::DesignUnitName topUnit(const QString& top) const;
    /// The name stands for this unit of the chosen library.
    bool isUnit(const QString& top, const QString& unit) const;

    Services services_;
    QTabWidget* pages_ = nullptr;
    QComboBox* library_ = nullptr;
    QLineEdit* filter_ = nullptr;
    QCheckBox* allUnits_ = nullptr;
    QTreeWidget* units_ = nullptr;
    QLineEdit* tops_ = nullptr;
    GenericsTable* generics_ = nullptr;
    QLabel* genericsNote_ = nullptr;
    QTableWidget* sdf_ = nullptr;
    QCheckBox* noTimingChecks_ = nullptr;
    CheckList* searched_ = nullptr;
    QGroupBox* coverage_ = nullptr;
    CheckList* coverageKinds_ = nullptr;
    PathEdit* coverageFile_ = nullptr;
    QCheckBox* memories_ = nullptr;
    QCheckBox* recordAll_ = nullptr;
    PathEdit* startup_ = nullptr;
    LinesEdit* plusargs_ = nullptr;
    QLineEdit* extra_ = nullptr;
    QPlainTextEdit* command_ = nullptr;
    QLabel* problem_ = nullptr;
    QPushButton* start_ = nullptr;
    QTimer* genericsTimer_ = nullptr;
    int genericsAsked_ = 0; ///< answers of earlier questions are dropped
    int kindsAsked_ = 0;
    QStringList genericsFor_;
    bool filling_ = false;
};

} // namespace lvd::gui
