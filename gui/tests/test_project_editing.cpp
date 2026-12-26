// SPDX-License-Identifier: GPL-3.0-or-later
// Editing a project in the GUI: files, libraries, tests and settings through the dialogs; saving keeps
// comments and unknown keys; a file changed on disk is noticed and never overwritten silently; and a test
// made in the dialog runs with the real nvc, in a folder with spaces and accented letters.
#include "app/dialog_parts.hpp"
#include "app/generics_table.hpp"
#include "app/project_dialogs.hpp"
#include "app/project_pane.hpp"
#include "app/project_session.hpp"
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "dialog_checks.hpp"
#include "nvc_test_design.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTreeWidget>
#include <QtTest>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <csignal>
#include <sys/resource.h>
#include <unistd.h>
#endif

using namespace lvd::gui;
using lvd::gui::testing::findNvc;
namespace proj = lvd::tools::proj;

namespace {

const char* kProject = "# the demo project\n"
                       "[project]\n"
                       "name = demo\n"
                       "colour = blue\n"
                       "\n"
                       "# utilities\n"
                       "[library util]\n"
                       "file = src/pkg.vhd\n"
                       "\n"
                       "[library work]\n"
                       "# the bench is last\n"
                       "file = src/a.vhd\n"
                       "file = src/b.sv define=X=1\n"
                       "file = \"src/my bench.vhd\"\n"
                       "\n"
                       "# quick check\n"
                       "[test smoke]\n"
                       "top = util.x work.tb\n"
                       "owner = me\n";

void put(const QString& file, const QByteArray& text) {
    QDir().mkpath(QFileInfo(file).absolutePath());
    QFile f(file);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(text);
}

QByteArray get(const QString& file) {
    QFile f(file);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

lvd::tools::Environment environment() {
    const auto n = findNvc();
    lvd::tools::Environment e = lvd::tools::discoverEnvironment();
    e.nvc = n.exe.toStdString();
    e.nvcDllDir = n.dllDir.toStdString();
    e.ctx.nvcGlobalArgs = {"-L", n.libDir.toStdString()};
    return e;
}

/// A project in `<temporary>/prova è`.
struct Demo {
    QTemporaryDir dir;
    QString root = dir.path() + QStringLiteral("/prova \u00e8");
    QString file = root + "/demo.lvdproj";
    QString before = QDir::currentPath();
    Demo() {
        put(root + "/src/pkg.vhd", "package pkg is constant K : integer := 3; end package;\n");
        put(root + "/src/a.vhd", "entity a is end; architecture r of a is begin end;\n");
        put(root + "/src/b.sv", "module b; endmodule\n");
        put(root + "/src/my bench.vhd",
            "entity tb is generic (TITLE : string := \"none\"; N : integer := 1; SEED : natural := 0); end;\n"
            "architecture r of tb is begin\n  process begin\n"
            "    report \"<\" & TITLE & \"|\" & integer'image(N) & \"|\" & integer'image(SEED) & \">\";\n"
            "    wait;\n  end process;\nend;\n");
        put(file, kProject);
    }
    ~Demo() { QDir::setCurrent(before); }
};

template <class T>
T* asDialog(QDialog* d) {
    return qobject_cast<T*>(d);
}

const proj::SourceFile& fileOf(const ProjectSession& s, int l, int f) {
    return s.project().libraries[static_cast<std::size_t>(l)].files[static_cast<std::size_t>(f)];
}

} // namespace

class TestProjectEditing : public QObject {
    Q_OBJECT
private slots:
    void optionsOfOneAndOfSeveralFiles() {
        Demo d;
        ProjectSession s(environment());
        ProjectPane pane(&s);
        QVERIFY(s.open(d.file));
        QVERIFY(pane.selectFile(1, 0));
        auto* one = asDialog<FileOptionsDialog>(pane.editSelected());
        QVERIFY(one != nullptr);
        one->standard()->setCurrentIndex(1); // VHDL-1993
        one->relaxed()->setChecked(true);
        one->okButton()->click();
        QCOMPARE(fileOf(s, 1, 0).vhdl, std::string("93"));
        QVERIFY(fileOf(s, 1, 0).relaxed);

        // all files of work: what differs stays as it is, what is changed goes to every file
        QVERIFY(pane.selectFile(1, 0));
        pane.tree()->topLevelItem(1)->child(1)->setSelected(true);
        pane.tree()->topLevelItem(1)->child(2)->setSelected(true);
        QCOMPARE(pane.selectedFiles().size(), 3);
        QVERIFY(!pane.action("moveUp")->isEnabled());
        auto* all = asDialog<FileOptionsDialog>(pane.editSelected());
        QVERIFY(all->standard()->currentText().contains("different"));
        QCOMPARE(all->relaxed()->checkState(), Qt::PartiallyChecked);
        all->includeFolders()->setLines({"src/my inc"});
        all->okButton()->click();
        QCOMPARE(fileOf(s, 1, 0).vhdl, std::string("93"));
        QCOMPARE(fileOf(s, 1, 2).vhdl, std::string());
        QCOMPARE(fileOf(s, 1, 1).defines, std::vector<std::string>{"X=1"});
        for (int f = 0; f < 3; ++f)
            QCOMPARE(fileOf(s, 1, f).incdirs, std::vector<std::string>{"src/my inc"});

        QVERIFY(s.save());
        const QByteArray text = get(d.file);
        QVERIFY2(
            text.startsWith("# the demo project\n[project]\nname = demo\ncolour = blue\n\n# utilities\n"),
            text.constData());
        QVERIFY2(text.contains("# the bench is last\nfile = src/a.vhd vhdl=93 relaxed"), text.constData());
        QVERIFY(text.contains("# quick check\n[test smoke]\ntop = util.x work.tb\nowner = me\n"));
        QVERIFY(s.reload());
        QCOMPARE(fileOf(s, 1, 2).incdirs, std::vector<std::string>{"src/my inc"});
    }

    void librariesAreRenamedMovedAndRemoved() {
        Demo d;
        ProjectSession s(environment());
        ProjectPane pane(&s);
        QVERIFY(s.open(d.file));
        QVERIFY(pane.selectLibrary(0));
        auto* lib = asDialog<ProjectLibraryDialog>(pane.editSelected());
        lib->nameEdit()->setText("work");
        QVERIFY(!lib->okButton()->isEnabled()); // there is one
        lib->nameEdit()->setText("common");
        lib->folder()->setText("libs/my common");
        lib->okButton()->click();
        QCOMPARE(s.project().tests[0].top, std::string("common.x work.tb"));
        pane.action("moveDown")->trigger();
        QCOMPARE(s.project().libraries[1].name, std::string("common"));
        QCOMPARE(pane.selectedLibrary(), 1);
        auto* added = asDialog<ProjectLibraryDialog>(pane.addLibraryDialog());
        added->nameEdit()->setText("more");
        added->okButton()->click();
        QCOMPARE(s.project().libraries.size(), std::size_t(3));

        QVERIFY(pane.selectLibrary(1));
        bool answer = false;
        QString asked;
        pane.setQuestion([&](const QString& t) {
            asked = t;
            return answer;
        });
        pane.action("removeItem")->trigger();
        QVERIFY(asked.contains("common"));
        QCOMPARE(s.project().libraries.size(), std::size_t(3));
        answer = true;
        pane.action("removeItem")->trigger();
        QCOMPARE(s.project().libraries.size(), std::size_t(2));
        QVERIFY(QFileInfo::exists(d.root + "/src/pkg.vhd"));
        QVERIFY(s.save());
        const QByteArray text = get(d.file);
        QVERIFY2(!text.contains("pkg.vhd") && !text.contains("# utilities"), text.constData());
        QVERIFY(text.contains("[library more]"));
    }

    void settingsOfTheProject() {
        Demo d;
        ProjectSession s(environment());
        ProjectPane pane(&s);
        QVERIFY(s.open(d.file));
        const proj::Settings before = s.project().settings;
        auto* p = asDialog<ProjectSettingsDialog>(pane.projectSettingsDialog());
        const proj::Settings same = p->settings(); // opened and accepted: nothing changes
        QCOMPARE(same.coverageKinds, before.coverageKinds);
        QCOMPARE(same.libraryRoot, before.libraryRoot);
        QCOMPARE(same.extra, before.extra);
        p->standard()->setCurrentIndex(3);
        p->timeout()->setValue(33);
        p->mappings()->setLines({"vendor"});
        QVERIFY(!p->okButton()->isEnabled());
        p->mappings()->setLines({"vendor D:/some where/lib"});
        p->coverage()->setChecked(true);
        p->okButton()->click();
        QVERIFY(s.save() && s.reload());
        QCOMPARE(s.project().settings.vhdl, std::string("19"));
        QCOMPARE(s.project().settings.timeoutSec, 33);
        QCOMPARE(s.project().settings.mappings.at(0).second, std::string("D:/some where/lib"));
        QVERIFY(s.project().settings.coverage);
        QVERIFY(get(d.file).contains("colour = blue"));
    }

    void testsAreCheckedAndSaved() {
        Demo d;
        ProjectSession s(environment());
        ProjectPane pane(&s);
        QVERIFY(s.open(d.file));
        auto* t = asDialog<TestDialog>(pane.addTestDialog());
        QVERIFY(!t->okButton()->isEnabled());
        QVERIFY(t->top()->findText("work.tb") >= 0);
        QVERIFY(t->top()->findText("work.b") >= 0);
        t->nameEdit()->setText("smoke");
        t->top()->setEditText("work.tb");
        QTRY_COMPARE(t->generics()->rowCount(), 3);
        QVERIFY(t->problem().contains("already"));
        t->nameEdit()->setText("two");
        QCOMPARE(t->problem(), QString());
        t->generics()->setValue("N", "x");
        QVERIFY(t->problem().startsWith("N"));
        t->generics()->setValue("N", "-4");
        t->generics()->setValue("TITLE", "say \"hi\"  there");
        t->seeds()->setText("1 5-7 x");
        QVERIFY(t->problem().contains("Seeds"));
        t->seeds()->setText("1, 5-7");
        t->seedGeneric()->setText("SEED");
        t->expect()->setText("(");
        QVERIFY(t->problem().contains("regular expression"));
        t->expect()->setText("hi");
        t->stopTime()->setText("5 light years");
        QVERIFY(t->problem().contains("stop time"));
        t->stopTime()->setText("5 us");
        t->script()->setText("no.do");
        QVERIFY(t->problem().contains("no.do"));
        t->script()->setText("");
        t->timeout()->setValue(20);
        t->okButton()->click();
        QCOMPARE(s.project().tests.size(), std::size_t(2));
        QVERIFY(s.save() && s.reload());
        const proj::Test saved = s.project().tests[1];
        QCOMPARE(saved.generics, (std::vector<std::string>{"TITLE=\"say \"\"hi\"\"  there\"", "N=-4"}));
        QCOMPARE(saved.seeds, (std::vector<std::uint64_t>{1, 5, 6, 7}));
        QCOMPARE(saved.timeoutSec, 20);

        // opened again it shows the same and an accepted dialog changes nothing
        QVERIFY(pane.selectTest("two"));
        auto* again = asDialog<TestDialog>(pane.editSelected());
        QCOMPARE(again->generics()->value("TITLE"), QString("say \"hi\"  there"));
        again->okButton()->click();
        const QByteArray text = get(d.file);
        QVERIFY(s.save());
        QCOMPARE(get(d.file), text);
        QVERIFY(pane.selectTest("two"));
        pane.action("moveUp")->trigger();
        QCOMPARE(s.project().tests[0].name, std::string("two"));
        QCOMPARE(pane.selectedTest(), QString("two"));
        // the unknown key of the other test is kept through its dialog
        QVERIFY(pane.selectTest("smoke"));
        auto* other = asDialog<TestDialog>(pane.editSelected());
        other->timeout()->setValue(9);
        other->okButton()->click();
        QVERIFY(s.save());
        QVERIFY(get(d.file).contains("owner = me"));
    }

    void keyboardAndSmallScreens() {
        Demo d;
        ProjectSession s(environment());
        ProjectPane pane(&s);
        QVERIFY(s.open(d.file));
        QVERIFY(pane.selectFile(1, 0));
        for (int i = 0; i < 4; ++i) { // one at a time: they are modal
            QDialog* x = i == 0   ? pane.editSelected()
                         : i == 1 ? pane.addLibraryDialog()
                         : i == 2 ? pane.addTestDialog()
                                  : pane.projectSettingsDialog();
            x->resize(480, 360);
            QVERIFY2(x->width() <= 640 && x->height() <= 420,
                     qPrintable(QString("%1 %2x%3").arg(x->windowTitle()).arg(x->width()).arg(x->height())));
            QVERIFY(QTest::qWaitForWindowActive(x));
            const QStringList twice = lvd::gui::testing::doubleMnemonics(*x, nullptr);
            QVERIFY2(twice.isEmpty(), qPrintable(x->windowTitle() + ": " + twice.join("; ")));
            if (x->focusWidget() == nullptr)
                QTest::keyClick(x, Qt::Key_Tab);
            QString why;
            QVERIFY2(lvd::gui::testing::tabReachesEverything(*x, &why),
                     qPrintable(x->windowTitle() + ": " + why));
            x->close();
        }
    }

    void aFileChangedOnDiskIsNoticed() {
        Demo d;
        ProjectSession s(environment());
        ProjectPane pane(&s);
        QVERIFY(s.open(d.file));
        QVERIFY(!pane.diskBar()->isVisibleTo(&pane));
        put(d.file, QByteArray(kProject) + "[test extern]\ntop = work.a\n");
        QTRY_VERIFY(pane.diskBar()->isVisibleTo(&pane));
        pane.diskBar()->findChild<QPushButton*>("diskReload")->click();
        QVERIFY(!pane.diskBar()->isVisibleTo(&pane));
        QCOMPARE(s.project().tests.size(), std::size_t(2));

        // with changes of our own: save refuses and writes nothing
        QVERIFY(s.addLibrary("mine"));
        const QByteArray theirs = QByteArray(kProject) + "# theirs\n";
        put(d.file, theirs);
        QVERIFY(!s.save());
        QVERIFY2(s.lastError().contains("another program"), qPrintable(s.lastError()));
        QCOMPARE(get(d.file), theirs);
        QVERIFY(s.modified());
        QTRY_VERIFY(pane.diskBar()->isVisibleTo(&pane));
        pane.diskBar()->findChild<QPushButton*>("diskKeep")->click();
        QVERIFY(!pane.diskBar()->isVisibleTo(&pane));
        QVERIFY(s.save());
        QVERIFY(get(d.file).contains("[library mine]") && !get(d.file).contains("# theirs"));

        // a broken file is not taken over
        put(d.file, "[project\nname\n");
        QVERIFY(!s.reload());
        QVERIFY(s.isOpen());
        QVERIFY(s.project().findLibrary("mine") != nullptr);
        // an editor that replaces the file, and one that puts the old text back
        QTRY_VERIFY(pane.diskBar()->isVisibleTo(&pane));
        QVERIFY(s.save(true));
        QTRY_VERIFY(!pane.diskBar()->isVisibleTo(&pane));
        const QByteArray ours = get(d.file);
        QFile::remove(d.file);
        put(d.file, "[project]\nname = z\n");
        QTRY_VERIFY(pane.diskBar()->isVisibleTo(&pane));
        put(d.file, ours);
        QTRY_VERIFY(!pane.diskBar()->isVisibleTo(&pane));
        QVERIFY(s.save());
    }

#ifdef Q_OS_WIN
    void savingWhileAnotherProgramReadsTheFile() {
        Demo d;
        ProjectSession s(environment());
        QVERIFY(s.open(d.file));
        QVERIFY(s.addLibrary("x"));
        const auto hold = [&](DWORD share) {
            return CreateFileW(reinterpret_cast<const wchar_t*>(d.file.utf16()), GENERIC_READ, share, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        };
        // Nobody may write: the save fails, and nothing has changed.
        HANDLE h = hold(FILE_SHARE_READ);
        QVERIFY(h != INVALID_HANDLE_VALUE);
        QVERIFY(!s.save());
        QVERIFY(s.modified());
        QVERIFY(!s.lastError().isEmpty());
        QCOMPARE(get(d.file), QByteArray(kProject));
        CloseHandle(h);
        // It cannot be replaced, but written: as long as the other program likes.
        h = hold(FILE_SHARE_READ | FILE_SHARE_WRITE);
        QVERIFY(h != INVALID_HANDLE_VALUE);
        QVERIFY2(s.save(), qPrintable(s.lastError()));
        QVERIFY(!s.modified());
        QVERIFY(get(d.file).contains("[library x]"));
        QVERIFY(s.removeLibrary(static_cast<int>(s.project().libraries.size()) - 1)); // shorter again
        QVERIFY(s.save());
        QCOMPARE(get(d.file), QByteArray(kProject));
        CloseHandle(h);
        QCOMPARE(QDir(d.root).entryList(QDir::Files), QStringList{"demo.lvdproj"}); // no copies left
    }
#endif

#ifdef Q_OS_UNIX
    void savingInAFolderThatCannotBeWritten() {
        if (geteuid() == 0)
            QSKIP("root can write everywhere");
        Demo d;
        ProjectSession s(environment());
        QVERIFY(s.open(d.file));
        QVERIFY(s.addLibrary("x"));
        const auto folder = [&](bool writable) {
            QFile::setPermissions(d.root,
                                  QFileDevice::ReadOwner | QFileDevice::ExeOwner |
                                      (writable ? QFileDevice::WriteOwner : QFileDevice::Permissions()));
        };
        folder(false);
        // The disk is full in the middle of it: the old content is there again.
        struct rlimit was {};
        getrlimit(RLIMIT_FSIZE, &was);
        struct rlimit small = was;
        small.rlim_cur = qstrlen(kProject) + 4;
        const auto handler = std::signal(SIGXFSZ, SIG_IGN);
        setrlimit(RLIMIT_FSIZE, &small);
        const bool saved = s.save();
        setrlimit(RLIMIT_FSIZE, &was);
        std::signal(SIGXFSZ, handler);
        const QByteArray after = get(d.file);
        const bool again = s.save();
        folder(true);
        QVERIFY(!saved);
        QCOMPARE(after, QByteArray(kProject));
        QVERIFY2(again, qPrintable(s.lastError()));
        QVERIFY(get(d.file).contains("[library x]"));
    }
#endif

    void savingAsThatFailsChangesNothing() {
        Demo d;
        ProjectSession s(environment());
        QVERIFY(s.open(d.file));
        QVERIFY(s.addLibrary("x"));
        const std::string before = proj::writeProject(s.project());
        QVERIFY(!s.saveAs(d.root + "/no/such/folder/q.lvdproj"));
        QVERIFY(!s.lastError().isEmpty());
        QCOMPARE(QFileInfo(s.path()), QFileInfo(d.file));
        QCOMPARE(QDir(s.dir()), QDir(d.root));
        QCOMPARE(proj::writeProject(s.project()), before);
        QVERIFY(s.modified());
        QVERIFY(s.save());
        QVERIFY(get(d.file).contains("[library x]"));
    }

    void savingAsInAnotherFolderRewritesThePaths() {
        Demo d;
        put(d.file, QByteArray(kProject).replace(
                        "colour = blue\n", "colour = blue\nlibrary_folder = vendor\nmap = ip libs/ip\n"));
        ProjectSession s(environment());
        QVERIFY(s.open(d.file));
        const QString copy = QFileInfo(d.file).absolutePath() + "/other/copy.lvdproj";
        QVERIFY(QDir().mkpath(QFileInfo(copy).absolutePath()));
        QVERIFY(s.saveAs(copy));
        const QByteArray t = get(copy);
        for (const char* line : {"library_folder = ../vendor\n", "map = ip ../libs/ip\n",
                                 "file = ../src/a.vhd\n", "# the bench is last\n", "colour = blue\n"})
            QVERIFY2(t.contains(line), t.constData());
    }

    void aNewProjectFromTheDialogsRuns() {
        if (!findNvc().found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        Demo d;
        SimWindow w(environment(), d.root + "/s.ini");
        w.setDialogsEnabled(false);
        QVERIFY(w.project()->create(d.root + QStringLiteral("/nuovo \u00f9.lvdproj")));
        QVERIFY(w.openProject(w.project()->path()));
        QCOMPARE(w.recentProjects().size(), 1);
        QCOMPARE(w.project()->addFiles(0, {d.root + "/src/my bench.vhd"}), 1);
        auto* t = asDialog<TestDialog>(w.projectPane()->addTestDialog());
        t->nameEdit()->setText("words");
        t->top()->setEditText("work.tb");
        QTRY_COMPARE(t->generics()->rowCount(), 3);
        t->generics()->setValue("TITLE", "two \"quoted\" words");
        t->generics()->setValue("N", "-7");
        t->seeds()->setText("3-4");
        t->seedGeneric()->setText("SEED");
        t->expect()->setText("<two .quoted. words\\|-7\\|[34]>");
        t->okButton()->click();
        QVERIFY(w.project()->save());

        QVERIFY2(w.project()->runRegression(), qPrintable(w.project()->lastError()));
        QVERIFY(w.project()->waitForRegression());
        QVERIFY2(w.transcript()->text().contains("Regression: 2 of 2 passed"),
                 qPrintable(w.transcript()->text()));
        QVERIFY(w.simulateTest("words")); // the same values in the window
        QVERIFY(w.project()->waitForCompile());
        QTRY_VERIFY(w.simulationRunning());
        QVERIFY(w.waitUntilIdle());
        w.sendCommand("run 1 ns");
        QVERIFY(w.waitUntilIdle());
        QVERIFY2(w.transcript()->text().contains("<two \"quoted\" words|-7|3>"),
                 qPrintable(w.transcript()->text()));
    }
};

QTEST_MAIN(TestProjectEditing)
#include "test_project_editing.moc"
