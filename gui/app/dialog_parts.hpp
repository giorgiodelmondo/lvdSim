// SPDX-License-Identifier: GPL-3.0-or-later
// Pieces the dialogs share: pages that scroll on a small screen, a list of folders, a list of names to tick,
// a line for a file, and the text of the command a dialog will run.
#pragma once

#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QStringList>

#include <string>
#include <vector>

class QDialog;
class QHBoxLayout;
class QScrollArea;

namespace lvd::gui {

std::vector<std::string> toStdList(const QStringList& l);
QStringList toQtList(const std::vector<std::string>& v);

/// A page in a scroll area, so that a dialog can be smaller than its contents; the focus is always scrolled
/// into view.
QScrollArea* scrollPage(QWidget* page);
/// Sizes a dialog in text columns and lines (so it follows the font and the display scaling) and keeps it
/// inside the screen it is shown on.
void sizeDialog(QDialog* dialog, int columns, int lines);

/// The path as the user would write it: relative to the current directory when it is below it.
QString shortPath(const QString& path);
/// Files or folders with the separator of the platform for display; forward slashes inside the program.
QString shownPath(const QString& path);

/// A line edit with a Browse button; both reachable with the keyboard.
class PathEdit : public QWidget {
    Q_OBJECT
public:
    enum class Kind { File, SaveFile, Folder };
    PathEdit(Kind kind, QString title, QString filter = {}, QWidget* parent = nullptr);
    QLineEdit* edit() const noexcept { return edit_; }
    QString text() const { return edit_->text().trimmed(); }
    void setText(const QString& t) { edit_->setText(t); }
    /// Paths chosen with Browse are written relative to this directory when they are below it (default: the
    /// current directory).
    void setBase(const QString& dir) { base_ = dir; }

signals:
    void changed();

private:
    void browse();
    Kind kind_;
    QString title_, filter_, base_;
    QLineEdit* edit_ = nullptr;
};

/// One entry per line, with an optional button that adds a folder. Pasting a list works, and nothing but a
/// text box has to be learned.
class LinesEdit : public QWidget {
    Q_OBJECT
public:
    explicit LinesEdit(bool folders, QWidget* parent = nullptr);
    QStringList lines() const;
    void setLines(const QStringList& l);
    QPlainTextEdit* edit() const noexcept { return edit_; }
    void setBase(const QString& dir) { base_ = dir; }

signals:
    void changed();

private:
    QPlainTextEdit* edit_ = nullptr;
    QString base_;
};

/// Names with a check box each. Names that are checked but not known stay in the list.
class CheckList : public QListWidget {
    Q_OBJECT
public:
    explicit CheckList(QWidget* parent = nullptr);
    void setNames(const QStringList& names);
    void setChecked(const QStringList& names);
    QStringList checkedNames() const;
    QStringList allNames() const;

signals:
    void changed();

private:
    bool filling_ = false;
};

/// A read-only box of a few lines that shows a command; it can be selected and copied.
QPlainTextEdit* commandBox(int lines);

} // namespace lvd::gui
