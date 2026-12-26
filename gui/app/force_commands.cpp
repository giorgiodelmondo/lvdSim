// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/force_commands.hpp"

#include "sim/debug_commands.hpp"
#include "sim/parsers/json_replies.hpp"

#include <QCoreApplication>
#include <QRegularExpression>

#include <cmath>

namespace lvd::gui {

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("lvd::gui::ForceCommand", text);
}

/// "5ns": one word, so that a comma may follow it.
QString timeWord(qint64 fs) {
    return formatFemtoseconds(fs).remove(QLatin1Char(' '));
}

ForceCommand wrong(const QString& error) {
    return {{}, error};
}

} // namespace

qint64 forceTimeFs(const QString& text) {
    static const QRegularExpression form(QStringLiteral("^\\s*([0-9.]+)\\s*([a-zA-Z]*)\\s*$"));
    const QRegularExpressionMatch m = form.match(text);
    if (!m.hasMatch())
        return -1;
    if (m.captured(2).isEmpty()) // only zero goes without a unit, as in the command
        return timeToFemtoseconds(m.captured(1), QStringLiteral("ms")).value_or(-1) == 0 ? 0 : -1;
    return timeToFemtoseconds(m.captured(1), m.captured(2)).value_or(-1);
}

ForceCommand forceCommand(const ForceSpec& spec) {
    const QString value = spec.value.trimmed();
    if (spec.signal.trimmed().isEmpty())
        return wrong(tr("Enter the path of a signal"));
    if (value.isEmpty())
        return wrong(tr("Enter a value"));
    const QString target = tclWord(spec.signal.trimmed()) + QLatin1Char(' ') + tclWord(value);
    if (spec.deposit)
        return {QStringLiteral("force -deposit ") + target, {}};
    const qint64 delay = spec.delay.trimmed().isEmpty() ? 0 : forceTimeFs(spec.delay);
    if (delay < 0)
        return wrong(tr("The delay is a time with a unit, for example 5 ns"));
    QString cmd = QStringLiteral("force -freeze ") + target;
    if (delay > 0)
        cmd += QLatin1Char(' ') + timeWord(delay);
    if (!spec.cancel.trimmed().isEmpty()) {
        const qint64 cancel = forceTimeFs(spec.cancel);
        if (cancel <= 0)
            return wrong(tr("The time to cancel after is a time with a unit, for example 20 ns"));
        if (cancel <= delay)
            return wrong(tr("The force is cancelled before it starts"));
        cmd += QStringLiteral(" -cancel ") + timeWord(cancel);
    }
    return {cmd, {}};
}

ForceCommand clockCommand(const ClockSpec& spec) {
    if (spec.signal.trimmed().isEmpty())
        return wrong(tr("Enter the path of a signal"));
    const qint64 period = forceTimeFs(spec.period);
    if (period < 2)
        return wrong(tr("The period is a time with a unit, for example 10 ns"));
    if (!(spec.dutyPercent > 0.0 && spec.dutyPercent < 100.0))
        return wrong(tr("The duty cycle is between 0 and 100 %"));
    const qint64 offset = spec.offset.trimmed().isEmpty() ? 0 : forceTimeFs(spec.offset);
    if (offset < 0)
        return wrong(tr("The offset is a time with a unit, for example 5 ns"));
    const qint64 high = std::llround(static_cast<double>(period) * spec.dutyPercent / 100.0);
    if (high <= 0 || high >= period)
        return wrong(tr("The period is too short for this duty cycle"));
    const qint64 first = spec.startHigh ? high : period - high;
    QString cmd = QStringLiteral("force -freeze %1 %2 %3, %4 %5 -repeat %6")
                      .arg(tclWord(spec.signal.trimmed()), spec.startHigh ? "1" : "0",
                           offset == 0 ? QStringLiteral("0") : timeWord(offset), spec.startHigh ? "0" : "1",
                           timeWord(offset + first), timeWord(period));
    if (!spec.cancel.trimmed().isEmpty()) {
        const qint64 cancel = forceTimeFs(spec.cancel);
        if (cancel <= 0)
            return wrong(tr("The time to cancel after is a time with a unit, for example 1 us"));
        if (cancel <= offset)
            return wrong(tr("The clock is cancelled before it starts"));
        cmd += QStringLiteral(" -cancel ") + timeWord(cancel);
    }
    return {cmd, {}};
}

QString releaseCommand(const QString& signal) {
    return QStringLiteral("noforce ") + tclWord(signal);
}

} // namespace lvd::gui
