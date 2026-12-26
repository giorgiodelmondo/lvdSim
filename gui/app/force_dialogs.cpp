// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/force_dialogs.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace lvd::gui {

ForceDialogBase::ForceDialogBase(QWidget* parent)
    : QDialog(parent) {
    command_ = new QLineEdit(this);
    command_->setReadOnly(true);
    command_->setObjectName("forceCommand");
    command_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    command_->setToolTip(tr("The command that is sent; it can be copied into a script"));
    message_ = new QLabel(this);
    message_->setWordWrap(true);
    message_->setObjectName("forceMessage");
}

void ForceDialogBase::finishLayout(QFormLayout* form) {
    form->addRow(tr("Command:"), command_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (sent_ || !blocked_.isEmpty() || !command().ok())
            return;
        sent_ = true;
        refresh();
        emit submitted();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(message_);
    layout->addWidget(buttons);
    for (QLineEdit* e : findChildren<QLineEdit*>())
        connect(e, &QLineEdit::textChanged, this, [this, e] {
            if (e != command_)
                refresh();
        });
    setMinimumWidth(460);
    refresh();
}

void ForceDialogBase::refresh() {
    const ForceCommand c = command();
    command_->setText(c.command);
    command_->setCursorPosition(0);
    message_->setStyleSheet({});
    message_->setText(!blocked_.isEmpty() ? blocked_ : c.error);
    ok_->setEnabled(c.ok() && blocked_.isEmpty() && !sent_);
}

void ForceDialogBase::setBlocked(const QString& why) {
    if (sent_ || blocked_ == why)
        return; // the answer is on its way
    blocked_ = why;
    refresh();
}

void ForceDialogBase::finish(const QString& error) {
    sent_ = false;
    if (error.isEmpty()) {
        accept();
        return;
    }
    refresh();
    message_->setStyleSheet(QStringLiteral("color: #b03030"));
    message_->setText(error);
}

void ForceDialogBase::giveUp(const QString& why) {
    if (sent_)
        finish(why);
}

QString ForceDialogBase::messageText() const {
    return message_->text();
}

QString ForceDialogBase::commandText() const {
    return command_->text();
}

ForceDialog::ForceDialog(const QString& signal, QWidget* parent)
    : ForceDialogBase(parent) {
    setObjectName("forceDialog");
    setWindowTitle(tr("Force"));
    signal_ = new QLineEdit(signal, this);
    value_ = new QLineEdit(this);
    value_->setPlaceholderText(tr("1, 0101, 16#5A, 10#42, IDLE"));
    kind_ = new QComboBox(this);
    kind_->addItem(tr("Freeze: until released"));
    kind_->addItem(tr("Deposit: until a driver changes it"));
    delay_ = new QLineEdit(this);
    delay_->setPlaceholderText(tr("now"));
    delay_->setToolTip(tr("Time from now, with a unit: 5 ns"));
    cancel_ = new QLineEdit(this);
    cancel_->setPlaceholderText(tr("stays until released"));
    cancel_->setToolTip(tr("Time from now, with a unit: 20 ns"));
    auto* form = new QFormLayout;
    form->addRow(tr("Signal:"), signal_);
    form->addRow(tr("Value:"), value_);
    form->addRow(tr("Kind:"), kind_);
    form->addRow(tr("Starts after:"), delay_);
    form->addRow(tr("Cancel after:"), cancel_);
    connect(kind_, &QComboBox::currentIndexChanged, this, [this](int i) {
        delay_->setEnabled(i == 0); // a deposit is one value that acts now
        cancel_->setEnabled(i == 0);
        refresh();
    });
    finishLayout(form);
    value_->setFocus();
}

ForceSpec ForceDialog::spec() const {
    ForceSpec s;
    s.signal = signal_->text();
    s.value = value_->text();
    s.deposit = kind_->currentIndex() == 1;
    s.delay = delay_->text();
    s.cancel = cancel_->text();
    return s;
}

QString ForceDialog::valueToCheck() const {
    return value_->text().trimmed();
}

QString ForceDialog::signalPath() const {
    return signal_->text().trimmed();
}

ClockDialog::ClockDialog(const QString& signal, QWidget* parent)
    : ForceDialogBase(parent) {
    setObjectName("clockDialog");
    setWindowTitle(tr("Clock"));
    const ClockSpec d;
    signal_ = new QLineEdit(signal, this);
    period_ = new QLineEdit(d.period, this);
    duty_ = new QDoubleSpinBox(this);
    duty_->setRange(0.1, 99.9);
    duty_->setDecimals(1);
    duty_->setValue(d.dutyPercent);
    duty_->setSuffix(tr(" %"));
    duty_->setToolTip(tr("Part of the period the signal is 1"));
    start_ = new QComboBox(this);
    start_->addItems({QStringLiteral("0"), QStringLiteral("1")});
    offset_ = new QLineEdit(this);
    offset_->setPlaceholderText(tr("now"));
    offset_->setToolTip(tr("Time from now until the clock starts; the signal keeps its value until then"));
    cancel_ = new QLineEdit(this);
    cancel_->setPlaceholderText(tr("runs until released"));
    cancel_->setToolTip(tr("Time from now, with a unit: 1 us"));
    auto* form = new QFormLayout;
    form->addRow(tr("Signal:"), signal_);
    form->addRow(tr("Period:"), period_);
    form->addRow(tr("Duty cycle:"), duty_);
    form->addRow(tr("Start value:"), start_);
    form->addRow(tr("Offset:"), offset_);
    form->addRow(tr("Cancel after:"), cancel_);
    connect(duty_, &QDoubleSpinBox::valueChanged, this, [this] { refresh(); });
    connect(start_, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    finishLayout(form);
    period_->setFocus();
    period_->selectAll();
}

ClockSpec ClockDialog::spec() const {
    ClockSpec s;
    s.signal = signal_->text();
    s.period = period_->text();
    s.dutyPercent = duty_->value();
    s.startHigh = start_->currentIndex() == 1;
    s.offset = offset_->text();
    s.cancel = cancel_->text();
    return s;
}

QString ClockDialog::signalPath() const {
    return signal_->text().trimmed();
}

} // namespace lvd::gui
