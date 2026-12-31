// SPDX-License-Identifier: GPL-3.0-or-later
// The simulation window with its dialogs on, and what it does when a file, the simulator or one of the
// simulator's own tools does not do what was asked: layouts and formats, coverage, waiting for a simulator
// that does not answer, waveform files and datasets, sources and breakpoints of files that are elsewhere.
#include "app/breakpoint_pane.hpp"
#include "app/compile_libs_dialog.hpp"
#include "app/document_viewer.hpp"
#include "app/locals_pane.hpp"
#include "app/processes_pane.hpp"
#include "app/project_session.hpp"
#include "app/sim_window.hpp"
#include "app/source_pane.hpp"
#include "app/transcript_widget.hpp"
#include "dialog_answers.hpp"
#include "nvc_test_design.hpp"
#include "wave/wave_widget.hpp"

#include <QAction>
#include <QDesktopServices>
#include <QDockWidget>
#include <QMenu>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QtTest>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;
using lvd::gui::testing::Answers;

namespace {

const char* kDesign = "entity t is end;\n"                   // 1
                      "architecture a of t is\n"             // 2
                      "  signal clk : bit := '0';\n"         // 3
                      "  signal count : natural := 0;\n"     // 4
                      "begin\n"                              // 5
                      "  clk <= not clk after 5 ns;\n"       // 6
                      "  counter: process (clk) is\n"        // 7
                      "    variable total : natural := 0;\n" // 8
                      "  begin\n"                            // 9
                      "    total := total + 1;\n"            // 10
                      "    count <= total;\n"                // 11
                      "  end process;\n"                     // 12
                      "end;\n";

// A run that never reaches its next time step.
const char* kLoop = "entity t is end;\n"
                    "architecture a of t is\n"
                    "begin\n"
                    "  spin: process is\n"
                    "    variable v : natural := 0;\n"
                    "  begin\n"
                    "    wait for 10 ns;\n"
                    "    report \"in the loop\";\n"
                    "    loop\n"
                    "      v := (v + 1) mod 1000;\n"
                    "    end loop;\n"
                    "  end process;\n"
                    "end;\n";

void put(const QString& name, const QByteArray& text) {
    QDir().mkpath(QFileInfo(name).absolutePath());
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(text);
}

QByteArray vcd(int first) {
    return "$timescale 1ns $end\n$scope module t $end\n$var wire 1 ! clk $end\n$upscope $end\n"
           "$enddefinitions $end\n#0\n0!\n#" +
           QByteArray::number(first) + "\n1!\n#30\n0!\n";
}

struct Opened {
    AnalysedDesign d;
    std::unique_ptr<SimWindow> w;

    bool open(const char* design = kDesign) {
        if (!d.prepare(design))
            return false;
        window(d.environment());
        return true;
    }
    void window(const lvd::tools::Environment& e) {
        w = std::make_unique<SimWindow>(e, d.file("s.ini"));
        w->setDialogsEnabled(false);
        w->resize(1200, 800);
        w->show();
    }
    bool start(const QStringList& args = {"work.t"}) {
        return w->startSimulation(args) && w->waitUntilIdle();
    }
    QString text() const { return w->transcript()->text(); }
    /// Runs kLoop into its loop: a break that comes earlier still ends the run.
    bool runIntoTheLoop() {
        const auto before = text().count("in the loop");
        w->sendCommand("run 20 ns");
        return QTest::qWaitFor([&] { return text().count("in the loop") > before; }, 10000);
    }
    void click(const char* action) {
        auto* a = w->findChild<QAction*>(action);
        QVERIFY2(a != nullptr, action);
        a->trigger();
    }
    QString row(int i) const { return QString::fromStdString(w->wave()->rowName(i)); }
    /// The entry of a menu by its words, as test_project_menu does.
    void choose(const QString& words) {
        for (QAction* a : w->findChildren<QAction*>())
            if (a->text().remove('&') == words)
                return a->trigger();
        QFAIL(qPrintable("no menu entry " + words));
    }
#ifndef Q_OS_WIN
    /// A window whose nvc is a shell script in front of the real one; `cases` are lines of a case statement
    /// over all arguments.
    void wrapped(const QByteArray& cases) {
        put(d.file("fake/nvc"),
            "#!/bin/sh\ncase \"$*\" in\n" + cases + "\nesac\nexec '" + d.nvc.exe.toUtf8() + "' \"$@\"\n");
        QFile::setPermissions(d.file("fake/nvc"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        auto e = d.environment();
        e.nvc = d.file("fake/nvc").toStdString();
        window(e);
    }
#endif
};

/// The dialogs of the window are on while there is somebody to answer them.
struct Asked : Answers {
    Asked(SimWindow& window, const QStringList& answers)
        : Answers(answers)
        , w(window) {
        w.setDialogsEnabled(true);
    }
    ~Asked() { w.setDialogsEnabled(false); }
    SimWindow& w;
};

#define OPEN(o, ...)                                                                                         \
    Opened o;                                                                                                \
    if (!o.d.nvc.found)                                                                                      \
        QSKIP("nvc not found (set LVDSIM_NVC)");                                                             \
    QVERIFY(o.open(__VA_ARGS__));                                                                            \
    [[maybe_unused]] SimWindow& w = *o.w

#define HAS(text, what)                                                                                      \
    do {                                                                                                     \
        const QString has_ = (text);                                                                         \
        QVERIFY2(has_.contains(what), qPrintable(has_));                                                     \
    } while (false)

} // namespace

class TestWindowAnswers : public QObject {
    Q_OBJECT
public slots:
    void browse(const QUrl& url) { browsed_ << url.toLocalFile(); }

private:
    QStringList browsed_;

private slots:
    void initTestCase() { QApplication::setAttribute(Qt::AA_DontUseNativeDialogs); }

    void killOrWaitForARunThatDoesNotEnd() {
        OPEN(o, kLoop);
        QVERIFY(!w.breakRun()); // nothing runs
        QVERIFY(o.start());
        QVERIFY(o.runIntoTheLoop());
        QVERIFY(w.breakRun());
        {
            Asked a(w, {"Wait"});
            QVERIFY(!w.breakRun());
            HAS(a.texts.value(0), "The simulator has not ended the run yet");
            HAS(a.texts.value(0), "Break was sent");
        }
        QVERIFY(w.simulationRunning());
        {
            // the simulator ends while the question is open: the question goes away by itself
            bool open = false;
            QTimer::singleShot(100, &w, [&] {
                open = QApplication::activeModalWidget() != nullptr;
                w.session().kill();
            });
            w.setDialogsEnabled(true);
            QVERIFY(!w.breakRun());
            w.setDialogsEnabled(false);
            QVERIFY(open);
            QVERIFY(QApplication::activeModalWidget() == nullptr);
        }
        QTRY_VERIFY_WITH_TIMEOUT(!w.simulationRunning(), 10000);
        QVERIFY(o.start());
        QVERIFY(o.runIntoTheLoop());
        QVERIFY(w.breakRun());
        {
            Asked a(w, {"Kill"});
            QVERIFY(w.breakRun());
            QCOMPARE(a.left(), 0);
        }
        HAS(o.text(), "did not end the run after Break: killed");
        QTRY_VERIFY_WITH_TIMEOUT(!w.simulationRunning(), 10000);
    }

    void aSimulatorWithCoverageThatDoesNotExit() {
        OPEN(o, kLoop);
        QVERIFY(o.start({"-coverage", "work.t"}));
        QVERIFY(o.runIntoTheLoop());
        {
            Asked a(w, {"Kill"});
            w.stopSimulation();
            HAS(a.texts.value(0), "The simulator has not exited yet");
            HAS(a.texts.value(0), "killing it loses the coverage counts");
            HAS(a.texts.value(0), "t.ncdb");
        }
        QVERIFY(!w.simulationRunning());
        // what the elaboration wrote is shown, with a word about it
        HAS(o.text(), "may have ended without writing its coverage counts");
        QVERIFY(w.waitForCoverageTool());
        QCOMPARE(w.coverageDatabases(), QStringList{w.sessionCoverageFile()});
    }

    void coverageThroughTheMenus() {
        OPEN(o);
        QVERIFY(!w.openCoverage({}));
        QVERIFY(!w.exportCoverageReport(o.d.file("report")));
        HAS(w.lastError(), "no coverage database is loaded");
        QVERIFY(o.start({"-coverage", "-do", "run 22 ns", "work.t"}));
        // the database of the elaboration is reported while the simulation runs
        QVERIFY(w.exportCoverageReport(o.d.file("early")));
        QVERIFY(!w.exportCoverageReport(o.d.file("early"))); // one at a time
        HAS(w.lastError(), "a coverage command is still running");
        QVERIFY(w.waitForCoverageTool());
        QVERIFY(QFileInfo::exists(o.d.file("early/index.html")));

        QSignalSpy loaded(&w, &SimWindow::coverageLoaded);
        w.stopSimulation();
        QVERIFY(w.waitForCoverageTool());
        QCOMPARE(loaded.count(), 1);

        {
            Asked a(w, {o.d.file("t.ncdb"), "", o.d.file("sum.ncdb"), ""});
            o.click("openCoverage");
            QVERIFY(w.waitForCoverageTool());
            QCOMPARE(loaded.count(), 2);
            o.click("saveMergedCoverage"); // cancelled
            QVERIFY(!QFileInfo::exists(o.d.file("sum.ncdb")));
            o.click("saveMergedCoverage");
            QVERIFY(w.waitForCoverageTool());
            QVERIFY2(QFileInfo::exists(o.d.file("sum.ncdb")), qPrintable(a.seen.join('|') + w.lastError()));
            HAS(o.text(), "# Merged coverage saved to");
            o.click("coverageReport"); // cancelled
            QCOMPARE(a.seen, QStringList({"Open coverage", "Save merged coverage", "Save merged coverage",
                                          "Folder for the coverage report"}));
        }
        QVERIFY(w.openCoverage({"sum.ncdb"}));
        QVERIFY(!w.openCoverage({"t.ncdb"}));
        QVERIFY(!w.saveMergedCoverage(o.d.file("more.ncdb")));
        HAS(w.lastError(), "a coverage command is still running");
        QVERIFY(w.waitForCoverageTool());
        QCOMPARE(loaded.count(), 3);
        // the finished report is opened in the browser
        QDir().mkpath("html");
        QSignalSpy written(&w, &SimWindow::coverageReportWritten);
        QDesktopServices::setUrlHandler("file", this, "browse");
        {
            Asked a(w, {o.d.file("html")});
            o.click("coverageReport");
            QVERIFY(w.waitForCoverageTool());
        }
        QDesktopServices::unsetUrlHandler("file");
        QCOMPARE(written.count(), 1);
        QCOMPARE(browsed_, QStringList{o.d.file("html/index.html")});
        QCOMPARE(written.at(0).at(0).toString(), browsed_.first());

        // files that are no databases
        put("junk.ncdb", "just a text\n");
        QVERIFY(w.openCoverage({"junk.ncdb"}));
        QVERIFY(w.waitForCoverageTool());
        HAS(w.lastError(), "reading coverage failed (nvc exit code");
        QCOMPARE(loaded.count(), 3);
        // a target that cannot be written
        put("plain", "x");
        QVERIFY(w.saveMergedCoverage(o.d.file("plain/sum.ncdb")));
        QVERIFY(w.waitForCoverageTool());
        HAS(w.lastError(), "merging coverage failed (nvc exit code");
        QVERIFY(w.exportCoverageReport(o.d.file("plain/html")));
        QVERIFY(w.waitForCoverageTool());
        HAS(w.lastError(), "the coverage report failed (nvc exit code");
        QCOMPARE(written.count(), 2);
        QCOMPARE(written.at(1).at(0).toString(), QString());

        // the simulator's database is gone at the end
        QVERIFY(o.start({"-coverage", "work.t"}));
        w.sendCommand("file delete t.ncdb; rename ::exit ::own_exit; proc exit args {kill_me}");
        QVERIFY(w.waitUntilIdle());
        QVERIFY(QFile::exists("t.ncdb") == false);
        w.session().kill();
        QTRY_VERIFY_WITH_TIMEOUT(!w.simulationRunning(), 10000);
        HAS(o.text(), "the simulator wrote no coverage database");
    }

    void coverageOfAVerilogModuleOnly() {
        Opened o;
        if (!o.d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        if (!o.d.prepare("module m; reg r; initial begin r = 0; #5 r = 1; end endmodule\n", "m.v"))
            QSKIP("this nvc does not read Verilog");
        o.window(o.d.environment());
        QVERIFY(o.start({"-coverage", "work.m"}));
        o.w->stopSimulation();
        QVERIFY(o.w->waitForCoverageTool());
        HAS(o.text(), "the coverage database has no items");
    }

#ifndef Q_OS_WIN
    void anOlderSimulator() {
        OPEN(o);
        o.wrapped("  *--log=none*) echo \"** Fatal: unrecognised option '--log=none'\" >&2; exit 1;;\n"
                  "  *--format=json*) echo '** Fatal: unknown format json' >&2; exit 1;;");
        SimWindow& old = *o.w;
        QVERIFY(old.startSimulation({"-coverage", "-do", "run 7 ns", "work.t"}));
        QTRY_VERIFY_WITH_TIMEOUT(o.text().contains("started again, recording every signal"), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(old.simulationRunning(), 20000);
        QVERIFY(old.waitUntilIdle());
        QVERIFY(!old.sessionArguments().contains("--log=none"));
        QCOMPARE(old.logBlocker(), QString("This nvc records every signal"));
        old.logSignals({"t.clk"}, true); // has nothing to add
        QVERIFY(old.userLogs().isEmpty());
        QVERIFY(old.store()->findSignal("t.clk") != lvd::wave::kNoSignal);
        // the next start knows
        const auto again = o.text().count("started again");
        QVERIFY(o.start({"-coverage", "work.t"}));
        QCOMPARE(o.text().count("started again"), again);
        // coverage is read in the older format
        QSignalSpy loaded(&old, &SimWindow::coverageLoaded);
        old.stopSimulation();
        QTRY_COMPARE_WITH_TIMEOUT(loaded.count(), 1, 20000);
    }

    void coverageToolsThatFail() {
        OPEN(o);
        QVERIFY(o.start({"-coverage", "work.t"}));
        w.stopSimulation();
        QVERIFY(w.waitForCoverageTool());
        o.wrapped("  *--cover-export*) exit 0;;");
        QSignalSpy none(o.w.get(), &SimWindow::coverageLoaded);
        QVERIFY(o.w->openCoverage({"t.ncdb"}));
        QVERIFY(o.w->waitForCoverageTool());
        HAS(o.w->lastError(), "nvc wrote no export");
        o.wrapped(
            "  *--cover-export*) while [ \"$1\" != -o ]; do shift; done; echo '{\"no' > \"$2\"; exit 0;;");
        QVERIFY(o.w->openCoverage({"t.ncdb"}));
        QVERIFY(o.w->waitForCoverageTool());
        HAS(o.w->lastError(), "cannot read the coverage export");
        QVERIFY(o.w->coverageDatabases().isEmpty());
    }

    void coverageInAFolderThatIsReadOnly() {
        if (geteuid() == 0)
            QSKIP("root writes everywhere");
        OPEN(o);
        const QByteArray before = qgetenv("XDG_DATA_HOME");
        QTemporaryDir data;
        qputenv("XDG_DATA_HOME", QFile::encodeName(data.path()));
        // The library is written by the elaboration, the folder of the sources is not.
        QFile::setPermissions(o.d.dir.path(), QFile::ReadOwner | QFile::ExeOwner);
        const QString place = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        const bool started = o.start({"-coverage", "work.t"});
        const QString database = w.sessionCoverageFile();
        w.stopSimulation();
        w.waitForCoverageTool();
        QFile::setPermissions(o.d.dir.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        before.isNull() ? qunsetenv("XDG_DATA_HOME") : qputenv("XDG_DATA_HOME", before);
        QVERIFY(started);
        HAS(o.text(), "is not writable; the coverage database goes to");
        QVERIFY2(database.startsWith(place) && database.endsWith("coverage/t.ncdb"), qPrintable(database));
        QCOMPARE(w.coverageDatabases(), QStringList{database});
    }

    void aToolThatCannotRun() {
        OPEN(o);
        auto e = o.d.environment();
        e.nvc = o.d.file("nowhere/nvc").toStdString();
        o.window(e);
        o.w->viewLibraryUnit("work.t", {});
        QVERIFY(o.w->waitForLibraryTool());
        HAS(o.text(), "** View Source: nvc does not name the source file of work.t (");
    }
#endif

    void layoutsAndFormatsThroughTheMenus() {
        OPEN(o);
        QVERIFY(o.start({"-do", "add wave /t/clk /t/count; run 20 ns", "work.t"}));
        QCOMPARE(w.wave()->rowCount(), 2);
        {
            Asked a(w, {o.d.file("rows.lvdlayout"), o.d.file("rows.do")});
            o.choose("Save wave layout...");
            o.choose("Save wave format (.do)...");
            QCOMPARE(a.seen, QStringList({"Save wave layout", "Save wave format"}));
        }
        QVERIFY(QFileInfo::exists(o.d.file("rows.lvdlayout")));
        QVERIFY(QFileInfo::exists(o.d.file("rows.do")));
        QVERIFY(w.applyWaveOp("delete " + o.row(0) + ',' + o.row(1)));
        QCOMPARE(w.wave()->rowCount(), 0);
        QVERIFY(w.waveLayoutModified());
        {
            Asked a(w, {"", o.d.file("rows.lvdlayout")});
            o.choose("Load wave layout...");
            QCOMPARE(w.wave()->rowCount(), 0);
            o.choose("Load wave layout...");
        }
        QCOMPARE(w.wave()->rowCount(), 2);
        QVERIFY(!w.waveLayoutModified());
        QVERIFY(!w.waveSetupUnsaved());
        QVERIFY(w.applyWaveOp("delete " + o.row(0) + ',' + o.row(1)));
        {
            Asked a(w, {o.d.file("rows.do")});
            o.choose("Load wave format (.do)...");
        }
        QCOMPARE(w.wave()->rowCount(), 2);
    }

    void doFilesThroughTheMenu() {
        OPEN(o);
        o.click("runDoFile"); // nobody to answer
        w.runDoFile({});
        put("steps.do", "run 5 ns\n");
        QVERIFY(o.start());
        {
            Asked a(w, {o.d.file("steps.do")});
            o.click("runDoFile");
            QCOMPARE(a.seen, QStringList{"Run do file"});
        }
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.recentDoFiles(), QStringList{o.d.file("steps.do")});
        w.transcript()->submitCommand("do {" + o.d.file("steps.do") + "}");
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.recentDoFiles().size(), 1);
        auto* recent = w.findChild<QMenu*>("recentDoMenu");
        emit recent->aboutToShow();
        QCOMPARE(recent->actions().size(), 3);
        recent->actions().last()->trigger();
        QVERIFY(w.recentDoFiles().isEmpty());
        emit recent->aboutToShow();
        QCOMPARE(recent->actions().size(), 1);
        QVERIFY(!recent->actions().first()->isEnabled());
    }

    void waveformFilesThroughTheMenu() {
        OPEN(o);
        put("a.vcd", vcd(10));
        put("2nd run.vcd", vcd(12));
        put("bad.vcd", "$scope module a $end\n$var wire x ! c $end\n$enddefinitions $end\n");
        w.closeWaveFile(); // none is open
        w.reloadWaveFile();
        {
            Asked a(w, {o.d.file("a.vcd"), o.d.file("bad.vcd"), "OK", o.d.file("2nd run.vcd")});
            o.click("openWaveFile");
            QVERIFY(w.waveFileOpen());
            QCOMPARE(w.logBlocker(), QString("This is a waveform file: nothing is being recorded"));
            o.click("openDataset");
            QCOMPARE(a.texts.size(), 1);
            HAS(a.texts.value(0), "open dataset: ");
            o.click("openDataset"); // a name must begin with a letter
            QCOMPARE(a.left(), 0);
        }
        HAS(o.text(), "Dataset ds_2nd_run:");

        // commands typed while a file is shown
        w.transcript()->submitCommand("add wave /t/clk");
        w.transcript()->submitCommand("add wave ds_2nd_run:/t/clk");
        w.transcript()->submitCommand("# a remark");
        QCOMPARE(w.wave()->rowCount(), 2);
        // the two files differ at 10 ns and not within 2 ns
        QVERIFY(w.applyWaveOp("compare-datasets - ds_2nd_run"));
        QVERIFY(w.applyWaveOp("difference next"));
        QVERIFY(!w.applyWaveOp("compare-datasets - ds_2nd_run - 2ns"));
        HAS(w.lastError(), "wave op: ");
        QVERIFY(!w.applyWaveOp("compare-datasets - none"));
        QVERIFY(!w.lastError().isEmpty());
        for (const char* op : {"move-to-group none -", "divider-above none", "analog-range none auto",
                               "compare-with ds_2nd_run none"}) {
            QVERIFY(!w.applyWaveOp(op));
            QCOMPARE(w.lastError(), QString("wave op: no row named none"));
        }
        QVERIFY(w.applyWaveOp("compare-with ds_2nd_run " + o.row(0) + " 1ps"));
        QVERIFY(w.applyWaveOp("select " + o.row(0)));
        QVERIFY(w.applyWaveOp("divider-below " + o.row(0)));
        QVERIFY(w.applyWaveOp("edit " + o.row(0)));

        o.click("closeWaveFile");
        QVERIFY(!w.waveFileOpen());
        HAS(o.text(), "---- a.vcd closed ----");
        w.transcript()->submitCommand("stop-nothing");
        QVERIFY(!w.waveFileOpen());

        // next to a running simulation a file is a dataset
        QVERIFY(o.start());
        QVERIFY(w.openChosenWaveFile(o.d.file("a.vcd")));
        QVERIFY(!w.waveFileOpen());
        HAS(o.text(), "Dataset a:");
    }

    // The check compared a relative name with the working directory of the moment.
    void aFileTheSimulationIsWriting() {
        OPEN(o);
        put("dump.fst", "not finished");
        put("p/demo.lvdproj", "[project]\nname = demo\n[library work]\nfile = ../t.vhd\n");
        QVERIFY(o.start({"+DUMP=dump.fst", "work.t"}));
        QVERIFY(!w.openDataset(o.d.file("dump.fst")));
        HAS(w.lastError(), "the simulation is still writing");
        QVERIFY(w.openProject(o.d.file("p/demo.lvdproj"))); // changes the working directory
        QVERIFY(w.simulationRunning());
        QVERIFY(!w.openDataset(o.d.file("dump.fst")));
        HAS(w.lastError(), "the simulation is still writing");
        w.stopSimulation();
        QVERIFY(!w.openDataset(o.d.file("dump.fst"))); // a text
        QVERIFY(!w.lastError().contains("still writing"));
    }

    void breakpointsOfFilesElsewhere() {
        OPEN(o);
        w.addLineBreakpoint("nowhere.vhd", 3);
        HAS(o.text(), "no breakpoint at nowhere.vhd:3: the file is not in");
        QVERIFY(!w.toggleLineBreakpoint({}, 3));
        QVERIFY(!w.toggleLineBreakpoint("t.vhd", 0));
        w.setLineBreakpointProperties({}, 3, "x", 0, {});
        w.setLineBreakpointEnabled("t.vhd", 10, false); // there is none
        w.deleteLineBreakpoint("t.vhd", 10);
        QVERIFY(w.lineBreakpoints().items().isEmpty());

        // the project knows where the file is
        put("sub/p.lvdproj", "[project]\nname = p\n[library work]\nfile = ../t.vhd\nfile = src/other.vhd\n");
        QVERIFY(w.openProject(o.d.file("sub/p.lvdproj")));
        w.addLineBreakpoint("t.vhd", 10);
        QCOMPARE(w.lineBreakpoints().items().size(), 1);
        QCOMPARE(w.lineBreakpoints().items().first().file, o.d.file("t.vhd"));
        w.project()->close();
        QDir::setCurrent(o.d.dir.path());

        // one that is off is not given to the simulator, until it is on again
        const QString file = o.d.file("t.vhd");
        w.setLineBreakpointEnabled(file, 10, false);
        QVERIFY(o.start());
        w.sendCommand("run 6 ns");
        QVERIFY(w.waitUntilIdle());
        QVERIFY(!w.stoppedAtSource());
        w.setLineBreakpointEnabled(file, 10, true);
        w.setLineBreakpointEnabled(file, 10, true);
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.lineBreakpoints().items().first().state, LineBreakpoint::State::Verified);
        w.setLineBreakpointProperties(file, 10, {}, 0, {}); // as it is
        QCOMPARE(w.lineBreakpoints().items().first().state, LineBreakpoint::State::Verified);
        w.sendCommand("run 10 ns");
        QVERIFY(w.waitUntilIdle());
        QVERIFY(w.stoppedAtSource());
        // a variable of a dataset has no declaration
        QVERIFY(w.declarationBlocker().isEmpty());
        w.selectFrame(99);
        QCOMPARE(w.selectedFrame(), 0);

        // a condition nobody can read is refused, now and at the next start
        w.setLineBreakpointProperties(file, 11, "((", 0, {});
        QVERIFY(w.waitUntilIdle());
        const auto refused = [&] {
            const int i = w.lineBreakpoints().indexOf(file, 11);
            return i >= 0 && w.lineBreakpoints().items()[i].state == LineBreakpoint::State::Rejected &&
                   !w.lineBreakpoints().items()[i].note.isEmpty();
        };
        QVERIFY(refused());
        w.stopSimulation();
        QVERIFY(o.start());
        QVERIFY(refused());
    }

    void docksByTheirOtherNames() {
        OPEN(o);
        const auto shown = [&](const char* dock) { return !w.findChild<QDockWidget*>(dock)->isHidden(); };
        for (const auto& [name, dock] : {std::pair{"callstack", "stackDock"},
                                         {"variables", "localsDock"},
                                         {"coverage", "coverageDock"},
                                         {"problems", "problemsDock"},
                                         {"sim", "structureDock"}}) {
            QVERIFY(w.setDockVisible(name, false));
            QVERIFY2(!shown(dock), dock);
            QVERIFY(w.setDockVisible(name, true));
            QVERIFY2(shown(dock), dock);
        }
        QVERIFY(!w.setDockVisible("kitchen", true));
        w.setRecordMemories(true);
        QVERIFY(w.findChild<QAction*>("recordMemories")->isChecked());
        QVERIFY(o.start());
        QVERIFY(w.sessionArguments().join(' ').contains("--dump-arrays"));

        // the documents of the program
        QAction* tutorial = w.findChild<QAction*>("helpTutorial");
        if (tutorial->isEnabled()) {
            tutorial->trigger();
            QVERIFY(w.documentViewer() != nullptr && w.documentViewer()->isVisible());
        }
    }

    void nothingToDoWithoutASimulation() {
        OPEN(o);
        w.transcript()->submitCommand("quit -sim");
        HAS(o.text(), "** No simulation is running");
        emit w.processes()->openRequested({}, 0);
        HAS(o.text(), "The source file of this process is not known");
        w.logSignals({"t.clk"}, true);
        QCOMPARE(w.logBlocker(), QString("Needs a running simulation"));
        QVERIFY(o.start());
        const auto before = w.userLogs();
        w.logSignals({"t.nobody"}, true);
        QCOMPARE(w.userLogs(), before);
        w.logSignals({"t.count"}, true);
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.userLogs().size(), before.size() + 1);
        w.sendCommand("nolog -r /*"); // overrides all before
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.userLogs().size(), 1);
    }

    void aShellWithoutTheLogCommand() {
        OPEN(o);
        QVERIFY(o.start());
        w.sendCommand("proc ::lvd::logNames args {error {the disk is full}}");
        QVERIFY(w.waitUntilIdle());
        put("one.do", "add wave /t/clk\n");
        put("two.do", "add wave /t/count\n");
        QVERIFY(w.loadWaveFormat("one.do")); // the rows of a file are recorded from now on
        QVERIFY(w.waitUntilIdle());
        HAS(o.text(), "** Recording: the disk is full");
        QCOMPARE(w.logBlocker(), QString());
        w.sendCommand("proc ::lvd::logNames args {error {no log command here}}");
        QVERIFY(w.waitUntilIdle());
        QVERIFY(w.loadWaveFormat("two.do"));
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.logBlocker(), QString("This nvc records every signal"));
    }

    void libraryFoldersOfTheDialog() {
        OPEN(o);
        QDir().mkpath("one");
        QDir().mkpath("two");
        w.setLibraryFolders({o.d.file("one"), o.d.file("two")});
        CompileLibsDialog* dialog = w.showCompileLibraries();
        emit dialog->libraryFolderRemoved(o.d.file("one"));
        QCOMPARE(w.libraryFolders(), QStringList{o.d.file("two")});
        emit dialog->librariesCompiled(o.d.file("one"));
        QCOMPARE(w.libraryFolders(), QStringList({o.d.file("two"), o.d.file("one")}));
        HAS(o.text(), "Library folder added:");
        // a source is looked for in them as well
        put("one/deep.vhd", "-- here\n");
        QVERIFY(w.declarationSourceFile("deep.vhd").endsWith("one/deep.vhd"));
        QVERIFY(w.declarationSourceFile({}).isEmpty());
        dialog->close();
    }

    void sourcesOfLibraryUnits() {
        OPEN(o);
        QCOMPARE(w.librarySourceBlocker({}, {}), QString("Select a design unit"));
        w.viewLibraryUnit("work", {}); // no unit
        QVERIFY(w.source()->filePath().isEmpty());
        w.viewLibraryUnit("work.missing", {});
        w.viewLibraryUnit("work.t", {});
        HAS(o.text(), "still looking up the previous unit");
        QVERIFY(w.waitForLibraryTool());
        HAS(o.text(), "** View Source: nvc does not name the source file of work.missing");
        // the project is faster than nvc
        put("p.lvdproj", "[project]\nname = p\n[library work]\nfile = t.vhd\n");
        QVERIFY(w.openProject(o.d.file("p.lvdproj")));
        QCOMPARE(w.librarySourceBlocker("work.t", "a"), QString());
        w.viewLibraryUnit("work.t", "a");
        QCOMPARE(w.source()->filePath(), o.d.file("t.vhd"));
        // a source that cannot be opened
        QDir().mkpath("folder.vhd");
        QVERIFY(!w.jumpToSource({o.d.file("folder.vhd"), 1, 0, {}}));
    }

    void closingWithAChangedProject() {
        OPEN(o);
        put("p.lvdproj", "[project]\nname = p\n[library work]\nfile = t.vhd\n");
        QVERIFY(w.openProject(o.d.file("p.lvdproj")));
        QVERIFY(w.project()->addLibrary("util"));
        {
            Asked a(w, {"Cancel"});
            QVERIFY(!w.close());
            HAS(a.texts.value(0), "Save the changes of project p?");
        }
        QVERIFY(w.isVisible());
        QVERIFY(w.close());
        QFile f("p.lvdproj");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(!f.readAll().contains("util")); // automated runs write nothing
    }

    // The question is only asked where somebody can see it: this one runs in a virtual X screen (_x11).
    void theQuestionForUnsavedRows() {
        if (QGuiApplication::platformName() != QLatin1String("xcb"))
            QSKIP("needs a screen of its own");
        OPEN(o);
        QVERIFY(o.start());
        QVERIFY(w.askToSaveWaveSetup());
        o.w->transcript()->submitCommand("add wave /t/clk");
        QVERIFY(w.waitUntilIdle());
        QVERIFY(w.waveSetupUnsaved());
        {
            Asked a(w, {"Cancel"});
            QVERIFY(!w.close());
            HAS(a.texts.value(0), "The rows of the wave window were changed and not saved");
            HAS(a.texts.value(0), "Save them before closing the window?");
        }
        QVERIFY(w.isVisible());
        {
            Asked a(w, {"Save to a file...", o.d.file("kept.lvdlayout")});
            w.close();
            QCOMPARE(a.seen.size(), 2);
        }
        QVERIFY(QFileInfo::exists(o.d.file("kept.lvdlayout")) || QFileInfo::exists(o.d.file("kept.do")));
        // kept without a file: they are there at the next start
        o.window(o.d.environment());
        QVERIFY(o.start());
        const int before = o.w->wave()->rowCount();
        o.w->transcript()->submitCommand("add wave /t/count");
        QVERIFY(o.w->waitUntilIdle());
        {
            Asked a(*o.w, {"Keep for the next start"});
            QVERIFY(o.w->close());
            QCOMPARE(a.left(), 0);
        }
        o.window(o.d.environment());
        QVERIFY(o.start());
        QCOMPARE(o.w->wave()->rowCount(), before + 1);
        o.w->transcript()->submitCommand("add wave /t/count");
        QVERIFY(o.w->waitUntilIdle());
        {
            Asked a(*o.w, {"Discard"});
            QVERIFY(o.w->close());
        }
    }

    void projectsThatCannotBeRead() {
        OPEN(o);
        o.click("saveProject"); // nothing is open: nothing happens
        for (int i = 0; i < 9; ++i) {
            const QString name = QStringLiteral("p%1.lvdproj").arg(i);
            put(name, "[project]\nname = p\n[library work]\n");
            QVERIFY(w.openProject(o.d.file(name)));
        }
        QCOMPARE(w.recentProjects().size(), int(SimWindow::kRecentProjectsLimit));
        QVERIFY(!w.recentProjects().contains(o.d.file("p0.lvdproj")));
        put("build.do", "vlib work\nvcom t.vhd\nfrobnicate all\n");
        QVERIFY(!w.importProject(o.d.file("build.do"), o.d.file("no/folder/x.lvdproj")));
        QVERIFY(!w.lastError().isEmpty());
        QVERIFY(w.importProject(o.d.file("build.do"), o.d.file("got.lvdproj")));
        HAS(o.text(), "** Warning: (import) ");
        QCOMPARE(w.project()->project().fileCount(), 1u);
    }
};

QTEST_MAIN(TestWindowAnswers)
#include "test_window_answers.moc"
