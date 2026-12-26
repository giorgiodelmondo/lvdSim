// SPDX-License-Identifier: GPL-3.0-or-later
// Waveform files without a simulation: open (FST and VCD), the commands on them, reload, drag and drop, the
// command line, and a simulation before and after.
#include "app/gui_options.hpp"
#include "app/objects_pane.hpp"
#include "app/sim_window.hpp"
#include "app/startup_actions.hpp"
#include "app/structure_pane.hpp"
#include "app/transcript_widget.hpp"
#include "app/wave_file.hpp"
#include "nvc_test_design.hpp"
#include "wave/list_window.hpp"
#include "wave/wave_widget.hpp"

#include <QAction>
#include <QDropEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QTemporaryDir>
#include <QtTest>

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;

namespace {

/// A counter in scope tb.dut, `steps` steps of 10 time units.
QByteArray vcd(int steps, const char* unit = "1ns") {
    QByteArray t = QByteArray("$timescale ") + unit +
                   " $end\n$scope module tb $end\n$var wire 1 ! clk $end\n$scope module dut $end\n"
                   "$var wire 8 # count [7:0] $end\n$upscope $end\n$upscope $end\n$enddefinitions $end\n";
    for (int i = 0; i <= steps; ++i)
        t += "#" + QByteArray::number(i * 10) + "\n" + (i % 2 ? "1" : "0") + "!\nb" +
             QByteArray::number(i, 2) + " #\n";
    return t;
}

void write(const QString& path, const QByteArray& data) {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(data);
}

struct Window {
    QTemporaryDir dir;
    SimWindow w;
    Window()
        : w(lvd::tools::discoverEnvironment(), dir.filePath("settings.ini")) {
        w.setDialogsEnabled(false);
        w.waveFile()->setPollInterval(40);
    }
    QString file(const char* name) const { return dir.filePath(name); }
};

const char* kDesign = R"(
library ieee; use ieee.std_logic_1164.all;
entity t is end;
architecture a of t is
  signal clk : std_logic := '0';
begin
  clk <= not clk after 5 ns;
end;
)";

} // namespace

class TestWaveFile : public QObject {
    Q_OBJECT
private slots:
    void aFileFillsTheWindow() {
        Window t;
        write(t.file("a.vcd"), vcd(20));
        QVERIFY(t.w.openWaveFile(t.file("a.vcd")));
        QVERIFY(t.w.waveFileOpen());
        QVERIFY(!t.w.simulationRunning());
        QVERIFY(t.w.windowTitle().contains("a.vcd"));
        QCOMPARE(t.w.structure()->scopeCount(), 2);
        QCOMPARE(t.w.objects()->signalCount(), 2);
        for (const char* n : {"run", "runAll", "break", "stop", "stepDelta", "continue", "restart"})
            QVERIFY2(!t.w.findChild<QAction*>(n)->isEnabled(), n);
        QVERIFY(!t.w.findChild<QLineEdit*>("runLength")->isEnabled());

        t.w.sendCommand("add wave -r /*; wave cursor add -time 50ns ; wave zoom range 20ns 100ns");
        QCOMPARE(t.w.wave()->rowCount(), 2);
        QCOMPARE(*t.w.wave()->cursorTime(0), 50.0);
        QVERIFY(std::abs(t.w.wave()->view().startTime - 20) < 0.5);
        t.w.sendCommand("add list /tb/dut/count");
        QCOMPARE(t.w.list()->model()->signalColumns().size(), std::size_t(1));
        t.w.sendCommand("delete wave /tb/clk");
        QCOMPARE(t.w.wave()->rowCount(), 1);
        QVERIFY(t.w.wave()->addExpression("e", "tb.dut.count + 1"));

        const auto said = [&](const char* text) { return t.w.transcript()->text().contains(text); };
        t.w.sendCommand("run 100 ns");
        QVERIFY(said("run needs a simulation"));
        t.w.sendCommand("wave zoom sideways");
        QVERIFY(said("sideways"));
        QVERIFY(t.w.waitUntilIdle(1000));

        t.w.closeWaveFile();
        QVERIFY(!t.w.waveFileOpen());
        QVERIFY(t.w.store() == nullptr);
        QCOMPARE(t.w.structure()->scopeCount(), 0);
        t.w.sendCommand("add wave /tb/clk");
        QVERIFY(said("No simulation is running"));
    }

    void badFilesChangeNothing() {
        Window t;
        QVERIFY(!t.w.openWaveFile(t.file("none.fst")));
        QVERIFY(t.w.lastError().contains("none.fst"));
        write(t.file("bad.vcd"), "$scope module a $end\n$var wire x ! c $end\n$enddefinitions $end\n");
        QVERIFY(!t.w.openWaveFile(t.file("bad.vcd")));
        write(t.file("text.fst"), "just a text\n");
        QVERIFY(!t.w.openWaveFile(t.file("text.fst")));
        QVERIFY(!t.w.waveFileOpen());
        write(t.file("a.vcd"), vcd(4));
        QVERIFY(t.w.openWaveFile(t.file("a.vcd")));
        QVERIFY(!t.w.openWaveFile(t.file("bad.vcd")));
        QVERIFY(t.w.waveFilePath().endsWith("a.vcd"));
        QVERIFY(t.w.store() != nullptr);
    }

    void rowsStayForAnotherRunAndGoForAnotherDesign() {
        Window t;
        write(t.file("a.vcd"), vcd(20));
        write(t.file("b.vcd"), vcd(40));
        write(t.file("c.vcd"), "$timescale 1ns $end\n$scope module other $end\n$var wire 1 ! z $end\n"
                               "$upscope $end\n$enddefinitions $end\n#0\n0!\n#5\n1!\n");
        QVERIFY(t.w.openWaveFile(t.file("a.vcd")));
        t.w.sendCommand("add wave -r /*");
        QVERIFY(t.w.openWaveFile(t.file("b.vcd")));
        QCOMPARE(t.w.wave()->rowCount(), 2);
        QCOMPARE(t.w.store()->endTime(), 400);
        QVERIFY(t.w.openWaveFile(t.file("c.vcd")));
        QCOMPARE(t.w.wave()->rowCount(), 0);
        QVERIFY(!t.w.waveSetupUnsaved());
    }

    void aChangedFileIsReadAgain() {
        Window t;
        write(t.file("a.vcd"), vcd(20));
        QVERIFY(t.w.openWaveFile(t.file("a.vcd")));
        t.w.sendCommand("add wave -r /*");
        t.w.sendCommand("wave cursor add -time 50ns");
        t.w.structure()->selectScope("tb.dut");
        QSignalSpy again(&t.w, &SimWindow::waveFileReloaded);
        QTest::qWait(200);
        QCOMPARE(again.count(), 0); // nothing changed
        write(t.file("a.vcd"), vcd(60));
        QVERIFY(again.wait(10000));
        QCOMPARE(t.w.store()->endTime(), 600);
        QCOMPARE(t.w.wave()->rowCount(), 2);
        QCOMPARE(*t.w.wave()->cursorTime(0), 50.0);
        QCOMPARE(t.w.structure()->currentScope(), QString("tb.dut"));
        QCOMPARE(t.w.objects()->signalCount(), 1); // still the scope's

        // A broken file: the old data stays; a good one after it is read.
        QSignalSpy failed(t.w.waveFile(), &WaveFile::reloadFailed);
        write(t.file("a.vcd"), "$scope module a $end\n$var wire x ! c $end\n$enddefinitions $end\n");
        QVERIFY(failed.wait(10000));
        QCOMPARE(t.w.store()->endTime(), 600);
        QFile::remove(t.file("a.vcd"));
        QTest::qWait(200);
        QVERIFY(t.w.waveFileOpen());
        again.clear();
        write(t.file("a.vcd"), vcd(70));
        QVERIFY(again.wait(10000));
        QCOMPARE(t.w.store()->endTime(), 700);
        QCOMPARE(failed.count(), 1);

        // Switched off: told, not read.
        t.w.waveFile()->setAutoReload(false);
        QSignalSpy told(t.w.waveFile(), &WaveFile::changedOnDisk);
        again.clear();
        write(t.file("a.vcd"), vcd(80));
        QVERIFY(told.wait(10000));
        QTest::qWait(200);
        QCOMPARE(told.count(), 1);
        QCOMPARE(again.count(), 0);
        t.w.reloadWaveFile();
        QVERIFY(t.w.waitForWaveFile());
        QCOMPARE(t.w.store()->endTime(), 800);

        // Closed while it is read: the result is dropped.
        t.w.reloadWaveFile();
        t.w.closeWaveFile();
        QVERIFY(t.w.waitForWaveFile());
        QTest::qWait(50);
        QVERIFY(t.w.store() == nullptr);
    }

    void aReloadLeavesTheRenameEditorOpen() {
        Window t;
        write(t.file("a.vcd"), vcd(20));
        t.w.show();
        QVERIFY(t.w.openWaveFile(t.file("a.vcd")));
        t.w.sendCommand("add wave -r /*");
        t.w.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&t.w));
        QVERIFY(t.w.wave()->beginRename(1));
        auto* editor = t.w.wave()->findChild<QLineEdit*>("renameEditor");
        QVERIFY(editor != nullptr);
        editor->setText("half a na");
        QSignalSpy again(&t.w, &SimWindow::waveFileReloaded);
        write(t.file("a.vcd"), vcd(30));
        QVERIFY(again.wait(10000));
        QCoreApplication::processEvents();
        QVERIFY(t.w.wave()->findChild<QLineEdit*>("renameEditor") == editor);
        QVERIFY(editor->isVisible());
        QCOMPARE(editor->text(), QString("half a na"));
        editor->setText("name");
        QTest::keyClick(editor, Qt::Key_Return);
        QCOMPARE(QString::fromStdString(t.w.wave()->rowName(1)), QString("name"));
    }

    void aFileThatKeepsGrowingIsToldOfOnce() {
        Window t;
        const auto count = [&](const char* text) { return t.w.transcript()->text().count(text); };
        const char* const cut = "ends inside a value change";
        write(t.file("a.vcd"), vcd(20) + "#300\n1");
        QVERIFY(t.w.openWaveFile(t.file("a.vcd")));
        QCOMPARE(count(cut), 1);
        QSignalSpy again(&t.w, &SimWindow::waveFileReloaded);
        QSignalSpy failed(t.w.waveFile(), &WaveFile::reloadFailed);
        for (int steps : {40, 50}) {
            again.clear();
            write(t.file("a.vcd"), vcd(steps) + "#900\n1");
            QVERIFY(again.wait(10000));
        }
        QCOMPARE(count(cut), 1);
        for (int lines : {1, 3}) {
            failed.clear();
            write(t.file("a.vcd"), QByteArray(lines, '\n') + "$var wire x ! c $end\n");
            QVERIFY(failed.wait(10000));
        }
        QCOMPARE(count("the old data stays"), 1);
        // Asked for by hand it is told again.
        failed.clear();
        t.w.reloadWaveFile();
        QVERIFY(failed.wait(10000));
        QCOMPARE(count("the old data stays"), 2);
    }

    void closingDoesNotWaitForAReload() {
        QTemporaryDir dir;
        const QString file = dir.filePath("big.vcd");
        write(file, vcd(400000));
        auto w = std::make_unique<WaveFile>();
        QElapsedTimer t;
        t.start();
        QVERIFY(w->open(file).store != nullptr);
        const qint64 whole = t.restart();
        w->reload();
        QVERIFY(w->loading());
        w.reset();
        QVERIFY2(t.elapsed() < whole / 3, qPrintable(QString("%1 ms of %2 ms").arg(t.elapsed()).arg(whole)));
        qInfo("load %lld ms, closed after %lld ms", static_cast<long long>(whole),
              static_cast<long long>(t.elapsed()));
    }

    void onlyTheMenuStoresTheRowNameSetting() {
        QTemporaryDir dir;
        const auto window = [&] {
            return std::make_unique<SimWindow>(lvd::tools::discoverEnvironment(),
                                               dir.filePath("settings.ini"));
        };
        write(dir.filePath("a.vcd"), vcd(20));
        write(dir.filePath("w.do"), "add wave /tb/clk\nconfigure wave -signalnamewidth 1\n");
        auto w = window();
        w->setDialogsEnabled(false);
        QVERIFY(w->openWaveFile(dir.filePath("a.vcd")));
        QMenu menu;
        w->wave()->populateViewMenu(&menu);
        menu.findChild<QAction*>("names_2")->trigger();
        QCOMPARE(w->wave()->nameLevels(), 2);
        w->sendCommand("do {" + dir.filePath("w.do") + "}");
        QCOMPARE(w->wave()->nameLevels(), 1); // for this session
        w->sendCommand("configure wave -signalnamewidth 0");
        w = window();
        QCOMPARE(w->wave()->nameLevels(), 2);
    }

    void datasetsFollowTheUnitOfTheFile() {
        Window t;
        write(t.file("a.vcd"), vcd(20, "1ns"));
        write(t.file("ref.vcd"), vcd(20, "1ns"));
        write(t.file("fine.vcd"), vcd(20, "1ps"));
        QVERIFY(t.w.openWaveFile(t.file("a.vcd")));
        QVERIFY(t.w.openDataset(t.file("ref.vcd")));
        QVERIFY(t.w.openWaveFile(t.file("fine.vcd")));
        QCOMPARE(t.w.wave()->space().datasetShared("ref")->endTime(), 200000);
    }

    void aDatasetKeepsItsTimesOverACoarserUnit() {
        Window t;
        write(t.file("ps.vcd"), vcd(20, "1ps"));
        write(t.file("us.vcd"), vcd(20, "1us"));
        write(t.file("ref.vcd"), vcd(20, "1ps"));
        write(t.file("long.vcd"), "$timescale 1ns $end\n$scope module tb $end\n$var wire 1 ! clk $end\n"
                                  "$upscope $end\n$enddefinitions $end\n#0\n0!\n#1000000000000000\n1!\n");
        const auto endOf = [&](const char* name) {
            const auto ds = t.w.wave()->space().datasetShared(name);
            return ds ? static_cast<qint64>(ds->endTime()) : -1;
        };
        const auto said = [&](const char* text) { return t.w.transcript()->text().contains(text); };
        QVERIFY(t.w.openWaveFile(t.file("ps.vcd")));
        QVERIFY(t.w.openDataset(t.file("ref.vcd")));
        QVERIFY(!said("rounded"));
        QVERIFY(t.w.openWaveFile(t.file("us.vcd")));
        QCOMPARE(endOf("ref"), 0);
        QVERIFY(said("dataset ref has a finer time unit than the waveform: 40 of its changes"));
        QVERIFY(t.w.openDataset(t.file("long.vcd")));
        QCOMPARE(endOf("long"), 1000000000000);
        QVERIFY(t.w.openWaveFile(t.file("ps.vcd")));
        QCOMPARE(endOf("ref"), 200);
        QCOMPARE(t.w.wave()->space().datasetShared("ref")->signal(0).time(1), 10);
        // Times that do not fit at all: not shown, and back with the next waveform that has room for them.
        QCOMPARE(endOf("long"), 1000000000000000000);
        write(t.file("fs.vcd"), vcd(20, "1fs"));
        QVERIFY(t.w.openWaveFile(t.file("fs.vcd")));
        QCOMPARE(endOf("long"), -1);
        QVERIFY(said("dataset long cannot be shown"));
        QVERIFY(!t.w.openDataset(t.file("long.vcd"))); // the name is taken still
        QVERIFY(t.w.openWaveFile(t.file("us.vcd")));
        QCOMPARE(endOf("long"), 1000000000000);
        QVERIFY(t.w.closeDataset("long"));
        QVERIFY(!t.w.closeDataset("long"));
    }

    void dropAFile() {
        Window t;
        write(t.file("a.vcd"), vcd(20));
        write(t.file("b.vcd"), vcd(20));
        const auto drop = [&](const QStringList& files) {
            QMimeData mime;
            QList<QUrl> urls;
            for (const QString& f : files)
                urls << QUrl::fromLocalFile(f);
            mime.setUrls(urls);
            QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &mime, Qt::LeftButton, {});
            enter.ignore();
            QApplication::sendEvent(&t.w, &enter);
            if (!enter.isAccepted())
                return false;
            QDropEvent e(QPointF(5, 5), Qt::CopyAction, &mime, Qt::LeftButton, {});
            QApplication::sendEvent(&t.w, &e);
            QCoreApplication::processEvents();
            return true;
        };
        QVERIFY(!drop({t.file("notes.txt")}));
        QVERIFY(!t.w.waveFileOpen());
        QVERIFY(drop({t.file("a.vcd"), t.file("b.vcd")}));
        QVERIFY(t.w.waveFilePath().endsWith("a.vcd"));
        QCOMPARE(t.w.wave()->datasetNames(), QStringList{"b"});
    }

    void theCommandLine() {
        Window t; // for its folder
        write(t.file("a.fst"), "x");
        const QString a = t.file("a.fst");
        auto o = parseGuiOptions({a, "B.VCD", "--dataset", "x=c.fst"});
        QCOMPARE(o.waveFile, a);
        QCOMPARE(o.datasets, (QStringList{"B.VCD", "x=c.fst"}));
        QVERIFY(o.vsimArgs.isEmpty());
        // A unit called vcd in a library is no file, until there is one of that name.
        const QString before = QDir::currentPath();
        QVERIFY(QDir::setCurrent(t.dir.path()));
        o = parseGuiOptions({"work.vcd"});
        QVERIFY(o.waveFile.isEmpty());
        QCOMPARE(o.vsimArgs, QStringList{"work.vcd"});
        write("work.vcd", "x");
        o = parseGuiOptions({"work.vcd"});
        QCOMPARE(o.waveFile, QString("work.vcd"));
        QVERIFY(QDir::setCurrent(before));
        o = parseGuiOptions({"runs/none.vcd"}); // the window says that it is missing
        QCOMPARE(o.waveFile, QString("runs/none.vcd"));
        // Names as for datasets.
        o = parseGuiOptions({"-view", "now=run.fst", "-view", "ref=old.fst"});
        QCOMPARE(o.waveFile, QString("run.fst"));
        QCOMPARE(o.datasets, QStringList{"ref=old.fst"});
        o = parseGuiOptions({"-view", "C:/a=b/run.fst"});
        QCOMPARE(o.waveFile, QString("C:/a=b/run.fst"));
        o = parseGuiOptions({"-view", "dump", "-do", "wave.do", "-do", "add wave /x", "--send", "view list"});
        QCOMPARE(o.waveFile, QString("dump"));
        QCOMPARE(o.sends, (QStringList{"do {wave.do}", "add wave /x", "view list"}));
        o = parseGuiOptions({"-view", "a.fst", "-do", "run -all", "work.t"});
        QVERIFY(o.waveFile.isEmpty());
        QCOMPARE(o.vsimArgs, (QStringList{"-do", "run -all", "work.t"}));
        QCOMPARE(o.datasets, QStringList{"a.fst"});
        o = parseGuiOptions({"-wlf", "a.fst", "work.t"}); // not a file to show
        QVERIFY(o.waveFile.isEmpty());
        QCOMPARE(o.vsimArgs.size(), 3);
        QVERIFY(parseGuiOptions({}).waveFile.isEmpty());
    }

    void startupActionsWorkOnAFile() {
        Window t;
        write(t.file("a.vcd"), vcd(20));
        write(t.file("wave.do"), "add wave /tb/clk\nadd wave -radix hex /tb/dut/count\n"
                                 "WaveRestoreCursors {{start} {30 ns} 0}\nWaveRestoreZoom {10 ns} {60 ns}\n");
        const GuiOptions o = parseGuiOptions({"-view", t.file("a.vcd"), "-do", t.file("wave.do")});
        QVERIFY(t.w.openWaveFile(o.waveFile));
        StartupActions actions(&t.w, o, false);
        QSignalSpy finished(&actions, &StartupActions::finished);
        actions.start();
        QVERIFY(finished.wait(5000));
        QCOMPARE(t.w.wave()->rowCount(), 2);
        QCOMPARE(t.w.wave()->cursorName(0), QString("start"));
        QVERIFY(std::abs(t.w.wave()->view().endTime() - 60) < 0.5);
    }

    void aScriptWithMoreThanRows() {
        Window t;
        const auto said = [&](const QString& text) { return t.w.transcript()->text().contains(text); };
        write(t.file("a.vcd"), vcd(20));
        write(t.file("inner.do"), "delete wave /tb/clk\n");
        write(t.file("all.do"), "onerror {\n  resume\n}\nquietly set x 1\nadd wave /tb/clk; add wave \\\n"
                                "  /tb/dut/count\nadd wave /nosuch\nwave cursor add -time 30ns -name here\n"
                                "run 100 ns\nset y 2\ndo {" +
                                    t.file("inner.do").toUtf8() + "}\nwrite format wave {" +
                                    t.file("out.do").toUtf8() + "}\nrun -all\nadd wave /tb/clk\nquit -f\n" +
                                    "add wave /tb/clk\n");
        QVERIFY(t.w.openWaveFile(t.file("a.vcd")));
        t.w.show();
        t.w.sendCommand("do {" + t.file("all.do") + "}; add wave /tb/clk");
        QCOMPARE(t.w.wave()->rowCount(), 2); // nothing after quit
        QVERIFY(said("line 7: no signal matches"));
        QVERIFY(said("because they need a simulation: run, set"));
        QVERIFY(said("Wave format written to"));
        QFile out(t.file("out.do"));
        QVERIFY(out.open(QIODevice::ReadOnly));
        const QByteArray text = out.readAll();
        QVERIFY(text.contains("/tb/dut/count"));
        QVERIFY(!text.contains("/tb/clk"));
        QVERIFY(text.contains("here"));
        QVERIFY(t.w.isVisible());
        QTRY_VERIFY(!t.w.isVisible());

        t.w.show();
        t.w.sendCommand("write format list x");
        QVERIFY(said("usage: write format wave FILE"));
        write(t.file("loop.do"), "do {" + t.file("loop.do").toUtf8() + "}\n");
        t.w.sendCommand("do {" + t.file("loop.do") + "}");
        QVERIFY(said("scripts call each other"));
        t.w.sendCommand("do {" + t.file("none.do") + "}");
        QVERIFY(said("cannot read"));
        t.w.sendCommand("quit -sim");
        QVERIFY(!t.w.waveFileOpen());
        QVERIFY(t.w.isVisible());
    }

    void aSimulationBeforeAndAfter() {
        AnalysedDesign d;
        if (!d.prepare(kDesign))
            QSKIP("nvc is not available");
        SimWindow w(d.environment(), d.file("settings.ini"));
        w.setDialogsEnabled(false);
        write(d.file("a.vcd"), vcd(20));
        QVERIFY(w.openWaveFile(d.file("a.vcd")));
        w.sendCommand("add wave -r /*");

        QVERIFY(w.startSimulation({"-do",
                                   "add wave /clk; run 20 ns; wave zoom range 5 ns 15 ns; "
                                   "wave cursor add -time {10 ns} -name mid; configure wave "
                                   "-signalnamewidth 1",
                                   "work.t"}));
        QVERIFY(!w.waveFileOpen());
        QVERIFY(w.waitUntilIdle());
        QVERIFY(w.findChild<QAction*>("run")->isEnabled());
        QVERIFY(w.findChild<QLineEdit*>("runLength")->isEnabled());
        QCOMPARE(w.wave()->cursorName(0), QString("mid"));
        QCOMPARE(w.wave()->nameLevels(), 1);
        QVERIFY(!w.transcript()->text().contains("no effect"));
        const double unit = std::pow(10.0, -9 - w.store()->timescaleExponent());
        QVERIFY(std::abs(w.wave()->view().startTime / unit - 5) < 0.1);
        QVERIFY(std::abs(w.wave()->view().endTime() / unit - 15) < 0.1);

        // While it runs a file is a dataset.
        QVERIFY(w.openWaveFile(d.file("a.vcd")));
        QVERIFY(!w.waveFileOpen());
        QCOMPARE(w.wave()->datasetNames(), QStringList{"a"});

        w.stopSimulation();
        QTRY_VERIFY(!w.simulationRunning());
        QVERIFY(w.openWaveFile(d.file("a.vcd")));
        QVERIFY(w.waveFileOpen());
        QCOMPARE(w.store()->endTime(), 200);
        QVERIFY(w.findChild<QAction*>("restart")->isEnabled());
        w.restartSimulation();
        QVERIFY(w.waitUntilIdle());
        QVERIFY(w.simulationRunning());
        QVERIFY(!w.waveFileOpen());
    }
};

QTEST_MAIN(TestWaveFile)
#include "test_wave_file.moc"
