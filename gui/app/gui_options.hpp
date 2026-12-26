// SPDX-License-Identifier: GPL-3.0-or-later
// The command line of lvdsim-gui. One table holds every option with its number of values, its help text and
// what it sets, so the parser, --help and the "needs --screenshot" note cannot disagree.
#pragma once

#include <QList>
#include <QSize>
#include <QString>
#include <QStringList>

#include <optional>

namespace lvd::gui {

struct GuiOptions {
    bool showVersion = false, showHelp = false;
    QStringList vsimArgs; ///< everything that is not an option of the window: given to the simulator start
    /// A waveform file to show without a simulation: `-view FILE`, or FILE.fst / FILE.vcd instead of a design
    /// unit. More files, and -view next to a design unit, are datasets. With a file, -do is a --send.
    QString waveFile;

    // ---- used by the window and by headless runs
    QString settingsFile;
    QSize windowSize;
    QStringList hideDocks, showDocks;
    QStringList datasets;        ///< NAME=FILE or FILE
    QStringList lineBreakpoints; ///< FILE:LINE
    QStringList sends;
    QString loadFormat;
    QList<double> cursors; ///< femtoseconds
    QString projectFile, importDo, importOut, projectSelect, projectTouch;
    bool projectCompile = false, regress = false;
    QString showDialog, dialogVendor, dialogInstall, dialogOut;
    bool dialogRun = false;
    int dialogPage = 0;
    QSize dialogSize;

    // ---- only with --screenshot
    QString screenshot, transcriptFile, processName, openMenu, saveFormat, waveContextMenu, completeText,
        exportWave;
    QStringList viewDeclarations, waveOps;
    int frame = -1;
    QString cropDock, heightDock, widthDock;
    int dockHeight = 0, dockWidth = 0;
    QStringList coverageFiles;
    QString coverageSelect, coverageFilter;
    bool coverageUncovered = false, coverageRefresh = false;

    bool headless() const { return !screenshot.isEmpty(); }
    /// The options given that do nothing in this run because they need --screenshot, each once.
    QStringList withoutEffect;
};

/// Reads the arguments (without the program name). An option without all of its values is left to vsim.
GuiOptions parseGuiOptions(const QStringList& args);

/// "lvdsim-gui 1.2.3"
QString guiVersionText();
/// Usage and every option, with a line end after the last line.
QString guiHelpText();

/// The two parts of --dataset [NAME=]FILE; the name is empty when it was not given.
struct DatasetSpec {
    QString name, file;
};
DatasetSpec splitDatasetSpec(const QString& text);

/// The two parts of --breakpoint FILE:LINE; nothing when there is no line number.
struct LineSpec {
    QString file;
    int line = 0;
};
std::optional<LineSpec> splitLineSpec(const QString& text);

/// Writes to the standard output, or to the console lvdsim-gui was started from: a Windows GUI program has
/// no standard output of its own there.
void printToTerminal(const QString& text);

} // namespace lvd::gui
