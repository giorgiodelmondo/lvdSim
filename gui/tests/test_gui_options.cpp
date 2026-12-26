// SPDX-License-Identifier: GPL-3.0-or-later
// The command line of lvdsim-gui: the option table, --version and --help of the real program, and the options
// a window that stays open carries out (StartupActions).
#include "app/about_info.hpp"
#include "app/gui_options.hpp"
#include "app/sim_window.hpp"
#include "app/startup_actions.hpp"
#include "app/transcript_widget.hpp"
#include "nvc_test_design.hpp"
#include "wave/wave_widget.hpp"

#include <lvdwave/version.hpp>

#include <QProcess>
#include <QSignalSpy>
#include <QtTest>

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;

namespace {

const char* kCounter = R"(entity t is end;
architecture a of t is
  signal clk : bit := '0';
  signal cnt : integer := 0;
begin
  clk <= not clk after 5 ns;
  process (clk) begin
    if clk = '1' then
      cnt <= cnt + 1;
    end if;
  end process;
end;
)";

QString programFile() {
#ifdef Q_OS_WIN
    return QCoreApplication::applicationDirPath() + "/lvdsim-gui.exe";
#else
    return QCoreApplication::applicationDirPath() + "/lvdsim-gui";
#endif
}

} // namespace

class TestGuiOptions : public QObject {
    Q_OBJECT
private slots:
    void optionsAndVsimWordsAreSeparated() {
        const GuiOptions o = parseGuiOptions({"-do", "run 1 us", "--cursor", "5", "--cursor", "7.5", "--send",
                                              "--version", "--dataset", "ref=a.fst", "--size", "800", "600",
                                              "-gN=3", "work.t", "--load-format"});
        // --load-format has no value: not ours
        QCOMPARE(o.vsimArgs, (QStringList{"-do", "run 1 us", "-gN=3", "work.t", "--load-format"}));
        QCOMPARE(o.cursors, (QList<double>{5, 7.5}));
        QCOMPARE(o.sends, QStringList{"--version"}); // the value of an option, not an option
        QVERIFY(!o.showVersion);
        QCOMPARE(o.datasets, QStringList{"ref=a.fst"});
        QCOMPARE(o.windowSize, QSize(800, 600));
        QVERIFY(!o.headless());
        QVERIFY(o.withoutEffect.isEmpty());
    }

    void screenshotOptionsAreNamedWhenTheyDoNothing() {
        const QStringList args = {"--wave-op", "undo", "--wave-op", "redo", "--transcript", "t.txt"};
        QCOMPARE(parseGuiOptions(args).withoutEffect, (QStringList{"--wave-op", "--transcript"}));
        QVERIFY(parseGuiOptions(args + QStringList{"--screenshot", "a.png"}).withoutEffect.isEmpty());
    }

    void datasetAndBreakpointSpecs() {
        QCOMPARE(splitDatasetSpec("ref=C:/x/a.fst").name, QString("ref"));
        QCOMPARE(splitDatasetSpec("ref=C:/x/a.fst").file, QString("C:/x/a.fst"));
        QCOMPARE(splitDatasetSpec("a.fst").file, QString("a.fst"));
        QVERIFY(splitDatasetSpec("a.fst").name.isEmpty());
        QCOMPARE(splitLineSpec("C:/x/t.vhd:12")->file, QString("C:/x/t.vhd"));
        QCOMPARE(splitLineSpec("C:/x/t.vhd:12")->line, 12);
        QVERIFY(!splitLineSpec("C:/x/t.vhd"));
        QVERIFY(!splitLineSpec("t.vhd:0"));
    }

    void theVersionIsTheProjectVersion() {
        QCOMPARE(programVersion().toStdString(), std::string(lvd::wave::version()));
        QVERIFY(guiVersionText().contains(programVersion()));
        const QString help = guiHelpText();
        for (const char* o : {"--version", "--help", "--load-format FILE", "--breakpoint FILE:LINE",
                              "--screenshot FILE", "--coverage-refresh"})
            QVERIFY2(help.contains(o), o);
    }

    void theProgramPrintsAndExits_data() {
        QTest::addColumn<QString>("option");
        QTest::addColumn<QString>("expected");
        QTest::newRow("version") << "--version" << guiVersionText();
        QTest::newRow("version, one dash") << "-version" << guiVersionText();
        QTest::newRow("help") << "--help"
                              << "Usage: lvdsim-gui";
    }
    void theProgramPrintsAndExits() {
        QFETCH(QString, option);
        QFETCH(QString, expected);
        if (!QFileInfo::exists(programFile()))
            QSKIP("lvdsim-gui is not built");
        QProcess p;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        // A platform that does not exist: the program would stop there if it started the user interface.
        env.insert("QT_QPA_PLATFORM", "none-such");
        p.setProcessEnvironment(env);
        p.start(programFile(), {option});
        QVERIFY(p.waitForFinished(20000));
        QCOMPARE(p.exitStatus(), QProcess::NormalExit);
        QCOMPARE(p.exitCode(), 0);
        QVERIFY(QString::fromUtf8(p.readAllStandardOutput()).contains(expected));
    }

    void aWindowThatStaysOpenDoesTheOptions() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare(kCounter));
        QFile format("wave.do");
        QVERIFY(format.open(QIODevice::WriteOnly));
        format.write("add wave -label ticks /cnt\n");
        format.close();

        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        const GuiOptions o = parseGuiOptions(
            {"-do", "run 20 ns", "work.t", "--breakpoint", d.file("t.vhd") + ":9", "--send", "run 7 ns",
             "--send", "run 30 ns", "--load-format", "wave.do", "--cursor", "15000000", "--frame", "1"});
        const bool started = w.startSimulation(o.vsimArgs);
        QVERIFY(started);
        StartupActions actions(&w, o, !started);
        QSignalSpy finished(&actions, &StartupActions::finished);
        actions.start();
        QVERIFY(!actions.done()); // nothing waits inside start()
        QVERIFY(finished.wait(30000));

        // 20 + 7 ns, then a stop at the rising edge at 25 ns or later: line 9 runs at 25 ns
        QVERIFY(w.stoppedAtSource());
        QCOMPARE(w.lastStop().frame.line, 9);
        QCOMPARE(w.lineBreakpoints().size(), 1);
        QCOMPARE(w.wave()->rowCount(), 1);
        QCOMPARE(QString::fromStdString(w.wave()->rowName(0)), QString("ticks"));
        QCOMPARE(w.wave()->cursorCount(), 1);
        QCOMPARE(*w.wave()->cursorTime(0), 15000000.0);
        QVERIFY(!w.waveSetupUnsaved()); // rows of a file are not changes of the user
        QVERIFY(w.transcript()->text().contains("no effect without --screenshot: --frame"));
    }

    void breakpointWithABareFileName() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.dir.isValid() && QDir(d.dir.path()).mkpath("rtl"));
        QVERIFY(d.prepare(kCounter, "rtl/bare.vhd"));
        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        const bool started = w.startSimulation({"work.t"});
        const GuiOptions o = parseGuiOptions(
            {"--breakpoint", "bare.vhd:9", "--breakpoint", "nowhere.vhd:9", "--send", "run 50 ns"});
        for (int again = 0; again < 2; ++again) { // the second time the breakpoint is there already
            StartupActions actions(&w, o, !started);
            QSignalSpy finished(&actions, &StartupActions::finished);
            actions.start();
            QVERIFY(finished.wait(20000));
            QCOMPARE(w.lineBreakpoints().size(), 1);
        }
        const LineBreakpoint b = w.lineBreakpoints().items().front();
        QVERIFY2(sameSourceFile(b.file, d.file("rtl/bare.vhd")), qPrintable(b.file));
        QVERIFY(b.state == LineBreakpoint::State::Verified);
        QCOMPARE(b.ids.size(), 1);
        QVERIFY2(w.stoppedAtSource(), qPrintable(w.transcript()->text()));
        QVERIFY(w.transcript()->text().contains("no breakpoint at nowhere.vhd:9"));
    }

    void nothingIsSentToASimulationThatDidNotStart() {
        QTemporaryDir dir;
        SimWindow w(lvd::tools::discoverEnvironment(), dir.path() + "/s.ini");
        w.setDialogsEnabled(false);
        StartupActions actions(&w, parseGuiOptions({"--send", "run 1 ns", "--dataset", "no-such.fst", "t"}),
                               true);
        QSignalSpy finished(&actions, &StartupActions::finished);
        actions.start();
        QVERIFY(finished.wait(5000));
        QVERIFY(w.transcript()->text().contains("no-such.fst is not a file"));
        QVERIFY(!w.transcript()->text().contains("No simulation is running"));
    }
};

QTEST_MAIN(TestGuiOptions)
#include "test_gui_options.moc"
