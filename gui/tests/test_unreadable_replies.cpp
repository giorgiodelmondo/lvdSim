// SPDX-License-Identifier: GPL-3.0-or-later
// A simulator of another version, or a script that puts a command of its own in the place of one of the
// shell: the replies are not what the window expects. It says so once, keeps what it knew and goes on.
#include "app/breakpoint_pane.hpp"
#include "app/call_stack_pane.hpp"
#include "app/locals_pane.hpp"
#include "app/objects_pane.hpp"
#include "app/processes_pane.hpp"
#include "app/sim_inspector.hpp"
#include "app/sim_window.hpp"
#include "app/source_pane.hpp"
#include "app/transcript_widget.hpp"
#include "nvc_test_design.hpp"

#include <QSignalSpy>
#include <QStatusBar>
#include <QTreeWidget>
#include <QtTest>

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;

namespace {

const char* kDesign = "entity sub is end;\n"                 // 1
                      "architecture a of sub is\n"           // 2
                      "  signal inner : bit;\n"              // 3
                      "begin\n"                              // 4
                      "end;\n"                               // 5
                      "entity t is end;\n"                   // 6
                      "architecture a of t is\n"             // 7
                      "  signal clk : bit := '0';\n"         // 8
                      "  signal count : natural := 0;\n"     // 9
                      "begin\n"                              // 10
                      "  clk <= not clk after 5 ns;\n"       // 11
                      "  u : entity work.sub;\n"             // 12
                      "  counter: process (clk) is\n"        // 13
                      "    variable total : natural := 0;\n" // 14
                      "  begin\n"                            // 15
                      "    total := total + 1;\n"            // 16
                      "    count <= total;\n"                // 17
                      "  end process;\n"                     // 18
                      "end;\n";                              // 19

constexpr const char* kNonsense = "{\"v\":1,\"something\":\"else\"}";

struct Started {
    AnalysedDesign d;
    std::unique_ptr<SimWindow> w;

    bool start(const QStringList& args = {"work.t"}) {
        if (!d.prepare(kDesign))
            return false;
        w = std::make_unique<SimWindow>(d.environment(), d.file("s.ini"));
        w->setDialogsEnabled(false);
        w->resize(1300, 800);
        w->show();
        return w->startSimulation(args) && w->waitUntilIdle();
    }
    /// What the transcript says more after the action, when the simulator is idle again.
    template <class F>
    QString said(F action) {
        qsizetype before = w->transcript()->text().size();
        if (w->transcript()->text().endsWith(QLatin1String("% ")))
            before -= 2; // a note goes in front of the prompt
        action();
        w->waitUntilIdle();
        return w->transcript()->text().mid(before);
    }
    QString send(const QString& command) {
        return said([&] { w->sendCommand(command); });
    }
    /// From now on a command of the shell answers with this text.
    void answer(const QString& command, const QString& reply) { define(command, "return {" + reply + "}"); }
    void define(const QString& command, const QString& body) {
        send(QStringLiteral("if {[info commands ::own_%1] eq {}} {rename %1 ::own_%1}; "
                            "proc %1 args {%2}")
                 .arg(command, body));
    }
    void repair(const QString& command) {
        send(QStringLiteral("rename %1 {}; rename ::own_%1 %1").arg(command));
    }
};

#define START(s, ...)                                                                                        \
    Started s;                                                                                               \
    if (!s.d.nvc.found)                                                                                      \
        QSKIP("nvc not found (set LVDSIM_NVC)");                                                             \
    QVERIFY(s.start(__VA_ARGS__));                                                                           \
    [[maybe_unused]] SimWindow& w = *s.w

#define SAYS(text, what)                                                                                     \
    do {                                                                                                     \
        const QString said_ = (text);                                                                        \
        QVERIFY2(said_.contains(QLatin1String(what)), qPrintable(said_));                                    \
    } while (false)

} // namespace

class TestUnreadableReplies : public QObject {
    Q_OBJECT
private slots:
    void listsKeepWhatTheyHad() {
        START(s);
        const int processes = w.processes()->processCount();
        QVERIFY(processes > 0);
        s.answer("processes", kNonsense);
        SAYS(s.said([&] { w.refreshProcesses(); }), "** Unreadable process list (");
        QCOMPARE(w.processes()->processCount(), processes);
        s.repair("processes");

        w.addBreakpoint("20", "ns");
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.breakpoints()->breakpointCount(), 1);
        s.answer("breakpoint", kNonsense);
        SAYS(s.said([&] { w.refreshBreakpoints(); }), "** Unreadable breakpoint list (");
        QCOMPARE(w.breakpoints()->breakpointCount(), 1);
        SAYS(s.said([&] { w.addBreakpoint("30", "ns"); }), "** Unreadable reply (");
        QCOMPARE(w.breakpoints()->breakpointCount(), 1);
        const int id = 1;
        SAYS(s.said([&] { w.deleteBreakpoint(id); }), "** Unreadable reply: ");
        QCOMPARE(w.breakpoints()->breakpointCount(), 1);
        SAYS(s.said([&] { w.deleteAllBreakpoints(); }), "** Unreadable reply: ");
        QCOMPARE(w.breakpoints()->breakpointCount(), 1);

        // a line breakpoint is not said to be set, whichever way it was asked for
        SAYS(s.said([&] { w.toggleLineBreakpoint(s.d.file("t.vhd"), 16); }), "** Unreadable reply (");
        QCOMPARE(w.lineBreakpoints().size(), 1);
        QVERIFY(w.lineBreakpoints()[0].state != LineBreakpoint::State::Verified);
        SAYS(s.said([&] { w.addLineBreakpoint("elsewhere.vhd", 3); }), "** Unreadable reply (");
        QCOMPARE(w.lineBreakpoints().size(), 1);

        s.repair("breakpoint");
        QVERIFY(!s.said([&] { w.deleteBreakpoint(id); }).contains("**"));
        QCOMPARE(w.breakpoints()->breakpointCount(), 0);
    }

    void severalBreakpointsAndOneOfThemGoes() {
        START(s);
        w.addBreakpoint("20", "ns");
        w.addBreakpoint("30", "ns");
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.breakpoints()->breakpointCount(), 2);
        w.deleteBreakpoint(1);
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.breakpoints()->breakpointCount(), 1);
        s.send("run -all");
        QCOMPARE(w.stopText(), QString("Breakpoint 2 at 30 ns"));
    }

    void restartOfAnotherKind() {
        START(s, {"-do", "run 20 ns", "work.t"});
        QSignalSpy restarted(&w, &SimWindow::restarted);
        QSignalSpy started(&w, &SimWindow::simulationStarted);
        s.answer("restart", "{\"v\":1,\"status\":\"restarted\"}");
        SAYS(s.said([&] { w.restartSimulation(); }), "** Unreadable reply from the simulator (");
        QCOMPARE(restarted.count(), 0);

        s.define("restart", "error {out of luck}");
        SAYS(s.said([&] { w.restartSimulation(); }), "restart failed: ");
        SAYS(w.lastError(), "out of luck");
        QCOMPARE(started.count(), 0);
        QVERIFY(w.simulationRunning());

        // a kernel without the command: a new process, and from then on at once
        s.define("restart", "error {restart command is not supported}");
        w.restartSimulation();
        QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 20000);
        QVERIFY(w.waitUntilIdle());
        SAYS(w.transcript()->text(), "# New simulator process");
        SAYS(s.send("puts now=$now"), "now=0");
        QVERIFY(!w.lastError().contains("not supported"));
    }

    void aStopThatSaysNothing() {
        START(s);
        w.toggleLineBreakpoint(s.d.file("t.vhd"), 16);
        QVERIFY(w.waitUntilIdle());
        s.answer("run", "{\"v\":1,\"status\":\"stopped\"}");
        SAYS(s.send("run 1 ns"), "** Unreadable reply from the simulator (");
        QVERIFY(!w.stoppedAtSource());
        s.answer("run", kNonsense);
        SAYS(s.send("run 1 ns"), "** Unreadable reply from the simulator (");
        s.repair("run");

        // the stop is real, but its stack and variables cannot be read: the place of the stop is known
        s.answer("stack", kNonsense);
        s.answer("locals", kNonsense);
        const QString text = s.send("run 100 ns");
        SAYS(text, "** Unreadable call stack (");
        SAYS(text, "** Unreadable variable list (");
        QVERIFY(w.stoppedAtSource());
        QCOMPARE(w.source()->executionLine(), 16);
        QCOMPARE(w.callStack()->frameCount(), 1);
        QCOMPARE(w.locals()->variableCount(), 0);
        s.answer("stack", "{\"v\":1,\"frames\":[]}");
        SAYS(s.said([&] { w.stepStatement(StepKind::Over); }), "** Unreadable call stack (no frames)");
        QCOMPARE(w.source()->executionLine(), 17);

        // a frame nobody can show has no place in the source
        s.answer("stack",
                 "{\"v\":1,\"frames\":[{\"level\":0,\"kind\":\"other\",\"name\":\"/u\"},"
                 "{\"level\":1,\"kind\":\"process\",\"name\":\"/counter\",\"file\":\"t.vhd\",\"line\":"
                 "16}]}");
        s.answer("locals", "{\"v\":1,\"frame\":0,\"variables\":[]}");
        w.stepStatement(StepKind::Into);
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.callStack()->frameCount(), 2);
        QCOMPARE(w.source()->executionLine(), 0);
        SAYS(w.locals()->note(), "use examine");
        w.selectFrame(7); // there is none: nothing changes
        QCOMPARE(w.selectedFrame(), 0);
        w.selectFrame(1); // as --frame does it: the Call Stack follows
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.callStack()->selectedLevel(), 1);
        QCOMPARE(w.source()->executionLine(), 16);
        QCOMPARE(w.source()->view()->executionMark(), ExecutionMark::Caller);
        SAYS(w.locals()->note(), "no variables");
    }

    void placesOfDeclarations() {
        START(s);
        const auto view = [&](const char* path) { return s.said([&] { w.viewDeclaration(path); }); };
        SAYS(view(""), "has no name in the simulator");
        SAYS(s.said([&] { w.viewRegion({}, false); }), "View Definition: this scope has no name");
        SAYS(s.said([&] { w.viewRegion("/", true); }), "is the top level of the design");
        SAYS(s.said([&] { w.viewRegion("/none", true); }), "** View Instantiation: /none: ");
        SAYS(s.said([&] { w.viewDeclaration("/none"); }), "** View Declaration: /none: ");
        QVERIFY(w.source()->filePath().isEmpty());

        s.answer("describe", "{\"v\":1,\"objects\":[]}");
        SAYS(view("/clk"), "empty reply");
        s.answer("describe", "{\"v\":1,\"objects\":[{\"name\":\"clk\",\"path\":\"/clk\"}]}");
        SAYS(view("/clk"), "does not report source locations");
        s.answer("describe",
                 "{\"v\":1,\"objects\":[{\"name\":\"count\",\"path\":\"/count\",\"file\":\"t.vhd\"}]}");
        const QString nowhere = view("/count");
        QVERIFY2(nowhere.contains("does not know where /count is declared") ||
                     nowhere.contains("does not report source locations"),
                 qPrintable(nowhere));
        s.answer("describe", "{\"v\":1,\"objects\":[{\"name\":\"total\",\"path\":\"/total\",\"file\":"
                             "\"gone.vhd\",\"line\":3,\"column\":1}]}");
        const QString gone = view("/total");
        SAYS(gone, "gone.vhd");
        QVERIFY(w.source()->filePath().isEmpty());
        s.repair("describe");
        QCOMPARE(view("/u/inner").count("** View"), 0);
        QCOMPARE(w.source()->view()->textCursor().blockNumber() + 1, 3);

        w.stopSimulation();
        QTRY_VERIFY(!w.simulationRunning());
        SAYS(s.said([&] { w.viewDeclaration("/clk"); }), "Needs a running simulation");
        SAYS(s.said([&] { w.viewRegion("/u", false); }), "Needs a running simulation");
    }

    void objectsWithoutReadableValues() {
        START(s, {"-do", "run 12 ns", "work.t"});
        if (!w.inspector()->features().objects)
            QSKIP("this nvc has no live objects");
        w.objects()->setScope("t");
        const auto ask = [&] {
            w.objects()->askNow();
            QCoreApplication::processEvents();
            QVERIFY(w.waitUntilIdle());
            w.objects()->askNow();
            QVERIFY(w.waitUntilIdle());
        };
        ask();
        const auto value = [&] {
            QTreeWidgetItem* it = w.objects()->itemOfObject("/count");
            return it != nullptr ? it->text(ObjectsPane::kValueColumn) : QStringLiteral("no row");
        };
        QCOMPARE(value(), QString("3"));
        s.answer("examine", kNonsense);
        s.send("run 10 ns");
        ask();
        QCOMPARE(value(), QString("3")); // the last one known, the row stays
        s.repair("examine");
        s.send("run 10 ns");
        ask();
        QCOMPARE(value(), QString("7"));

        // the objects of a region cannot be listed: those of the waveform are shown without values
        s.answer("find", kNonsense);
        w.objects()->setScope("t.u");
        ask();
        QVERIFY(w.objects()->signalCount() > 0);
        QVERIFY(w.objects()->itemOfObject("/u/inner") != nullptr);
        s.repair("find");
        s.send("run 10 ns");
        ask();
        QCOMPARE(w.objects()->itemOfObject("/u/inner")->text(ObjectsPane::kValueColumn), QString("'0'"));
    }

    void coverageThatIsNotSaved() {
        START(s, {"-coverage", "-do", "run 12 ns", "work.t"});
        QVERIFY(!w.sessionCoverageFile().isEmpty());
        s.answer("coverage", kNonsense);
        SAYS(s.said([&] { QVERIFY(w.refreshCoverage()); }), "unreadable reply to coverage save");
        s.define("coverage", "error {the disk is full}");
        SAYS(s.said([&] { QVERIFY(w.refreshCoverage()); }), "coverage save failed: ");
        SAYS(w.lastError(), "the disk is full");
        QVERIFY(w.coverageDatabases().isEmpty());
        // the counts go on after a restart in the same process, and the note says so
        QSignalSpy restarted(&w, &SimWindow::restarted);
        w.restartSimulation();
        QTRY_COMPARE_WITH_TIMEOUT(restarted.count(), 1, 20000);
        SAYS(w.transcript()->text(), "coverage counts add up over the runs");
    }

    void commandsOfTheWindowWithWrongWords() {
        START(s);
        SAYS(s.send("add wave -radix nonsense /t/clk"), "** add wave: unknown radix");
        SAYS(s.send("add list -radix nonsense /t/clk"), "** add wave: unknown radix");
        SAYS(s.send("add mem -radix nonsense /t/clk"), "** add mem");
        SAYS(s.send("delete wave -bogus"), "nothing was deleted");
        SAYS(s.send("add wave -expr {/t/clk +} -label x"), "** add wave -expr: ");
    }
};

QTEST_MAIN(TestUnreadableReplies)
#include "test_unreadable_replies.moc"
