// SPDX-License-Identifier: GPL-3.0-or-later
// The wave window of each design and waveform file, kept in the settings: what comes back, when it does not,
// and how it goes together with scripts and with the question about unsaved rows.
#include "app/portable_mode.hpp"
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "nvc_test_design.hpp"
#include "wave/wave_widget.hpp"

#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;
using Answer = SimWindow::WaveSetupAnswer;

namespace {

QByteArray vcd(const char* scope, int steps) {
    QByteArray t = QByteArray("$timescale 1ns $end\n$scope module ") + scope +
                   " $end\n$var wire 1 ! clk $end\n$var wire 8 # count [7:0] $end\n$upscope $end\n"
                   "$enddefinitions $end\n";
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

const char* kDesign = R"(
library ieee; use ieee.std_logic_1164.all;
entity t is end;
architecture a of t is
  signal clk, rst : std_logic := '0';
begin
  clk <= not clk after 5 ns;
end;
library ieee; use ieee.std_logic_1164.all;
entity other is end;
architecture a of other is
  signal x : std_logic := '0';
begin
  x <= not x after 5 ns;
end;
)";

struct Files {
    QTemporaryDir dir;
    QString path(const char* n) const { return dir.filePath(n); }
    std::unique_ptr<SimWindow> window() const {
        auto w = std::make_unique<SimWindow>(lvd::tools::discoverEnvironment(), path("settings.ini"));
        w->setDialogsEnabled(false);
        return w;
    }
};

} // namespace

class TestWaveRestore : public QObject {
    Q_OBJECT
private slots:
    void aFileComesBackAsItWasLeft() {
        Files f;
        write(f.path("a.vcd"), vcd("tb", 100));
        write(f.path("b.vcd"), vcd("tb", 50));
        write(f.path("other.vcd"), vcd("top", 50));
        {
            auto w = f.window();
            QVERIFY(w->openWaveFile(f.path("a.vcd")));
            QVERIFY(w->openDataset(f.path("b.vcd"), "ref"));
            w->sendCommand("add wave -radix unsigned -label n /tb/count; add wave ref:/tb/clk");
            w->sendCommand("wave cursor add -time 300ns -name start -lock 1; wave cursor add -time 500ns; "
                           "configure wave -namecolwidth 199; wave zoom range 200ns 600ns");
            // Another file and back within the session.
            QVERIFY(w->openWaveFile(f.path("other.vcd")));
            QCOMPARE(w->wave()->rowCount(), 0); // a row of a dataset alone does not keep them
            w->sendCommand("delete wave *; add wave /top/clk");
            QVERIFY(w->close());
        }
        auto w = f.window();
        QVERIFY(w->openWaveFile(f.path("a.vcd")));
        QCOMPARE(w->wave()->rowCount(), 2);
        QCOMPARE(QString::fromStdString(w->wave()->rowName(0)), QString("n"));
        QCOMPARE(w->wave()->displayModel().root().children[0].radix, lvd::wave::Radix::Unsigned);
        QCOMPARE(w->wave()->datasetNames(), QStringList{"ref"});
        QVERIFY(w->wave()->rowSignal(1) != nullptr);
        QCOMPARE(w->wave()->cursorCount(), 2);
        QCOMPARE(w->wave()->cursorName(0), QString("start"));
        QVERIFY(w->wave()->cursorLocked(0));
        QCOMPARE(w->wave()->activeCursor(), 1);
        QVERIFY(std::abs(w->wave()->view().startTime - 200) < 1.5);
        QVERIFY(std::abs(w->wave()->view().endTime() - 600) < 1.5);
        QCOMPARE(w->wave()->viewSetup().nameWidth, 199);
        QVERIFY(!w->waveSetupUnsaved());

        QVERIFY(w->openWaveFile(f.path("other.vcd")));
        w->closeWaveFile();
        // A dataset that is gone is said, the rest comes back.
        w.reset();
        QFile::remove(f.path("b.vcd"));
        w = f.window();
        QVERIFY(w->openWaveFile(f.path("a.vcd")));
        QCOMPARE(w->wave()->rowCount(), 2);
        QVERIFY(w->transcript()->text().contains("b.vcd"));
    }

    void switchedOff() {
        Files f;
        write(f.path("a.vcd"), vcd("tb", 100));
        {
            auto w = f.window();
            QVERIFY(w->restoreWaveSetups());
            w->setRestoreWaveSetups(false);
            QVERIFY(w->openWaveFile(f.path("a.vcd")));
            w->sendCommand("add wave -r /*");
            QVERIFY(w->close());
        }
        auto w = f.window();
        w->setRestoreWaveSetups(true); // nothing was stored either
        QVERIFY(w->openWaveFile(f.path("a.vcd")));
        QCOMPARE(w->wave()->rowCount(), 0);
    }

    void aScriptReplacesRestoredRowsUntilTheyAreTouched() {
        Files f;
        write(f.path("a.vcd"), vcd("tb", 100));
        write(f.path("wave.do"), "add wave /tb/clk\nadd wave /tb/count\n");
        const auto session = [&](auto then) {
            auto w = f.window();
            QVERIFY(w->openWaveFile(f.path("a.vcd")));
            then(*w);
            QVERIFY(w->close());
        };
        session([&](SimWindow& w) { w.sendCommand("do {" + f.path("wave.do") + "}"); });
        session([&](SimWindow& w) {
            QCOMPARE(w.wave()->rowCount(), 2);
            w.sendCommand("do {" + f.path("wave.do") + "}");
            QCOMPARE(w.wave()->rowCount(), 2); // not four
        });
        session([&](SimWindow& w) {
            QCOMPARE(w.wave()->rowCount(), 2);
            QVERIFY(w.loadWaveFormat(f.path("wave.do")));
            QCOMPARE(w.wave()->rowCount(), 2);
        });
        session([&](SimWindow& w) {
            w.wave()->insertDivider("mine"); // now they are the user's
            w.sendCommand("add wave /tb/clk");
            QCOMPARE(w.wave()->rowCount(), 4);
        });
    }

    void theQuestionAboutUnsavedRows() {
        Files f;
        write(f.path("a.vcd"), vcd("tb", 100));
        const auto session = [&](Answer::Choice choice, int rowsBefore) {
            auto w = f.window();
            int asked = 0;
            w->setWaveSetupPrompt([&](const QString&) {
                ++asked;
                return Answer{choice, false, {}};
            });
            QVERIFY(w->openWaveFile(f.path("a.vcd")));
            QCOMPARE(w->wave()->rowCount(), rowsBefore);
            w->wave()->insertDivider("more"); // by the user
            QVERIFY(w->waveSetupUnsaved());
            QVERIFY(w->close());
            QCOMPARE(asked, 1);
        };
        session(Answer::Keep, 0);
        session(Answer::Discard, 1); // the present rows are dropped ...
        session(Answer::Keep, 1);    // ... and those of before come back
        auto w = f.window();
        QVERIFY(w->openWaveFile(f.path("a.vcd")));
        QCOMPARE(w->wave()->rowCount(), 2);
    }

    void onlyTheLastTwentyAreKept() {
        Files f;
        auto w = f.window();
        for (int i = 0; i < 24; ++i) {
            const QString p = f.path(qPrintable(QString("f%1.vcd").arg(i)));
            write(p, vcd("tb", 3));
            QVERIFY(w->openWaveFile(p));
            if (i == 0)
                w->sendCommand("add wave -r /*");
        }
        QVERIFY(w->close());
        QSettings s(f.path("settings.ini"), QSettings::IniFormat);
        s.beginGroup("waveSetups");
        QCOMPARE(s.childGroups().size(), 20);
    }

    void damagedSettingsDoNoHarm() {
        Files f;
        write(f.path("a.vcd"), vcd("tb", 5));
        {
            auto w = f.window();
            QVERIFY(w->openWaveFile(f.path("a.vcd")));
            w->sendCommand("add wave -r /*");
            QVERIFY(w->close());
        }
        {
            QSettings s(f.path("settings.ini"), QSettings::IniFormat);
            s.beginGroup("waveSetups");
            const QString k = s.childGroups().value(0);
            QVERIFY(!k.isEmpty());
            s.setValue(k + "/rows", QByteArray("garbage"));
            s.setValue(k + "/view", "wave zoom range x\nrm\n{");
            s.setValue(k + "/datasets", QStringList{"odd"});
        }
        auto w = f.window();
        QVERIFY(w->openWaveFile(f.path("a.vcd")));
        QCOMPARE(w->wave()->rowCount(), 0);
        QCOMPARE(w->wave()->cursorCount(), 0);
    }

    void aSimulation() {
        AnalysedDesign d;
        if (!d.prepare(kDesign))
            QSKIP("nvc is not available");
        const auto window = [&] {
            auto w = std::make_unique<SimWindow>(d.environment(), d.file("settings.ini"));
            w->setDialogsEnabled(false);
            return w;
        };
        {
            auto w = window();
            QVERIFY(w->startSimulation({"work.t"}));
            QVERIFY(w->waitUntilIdle());
            w->sendCommand("add wave /clk");
            QVERIFY(w->waitUntilIdle());
            w->sendCommand("run 100 ns");
            QVERIFY(w->waitUntilIdle());
            w->sendCommand("wave cursor add -time 20ns; wave zoom range 10ns 50ns");
            QVERIFY(w->waitUntilIdle());
            QCOMPARE(w->wave()->cursorCount(), 1);
            w->restartSimulation(); // the same design: as before, no cursors
            QVERIFY(w->waitUntilIdle());
            QCOMPARE(w->wave()->rowCount(), 1);
            QCOMPARE(w->wave()->cursorCount(), 0);
            w->sendCommand("wave cursor add -time 30ns; wave zoom range 10ns 50ns");
            QVERIFY(w->waitUntilIdle());
            // Another design has a window of its own.
            QVERIFY(w->startSimulation({"work.other"}));
            QVERIFY(w->waitUntilIdle());
            QVERIFY(w->close());
        }
        const double ns = 1e6; // the stream counts femtoseconds
        {
            auto w = window();
            QVERIFY(w->startSimulation({"work.t"}));
            QVERIFY(w->waitUntilIdle());
            QCOMPARE(w->wave()->rowCount(), 1);
            QCOMPARE(QString::fromStdString(w->wave()->rowName(0)), QString("t.clk"));
            QCOMPARE(w->wave()->cursorCount(), 1);
            QCOMPARE(*w->wave()->cursorTime(0), 30 * ns);
            QVERIFY(std::abs(w->wave()->view().endTime() - 50 * ns) < ns);
            QVERIFY(w->close());
        }
        {
            // The rows of the startup script win; nothing is doubled.
            auto w = window();
            QVERIFY(w->startSimulation({"-do", "add wave /rst; add wave /clk; run 10 ns", "work.t"}));
            QVERIFY(w->waitUntilIdle());
            QCOMPARE(w->wave()->rowCount(), 2);
            QCOMPARE(w->wave()->cursorCount(), 1);
            QVERIFY(w->close());
        }
        {
            // A design that does not start leaves what is stored alone.
            auto w = window();
            w->startSimulation({"-gNOSUCH=1", "work.t"});
            w->waitUntilIdle(5000);
            QVERIFY(w->close());
        }
        auto w = window();
        QVERIFY(w->startSimulation({"work.t"}));
        QVERIFY(w->waitUntilIdle());
        QCOMPARE(w->wave()->rowCount(), 2);
    }
};

QTEST_MAIN(TestWaveRestore)
#include "test_wave_restore.moc"
