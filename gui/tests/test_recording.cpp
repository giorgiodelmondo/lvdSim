// SPDX-License-Identifier: GPL-3.0-or-later
// Which signals a simulation records: what the windows show and what is logged, from when on, and what a
// restart and the next session keep.
#include "app/log_names.hpp"
#include "app/objects_pane.hpp"
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "nvc_test_design.hpp"
#include "wave/list_window.hpp"
#include "wave/wave_widget.hpp"

#include <lvdwave/wave_commands.hpp>

#include <QAction>
#include <QMenu>
#include <QStatusBar>
#include <QTreeWidget>
#include <QtTest>

#include <algorithm>
#include <memory>

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;
using lvd::wave::SignalId;
using lvd::wave::Time;

namespace {

const char* kDesign = R"(
package p is signal glob : bit := '0'; end;
library ieee; use ieee.std_logic_1164.all;
entity sub is port (clk : in std_logic; q : out std_logic_vector(3 downto 0)); end;
architecture a of sub is
  signal cnt : natural := 0;
begin
  process (clk) begin if rising_edge(clk) then cnt <= cnt + 1; end if; end process;
  q <= "0011" when cnt mod 2 = 0 else "0100";
end;
library ieee; use ieee.std_logic_1164.all;
entity t is end;
architecture a of t is
  type rec is record a : std_logic; b : std_logic_vector(1 downto 0); end record;
  signal clk : std_logic := '0';
  signal other : std_logic := '0';
  signal r : rec := ('0', "00");
  signal q : std_logic_vector(3 downto 0);
  signal \a.b\ : std_logic := '0';
  signal Cnt2 : natural := 0;
begin
  clk <= not clk after 5 ns;
  other <= clk;
  r.a <= clk;
  \a.b\ <= clk;
  u : entity work.sub port map (clk, q);
  g : for i in 0 to 1 generate
    signal gs : std_logic;
  begin
    gs <= clk;
  end generate;
end;
)";

const char* kVerilog = R"(
module leaf(input clk, output [3:0] Q);
  reg [3:0] Cnt = 0;
  reg \odd[1] = 0;
  always @(posedge clk) begin Cnt <= Cnt + 1; \odd[1] <= ~\odd[1] ; end
  assign Q = Cnt;
endmodule
module t;
  reg clk = 0;
  wire [3:0] q;
  reg [7:0] mem [0:3];
  always #5 clk = ~clk;
  leaf u(clk, q);
  genvar i;
  generate for (i = 0; i < 2; i = i + 1) begin : g wire w; assign w = clk; end endgenerate
endmodule
)";

struct Recording : AnalysedDesign {
    std::unique_ptr<SimWindow> window() const {
        auto w = std::make_unique<SimWindow>(environment(), file("settings.ini"));
        w->setDialogsEnabled(false);
        return w;
    }
};

bool sent(SimWindow& w, const char* command) {
    w.sendCommand(command);
    return w.waitUntilIdle();
}

/// As if typed in the console.
bool typed(SimWindow& w, const char* command) {
    emit w.transcript()->commandEntered(QString::fromLatin1(command));
    return w.waitUntilIdle();
}

const lvd::wave::Signal& signalOf(SimWindow& w, const char* path) {
    const SignalId id = w.store()->findSignal(path);
    if (id == lvd::wave::kNoSignal)
        qFatal("no signal %s", path);
    return w.store()->signal(id);
}

std::set<std::string> recorded(const SimWindow& w) {
    std::set<std::string> out;
    for (SignalId i = 0; i < w.store()->signalCount(); ++i)
        if (w.store()->recording(i))
            out.insert(w.store()->pathOf(i));
    return out;
}

constexpr Time kNs = 1000000;

} // namespace

#define START(w, ...)                                                                                        \
    QVERIFY((w).startSimulation(__VA_ARGS__));                                                               \
    QVERIFY((w).waitUntilIdle());                                                                            \
    if ((w).logBlocker().contains("every signal"))                                                           \
    QSKIP("this nvc has no log command")
#define PREPARE(d)                                                                                           \
    if (!(d).nvc.found)                                                                                      \
        QSKIP("nvc not found (set LVDSIM_NVC)");                                                             \
    QVERIFY((d).prepare(kDesign))

class TestRecording : public QObject {
    Q_OBJECT
    std::unique_ptr<Recording> design_; // of patternsMeanTheSame()
    std::unique_ptr<SimWindow> window_;
    bool isVerilog_ = false;

private slots:
    void cleanupTestCase() {
        window_.reset();
        design_.reset();
    }

    /// It refuses --log=none; the session starts again without it.
    void anNvcWithoutLogRecordsEverything() {
        Recording d;
        PREPARE(d);
        auto w = d.window();
        QVERIFY(w->startSimulation({"-do", "add wave /t/clk; run 20 ns", "work.t"}));
        QVERIFY(w->waitUntilIdle());
        if (w->logBlocker().isEmpty())
            QSKIP("this nvc has the log command");
        QVERIFY2(w->transcript()->text().contains("started again, recording every signal"),
                 qPrintable(w->transcript()->text()));
        QCOMPARE(recorded(*w).size(), w->store()->signalCount());
        QVERIFY(signalOf(*w, "t.other").changeCount() > 3);
        QCOMPARE(w->wave()->rowCount(), 1);
        w->restartSimulation();
        QVERIFY(w->waitUntilIdle());
        QCOMPARE(w->transcript()->text().count("started again, recording every signal"), 1);
    }

    /// Stopped and shown again before the first run: the stream still says that it is recorded.
    void aRowAfterStopLoggingAtTimeZero() {
        Recording d;
        PREPARE(d);
        auto w = d.window();
        START(*w, {"-do", "add wave /t/clk; log /t/other", "work.t"});
        w->logSignals({"t.other"}, false);
        QVERIFY(w->waitUntilIdle());
        emit w->objects()->addToWave({"t.other"});
        QVERIFY(w->waitUntilIdle());
        QVERIFY(sent(*w, "run 20 ns"));
        QVERIFY(w->store()->recording(w->store()->findSignal("t.other")));
        QVERIFY(signalOf(*w, "t.other").gaps().empty());
    }

    void onlyWhatIsShownIsRecorded() {
        Recording d;
        PREPARE(d);
        auto w = d.window();
        QVERIFY(!w->recordAll());
        START(*w, {"work.t"});
        QVERIFY(w->sessionArguments().contains("--log=none"));
        QVERIFY(recorded(*w).empty());
        QVERIFY(sent(*w, "add wave /t/clk"));
        QVERIFY(sent(*w, "run 20 ns"));
        // The port is the same signal.
        QCOMPARE(recorded(*w), (std::set<std::string>{"t.clk", "t.u.clk"}));
        QCOMPARE(signalOf(*w, "t.clk").changeCount(), std::size_t{5});
        QVERIFY(signalOf(*w, "t.clk").gaps().empty());
        QVERIFY(signalOf(*w, "t.other").neverRecorded());
        // The simulator's values do not depend on it.
        QVERIFY(sent(*w, "puts \"other=[examine /other]\""));
        QVERIFY(w->transcript()->text().contains("other='0'"));

        // Between two runs: from here on.
        QVERIFY(w->objects() != nullptr);
        emit w->objects()->addToWave({"t.other"});
        QVERIFY(w->statusBar()->currentMessage().contains("from 20 ns"));
        QVERIFY(w->waitUntilIdle());
        QVERIFY(sent(*w, "run 20 ns"));
        const auto& other = signalOf(*w, "t.other");
        QVERIFY(!other.recordedAt(10 * kNs));
        QVERIFY(other.recordedAt(20 * kNs));
        QCOMPARE(other.changeCount(), std::size_t{5}); // the value at 20 ns, 25, 30, 35, 40
    }

    void aRowAddedDuringARunStartsAtItsEnd() {
        Recording d;
        PREPARE(d);
        auto w = d.window();
        START(*w, {"work.t"});
        w->sendCommand("run 2 ms");
        QTRY_VERIFY(w->simulationRunning() && w->session().busy());
        emit w->objects()->addToWave({"t.clk"});
        QVERIFY2(w->statusBar()->currentMessage().contains("from the end of this run"),
                 qPrintable(w->statusBar()->currentMessage()));
        QVERIFY(w->waitUntilIdle(60000));
        QVERIFY(w->store()->recording(w->store()->findSignal("t.clk")));
        QVERIFY(!signalOf(*w, "t.clk").recordedAt(1000 * kNs));
        QVERIFY(sent(*w, "run 10 ns"));
        QVERIFY(signalOf(*w, "t.clk").recordedAt(2000005 * kNs));
        QCOMPARE(signalOf(*w, "t.clk").changeCount(), std::size_t{3});
    }

    void aScriptThatAddsAndRunsHasEverything_data() {
        QTest::addColumn<QString>("command");
        QTest::addColumn<QStringList>("signals_");
        QTest::newRow("expression") << "add wave -label e -expr {u/cnt > 1 and r.a = '1' and x\"3\" = q}"
                                    << QStringList{"t.u.cnt", "t.r.a", "t.q[3:0]"};
        QTest::newRow("bus") << "add wave -vbus b -radix hex /t/r/b@1 /t/other"
                             << QStringList{"t.r.b[1:0]", "t.other"};
        QTest::newRow("compare") << "add wave -compare -tolerance {1 ns} /t/clk /t/other"
                                 << QStringList{"t.clk", "t.other"};
        QTest::newRow("group") << "add wave -group G -radix unsigned /t/u/*" << QStringList{"t.u.cnt"};
        QTest::newRow("record") << "add wave /t/r" << QStringList{"t.r.a", "t.r.b[1:0]"};
        QTest::newRow("ports") << "add wave -r -out /*" << QStringList{"t.u.q[3:0]"};
        QTest::newRow("recursive name") << "add wave -r gs" << QStringList{"t.g(0).gs", "t.g(1).gs"};
        QTest::newRow("list") << "add list -hex /t/q" << QStringList{"t.q[3:0]"};
        QTest::newRow("extended") << "add wave \"/t/\\\\a.b\\\\\"" << QStringList{"t.\\a.b\\"};
        QTest::newRow("log") << "log /t/other; log t/u/cnt" << QStringList{"t.other", "t.u.cnt"};
        QTest::newRow("add log") << "add log -r /*" << QStringList{"t.other", "t.u.cnt", "t.g(1).gs"};
    }
    void aScriptThatAddsAndRunsHasEverything() {
        QFETCH(QString, command);
        QFETCH(QStringList, signals_);
        Recording d;
        PREPARE(d);
        auto w = d.window();
        START(*w, {"-do", command + "; run 50 ns", "work.t"});
        for (const QString& p : signals_) {
            const auto& s = signalOf(*w, qPrintable(p));
            QVERIFY2(s.recordedAt(0) && s.gaps().empty() && s.changeCount() > 0, qPrintable(p));
        }
        QVERIFY2(!w->transcript()->text().contains("** "), qPrintable(w->transcript()->text()));
        // Nothing is asked for a second time.
        QVERIFY(!w->statusBar()->currentMessage().contains("recorded"));
    }

    void restoredRowsAreRecordedFromTheStart() {
        Recording d;
        PREPARE(d);
        {
            auto w = d.window();
            START(*w, {"-do", "add wave /t/other; add wave -expr {q = x\"3\"}; add wave /t/clk", "work.t"});
            QVERIFY(w->close());
        }
        auto w = d.window();
        START(*w, {"-do", "run 50 ns", "work.t"});
        QCOMPARE(w->wave()->rowCount(), 3);
        for (const char* p : {"t.other", "t.q[3:0]", "t.clk"})
            QVERIFY2(signalOf(*w, p).recordedAt(0) && signalOf(*w, p).gaps().empty(), p);
        QVERIFY(signalOf(*w, "t.u.cnt").neverRecorded());
    }

    void aRestartKeepsTheSet() {
        Recording d;
        PREPARE(d);
        auto w = d.window();
        START(*w, {"-do", "add wave /t/other; add wave /t/u/cnt; run 20 ns", "work.t"});
        QVERIFY(sent(*w, "delete wave /t/other")); // stays recorded
        QVERIFY(sent(*w, "log /t/r/a"));
        w->logSignals({"t.u.cnt"}, false); // a row that is not
        QVERIFY(w->waitUntilIdle());
        const std::set<std::string> set = {"t.other", "t.r.a"};
        QCOMPARE(recorded(*w), set);

        w->restartSimulation(); // in the same process
        QVERIFY(w->waitUntilIdle());
        QVERIFY(sent(*w, "run 20 ns"));
        QCOMPARE(recorded(*w), set);
        QVERIFY(signalOf(*w, "t.other").recordedAt(0));

        QVERIFY(w->startSimulation({"work.t"})); // a new one
        QVERIFY(w->waitUntilIdle());
        QVERIFY(sent(*w, "run 20 ns"));
        QCOMPARE(recorded(*w), set);
        QVERIFY(signalOf(*w, "t.other").recordedAt(0));
        QVERIFY(signalOf(*w, "t.other").gaps().empty());

        // A new row of a signal the user had stopped is wanted again.
        QVERIFY(sent(*w, "delete wave *"));
        QVERIFY(sent(*w, "add wave /t/u/cnt"));
        QVERIFY(w->store()->recording(w->store()->findSignal("t.u.cnt")));
    }

    void whatTheUserLoggedComesBackInTheNextSession() {
        Recording d;
        PREPARE(d);
        {
            auto w = d.window();
            START(*w, {"-do", "add wave /t/clk; log /t/q", "work.t"});
            QVERIFY(typed(*w, "log -r /t/u/*"));
            w->logSignals({"t.other"}, true);
            QVERIFY(w->waitUntilIdle());
            QVERIFY(typed(*w, "nolog /t/u/q"));
            QCOMPARE(w->userLogs().size(), 3); // not the one of the script
            QVERIFY(w->close());
        }
        auto w = d.window();
        START(*w, {"-do", "run 20 ns", "work.t"});
        QCOMPARE(recorded(*w), (std::set<std::string>{"t.clk", "t.other", "t.u.clk", "t.u.cnt"}));
        QVERIFY(signalOf(*w, "t.u.cnt").recordedAt(0));
        QVERIFY2(!w->transcript()->text().contains("repeatLog"), qPrintable(w->transcript()->text()));
    }

    void recordAllSignals() {
        Recording d;
        PREPARE(d);
        {
            auto w = d.window();
            auto* action = w->findChild<QAction*>("recordAll");
            QVERIFY(action != nullptr && !action->isChecked());
            action->trigger();
            QVERIFY(w->recordAll());
        }
        auto w = d.window(); // the setting is kept
        QVERIFY(w->recordAll());
        START(*w, {"-do", "add wave /t/clk; run 20 ns", "work.t"});
        QVERIFY(!w->sessionArguments().contains("--log=none"));
        QCOMPARE(recorded(*w).size(), w->store()->signalCount());

        // Off: what is shown stays, without a break.
        w->setRecordAll(false);
        QVERIFY(w->waitUntilIdle());
        if (w->logBlocker().contains("every signal")) {
            QCOMPARE(w->transcript()->text().count("this nvc has no log command"), 1);
            QCOMPARE(recorded(*w).size(), w->store()->signalCount());
            QSKIP("this nvc has no log command");
        }
        QCOMPARE(recorded(*w), (std::set<std::string>{"t.clk", "t.u.clk"}));
        QVERIFY(sent(*w, "run 20 ns"));
        for (Time t = 0; t <= 40 * kNs; t += kNs)
            QVERIFY(signalOf(*w, "t.clk").recordedAt(t));
        QVERIFY(signalOf(*w, "t.other").recordedAt(20 * kNs));
        QVERIFY(!signalOf(*w, "t.other").recordedAt(30 * kNs));
        // On again: from now on.
        w->setRecordAll(true);
        QVERIFY(w->waitUntilIdle());
        QCOMPARE(recorded(*w).size(), w->store()->signalCount());
        w->setRecordAll(false);
        QVERIFY(w->waitUntilIdle());

        // One start decides for itself; the next one of the design records the rows again.
        QVERIFY(w->startSimulation({"-lvdlog", "all", "work.t"}));
        QVERIFY(w->waitUntilIdle());
        QCOMPARE(recorded(*w).size(), w->store()->signalCount());
        QVERIFY(w->startSimulation({"work.t"}));
        QVERIFY(w->waitUntilIdle());
        QCOMPARE(recorded(*w), (std::set<std::string>{"t.clk", "t.u.clk"}));
    }

    void menusAndMarks() {
        Recording d;
        PREPARE(d);
        auto w = d.window();
        START(*w, {"-do", "add wave /t/clk; run 20 ns", "work.t"});
        QTreeWidgetItem* other = w->objects()->itemOfObject("/other");
        QVERIFY(other != nullptr);
        QVERIFY(other->toolTip(0).contains("not recorded"));
        QVERIFY(w->objects()->itemOfObject("/clk")->toolTip(0).contains(", recorded"));
        w->objects()->tree()->clearSelection();
        other->setSelected(true);
        w->objects()->tree()->setCurrentItem(other);
        {
            const std::unique_ptr<QMenu> menu(w->objects()->createContextMenu());
            QVERIFY(!menu->findChild<QAction*>("stopLogging")->isEnabled());
            QVERIFY(menu->findChild<QAction*>("log")->isEnabled());
            menu->findChild<QAction*>("log")->trigger();
        }
        QVERIFY(w->waitUntilIdle());
        QVERIFY(w->store()->recording(w->store()->findSignal("t.other")));
        QVERIFY(w->objects()->itemOfObject("/other")->toolTip(0).contains(", recorded"));
        {
            const std::unique_ptr<QMenu> menu(w->wave()->createContextMenu(0));
            QVERIFY(!menu->findChild<QAction*>("log")->isEnabled());
            menu->findChild<QAction*>("stopLogging")->trigger();
        }
        QVERIFY(w->waitUntilIdle());
        QCOMPARE(recorded(*w), std::set<std::string>{"t.other"});
        // Other rows do not switch it on again.
        QVERIFY(sent(*w, "add wave /t/q"));
        QCOMPARE(recorded(*w), (std::set<std::string>{"t.other", "t.q[3:0]"}));
        w->stopSimulation();
        const std::unique_ptr<QMenu> menu(w->wave()->createContextMenu(0));
        QVERIFY(!menu->findChild<QAction*>("log")->isEnabled());
    }

    /// The simulator logs what `add wave` finds, although each reads the patterns itself.
    void patternsMeanTheSame_data() {
        QTest::addColumn<bool>("verilog");
        QTest::addColumn<QString>("pattern");
        QTest::addColumn<bool>("recursive");
        for (const char* p : {"/*",         "/t/*",      "/clk",   "/t/clk",    "t/clk",      "/T/CLK",
                              "/t/cnt2",    "/t/Cnt2",   "/t/c*",  "/t/?lk",    "/t/u/*",     "/u/*",
                              "u/cnt",      "/t/r",      "/t/r/*", "/t/r/b",    "/t/*/clk",   "/t/q[3:0]",
                              "/t/g(0)/gs", "/t/g(*)/*", "/*/*",   "/t/nosuch", "/t/\\a.b\\", "/t/*b*"})
            for (const bool r : {false, true})
                QTest::addRow("vhdl %s%s", r ? "-r " : "", p) << false << QString::fromLatin1(p) << r;
        for (const char* p : {"/*", "/t/*", "/t/u/Cnt", "/t/u/cnt", "/t/u/C*", "/t/u/q", "/t/u/Q[3:0]",
                              "/t/g[1]/w", "/t/g*/*", "/t/u/*", "/t/?/*"})
            for (const bool r : {false, true})
                QTest::addRow("verilog %s%s", r ? "-r " : "", p) << true << QString::fromLatin1(p) << r;
    }
    void patternsMeanTheSame() {
        QFETCH(bool, verilog);
        QFETCH(QString, pattern);
        QFETCH(bool, recursive);
        // One simulation for all rows of a language.
        std::unique_ptr<Recording>& design = design_;
        std::unique_ptr<SimWindow>& window = window_;
        bool& isVerilog = isVerilog_;
        if (!window || isVerilog != verilog) {
            window.reset();
            design.reset();
            design = std::make_unique<Recording>();
            if (!design->nvc.found)
                QSKIP("nvc not found (set LVDSIM_NVC)");
            QVERIFY(design->prepare(verilog ? kVerilog : kDesign, verilog ? "t.v" : "t.vhd"));
            window = design->window();
            isVerilog = verilog;
            QVERIFY(window->startSimulation({"work.t"}));
            QVERIFY(window->waitUntilIdle());
        }
        if (!window->logBlocker().isEmpty())
            QSKIP("this nvc has no log command");
        // What is switched off within a time step ends with it.
        QVERIFY(sent(*window, "nolog -r /*; run 1 ns"));
        const std::set<std::string> left = recorded(*window);
        QVERIFY2(left.empty(), left.empty() ? "" : left.begin()->c_str());
        // Not `add wave`: the window would make up for a difference.
        QVERIFY(window->waitUntilIdle());
        window->sendCommand(
            QStringLiteral("::lvd::logShown wave {%1 {%2}}").arg(recursive ? "-r" : "", pattern));
        if (pattern.endsWith('\\')) // no word in braces
            window->sendCommand(QStringLiteral("::lvd::logShown wave [list %1 \"%2\"]")
                                    .arg(recursive ? "-r" : "", QString(pattern).replace("\\", "\\\\")));
        QVERIFY(window->waitUntilIdle());
        const std::set<std::string> kernel = recorded(*window);
        const lvd::wave::WaveStore& store = *window->store();
        for (const std::string& p : lvd::wave::expandWavePattern(store, pattern.toStdString(), recursive))
            QVERIFY2(kernel.count(p) != 0, p.c_str());
        // A name without a wildcard may take some more with -r, aliases of what was asked for, and the inside
        // of a scope: rows of the wave window are never scopes.
    }

    void namesForTheSimulator() {
        using lvd::gui::kernelSignalName;
        QCOMPARE(kernelSignalName("t.u.count[7:0]"), QString("/u/count"));
        QCOMPARE(kernelSignalName("t.mem[3][7:0]"), QString("/mem[3]"));
        QCOMPARE(kernelSignalName("t.\\a.b\\"), QString("/\\a.b\\"));
        QCOMPARE(kernelSignalName("t.g(0).\\x.y\\.z"), QString("/g(0)/\\x.y\\/z"));
        QCOMPARE(kernelSignalName("t"), QString());
        lvd::wave::DisplayModel m;
        m.root().children.push_back(
            lvd::wave::DisplayModel::makeExpression("e", "a and /t/u.b /= x\"3F\" or ref:/t/c = 16#1F#"));
        QCOMPARE(lvd::gui::kernelNamesOfRows(m), (QStringList{"/a", "/and", "/t/u/b", "/u/b", "/or"}));
    }
};

QTEST_MAIN(TestRecording)
#include "test_recording.moc"
