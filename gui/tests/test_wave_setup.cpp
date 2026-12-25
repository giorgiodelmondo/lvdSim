// SPDX-License-Identifier: GPL-3.0-or-later
// `delete wave` and `delete list` with patterns, the port filters of `add wave`, saving and loading the rows,
// and the question about rows that were changed and not saved. All with a real simulation.
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "nvc_test_design.hpp"
#include "wave/list_window.hpp"
#include "wave/wave_widget.hpp"

#include <QAction>
#include <QtTest>

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;
using Answer = SimWindow::WaveSetupAnswer;

namespace {

const char* kPorts = R"(
library ieee; use ieee.std_logic_1164.all;
entity sub is
  port (i : in std_logic; o : out std_logic; io : inout std_logic; b : buffer std_logic);
end;
architecture a of sub is
  signal s : std_logic;
begin
  s <= i; o <= s; b <= not i;
end;
library ieee; use ieee.std_logic_1164.all;
entity t is end;
architecture a of t is
  signal i : std_logic := '0';
  signal o, io, b : std_logic;
begin
  u : entity work.sub port map (i, o, io, b);
  i <= '1' after 10 ns;
end;
entity other is end;
architecture a of other is
  signal z : bit;
begin
  z <= '1' after 1 ns;
end;
)";

QStringList rowsOf(const SimWindow& w) {
    QStringList l;
    for (int i = 0; i < w.wave()->rowCount(); ++i)
        l << QString::fromStdString(w.wave()->rowName(i));
    return l;
}

QStringList columnsOf(const SimWindow& w) {
    QStringList l;
    for (const auto& c : w.list()->model()->signalColumns())
        l << QString::fromStdString(c.path);
    return l;
}

QByteArray contents(const QString& path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

#define START(d, w, script)                                                                                  \
    AnalysedDesign d;                                                                                        \
    if (!d.nvc.found)                                                                                        \
        QSKIP("nvc not found (set LVDSIM_NVC)");                                                             \
    QVERIFY(d.prepare(kPorts));                                                                              \
    SimWindow w(d.environment(), d.file("s.ini"));                                                           \
    w.setDialogsEnabled(false);                                                                              \
    QVERIFY(w.startSimulation({"-do", script, "work.t"}));                                                   \
    QVERIFY(w.waitUntilIdle())

class TestWaveSetup : public QObject {
    Q_OBJECT

    static void typed(SimWindow& w, const QString& command) {
        w.transcript()->submitCommand(command);
        QVERIFY(w.waitUntilIdle());
    }

private slots:
    void deleteWaveTakesPatterns() {
        START(d, w, "add wave /*; add wave /u/s; run 20 ns");
        QCOMPARE(rowsOf(w), (QStringList{"t.i", "t.o", "t.io", "t.b", "t.u.s"}));
        typed(w, "delete wave /t/i");
        QCOMPARE(rowsOf(w), (QStringList{"t.o", "t.io", "t.b", "t.u.s"}));
        QVERIFY(w.wave()->undo()); // one step of the history
        QCOMPARE(w.wave()->rowCount(), 5);
        typed(w, "delete wave /nothere");
        QCOMPARE(w.wave()->rowCount(), 5);
        QVERIFY(w.transcript()->text().contains("no row matches /nothere"));
        typed(w, "delete wave -in");
        QCOMPARE(w.wave()->rowCount(), 5);
        QVERIFY(w.transcript()->text().contains("unknown option '-in'"));
        typed(w, "delete wave /*");
        QCOMPARE(rowsOf(w), QStringList{"t.u.s"});
        typed(w, "delete wave *");
        QCOMPARE(w.wave()->rowCount(), 0);
        typed(w, "add wave /*");
        typed(w, "delete wave");
        QCOMPARE(w.wave()->rowCount(), 0);
    }

    void deleteListTakesPatterns() {
        START(d, w, "add list /i /o; add list -expr {i and o}; run 20 ns");
        QCOMPARE(columnsOf(w), (QStringList{"t.i", "t.o", "=i and o"}));
        typed(w, "delete list /t/o");
        QCOMPARE(columnsOf(w), (QStringList{"t.i", "=i and o"}));
        typed(w, "delete list /t/o");
        QVERIFY(w.transcript()->text().contains("no column matches /t/o"));
        typed(w, "delete list *");
        QVERIFY(columnsOf(w).isEmpty());
    }

    void addWaveFiltersByPortMode_data() {
        QTest::addColumn<QString>("option");
        QTest::addColumn<QStringList>("rows");
        QTest::newRow("in") << "-in" << QStringList{"t.u.i"};
        QTest::newRow("out") << "-out" << QStringList{"t.u.o", "t.u.b"};
        QTest::newRow("inout") << "-inout" << QStringList{"t.u.io"};
        QTest::newRow("internal") << "-internal" << QStringList{"t.u.s"};
        QTest::newRow("ports") << "-ports" << QStringList{"t.u.i", "t.u.o", "t.u.io", "t.u.b"};
    }
    void addWaveFiltersByPortMode() {
        QFETCH(QString, option);
        QFETCH(QStringList, rows);
        START(d, w, "run 1 ns");
        typed(w, "add wave " + option + " /t/u/*");
        QCOMPARE(rowsOf(w), rows);
        typed(w, "add list " + option + " /t/u/*");
        QCOMPARE(columnsOf(w), rows);
        if (option != "-internal") {
            typed(w, "add wave " + option + " /t/*"); // the top has no ports
            QCOMPARE(rowsOf(w), rows);
            QVERIFY(w.transcript()->text().contains("no signal with that port mode matches"));
        }
    }

    void onlyChangesOfTheUserCount() {
        START(d, w, "add wave /*; run 1 ns");
        QVERIFY(!w.waveSetupUnsaved()); // the start script
        QFile more("more.do");
        QVERIFY(more.open(QIODevice::WriteOnly));
        more.write("add wave /u/s\n");
        more.close();
        typed(w, "do more.do");
        QCOMPARE(w.wave()->rowCount(), 5);
        QVERIFY(!w.waveSetupUnsaved()); // a script can be run again
        w.sendCommand("add wave /u/s"); // --send
        QVERIFY(w.waitUntilIdle());
        QVERIFY(!w.waveSetupUnsaved());
        typed(w, "add wave /u/i");
        QVERIFY(w.waveSetupUnsaved());
        QVERIFY(w.saveWaveFormat("a.do"));
        QVERIFY(!w.waveSetupUnsaved());
        w.wave()->selectRow(0);
        QVERIFY(w.wave()->moveSelectedRows(1));
        QVERIFY(w.waveSetupUnsaved());
        QVERIFY(w.saveWaveLayout("a.lvdlayout"));
        QVERIFY(!w.waveSetupUnsaved());
        QVERIFY(w.loadWaveFormat("a.do"));
        QVERIFY(!w.waveSetupUnsaved());
        typed(w, "delete wave /u/s");
        QVERIFY(w.waveSetupUnsaved());
        QVERIFY(w.loadWaveFormat("a.do")); // loading more rows does not save the change
        QVERIFY(w.waveSetupUnsaved());
        typed(w, "delete wave");
        QVERIFY(!w.waveSetupUnsaved()); // nothing left to save
    }

    void closingAsks() {
        START(d, w, "add wave /*; run 1 ns");
        w.show();
        int asked = 0;
        Answer answer;
        w.setWaveSetupPrompt([&](const QString&) {
            ++asked;
            return answer;
        });
        typed(w, "add wave /u/s");
        answer.choice = Answer::Cancel;
        answer.dontAskAgain = true; // does not count with Cancel
        QVERIFY(!w.close());
        QCOMPARE(asked, 1);
        QVERIFY(w.isVisible());
        QVERIFY(w.simulationRunning());
        QVERIFY(w.askToSaveWaveSetup());

        answer = {Answer::Save, false, d.file("no/such/folder/a.do")}; // cannot be written: stay
        QVERIFY(!w.close());
        QVERIFY(w.lastError().contains("was not saved"));

        answer = {Answer::Save, false, d.file("kept.do")};
        QVERIFY(w.close());
        QCOMPARE(asked, 3);
        QVERIFY(contents(d.file("kept.do")).contains("add wave /t/u/s"));
    }

    void doNotAskAgain() {
        START(d, w, "add wave /*; run 1 ns");
        int asked = 0;
        w.setWaveSetupPrompt([&](const QString&) {
            ++asked;
            return Answer{Answer::Discard, true, {}};
        });
        typed(w, "add wave /u/s");
        QVERIFY(w.close());
        QCOMPARE(asked, 1);
        QVERIFY(!w.askToSaveWaveSetup());

        SimWindow again(d.environment(), d.file("s.ini")); // a setting, and it can be switched on again
        QAction* a = again.findChild<QAction*>("askSaveWave");
        QVERIFY(a != nullptr);
        QVERIFY(!a->isChecked());
        a->trigger();
        QVERIFY(again.askToSaveWaveSetup());
    }

    void anotherDesignAsksTheSameOneDoesNot() {
        START(d, w, "add wave /*; run 1 ns");
        QString question;
        int asked = 0;
        Answer answer;
        w.setWaveSetupPrompt([&](const QString& q) {
            ++asked;
            question = q;
            return answer;
        });
        QVERIFY(w.startChosenDesign({"work.t"})); // nothing changed yet
        QVERIFY(w.waitUntilIdle());
        typed(w, "add wave /u/s");
        QVERIFY(w.startChosenDesign({"work.t"}));
        QVERIFY(w.waitUntilIdle());
        w.restartSimulation();
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(asked, 0);
        QVERIFY(w.waveSetupUnsaved());

        QVERIFY(!w.startChosenDesign({"work.other"})); // Cancel
        QCOMPARE(asked, 1);
        QVERIFY(question.contains("work.other"));
        QVERIFY(w.store()->findSignal("t.i") != lvd::wave::kNoSignal); // still the first design

        answer.choice = Answer::Discard;
        QVERIFY(w.startChosenDesign({"work.other"}));
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(asked, 2);
        QVERIFY(w.store()->findSignal("other.z") != lvd::wave::kNoSignal);
        QVERIFY(!w.waveSetupUnsaved());
    }

    void nothingIsAskedWithoutAScreen() {
        START(d, w, "add wave /*; run 1 ns");
        w.setDialogsEnabled(true); // the offscreen platform alone must be enough
        typed(w, "add wave /u/s");
        QVERIFY(w.waveSetupUnsaved());
        if (QGuiApplication::platformName() != "offscreen")
            QSKIP("needs the offscreen platform");
        QVERIFY(w.close());
    }

    void failedFilesGiveTheReason() {
        START(d, w, "add wave /*; run 1 ns");
        auto fails = [&w](bool ok, const char* what, const char* reason) {
            const QString e = w.lastError();
            const bool good =
                !ok && e.contains(what) && e.contains(reason) && w.transcript()->text().contains(what);
            if (!good)
                qWarning() << ok << e;
            return good;
        };
        QVERIFY(fails(w.saveWaveFormat("no/dir/a.do"), "wave format was not saved",
                      "cannot write no/dir/a.do: "));
        QVERIFY(
            fails(w.saveWaveLayout("no/dir/a.l"), "wave layout was not saved", "cannot write no/dir/a.l: "));
        QVERIFY(fails(w.loadWaveFormat("none.do"), "wave format was not loaded", "cannot read none.do: "));
        QVERIFY(fails(w.loadWaveLayout("none.l"), "wave layout was not loaded", "cannot read none.l: "));
        QFile bad("bad.do");
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("add wave /not/here\n");
        bad.close();
        QVERIFY(fails(w.loadWaveFormat("bad.do"), "wave format was not loaded", "no signal matches"));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("run 10 ns\n");
        bad.close();
        QVERIFY(fails(w.loadWaveFormat("bad.do"), "wave format was not loaded", "no add wave command"));
        QVERIFY(fails(w.loadWaveLayout("bad.do"), "wave layout was not loaded", "bad.do: "));
        QCOMPARE(w.wave()->rowCount(), 4); // untouched
    }
};

QTEST_MAIN(TestWaveSetup)
#include "test_wave_setup.moc"
