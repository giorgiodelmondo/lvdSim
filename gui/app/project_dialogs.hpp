// SPDX-License-Identifier: GPL-3.0-or-later
// The dialogs that edit an open project: options of files, a library, a test, the project itself. Each works
// on the ProjectSession when it is accepted and changes only what the user changed.
#pragma once

#include <QDialog>
#include <QVector>

#include <functional>
#include <project.hpp>
#include <utility>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QVBoxLayout;

namespace lvd::gui {

class CheckList;
class GenericsTable;
class LinesEdit;
class PathEdit;
class ProjectSession;

/// The common part: a scrolling page, a line that says what is wrong, OK and Cancel.
class ProjectDialog : public QDialog {
    Q_OBJECT
public:
    /// Why OK is disabled; empty when it is not.
    virtual QString problem() const { return {}; }
    QPushButton* okButton() const noexcept { return ok_; }

protected:
    ProjectDialog(ProjectSession* session, const QString& title, QWidget* parent);
    /// To be called at the end of the constructor.
    void finish(QWidget* page, int columns, int lines);
    void refresh();
    /// Puts the changes into the session; false (with the session's error) when it refuses.
    virtual bool apply() = 0;
    ProjectSession* session_;

private:
    QVBoxLayout* top_ = nullptr;
    QLabel* problem_ = nullptr;
    QPushButton* ok_ = nullptr;
};

/// Options of one or several source files. A field that differs between the files says so and is left alone
/// unless it is changed.
class FileOptionsDialog : public ProjectDialog {
    Q_OBJECT
public:
    FileOptionsDialog(ProjectSession* session, const QVector<std::pair<int, int>>& files,
                      QWidget* parent = nullptr);
    QString problem() const override;
    QComboBox* language() const noexcept { return language_; }
    QComboBox* standard() const noexcept { return std_; }
    QCheckBox* relaxed() const noexcept { return relaxed_; }
    LinesEdit* defines() const noexcept { return defines_; }
    LinesEdit* includeFolders() const noexcept { return incdirs_; }

protected:
    bool apply() override;

private:
    QVector<std::pair<int, int>> files_;
    QComboBox* language_ = nullptr;
    QComboBox* std_ = nullptr;
    QCheckBox* relaxed_ = nullptr;
    LinesEdit* defines_ = nullptr;
    LinesEdit* incdirs_ = nullptr;
    bool definesDiffer_ = false, incdirsDiffer_ = false;
};

/// Name and folder of a library; `library` -1 adds one.
class ProjectLibraryDialog : public ProjectDialog {
    Q_OBJECT
public:
    ProjectLibraryDialog(ProjectSession* session, int library, QWidget* parent = nullptr);
    QString problem() const override;
    QLineEdit* nameEdit() const noexcept { return name_; }
    PathEdit* folder() const noexcept { return folder_; }

protected:
    bool apply() override;

private:
    int library_;
    QLineEdit* name_ = nullptr;
    PathEdit* folder_ = nullptr;
};

/// A test of the regression; `test` -1 adds one.
class TestDialog : public ProjectDialog {
    Q_OBJECT
public:
    TestDialog(ProjectSession* session, int test, QWidget* parent = nullptr);
    QString problem() const override;
    lvd::tools::proj::Test test() const;
    QLineEdit* nameEdit() const noexcept { return name_; }
    QComboBox* top() const noexcept { return top_; }
    GenericsTable* generics() const noexcept { return generics_; }
    QLineEdit* seeds() const noexcept { return seeds_; }
    QLineEdit* seedGeneric() const noexcept { return seedGeneric_; }
    QSpinBox* timeout() const noexcept { return timeout_; }
    PathEdit* script() const noexcept { return script_; }
    QLineEdit* commands() const noexcept { return commands_; }
    QLineEdit* expect() const noexcept { return expect_; }
    QLineEdit* stopTime() const noexcept { return stopTime_; }

protected:
    bool apply() override;

private:
    void readGenerics();
    int index_;
    lvd::tools::proj::Test before_; ///< keys of the file the dialog does not know stay
    QLineEdit* name_ = nullptr;
    QComboBox* top_ = nullptr;
    GenericsTable* generics_ = nullptr;
    QLabel* genericsNote_ = nullptr;
    QLineEdit* seeds_ = nullptr;
    QLineEdit* seedGeneric_ = nullptr;
    QSpinBox* timeout_ = nullptr;
    PathEdit* script_ = nullptr;
    QLineEdit* commands_ = nullptr;
    QLineEdit* expect_ = nullptr;
    QLineEdit* stopTime_ = nullptr;
    LinesEdit* plusargs_ = nullptr;
    QComboBox* wave_ = nullptr;
    QComboBox* coverage_ = nullptr;
};

/// Name, defaults and folders of the project.
class ProjectSettingsDialog : public ProjectDialog {
    Q_OBJECT
public:
    explicit ProjectSettingsDialog(ProjectSession* session, QWidget* parent = nullptr);
    QString problem() const override;
    lvd::tools::proj::Settings settings() const;
    QLineEdit* nameEdit() const noexcept { return name_; }
    QComboBox* standard() const noexcept { return std_; }
    QSpinBox* timeout() const noexcept { return timeout_; }
    LinesEdit* mappings() const noexcept { return mappings_; }
    QCheckBox* coverage() const noexcept { return coverage_; }

protected:
    bool apply() override;

private:
    QLineEdit* name_ = nullptr;
    QComboBox* std_ = nullptr;
    PathEdit* libraryRoot_ = nullptr;
    LinesEdit* folders_ = nullptr;
    LinesEdit* mappings_ = nullptr;
    QSpinBox* jobs_ = nullptr;
    QSpinBox* timeout_ = nullptr;
    QCheckBox* wave_ = nullptr;
    QCheckBox* coverage_ = nullptr;
    CheckList* kinds_ = nullptr;
    PathEdit* regressionDir_ = nullptr;
};

/// Seeds as typed: "1 2 3", "1, 2", "10-15". False when it is not a list of numbers.
bool parseSeeds(const QString& text, std::vector<std::uint64_t>* seeds);

} // namespace lvd::gui
