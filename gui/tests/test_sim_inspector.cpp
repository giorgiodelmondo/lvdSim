// SPDX-License-Identifier: GPL-3.0-or-later
// Objects, values, forces, conditions, Watch and Run to cursor end to end: a real nvc simulation driven
// through SimWindow. The parts that need `find objects` and `when` are skipped with a kernel that has
// neither; what an older kernel must still do is tested with every kernel.
#include "app/breakpoint_dialogs.hpp"
#include "app/breakpoint_pane.hpp"
#include "app/force_dialogs.hpp"
#include "app/forces_pane.hpp"
#include "app/locals_pane.hpp"
#include "app/objects_pane.hpp"
#include "app/sim_inspector.hpp"
#include "app/sim_window.hpp"
#include "app/source_pane.hpp"
#include "app/structure_pane.hpp"
#include "app/transcript_widget.hpp"
#include "app/watch_pane.hpp"
#include "nvc_test_design.hpp"
#include "wave/wave_widget.hpp"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QDockWidget>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTableWidget>
#include <QTreeWidget>
#include <QtTest>

#include <fstream>
#include <memory>

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;
using lvd::wave::Radix;

namespace {

// Line numbers matter: 21 and 23 get breakpoints.
const char* kDesign = "library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;\n"   // 1
                      "entity cnt is\n"                                                          // 2
                      "  generic (width : integer := 8);\n"                                      // 3
                      "  port (clk, en : in std_logic; q : out unsigned(width - 1 downto 0));\n" // 4
                      "end entity;\n"                                                            // 5
                      "architecture rtl of cnt is\n"                                             // 6
                      "  type state_t is (IDLE, BUSY);\n"                                        // 7
                      "  type mem_t is array (0 to 3) of std_logic_vector(7 downto 0);\n"        // 8
                      "  constant LIMIT : integer := 5;\n"                                       // 9
                      "  signal count : unsigned(width - 1 downto 0) := (others => '0');\n"      // 10
                      "  signal state : state_t := IDLE;\n"                                      // 11
                      "  signal mem : mem_t := (others => X\"00\");\n"                           // 12
                      "begin\n"                                                                  // 13
                      "  reg: process (clk)\n"                                                   // 14
                      "    variable total : integer := 0;\n"                                     // 15
                      "  begin\n"                                                                // 16
                      "    if rising_edge(clk) then\n"                                           // 17
                      "      total := total + 1;\n"                                              // 18
                      "      if en = '1' then count <= count + 1; end if;\n"                     // 19
                      "      if count > LIMIT then\n"                                            // 20
                      "        state <= BUSY;\n"                                                 // 21
                      "      end if;\n"                                                          // 22
                      "      mem(0) <= std_logic_vector(count);\n"                               // 23
                      "    end if;\n"                                                            // 24
                      "  end process;\n"                                                         // 25
                      "  q <= count;\n"                                                          // 26
                      "end architecture;\n"                                                      // 27
                      "library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;\n"
                      "entity t is end entity;\n"
                      "architecture sim of t is\n"
                      "  signal clk, en : std_logic := '0';\n"
                      "  signal q : unsigned(7 downto 0);\n"
                      "begin\n"
                      "  clk <= not clk after 5 ns when now < 500 ns;\n"
                      "  en <= '1';\n"
                      "  dut: entity work.cnt port map (clk, en, q);\n"
                      "end architecture;\n";

#define PREPARE(d)                                                                                           \
    if (!(d).nvc.found)                                                                                      \
        QSKIP("nvc not found (set LVDSIM_NVC)");                                                             \
    QVERIFY2((d).prepare(kDesign), "could not analyse the test design")

#define NEED(what)                                                                                           \
    if (!w.inspector()->features().what)                                                                     \
    QSKIP("this nvc has no " #what)

/// Everything asked for has arrived: the panes ask a moment after they change.
bool settle(SimWindow& w) {
    if (!w.waitUntilIdle())
        return false;
    w.objects()->askNow();
    QCoreApplication::processEvents();
    w.objects()->askNow();
    return w.waitUntilIdle();
}

bool start(SimWindow& w) {
    w.setDialogsEnabled(false);
    w.resize(1500, 900);
    w.show();
    if (!QTest::qWaitForWindowExposed(&w) || !w.startSimulation({"work.t"}) || !settle(w))
        return false;
    w.objects()->setScope("t.dut");
    return settle(w);
}

/// A picture of the window or a dialog for a look at it: only with LVDSIM_TEST_SHOTS naming a folder.
void shot(QWidget* w, const char* name) {
    if (const QString dir = qEnvironmentVariable("LVDSIM_TEST_SHOTS"); !dir.isEmpty()) {
        QCoreApplication::processEvents();
        w->grab().save(QDir(dir).filePath(QLatin1String(name)));
    }
}

QAction* entry(QMenu* menu, const char* name) {
    return menu->findChild<QAction*>(QLatin1String(name));
}

int errorsIn(const SimWindow& w) {
    return static_cast<int>(w.transcript()->text().count(QLatin1String("** ")));
}

} // namespace

class TestSimInspector : public QObject {
    Q_OBJECT
private slots:
    void objectsAndValuesFollowTheRun() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        NEED(objects);
        ObjectsPane* o = w.objects();
        QVERIFY(o->liveObjects());
        QCOMPARE(o->valueOf("/dut/width"), QString("8"));
        QCOMPARE(o->valueOf("/dut/limit"), QString("5"));
        QCOMPARE(o->valueOf("/dut/reg/total"), QString("0"));
        QCOMPARE(o->valueOf("/dut/count"), QString("\"00000000\""));
        w.sendCommand("run 42 ns");
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/dut/reg/total"), QString("4"));
        QCOMPARE(o->valueOf("/dut/count"), QString("\"00000100\""));
        QVERIFY(o->changedObjects().contains("/dut/count"));
        QVERIFY(o->changedObjects().contains("/dut/reg/total"));
        QVERIFY(!o->changedObjects().contains("/dut/width"));
        o->setRadix(Radix::Hex);
        QCOMPARE(o->valueOf("/dut/count"), QString("04"));
        shot(&w, "objects.png");

        // greyed with a reason for what is no signal
        o->tree()->clearSelection();
        o->tree()->setCurrentItem(o->itemOfObject("/dut/reg/total"));
        o->itemOfObject("/dut/reg/total")->setSelected(true);
        std::unique_ptr<QMenu> menu(o->createContextMenu());
        for (const char* n : {"addToWave", "addToList", "openMemory", "force", "clock", "release"}) {
            QVERIFY2(!entry(menu.get(), n)->isEnabled(), n);
            QVERIFY2(!entry(menu.get(), n)->toolTip().isEmpty(), n);
        }
        QVERIFY(entry(menu.get(), "addToWatch")->isEnabled());
        entry(menu.get(), "viewDeclaration")->trigger();
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.source()->view()->textCursor().blockNumber() + 1, 15);

        // nothing of this is written to the transcript
        QVERIFY(!w.transcript()->text().contains("lvdsim_quiet"));
        QVERIFY(!w.transcript()->text().contains("find objects"));
        QVERIFY(!w.transcript()->text().contains("examine"));

        // a restart brings the first values back
        o->setRadix(Radix::Default);
        w.restartSimulation();
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/dut/reg/total"), QString("0"));
        w.stopSimulation();
        QCoreApplication::processEvents();
        QVERIFY(!o->liveObjects());
    }

    void valuesOfTheWholeHierarchy() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        NEED(objects);
        ObjectsPane* o = w.objects();
        o->setScope({}); // the root of the Sim pane: every instance with its objects below it
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/dut/count"), QString("\"00000000\""));
        w.sendCommand("run 42 ns");
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/dut/count"), QString("\"00000100\""));
        QCOMPARE(o->valueOf("/dut/reg/total"), QString("4"));
        const QTreeWidgetItem* row = o->itemOfObject("/dut/count");
        QVERIFY(row != nullptr && row->parent() != nullptr);
        QCOMPARE(row->text(3), QString("\"00000100\""));
        QCOMPARE(o->valueOf("/clk"), QString("'0'"));
    }

    void forceClockAndRelease() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        NEED(objects);
        SimInspector* in = w.inspector();
        in->openForce("/dut/count");
        auto* f = qobject_cast<ForceDialog*>(in->forceDialog());
        QVERIFY(f != nullptr);
        QPointer<QDialog> alive(f);
        const int before = errorsIn(w);
        f->valueEdit()->setText("16#1zz");
        f->okButton()->click();
        QVERIFY(w.waitUntilIdle());
        QVERIFY(alive && alive->isVisible());
        QVERIFY2(!f->messageText().isEmpty(), "the reason of the refusal is shown");
        shot(f, "force-refused.png");
        QCOMPARE(errorsIn(w), before); // a refused entry is no error of the session
        f->valueEdit()->setText("16#2a");
        QVERIFY(f->commandText().contains("force"));
        const QString command = f->commandText();
        shot(f, "force.png");
        f->okButton()->click();
        QVERIFY(settle(w));
        QTRY_VERIFY(alive.isNull());
        QVERIFY(w.transcript()->text().contains(command));
        QCOMPARE(w.objects()->valueOf("/dut/count"), QString("\"00101010\""));
        QVERIFY(!in->forces()->forces().isEmpty());
        w.setDockVisible("forces", true);

        // a value the simulator itself refuses keeps the dialog open as well
        in->openForce("/dut/state");
        f = qobject_cast<ForceDialog*>(in->forceDialog());
        f->valueEdit()->setText("NOPE");
        f->okButton()->click();
        QVERIFY(w.waitUntilIdle());
        QVERIFY(f->isVisible());
        QVERIFY(f->messageText().contains("NOPE", Qt::CaseInsensitive));
        f->close();

        // clock on en: 4 ns, seen by the process
        in->openClock("/dut/en");
        auto* c = qobject_cast<ClockDialog*>(in->forceDialog());
        QVERIFY(c != nullptr);
        c->periodEdit()->setText("4 ns");
        shot(c, "clock.png");
        c->okButton()->click();
        QVERIFY(settle(w));
        bool repeats = false;
        for (const ForceInfo& i : in->forces()->forces())
            repeats = repeats || (i.repeatFs && *i.repeatFs == 4'000'000);
        QVERIFY(repeats);
        shot(&w, "forces.png");

        // released: the list is empty again
        emit in->forces()->releaseAllRequested();
        QVERIFY(settle(w));
        QVERIFY2(in->forces()->forces().isEmpty(), qPrintable(w.transcript()->text().right(600)));
        QVERIFY(w.transcript()->text().contains("> noforce *"));
        QCOMPARE(errorsIn(w), before);
        w.sendCommand("run 20 ns");
        QVERIFY(w.waitUntilIdle());
        QVERIFY(!in->forceBlocker().contains("run"));
    }

    void forceOnAWaveRow() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        w.sendCommand("add wave /t/dut/clk /t/dut/count");
        QVERIFY(w.waitUntilIdle());
        QVERIFY(w.wave()->rowCount() >= 2);
        std::unique_ptr<QMenu> menu(w.wave()->createContextMenu(0));
        QVERIFY(entry(menu.get(), "force")->isEnabled());
        QVERIFY(entry(menu.get(), "clock")->isEnabled());
        QVERIFY(menu->actions().contains(w.inspector()->runToCursorAction()));
        menu.reset(w.wave()->createContextMenu(1));
        QVERIFY(entry(menu.get(), "force")->isEnabled());
        QVERIFY(!entry(menu.get(), "clock")->isEnabled()); // 8 bits
        entry(menu.get(), "force")->trigger();
        QVERIFY(w.inspector()->forceDialog() != nullptr);
        QCOMPARE(w.inspector()->forceDialog()->signalPath(), QString("/dut/count"));
        w.stopSimulation();
        QCoreApplication::processEvents();
        menu.reset(w.wave()->createContextMenu(1));
        QVERIFY(!entry(menu.get(), "force")->isEnabled());
        QVERIFY(!entry(menu.get(), "force")->toolTip().isEmpty());
    }

    void watchKeepsItsListPerDesign() {
        AnalysedDesign d;
        PREPARE(d);
        {
            SimWindow w(d.environment(), d.file("s.ini"));
            QVERIFY(start(w));
            NEED(objects);
            WatchPane* watch = w.inspector()->watch();
            w.setDockVisible("watch", true);
            w.inspector()->addToWatch({"/dut/count", "/dut/reg/total"});
            watch->pathEdit()->setText("/dut/mem(0)");
            QVERIFY(watch->submitPath());
            watch->pathEdit()->setText("/dut/nothere");
            QVERIFY(watch->submitPath());
            w.sendCommand("run 42 ns");
            QVERIFY(settle(w));
            QCOMPARE(watch->valueOf("/dut/count"), QString("\"00000100\""));
            QCOMPARE(watch->valueOf("/dut/reg/total"), QString("4"));
            QCOMPARE(watch->valueOf("/dut/mem(0)"), QString("\"00000011\""));
            QVERIFY(watch->changedPaths().contains("/dut/count"));
            shot(&w, "watch.png");
            w.stopSimulation();
            QCoreApplication::processEvents();
            QVERIFY(watch->valueOf("/dut/count") != QString("\"00000100\""));
        }
        SimWindow again(d.environment(), d.file("s.ini"));
        QCOMPARE(again.inspector()->watch()->count(), 4); // the design of the last session
        again.setDialogsEnabled(false);
        QVERIFY(again.startSimulation({"work.t"}));
        QCOMPARE(again.inspector()->watch()->paths(),
                 (QStringList{"/dut/count", "/dut/reg/total", "/dut/mem(0)", "/dut/nothere"}));
        QVERIFY(again.waitUntilIdle());
    }

    void aLargeMemoryInWatchDoesNotBlockTheWindow() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY2(d.prepare("entity t is end entity;\n"
                           "architecture sim of t is\n"
                           "  type mem_t is array (0 to 1048575) of bit_vector(7 downto 0);\n"
                           "  signal mem : mem_t;\n"
                           "  signal wide : bit_vector(2999 downto 0);\n"
                           "begin\n"
                           "  mem(3) <= x\"5A\" after 5 ns;\n"
                           "end architecture;\n"),
                 "could not analyse the test design");
        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.startSimulation({"work.t"}));
        QVERIFY(settle(w));
        NEED(objects);
        WatchPane* watch = w.inspector()->watch();
        w.setDockVisible("watch", true);
        w.inspector()->addToWatch({"/mem", "/wide", "/mem(3)"});
        w.sendCommand("run 10 ns");
        QVERIFY(settle(w));
        const QString all = watch->valueOf("/mem");
        QVERIFY(all.contains("01011010"));
        QVERIFY(all.contains("..."));
        QVERIFY2(all.size() < 5000, qPrintable(QString::number(all.size())));
        QCOMPARE(watch->valueOf("/wide").size(), 3002); // a wide vector is still complete
        QCOMPARE(watch->valueOf("/mem(3)"), QString("\"01011010\""));
        QVERIFY(watch->changedPaths().contains("/mem"));
    }

    void conditionEndsTheRunAndIsKept() {
        AnalysedDesign d;
        PREPARE(d);
        {
            SimWindow w(d.environment(), d.file("s.ini"));
            QVERIFY(start(w));
            NEED(conditions);
            SimInspector* in = w.inspector();
            const int key = in->addCondition("/dut/count == 7", {});
            const int bad = in->addCondition("/dut/nothere == 7", {});
            QVERIFY(w.waitUntilIdle());
            QCOMPARE(in->conditions().size(), 2);
            QCOMPARE(in->conditions()[0].state, LineBreakpoint::State::Verified);
            QCOMPARE(in->conditions()[1].state, LineBreakpoint::State::Rejected);
            QVERIFY(!in->conditions()[1].note.isEmpty());
            w.sendCommand("run -all");
            QVERIFY(settle(w));
            const int id = in->conditions()[0].id;
            QCOMPARE(w.stopText(), QString("Condition %1 at 65 ns").arg(id));
            QVERIFY(w.transcript()->text().contains("became true at 65 ns"));
            QVERIFY(w.transcript()->text().contains("/dut/count == 7"));
            QCOMPARE(in->conditions()[0].hits, 1);
            QVERIFY(w.breakpoints()->rowOfCondition(key) >= 0);
            w.setDockVisible("breakpoints", true);
            shot(&w, "condition.png");
            in->deleteCondition(bad);
            // one typed in the shell joins the list, one deleted there leaves it
            w.sendCommand("when -label mine {/dut/state == BUSY} {puts hello}");
            QVERIFY(settle(w));
            QCOMPARE(in->conditions().size(), 2);
            QCOMPARE(in->conditions()[1].label, QString("mine"));
            w.sendCommand("nowhen mine");
            QVERIFY(settle(w));
            QCOMPARE(in->conditions().size(), 1);
        }
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w)); // sent before the first run
        QCOMPARE(w.inspector()->conditions().size(), 1);
        QCOMPARE(w.inspector()->conditions()[0].state, LineBreakpoint::State::Verified);
        w.sendCommand("run -all");
        QVERIFY(settle(w));
        QVERIFY(w.stopText().startsWith("Condition"));
        // disabled: the run goes to its end
        w.inspector()->enableCondition(w.inspector()->conditions()[0].key, false);
        w.restartSimulation();
        QVERIFY(settle(w));
        w.sendCommand("run -all");
        QVERIFY(settle(w));
        QVERIFY2(w.stopText().startsWith("Finished") || w.stopText().startsWith("Paused"),
                 qPrintable(w.stopText()));
        QCOMPARE(w.inspector()->conditions().size(), 1);
        w.deleteAllBreakpoints();
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.inspector()->conditions().size(), 0);
    }

    void conditionDialogs() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        w.inspector()->openConditionDialog(0);
        auto* c = w.findChild<ConditionDialog*>("conditionDialog");
        QVERIFY(c != nullptr);
        QVERIFY(!c->okButton()->isEnabled());
        c->conditionEdit()->setText("/dut/count > 3");
        c->commandEdit()->setPlainText("puts \"count is [examine /dut/count]\"");
        QCOMPARE(c->script(), QString("puts \"count is [examine /dut/count]\"\nstop"));
        shot(c, "condition-dialog.png");
        c->okButton()->click();
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(w.inspector()->conditions().size(), 1);
        NEED(conditions);
        w.sendCommand("run -all");
        QVERIFY(settle(w));
        QVERIFY(w.stopText().startsWith("Condition"));
        QVERIFY(w.transcript()->text().contains("count is"));
    }

    void breakpointProperties() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        QVERIFY(w.showSource(d.file("t.vhd"), 19));
        w.inspector()->openBreakpointProperties(d.file("t.vhd"), 19);
        auto* p = w.findChild<LineBreakpointDialog*>("lineBreakpointDialog");
        QVERIFY(p != nullptr);
        p->conditionEdit()->setText("total = 3");
        p->commandEdit()->setPlainText("puts \"now total\"");
        shot(p, "breakpoint-dialog.png");
        p->accept();
        QVERIFY(settle(w));
        QCOMPARE(w.lineBreakpoints().size(), 1);
        if (w.lineBreakpoints()[0].state == LineBreakpoint::State::Rejected) {
            QVERIFY(!w.inspector()->features().conditions); // an older nvc; the list says why
            QVERIFY(!w.lineBreakpoints()[0].note.isEmpty());
            QVERIFY(!w.transcript()->text().contains("** Error"));
            QSKIP("this nvc has no breakpoint properties");
        }
        QCOMPARE(w.lineBreakpoints()[0].state, LineBreakpoint::State::Verified);
        QCOMPARE(w.source()->view()->breakpointMarks().value(19), BreakpointMark::Conditional);
        w.sendCommand("run -all");
        QVERIFY(settle(w));
        QVERIFY(w.stoppedAtSource());
        QCOMPARE(w.locals()->valueOf("total"), QString("3"));
        QVERIFY(w.transcript()->text().contains("now total"));

        // tool tips: the variable, a signal, a constant around the process; nothing for a keyword
        QString tip;
        const auto take = [&tip](const QString& t) { tip = t; };
        w.inspector()->valueOfName("total", take);
        QCOMPARE(tip, QString("total = 3"));
        w.inspector()->valueOfName("count", take);
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(tip, QString("count = \"00000010\""));
        w.inspector()->valueOfName("LIMIT", take);
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(tip, QString("LIMIT = 5"));
        tip.clear();
        w.inspector()->valueOfName("begin", take);
        QVERIFY(w.waitUntilIdle());
        QVERIFY(tip.isEmpty());
        QVERIFY(!w.inspector()->forceBlocker().isEmpty()); // refused by the kernel at a source line
        shot(&w, "breakpoint.png");

        // hit count instead of the condition
        w.setLineBreakpointProperties(d.file("t.vhd"), 19, {}, 4, {});
        w.restartSimulation();
        QVERIFY(settle(w));
        w.sendCommand("run -all");
        QVERIFY(settle(w));
        QVERIFY(w.stoppedAtSource());
        QCOMPARE(w.locals()->valueOf("total"), QString("4"));
    }

    void changesDuringARunCountOnce() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        NEED(conditions);
        // While the shell is busy the answers come late: only the last form may stay in the simulator.
        const QString f = d.file("t.vhd");
        w.sendCommand("run 1 ns");
        w.toggleLineBreakpoint(f, 19);
        w.setLineBreakpointProperties(f, 19, "total = 2", 0, {});
        w.setLineBreakpointProperties(f, 19, "total = 3", 0, {});
        const int key = w.inspector()->addCondition("/dut/count == 1", {});
        w.inspector()->editCondition(key, "/dut/count == 5", {});
        QVERIFY(settle(w));
        w.refreshBreakpoints();
        QVERIFY(settle(w));
        QCOMPARE(w.lineBreakpoints().size(), 1);
        QCOMPARE(w.lineBreakpoints()[0].ids.size(), 1);
        QCOMPARE(w.inspector()->conditions().size(), 1);
        w.sendCommand("run -all");
        QVERIFY(settle(w));
        QVERIFY(w.stoppedAtSource());
        QCOMPARE(w.locals()->valueOf("total"), QString("3"));
        w.sendCommand("run");
        QVERIFY(settle(w));
        QVERIFY2(w.stopText().startsWith("Condition"), qPrintable(w.stopText()));
        QCOMPARE(w.objects()->valueOf("/dut/count"), QString("\"00000101\""));
    }

    void runToCursor() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        w.inspector()->runToCursor();
        QVERIFY(w.transcript()->text().contains("Run to cursor: no simulation"));
        QVERIFY(start(w));
        w.sendCommand("run 20 ns");
        QVERIFY(settle(w));
        w.inspector()->runToCursor();
        const bool cursorThere = w.wave()->cursorTime(w.wave()->activeCursor()).has_value();
        QVERIFY(cursorThere != w.transcript()->text().contains("there is no cursor"));
        w.wave()->addCursor(0.0);
        const auto at = [&w](double ns) {
            w.wave()->moveActiveCursorTo(ns * 1e-9 / std::pow(10.0, w.store()->timescaleExponent()));
        };
        at(10);
        w.inspector()->runToCursor();
        QVERIFY(w.waitUntilIdle());
        QVERIFY(w.transcript()->text().contains("not after the present time 20 ns"));
        at(137);
        w.inspector()->runToCursorAction()->trigger();
        QVERIFY(w.waitUntilIdle());
        QVERIFY(settle(w));
        QVERIFY2(w.transcript()->text().contains("run @137ns") || w.transcript()->text().contains("@137ns"),
                 qPrintable(w.transcript()->text().right(400)));
        QCOMPARE(w.transcript()->text().count("** Run to cursor"), 3); // the refusals above
        QVERIFY(!w.transcript()->text().contains("** Error"));
    }

    void verilogParametersAndVariables() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare("`timescale 1ns/1ns\n"
                          "module cnt #(parameter W = 4) (input clk, output [W-1:0] q);\n"
                          "  localparam LAST = 9;\n"
                          "  reg [W-1:0] r = 0;\n"
                          "  integer n = 0;\n"
                          "  always @(posedge clk) begin r <= r + 1; n = n + 1; end\n"
                          "  assign q = r;\n"
                          "endmodule\n"
                          "module t;\n"
                          "  reg clk = 0;\n"
                          "  wire [3:0] q;\n"
                          "  always #5 clk = ~clk;\n"
                          "  cnt dut (.clk(clk), .q(q));\n"
                          "endmodule\n",
                          "t.v"));
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        NEED(objects);
        ObjectsPane* o = w.objects();
        shot(&w, "verilog.png");
        QCOMPARE(o->valueOf("/dut/w"), QString("4"));
        QCOMPARE(o->valueOf("/dut/last"), QString("9"));
        w.sendCommand("run 42 ns");
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/dut/r"), QString("0100"));
        o->setRadix(Radix::Unsigned);
        QCOMPARE(o->valueOf("/dut/r"), QString("4"));
        QCOMPARE(o->valueOf("/dut/n"), QString("4"));
    }

    void modulesInsideVhdl() {
        // The simulator has a block with the name of the module inside the component instance, the waveform
        // does not: /filt/avg/d1 and /filt/d1.
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare(
            "module avg #(parameter W = 4) (input clk, input [W-1:0] din, output reg [W-1:0] dout);\n"
            "  localparam TOP = W - 1;\n"
            "  reg [W-1:0] d1 = 0;\n"
            "  integer cnt = 0;\n"
            "  genvar i;\n"
            "  generate for (i = 0; i < 2; i = i + 1) begin : g\n"
            "    reg n = 0;\n"
            "    always @(posedge clk) n <= d1[i];\n"
            "  end endgenerate\n"
            "  always @(posedge clk) begin d1 <= din; dout <= d1; cnt = cnt + 1; end\n"
            "endmodule\n"
            "module same (input clk);\n"
            "  reg [3:0] v = 1;\n"
            "  leaf same (.clk(clk));\n"
            "endmodule\n"
            "module leaf (input clk);\n"
            "  reg [3:0] v = 2;\n"
            "endmodule\n",
            "m.v"));
        QVERIFY(d.prepare("library ieee; use ieee.std_logic_1164.all;\n"
                          "entity t is end entity;\n"
                          "architecture sim of t is\n"
                          "  component avg is\n"
                          "    generic (W : integer := 4);\n"
                          "    port (clk : in std_logic; din : in std_logic_vector(W-1 downto 0);\n"
                          "          dout : out std_logic_vector(W-1 downto 0));\n"
                          "  end component;\n"
                          "  component same is port (clk : in std_logic); end component;\n"
                          "  signal clk : std_logic := '0';\n"
                          "  signal din, dout : std_logic_vector(3 downto 0) := \"0011\";\n"
                          "begin\n"
                          "  clk <= not clk after 5 ns;\n"
                          "  filt : avg port map (clk, din, dout);\n"
                          "  two : same port map (clk);\n"
                          "end architecture;\n"));
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        NEED(objects);
        ObjectsPane* o = w.objects();
        o->setScope("t.filt");
        QVERIFY(settle(w));
        shot(&w, "mixed.png");
        if (o->itemOfObject("/filt/avg/d1") == nullptr)
            QSKIP("this nvc lists only the ports of a component instance");
        QCOMPARE(o->valueOf("/filt/d1"), QString("0000"));
        QCOMPARE(o->valueOf("/filt/top"), QString("3"));
        QCOMPARE(o->valueOf("/filt/w"), QString("4"));
        // one row for each, and that is the one of the waveform
        QStringList rows;
        for (int i = 0; i < o->tree()->topLevelItemCount(); ++i)
            if (o->tree()->topLevelItem(i)->text(ObjectsPane::kValueColumn) != QString())
                rows << o->tree()->topLevelItem(i)->text(0).section(QLatin1Char('['), 0, 0);
        rows.sort();
        QCOMPARE(rows, (QStringList{"clk", "cnt", "d1", "din", "dout", "top", "w"}));
        QCOMPARE(o->declarationPathOf(o->itemOfObject("/filt/avg/d1")), QString("t.filt.d1[3:0]"));

        w.sendCommand("run 12 ns");
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/filt/d1"), QString("0011"));
        QVERIFY(o->changedObjects().contains("/filt/avg/d1"));

        // Force, Watch and Release from the row
        const auto menuAt = [&](const char* path) {
            QTreeWidgetItem* row = o->itemOfObject(QLatin1String(path));
            o->tree()->clearSelection();
            o->tree()->setCurrentItem(row);
            row->setSelected(true);
            return std::unique_ptr<QMenu>(o->createContextMenu());
        };
        auto menu = menuAt("/filt/d1");
        QVERIFY(!entry(menu.get(), "clock")->isEnabled()); // a vector
        entry(menu.get(), "addToWatch")->trigger();
        entry(menu.get(), "force")->trigger();
        auto* dialog = qobject_cast<ForceDialog*>(w.inspector()->forceDialog());
        QVERIFY(dialog != nullptr);
        dialog->valueEdit()->setText("1010");
        dialog->okButton()->click();
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/filt/d1"), QString("1010"));
        QCOMPARE(w.inspector()->watch()->valueOf("/filt/avg/d1"), QString("1010"));
        QCOMPARE(w.inspector()->forces()->forces().size(), 1);
        w.sendCommand("run 20 ns");
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/filt/d1"), QString("1010"));
        entry(menuAt("/filt/d1").get(), "release")->trigger();
        QVERIFY(settle(w));
        QCOMPARE(w.inspector()->forces()->forces().size(), 0);

        // a condition with the path of the waveform, then a restart
        QVERIFY(w.inspector()->addCondition("/filt/cnt = 6", {}) > 0);
        QVERIFY(settle(w));
        w.sendCommand("run 1 us");
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/filt/cnt"), QString("00000000000000000000000000000110"));
        w.restartSimulation();
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/filt/d1"), QString("0000"));
        w.sendCommand("examine {/filt/g[1]/n} /filt/d1");
        QVERIFY(settle(w));
        QVERIFY(w.transcript()->text().contains("0 0000"));
        QVERIFY(!w.transcript()->text().contains("** Error"));

        // the tool tip of a name in the source of the module
        QVERIFY(w.showSource(d.file("m.v"), 3));
        for (const auto& [name, text] : {std::pair("d1", "d1 = 0000"), std::pair("TOP", "TOP = 3")}) {
            QString tip;
            w.inspector()->valueOfName(name, [&tip](const QString& t) { tip = t; });
            QVERIFY(w.waitUntilIdle());
            QCOMPARE(tip, QString(text));
        }

        // an instance with the name of the module around it
        o->setScope("t.two");
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/two/v"), QString("0001"));
        o->setScope("t.two.same");
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/two/same/same/v"), QString("0010"));
        QCOMPARE(o->declarationPathOf(o->itemOfObject("/two/same/same/v")), QString("t.two.same.v[3:0]"));
        w.sendCommand("run 12 ns");
        QVERIFY(settle(w));
        QCOMPARE(o->valueOf("/two/same/same/v"), QString("0010"));
    }

    void scriptsKeepTheirConditionsToThemselves_data() {
        QTest::addColumn<QByteArray>("when");
        QTest::newRow("plain") << QByteArray("when {/dut/count == 3} {incr ::n}");
        QTest::newRow("label") << QByteArray("when -label mine {/dut/count == 3} {incr ::n}");
    }
    void scriptsKeepTheirConditionsToThemselves() {
        QFETCH(QByteArray, when);
        AnalysedDesign d;
        PREPARE(d);
        std::ofstream("s.do", std::ios::binary)
            << ("set ::n 0\n" + when +
                "\nbp t.vhd 19 {set ::hit 1; run -continue} -hits 900\nrun 50 ns\n"
                "puts \"COUNT=$::n END\"\n")
                   .toStdString();
        const auto check = [](SimWindow& w) {
            const QString t = w.transcript()->text();
            QVERIFY2(t.contains("COUNT=1 END"), qPrintable(t));
            QVERIFY2(!t.contains("** Error"), qPrintable(t));
            QCOMPARE(w.inspector()->conditions().size(), 1);
            QCOMPARE(w.lineBreakpoints().size(), 1);
        };
        for (int session = 0; session < 2; ++session) {
            SimWindow w(d.environment(), d.file("s.ini"));
            QCOMPARE(w.inspector()->conditions().size(), 0);
            QCOMPARE(w.lineBreakpoints().size(), 0);
            QVERIFY(start(w));
            NEED(conditions);
            for (int again = 0; again < 2; ++again) { // in the same window, too
                w.transcript()->clear();
                QVERIFY(w.startSimulation({"-do", "s.do", "work.t"}));
                QVERIFY(settle(w));
                check(w);
            }
            // a script that is typed
            w.transcript()->clear();
            QVERIFY(w.startSimulation({"work.t"}));
            QVERIFY(settle(w));
            QCOMPARE(w.inspector()->conditions().size(), 0);
            w.sendCommand("do s.do");
            QVERIFY(settle(w));
            check(w);
        }
    }

    void typedConditionsAndBreakpointsAreKept() {
        AnalysedDesign d;
        PREPARE(d);
        std::ofstream("s.do", std::ios::binary) << "when {/dut/count == 9} {puts script}\n";
        {
            SimWindow w(d.environment(), d.file("s.ini"));
            QVERIFY(start(w));
            NEED(conditions);
            // all at once: what the script sets in between is told from what was typed
            w.sendCommand("when -label own {/dut/count == 2} {puts typed}");
            w.sendCommand("do s.do");
            w.sendCommand("bp t.vhd 19 {puts HELLO; run -continue} -hits 2");
            w.sendCommand("foreach v {4 5} {\n  when \"/dut/count == $v\" {puts loop}\n}");
            QVERIFY(settle(w));
            QCOMPARE(w.inspector()->conditions().size(), 4);
            QCOMPARE(w.inspector()->conditions().serialize().size(), 3);
            QCOMPARE(w.lineBreakpoints().size(), 1);
            QCOMPARE(w.lineBreakpoints()[0].command, QString("puts HELLO; run -continue"));
        }
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        QCOMPARE(w.inspector()->conditions().size(), 3);
        QCOMPARE(w.lineBreakpoints().size(), 1);
        QCOMPARE(w.lineBreakpoints()[0].command, QString("puts HELLO; run -continue"));
        QCOMPARE(w.lineBreakpoints()[0].stopHits, 2);
        w.transcript()->clear();
        w.sendCommand("run 42 ns");
        QVERIFY(settle(w));
        QVERIFY2(w.transcript()->text().contains("HELLO"), qPrintable(w.transcript()->text()));
    }

    void elementsOfArraysOfRecords() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare("entity t is end;\n"
                          "architecture a of t is\n"
                          "  type r_t is record x : integer; y : bit; end record;\n"
                          "  type ra_t is array (integer range <>) of r_t;\n"
                          "  type n_t is record a : ra_t(1 to 2); k : bit; end record;\n"
                          "  type na_t is array (integer range <>) of n_t;\n"
                          "  type m_t is array (0 to 1, 0 to 1) of r_t;\n"
                          "  signal ra : ra_t(0 to 1) := ((11, '0'), (22, '0'));\n"
                          "  signal na : na_t(-1 to 0);\n"
                          "  signal m : m_t;\n"
                          "begin\n"
                          "  na(-1).a(1).x <= 7 after 10 ns;\n"
                          "  m(0, 1).x <= 8 after 10 ns;\n"
                          "end;\n"));
        SimWindow w(d.environment(), d.file("s.ini"));
        w.findChild<QAction*>("recordMemories")->setChecked(true);
        QVERIFY(start(w));
        NEED(objects);
        w.objects()->setScope("t");
        QVERIFY(settle(w));
        if (w.objects()->itemOfObject("/ra(0)/x") == nullptr || w.objects()->valueOf("/ra(1)/x").isEmpty())
            QSKIP("this nvc gives the elements of an array of records one path");
        w.sendCommand("run 15 ns");
        QVERIFY(settle(w));
        const auto rowsWith = [&w](const QString& value) {
            return w.objects()
                ->tree()
                ->findItems(value, Qt::MatchExactly | Qt::MatchRecursive, ObjectsPane::kValueColumn)
                .size();
        };
        for (const char* scope : {"", "t"}) {
            w.objects()->setScope(QString(scope));
            QVERIFY(settle(w));
            QCOMPARE(w.objects()->valueOf("/ra(0)/x"), QString("11"));
            QCOMPARE(w.objects()->valueOf("/ra(1)/x"), QString("22"));
            QCOMPARE(w.objects()->valueOf("/na(-1)/a(1)/x"), QString("7"));
            QCOMPARE(w.objects()->valueOf("/m(0,1)/x"), QString("8")); // not in the waveform
            for (const char* v : {"11", "22", "7", "8"})
                QCOMPARE(rowsWith(v), 1); // the row of the waveform and that of the simulator are one
        }
        // The rows of the waveform and of Objects lead to the same element.
        emit w.objects()->addToWave({"t.ra[1].x"});
        QVERIFY(settle(w));
        QCOMPARE(w.wave()->rowCount(), 1);
        std::unique_ptr<QMenu> m(w.wave()->createContextMenu(0));
        QVERIFY(entry(m.get(), "force")->isEnabled());
        entry(m.get(), "force")->trigger();
        auto* f = qobject_cast<ForceDialog*>(w.inspector()->forceDialog());
        f->valueEdit()->setText("55");
        f->okButton()->click();
        QVERIFY(settle(w));
        QVERIFY(w.inspector()->forceDialog() == nullptr);
        QCOMPARE(w.objects()->valueOf("/ra(1)/x"), QString("55"));
        QCOMPARE(w.objects()->valueOf("/ra(0)/x"), QString("11"));
        w.objects()->tree()->setCurrentItem(w.objects()->itemOfObject("/ra(1)/x"));
        std::unique_ptr<QMenu> o(w.objects()->createContextMenu());
        QVERIFY(entry(o.get(), "release")->isEnabled());
        entry(o.get(), "release")->trigger();
        QVERIFY(settle(w));
        QVERIFY(w.inspector()->forces()->forces().isEmpty());
    }

    void verilogNamesThatDifferOnlyInCase() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare("`timescale 1ns/1ns\nmodule sub(input [3:0] a, input [3:0] A);\n"
                          "  reg [3:0] Only; initial Only = 4'd9;\n"
                          "endmodule\n"
                          "module v;\n"
                          "  reg [3:0] a, A, Clk; reg [3:0] \\a+b ;\n"
                          "  sub u(.a(a), .A(A)); sub U(.a(A), .A(a));\n"
                          "  initial begin a = 1; A = 2; Clk = 3; \\a+b = 0; #10 \\a+b = 4; end\n"
                          "endmodule\n",
                          "v.v"));
        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        w.resize(1500, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w) && w.startSimulation({"work.v"}) && settle(w));
        NEED(objects);
        w.sendCommand("run 5 ns");
        QVERIFY(settle(w));
        w.objects()->setScope("v");
        QVERIFY(settle(w));
        // A name of its own: lower case in the simulator, one row in Objects.
        QTreeWidgetItem* clk = w.objects()->itemOfObject("/clk");
        QVERIFY(clk != nullptr);
        QCOMPARE(clk->text(0).left(3), QString("Clk"));
        QCOMPARE(w.objects()->shellPathOf(clk), QString("/clk"));
        QCOMPARE(w.objects()->tree()->findItems("clk", Qt::MatchStartsWith | Qt::MatchRecursive).size(), 1);
        QTreeWidgetItem* upper = w.objects()->itemOfObject("/A");
        QTreeWidgetItem* lower = w.objects()->itemOfObject("/a");
        QVERIFY(upper != nullptr && lower != nullptr);
        if (w.objects()->shellPathOf(upper) != "/A" || w.objects()->valueOf("/A").isEmpty())
            QSKIP("this nvc gives a and A one path");
        QVERIFY(upper != lower);
        QCOMPARE(w.objects()->valueOf("/a"), QString("0001"));
        QCOMPARE(w.objects()->valueOf("/A"), QString("0010"));
        w.inspector()->openForce("/A");
        auto* f = qobject_cast<ForceDialog*>(w.inspector()->forceDialog());
        f->valueEdit()->setText("4'd12");
        f->okButton()->click();
        QVERIFY(settle(w));
        QCOMPARE(w.objects()->valueOf("/A"), QString("1100"));
        QCOMPARE(w.objects()->valueOf("/a"), QString("0001"));
        // The instances u and U, too. A port follows its variable in the next delta cycle.
        w.sendCommand("run 1 ns");
        QVERIFY(settle(w));
        w.objects()->setScope("v.U");
        QVERIFY(settle(w));
        QCOMPARE(w.objects()->valueOf("/U/A"), QString("0001"));
        QCOMPARE(w.objects()->valueOf("/U/a"), QString("1100"));
        QCOMPARE(w.objects()->valueOf("/U/only"), QString("1001"));
        // A condition on a name with special characters.
        w.sendCommand("when {/\\a+b == 4} {puts \"plus at $now\"}");
        w.sendCommand("run 10 ns");
        QVERIFY(settle(w));
        QVERIFY2(w.transcript()->text().contains("plus at 10000000\n"), qPrintable(w.transcript()->text()));
    }

    void waveRowsOfElements() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        w.findChild<QAction*>("recordMemories")->setChecked(true);
        QVERIFY(start(w));
        NEED(objects);
        w.sendCommand("run 42 ns");
        QVERIFY(settle(w));
        emit w.objects()->addToWave({"t.dut.mem[1][7:0]", "t.dut.count[7:0]"});
        QVERIFY(settle(w));
        QCOMPARE(w.wave()->rowCount(), 2);
        const auto trigger = [&w](int row, const char* what) {
            std::unique_ptr<QMenu> m(w.wave()->createContextMenu(row));
            QAction* a = entry(m.get(), what);
            QVERIFY2(a->isEnabled(), qPrintable(a->toolTip()));
            a->trigger();
        };
        trigger(0, "addToWatch");
        QCOMPARE(w.inspector()->watch()->paths(), QStringList{"/dut/mem(1)"});
        trigger(0, "force");
        auto* f = qobject_cast<ForceDialog*>(w.inspector()->forceDialog());
        QCOMPARE(f->signalPath(), QString("/dut/mem(1)"));
        f->valueEdit()->setText("16#A5");
        f->okButton()->click();
        QVERIFY(settle(w));
        w.sendCommand("force /dut/mem(3) 16#77");
        QVERIFY(settle(w));
        QCOMPARE(w.inspector()->forces()->forces().size(), 2);
        QCOMPARE(w.inspector()->watch()->valueOf("/dut/mem(1)"), QString("\"10100101\""));
        // the bit rows of that word, X"A5"
        w.wave()->toggleBits(0);
        QCOMPARE(w.wave()->rowCount(), 10);
        for (int r = 1; r <= 8; ++r) {
            if (w.wave()->rowBit(r) != 0 && w.wave()->rowBit(r) != 1)
                continue;
            trigger(r, "addToWatch");
        }
        QVERIFY(settle(w));
        QCOMPARE(w.inspector()->watch()->valueOf("/dut/mem(1)(0)"), QString("'1'"));
        QCOMPARE(w.inspector()->watch()->valueOf("/dut/mem(1)(1)"), QString("'0'"));
        trigger(0, "release"); // of this word only
        QVERIFY(settle(w));
        QCOMPARE(w.inspector()->forces()->forces().size(), 1);
        QCOMPARE(w.inspector()->forces()->forces().first().name, QString("/dut/mem(3)"));
    }

    void namesStopAtTheInstance() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare("entity cnt is port (clk : in bit); end;\n"
                          "architecture rtl of cnt is\n"
                          "  signal inside : integer := 5;\n"
                          "begin\n"
                          "  g: for i in 0 to 0 generate\n"
                          "    b: block signal near : integer := 6; begin\n"
                          "      reg: process (clk) variable total : integer := 3; begin\n"
                          "      end process;\n"
                          "    end block;\n"
                          "  end generate;\n"
                          "end;\n"
                          "entity t is end;\n"
                          "architecture sim of t is\n"
                          "  signal clk : bit;\n"
                          "  signal total : integer := 777;\n"
                          "begin\n"
                          "  dut: entity work.cnt port map (clk);\n"
                          "end;\n"));
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        NEED(objects);
        QVERIFY(w.showSource(d.file("t.vhd"), 7));
        w.objects()->setScope("t.dut.g(0).b");
        QVERIFY(settle(w));
        QString tip;
        const auto value = [&](const char* name) {
            tip.clear();
            w.inspector()->valueOfName(name, [&tip](const QString& t) { tip = t; });
            return w.waitUntilIdle() ? tip : QString("busy");
        };
        QCOMPARE(value("near"), QString("near = 6"));
        QCOMPARE(value("inside"), QString("inside = 5")); // through the block and the generate statement
        QCOMPARE(value("total"), QString());              // that of the instance around it is another one
    }

    void hoverStartsAtTheProcessesOfTheInstance() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        // Both units have processes in the file on view.
        QVERIFY(d.prepare("entity cnt is port (clk : in bit); end;\n"
                          "architecture rtl of cnt is\n"
                          "  signal n : integer := 5;\n"
                          "begin\n"
                          "  reg: process (clk) variable total : integer := 4; begin\n"
                          "    if clk = '1' then total := total + 1; end if;\n"
                          "  end process;\n"
                          "end;\n"
                          "entity idle is end;\n" // no process at all
                          "architecture rtl of idle is\n"
                          "  signal own : integer := 6;\n"
                          "begin\n"
                          "end;\n"
                          "entity t is end;\n"
                          "architecture sim of t is\n"
                          "  signal clk : bit;\n"
                          "  signal total : integer := 777;\n"
                          "begin\n"
                          "  clk <= not clk after 5 ns when now < 100 ns;\n"
                          "  dut: entity work.cnt port map (clk);\n"
                          "  quiet: entity work.idle;\n"
                          "end;\n"));
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        NEED(objects);
        w.sendCommand("run 42 ns");
        QVERIFY(settle(w));
        QVERIFY(w.showSource(d.file("t.vhd"), 5));
        QString tip;
        const auto value = [&](const char* name) {
            tip.clear();
            w.inspector()->valueOfName(name, [&tip](const QString& t) { tip = t; });
            return w.waitUntilIdle() ? tip : QString("busy");
        };
        w.objects()->setScope("t.dut");
        QVERIFY(settle(w));
        QCOMPARE(value("n"), QString("n = 5"));
        QCOMPARE(value("total"),
                 QString()); // a variable of a process below, and never that of the test bench
        w.objects()->setScope("t.quiet");
        QVERIFY(settle(w));
        QCOMPARE(value("own"), QString("own = 6"));
        QCOMPARE(value("total"), QString());
        w.objects()->setScope("t");
        QVERIFY(settle(w));
        QCOMPARE(value("total"), QString("total = 777"));
        w.objects()->setScope(QString()); // two instances with that file: a value would be a guess
        QVERIFY(settle(w));
        QCOMPARE(value("total"), QString());
    }

    void theForceDialogOutlivesTheSimulator() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        for (const bool restart : {false, true}) {
            w.inspector()->openForce("/dut/en");
            auto* f = qobject_cast<ForceDialog*>(w.inspector()->forceDialog());
            f->valueEdit()->setText("1");
            QVERIFY(f->okButton()->isEnabled());
            f->okButton()->click();
            QVERIFY(!f->okButton()->isEnabled());
            if (!restart) {
                w.session().kill();
                QTRY_VERIFY(!w.simulationRunning());
                QVERIFY(!f->okButton()->isEnabled());
                QVERIFY(!f->messageText().isEmpty());
            }
            QVERIFY(w.startSimulation({"work.t"}));
            QVERIFY(settle(w));
            QVERIFY2(f->okButton()->isEnabled(), qPrintable(f->messageText()));
            QPointer<ForceDialogBase> open(f);
            f->okButton()->click();
            QVERIFY(settle(w));
            QTRY_VERIFY(open.isNull());
        }
    }

    void watchMarksStayUntilTheSimulationGoesOn() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        NEED(objects);
        w.inspector()->addToWatch({"/dut/count"});
        QVERIFY(settle(w));
        w.sendCommand("run 42 ns");
        QVERIFY(settle(w));
        QCOMPARE(w.inspector()->watch()->changedPaths(), QStringList{"/dut/count"});
        w.setDockVisible("watch", false);
        w.setDockVisible("watch", true);
        QVERIFY(settle(w));
        w.inspector()->addToWatch({"/dut/limit"});
        QVERIFY(settle(w));
        QCOMPARE(w.inspector()->watch()->valueOf("/dut/limit"), QString("5"));
        QCOMPARE(w.inspector()->watch()->changedPaths(), QStringList{"/dut/count"});
        w.sendCommand("run 1 ns");
        QVERIFY(settle(w));
        QCOMPARE(w.inspector()->watch()->changedPaths(), QStringList());
    }

    void whatWasMadeBeforeADesignJoinsItsLists() {
        AnalysedDesign d;
        PREPARE(d);
        QString stored;
        {
            SimWindow w(d.environment(), d.file("s.ini"));
            QVERIFY(start(w));
            w.inspector()->addToWatch({"/dut/count"});
            w.inspector()->addCondition("/dut/count == 7", {});
            w.toggleLineBreakpoint(d.file("t.vhd"), 19);
            QVERIFY(w.waitUntilIdle());
        }
        QSettings s(d.file("s.ini"), QSettings::IniFormat);
        for (const QString& k : s.allKeys()) // a window that knows no design yet
            if (!k.startsWith("debug/"))
                s.remove(k);
        s.sync();
        SimWindow w(d.environment(), d.file("s.ini"));
        QCOMPARE(w.inspector()->watch()->count(), 0);
        w.inspector()->addToWatch({"/dut/state", "/dut/count"});
        w.inspector()->addCondition("/dut/count == 9", {});
        w.toggleLineBreakpoint(d.file("t.vhd"), 26);
        QVERIFY(start(w));
        QCOMPARE(w.inspector()->watch()->paths(), (QStringList{"/dut/count", "/dut/state"}));
        QCOMPARE(w.inspector()->conditions().size(), 2);
        QCOMPARE(w.lineBreakpoints().size(), 2);
        w.stopSimulation();
        SimWindow again(d.environment(), d.file("s.ini"));
        QCOMPARE(again.inspector()->watch()->count(), 2);
        QCOMPARE(again.inspector()->conditions().size(), 2);
        QCOMPARE(again.lineBreakpoints().size(), 2);
    }

    void theTranscriptHasOnlyTheCommandsOfTheUser() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        w.toggleLineBreakpoint(d.file("t.vhd"), 18);
        QVERIFY(start(w));
        QVERIFY(w.startSimulation({"-do", "add wave /clk; puts given", "work.t"}));
        QVERIFY(settle(w));
        w.sendCommand("run 100 ns"); // stops at line 18
        QVERIFY(settle(w));
        QVERIFY(w.stoppedAtSource());
        w.stepStatement(StepKind::Over);
        QVERIFY(settle(w));
        w.toggleLineBreakpoint(d.file("t.vhd"), 18);
        w.continueRun();
        QVERIFY(settle(w));
        w.addBreakpoint("200", "ns");
        w.stepDelta();
        QVERIFY(settle(w));
        w.restartSimulation();
        QVERIFY(settle(w));
        const QString t = w.transcript()->text();
        for (const char* own :
             {"-json", "namespace eval", "source {", "lvdsim_vsim", "lvd_stack", "lvdsim_quiet", "processes",
              "breakpoint list", "describe", "locals", "exit\n", "{\"v\""})
            QVERIFY2(!t.contains(own), qPrintable(QString(own) + "\n" + t));
        for (const char* user : {"add wave /clk; puts given\n", "% run 100 ns\n", "% step -over\n",
                                 "breakpoint add 200 ns\n", "% step -delta\n", "restart\n"})
            QVERIFY2(t.contains(user), qPrintable(QString(user) + "\n" + t));
        QVERIFY2(t.contains(QRegularExpression("> breakpoint delete \\d+")), qPrintable(t));
    }

    void manyObjectsAndALongRun() {
        AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QByteArray src = "entity t is end;\narchitecture a of t is\n  signal clk : bit;\n";
        constexpr int kSignals = 3000;
        for (int i = 0; i < kSignals; ++i)
            src += "  signal s" + QByteArray::number(i) + " : integer := 0;\n";
        src += "begin\n  clk <= not clk after 5 ns;\n";
        for (int i = 0; i < kSignals; i += 100)
            src += "  s" + QByteArray::number(i) + " <= s" + QByteArray::number(i) + " + 1 when clk'event;\n";
        QVERIFY(d.prepare((src + "end;\n").constData()));
        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        w.resize(1500, 900);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QVERIFY(w.startSimulation({"work.t"}));
        QVERIFY(settle(w));
        NEED(objects);
        w.objects()->setScope("t");
        QElapsedTimer t;
        t.start();
        QVERIFY(settle(w));
        const qint64 first = t.restart();
        QCOMPARE(w.objects()->valueOf("/s2999"), QString("0"));
        w.sendCommand("run 1 ns");
        QVERIFY(w.waitUntilIdle());
        t.restart();
        QVERIFY(settle(w));
        const qint64 again = t.elapsed();

        // during a run nothing is sent: the shell would answer it only after the run
        w.sendCommand("run 200 us");
        const int sent = w.session().commandsSent();
        QSignalSpy asked(w.objects(), &ObjectsPane::valuesWanted);
        w.objects()->askNow();
        w.objects()->tree()->scrollToBottom();
        qint64 longest = 0;
        while (w.session().commandsSent() == sent && w.session().busy()) {
            t.restart();
            QTest::qWait(1);
            longest = qMax(longest, t.elapsed());
            if (w.session().commandsSent() == sent)
                QCOMPARE(asked.count(), 0);
        }
        qInfo("%d objects: first %lld ms, refresh %lld ms, longest event loop turn in a run %lld ms",
              kSignals, first, again, longest);
        QVERIFY(settle(w));
        QVERIFY(w.objects()->valueOf("/s0") != QString("0"));
    }

    /// Pictures for docs/images; nothing is checked that is not checked above.
    void pictures() {
        if (!qEnvironmentVariableIsSet("LVDSIM_TEST_SHOTS"))
            QSKIP("only with LVDSIM_TEST_SHOTS=<folder>");
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        QVERIFY(start(w));
        NEED(objects);
        w.structure()->tree()->expandAll();
        w.structure()->tree()->setCurrentItem(w.structure()->tree()->topLevelItem(0)->child(0)->child(0));
        w.sendCommand("add wave /clk /en /dut/count /dut/state");
        w.inspector()->addToWatch({"/dut/count", "/dut/reg/total", "/dut/mem(0)", "/dut/state"});
        w.inspector()->watch()->tree()->topLevelItem(0)->setSelected(true);
        w.inspector()->watch()->setRadixOfSelected(Radix::Unsigned);
        w.showSource(d.file("t.vhd"), 19);
        w.sendCommand("run 72 ns");
        QVERIFY(settle(w));
        w.inspector()->openClock("/dut/en");
        qobject_cast<ClockDialog*>(w.inspector()->forceDialog())->okButton()->click();
        QVERIFY(settle(w));
        w.setDockVisible("forces", true);
        w.resizeDocks({w.findChild<QDockWidget*>("objectsDock")}, {400}, Qt::Horizontal);
        w.wave()->zoomFull();
        shot(&w, "objects_values.png");
        emit w.inspector()->forces()->releaseAllRequested();
        w.setLineBreakpointProperties(d.file("t.vhd"), 18, "total = 12", 0, {});
        w.inspector()->addCondition("/dut/count == 10", {});
        w.setDockVisible("breakpoints", true);
        w.sendCommand("run -all");
        QVERIFY(settle(w));
        w.wave()->zoomFull();
        shot(&w, "conditions.png");
    }

    void anOlderKernelIsNotDisturbed() {
        AnalysedDesign d;
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        // conditions kept from another simulator version
        w.inspector()->addCondition("/dut/count == 7", {});
        QVERIFY(start(w));
        w.sendCommand("run 42 ns");
        QVERIFY(settle(w));
        QVERIFY2(!w.transcript()->text().contains("** Error"), qPrintable(w.transcript()->text()));
        QVERIFY(!w.transcript()->text().contains("lvdsim_quiet"));
        QCOMPARE(w.inspector()->conditions().size(), 1);
        if (!w.inspector()->features().conditions) {
            QCOMPARE(w.inspector()->conditions()[0].state, LineBreakpoint::State::Rejected);
        }
        if (!w.inspector()->features().objects) {
            QVERIFY(w.objects()->signalCount() > 0);
            QVERIFY(w.objects()->tree()->isColumnHidden(ObjectsPane::kValueColumn));
        }
    }
};

QTEST_MAIN(TestSimInspector)
#include "test_sim_inspector.moc"
