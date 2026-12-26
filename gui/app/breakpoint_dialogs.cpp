// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/breakpoint_dialogs.hpp"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QVBoxLayout>

namespace lvd::gui {

namespace {

QPlainTextEdit* scriptEdit(const QString& text, QWidget* parent) {
    auto* e = new QPlainTextEdit(text, parent);
    e->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    e->setTabChangesFocus(true);
    e->setFixedHeight(e->fontMetrics().height() * 4 + 12);
    return e;
}

QLabel* hint(const QString& text, QWidget* parent) {
    auto* l = new QLabel(text, parent);
    l->setWordWrap(true);
    l->setForegroundRole(QPalette::PlaceholderText);
    return l;
}

/// Without the blanks around it, but the one that ends a Verilog name such as "\a+b " stays.
QString trimmedCondition(const QString& text) {
    static const QRegularExpression name(QStringLiteral("\\\\[^\\\\\\s]+$"));
    const QString trimmed = text.trimmed();
    return text.endsWith(QLatin1Char(' ')) && name.match(trimmed).hasMatch() ? trimmed + QLatin1Char(' ')
                                                                             : trimmed;
}

} // namespace

LineBreakpointDialog::LineBreakpointDialog(const QString& place, const QString& condition, int stopHits,
                                           const QString& command, QWidget* parent)
    : QDialog(parent) {
    setObjectName("lineBreakpointDialog");
    setWindowTitle(tr("Breakpoint at %1").arg(place));
    condition_ = new QLineEdit(condition, this);
    condition_->setPlaceholderText(tr("always"));
    hits_ = new QSpinBox(this);
    hits_->setRange(1, 1000000000);
    hits_->setValue(qMax(1, stopHits));
    command_ = scriptEdit(command, this);
    command_->setPlaceholderText(tr("examine /dut/count"));
    auto* form = new QFormLayout;
    form->addRow(tr("Condition:"), condition_);
    form->addRow(
        QString(),
        hint(tr("For example: total > 100 and en = '1'. Names without / are looked up in the process that "
                "reaches the line."),
             this));
    form->addRow(tr("Stop from hit:"), hits_);
    form->addRow(tr("Commands:"), command_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(buttons);
    setMinimumWidth(440);
}

QString LineBreakpointDialog::condition() const {
    return trimmedCondition(condition_->text());
}

int LineBreakpointDialog::stopHits() const {
    return hits_->value() > 1 ? hits_->value() : 0;
}

QString LineBreakpointDialog::command() const {
    return command_->toPlainText().trimmed();
}

ConditionDialog::ConditionDialog(const QString& condition, const QString& script, QWidget* parent)
    : QDialog(parent) {
    setObjectName("conditionDialog");
    setWindowTitle(condition.isEmpty() ? tr("Add condition") : tr("Condition"));
    // A last command `stop` is the check box.
    static const QRegularExpression lastStop(QStringLiteral("(^|[;\\n])\\s*stop\\s*$"));
    QString commands = script.trimmed();
    const bool stops = commands.isEmpty() || lastStop.match(commands).hasMatch();
    commands.remove(lastStop);

    condition_ = new QLineEdit(condition, this);
    condition_->setPlaceholderText(QStringLiteral("/dut/state == ERROR and /dut/count > 5"));
    stop_ = new QCheckBox(tr("End the run when it becomes true"), this);
    stop_->setChecked(stops);
    command_ = scriptEdit(commands.trimmed(), this);
    command_->setPlaceholderText(QStringLiteral("puts \"at $now: [examine /dut/count]\""));
    message_ = new QLabel(this);
    message_->setWordWrap(true);
    auto* form = new QFormLayout;
    form->addRow(tr("Condition:"), condition_);
    form->addRow(QString(),
                 hint(tr("Paths with ==, !=, <, <=, >, >=, joined by and, or, not. <signal>'event is true "
                         "when the signal changed. A Verilog name with special characters is written as in "
                         "the source, with the space after it: /\\a+b == 1."),
                      this));
    form->addRow(tr("Commands:"), command_);
    form->addRow(QString(), stop_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(message_);
    layout->addWidget(buttons);
    setMinimumWidth(460);
    connect(condition_, &QLineEdit::textChanged, this, &ConditionDialog::check);
    connect(command_, &QPlainTextEdit::textChanged, this, &ConditionDialog::check);
    connect(stop_, &QCheckBox::toggled, this, &ConditionDialog::check);
    check();
}

void ConditionDialog::check() {
    const bool nothing = !stop_->isChecked() && command_->toPlainText().trimmed().isEmpty();
    message_->setText(nothing ? tr("Give commands, or let the run end") : QString());
    ok_->setEnabled(!nothing && !condition().isEmpty());
}

QString ConditionDialog::condition() const {
    return trimmedCondition(condition_->text());
}

QString ConditionDialog::script() const {
    const QString commands = command_->toPlainText().trimmed();
    if (commands.isEmpty() || !stop_->isChecked())
        return commands;
    return commands + QStringLiteral("\nstop");
}

} // namespace lvd::gui
