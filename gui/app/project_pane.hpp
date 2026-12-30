// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>
#include <QIcon>
#include <QVector>
#include <QWidget>

#include <compile_plan.hpp>
#include <functional>
#include <set>
#include <utility>

class QAction;
class QFrame;
class QLabel;
class QToolBar;
class QTreeWidget;
class QTreeWidgetItem;

namespace lvd::gui {

class ProjectSession;

/// Status icons of the Project and Regression docks, drawn with QPainter (no image files).
enum class StatusIcon { Ok, OutOfDate, Failed, Missing, Busy, Pending, TimedOut };
QIcon statusIcon(StatusIcon kind);

/// The Project dock: a tree of the project's libraries with their source files (in analysis order of the
/// project, with a status icon each) and its tests. A tool bar compiles what is out of date, everything or
/// the selection, adds, removes and reorders what is selected, opens the options of files, libraries, tests
/// and the project, and starts the selected test. A bar tells when the project file was changed by another
/// program.
class ProjectPane : public QWidget {
    Q_OBJECT
public:
    explicit ProjectPane(ProjectSession* session, QWidget* parent = nullptr);

    QTreeWidget* tree() const noexcept { return tree_; }
    QToolBar* toolBar() const noexcept { return toolBar_; }
    /// Rebuilds the tree from the session (keeps the selection where it can).
    void rebuild();
    /// Updates the status column and icons only.
    void updateStatus();

    /// The selected source file as (library, file), or (-1, -1).
    std::pair<int, int> selectedFile() const;
    int selectedLibrary() const; ///< the library of the selected file or library row, -1 if none
    QString selectedTest() const;
    /// Every selected file.
    QVector<std::pair<int, int>> selectedFiles() const;
    bool selectFile(int library, int file);
    bool selectLibrary(int library);
    bool selectTest(const QString& name);

    /// Tool bar actions (by object name: compileOutOfDate, compileAll, compileSelected, addFiles, removeItem,
    /// moveUp, moveDown, editOptions, simulateTest, regressTests) and those of the context menu only
    /// (addLibrary, addTest, projectSettings).
    QAction* action(const QString& objectName) const;

    void setDialogsEnabled(bool on) { dialogs_ = on; }
    /// Opens the options of what is selected: files, a library, a test.
    QDialog* editSelected();
    QDialog* addLibraryDialog();
    QDialog* addTestDialog();
    QDialog* projectSettingsDialog();
    /// Replaces the question before a library is removed (tests).
    void setQuestion(std::function<bool(const QString&)> q) { question_ = std::move(q); }
    /// "changed by another program", with Reload and Keep mine; hidden most of the time.
    QFrame* diskBar() const noexcept { return diskBar_; }

signals:
    void sourceRequested(const QString& file, int line);
    void simulateRequested(const QString& test);
    void regressionRequested(const QStringList& tests);
    void problem(const QString& text); ///< why an analysis did not start

private:
    void addFilesDialog();
    void removeSelected();
    void moveSelected(int delta);
    void compileSelected();
    void compile(lvd::tools::build::Mode mode, const std::set<int>& files = {});
    void updateActions();
    void updateDiskBar();
    int selectedTestIndex() const;

    ProjectSession* session_ = nullptr;
    QTreeWidget* tree_ = nullptr;
    QToolBar* toolBar_ = nullptr;
    QVector<QAction*> menuActions_; ///< in the context menu only
    QFrame* diskBar_ = nullptr;
    QLabel* diskText_ = nullptr;
    std::function<bool(const QString&)> question_;
    bool dialogs_ = true;
};

} // namespace lvd::gui
