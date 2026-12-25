// SPDX-License-Identifier: GPL-3.0-or-later
// Commands of the Tcl layer and tools typed in the console of the main window, with a real simulation: bp and
// bd, quit -sim, run @, vdir and vdel.
#include "app/sim_window.hpp"
#include "app/source_pane.hpp"
#include "app/transcript_widget.hpp"
#include "nvc_test_design.hpp"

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

#ifdef Q_OS_WIN
const QString kVdir = QStringLiteral("/vdir.exe");
#else
const QString kVdir = QStringLiteral("/vdir");
#endif

bool writeFile(const QString& path, const QByteArray& text) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(text) == text.size();
}

} // namespace

#define START(d, w)                                                                                          \
    AnalysedDesign d;                                                                                        \
    if (!d.nvc.found)                                                                                        \
        QSKIP("nvc not found (set LVDSIM_NVC)");                                                             \
    QVERIFY(d.prepare(kCounter));                                                                            \
    SimWindow w(d.environment(), d.file("s.ini"));                                                           \
    w.setDialogsEnabled(false);                                                                              \
    QVERIFY(w.startSimulation({"work.t"}));                                                                  \
    QVERIFY(w.waitUntilIdle())

class TestConsoleCommands : public QObject {
    Q_OBJECT

    static void typed(SimWindow& w, const QString& command) {
        w.transcript()->submitCommand(command);
        QVERIFY(w.waitUntilIdle());
    }

    /// The gutter of the Source dock shows a breakpoint.
    static bool gutterMarked(const SimWindow& w) { return !w.source()->view()->breakpointMarks().isEmpty(); }

private slots:
    void bpAndBdUpdateTheListAndTheGutter() {
        START(d, w);
        QVERIFY(w.showSource(d.file("t.vhd"), 1));
        typed(w, "bp t.vhd 9");
        QCOMPARE(w.lineBreakpoints().size(), 1);
        QCOMPARE(w.lineBreakpoints().items().first().line, 9);
        QVERIFY(w.lineBreakpoints().indexOf(d.file("t.vhd"), 9) >= 0); // the file the Source dock shows
        QVERIFY(gutterMarked(w));
        typed(w, "run 20 ns");
        QVERIFY(w.stoppedAtSource());
        QCOMPARE(w.lastStop().frame.line, 9);
        typed(w, "bd t.vhd 9");
        QCOMPARE(w.lineBreakpoints().size(), 0);
        QVERIFY(!gutterMarked(w));

        // one set in the gutter goes too, and one in a command over several lines comes
        QVERIFY(w.toggleLineBreakpoint(d.file("t.vhd"), 8));
        QVERIFY(w.waitUntilIdle());
        typed(w, "bd all");
        QCOMPARE(w.lineBreakpoints().size(), 0);
        typed(w, "if {1} {\n  bp t.vhd 8\n}");
        QCOMPARE(w.lineBreakpoints().size(), 1);
    }

    void quitSimEndsTheSimulationOnly() {
        START(d, w);
        w.show();
        typed(w, "quit -sim");
        QVERIFY(!w.simulationRunning());
        QVERIFY(w.isVisible());
        QCOMPARE(w.session().lastEnd().kind, SimulatorEnd::Kind::Requested);
        QVERIFY(w.lastError().isEmpty());
        QVERIFY(w.startSimulation({"work.t"})); // and the window goes on
        QVERIFY(w.waitUntilIdle());

        QVERIFY(writeFile("q.do", "run 5 ns\nquit -f -sim\nrun 50 ns\n"));
        typed(w, "do q.do");
        QVERIFY(w.isVisible());
        QVERIFY(w.simulationRunning()); // refused by the command layer, with its message
        QVERIFY(w.transcript()->text().contains("quit -sim: the design cannot be unloaded"));

        typed(w, "quit -f");
        QVERIFY(!w.isVisible());
    }

    void runToAnAbsoluteTime() {
        START(d, w);
        typed(w, "run 12 ns");
        typed(w, "run @ 47 ns");
        QCOMPARE(w.store()->endTime(), lvd::wave::Time{47000000});
        typed(w, "run 1 ns");
        QCOMPARE(w.store()->endTime(), lvd::wave::Time{48000000});
        typed(w, "puts \"now is $now\"");
        QVERIFY(w.transcript()->text().contains("now is 48000000"));
        QVERIFY(w.stopText().contains("45 ns")); // the JSON reply names the last event
    }

    void vdirAndVdelRunAsTools() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        if (!QFileInfo::exists(QCoreApplication::applicationDirPath() + kVdir))
            QSKIP("the command line tools are not built");
        QVERIFY(d.prepare(kCounter));
        qputenv("LVDSIM_NVC", d.nvc.exe.toLocal8Bit());
        qputenv("LVDSIM_NVC_LIBDIR", d.nvc.libDir.toLocal8Bit());
        qputenv("LVDSIM_NVC_DLLDIR", d.nvc.dllDir.toLocal8Bit());
        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        w.transcript()->submitCommand("vdir work"); // without a simulation
        QTRY_VERIFY_WITH_TIMEOUT(w.transcript()->text().contains("(done)"), 20000);
        QVERIFY2(w.transcript()->text().contains("WORK.T", Qt::CaseInsensitive),
                 qPrintable(w.transcript()->text()));
        QDir().mkpath("scrap");
        QVERIFY(writeFile("scrap/_NVC_LIB", "lvdsim\n"));
        w.transcript()->submitCommand("vdel -lib scrap -all");
        QTRY_COMPARE_WITH_TIMEOUT(w.transcript()->text().count("(done)"), 2, 20000);
        QVERIFY(!QFileInfo::exists("scrap"));
        QVERIFY(QFileInfo::exists("work"));
    }

    void closingTheWindowWhileAToolRuns() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        if (!QFileInfo::exists(QCoreApplication::applicationDirPath() + kVdir))
            QSKIP("the command line tools are not built");
        QVERIFY(d.prepare(kCounter));
        for (int i = 0; i < 5; ++i) {
            SimWindow w(d.environment(), d.file("s.ini"));
            w.setDialogsEnabled(false);
            w.transcript()->submitCommand("vdir work");
            const auto tools = w.findChildren<QProcess*>(Qt::FindDirectChildrenOnly);
            QCOMPARE(tools.size(), 1);
            QVERIFY(tools.first()->waitForStarted());
        } // the end of the tool must not reach the window that is being destroyed
    }
};

QTEST_MAIN(TestConsoleCommands)
#include "test_console_commands.moc"
