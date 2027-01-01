// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/gui_options.hpp"

#include "app/about_info.hpp"
#include "app/wave_file.hpp"

#include <lvdwave/wave_space.hpp>

#include <QFileInfo>

#include <algorithm>
#include <cstdio>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace lvd::gui {

namespace {

enum class Use { Always, Screenshot };

struct Option {
    const char* name;
    int values;
    const char* valueText;
    Use use;
    const char* help;
    void (*apply)(GuiOptions& o, const QStringList& v);
};

using O = GuiOptions;
using V = QStringList;

// clang-format off
const std::vector<Option>& optionTable() {
    static const std::vector<Option> table = {
        {"--settings", 1, "FILE", Use::Always, "keep window layout and settings in this file",
         [](O& o, const V& v) { o.settingsFile = v[0]; }},
        {"--size", 2, "W H", Use::Always, "window size in pixels",
         [](O& o, const V& v) { o.windowSize = QSize(v[0].toInt(), v[1].toInt()); }},
        {"--show-dock", 1, "NAME", Use::Always, "show and raise a dock (library, structure, objects, source, ...)",
         [](O& o, const V& v) { o.showDocks << v[0]; }},
        {"--hide-dock", 1, "NAME", Use::Always, "hide a dock",
         [](O& o, const V& v) { o.hideDocks << v[0]; }},
        {"--dataset", 1, "[NAME=]FILE", Use::Always, "open a finished FST or VCD waveform next to the simulation (repeatable)",
         [](O& o, const V& v) { o.datasets << v[0]; }},
        {"--breakpoint", 1, "FILE:LINE", Use::Always, "set a breakpoint on a source line, before --send (repeatable)",
         [](O& o, const V& v) { o.lineBreakpoints << v[0]; }},
        {"--send", 1, "COMMAND", Use::Always, "send a command once the simulator is idle (repeatable, in order)",
         [](O& o, const V& v) { o.sends << v[0]; }},
        {"--load-format", 1, "FILE", Use::Always, "load a wave format (.do) after the --send commands",
         [](O& o, const V& v) { o.loadFormat = v[0]; }},
        {"--cursor", 1, "FS", Use::Always, "add a wave cursor at a time in femtoseconds (repeatable)",
         [](O& o, const V& v) { o.cursors << v[0].toDouble(); }},
        {"--project", 1, "FILE", Use::Always, "open a project (.lvdproj)",
         [](O& o, const V& v) { o.projectFile = v[0]; }},
        {"--import-do", 2, "SCRIPT OUT", Use::Always, "build the project OUT from a compile script and open it",
         [](O& o, const V& v) { o.importDo = v[0]; o.importOut = v[1]; }},
        {"--project-compile", 0, "", Use::Always, "analyse what is out of date in the project",
         [](O& o, const V&) { o.projectCompile = true; }},
        {"--project-touch", 1, "FILE", Use::Always, "append an empty line to a project file first (for tests)",
         [](O& o, const V& v) { o.projectTouch = v[0]; }},
        {"--project-select", 1, "NAME", Use::Always, "select a test or file in the Project dock",
         [](O& o, const V& v) { o.projectSelect = v[0]; }},
        {"--regress", 0, "", Use::Always, "run every test of the project",
         [](O& o, const V&) { o.regress = true; }},
        {"--show-dialog", 1, "NAME", Use::Always, "open a dialog: about, compile-libs, compile, simulate[:UNIT], new-library, map-library, project-settings, project-options, project-test",
         [](O& o, const V& v) { o.showDialog = v[0]; }},
        {"--dialog-page", 1, "N", Use::Always, "show this page (0 is the first) of the dialog",
         [](O& o, const V& v) { o.dialogPage = v[0].toInt(); }},
        {"--dialog-size", 1, "WxH", Use::Always, "size of the dialog",
         [](O& o, const V& v) {
             const QStringList wh = v[0].split('x');
             o.dialogSize = QSize(wh.value(0).toInt(), wh.value(1).toInt());
         }},
        {"--dialog-vendor", 1, "NAME", Use::Always, "compile-libs: xilinx, altera or uvvm",
         [](O& o, const V& v) { o.dialogVendor = v[0]; }},
        {"--dialog-install", 1, "DIR", Use::Always, "compile-libs: the installation of the vendor tools",
         [](O& o, const V& v) { o.dialogInstall = v[0]; }},
        {"--dialog-out", 1, "DIR", Use::Always, "compile-libs: the output folder",
         [](O& o, const V& v) { o.dialogOut = v[0]; }},
        {"--dialog-run", 0, "", Use::Always, "compile-libs: start it and wait",
         [](O& o, const V&) { o.dialogRun = true; }},

        {"--screenshot", 1, "FILE", Use::Always, "wait until the simulator is idle, save the window as an image and exit",
         [](O& o, const V& v) { o.screenshot = v[0]; }},
        {"--transcript", 1, "FILE", Use::Screenshot, "save the transcript text",
         [](O& o, const V& v) { o.transcriptFile = v[0]; }},
        {"--save-format", 1, "FILE", Use::Screenshot, "save the wave rows as a wave format",
         [](O& o, const V& v) { o.saveFormat = v[0]; }},
        {"--export-wave", 1, "FILE", Use::Screenshot, "write the wave window as a .pdf or .png file, in light colours",
         [](O& o, const V& v) { o.exportWave = v[0]; }},
        {"--process", 1, "NAME", Use::Screenshot, "select a process and show its source",
         [](O& o, const V& v) { o.processName = v[0]; }},
        {"--view-declaration", 1, "PATH", Use::Screenshot, "show the declaration of a signal, for example t.uut.clk (repeatable)",
         [](O& o, const V& v) { o.viewDeclarations << v[0]; }},
        {"--frame", 1, "N", Use::Screenshot, "select a frame of the Call Stack (0 is the innermost)",
         [](O& o, const V& v) { o.frame = v[0].toInt(); }},
        {"--complete", 1, "TEXT", Use::Screenshot, "type a text in the console and press Tab",
         [](O& o, const V& v) { o.completeText = v[0]; }},
        {"--wave-op", 1, "\"OP ARGS\"", Use::Screenshot, "edit the wave rows (repeatable, in order)",
         [](O& o, const V& v) { o.waveOps << v[0]; }},
        {"--wave-context-menu", 1, "NAME", Use::Screenshot, "open the context menu of a wave row",
         [](O& o, const V& v) { o.waveContextMenu = v[0]; }},
        {"--open-menu", 1, "NAME", Use::Screenshot, "open a menu of the menu bar",
         [](O& o, const V& v) { o.openMenu = v[0]; }},
        {"--coverage", 1, "FILE", Use::Screenshot, "load a coverage database (repeatable: merged)",
         [](O& o, const V& v) { o.coverageFiles << v[0]; }},
        {"--coverage-select", 1, "PATH", Use::Screenshot, "select an instance in the Coverage dock",
         [](O& o, const V& v) { o.coverageSelect = v[0]; }},
        {"--coverage-filter", 1, "TEXT", Use::Screenshot, "filter the coverage hierarchy",
         [](O& o, const V& v) { o.coverageFilter = v[0]; }},
        {"--coverage-uncovered", 0, "", Use::Screenshot, "show only what is not fully covered",
         [](O& o, const V&) { o.coverageUncovered = true; }},
        {"--coverage-refresh", 0, "", Use::Screenshot, "load the coverage of the running simulation",
         [](O& o, const V&) { o.coverageRefresh = true; }},
        {"--crop-dock", 1, "NAME", Use::Screenshot, "save only that dock",
         [](O& o, const V& v) { o.cropDock = v[0]; }},
        {"--dock-height", 2, "NAME H", Use::Screenshot, "make a dock H pixels high",
         [](O& o, const V& v) { o.heightDock = v[0]; o.dockHeight = v[1].toInt(); }},
        {"--dock-width", 2, "NAME W", Use::Screenshot, "make a dock W pixels wide",
         [](O& o, const V& v) { o.widthDock = v[0]; o.dockWidth = v[1].toInt(); }},

        {"--version", 0, "", Use::Always, "print the version and exit",
         [](O& o, const V&) { o.showVersion = true; }},
        {"--help", 0, "", Use::Always, "print this text and exit",
         [](O& o, const V&) { o.showHelp = true; }},
    };
    return table;
}
// clang-format on

/// Takes the waveform files out of the words for vsim (see GuiOptions::waveFile).
void takeWaveFiles(GuiOptions& o) {
    QStringList files, scripts, rest;
    for (qsizetype i = 0; i < o.vsimArgs.size(); ++i) {
        const QString& a = o.vsimArgs[i];
        const bool value = i + 1 < o.vsimArgs.size();
        if (a == QLatin1String("-view") && value)
            files << o.vsimArgs[++i];
        else if (a == QLatin1String("-do") && value)
            scripts << o.vsimArgs[++i];
        else if (a != QLatin1String("-gui"))
            rest << a;
    }
    // "work.vcd" may also be the design unit vcd in the library work: a name counts as a file when there is
    // one, or when it holds a folder, which a design unit cannot.
    const auto isFile = [](const QString& a) {
        const QString file = splitDatasetSpec(a).file;
        return file.contains(QLatin1Char('/')) || file.contains(QLatin1Char('\\')) || QFileInfo::exists(file);
    };
    if (std::all_of(rest.begin(), rest.end(), looksLikeWaveFile) &&
        (rest.isEmpty() || !files.isEmpty() || std::any_of(rest.begin(), rest.end(), isFile))) {
        files << rest;
        if (files.isEmpty())
            return;
        o.vsimArgs.clear();
        o.waveFile = splitDatasetSpec(files.takeFirst()).file; // the shown file needs no name
        for (qsizetype i = scripts.size(); i-- > 0;)
            o.sends.prepend(scripts[i].endsWith(QLatin1String(".do"), Qt::CaseInsensitive)
                                ? QStringLiteral("do {%1}").arg(scripts[i])
                                : scripts[i]);
    } else if (!files.isEmpty()) {
        for (qsizetype i = o.vsimArgs.size() - 1; i-- > 0;)
            if (o.vsimArgs[i] == QLatin1String("-view"))
                o.vsimArgs.remove(i, 2);
    }
    o.datasets = files + o.datasets;
}

} // namespace

GuiOptions parseGuiOptions(const QStringList& args) {
    GuiOptions o;
    QStringList needScreenshot;
    for (qsizetype i = 0; i < args.size(); ++i) {
        const QString& a = args[i];
        if (a == QLatin1String("-version")) {
            o.showVersion = true;
            continue;
        }
        if (a == QLatin1String("-help")) {
            o.showHelp = true;
            continue;
        }
        const Option* found = nullptr;
        for (const Option& opt : optionTable())
            if (a == QLatin1String(opt.name))
                found = &opt;
        if (found == nullptr || i + found->values >= args.size()) {
            o.vsimArgs << a;
            continue;
        }
        found->apply(o, args.mid(i + 1, found->values));
        if (found->use == Use::Screenshot && !needScreenshot.contains(a))
            needScreenshot << a;
        i += found->values;
    }
    takeWaveFiles(o);
    if (!o.headless())
        o.withoutEffect = needScreenshot;
    return o;
}

QString guiVersionText() {
    return QStringLiteral("lvdsim-gui ") + programVersion();
}

QString guiHelpText() {
    QString t =
        guiVersionText() + QStringLiteral("\n\n"
                                          "Usage: lvdsim-gui [options] [vsim options] "
                                          "[<library>.]<design unit>\n"
                                          "       lvdsim-gui [options] --project FILE.lvdproj\n"
                                          "       lvdsim-gui [options] FILE.fst|FILE.vcd ...\n\n"
                                          "Words that are not listed here are read as vsim options "
                                          "and the design unit to simulate.\n"
                                          "Without a design unit the window opens empty.\n"
                                          "-view [NAME=]FILE shows a waveform file of any name; after the "
                                          "first one they are datasets.\n\n");
    auto section = [&t](const QString& title, Use use) {
        t += title + QLatin1Char('\n');
        for (const Option& opt : optionTable()) {
            if (opt.use != use)
                continue;
            const QString left = (QLatin1String(opt.name) + QLatin1Char(' ') + QLatin1String(opt.valueText));
            t += QStringLiteral("  ") + left.trimmed().leftJustified(26) + QLatin1Char(' ') +
                 QLatin1String(opt.help) + QLatin1Char('\n');
        }
        t += QLatin1Char('\n');
    };
    section(QStringLiteral("Options:"), Use::Always);
    section(QStringLiteral("Only together with --screenshot:"), Use::Screenshot);
    t += QStringLiteral("Environment: LVDSIM_NVC names the nvc program, LVDSIM_RENDERER (auto, cpu or gpu) "
                        "the waveform renderer.\n");
    return t;
}

DatasetSpec splitDatasetSpec(const QString& text) {
    // Only what can be a name is one: "C:/a=b/run.fst" is a path.
    const qsizetype eq = text.indexOf(QLatin1Char('='));
    return eq > 0 && lvd::wave::WaveSpace::validDatasetName(text.left(eq).toStdString())
               ? DatasetSpec{text.left(eq), text.mid(eq + 1)}
               : DatasetSpec{{}, text};
}

std::optional<LineSpec> splitLineSpec(const QString& text) {
    const qsizetype colon = text.lastIndexOf(QLatin1Char(':'));
    if (colon <= 0)
        return std::nullopt;
    bool ok = false;
    const int line = text.mid(colon + 1).toInt(&ok);
    if (!ok || line <= 0)
        return std::nullopt;
    return LineSpec{text.left(colon), line};
}

void printToTerminal(const QString& text) {
#ifdef Q_OS_WIN
    const QByteArray bytes = text.toUtf8();
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    auto writeOut = [&] {
        DWORD written = 0;
        return WriteFile(out, bytes.constData(), static_cast<DWORD>(bytes.size()), &written, nullptr) != 0;
    };
    const DWORD type = out != nullptr && out != INVALID_HANDLE_VALUE ? GetFileType(out) : FILE_TYPE_UNKNOWN;
    // Redirected, or started from a shell that uses pipes: the handle was inherited and works.
    if (type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE) {
        writeOut();
        return;
    }
    // Started from a console: write to that one. Without any (a double click) there is nowhere to write.
    if (GetConsoleWindow() == nullptr)
        AttachConsole(ATTACH_PARENT_PROCESS); // fails when attached already
    DWORD mode = 0;
    if (type == FILE_TYPE_CHAR && !GetConsoleMode(out, &mode) && writeOut())
        return; // a device that is no console: > NUL
    HANDLE con = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, 0, nullptr);
    if (con == INVALID_HANDLE_VALUE)
        return;
    // The shell did not wait for a GUI program: its prompt is already on the line.
    const std::wstring wide = (QLatin1Char('\n') + text).toStdWString();
    DWORD written = 0;
    WriteConsoleW(con, wide.c_str(), static_cast<DWORD>(wide.size()), &written, nullptr);
    CloseHandle(con);
#else
    std::fputs(text.toUtf8().constData(), stdout);
    std::fflush(stdout);
#endif
}

} // namespace lvd::gui
