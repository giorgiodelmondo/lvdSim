// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>
#include <QStringList>

#include <run_choices.hpp>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;

namespace lvd::gui {

class CheckList;
class LinesEdit;

/// Tools > Compile files: VHDL, Verilog and SystemVerilog files in the order they are compiled, the library
/// they go into and the usual options, with the vcom and vlog commands they stand for. The dialog runs
/// nothing: its owner gets the choices and tells it how the compilation went. It stays open for the next try.
class CompileDialog : public QDialog {
    Q_OBJECT
public:
    explicit CompileDialog(QWidget* parent = nullptr);

    /// The libraries to offer; the text of the library field stays.
    void setLibraries(const QStringList& names);
    /// Earlier compilations, the newest first.
    void setEarlier(const std::vector<lvd::tools::CompileChoices>& sets);
    void setChoices(const lvd::tools::CompileChoices& c);
    lvd::tools::CompileChoices choices() const;
    /// Adds files at the end; those already there are skipped.
    void addFiles(const QStringList& files);
    QString problem() const;
    void setBusy(bool busy);
    void setResult(bool ok, const QString& text);

    QListWidget* fileList() const noexcept { return files_; }
    QComboBox* libraryCombo() const noexcept { return library_; }
    QComboBox* standard() const noexcept { return std_; }
    QComboBox* earlier() const noexcept { return earlier_; }
    LinesEdit* defines() const noexcept { return defines_; }
    LinesEdit* includeFolders() const noexcept { return incdirs_; }
    QPushButton* compileButton() const noexcept { return compile_; }
    QPushButton* simulateButton() const noexcept { return simulate_; }
    QPlainTextEdit* command() const noexcept { return command_; }
    QTabWidget* pages() const noexcept { return pages_; }
    QLabel* status() const noexcept { return status_; }

signals:
    void compileRequested(const lvd::tools::CompileChoices& choices);
    void cancelRequested();
    void simulateRequested();

protected:
    void dragEnterEvent(QDragEnterEvent* e) override;
    void dropEvent(QDropEvent* e) override;

private:
    QWidget* filesPage();
    QWidget* optionsPage();
    QWidget* librariesPage();
    void move(int delta);
    void removeSelected();
    void sortFiles();
    void refresh();

    QTabWidget* pages_ = nullptr;
    QComboBox* earlier_ = nullptr;
    QListWidget* files_ = nullptr;
    QComboBox* library_ = nullptr;
    QComboBox* std_ = nullptr;
    QCheckBox* relaxed_ = nullptr;
    QCheckBox* psl_ = nullptr;
    QCheckBox* synthesis_ = nullptr;
    QCheckBox* allSv_ = nullptr;
    QCheckBox* singleUnit_ = nullptr;
    LinesEdit* defines_ = nullptr;
    LinesEdit* incdirs_ = nullptr;
    CheckList* searched_ = nullptr;
    QLineEdit* extraVcom_ = nullptr;
    QLineEdit* extraVlog_ = nullptr;
    QPlainTextEdit* command_ = nullptr;
    QLabel* status_ = nullptr;
    QPushButton* compile_ = nullptr;
    QPushButton* simulate_ = nullptr;
    QPushButton* stop_ = nullptr;
    std::vector<lvd::tools::CompileChoices> earlierSets_;
    bool busy_ = false;
    bool filling_ = false;
};

} // namespace lvd::gui
