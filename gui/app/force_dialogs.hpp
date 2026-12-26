// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "app/force_commands.hpp"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;

namespace lvd::gui {

/// What the Force and Clock dialogs share: the command as it will be sent, the message line, and the two
/// steps after OK. submitted() hands the command over; finish() closes the dialog or shows why the simulator
/// refused it, with the entries as they were.
class ForceDialogBase : public QDialog {
    Q_OBJECT
public:
    /// Why no command can be sent now (a run is going); empty when it can.
    void setBlocked(const QString& why);
    void finish(const QString& error);
    /// No answer will come (the simulator ended): `why` is shown and the dialog can be used again. Without a
    /// command on its way nothing happens.
    void giveUp(const QString& why);
    QString messageText() const;
    QString commandText() const;
    QPushButton* okButton() const noexcept { return ok_; }
    virtual ForceCommand command() const = 0;
    /// The value to have checked first; empty when there is nothing to check.
    virtual QString valueToCheck() const = 0;
    virtual QString signalPath() const = 0;

signals:
    void submitted();

protected:
    explicit ForceDialogBase(QWidget* parent);
    void finishLayout(QFormLayout* form);
    void refresh(); ///< command line, message and OK after a change of the entries

private:
    QLineEdit* command_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* ok_ = nullptr;
    QString blocked_;
    bool sent_ = false;
};

/// Force: a value, now or later, until released or for a time; or a deposit.
class ForceDialog : public ForceDialogBase {
    Q_OBJECT
public:
    explicit ForceDialog(const QString& signal, QWidget* parent = nullptr);
    ForceSpec spec() const;
    ForceCommand command() const override { return forceCommand(spec()); }
    QString valueToCheck() const override;
    QString signalPath() const override;
    QLineEdit* valueEdit() const noexcept { return value_; }
    QLineEdit* delayEdit() const noexcept { return delay_; }
    QLineEdit* cancelEdit() const noexcept { return cancel_; }
    QComboBox* kindBox() const noexcept { return kind_; }

private:
    QLineEdit* signal_ = nullptr;
    QLineEdit* value_ = nullptr;
    QComboBox* kind_ = nullptr;
    QLineEdit* delay_ = nullptr;
    QLineEdit* cancel_ = nullptr;
};

/// Clock: a repeated force of 0 and 1.
class ClockDialog : public ForceDialogBase {
    Q_OBJECT
public:
    explicit ClockDialog(const QString& signal, QWidget* parent = nullptr);
    ClockSpec spec() const;
    ForceCommand command() const override { return clockCommand(spec()); }
    QString valueToCheck() const override { return QStringLiteral("1"); }
    QString signalPath() const override;
    QLineEdit* periodEdit() const noexcept { return period_; }
    QDoubleSpinBox* dutyBox() const noexcept { return duty_; }
    QComboBox* startBox() const noexcept { return start_; }
    QLineEdit* offsetEdit() const noexcept { return offset_; }
    QLineEdit* cancelEdit() const noexcept { return cancel_; }

private:
    QLineEdit* signal_ = nullptr;
    QLineEdit* period_ = nullptr;
    QDoubleSpinBox* duty_ = nullptr;
    QComboBox* start_ = nullptr;
    QLineEdit* offset_ = nullptr;
    QLineEdit* cancel_ = nullptr;
};

} // namespace lvd::gui
