// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace lvd::gui {

/// What the Force and Clock dialogs ask for, as text, and the `force` command it stands for: the command a
/// script would use. Times are checked here; values are checked by the command layer in the simulator, which
/// knows the signal (checkForceValueQuery), so there is only one place that reads them.
struct ForceSpec {
    QString signal;       ///< as `force` takes it, "/dut/en"
    QString value;        ///< as typed
    bool deposit = false; ///< until the next driver change instead of until released
    QString delay;        ///< "5 ns", counted from the present time; empty or 0: now
    QString cancel;       ///< "20 ns", counted from the present time; empty: until released
};

struct ClockSpec {
    QString signal;
    QString period = QStringLiteral("10 ns");
    double dutyPercent = 50.0; ///< part of the period the signal is 1
    bool startHigh = false;
    QString offset; ///< first edge of the start value, from the present time; empty: now
    QString cancel;
};

/// A command, or what is wrong with the entries.
struct ForceCommand {
    QString command;
    QString error;
    bool ok() const noexcept { return error.isEmpty(); }
};

ForceCommand forceCommand(const ForceSpec& spec);
ForceCommand clockCommand(const ClockSpec& spec);
QString releaseCommand(const QString& signal);

/// "5 ns", "5ns", "0" as femtoseconds; -1 when it is no time.
qint64 forceTimeFs(const QString& text);

} // namespace lvd::gui
