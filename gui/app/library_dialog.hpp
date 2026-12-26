// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;

namespace lvd::gui {

class PathEdit;

/// Name and folder of a library: a new one, or the mapping of one that exists elsewhere.
class LibraryDialog : public QDialog {
    Q_OBJECT
public:
    enum class Kind { New, Map };
    explicit LibraryDialog(Kind kind, QWidget* parent = nullptr);

    QString name() const;
    /// Empty for a new library in the current folder under its own name.
    QString folder() const;
    QString problem() const;
    QLineEdit* nameEdit() const noexcept { return name_; }
    PathEdit* folderEdit() const noexcept { return folder_; }
    QPushButton* okButton() const noexcept { return ok_; }

private:
    void refresh();
    Kind kind_;
    QLineEdit* name_ = nullptr;
    PathEdit* folder_ = nullptr;
    QLabel* problem_ = nullptr;
    QPushButton* ok_ = nullptr;
};

} // namespace lvd::gui
