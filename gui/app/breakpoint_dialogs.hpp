// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;

namespace lvd::gui {

/// Properties of a source line breakpoint: condition, hit count, commands.
class LineBreakpointDialog : public QDialog {
    Q_OBJECT
public:
    LineBreakpointDialog(const QString& place, const QString& condition, int stopHits, const QString& command,
                         QWidget* parent = nullptr);
    QString condition() const;
    int stopHits() const; ///< 0: stop every time
    QString command() const;
    QLineEdit* conditionEdit() const noexcept { return condition_; }
    QSpinBox* hitsBox() const noexcept { return hits_; }
    QPlainTextEdit* commandEdit() const noexcept { return command_; }

private:
    QLineEdit* condition_ = nullptr;
    QSpinBox* hits_ = nullptr;
    QPlainTextEdit* command_ = nullptr;
};

/// A condition on signals (`when`): the condition, commands, and whether the run ends.
class ConditionDialog : public QDialog {
    Q_OBJECT
public:
    ConditionDialog(const QString& condition, const QString& script, QWidget* parent = nullptr);
    QString condition() const;
    /// The script of the `when` command: empty when it only stops, else the commands, ending in `stop` when
    /// the box is checked.
    QString script() const;
    QLineEdit* conditionEdit() const noexcept { return condition_; }
    QPlainTextEdit* commandEdit() const noexcept { return command_; }
    QCheckBox* stopBox() const noexcept { return stop_; }
    QPushButton* okButton() const noexcept { return ok_; }

private:
    void check();
    QLineEdit* condition_ = nullptr;
    QPlainTextEdit* command_ = nullptr;
    QCheckBox* stop_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* ok_ = nullptr;
};

} // namespace lvd::gui
