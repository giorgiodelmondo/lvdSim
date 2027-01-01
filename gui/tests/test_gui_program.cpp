// SPDX-License-Identifier: GPL-3.0-or-later
// The real program lvdsim-gui, started as a user or a script starts it, with --screenshot: the options do
// what they say, the picture is written and the exit code tells which step failed.
#include "nvc_test_design.hpp"

#include <QCoreApplication>
#include <QImage>
#include <QProcess>
#include <QtTest>

using namespace lvd::gui;

namespace {

const char* kDesign = R"(
entity sub is port (d : in bit; q : out bit); end;
architecture a of sub is
begin
  q <= not d;
end;
entity t is end;
architecture a of t is
  signal clk, q : bit := '0';
  signal cnt : integer := 0;
begin
  clk <= not clk after 5 ns;
  u : entity work.sub port map (clk, q);
  count : process (clk) begin
    if clk = '1' then
      cnt <= cnt + 1;
    end if;
  end process;
end;
)";

struct Run {
    int code = -1;
    QString transcript;
    QImage image;
};

/// Runs the program in the folder of the design until it ends.
Run runGui(const testing::AnalysedDesign& d, const QStringList& options, int timeoutMs = 60000) {
#ifdef Q_OS_WIN
    const QString program = QCoreApplication::applicationDirPath() + "/lvdsim-gui.exe";
#else
    const QString program = QCoreApplication::applicationDirPath() + "/lvdsim-gui";
#endif
    static int number = 0;
    const QString base = d.file(QStringLiteral("run%1").arg(++number));
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("QT_QPA_PLATFORM", "offscreen");
    env.insert("LVDSIM_NVC", d.nvc.exe);
    env.insert("LVDSIM_NVC_LIBDIR", d.nvc.libDir);
    env.insert("LVDSIM_NVC_DLLDIR", d.nvc.dllDir);
    p.setProcessEnvironment(env);
    p.setWorkingDirectory(d.dir.path());
    p.start(program, QStringList{"--settings", d.file("settings.ini"), "--size", "1600", "1000",
                                 "--screenshot", base + ".png", "--transcript", base + ".txt"} +
                         options);
    Run r;
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        p.waitForFinished();
        return r;
    }
    r.code = p.exitCode();
    if (QFile f(base + ".txt"); f.open(QIODevice::ReadOnly))
        r.transcript = QString::fromUtf8(f.readAll());
    r.image = QImage(base + ".png");
    return r;
}

QByteArray contents(const QString& file) {
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

} // namespace

#define PREPARE(d)                                                                                           \
    if (!(d).nvc.found)                                                                                      \
        QSKIP("nvc not found (set LVDSIM_NVC)");                                                             \
    QVERIFY((d).prepare(kDesign))

class TestGuiProgram : public QObject {
    Q_OBJECT
private slots:
    void aSimulationWithManyOptions() {
        testing::AnalysedDesign d;
        PREPARE(d);
        const Run r = runGui(d, {"--show-dock",
                                 "processes",
                                 "--hide-dock",
                                 "library",
                                 "--send",
                                 "add wave -r /*",
                                 "--send",
                                 "run 100 ns",
                                 "--cursor",
                                 "20000000",
                                 "--wave-op",
                                 "divider-above t.clk marks",
                                 "--wave-op",
                                 "group t.clk,t.cnt mine",
                                 "--wave-op",
                                 "undo",
                                 "--wave-op",
                                 "redo",
                                 "--wave-op",
                                 "expr both \"/t/clk and /t/q\"",
                                 "--wave-op",
                                 "zoom 2",
                                 "--wave-op",
                                 "scroll-time 0.5",
                                 "--wave-op",
                                 "follow off",
                                 "--save-format",
                                 "saved.do",
                                 "--export-wave",
                                 "wave.png",
                                 "--process",
                                 ":t:count",
                                 "--view-declaration",
                                 "t.cnt",
                                 "--complete",
                                 "exam",
                                 "--open-menu",
                                 "Wave",
                                 "--wave-context-menu",
                                 "marks",
                                 "--dock-height",
                                 "transcript",
                                 "200",
                                 "--dock-width",
                                 "objects",
                                 "300",
                                 "work.t"});
        QVERIFY2(r.code == 0, qPrintable(QString::number(r.code) + "\n" + r.transcript));
        QCOMPARE(r.image.size(), QSize(1600, 1000));
        QVERIFY2(r.transcript.contains("run 100 ns"), qPrintable(r.transcript));
        const QByteArray saved = contents(d.file("saved.do"));
        QVERIFY2(saved.contains("marks") && saved.contains("mine"), saved.constData());
        QVERIFY(!QImage(d.file("wave.png")).isNull());

        // The format that was saved gives the same rows again.
        const Run again = runGui(d, {"--send", "run 100 ns", "--load-format", "saved.do", "--save-format",
                                     "again.do", "--crop-dock", "transcript", "work.t"});
        QVERIFY2(again.code == 0, qPrintable(again.transcript));
        QVERIFY(again.image.height() < 1000);
        QCOMPARE(contents(d.file("again.do")), saved);
    }

    void breakpointsFramesAndCoverage() {
        testing::AnalysedDesign d;
        PREPARE(d);
        const Run r =
            runGui(d, {"--breakpoint", "t.vhd:16", "--send", "run 100 ns", "--frame", "0", "work.t"});
        QVERIFY2(r.code == 0, qPrintable(QString::number(r.code) + "\n" + r.transcript));
        QVERIFY2(r.transcript.contains("t.vhd"), qPrintable(r.transcript));

        const Run c = runGui(d, {"-coverage", "--send", "run 100 ns", "--coverage-refresh",
                                 "--coverage-uncovered", "--coverage-filter", "t", "work.t"});
        QVERIFY2(c.code == 0, qPrintable(QString::number(c.code) + "\n" + c.transcript));
        QCOMPARE(runGui(d, {"--coverage", "missing.covdb"}).code, 9);
    }

    void aProject() {
        testing::AnalysedDesign d;
        PREPARE(d);
        QFile f(d.file("build.do"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("vlib mylib\nvcom -2008 -work mylib t.vhd\nvsim -do \"run 50 ns; quit -f\" mylib.t\n");
        f.close();
        const Run r = runGui(d, {"--import-do", "build.do", "p.lvdproj", "--project-touch", "t.vhd",
                                 "--project-compile", "--project-select", "t.vhd", "--regress"});
        QVERIFY2(r.code == 0, qPrintable(QString::number(r.code) + "\n" + r.transcript));
        QVERIFY(contents(d.file("p.lvdproj")).contains("t.vhd"));
        QVERIFY2(r.transcript.contains("Imported build.do: 1 libraries, 1 files, 1 tests"),
                 qPrintable(r.transcript));
        QCOMPARE(runGui(d, {"--project", "p.lvdproj", "--project-compile"}).code, 0);
        QCOMPARE(runGui(d, {"--project", "none.lvdproj"}).code, 10);
        QCOMPARE(runGui(d, {"--import-do", "none.do", "x.lvdproj"}).code, 10);
    }

    void dialogs_data() {
        QTest::addColumn<QStringList>("options");
        QTest::addColumn<int>("code");
        QTest::newRow("about") << QStringList{"--show-dialog", "about"} << 0;
        QTest::newRow("compile") << QStringList{"--show-dialog", "compile", "--dialog-page", "1",
                                                "--dialog-size", "700x500"}
                                 << 0;
        QTest::newRow("simulate") << QStringList{"--show-dialog", "simulate:work.t"} << 0;
        QTest::newRow("new library") << QStringList{"--show-dialog", "new-library"} << 0;
        QTest::newRow("map library") << QStringList{"--show-dialog", "map-library"} << 0;
        QTest::newRow("compile libraries")
            << QStringList{"--show-dialog",    "compile-libs",   "--dialog-vendor", "altera",
                           "--dialog-install", "no/such/folder", "--dialog-out",    "out"}
            << 0;
        QTest::newRow("compile libraries of the other vendor")
            << QStringList{"--show-dialog", "compile-libs", "--dialog-vendor", "xilinx"} << 0;
        QTest::newRow("compile UVVM")
            << QStringList{"--show-dialog", "compile-libs", "--dialog-vendor", "uvvm"} << 0;
        QTest::newRow("a run that cannot start")
            << QStringList{"--show-dialog",    "compile-libs",   "--dialog-vendor", "xilinx",
                           "--dialog-install", "no/such/folder", "--dialog-out",    "out",
                           "--dialog-run"}
            << 4;
        QTest::newRow("unknown") << QStringList{"--show-dialog", "nothing"} << 13;
    }
    void dialogs() {
        QFETCH(QStringList, options);
        QFETCH(int, code);
        testing::AnalysedDesign d;
        PREPARE(d);
        const Run r = runGui(d, options);
        QCOMPARE(r.code, code);
        QCOMPARE(r.image.isNull(), code != 0);
        if (options.contains("700x500"))
            QCOMPARE(r.image.size(), QSize(700, 500));
    }

    void eachFailureHasItsExitCode() {
        testing::AnalysedDesign d;
        PREPARE(d);
        QCOMPARE(runGui(d, {"missing.vcd"}).code, 2);
        QCOMPARE(runGui(d, {"--breakpoint", "nonsense", "work.t"}).code, 8);
        QCOMPARE(runGui(d, {"--dataset", "missing.fst", "work.t"}).code, 7);
        QCOMPARE(runGui(d, {"--wave-op", "nonsense", "work.t"}).code, 6);
        QCOMPARE(runGui(d, {"--crop-dock", "nonsense", "work.t"}).code, 6);
        QCOMPARE(runGui(d, {"--wave-context-menu", "nonsense", "work.t"}).code, 6);
        QCOMPARE(runGui(d, {"--save-format", "no/such/folder/x.do", "work.t"}).code, 5);
        QCOMPARE(runGui(d, {"--export-wave", "no/such/folder/x.png", "work.t"}).code, 13);
    }

    void projectsThatDoNotWork() {
        testing::AnalysedDesign d;
        PREPARE(d);
        QFile f(d.file("bad.lvdproj"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[project]\nname = bad\nlibrary_root = t.vhd/libs\n[library work]\nfile = t.vhd\n"
                "[test one]\ntop = t\n");
        f.close();
        QCOMPARE(runGui(d, {"--project", "bad.lvdproj", "--project-compile"}).code, 11);
        QCOMPARE(runGui(d, {"--project", "bad.lvdproj", "--regress"}).code, 12);
    }

    void whatIsPaintedIntoThePicture() {
        testing::AnalysedDesign d;
        PREPARE(d);
        const QStringList common = {"--send", "add wave /t/clk /t/cnt", "--send", "run 50 ns"};
        const Run plain = runGui(d, common + QStringList{"work.t"});
        const Run find = runGui(d, common + QStringList{"--wave-op", "select t.cnt", "--wave-op",
                                                        "find next 3 equals", "work.t"});
        const Run popup = runGui(d, common + QStringList{"--complete", "wh", "work.t"});
        const Run process = runGui(d, common + QStringList{"--process", "count", "work.t"});
        for (const Run* r : {&plain, &find, &popup, &process})
            QVERIFY2(r->code == 0 && !r->image.isNull(), qPrintable(r->transcript));
        QVERIFY(find.image != plain.image);
        QVERIFY(popup.image != plain.image);
        // a name the panes do not have is looked up all the same
        const Run unknown = runGui(d, {"--view-declaration", "t.nobody", "work.t"});
        QCOMPARE(unknown.code, 0);
        QVERIFY2(unknown.transcript.contains("nobody"), qPrintable(unknown.transcript));
    }

    void withoutAPictureItIsTheProgramOfTheUser() {
        testing::AnalysedDesign d;
        PREPARE(d);
        QProcess p;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("QT_QPA_PLATFORM", "offscreen");
        env.insert("LVDSIM_NVC", d.nvc.exe);
        env.insert("LVDSIM_NVC_LIBDIR", d.nvc.libDir);
        env.insert("LVDSIM_NVC_DLLDIR", d.nvc.dllDir);
        p.setProcessEnvironment(env);
        p.setWorkingDirectory(d.dir.path());
        p.start(QCoreApplication::applicationDirPath() + "/lvdsim-gui",
                {"--settings", d.file("user.ini"), "-do",
                 "run 20 ns; set f [open done.txt w]; puts $f $now; close $f", "work.t"});
        QVERIFY(p.waitForStarted());
        // the script has run and the window stays open
        QTRY_VERIFY_WITH_TIMEOUT(!contents(d.file("done.txt")).isEmpty(), 40000);
        const bool stays = p.state() == QProcess::Running && !p.waitForFinished(300);
        p.kill();
        p.waitForFinished();
        QVERIFY(stays);
    }

    void aWaveformFileAndADataset() {
        testing::AnalysedDesign d;
        PREPARE(d);
        QFile f(d.file("a.vcd"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("$timescale 1 ns $end\n$scope module top $end\n$var wire 1 ! x $end\n$upscope $end\n"
                "$enddefinitions $end\n#0\n0!\n#10\n1!\n#20\n0!\n");
        f.close();
        QVERIFY(QFile::copy(d.file("t.vhd"), d.file("text.vcd")));
        QCOMPARE(runGui(d, {"text.vcd"}).code, 2);
        const Run r = runGui(d, {"--dataset", "ref=a.vcd", "a.vcd"});
        QVERIFY2(r.code == 0, qPrintable(QString::number(r.code) + "\n" + r.transcript));
        QVERIFY2(r.transcript.contains("Dataset ref"), qPrintable(r.transcript));
    }
};

QTEST_GUILESS_MAIN(TestGuiProgram)
#include "test_gui_program.moc"
