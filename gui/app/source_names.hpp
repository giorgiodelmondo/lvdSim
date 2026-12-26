// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

namespace lvd::gui {

/// The name in a line of VHDL or Verilog at a column (0 based): an identifier, with the record prefix in
/// front of it ("r.a" on the a). Empty on comments, strings, numbers and other text.
QString sourceNameAt(const QString& line, int column);

/// Paths in the simulator a name of the source may stand for, best first: in the process (if any), then in
/// its region and the regions around it, each as written and in lower case (VHDL). `process` is a process
/// path or a region path ending in "/".
QStringList namePathCandidates(const QString& name, const QString& processOrRegion);

} // namespace lvd::gui
