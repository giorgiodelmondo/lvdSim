// SPDX-License-Identifier: GPL-3.0-or-later
// The project session and its docks beyond the usual way: an analysis or a regression that is stopped,
// another project meanwhile, coverage merged over the runs, tests that cannot run, files that are missing or
// cannot be written, and the buttons of the Project and Regression docks in the window.
#include "app/project_dialogs.hpp"
#include "app/project_pane.hpp"
#include "app/project_session.hpp"
#include "app/regression_pane.hpp"
#include "app/sim_window.hpp"
#include "app/source_pane.hpp"
#include "app/transcript_widget.hpp"
#include "dialog_answers.hpp"
#include "nvc_test_design.hpp"

#include <QAction>
#include <QDockWidget>
#include <QMenu>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTreeWidget>
#include <QtTest>

using namespace lvd::gui;
using lvd::gui::testing::Answers;
using lvd::gui::testing::findNvc;
using lvd::tools::build::Mode;
namespace proj = lvd::tools::proj;

namespace {

void put(const QString& file, const QByteArray& text) {
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile f(file);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(text);
}

const char* kBench = "entity tb is generic (N : integer := 1; SEED : natural := 0); end;\n"
                     "architecture a of tb is\n"
                     "  signal s : bit;\n"
                     "begin\n"
                     "  s <= '1' after 3 ns;\n"
                     "  process begin\n"
                     "    wait for 5 ns;\n"
                     "    assert N < 5 report \"N is too large\" severity error;\n"
                     "    report \"seed \" & integer'image(SEED);\n"
                     "    wait;\n"
                     "  end process;\n"
                     "end;\n";

const char* kProject = "[project]\n"
                       "name = demo\n"
                       "timeout = 30\n"
                       "[library work]\n"
                       "file = tb.vhd\n"
                       "[test good]\n"
                       "top = tb\n"
                       "[test bad]\n"
                       "top = tb\n"
                       "generic = N=9\n";

lvd::tools::Environment environment() {
    const auto n = findNvc();
    lvd::tools::Environment e = lvd::tools::discoverEnvironment();
    e.nvc = n.exe.toStdString();
    e.nvcDllDir = n.dllDir.toStdString();
    e.ctx.nvcGlobalArgs = {"-L", n.libDir.toStdString()};
    return e;
}

/// demo.lvdproj and other.lvdproj in a temporary folder, which is the current one.
struct Demo {
    QTemporaryDir dir;
    QString before = QDir::currentPath();
    QString here; // the temporary folder without links, as the program sees it
    explicit Demo(const QByteArray& project = kProject) {
        QDir::setCurrent(dir.path());
        here = QDir::currentPath();
        put("tb.vhd", kBench);
        put("demo.lvdproj", project);
        put("next/other.lvdproj", "[project]\nname = other\n[library work]\nfile = ../tb.vhd\n"
                                  "[test only]\ntop = tb\n");
    }
    ~Demo() { QDir::setCurrent(before); }
    QString file(const QString& name) const { return QDir(here).absoluteFilePath(name); }
};

struct Heard {
    explicit Heard(ProjectSession& s) {
        QObject::connect(&s, &ProjectSession::message, &s, [this](const QString& t) { text += t + '\n'; });
    }
    QString text;
};

#define NEED_NVC()                                                                                           \
    if (!findNvc().found)                                                                                    \
    QSKIP("nvc not found (set LVDSIM_NVC)")

QTreeWidgetItem* rowOf(const ProjectPane& pane, const QString& text) {
    const auto l = pane.tree()->findItems(text, Qt::MatchExactly | Qt::MatchRecursive);
    return l.isEmpty() ? nullptr : l.front();
}

} // namespace

class TestProjectFlow : public QObject {
    Q_OBJECT
private slots:
    void nothingIsOpen() {
        ProjectSession s(environment());
        QCOMPARE(s.displayName(), QString());
        QVERIFY(!s.save());
        QVERIFY(!s.saveAs("x.lvdproj"));
        QVERIFY(!s.setSettings({}));
        QVERIFY(!s.addTest({}));
        QVERIFY(!s.compile(Mode::All));
        QCOMPARE(s.lastError(), QString("no project is open"));
        QVERIFY(!s.runRegression());
        QCOMPARE(s.lastError(), QString("no project is open"));
        QVERIFY(!s.rerunFailed());
        QVERIFY(s.libraryMappings().empty());
        QVERIFY(s.vsimArgsFor("any").isEmpty());
        QCOMPARE(s.fileIndex(0, 0), -1);
        ProjectPane pane(&s);
        QVERIFY(pane.editSelected() == nullptr);
        QVERIFY(pane.action("none") == nullptr);
        QVERIFY(!pane.action("compileAll")->isEnabled());
        RegressionPane runs(&s);
        QVERIFY(runs.action("none") == nullptr);
        QVERIFY(runs.summaryText().startsWith("Open a project"));
    }

    void editsThatAreRefused() {
        Demo d;
        ProjectSession s(environment());
        QVERIFY(s.open("demo.lvdproj"));
        for (const int at : {-1, 5}) {
            QVERIFY(!s.removeLibrary(at));
            QCOMPARE(s.addFiles(at, {"tb.vhd"}), 0);
            QVERIFY(!s.removeFile(0, at));
            QVERIFY(!s.moveFile(at, 0, 1));
            QVERIFY(!s.setLibrary(at, "x", {}));
            QVERIFY(!s.moveLibrary(at, 1));
            QVERIFY(!s.setTest(at, {}));
            QVERIFY(!s.moveTest(at, 1));
            QVERIFY(!s.removeTest(at));
        }
        QVERIFY(!s.moveFile(0, 0, 1)); // the only one
        QVERIFY(!s.moveTest(0, 0));
        QVERIFY(s.addLibrary("util"));
        QVERIFY(!s.setLibrary(1, "work", {}));
        QCOMPARE(s.lastError(), QString("'work' is not a new library name"));
        QVERIFY(!s.setLibrary(1, "two words", {}));
        QVERIFY(s.setLibrary(1, "util", "elsewhere")); // its own name is no new one
        proj::Test t;
        t.name = "a b";
        t.top = "tb";
        QVERIFY(!s.addTest(t));
        QVERIFY(s.lastError().contains("letters, digits"));
        t.name = "good";
        QVERIFY(!s.addTest(t));
        QVERIFY(s.lastError().contains("There is a test good already"));
        QVERIFY(s.setTest(0, t)); // its own name again
        QVERIFY(!s.setTest(1, t));
        t.name = "topless";
        t.top.clear();
        QVERIFY(!s.addTest(t));
        QVERIFY(s.lastError().contains("Choose the design unit"));
        QCOMPARE(s.project().tests.size(), 2u);

        // A new project replaces the edits and is one that is not saved.
        proj::Project p;
        p.settings.name = "fresh";
        s.setProject(p);
        QCOMPARE(s.displayName(), QString("fresh"));
        QVERIFY(s.modified());
        QCOMPARE(s.project().fileCount(), 0u);

        QVERIFY(!s.create("no/such/folder/x.lvdproj"));
        QVERIFY(!s.lastError().isEmpty());
        QCOMPARE(s.displayName(), QString("fresh"));
    }

    void pathsInAnotherFolder() {
        Demo d("[project]\nname = p\nlibrary_root = libs\n[library work]\nfile = src/a.sv incdir=inc\n"
               "[test t]\ntop = a\ndo = run.do\n");
        ProjectSession s(environment());
        QVERIFY(s.open("demo.lvdproj"));
        QDir().mkpath("deep/down/below");
        QVERIFY(s.saveAs("deep/moved.lvdproj"));
        const proj::SourceFile& f = s.project().libraries[0].files[0];
        QCOMPARE(QString::fromStdString(f.path), QString("../src/a.sv"));
        QCOMPARE(f.incdirs, std::vector<std::string>{"../inc"});
        QCOMPARE(s.project().tests[0].doScript, std::string("../run.do"));
        QCOMPARE(QString::fromStdString(s.project().settings.libraryRoot), QString("../libs"));
        // far away from the project a file keeps its whole name
        QVERIFY(s.saveAs("deep/down/below/far.lvdproj"));
        QCOMPARE(s.addFiles(0, {"tb.vhd"}), 1);
        QCOMPARE(QString::fromStdString(s.project().libraries[0].files[1].path), d.file("tb.vhd"));
        QCOMPARE(s.addFiles(0, {"tb.vhd"}), 0);
    }

    void argumentsOfATest() {
        Demo d("[project]\nname = p\n[library work]\nfile = tb.vhd\n"
               "[test script]\ntop = tb\nseeds = 4 5\nseed_generic = SEED\nplusarg = +FAST\ndo = go.do\n"
               "[test typed]\ntop = work.tb\ngeneric = N=2\ncommands = run 3 ns\n");
        ProjectSession s(environment());
        QVERIFY(s.open("demo.lvdproj"));
        QCOMPARE(s.vsimArgsFor("script"), QStringList({"-gSEED=4", "+FAST", "-do", d.file("go.do"), "tb"}));
        QCOMPARE(s.vsimArgsFor("typed"), QStringList({"-gN=2", "-do", "run 3 ns", "work.tb"}));
        QVERIFY(s.vsimArgsFor("none").isEmpty());
    }

    // The regression waited for an analysis that was given up: the next project could not run one any more.
    void anotherProjectWhileARegressionWaits() {
        NEED_NVC();
        Demo d;
        ProjectSession s(environment());
        RegressionPane pane(&s);
        QVERIFY(s.open("demo.lvdproj"));
        QSignalSpy finished(&s, &ProjectSession::regressionFinished);
        QSignalSpy analysed(&s, &ProjectSession::compileFinished);
        QVERIFY(s.runRegression()); // the analysis runs first
        QVERIFY(s.compiling());
        QVERIFY(s.regressionPending() && !s.regressionRunning());
        QVERIFY(!s.compile(Mode::All));
        QCOMPARE(s.lastError(), QString("an analysis is running"));
        QVERIFY(!s.runRegression());
        QCOMPARE(s.lastError(), QString("a regression is running"));
        s.cancelCompile();
        QCOMPARE(analysed.count(), 1);
        QCOMPARE(analysed.takeFirst().at(0).toInt(), 1);
        QVERIFY(!s.compiling());
        QVERIFY(!s.regressionPending());
        QCOMPARE(finished.count(), 1);
        QCOMPARE(s.compilingFile(), -1);

        QVERIFY(s.runRegression());
        QVERIFY(s.open("next/other.lvdproj"));
        QVERIFY(!s.regressionPending());
        QVERIFY(s.compile(Mode::OutOfDate) && s.waitForCompile());
        QCOMPARE(s.lastCompileFailures(), 0);
        QVERIFY(!s.regressionRunning()); // what waited belonged to the first project
        QVERIFY2(s.runRegression() && s.waitForRegression(), qPrintable(s.lastError()));
        QCOMPARE(pane.summaryText(), QString("1 of 1 passed, 0 failed"));
    }

    void resultsBelongToTheirProject() {
        NEED_NVC();
        Demo d;
        ProjectSession s(environment());
        RegressionPane pane(&s);
        QVERIFY(s.open("demo.lvdproj"));
        QVERIFY(s.runRegression() && s.waitForRegression());
        QCOMPARE(s.failedIds(), QStringList{"bad"});
        QCOMPARE(pane.table()->rowCount(), 2);
        QVERIFY(s.reload()); // the same project: they stay
        QCOMPARE(s.failedIds(), QStringList{"bad"});
        QCOMPARE(pane.table()->rowCount(), 2);
        QCOMPARE(pane.table()->item(1, RegressionPane::ColStatus)->text(), QString("failed"));
        QVERIFY(s.open("next/other.lvdproj"));
        QVERIFY(s.failedIds().isEmpty());
        QCOMPARE(pane.table()->rowCount(), 0);
        QVERIFY(!pane.action("regressFailed")->isEnabled());
        QVERIFY2(pane.summaryText().startsWith("1 test(s) in the project") ||
                     pane.summaryText().startsWith("1 test in the project"),
                 qPrintable(pane.summaryText()));
    }

    void coverageOfTheRunsIsMerged() {
        NEED_NVC();
        Demo d("[project]\nname = demo\ncoverage = true\nwave = true\n[library work]\nfile = tb.vhd\n"
               "[test a]\ntop = tb\nseeds = 1 2\nseed_generic = SEED\n");
        SimWindow w(environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        w.show();
        QVERIFY(w.openProject(d.file("demo.lvdproj")));
        RegressionPane& pane = *w.regressionPane();
        ProjectSession& s = *w.project();
        QSignalSpy merged(&s, &ProjectSession::coverageMerged);
        QVERIFY(!pane.action("regressCoverage")->isEnabled());
        w.projectPane()->action("regressTests")->trigger(); // no test selected: all
        QVERIFY(s.waitForRegression());
        QCOMPARE(merged.count(), 1);
        QCOMPARE(s.mergedCoverage(), d.file("lvdsim_regression/merged.ncdb"));
        QVERIFY(pane.summaryText().endsWith("coverage merged"));
        QCOMPARE(pane.table()->item(1, RegressionPane::ColSeed)->text(), QString("2"));

        QSignalSpy loaded(&w, &SimWindow::coverageLoaded);
        pane.action("regressCoverage")->trigger();
        QVERIFY(w.waitForCoverageTool());
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(w.coverageDatabases(), QStringList{s.mergedCoverage()});
        QVERIFY(w.findChild<QDockWidget*>("coverageDock")->isVisible());

        // the waveform of a run, twice: the second time it is open already
        pane.table()->selectRow(1);
        QVERIFY(pane.action("regressWave")->isEnabled());
        pane.action("regressWave")->trigger();
        QVERIFY2(w.transcript()->text().contains("Dataset a_2:"), qPrintable(w.transcript()->text()));
        pane.action("regressWave")->trigger();
        QVERIFY(w.lastError().contains("already open"));
        // its log, with a double click
        emit pane.table()->cellDoubleClicked(1, 0);
        QVERIFY2(w.source()->filePath().endsWith("a_s2/run.log"), qPrintable(w.source()->filePath()));

        // one run again
        pane.action("regressSelected")->trigger();
        QVERIFY(s.regressionRunning());
        QVERIFY(!pane.action("regressSelected")->isEnabled());
        // the project changes before the coverage is merged: the next one has none
        QTRY_VERIFY_WITH_TIMEOUT(!s.regressionRunning(), 30000);
        QCOMPARE(pane.table()->rowCount(), 1);
        QVERIFY(w.openProject(d.file("next/other.lvdproj")));
        QVERIFY(s.waitForRegression());
        QVERIFY(s.mergedCoverage().isEmpty());
        QVERIFY(!pane.action("regressCoverage")->isEnabled());
    }

    void regressionsThatDoNotStart() {
        NEED_NVC();
        Demo d("[project]\nname = p\n[library work]\nfile = broken.vhd\n[test t]\ntop = tb\n");
        put("broken.vhd", "entity tb is\n");
        SimWindow w(environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        QVERIFY(w.openProject(d.file("demo.lvdproj")));
        ProjectSession& s = *w.project();
        QSignalSpy finished(&s, &ProjectSession::regressionFinished);
        QSignalSpy runs(&s, &ProjectSession::regressionStarted);
        w.regressionPane()->action("regressAll")->trigger();
        QVERIFY(s.waitForRegression());
        QCOMPARE(runs.count(), 0);
        QCOMPARE(finished.count(), 1);
        QVERIFY(w.transcript()->text().contains("the regression was not started"));

        // a test whose top levels cannot be simulated together
        put("broken.vhd", kBench);
        put("demo.lvdproj", "[project]\nname = p\n[library work]\nfile = broken.vhd\n[library util]\n"
                            "[test t]\ntop = work.tb util.x\n[test u]\ntop = nolib.tb\n");
        QVERIFY(s.reload());
        w.regressionPane()->action("regressAll")->trigger();
        QVERIFY(s.waitForRegression());
        QCOMPARE(runs.count(), 0);
        QVERIFY2(w.transcript()->text().contains("all top levels must be in one library"),
                 qPrintable(w.transcript()->text()));
        // now that all is analysed the reason comes at once, from both docks
        w.transcript()->clear();
        w.regressionPane()->action("regressAll")->trigger();
        QVERIFY2(w.lastError().contains("library 'nolib' is not known"), qPrintable(w.lastError()));
        w.projectPane()->selectTest("t");
        w.projectPane()->action("regressTests")->trigger();
        QCOMPARE(w.transcript()->text().count("all top levels must be in one library"), 2);

        while (!s.project().tests.empty())
            QVERIFY(s.removeTest(0));
        QVERIFY(!s.runRegression());
        QCOMPARE(s.lastError(), QString("the project has no tests"));
    }

    void stopARegression() {
        NEED_NVC();
        Demo d(
            "[project]\nname = p\n[library work]\nfile = loop.vhd\n[test t]\ntop = l\n[test u]\ntop = l\n");
        put("loop.vhd", "entity l is end; architecture a of l is begin process begin loop\n"
                        "  wait for 1 ns; end loop; end process; end;\n");
        ProjectSession s(environment());
        RegressionPane pane(&s);
        pane.jobsBox();
        s.setJobs(1);
        QVERIFY(s.open("demo.lvdproj"));
        QVERIFY(s.compile(Mode::All) && s.waitForCompile());
        QVERIFY(s.runRegression());
        QVERIFY(!s.runRegression());
        QCOMPARE(s.lastError(), QString("a regression is running"));
        QVERIFY(pane.summaryText().startsWith("Running: 0 of 2 done"));
        QVERIFY(pane.action("regressStop")->isEnabled());
        pane.action("regressStop")->trigger();
        QVERIFY(!s.regressionRunning());
        QCOMPARE(pane.table()->item(0, RegressionPane::ColStatus)->text(), QString("cancelled"));
        QCOMPARE(pane.table()->item(1, RegressionPane::ColStatus)->text(), QString("cancelled"));
        QCOMPARE(pane.table()->item(0, RegressionPane::ColTime)->text(), QString());
        QVERIFY(!pane.action("regressStop")->isEnabled());
        // and all of it again: only those that did not pass, which are both
        QVERIFY(s.rerunFailed());
        s.cancelRegression();
        QCOMPARE(pane.table()->rowCount(), 2);
    }

    void theButtonsOfTheProjectDock() {
        NEED_NVC();
        Demo d("[project]\nname = p\n[library work]\nfile = tb.vhd\nfile = gone.vhd\nfile = second.vhd\n"
               "[test one]\ntop = tb\n");
        put("second.vhd", "entity second is end; architecture a of second is begin end;\n");
        put("later/new.vhd", "entity newest is end; architecture a of newest is begin end;\n");
        SimWindow w(environment(), d.file("s.ini"));
        w.show();
        QVERIFY(w.openProject(d.file("demo.lvdproj")));
        ProjectPane& pane = *w.projectPane();
        ProjectSession& s = *w.project();
        QCOMPARE(rowOf(pane, "gone.vhd")->text(1), QString("file missing"));
        QVERIFY(!rowOf(pane, "gone.vhd")->icon(1).isNull() || !rowOf(pane, "gone.vhd")->icon(0).isNull());

        // the selected ones only
        pane.tree()->clearSelection();
        rowOf(pane, "second.vhd")->setSelected(true);
        QVERIFY(pane.action("compileSelected")->isEnabled());
        pane.action("compileSelected")->trigger();
        QVERIFY(!pane.action("compileSelected")->isEnabled()); // while it runs
        QVERIFY(s.waitForCompile());
        QVERIFY(w.transcript()->text().contains("Analysed 1 of 1 files."));
        QVERIFY(rowOf(pane, "second.vhd")->text(1) != rowOf(pane, "tb.vhd")->text(1));

        // Remove takes the missing file out; then everything can be analysed
        pane.tree()->clearSelection();
        rowOf(pane, "gone.vhd")->setSelected(true);
        pane.action("removeItem")->trigger();
        QCOMPARE(s.project().fileCount(), 2u);
        pane.action("compileOutOfDate")->trigger();
        QVERIFY(s.waitForCompile());
        QVERIFY(w.transcript()->text().contains("Analysed 1 of 1 files."));
        pane.action("compileAll")->trigger();
        QVERIFY(s.waitForCompile());
        QVERIFY(w.transcript()->text().contains("Analysed 2 of 2 files."));

        // Add... with nothing selected takes the only library
        pane.tree()->clearSelection();
        {
            Answers a({"\"" + d.file("later/new.vhd") + "\" \"" + d.file("second.vhd") + "\""});
            pane.action("addFiles")->trigger();
            QCOMPARE(a.seen, QStringList{"Add source files"});
        }
        QCOMPARE(s.project().fileCount(), 3u); // one was there
        QVERIFY(rowOf(pane, "later/new.vhd") != nullptr);
        QVERIFY(s.save());

        // a double click: a file is shown, a test is started
        emit pane.tree()->itemActivated(rowOf(pane, "work"), 0);
        QVERIFY(w.source()->filePath().isEmpty());
        emit pane.tree()->itemActivated(rowOf(pane, "second.vhd"), 0);
        QCOMPARE(w.source()->filePath(), d.file("second.vhd"));
        QSignalSpy started(&w, &SimWindow::simulationStarted);
        emit pane.tree()->itemActivated(rowOf(pane, "one"), 0);
        QTRY_COMPARE_WITH_TIMEOUT(started.count(), 1, 30000);
        QVERIFY(w.waitUntilIdle());
        QVERIFY(w.sessionArguments().contains("tb"));
        w.stopSimulation();

        // Options... : of the project when nothing is selected
        pane.tree()->clearSelection();
        pane.action("editOptions")->trigger();
        auto* settings = pane.findChild<ProjectSettingsDialog*>();
        QVERIFY(settings != nullptr);
        settings->close();

        // the context menu on a row that is not selected selects it
        pane.tree()->clearSelection();
        w.findChild<QDockWidget*>("projectDock")->raise();
        QTest::qWait(1);
        const QPoint at = pane.tree()->visualItemRect(rowOf(pane, "one")).center();
        QStringList enabled;
        QTimer::singleShot(0, &w, [&] {
            if (auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget())) {
                for (QAction* a : menu->actions())
                    if (a->isEnabled() && !a->isSeparator())
                        enabled << a->objectName();
                menu->close();
            }
        });
        emit pane.tree()->customContextMenuRequested(at);
        QCOMPARE(pane.selectedTest(), QString("one"));
        QVERIFY(enabled.contains("simulateTest"));
        QVERIFY(!pane.selectLibrary(9));

        // a library with files is removed only after a question
        QVERIFY(pane.selectLibrary(0));
        {
            Answers a({"No"});
            pane.action("removeItem")->trigger();
            QVERIFY(a.texts.value(0).contains("Remove library work with 3 file"));
        }
        QCOMPARE(s.project().libraries.size(), 1u);
        pane.setDialogsEnabled(false); // nobody can answer: not removed
        pane.action("removeItem")->trigger();
        QCOMPARE(s.project().libraries.size(), 1u);
        QVERIFY(!s.modified());
    }

    void aLibraryFolderThatCannotBeMade() {
        Demo d("[project]\nname = p\nlibrary_root = tb.vhd/libs\n[library work]\nfile = tb.vhd\n[test t]\n"
               "top = tb\n");
        SimWindow w(environment(), d.file("s.ini"));
        w.setDialogsEnabled(false);
        QVERIFY(w.openProject(d.file("demo.lvdproj")));
        const auto told = [&] { return w.transcript()->text().count("** Error: cannot create"); };
        w.projectPane()->action("compileAll")->trigger();
        QCOMPARE(told(), 1);
        w.projectPane()->action("compileOutOfDate")->trigger();
        QCOMPARE(told(), 2);
        w.regressionPane()->action("regressAll")->trigger();
        QCOMPARE(told(), 3);
        QVERIFY(!w.project()->regressionPending());
        QVERIFY(!w.simulateTest("t"));
        QCOMPARE(told(), 4);
        auto* menu = w.findChild<QMenu*>("projectMenu");
        emit menu->aboutToShow();
        for (QAction* a : menu->actions())
            if (a->text().remove('&') == "Compile all" || a->text().remove('&') == "Compile out-of-date" ||
                a->text().remove('&') == "Run regression")
                a->trigger();
        QCOMPARE(told(), 7);
    }

    void warningsOfTheSources() {
        Demo d("[project]\nname = p\n[library work]\nfile = tb.vhd\nfile = again.vhd\n");
        put("again.vhd", kBench);
        ProjectSession s(environment());
        Heard heard(s);
        QVERIFY(s.open("demo.lvdproj"));
        if (!findNvc().found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(s.compile(Mode::All));
        QVERIFY(s.waitForCompile());
        QVERIFY2(heard.text.contains("** Warning: (compile) unit "), qPrintable(heard.text));
    }
};

QTEST_MAIN(TestProjectFlow)
#include "test_project_flow.moc"
