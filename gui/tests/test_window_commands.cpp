// SPDX-License-Identifier: GPL-3.0-or-later
// Console commands that act on the window (view, add list, add mem, ...), the scripted edits of the wave
// rows, restart after the sources of the open project changed, and what is said when nothing is running.
#include "app/project_session.hpp"
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "nvc_test_design.hpp"
#include "wave/list_window.hpp"
#include "wave/wave_widget.hpp"

#include <QDockWidget>
#include <QSignalSpy>
#include <QtTest>

using namespace lvd::gui;

namespace {

const char* kDesign = R"(
entity t is end;
architecture a of t is
  signal clk, en : bit := '0';
  signal cnt : integer := 0;
  type mem_t is array (0 to 3) of bit_vector(3 downto 0);
  signal mem : mem_t;
begin
  clk <= not clk after 5 ns;
  en <= '1' after 22 ns;
  process (clk) begin
    if clk = '1' then
      cnt <= cnt + 1;
    end if;
  end process;
end;
)";

#define START(d, w)                                                                                          \
    if (!(d).nvc.found)                                                                                      \
        QSKIP("nvc not found (set LVDSIM_NVC)");                                                             \
    QVERIFY((d).prepare(kDesign));                                                                           \
    SimWindow w((d).environment(), (d).file("settings.ini"));                                                \
    w.setDialogsEnabled(false);                                                                              \
    w.resize(1400, 900);                                                                                     \
    w.show()

/// The text that a command adds to the transcript.
QString said(SimWindow& w, const QString& command) {
    const qsizetype before = w.transcript()->text().size();
    w.sendCommand(command);
    if (w.simulationRunning())
        w.waitUntilIdle();
    return w.transcript()->text().mid(before);
}

} // namespace

class TestWindowCommands : public QObject {
    Q_OBJECT
private slots:
    void theViewCommandShowsEachWindow() {
        testing::AnalysedDesign d;
        START(d, w);
        QVERIFY(w.startSimulation({"-do", "run 50 ns", "work.t"}));
        QVERIFY(w.waitUntilIdle());
        const QList<QPair<QString, QString>> names = {
            {"library", "library"},         {"structure", "structure"},   {"objects", "objects"},
            {"signals", "objects"},         {"transcript", "transcript"}, {"processes", "processes"},
            {"breakpoints", "breakpoints"}, {"source", "source"},         {"list", "list"},
            {"memory", "memory"},           {"watch", "watch"},           {"locals", "locals"},
        };
        for (const auto& [word, dock] : names) {
            auto* q = w.findChild<QDockWidget*>(dock + "Dock");
            QVERIFY2(q != nullptr, qPrintable(dock));
            q->hide();
            const QString out = said(w, "view " + word);
            QVERIFY2(!q->isHidden(), qPrintable(word + "\n" + out));
        }
        QVERIFY(said(w, "view nonsense").contains("no window named nonsense"));
        QVERIFY(!said(w, "view wave").contains("**"));
        QVERIFY(!said(w, "add list -hex /t/cnt").contains("**"));
        QVERIFY(said(w, "add list /t/none").contains("**"));
        QVERIFY(!said(w, "add mem /t/mem").contains("**"));
        QVERIFY(said(w, "add mem /t/none").contains("**"));
    }

    void scriptedEditsOfTheRows() {
        testing::AnalysedDesign d;
        START(d, w);
        QVERIFY(w.startSimulation({"-do", "add wave /t/clk /t/en /t/cnt; run 100 ns", "work.t"}));
        QVERIFY(w.waitUntilIdle());
        const auto rows = [&w] {
            QStringList l;
            for (int i = 0; i < w.wave()->rowCount(); ++i)
                l << QString::fromStdString(w.wave()->rowName(i));
            return l.join(' ');
        };
        QCOMPARE(rows(), QString("t.clk t.en t.cnt"));
        const QList<QPair<QString, QString>> steps = {
            {"move-bottom t.clk", "t.en t.cnt t.clk"},
            {"move-top t.clk", "t.clk t.en t.cnt"},
            {"move-down t.clk 2", "t.en t.cnt t.clk"},
            {"move-up t.clk 2", "t.clk t.en t.cnt"},
            {"rename t.en enable", "t.clk enable t.cnt"},
            {"group t.clk,enable g", "g t.clk enable t.cnt"},
            {"move-to-group t.cnt g", "g t.clk enable t.cnt"},
            {"toggle g", "g"},
            {"toggle g", "g t.clk enable t.cnt"},
            {"move-to-group t.cnt -", "g t.clk enable t.cnt"},
            {"ungroup g", "t.clk enable t.cnt"},
            {"undo", "g t.clk enable t.cnt"},
            {"redo", "t.clk enable t.cnt"},
            {"divider-below t.cnt last", "t.clk enable t.cnt last"},
            {"delete last", "t.clk enable t.cnt"},
            {"select t.clk", "t.clk enable t.cnt"},
            {"edge next rising", "t.clk enable t.cnt"},
            {"edge prev falling", "t.clk enable t.cnt"},
            {"edge next", "t.clk enable t.cnt"},
            {"select t.cnt", "t.clk enable t.cnt"},
            {"find next 3", "t.clk enable t.cnt"},
            {"find prev 1 equals", "t.clk enable t.cnt"},
            {"drag t.cnt t.clk 0.2", "t.clk enable t.cnt"},
        };
        for (const auto& [op, expected] : steps) {
            QVERIFY2(w.applyWaveOp(op), qPrintable(op + ": " + w.lastError()));
            QVERIFY2(rows() == expected, qPrintable(op + ": " + rows()));
        }
        QVERIFY(w.applyWaveOp("select t.cnt"));
        w.wave()->toggleAnalogForSelection();
        QVERIFY(w.applyWaveOp("analog-range t.cnt 0 5"));
        QVERIFY(w.applyWaveOp("analog-range t.cnt auto"));
        for (const char* wrong :
             {"", "nonsense", "select none", "move-up none", "rename none x", "toggle none", "zoom 0",
              "follow maybe", "edit none", "drag t.cnt none 0", "drag none t.clk 0", "analog-range t.cnt 1",
              "move-to-group t.cnt none", "find next 99999", "compare-with nods t.cnt",
              "compare-with x t.cnt bad", "compare-datasets a b - bad", "difference next", "delete none"}) {
            QVERIFY2(!w.applyWaveOp(wrong), wrong);
            QCOMPARE(rows(), QString("t.clk enable t.cnt"));
        }
    }

    void restartAnalysesTheChangedSourcesOfTheProject() {
        testing::AnalysedDesign d;
        START(d, w);
        const auto put = [](const char* name, const QByteArray& text) {
            QFile f(name);
            return f.open(QIODevice::WriteOnly) && f.write(text) == text.size();
        };
        QVERIFY(put("p.lvdproj", "[project]\nname = p\n[library work]\nfile = t.vhd\n[test one]\ntop = t\n"));
        QVERIFY(w.openProject(d.file("p.lvdproj")));
        QVERIFY(w.simulateTest("one"));
        QVERIFY(w.project()->waitForCompile());
        QTRY_VERIFY(w.simulationRunning());
        QVERIFY(w.waitUntilIdle());
        said(w, "run 100 ns");
        QVERIFY2(said(w, "examine /t/cnt").contains("10"), qPrintable(w.transcript()->text()));

        QByteArray changed(kDesign);
        changed.replace("cnt + 1", "cnt + 2");
        QTest::qWait(1100); // the time of a file may have whole seconds only
        QVERIFY(put("t.vhd", changed));
        QSignalSpy started(&w, &SimWindow::simulationStarted);
        w.restartSimulation();
        QVERIFY(w.transcript()->text().contains("sources changed: analysing them"));
        QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 30000);
        QVERIFY(w.waitUntilIdle());
        said(w, "run 100 ns");
        QVERIFY2(said(w, "examine /t/cnt").contains("20"), qPrintable(w.transcript()->text()));

        // A change that does not analyse: the simulation stays and the reason is told.
        QTest::qWait(1100);
        QVERIFY(put("t.vhd", changed + "\nnonsense;\n"));
        w.restartSimulation();
        QTRY_VERIFY_WITH_TIMEOUT(w.transcript()->text().contains("was not started again"), 30000);
        QCOMPARE(started.count(), 1);
        QVERIFY(w.simulationRunning());
        QVERIFY(said(w, "examine /t/cnt").contains("20"));
    }

    void nothingIsRunning() {
        testing::AnalysedDesign d;
        START(d, w);
        w.restartSimulation();
        QVERIFY(w.transcript()->text().contains("Nothing to restart"));
        QVERIFY(said(w, "run 10 ns").contains("No simulation is running"));
        w.addBreakpoint("10", "ns");
        QVERIFY(w.transcript()->text().contains("No simulation is running"));
        w.continueRun();
        w.stepStatement(StepKind::Over);
        QVERIFY(!w.refreshCoverage());
        QVERIFY(!w.saveMergedCoverage("x.ncdb"));
        QVERIFY(!w.exportCoverageReport("report"));
        QVERIFY(!w.showSource("none.vhd", 1));
        QVERIFY(!w.openDataset("none.fst"));
        QVERIFY(!w.closeDataset("none"));
        QVERIFY(!w.startSimulation({}));
        QVERIFY(!w.simulationRunning());

        QVERIFY(w.startSimulation({"work.t"}));
        QVERIFY(w.waitUntilIdle());
        w.addBreakpoint("-3", "ns");
        QVERIFY(w.transcript()->text().contains("must be a positive number"));
        w.continueRun();
        QVERIFY(w.transcript()->text().contains("no process is stopped at a source line"));
        w.stepStatement(StepKind::Out);
        QVERIFY(w.transcript()->text().contains("need a process stopped at a source line"));
    }
};

QTEST_MAIN(TestWindowCommands)
#include "test_window_commands.moc"
