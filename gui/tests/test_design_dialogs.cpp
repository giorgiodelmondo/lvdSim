// SPDX-License-Identifier: GPL-3.0-or-later
// The Start Simulation and Compile dialogs: what they show, the commands they stand for, the keyboard and
// small sizes; then the whole way from source files to a running simulation with the real nvc, in a folder
// with spaces and accented letters.
#include "app/compile_dialog.hpp"
#include "app/compile_job.hpp"
#include "app/design_flow.hpp"
#include "app/dialog_parts.hpp"
#include "app/generics_table.hpp"
#include "app/library_dialog.hpp"
#include "app/library_pane.hpp"
#include "app/line_breakpoints.hpp"
#include "app/problems_pane.hpp"
#include "app/project_session.hpp"
#include "app/sim_window.hpp"
#include "app/source_pane.hpp"
#include "app/start_sim_dialog.hpp"
#include "app/transcript_widget.hpp"
#include "dialog_checks.hpp"
#include "nvc_test_design.hpp"
#include "sim/tool_text.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QGroupBox>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QScrollArea>
#include <QTabBar>
#include <QTabWidget>
#include <QTreeWidget>
#include <QtTest>

using namespace lvd::gui;
using lvd::gui::testing::doubleMnemonics;
using lvd::gui::testing::findNvc;
using lvd::gui::testing::Nvc;
using lvd::gui::testing::tabReachesEverything;

namespace {

const char* kPackage = "package util_pkg is\n"
                       "  type mode_t is (idle, fast, slow);\n"
                       "end package;\n";
const char* kBench =
    "library ieee; use ieee.std_logic_1164.all;\n"
    "library util; use util.util_pkg.all;\n"
    "entity tb is\n"
    "  generic (WIDTH : positive := 8; OFFSET : integer := 0; TITLE : string := \"none\";\n"
    "           PERIOD : time := 10 ns; MODE : mode_t := idle; LEVEL : std_logic := '1';\n"
    "           INIT : std_logic_vector(7 downto 0) := x\"00\"; GAIN : real := 1.0; ON_OFF : boolean := "
    "false);\n"
    "end;\n"
    "architecture sim of tb is\n"
    "  signal clk : std_logic := '0';\n"
    "begin\n"
    "  clk <= not clk after PERIOD / 2 when now < 10 * PERIOD;\n"
    "  process begin\n"
    "    report \"[\" & TITLE & \"|\" & integer'image(WIDTH) & \"|\" & integer'image(OFFSET) & \"|\"\n"
    "      & time'image(PERIOD) & \"|\" & mode_t'image(MODE) & \"|\" & std_logic'image(LEVEL) & \"|\"\n"
    "      & to_string(INIT) & \"|\" & to_string(GAIN, 2) & \"|\" & boolean'image(ON_OFF) & \"]\";\n"
    "    wait;\n"
    "  end process;\n"
    "end;\n";
const char* kConfig = "configuration tb_cfg of tb is for sim end for; end;\n";
const char* kSecond = "entity other is end; architecture a of other is begin end;\n";

void put(const QString& file, const char* text) {
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile f(file);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}

/// The current directory is `<temporary>/prova è` with the sources of the test design in src/.
struct Folder {
    QTemporaryDir dir;
    Nvc nvc = findNvc();
    QString before = QDir::currentPath();
    Folder() {
        QDir().mkpath(dir.path() + QStringLiteral("/prova \u00e8"));
        QDir::setCurrent(dir.path() + QStringLiteral("/prova \u00e8"));
        put("src/util_pkg.vhd", kPackage);
        put(QStringLiteral("src/b\u00e0nc tb.vhd"), kBench);
        put("src/cfg.vhd", kConfig);
        put("src/other.vhd", kSecond);
    }
    ~Folder() { QDir::setCurrent(before); }
    lvd::tools::Environment environment() const {
        lvd::tools::Environment e = lvd::tools::discoverEnvironment();
        e.nvc = nvc.exe.toStdString();
        e.nvcDllDir = nvc.dllDir.toStdString();
        e.ctx.nvcGlobalArgs = {"-L", nvc.libDir.toStdString()};
        return e;
    }
};

#define NEED_NVC(f)                                                                                          \
    if (!(f).nvc.found)                                                                                      \
    QSKIP("nvc not found (set LVDSIM_NVC)")

StartSimDialog::Services someLibraries() {
    StartSimDialog::Services s;
    lvd::tools::LibraryInfo work, util;
    work.name = "work";
    for (const char* n : {"alu", "tb", "tb_cfg"}) {
        work.units.push_back({});
        work.units.back().name = n;
    }
    util.name = "util";
    util.units.push_back({});
    util.units.back().name = "util_pkg";
    s.libraries = {work, util};
    return s;
}

QTreeWidgetItem* unitItem(StartSimDialog& d, const QString& name) {
    const auto l = d.unitList()->findItems(name, Qt::MatchExactly);
    return l.isEmpty() ? nullptr : l.front();
}

} // namespace

class TestDesignDialogs : public QObject {
    Q_OBJECT
private slots:
    void toolTextInTwoEncodings() {
        QCOMPARE(decodeToolText("a \xc3\xa8\r\nb\n"), QStringLiteral("a \u00e8\nb\n"));
#ifdef Q_OS_WIN
        const QByteArray local = QStringLiteral("> src/\u00e8.vhd:3\n").toLocal8Bit();
        QCOMPARE(decodeToolText(local + "ok \xc3\xa8\n"), QStringLiteral("> src/\u00e8.vhd:3\nok \u00e8\n"));
#endif
    }

    void unitsAndTheCommand() {
        StartSimDialog d(someLibraries());
        QCOMPARE(d.libraryCombo()->currentText(), QString("work"));
        QVERIFY(!d.startButton()->isEnabled());
        QVERIFY(d.problem().contains("design unit"));
        unitItem(d, "tb")->setCheckState(0, Qt::Checked);
        QCOMPARE(d.words(), QStringList({"-L", "util", "work.tb"}));
        QVERIFY(d.startButton()->isEnabled());
        // a second top level, in the order they were chosen
        unitItem(d, "alu")->setCheckState(0, Qt::Checked);
        QCOMPARE(d.topsEdit()->text(), QString("tb alu"));
        QCOMPARE(d.command()->toPlainText(), QString("vsim -L util work.tb work.alu"));
        unitItem(d, "tb")->setCheckState(0, Qt::Unchecked);
        QCOMPARE(d.topsEdit()->text(), QString("alu"));
        // typed names tick the units, an unknown one is refused
        d.topsEdit()->clear();
        QTest::keyClicks(d.topsEdit(), "tb_cfg nope");
        QCOMPARE(unitItem(d, "tb_cfg")->checkState(0), Qt::Checked);
        QVERIFY(!d.startButton()->isEnabled());
        QVERIFY2(d.problem().contains("nope"), qPrintable(d.problem()));
        d.unitFilter()->setText("cfg");
        QVERIFY(unitItem(d, "tb")->isHidden() && !unitItem(d, "tb_cfg")->isHidden());
    }

    void wordsGoInAndComeOut() {
        StartSimDialog d(someLibraries());
        put(QDir::tempPath() + "/lvd_dlg.sdf", "x");
        const QString sdf = QDir::tempPath() + "/lvd_dlg.sdf";
        const QStringList w = {"-L",
                               "util",
                               "-coverage",
                               "-lvdcover",
                               "statement,branch",
                               "-lvdcoverfile",
                               "my cover.ncdb",
                               "-sdfmax",
                               "/tb/dut=" + sdf,
                               "+notimingchecks",
                               "-lvdarrays",
                               "-gTITLE=a \"b\" c",
                               "-g/tb/dut/N=-3",
                               "-do",
                               "add wave *; run 1 us",
                               "-lvdlive",
                               "x.lvw",
                               "+FAST",
                               "+TEXT=a b",
                               "work.tb"};
        d.setWords(w);
        QCOMPARE(d.words(), w);
        QCOMPARE(d.plusargs()->lines(), QStringList({"+FAST", "+TEXT=a b"}));
        QCOMPARE(d.problem(), QString());
        QFile::remove(sdf);
        QVERIFY(d.problem().contains("lvd_dlg.sdf"));
        d.setWords(
            {"-L", "util", "nolib.top"}); // a library that is gone: shown, and refused by the unit check
        QCOMPARE(d.words(), QStringList({"-L", "util", "nolib.top"}));
    }

    void aCommandMeansTheSameAfterTheDialog() {
        lvd::tools::Context ctx;
        ctx.dirExists = [](const std::string&) { return true; };
        ctx.readFile = [](const std::string&) { return std::nullopt; };
        ctx.compatTcl = "compat.tcl";
        ctx.guiWaveFile = "live.lvw";
        const auto meaning = [&](const QStringList& words) {
            lvd::tools::Plan p = lvd::tools::planVsim(toStdList(words), ctx);
            if (!p.ok())
                return QStringLiteral("refused");
            QStringList generics, rest; // full names and maps: their order has no meaning
            for (const std::string& a : p.calls.at(0).args)
                (a.rfind("--map=", 0) == 0 || a.rfind("-g", 0) == 0 || a.rfind("--generic", 0) == 0 ? generics
                                                                                                    : rest)
                    << QString::fromStdString(a);
            for (const auto& f : p.files)
                rest << QString::fromStdString(f.contents);
            generics.sort();
            return (rest + generics).join('|') +
                   QString::fromStdString("|" + p.startupDo + "|" + p.coverageFile);
        };
        const QVector<QStringList> commands = {
            {"tb"},
            {"-do", "a.do", "-do", "b.do", "tb"},
            {"-do", "set x {a b}; puts \"$x \\t\"\nrun 1 us", "work.tb"},
            {"work.tb", "other.cfg"},
            {"-lib", "util", "util_pkg", "work.tb(sim)"},
            {"-lib", "my.lib", "tb"},
            {"-L", "zz", "-L", "util", "-L=yy", "work.tb"},
            {"-coverage", "-lvdcover", "sb", "-lvdcover", "t", "-lvdcoverfile=x y.ncdb", "tb"},
            {"-coverage", "-lvdcover", "nonsense", "tb"},
            {"-lvdcover", "sb", "tb"},
            {"-sdfmin", "/tb/u=a b.sdf", "-sdfmax", "c=d=e.sdf", "-sdftyp", "x.sdf", "tb"},
            {"-gWIDTH=1", "-gwidth=2", "-g/tb/WIDTH=3", "-gu.WIDTH=4", "-GWIDTH=5", "tb"},
            {"-gWIDTH=1", "-g/tb/WIDTH=3", "tb"},
            {"-gWIDTH=16#1F#", "-gTITLE=16#1F#", "-gOFFSET=-3", "tb"},
            {"-gTITLE=\"a \"\"b\"\" \"", "-gPERIOD=3 ns", "-gMODE=fast", "-gLEVEL='0'", "tb"},
            {"-gTITLE=", "tb"},
            {"-gTITLE=\"16#1F#\"", "-gINIT=x\"5A\"", "-gGAIN=2.5", "-gON_OFF=true", "tb"},
            {"-t", "1ps", "-GNAME=\"x {y\"", "+notimingchecks", "-lvdarrays", "-sv_seed", "3", "-gui", "tb"},
            {"-pli", "C:\\a b\\x.dll", "-title", "", "tb", "-voptargs=+acc", "tb_cfg"},
        };
        for (const bool declared : {false, true})
            for (const QStringList& w : commands) {
                StartSimDialog d(someLibraries());
                if (declared)
                    d.generics()->setDeclared(lvd::tools::scan::vhdlGenerics(kBench, "tb"));
                d.setWords(w);
                const QString text = w.join('|') + "  ->  " + d.words().join('|');
                QVERIFY2(meaning(d.words()) == meaning(w),
                         qPrintable(text + "\n" + meaning(w) + "\n" + meaning(d.words())));
                const QStringList once = d.words();
                d.setLibraries({}, {}); // the dialog fills itself again
                QCOMPARE(meaning(d.words()), meaning(once));
                d.setWords(once);
                QCOMPARE(d.words(), once);
            }

        // every -do is in the command, and every top keeps its library
        StartSimDialog d(someLibraries());
        d.setWords({"-do", "a.do", "-do", "b.do", "work.tb", "util.util_pkg"});
        QCOMPARE(d.words(), QStringList({"-do", "a.do", "-do", "b.do", "work.tb", "util.util_pkg"}));
        QCOMPARE(d.startupEdit()->text(), QStringLiteral("a.do"));
        QCOMPARE(d.extraEdit()->text(), QStringLiteral("-do b.do"));
        QCOMPARE(d.topsEdit()->text(), QStringLiteral("tb util.util_pkg"));
        QCOMPARE(d.problem(), QString()); // no vsim to ask here
        d.setWords({"work.tb", "util.nothing"});
        QVERIFY2(d.problem().contains("util has no design unit nothing"), qPrintable(d.problem()));
    }

    void valuesOfGenericsAreChecked() {
        StartSimDialog d(someLibraries());
        d.chooseUnit("work.tb");
        d.generics()->setDeclared(lvd::tools::scan::vhdlGenerics(kBench, "tb"));
        QVERIFY(d.generics()->setValue("WIDTH", "0"));
        QVERIFY2(d.problem().startsWith("WIDTH"), qPrintable(d.problem()));
        QVERIFY(!d.startButton()->isEnabled());
        d.generics()->setValue("WIDTH", "16");
        d.generics()->setValue("OFFSET", "-5");
        d.generics()->setValue("TITLE", "two words");
        d.generics()->setValue("PERIOD", "-3 ns");
        QCOMPARE(d.problem(), QString());
        QCOMPARE(d.words(), QStringList({"-L", "util", "-gWIDTH=16", "-gOFFSET=-5", "-gTITLE=\"two words\"",
                                         "-gPERIOD=-3 ns", "work.tb"}));
        d.generics()->setValue("PERIOD", "3 lightyears");
        QVERIFY(d.problem().startsWith("PERIOD"));
    }

    void compileChoicesAndCommands() {
        Folder f;
        CompileDialog d;
        QVERIFY(!d.compileButton()->isEnabled());
        d.setLibraries({"util", "work"});
        d.addFiles({QDir::current().absoluteFilePath("src/cfg.vhd"), "src/util_pkg.vhd", "src/cfg.vhd",
                    QStringLiteral("src/b\u00e0nc tb.vhd")});
        QCOMPARE(d.fileList()->count(), 3); // the same file once, shown relative
        QCOMPARE(d.fileList()->item(0)->text(), QString("src/cfg.vhd"));
        d.findChild<QPushButton*>("sortFiles")->click();
        QCOMPARE(d.choices().files.front(), std::string("src/util_pkg.vhd"));
        QCOMPARE(d.choices().files.back(), std::string("src/cfg.vhd"));
        d.standard()->setCurrentIndex(3);
        QCOMPARE(d.command()->toPlainText(),
                 QStringLiteral("vcom -work work -L util -2019 src/util_pkg.vhd {src/b\u00e0nc tb.vhd} "
                                "src/cfg.vhd"));
        // keyboard: Delete removes the current file, the buttons move it
        d.show();
        QVERIFY(QTest::qWaitForWindowActive(&d));
        d.fileList()->setFocus();
        d.fileList()->setCurrentRow(1);
        d.findChild<QPushButton*>("moveUp")->click();
        QCOMPARE(d.fileList()->currentRow(), 0);
        QTest::keyClick(d.fileList(), Qt::Key_Delete);
        QCOMPARE(d.fileList()->count(), 2);
        put("src/m.sv", "module m; endmodule\n");
        d.addFiles({"src/m.sv"});
        d.defines()->setLines({"DEPTH=4", "NAME=\"a b\""});
        d.includeFolders()->setLines({"inc dir"});
        QVERIFY2(d.command()->toPlainText().endsWith(
                     "vlog -work work -L util -sv +define+DEPTH=4 {+define+NAME=\"a b\"} {+incdir+inc dir} "
                     "src/m.sv"),
                 qPrintable(d.command()->toPlainText()));
        d.addFiles({"src/missing.vhd"});
        QVERIFY(!d.compileButton()->isEnabled());
        QVERIFY(d.status()->text().contains("missing.vhd"));
    }

    void keyboardAndSmallScreens() {
        StartSimDialog s(someLibraries());
        s.setWords({"work.tb"});
        s.generics()->setDeclared(lvd::tools::scan::vhdlGenerics(kBench, "tb"));
        CompileDialog c;
        c.setLibraries({"util", "work"});
        c.addFiles({"a.vhd", "b.vhd"});
        for (QDialog* d : {static_cast<QDialog*>(&s), static_cast<QDialog*>(&c)}) {
            auto* pages = d->findChild<QTabWidget*>();
            d->show();
            d->resize(480, 360); // a small screen, or a large font
            QVERIFY2(d->width() <= 640 && d->height() <= 420,
                     qPrintable(QString("%1x%2").arg(d->width()).arg(d->height())));
            QVERIFY(QTest::qWaitForWindowActive(d));
            for (int i = 0; i < pages->count(); ++i) {
                pages->setCurrentIndex(i);
                pages->tabBar()->setFocus();
                QVERIFY2(doubleMnemonics(*d, pages).isEmpty(),
                         qPrintable(doubleMnemonics(*d, pages).join("; ")));
                QString why;
                QVERIFY2(tabReachesEverything(*d, &why), qPrintable(pages->tabText(i) + ": " + why));
            }
        }
    }

    void libraryDialogChecks() {
        Folder f;
        LibraryDialog n(LibraryDialog::Kind::New);
        QVERIFY(!n.okButton()->isEnabled());
        n.nameEdit()->setText("my lib");
        QVERIFY(n.problem().contains("letters"));
        n.nameEdit()->setText("src");
        QVERIFY(n.problem().contains("not empty"));
        n.nameEdit()->setText("lib1");
        QVERIFY(n.okButton()->isEnabled());
        LibraryDialog m(LibraryDialog::Kind::Map);
        m.nameEdit()->setText("v");
        m.folderEdit()->setText("src");
        QVERIFY(m.problem().contains("no library"));
        put("other place/_NVC_LIB", "lvdsim\n");
        m.folderEdit()->setText("other place");
        QVERIFY(m.okButton()->isEnabled());
    }

    void fromSourcesToASimulation() {
        Folder f;
        NEED_NVC(f);
        SimWindow w(f.environment(), QDir::current().absoluteFilePath("s.ini"));
        w.setDialogsEnabled(false);
        w.show();
        QVERIFY(QTest::qWaitForWindowActive(&w));
        const QString bench = QStringLiteral("src/b\u00e0nc tb.vhd");

        // the package into a library that does not exist yet, then the rest into work
        CompileDialog* c = w.flow()->showCompile({"src/util_pkg.vhd"});
        c->libraryCombo()->setEditText("util");
        QVERIFY(QTest::qWaitForWindowActive(c));
        c->fileList()->setFocus();
        QTest::keyClick(c->fileList(), Qt::Key_Return); // the default button
        QVERIFY(w.flow()->job()->wait());
        QVERIFY2(w.flow()->job()->succeeded(), qPrintable(w.transcript()->text()));
        QVERIFY(w.transcript()->text().contains("% vlib util"));
        QVERIFY(w.transcript()->text().contains("% vcom -work util"));
        c->setChoices({});
        c->libraryCombo()->setEditText("work");
        c->addFiles({bench, "src/cfg.vhd", "src/other.vhd"});
        c->compileButton()->click();
        QVERIFY(w.flow()->job()->wait());
        QVERIFY2(w.flow()->job()->succeeded(), qPrintable(w.transcript()->text()));
        QVERIFY(c->status()->text().startsWith("Compiled"));
        QCOMPARE(w.flow()->compiledSets().size(), std::size_t(2));

        // on with Simulate...
        c->simulateButton()->click();
        QTRY_VERIFY(!w.findChildren<StartSimDialog*>().isEmpty());
        StartSimDialog* s = w.findChildren<StartSimDialog*>().front();
        QCOMPARE(s->libraryCombo()->currentText(), QString("work"));
        unitItem(*s, "tb")->setCheckState(0, Qt::Checked);
        QVERIFY(s->settle());
        QCOMPARE(unitItem(*s, "tb_cfg")->text(1), QString("Configuration"));
        QCOMPARE(s->generics()->rowCount(), 9);
        const std::pair<const char*, const char*> values[] = {{"TITLE", "say \"hi there\", ok"},
                                                              {"WIDTH", "16"},
                                                              {"OFFSET", "-12"},
                                                              {"PERIOD", "4 ns"},
                                                              {"MODE", "slow"},
                                                              {"LEVEL", "0"},
                                                              {"INIT", "x\"A5\""},
                                                              {"GAIN", "-2.5"},
                                                              {"ON_OFF", "true"}};
        for (const auto& [n, v] : values)
            QVERIFY(s->generics()->setValue(n, v));
        s->startupEdit()->setText("add wave /clk; run 5 ns");
        QCOMPARE(s->problem(), QString());
        QSignalSpy started(&w, &SimWindow::simulationStarted);
        s->startButton()->click();
        QTRY_COMPARE(started.count(), 1);
        QVERIFY(w.waitUntilIdle());
        const QString text = w.transcript()->text();
        QVERIFY2(text.contains("[say \"hi there\", ok|16|-12|4000000 fs|slow|'0'|10100101|-2.50|true]") ||
                     text.contains("[say \"hi there\", ok|16|-12|4 ns|slow|'0'|10100101|-2.50|true]"),
                 qPrintable(text));

        // the choices are kept for the unit and offered again, also to Simulate now
        s = w.flow()->showStart("work.tb");
        QVERIFY(s->settle());
        QCOMPARE(s->generics()->value("OFFSET"), QString("-12"));
        QCOMPARE(s->startupEdit()->text(), QString("add wave /clk; run 5 ns"));
        QTest::keyClick(s, Qt::Key_Escape);
        w.transcript()->clear();
        QVERIFY(w.flow()->simulateNow("work.tb"));
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(w.transcript()->text().contains("|16|-12|"), qPrintable(w.transcript()->text()));
        // another unit has its own; a configuration shows and takes the generics of its entity
        s = w.flow()->showStart("work.tb_cfg");
        QVERIFY(s->settle());
        QCOMPARE(s->generics()->rowCount(), 9);
        QCOMPARE(s->generics()->value("OFFSET"), QString());
        s->generics()->setValue("OFFSET", "7");
        s->topsEdit()->setText("tb_cfg other"); // two tops
        s->startupEdit()->setText("run 5 ns");
        w.transcript()->clear();
        s->startButton()->click();
        QTRY_COMPARE(started.count(), 3);
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(w.transcript()->text().contains("[none|8|7|"), qPrintable(w.transcript()->text()));

        // a script and a breakpoint in files with such names
        put(QStringLiteral("avvio \u00e8.do"), "add wave /clk\nputs \"script ran\"\n");
        w.transcript()->clear();
        QVERIFY(w.flow()->start({"-L", "util", "-do", QStringLiteral("avvio \u00e8.do"), "work.tb"}));
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(w.transcript()->text().contains("script ran"), qPrintable(w.transcript()->text()));
        // (nvc does not find an accented file name by its name on Windows: spaces only)
        put("src/two words.vhd",
            "entity two is end;\narchitecture a of two is begin\n  process begin\n"
            "    wait for 1 ns;\n    report \"here\";\n    wait;\n  end process;\nend;\n");
        lvd::tools::CompileChoices two;
        two.files = {"src/two words.vhd"};
        QVERIFY(w.flow()->compile(two) && w.flow()->job()->wait() && w.flow()->job()->succeeded());
        QVERIFY(w.flow()->start({"work.two"}));
        QVERIFY(w.waitUntilIdle());
        w.addLineBreakpoint("two words.vhd", 5);
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(w.lineBreakpoints().size() == 1, qPrintable(w.transcript()->text()));
        QVERIFY(sameSourceFile(w.lineBreakpoints().items().front().file, "src/two words.vhd"));
        // shown as a script would write it, without the option the program adds for itself
        QVERIFY2(w.transcript()->text().contains("breakpoint add {two words.vhd:5}"),
                 qPrintable(w.transcript()->text()));
        w.sendCommand("run 5 ns");
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(w.stoppedAtSource(), qPrintable(w.transcript()->text()));
    }

    void errorsAreShownAndClickable() {
        Folder f;
        NEED_NVC(f);
        SimWindow w(f.environment(), QDir::current().absoluteFilePath("s.ini"));
        w.setDialogsEnabled(false);
        const QString bad = QStringLiteral("src/errore \u00f9.vhd");
        put(bad, "entity e is end;\narchitecture a of e is\nbegin\n  x <= '1';\nend;\n");
        CompileDialog* c = w.flow()->showCompile({"src/other.vhd", bad, "src/util_pkg.vhd"});
        c->compileButton()->click();
        QVERIFY(w.flow()->job()->wait());
        QVERIFY(!w.flow()->job()->succeeded());
        QVERIFY2(c->status()->text().contains("1 error"), qPrintable(c->status()->text()));
        QCOMPARE(w.problems()->count(), 1);
        w.problems()->activateRow(0);
        QVERIFY2(sameSourceFile(w.source()->filePath(), bad), qPrintable(w.source()->filePath()));
        // repaired and compiled again, from the menu entry's function
        put(bad, "entity e is end;\narchitecture a of e is\nbegin\nend;\n");
        QVERIFY(w.flow()->compileAgain());
        QVERIFY(w.flow()->job()->wait());
        QVERIFY(w.flow()->job()->succeeded());
        QCOMPARE(w.problems()->count(), 0);
    }

    void workOnLibraries() {
        Folder f;
        NEED_NVC(f);
        SimWindow w(f.environment(), QDir::current().absoluteFilePath("s.ini"));
        w.setDialogsEnabled(false);
        const auto ini = [] {
            return QString::fromStdString(lvd::tools::readTextFile("lvdsim.ini").value_or(""));
        };
        const auto item = [&](const QString& name) -> QTreeWidgetItem* {
            const auto l = w.library()->tree()->findItems(name, Qt::MatchExactly);
            return l.isEmpty() ? nullptr : l.front();
        };
        QVERIFY(w.flow()->createLibrary("aux", QStringLiteral("libs/\u00e0ux lib")));
        QVERIFY(ini().contains("aux"));
        QVERIFY(item("aux") != nullptr);
        lvd::tools::CompileChoices c;
        c.library = "aux";
        c.files = {"src/other.vhd"};
        QVERIFY(w.flow()->compile(c) && w.flow()->job()->wait() && w.flow()->job()->succeeded());
        QCOMPARE(item("aux")->childCount(), 1);

        std::unique_ptr<QMenu> menu(w.library()->createContextMenu(item("aux")->child(0)));
        QVERIFY(!menu->findChild<QAction*>("deleteUnit")->isEnabled());
        QVERIFY(!menu->findChild<QAction*>("deleteUnit")->toolTip().isEmpty());
        QVERIFY(menu->findChild<QAction*>("simulateWith")->isEnabled());
        // the source changed: compile the unit again from the pane
        put("src/other.vhd", "entity other is end; architecture b2 of other is begin end;\n");
        menu->findChild<QAction*>("recompileUnit")->trigger();
        QVERIFY(w.flow()->finder().waitForIdle() && w.flow()->job()->wait());
        QVERIFY2(w.transcript()->text().contains("% vcom -work aux"), qPrintable(w.transcript()->text()));
        QVERIFY(w.flow()->job()->succeeded());

        // in use: not deleted
        QVERIFY(w.flow()->simulateNow("aux.other"));
        QVERIFY(w.waitUntilIdle());
        int asked = 0;
        bool answer = false;
        w.flow()->setQuestion([&](const QString&) {
            ++asked;
            return answer;
        });
        QVERIFY(!w.flow()->deleteLibrary("aux"));
        QCOMPARE(asked, 0);
        w.stopSimulation();
        QTRY_VERIFY(!w.simulationRunning());
        QVERIFY(!w.flow()->deleteLibrary("aux")); // the answer is no
        QCOMPARE(asked, 1);
        QVERIFY(QFileInfo::exists(QStringLiteral("libs/\u00e0ux lib/_NVC_LIB")));
        QVERIFY(w.flow()->unmapLibrary("aux"));
        QVERIFY(item("aux") == nullptr);
        QVERIFY(w.flow()->mapLibrary("aux2", QStringLiteral("libs/\u00e0ux lib")));
        QCOMPARE(item("aux2")->childCount(), 1);
        answer = true;
        QVERIFY(w.flow()->deleteLibrary("aux2"));
        QVERIFY(!QFileInfo::exists(QStringLiteral("libs/\u00e0ux lib")));
        QVERIFY(!ini().contains("aux2"));
        // a library with something else in it is refused
        QVERIFY(w.flow()->createLibrary("mine"));
        put("mine/notes.txt", "keep");
        QVERIFY(!w.flow()->deleteLibrary("mine"));
        QVERIFY(QFileInfo::exists("mine/notes.txt"));
    }

    void librariesAreNotDeletedWhileSomethingUsesThem() {
        Folder f;
        NEED_NVC(f);
        QByteArray files;
        for (int i = 0; i < 12; ++i) {
            const QString name = QStringLiteral("p%1.vhd").arg(i);
            put(name, qPrintable(QStringLiteral("package p%1 is end package;\n").arg(i)));
            files += "file = " + name.toUtf8() + "\n";
        }
        put("loop.vhd", "entity tb is end; architecture a of tb is begin process begin loop\n"
                        "  wait for 1 ns; end loop; end process; end;\n");
        put("demo.lvdproj",
            "[project]\ntimeout = 60\n[library work]\n" + files + "file = loop.vhd\n[test t]\ntop = tb\n");
        SimWindow w(f.environment(), QDir::current().absoluteFilePath("s.ini"));
        w.setDialogsEnabled(false);
        QVERIFY(w.openProject("demo.lvdproj"));
        ProjectSession* s = w.project();
        int asked = 0;
        std::function<void()> meanwhile;
        w.flow()->setQuestion([&](const QString&) {
            ++asked;
            if (meanwhile)
                meanwhile();
            return true;
        });
        const auto units = [&] {
            return QDir(s->dir() + "/lvdsim_libs/work").entryList({"WORK.*"}, QDir::Files).size();
        };
        const auto refused = [&](const char* why) {
            const qsizetype before = units();
            return w.flow()->libraryActionBlocker("deleteLibrary", "work", {}).contains(why) &&
                   w.flow()->libraryActionBlocker("recompileUnit", "work", "tb").contains(why) &&
                   !w.flow()->deleteLibrary("work") && units() >= before;
        };
        using lvd::tools::build::Mode;
        QVERIFY(s->compile(Mode::All));
        QVERIFY(refused("compilation"));
        QVERIFY(s->waitForCompile());
        const qsizetype all = units();
        QVERIFY(all > 12);

        QVERIFY(s->runRegression());
        QVERIFY(refused("regression"));
        s->cancelRegression();
        QVERIFY(s->waitForRegression());

        lvd::tools::CompileChoices c;
        c.library = "other";
        c.files = {"p1.vhd"};
        QVERIFY(w.flow()->compile(c));
        QVERIFY(refused("compilation"));
        QVERIFY(w.flow()->job()->wait());
        QCOMPARE(asked, 0);

        // an analysis that starts while the question is open
        meanwhile = [&] { s->compile(Mode::All); };
        QVERIFY(!w.flow()->deleteLibrary("work"));
        QCOMPARE(asked, 1);
        QVERIFY(s->waitForCompile());
        QCOMPARE(units(), all);
        QCOMPARE(s->lastCompileFailures(), 0);
        meanwhile = nullptr;
        QVERIFY2(w.flow()->deleteLibrary("work"), qPrintable(w.transcript()->text()));
        QCOMPARE(units(), 0);
    }

    void aCompilationKeepsItsFolder() {
        Folder f;
        NEED_NVC(f);
        const QString first = QDir::currentPath();
        QByteArray slow;
        for (int i = 0; i < 1500; ++i) {
            const QByteArray e = "e" + QByteArray::number(i);
            slow += "entity " + e + " is end; architecture a of " + e + " is begin end;\n";
        }
        put("a.vhd", slow);
        put("b.v", "module from_first; endmodule\n");
        put("c.vhd", "entity c is end;\nnonsense\n");
        put("second/b.v", "module from_second; endmodule\n");
        put("second/p.lvdproj", "[project]\nname = e\n");
        SimWindow w(f.environment(), QDir::current().absoluteFilePath("s.ini"));
        w.setDialogsEnabled(false);
        QVERIFY(w.flow()->createLibrary("mine"));
        QVERIFY(QDir().mkpath("second/mine"));
        lvd::tools::CompileChoices c;
        c.library = "mine";
        c.files = {"a.vhd", "b.v", "c.vhd"};
        QVERIFY(w.flow()->compile(c));
        QVERIFY(w.openProject("second/p.lvdproj"));
        QVERIFY(QDir::currentPath() != first);
        QVERIFY(w.flow()->job()->wait());
        QVERIFY(!w.flow()->job()->succeeded()); // c.vhd
        QVERIFY2(QFileInfo::exists(first + "/mine/MINE.FROM_FIRST"), qPrintable(w.transcript()->text()));
        QVERIFY(QDir(first + "/second/mine").isEmpty());
        QVERIFY(!w.flow()->job()->problems().isEmpty());
        QCOMPARE(w.flow()->job()->problems().front().file, first + "/c.vhd");
    }

    void librariesOfTheSameNameAndNamesWithDots() {
        Folder f;
        NEED_NVC(f);
        put("elsewhere/_NVC_LIB", "lvdsim\n");
        put("lvdsim.ini", "[Library]\nwork = elsewhere\n");
        put("demo.lvdproj", "[project]\nname = d\n[library work]\nfile = src/other.vhd\n");
        SimWindow w(f.environment(), QDir::current().absoluteFilePath("s.ini"));
        w.setDialogsEnabled(false);
        QVERIFY(w.openProject("demo.lvdproj"));
        QVERIFY(w.project()->compile(lvd::tools::build::Mode::All) && w.project()->waitForCompile());
        w.flow()->setQuestion([](const QString&) { return true; });
        QVERIFY(w.flow()->deleteLibrary("work"));
        QVERIFY(!QFileInfo::exists("lvdsim_libs/work"));
        QVERIFY(QFileInfo::exists("elsewhere/_NVC_LIB")); // the mapping was about another folder
        QVERIFY(lvd::tools::readTextFile("lvdsim.ini").value_or("").find("work = elsewhere") !=
                std::string::npos);

        LibraryPane pane;
        lvd::tools::LibraryInfo l;
        l.name = "my.lib";
        l.units.push_back({});
        l.units.back().name = "tb";
        l.units.back().architectures = {"rtl"};
        pane.setLibraries({l});
        QSignalSpy spy(&pane, &LibraryPane::actionRequested);
        QTreeWidgetItem* lib = pane.tree()->topLevelItem(0);
        for (QTreeWidgetItem* it : {lib, lib->child(0), lib->child(0)->child(0)}) {
            std::unique_ptr<QMenu> menu(pane.createContextMenu(it));
            menu->findChild<QAction*>("deleteLibrary")->trigger();
            QCOMPARE(spy.last().at(1).toString(), QStringLiteral("my.lib"));
            QCOMPARE(spy.takeLast().at(2).toString(), it == lib ? QString() : QStringLiteral("tb"));
        }
    }

    void verilogTopLevel() {
        Folder f;
        NEED_NVC(f);
        put("src/inc dir/size.svh", "`define SIZE 12\n");
        put("src/m.sv", "`include \"size.svh\"\nmodule m #(parameter W = 4) ();\n"
                        "  initial $display(\"W=%0d S=%0d D=%0d\", W, `SIZE, `DEPTH);\nendmodule\n");
        SimWindow w(f.environment(), QDir::current().absoluteFilePath("s.ini"));
        w.setDialogsEnabled(false);
        CompileDialog* c = w.flow()->showCompile({"src/m.sv"});
        c->includeFolders()->setLines({"src/inc dir"});
        c->defines()->setLines({"DEPTH=9"});
        c->compileButton()->click();
        QVERIFY(w.flow()->job()->wait());
        QVERIFY2(w.flow()->job()->succeeded(), qPrintable(w.transcript()->text()));
        StartSimDialog* s = w.flow()->showStart("work.m");
        QVERIFY(s->settle());
        QCOMPARE(s->generics()->rowCount(), 1);
        QVERIFY(s->findChild<QLabel*>("genericsNote")->text().contains("Verilog"));
        QVERIFY((s->generics()->item(0, GenericsTable::ValueColumn)->flags() & Qt::ItemIsEditable) == 0);
        s->startupEdit()->setText("run 1 ns");
        s->startButton()->click();
        QTRY_VERIFY(w.simulationRunning());
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(w.transcript()->text().contains("W=4 S=12 D=9"), qPrintable(w.transcript()->text()));
    }

    void plusArgumentsReachTheDesign() {
        Folder f;
        NEED_NVC(f);
        put("p.sv",
            "module p;\n  reg [8*20:1] s;\n  initial begin\n"
            "    if ($test$plusargs(\"FAST\")) $display(\"it is fast\");\n"
            "    if ($value$plusargs(\"TEXT=%s\", s)) $display(\"text [%0s]\", s);\n  end\nendmodule\n");
        SimWindow w(f.environment(), QDir::current().absoluteFilePath("s.ini"));
        w.setDialogsEnabled(false);
        CompileDialog* c = w.flow()->showCompile({"p.sv"});
        c->compileButton()->click();
        QVERIFY(w.flow()->job()->wait());
        if (!w.flow()->job()->succeeded())
            QSKIP("this nvc does not know $test$plusargs");
        StartSimDialog* s = w.flow()->showStart("work.p");
        QVERIFY(s->settle());
        s->plusargs()->setLines({"FAST", "+TEXT=a b"}); // the plus sign may be left out
        s->startupEdit()->setText("run 1 ns");
        s->startButton()->click();
        QTRY_VERIFY(w.simulationRunning());
        QVERIFY(w.waitUntilIdle());
        if (w.transcript()->text().contains("$test$plusargs not registered") ||
            w.transcript()->text().contains("excess positional argument '+"))
            QSKIP("this nvc has no plus arguments for the design");
        const auto times = [&w](const char* what) { return w.transcript()->text().count(what); };
        QVERIFY2(times("it is fast") == 1 && times("text [a b]") == 1, qPrintable(w.transcript()->text()));
        QVERIFY2(w.windowTitle().endsWith("work.p"), qPrintable(w.windowTitle()));
        QSignalSpy restarted(&w, &SimWindow::restarted);
        w.restartSimulation(); // in the same process
        QTRY_COMPARE_WITH_TIMEOUT(restarted.count(), 1, 20000);
        w.sendCommand("run 1 ns");
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(times("it is fast") == 2 && times("text [a b]") == 2, qPrintable(w.transcript()->text()));
        // after a compilation in a new one
        QSignalSpy started(&w, &SimWindow::simulationStarted);
        w.flow()->showCompile({"p.sv"})->compileButton()->click();
        QVERIFY(w.flow()->job()->wait());
        w.restartSimulation();
        QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 20000);
        w.sendCommand("run 1 ns");
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(times("it is fast") == 3 && times("text [a b]") == 3, qPrintable(w.transcript()->text()));
        // several -do: all of them, in order
        QVERIFY(w.startSimulation({"-do", "run 1 ns", "-do", "puts \"second $now\"", "work.p", "+FAST"}));
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(w.transcript()->text().contains("second 1000000"), qPrintable(w.transcript()->text()));
        // and they are in the dialog again
        QCOMPARE(w.flow()->showStart("work.p")->plusargs()->lines(), QStringList({"+FAST", "+TEXT=a b"}));
    }

    void aProjectUnitIsCompiledWithTheProject() {
        Folder f;
        NEED_NVC(f);
        put("p.lvdproj", "[project]\nname = p\n[library util]\nfile = src/util_pkg.vhd\n[library work]\n"
                         "file = \"src/b\u00e0nc tb.vhd\"\n");
        SimWindow w(f.environment(), QDir::current().absoluteFilePath("s.ini"));
        w.setDialogsEnabled(false);
        QVERIFY(w.openProject("p.lvdproj"));
        QVERIFY(w.project()->compile(lvd::tools::build::Mode::OutOfDate) && w.project()->waitForCompile());
        QCOMPARE(w.project()->lastCompileFailures(), 0);
        StartSimDialog* s = w.flow()->showStart("work.tb");
        QVERIFY(s->settle());
        QCOMPARE(s->generics()->rowCount(), 9);
        QCOMPARE(s->words(), QStringList({"work.tb"})); // the project's libraries need no -L
        s->close();
        QSignalSpy done(w.project(), &ProjectSession::compileFinished);
        QVERIFY(w.flow()->recompileUnit("work", "tb"));
        QVERIFY(w.project()->waitForCompile());
        QCOMPARE(done.count(), 1);
        QVERIFY(w.flow()->simulateNow("work.tb"));
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(!w.transcript()->text().contains("rror"), qPrintable(w.transcript()->text()));
    }
};

QTEST_MAIN(TestDesignDialogs)
#include "test_design_dialogs.moc"
