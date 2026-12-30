// SPDX-License-Identifier: GPL-3.0-or-later
// Tool tips, keys, menus and refusals of the panes: the console and its find and search bars, the Source
// pane, watches, forces, conditions and what works on libraries from the Library pane.
#include "app/breakpoint_dialogs.hpp"
#include "app/compile_job.hpp"
#include "app/console_input.hpp"
#include "app/design_flow.hpp"
#include "app/dialog_parts.hpp"
#include "app/force_dialogs.hpp"
#include "app/library_dialog.hpp"
#include "app/library_pane.hpp"
#include "app/locals_pane.hpp"
#include "app/project_session.hpp"
#include "app/sim_inspector.hpp"
#include "app/sim_window.hpp"
#include "app/source_pane.hpp"
#include "app/start_sim_dialog.hpp"
#include "app/transcript_widget.hpp"
#include "app/watch_pane.hpp"
#include "dialog_answers.hpp"
#include "nvc_test_design.hpp"
#include "wave/wave_widget.hpp"

#include <QCheckBox>
#include <QDropEvent>
#include <QHelpEvent>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QStatusBar>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QUrl>
#include <QtTest>

using namespace lvd::gui;
using lvd::gui::testing::AnalysedDesign;
using lvd::gui::testing::Answers;

namespace {

const char* kDesign = "entity t is end;\n"                   // 1
                      "architecture a of t is\n"             // 2
                      "  signal clk : bit := '0';\n"         // 3
                      "  signal count : natural := 0;\n"     // 4
                      "begin\n"                              // 5
                      "  clk <= not clk after 5 ns;\n"       // 6
                      "  counter: process (clk) is\n"        // 7
                      "    variable total : natural := 0;\n" // 8
                      "  begin\n"                            // 9
                      "    total := total + 1;\n"            // 10
                      "    count <= total;\n"                // 11
                      "  end process;\n"                     // 12
                      "end;\n";

void put(const QString& name, const QByteArray& text) {
    QDir().mkpath(QFileInfo(name).absolutePath());
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(text);
}

QString tipAt(QWidget* w, const QPoint& at) {
    QToolTip::showText({}, {});
    QHelpEvent e(QEvent::ToolTip, at, w->mapToGlobal(at));
    QApplication::sendEvent(w, &e);
    return QToolTip::text();
}

/// Where a text stands in an editor, in its viewport.
QPoint placeOf(QPlainTextEdit* view, const QString& text) {
    const QTextCursor c = view->document()->find(text);
    if (c.isNull())
        return {-1, -1};
    QTextCursor in(view->document());
    in.setPosition(c.selectionStart() + 1);
    return view->cursorRect(in).center();
}

struct Started {
    AnalysedDesign d;
    std::unique_ptr<SimWindow> w;
    bool prepare() {
        if (!d.prepare(kDesign))
            return false;
        w = std::make_unique<SimWindow>(d.environment(), d.file("s.ini"));
        w->setDialogsEnabled(false);
        w->resize(1400, 900);
        w->show();
        return true;
    }
    bool start() { return w->startSimulation({"work.t"}) && w->waitUntilIdle(); }
    void send(const QString& c) {
        w->sendCommand(c);
        QVERIFY(w->waitUntilIdle());
    }
    QString text() const { return w->transcript()->text(); }
};

#define PREPARE(s)                                                                                           \
    Started s;                                                                                               \
    if (!s.d.nvc.found)                                                                                      \
        QSKIP("nvc not found (set LVDSIM_NVC)");                                                             \
    QVERIFY(s.prepare());                                                                                    \
    [[maybe_unused]] SimWindow& w = *s.w

#define HAS(text, what)                                                                                      \
    do {                                                                                                     \
        const QString has_ = (text);                                                                         \
        QVERIFY2(has_.contains(what), qPrintable(has_));                                                     \
    } while (false)

} // namespace

class TestPaneDetails : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QApplication::setAttribute(Qt::AA_DontUseNativeDialogs); }

    void findInTheConsole() {
        TranscriptWidget t;
        t.resize(700, 300);
        t.show();
        t.append("Alpha\nbeta\nALPHA\n");
        QVERIFY(!t.find({}));
        t.showFindBar();
        QVERIFY(t.findBar()->isVisible());
        QTest::keyClick(t.input(), Qt::Key_Escape);
        QVERIFY(!t.findBar()->isVisible());
        QTest::keyClick(t.input(), Qt::Key_Escape); // nothing is open
        // the selected text is what is looked for
        QVERIFY(t.find("beta"));
        t.showFindBar();
        QCOMPARE(t.findEdit()->text(), QString("beta"));
        t.findBar()->findChild<QCheckBox*>()->setChecked(true);
        QVERIFY(t.find("ALPHA"));
        QCOMPARE(t.textView()->textCursor().selectedText(), QString("ALPHA"));
        QVERIFY(!t.find("BETA"));
        for (QToolButton* b : t.findBar()->findChildren<QToolButton*>())
            if (b->text() == "x")
                b->click();
        QVERIFY(!t.findBar()->isVisible());
    }

    void searchTheHistory() {
        TranscriptWidget t;
        t.show();
        QTest::keyClick(t.input(), Qt::Key_Up); // no history yet
        QCOMPARE(t.input()->text(), QString());
        t.setHistory({"run 10 ns", "step", "run 20 ns"});
        t.startHistorySearch();
        QVERIFY(t.historySearchBar()->isVisible());
        QTest::keyClicks(t.historySearchEdit(), "run");
        QCOMPARE(t.input()->text(), QString("run 20 ns"));
        t.startHistorySearch(); // Ctrl+R again: the one before
        QCOMPARE(t.input()->text(), QString("run 10 ns"));
        t.historySearchEdit()->clear();
        QVERIFY(t.historySearchBar()->isVisible());
    }

    void tipsAndDropsOfTheConsole() {
        TranscriptWidget t;
        t.resize(900, 300);
        t.show();
        t.append("** Note: 5 ns+0: hello\n** Error: broken\n> src/x.vhd:12\n");
        QPlainTextEdit* v = t.textView();
        QStringList tips;
        for (const char* word : {"hello", "5 ns", "x.vhd"}) // a tip goes a moment later
            tips << tipAt(v->viewport(), placeOf(v, word));
        // the time and the file of a message can be clicked, the rest cannot
        QVERIFY(t.linkTimeAt(placeOf(v, "5 ns")).has_value());
        HAS(tips[1], "Click to move cursor 1 here");
        const auto src = t.sourceLinkAt(placeOf(v, "x.vhd"));
        QVERIFY(src.has_value());
        QCOMPARE(src->second, 12);
        HAS(tips[2], "at line 12 in the Source window");
        QVERIFY(!tips[0].contains("Click"));

        QSignalSpy dropped(&t, &TranscriptWidget::doFileDropped);
        QMimeData scripts, other, words;
        scripts.setUrls({QUrl("http://localhost/a.do"), QUrl::fromLocalFile("/tmp/a.do"),
                         QUrl::fromLocalFile("/tmp/b.vhd")});
        other.setUrls({QUrl::fromLocalFile("/tmp/b.vhd")});
        words.setText("run 10 ns");
        for (QMimeData* m : {&scripts, &other, &words}) {
            QDragEnterEvent enter({5, 5}, Qt::CopyAction, m, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&t, &enter);
            QCOMPARE(enter.isAccepted(), m == &scripts);
            QDropEvent drop(QPointF(5, 5), Qt::CopyAction, m, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(&t, &drop);
            QCOMPARE(drop.isAccepted(), m == &scripts);
        }
        QCOMPARE(dropped.count(), 1);
        HAS(dropped.at(0).at(0).toString(), "a.do");
    }

    void saveTheConsole() {
        QTemporaryDir dir;
        TranscriptWidget t;
        t.show();
        t.append("one\n");
        t.setDialogsEnabled(false);
        t.saveTranscriptDialog(); // nobody to ask
        t.setDialogsEnabled(true);
        QDir().mkpath(dir.filePath("ro"));
        Answers a({dir.filePath("t.txt"), dir.filePath("ro/no/t.txt"), "OK"});
        t.saveTranscriptDialog();
        QVERIFY(QFileInfo::exists(dir.filePath("t.txt")));
#ifndef Q_OS_WIN
        t.saveTranscriptDialog();
        QVERIFY(!QFileInfo::exists(dir.filePath("ro/no/t.txt")));
#endif
    }

    void theSourcePane() {
        QTemporaryDir dir;
        const QString file = dir.filePath("long.vhd");
        QByteArray text;
        for (int i = 1; i <= 1200; ++i)
            text += "signal s" + QByteArray::number(i) + " : bit;\n";
        put(file, text);
        put(dir.filePath("other.vhd"), "-- a remark\n\nentity e is end;\n");
        SourcePane p;
        p.resize(600, 400);
        p.show();
        QVERIFY(!p.goBack());
        QVERIFY(!p.goForward());
        emit p.view()->gutterMenuRequested(3, {}); // nothing is shown
        QVERIFY(p.findChildren<QMenu*>().isEmpty());
        QVERIFY(p.openFile(dir.filePath("other.vhd")));
        const int narrow = p.view()->gutterWidth();
        QVERIFY(p.lineIsBlank(1) && p.lineIsBlank(2) && !p.lineIsBlank(3) && p.lineIsBlank(99));
        QVERIFY(p.openFile(file));
        QVERIFY(p.view()->gutterWidth() > narrow); // four digits
        QCOMPARE(p.view()->gutter()->sizeHint().width(), p.view()->gutterWidth());
        QCOMPARE(SourceView::hitText(2'500'000'000), QString("2.5G"));

        // what a name and a mark of the gutter say
        p.openFile(file, 5);
        QSignalSpy hovered(p.view(), &SourceView::nameHovered);
        tipAt(p.view()->viewport(), placeOf(p.view(), "s5"));
        QCOMPARE(hovered.count(), 1);
        QCOMPARE(hovered.at(0).at(0).toString(), QString("s5"));
        tipAt(p.view()->viewport(), {p.view()->viewport()->width() - 2, 5}); // right of the text
        QCOMPARE(hovered.count(), 1);
        const int y = placeOf(p.view(), "s5").y();
        p.setExecutionPoint(file, 5, ExecutionMark::Innermost);
        HAS(tipAt(p.view()->gutter(), {4, y}), "Stopped here");
        p.setExecutionPoint(file, 5, ExecutionMark::Caller);
        HAS(p.view()->gutterToolTip(y), "Caller frame");
        QCOMPARE(p.view()->gutterToolTip(-100000), QString());
        p.clearExecutionPoint();
        p.view()->flashLine(5);
        QCOMPARE(p.view()->flashingLine(), 5);
        p.view()->flashLine(0);
        QCOMPARE(p.view()->flashingLine(), 0);
        p.view()->showLine(5000); // not there
        QCOMPARE(p.cursorLine(), 5);

        // the menu of a line with a breakpoint takes it away
        LineBreakpoint b;
        b.file = file;
        b.line = 5;
        p.setBreakpoints({b});
        QMenu* menu = p.createGutterMenu(5);
        QCOMPARE(menu->findChild<QAction*>("gutterToggle")->text(), QString("Remove Breakpoint"));
        delete menu;

        p.findEdit()->setText("s700 ");
        p.focusFind();
        QCOMPARE(p.findEdit()->selectedText(), QString("s700 "));

        // the places keep their number, and a file that is gone ends the way back
        for (int i = 1; i <= 120; ++i)
            QVERIFY(p.openAt({file, i, 0, {}}));
        QCOMPARE(p.historySize(), 100);
        QVERIFY(p.openAt({dir.filePath("other.vhd"), 3, 0, "e"}));
        QVERIFY(p.goBack());
        QVERIFY(p.canGoForward());
        QVERIFY(QFile::remove(dir.filePath("other.vhd")));
        QVERIFY(!p.goForward());
        QVERIFY(p.canGoForward());
        QVERIFY(p.openAt({file, 9999, 0, "nothing"}));
    }

    void watchForceAndConditions() {
        PREPARE(s);
        SimInspector& i = *w.inspector();
        i.release({"/t/count"});
        HAS(w.statusBar()->currentMessage(), "Release: No simulation is running");
        i.addToWatch({"/t/clk"}); // before any design
        QCOMPARE(i.watch()->count(), 1);
        QVERIFY(s.start());
        i.addToWatch({"/t/clk"});
        i.addToWatch({"/t/clk"});
        QCOMPARE(w.statusBar()->currentMessage(), QString("Already in the Watch dock"));
        i.release({"/t/count"}); // is not forced
        QVERIFY(w.waitUntilIdle());
        HAS(s.text(), "** ");

        // hover over a name of the source shows its value
        s.send("run 12 ns");
        QVERIFY(w.showSource("t.vhd", 4));
        QToolTip::hideText();
        emit w.source()->view()->nameHovered("count", w.mapToGlobal(QPoint(50, 50)));
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(QToolTip::text(), QString("count = 3"));
        QString none = "unasked";
        i.valueOfName({}, [&](const QString& v) { none = v; });
        QCOMPARE(none, QString("unasked"));

        // a force dialog that has nothing to check sends at once
        i.openForce("/t/clk");
        QVERIFY(i.forceDialog() != nullptr);
        i.forceDialog()->close();

        // conditions
        const int key = i.addCondition("/t/count == 9", {});
        QVERIFY(w.waitUntilIdle());
        const auto state = [&] { return i.conditions().items().value(0).state; };
        QCOMPARE(state(), LineBreakpoint::State::Verified);
        i.enableCondition(key, true); // is on
        i.enableCondition(key, false);
        QVERIFY(w.waitUntilIdle());
        QVERIFY(!i.conditions().items().value(0).enabled);
        // off at the start of the next simulation too
        QVERIFY(s.start());
        QVERIFY(!i.conditions().items().value(0).enabled);
        i.enableCondition(key, true);
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(state(), LineBreakpoint::State::Verified);
        i.openConditionDialog(key);
        auto* dialog = w.findChild<ConditionDialog*>();
        QVERIFY(dialog != nullptr);
        dialog->conditionEdit()->setText("/t/count == 2");
        dialog->okButton()->click();
        QVERIFY(w.waitUntilIdle());
        QCOMPARE(i.conditions().items().value(0).condition, QString("/t/count == 2"));
        i.editCondition(key, "/t/count == 2", i.conditions().items().value(0).script); // the same
        i.editCondition(999, "x", {});
        QCOMPARE(state(), LineBreakpoint::State::Verified);
        i.addCondition("/t/count >= 0", {}); // true already
        QVERIFY(w.waitUntilIdle());
        HAS(s.text(), "is true now; it acts when it becomes true the next time");
        w.deleteAllBreakpoints();
        QVERIFY(w.waitUntilIdle());
        QVERIFY(i.conditions().items().isEmpty());
    }

    void whileAProcessIsStopped() {
        PREPARE(s);
        QVERIFY(w.toggleLineBreakpoint(s.d.file("t.vhd"), 11));
        QVERIFY(s.start());
        s.send("add wave /t/clk");
        s.send("run 7 ns");
        QVERIFY(w.stoppedAtSource());
        SimInspector& i = *w.inspector();
        i.release({"/t/count"});
        HAS(w.statusBar()->currentMessage(), "Continue first");
        w.wave()->setCursorTime(0, 100);
        i.runToCursor();
        HAS(w.statusBar()->currentMessage(), "a process is stopped at a source line");
        const int before = i.watch()->count();
        emit w.locals()->addToWatchRequested("total");
        QCOMPARE(i.watch()->count(), before + 1);
        HAS(i.watch()->paths().last(), "total");
        QVERIFY(w.waitUntilIdle());
        // the variable hides everything else of its name
        QString value;
        i.valueOfName("TOTAL", [&](const QString& v) { value = v; });
        QCOMPARE(value, QString("TOTAL = 1"));
        // the menu of the source: a name without a value, no name

        QVERIFY(w.showSource(s.d.file("t.vhd"), 11));
        QMenu* m = w.source()->view()->createContextMenu(placeOf(w.source()->view(), "count <="));
        QAction* watch = m->findChild<QAction*>("addToWatch");
        QVERIFY(watch != nullptr);
        delete m;
        m = w.source()->view()->createContextMenu({w.source()->view()->viewport()->width() - 2, 2});
        QVERIFY(!m->findChild<QAction*>("addToWatch")->isEnabled());
        QCOMPARE(m->findChild<QAction*>("addToWatch")->toolTip(), QString("Click on a name"));
        delete m;
    }

    void addANameOfTheSourceToTheWatch() {
        PREPARE(s);
        QVERIFY(w.showSource(s.d.file("t.vhd"), 4));
        const auto entry = [&](QMenu* m) { return m->findChild<QAction*>("addToWatch"); };
        const auto menu = [&] {
            return w.source()->view()->createContextMenu(placeOf(w.source()->view(), "count : natural"));
        };
        QMenu* m = menu();
        QCOMPARE(entry(m)->toolTip(), QString("Needs a running simulation"));
        delete m;
        QVERIFY(s.start());
        m = menu();
        QVERIFY2(entry(m)->isEnabled(), qPrintable(entry(m)->toolTip()));
        entry(m)->trigger();
        QVERIFY(w.waitUntilIdle());
        QCoreApplication::processEvents();
        QVERIFY(w.waitUntilIdle());
        delete m;
        QCOMPARE(w.inspector()->watch()->count(), 1);
        HAS(w.inspector()->watch()->paths().first(), "count");
        w.inspector()->watch()->tree()->selectAll();
        w.inspector()->watch()->removeSelected();
        QCOMPARE(w.inspector()->watch()->count(), 0);
    }

    void workOnLibrariesWithQuestions() {
        PREPARE(s);
        DesignFlow& f = *w.flow();
        QVERIFY(!f.compileAgain());
        HAS(w.lastError(), "nothing was compiled in this folder yet");
        QVERIFY(!f.compile({}));
        HAS(w.lastError(), "cannot compile: ");
        QVERIFY(f.showCompile() != nullptr);
        QVERIFY(!f.compile({}));
        put("blocked", "x");
        QVERIFY(!f.createLibrary("blocked"));
        QVERIFY(!f.deleteLibrary("nobody"));
        QCOMPARE(w.lastError(), QString("there is no library nobody"));
        QVERIFY(f.createLibrary("extra"));
        QVERIFY(!f.deleteLibrary("extra")); // nobody can answer
        QVERIFY(QFileInfo::exists("extra"));
        w.setDialogsEnabled(true);
        {
            Answers a({"Cancel", "Delete"});
            emit w.library()->actionRequested("deleteLibrary", "extra", {});
            HAS(a.texts.value(0), "Delete library extra with 0 unit");
            QVERIFY(QFileInfo::exists("extra"));
            emit w.library()->actionRequested("deleteLibrary", "extra", {});
            QCOMPARE(a.left(), 0);
        }
        w.setDialogsEnabled(false);
        QVERIFY(!QFileInfo::exists("extra"));
        // another library took the name while the question was open
        QVERIFY(f.createLibrary("moving", "first"));
        f.setQuestion([&](const QString&) {
            f.unmapLibrary("moving");
            return f.createLibrary("moving", "second");
        });
        QVERIFY(!f.deleteLibrary("moving"));
        HAS(w.lastError(), "is another one now; nothing was deleted");
        QVERIFY(QFileInfo::exists("first") && QFileInfo::exists("second"));
        emit w.library()->actionRequested("unmapLibrary", "moving", {});
        HAS(f.libraryActionBlocker("unmapLibrary", "moving", {}), "has no mapping");

        // the dialogs of the menu
        emit w.library()->actionRequested("newLibrary", {}, {});
        auto* d = w.findChild<LibraryDialog*>();
        QVERIFY(d != nullptr);
        d->nameEdit()->setText("made");
        QVERIFY(d->okButton()->isEnabled());
        d->okButton()->click();
        QVERIFY(QFileInfo::exists("made"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        d = qobject_cast<LibraryDialog*>(f.openNamed("map-library"));
        QVERIFY(d != nullptr);
        d->nameEdit()->setText("again");
        d->folderEdit()->setText("made");
        d->okButton()->click();
        QCOMPARE(f.libraryActionBlocker("unmapLibrary", "again", {}), QString());
        emit w.library()->actionRequested("simulateWith", "work", "t");
        auto* start = w.findChild<StartSimDialog*>();
        QVERIFY(start != nullptr);
        QVERIFY(start->words().contains("work.t"));
        start->close();
        QVERIFY(!f.start({"-lvdlog", "some", "work.t"}));
        QVERIFY(f.openNamed("nothing") == nullptr);
    }

    void compileAUnitAgain() {
        PREPARE(s);
        DesignFlow& f = *w.flow();
        const auto again = [&](const char* library, const char* unit) {
            return f.recompileUnit(library, unit) && f.finder().waitForIdle() && f.job()->wait();
        };
        QVERIFY(again("work", "missing"));
        HAS(w.lastError(), "the source file of work.missing is not known");
        QVERIFY(again("work", "")); // no unit
        HAS(w.lastError(), "Select a design unit");
        // analysed by somebody else: with the standard options
        QVERIFY(again("work", "t"));
        HAS(s.text(), "t.vhd was not compiled here: the standard options are used");
        QVERIFY(f.job()->succeeded());
        // of a set: its file and the one with its other architecture, not the rest
        put("e.vhd", "entity e is end;\n");
        put("arch.vhd", "architecture x of e is begin end;\n");
        put("rest.vhd", "entity rest is end; architecture x of rest is begin end;\n");
        put("m.v", "module m; endmodule\n");
        lvd::tools::CompileChoices c;
        c.files = {"e.vhd", "arch.vhd", "rest.vhd", "m.v"};
        QVERIFY(f.compile(c) && f.job()->wait());
        w.transcript()->clear();
        QVERIFY(again("work", "e"));
        HAS(s.text(), "arch.vhd");
        QVERIFY2(!s.text().contains("rest.vhd") && !s.text().contains("m.v"), qPrintable(s.text()));
        // in a project: its own way
        put("p.lvdproj", "[project]\nname = p\n[library work]\nfile = rest.vhd\n");
        QVERIFY(w.openProject(s.d.file("p.lvdproj")));
        QVERIFY(again("work", "rest"));
        QVERIFY(w.project()->waitForCompile());
        HAS(s.text(), "Analysed 1 of 1 files.");
        for (const char* n : {"project-settings", "project-test"}) {
            QDialog* d = f.openNamed(n);
            QVERIFY2(d != nullptr, n);
            d->close();
        }
        QVERIFY(f.openNamed("project-options") != nullptr);
    }
};

QTEST_MAIN(TestPaneDetails)
#include "test_pane_details.moc"
