// SPDX-License-Identifier: GPL-3.0-or-later
// Which signals of the running simulation the windows show, and their names for the simulator's log command.
#pragma once

#include <lvdwave/display_model.hpp>
#include <lvdwave/store.hpp>
#include <lvdwave/wave_space.hpp>

#include <QString>
#include <QStringList>

#include <functional>
#include <set>
#include <string>

class QMenu;

namespace lvd::gui {

/// The path of a signal in the simulator ("/u/count" for "tb.u.count[7:0]"), for `log`. The first top level
/// is left out, others (packages with signals) stay. A word of a memory keeps its index: the simulator takes
/// the whole array then.
QString kernelSignalName(const lvd::wave::WaveStore& store, lvd::wave::SignalId id);
/// The same from a dotted store path alone, for rows of a design that is not loaded yet.
QString kernelSignalName(const std::string& dottedPath);

/// Dotted store paths of the signals of the current waveform that the rows need: signals, members of buses,
/// both sides of comparisons, the names in expressions. Dataset signals and unknown ones are left out.
std::set<std::string> shownSignalPaths(const lvd::wave::DisplayModel& model,
                                       const lvd::wave::WaveSpace& space);
/// Adds the signals an expression reads.
void addExpressionPaths(const std::string& text, const lvd::wave::WaveSpace& space,
                        std::set<std::string>& out);

/// The paths the rows name themselves, looked up nowhere: signals, members of buses, sides of comparisons.
std::set<std::string> rowPaths(const lvd::wave::DisplayModel& model);

/// Names for `log` for rows that are not looked up yet (stored with the design); nothing checks that they
/// exist.
QStringList kernelNamesOfRows(const lvd::wave::DisplayModel& model);

/// `log` or `nolog` with exact names, as command lines of a harmless length.
QStringList logCommands(const QString& command, const QStringList& names);
/// `log -r /*` or `nolog -r /*`.
QString logAllCommand(const QString& command);

/// The commands that bring a new simulation to the state of recording the waveform ended with. The shorter of
/// "nothing, and then these" and "everything, but for these".
QStringList recordingAsIn(const lvd::wave::WaveStore& store);

/// "Log" and "Stop logging" for a context menu (object names log, stopLogging). `whyNot`: why neither can be
/// used; `someOn`, `someOff`: some of the signals are recorded, are not.
void addLogActions(QMenu* menu, const QString& whyNot, bool someOn, bool someOff,
                   const std::function<void(bool on)>& log);

} // namespace lvd::gui
