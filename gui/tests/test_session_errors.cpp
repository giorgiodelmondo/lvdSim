// SPDX-License-Identifier: GPL-3.0-or-later
// A simulator that cannot be started, and one that ends on its own: what the session and the window say.
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "nvc_test_design.hpp"
#include "sim/nvc_session.hpp"

#include <QProcess>
#include <QSignalSpy>
#include <QtTest>

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;
using Kind = SimulatorEnd::Kind;

namespace {

const char* kDesign = R"(
entity t is end;
architecture a of t is
  signal clk : bit;
begin
  clk <= not clk after 5 ns;
end;
entity broken is generic (n : natural); end;
architecture a of broken is
  signal v : bit_vector(1 to 3);
begin
  v(n) <= '1';
end;
)";

} // namespace

#define PREPARE(d)                                                                                           \
    AnalysedDesign d;                                                                                        \
    if (!d.nvc.found)                                                                                        \
        QSKIP("nvc not found (set LVDSIM_NVC)");                                                             \
    QVERIFY(d.prepare(kDesign))

class TestSessionErrors : public QObject {
    Q_OBJECT
private slots:
    void aMissingSimulatorIsReportedOnce() {
        NvcSession s;
        QSignalSpy failed(&s, &NvcSession::failed);
        NvcSession::Config c;
        c.nvc = "D:/no/such/folder/nvc.exe";
        QVERIFY(!s.start(c));
        QCoreApplication::processEvents();
        QCOMPARE(failed.count(), 1);
        const QString text = failed.first().first().toString();
        QVERIFY(text.contains("LVDSIM_NVC"));
        QVERIFY(text.contains(QDir::toNativeSeparators(c.nvc)));
    }

    void theWindowReportsAMissingSimulatorOnce() {
        PREPARE(d);
        auto env = d.environment();
        env.nvc = "D:/no/such/folder/nvc.exe";
        SimWindow w(env, d.file("s.ini"));
        w.setDialogsEnabled(false);
        QVERIFY(!w.startSimulation({"work.t"}));
        QCoreApplication::processEvents();
        QCOMPARE(w.transcript()->text().count("could not be started"), 1);
        QVERIFY(w.lastError().contains("LVDSIM_NVC"));
    }

    void theEndOfTheProcessIsClassified() {
        auto kind = [](int code, bool crashed, bool caught, bool asked, bool ready) {
            return classifySimulatorEnd(code, crashed, caught, asked, ready).kind;
        };
        QCOMPARE(kind(0, false, false, false, true), Kind::Requested);
        QCOMPARE(kind(3, false, false, true, true), Kind::Requested); // quit -code 3
        QCOMPARE(kind(1, true, false, true, true), Kind::Requested);  // killed by the GUI
        QCOMPARE(kind(1, false, false, false, false), Kind::StartupFailure);
        QCOMPARE(kind(1, false, false, false, true), Kind::Unexpected);
        QCOMPARE(kind(2, false, true, false, false), Kind::Unexpected); // nvc caught a signal
        QCOMPARE(kind(0, false, true, false, true), Kind::Requested);   // a design printed that text
        const SimulatorEnd crash =
            classifySimulatorEnd(static_cast<int>(0xC0000005u), true, false, false, true);
        QCOMPARE(crash.kind, Kind::Unexpected);
        QVERIFY2(crash.text.contains("0xc0000005"), qPrintable(crash.text));
#ifdef Q_OS_WIN
        const SimulatorEnd dll =
            classifySimulatorEnd(static_cast<int>(0xC0000135u), true, false, false, false);
        QCOMPARE(dll.kind, Kind::MissingLibrary);
        QVERIFY(dll.text.contains("LVDSIM_NVC_DLLDIR"));
#endif
        QVERIFY(classifySimulatorEnd(7, false, false, false, true).text.contains("exit code 7"));
    }

    void quitInAScriptIsNoError() {
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        QSignalSpy ended(&w, &SimWindow::simulationFinished);
        QVERIFY(w.startSimulation({"-do", "run 5 ns; quit -code 3", "work.t"}));
        QVERIFY(ended.count() == 1 || ended.wait(20000));
        QCOMPARE(ended.first().first().toInt(), 3);
        QCOMPARE(w.session().lastEnd().kind, Kind::Requested);
        QVERIFY(w.lastError().isEmpty());
        QVERIFY(w.transcript()->text().contains("simulation ended (exit code 3)"));
        QVERIFY(!w.transcript()->text().contains("\n@@lvd"));
    }

    void stoppingIsNoError() {
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        QVERIFY(w.startSimulation({"work.t"}));
        QVERIFY(w.waitUntilIdle());
        w.stopSimulation();
        QCOMPARE(w.session().lastEnd().kind, Kind::Requested);
        QVERIFY(w.lastError().isEmpty());
    }

    void aSimulatorKilledFromOutsideIsReported() {
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        QSignalSpy ended(&w, &SimWindow::simulationFinished);
        QVERIFY(w.startSimulation({"work.t"}));
        QVERIFY(w.waitUntilIdle());
        const QString pid = QString::number(w.session().processId());
#ifdef Q_OS_WIN
        QCOMPARE(QProcess::execute("taskkill", {"/F", "/PID", pid}), 0);
#else
        QCOMPARE(QProcess::execute("kill", {"-9", pid}), 0);
#endif
        QVERIFY(ended.count() == 1 || ended.wait(10000));
        QCOMPARE(w.session().lastEnd().kind, Kind::Unexpected);
        QVERIFY2(w.lastError().contains("simulator"), qPrintable(w.lastError()));
        QVERIFY(w.lastError().contains("exit code") || w.lastError().contains("signal 9"));
        QVERIFY(w.transcript()->text().contains(w.lastError()));
        // and the window goes on
        QVERIFY(w.startSimulation({"work.t"}));
        QVERIFY(w.waitUntilIdle());
        QVERIFY(w.lastError().isEmpty());
    }

    void aDesignThatDoesNotElaborate() {
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        QSignalSpy ended(&w, &SimWindow::simulationFinished);
        QVERIFY(w.startSimulation({"work.broken"})); // the generic has no value
        QVERIFY(ended.count() == 1 || ended.wait(20000));
        QCOMPARE(w.session().lastEnd().kind, Kind::StartupFailure);
        QVERIFY(w.lastError().contains("before the design was ready (exit code 1)"));
    }

    // The prompt comes while the receiver of the reply waits for something else in an event loop: the session
    // stayed busy for good.
    void aPromptDuringANestedEventLoopIsSeen() {
        PREPARE(d);
        SimWindow w(d.environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        QVERIFY(w.startSimulation({"work.t"}));
        QVERIFY(w.waitUntilIdle());
        int replies = 0;
        connect(&w.session(), &NvcSession::reply, &w, [&] {
            ++replies;
            QTest::qWait(800);
        });
        w.sendCommand("puts {{\"v\":1}}; flush stdout; after 200");
        QVERIFY(w.waitUntilIdle(5000));
        QVERIFY(replies > 0); // the Objects dock asks, too
        QVERIFY(!w.session().busy());
    }
};

QTEST_MAIN(TestSessionErrors)
#include "test_session_errors.moc"
