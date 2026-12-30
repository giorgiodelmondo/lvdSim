// SPDX-License-Identifier: GPL-3.0-or-later
// The buttons, lists and fields of the dialogs that a first use does not touch, the compilation that is
// stopped or cannot start, and completion inside quotes, braces and nested commands.
#include "app/compile_dialog.hpp"
#include "app/compile_job.hpp"
#include "app/console_completer.hpp"
#include "app/dialog_parts.hpp"
#include "app/generics_table.hpp"
#include "app/objects_pane.hpp"
#include "app/project_dialogs.hpp"
#include "app/project_session.hpp"
#include "app/start_sim_dialog.hpp"
#include "dialog_answers.hpp"
#include "nvc_test_design.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDropEvent>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QtTest>

using namespace lvd::gui;
using lvd::gui::testing::Answers;
using lvd::gui::testing::findNvc;
using lvd::tools::CompileChoices;
namespace scan = lvd::tools::scan;
namespace proj = lvd::tools::proj;

namespace {

void put(const QString& name, const QByteArray& text) {
    QDir().mkpath(QFileInfo(name).absolutePath());
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(text);
}

struct Folder {
    QTemporaryDir dir;
    QString before = QDir::currentPath();
    Folder() { QDir::setCurrent(dir.path()); }
    ~Folder() { QDir::setCurrent(before); }
    QString file(const QString& n) const { return QDir(dir.path()).absoluteFilePath(n); }
};

lvd::tools::Environment environment() {
    const auto n = findNvc();
    auto e = lvd::tools::discoverEnvironment();
    e.nvc = n.exe.toStdString();
    e.nvcDllDir = n.dllDir.toStdString();
    e.ctx.nvcGlobalArgs = {"-L", n.libDir.toStdString()};
    return e;
}

QPushButton* button(QWidget& w, const QString& text) {
    for (QPushButton* b : w.findChildren<QPushButton*>())
        if (b->text().remove('&') == text)
            return b;
    qWarning("no button %s", qPrintable(text));
    return nullptr;
}

lvd::tools::LibraryInfo library(const char* name, std::initializer_list<const char*> units) {
    lvd::tools::LibraryInfo l;
    l.name = name;
    for (const char* u : units) {
        l.units.push_back({});
        l.units.back().name = u;
    }
    return l;
}

scan::GenericDecl generic(const char* name, const char* type, const char* value, scan::ValueKind kind) {
    scan::GenericDecl g;
    g.name = name;
    g.type = type;
    g.defaultValue = value;
    g.kind = kind;
    return g;
}

} // namespace

class TestDialogDetails : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() { QApplication::setAttribute(Qt::AA_DontUseNativeDialogs); }

    void pathsAndFolders() {
        Folder f;
        QDir().mkpath("in/side");
        put("in/a.sdf", "x");
        PathEdit folder(PathEdit::Kind::Folder, "Choose a folder");
        PathEdit file(PathEdit::Kind::File, "Choose a file");
        PathEdit save(PathEdit::Kind::SaveFile, "Save as");
        file.setBase(f.file("in"));
        save.setText("old.txt");
        LinesEdit lines(true);
        lines.setLines({"first"});
        Answers a({f.file("in"), f.file("in/a.sdf"), f.file("new.txt"), "", f.file("in/side"), ""});
        button(folder, "Browse...")->click();
        QCOMPARE(folder.text(), QString("in")); // below the current folder
        button(file, "Browse...")->click();
        QCOMPARE(file.text(), QString("a.sdf")); // below its own base
        button(save, "Browse...")->click();
        QCOMPARE(save.text(), QString("new.txt"));
        button(save, "Browse...")->click(); // cancelled
        QCOMPARE(save.text(), QString("new.txt"));
        QSignalSpy changed(&lines, &LinesEdit::changed);
        QPushButton* add = lines.findChild<QPushButton*>();
        add->click();
        add->click(); // cancelled
        QCOMPARE(lines.lines(), QStringList({"first", "in/side"}));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(a.seen, QStringList({"Choose a folder", "Choose a file", "Save as", "Save as", "Add folder",
                                      "Add folder"}));
    }

    void genericsByHand() {
        GenericsTable t;
        t.setDeclared({generic("WIDTH", "positive", "8", scan::ValueKind::Integer),
                       generic("DEPTH", "positive", "", scan::ValueKind::Integer)});
        QVERIFY2(t.problem().contains("DEPTH") || !t.problem().isEmpty(), "a value is needed");
        QVERIFY(t.item(1, GenericsTable::ValueColumn)->toolTip().contains("no default"));
        QVERIFY(t.setValue("depth", "4"));
        QCOMPARE(t.problem(), QString());
        QVERIFY(!t.setValue("nobody", "4"));
        QCOMPARE(t.value("nobody"), QString());

        QSignalSpy changed(&t, &GenericsTable::changed);
        t.addRow();
        QCOMPARE(t.rowCount(), 3);
        QCOMPARE(t.problem(), QString()); // an empty row says nothing
        t.item(2, GenericsTable::NameColumn)->setText("EXTRA");
        QVERIFY(t.item(2, GenericsTable::ValueColumn)->toolTip().contains("a name and a value"));
        t.item(2, GenericsTable::ValueColumn)->setText("on");
        QCOMPARE(t.problem(), QString());
        QCOMPARE(t.assignments().size(), 2u);
        // Clear empties a declared one and takes out a row of the user
        const auto before = changed.count();
        t.setCurrentCell(2, 0);
        t.clearCurrent();
        QCOMPARE(t.rowCount(), 2);
        QCOMPARE(changed.count(), before + 1);
        t.setCurrentCell(1, 0);
        t.clearCurrent();
        QCOMPARE(t.rowCount(), 2);
        QCOMPARE(t.value("DEPTH"), QString());
        t.setCurrentCell(-1, -1);
        t.clearCurrent();
        QCOMPARE(t.rowCount(), 2);
        // of another unit: what was given to a generic that is not there any more goes
        QVERIFY(t.setValue("WIDTH", "16"));
        t.setDeclared({generic("DEPTH", "positive", "2", scan::ValueKind::Integer)});
        QCOMPARE(t.rowCount(), 1);
        QVERIFY(t.assignments().empty());
    }

    void startASimulation() {
        Folder f;
        put("max.sdf", "x");
        StartSimDialog::Services s;
        s.libraries = {library("work", {"alu", "tb"}), library("util", {"other"})};
        StartSimDialog d(s);
        QVERIFY(d.settle());
        auto unit = [&](const char* n) { return d.unitList()->findItems(n, Qt::MatchExactly).value(0); };
        unit("alu")->setCheckState(0, Qt::Checked);
        unit("tb")->setCheckState(0, Qt::Checked);
        emit d.unitList()->itemDoubleClicked(unit("tb"), 0);
        QCOMPARE(d.topsEdit()->text(), QString("tb")); // only this one
        QCOMPARE(d.words(), QStringList({"-L", "util", "work.tb"}));

        {
            Answers a({f.file("max.sdf"), ""});
            d.findChild<QPushButton*>("addSdf")->click();
            d.findChild<QPushButton*>("addSdf")->click();
            QCOMPARE(a.seen, QStringList({"SDF file", "SDF file"}));
        }
        QCOMPARE(d.sdfTable()->rowCount(), 1);
        QVERIFY(d.words().join(' ').contains("-sdftyp"));
        QVERIFY(d.words().join(' ').contains("max.sdf"));
        d.sdfTable()->setCurrentCell(0, 1);
        for (QPushButton* b : d.sdfTable()->parentWidget()->findChildren<QPushButton*>())
            if (b->text().remove('&') == "Remove")
                b->click();
        QCOMPARE(d.sdfTable()->rowCount(), 0);
        QCOMPARE(d.words(), QStringList({"-L", "util", "work.tb"}));

        auto* coverage = d.findChild<QGroupBox*>("coverage");
        auto* kinds = d.findChild<CheckList*>("coverageKinds");
        coverage->setChecked(true);
        for (int i = 0; i < kinds->count(); ++i)
            kinds->item(i)->setCheckState(Qt::Unchecked);
        QCOMPARE(d.problem(), QString("Choose at least one kind of coverage."));
        QVERIFY(!d.startButton()->isEnabled());
        d.extraEdit()->setText("-lvdfoo");
        button(d, "Defaults")->click();
        QCOMPARE(d.words(), QStringList({"-L", "util", "work.tb"}));
        QVERIFY(d.startButton()->isEnabled());

        // another library: the units of the first one are no choice any more
        d.libraryCombo()->setCurrentText("util");
        QVERIFY(d.topsEdit()->text().isEmpty());
        QVERIFY(unit("other") != nullptr && unit("tb") == nullptr);
        // libraries that were compiled meanwhile; what was chosen stays while it is there
        d.topsEdit()->setText("other");
        emit d.topsEdit()->textEdited("other");
        d.setLibraries({library("work", {"alu"}), library("util", {"other", "more"})}, {"work"});
        QCOMPARE(d.words(), QStringList({"-L", "work", "util.other"})); // -L as it was chosen
        QVERIFY(unit("more") != nullptr);
        StartSimDialog none((StartSimDialog::Services()));
        QVERIFY2(none.problem().contains("There is no library yet"), qPrintable(none.problem()));
    }

    void compileFiles() {
        Folder f;
        for (const char* n : {"a.vhd", "b.vhd", "c.v"})
            put(n, "-- x\n");
        CompileDialog d;
        d.setLibraries({"work", "util"});
        {
            Answers a({"\"" + f.file("a.vhd") + "\" \"" + f.file("b.vhd") + "\"", ""});
            d.findChild<QPushButton*>("addFiles")->click();
            d.findChild<QPushButton*>("addFiles")->click();
            QCOMPARE(a.seen, QStringList({"Source files", "Source files"}));
        }
        const auto files = [&] {
            QStringList l;
            for (const std::string& s : d.choices().files)
                l << QString::fromStdString(s);
            return l;
        };
        QCOMPARE(files(), QStringList({"a.vhd", "b.vhd"}));
        // dropped from a file manager: files only
        QMimeData mime;
        QDir().mkpath("folder");
        mime.setUrls({QUrl::fromLocalFile(f.file("c.v")), QUrl::fromLocalFile(f.file("folder")),
                      QUrl("http://localhost/x.vhd")});
        QDragEnterEvent enter({5, 5}, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&d, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&d, &drop);
        QCOMPARE(files(), QStringList({"a.vhd", "b.vhd", "c.v"}));
        // up and down
        d.fileList()->clearSelection();
        d.fileList()->item(0)->setSelected(true);
        d.fileList()->item(1)->setSelected(true);
        d.findChild<QPushButton*>("moveUp")->click(); // at the top already
        QCOMPARE(files(), QStringList({"a.vhd", "b.vhd", "c.v"}));
        d.findChild<QPushButton*>("moveDown")->click();
        QCOMPARE(files(), QStringList({"c.v", "a.vhd", "b.vhd"}));
        d.libraryCombo()->setEditText("");
        QCOMPARE(d.problem(), QString("Choose the library to compile into."));
        QVERIFY(!d.compileButton()->isEnabled());
        // what was compiled before comes back
        CompileChoices c;
        c.library = "util";
        c.files = {"b.vhd"};
        c.vhdlStd = "93";
        c.searchLibraries = {"work"};
        d.setEarlier({c});
        QVERIFY(d.earlier()->isEnabled());
        emit d.earlier()->activated(7);
        QCOMPARE(d.choices().library, std::string());
        emit d.earlier()->activated(0);
        QCOMPARE(d.choices(), c);
    }

    void aCompilationThatDoesNotStart() {
        Folder f;
        put("a.vhd", "entity a is end; architecture x of a is begin end;\n");
        CompileJob job;
        QString why;
        CompileChoices c;
        QVERIFY(!job.start(environment(), c, &why));
        QVERIFY(!why.isEmpty());
        QVERIFY(!job.start(environment(), c, nullptr));
        c.files = {"a.vhd"};
        c.extraVcom = {"-work"}; // without its value
        why.clear();
        QVERIFY(!job.start(environment(), c, &why));
        QVERIFY2(why.contains("no VHDL source files given"), qPrintable(why)); // it took the file for it
        QVERIFY(!job.running());
        c.extraVcom.clear();
        job.cancel(); // nothing to stop
        // no nvc
        c.library = "work";
        QString said;
        connect(&job, &CompileJob::output, &job, [&](const QString& t) { said += t; });
        QSignalSpy finished(&job, &CompileJob::finished);
        auto e = environment();
        e.nvc = f.file("no/nvc").toStdString();
        QVERIFY(job.start(e, c, &why));
        QVERIFY(job.wait());
        QVERIFY2(said.contains("** Error: cannot run nvc ("), qPrintable(said));
        QCOMPARE(finished.count(), 1);
        QVERIFY(!job.succeeded());
    }

    void aCompilationThatIsStopped() {
        if (!findNvc().found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        Folder f;
        put("a.vhd", "entity a is end; architecture x of a is begin end;\n");
        CompileChoices c;
        c.files = {"a.vhd"};
        QString why, said;
        {
            CompileJob job;
            connect(&job, &CompileJob::output, &job, [&](const QString& t) { said += t; });
            QVERIFY(job.start(environment(), c, &why));
            QVERIFY(job.running());
            QVERIFY(!job.start(environment(), c, &why));
            QCOMPARE(why, QString("a compilation is running"));
            job.cancel();
            QVERIFY(!job.running());
            QVERIFY(!job.succeeded());
            QVERIFY(said.contains("** Compilation stopped"));
            // and again, with a log file and a word that nvc has no use for
            c.extraVcom = {"-l", "vcom.log", "-lvdnothing"};
            if (!job.start(environment(), c, &why)) {
                c.extraVcom = {"-l", "vcom.log"};
                QVERIFY2(job.start(environment(), c, &why), qPrintable(why));
            }
            QVERIFY(job.wait());
            QVERIFY2(job.succeeded(), qPrintable(said));
            QVERIFY(QFileInfo::exists("vcom.log"));
            // a log that cannot be written does not make it fail
            QDir().mkpath("logs");
            c.extraVcom = {"-l", "logs"};
            QVERIFY(job.start(environment(), c, &why));
            QVERIFY(job.wait());
            QVERIFY(job.succeeded());
            QVERIFY2(said.contains("** Warning: cannot write"), qPrintable(said));
            QVERIFY(job.start(environment(), c, &why));
            // destroyed while it runs: the process ends with it
        }
    }

    void optionsOfAProject() {
        Folder f;
        put("a.vhd", "entity a is generic (N : integer := 1); end; architecture x of a is begin end;\n"
                     "configuration c of a is for x end for; end;\n");
        put("m.v", "module m #(parameter W = 4) (); endmodule\n");
        put("p.lvdproj", "[project]\nname = p\nmap = vendor libs/vendor\n[library lib]\nfile = a.vhd\n"
                         "file = m.v sv\n[test t]\ntop = a\n");
        ProjectSession s(environment());
        QVERIFY2(s.open("p.lvdproj"), qPrintable(s.lastError()));

        FileOptionsDialog files(&s, {{0, 0}, {0, 1}});
        QVERIFY(files.language()->currentText() != files.language()->itemText(0)); // they differ
        files.defines()->setLines({"=5"});
        QVERIFY(files.problem().contains("=5"));
        files.okButton()->click();
        QVERIFY(!files.result());
        files.defines()->setLines({});
        files.language()->setCurrentIndex(1);
        files.okButton()->click();
        QCOMPARE(files.result(), int(QDialog::Accepted));
        QVERIFY(s.project().libraries[0].files[0].language.has_value());
        QCOMPARE(s.project().libraries[0].files[0].language, s.project().libraries[0].files[1].language);

        ProjectLibraryDialog lib(&s, -1);
        lib.nameEdit()->setText("two words");
        QVERIFY(lib.problem().contains("The name of a library has"));

        // the unit is looked for in the only library there is; a configuration has the generics of its entity
        TestDialog test(&s, 0);
        QVERIFY(test.generics()->value("N").isEmpty());
        QCOMPARE(test.generics()->rowCount(), 1);
        test.top()->setEditText("c");
        QCOMPARE(test.generics()->rowCount(), 1);
        test.top()->setEditText("m");
        QCOMPARE(test.generics()->rowCount(), 1);
        QVERIFY(!test.generics()->setValue("W", "5")); // of a Verilog module: shown only

        ProjectSettingsDialog p(&s);
        QCOMPARE(p.mappings()->lines(), QStringList{"vendor libs/vendor"});
        auto* kinds = p.findChild<CheckList*>("kinds");
        p.coverage()->setChecked(true);
        const QStringList all = kinds->allNames();
        QVERIFY(all.size() > 2);
        kinds->setChecked({});
        QCOMPARE(p.problem(), QString("Choose at least one kind of coverage."));
        kinds->setChecked({all[0], all[1]});
        QCOMPARE(QString::fromStdString(p.settings().coverageKinds), all[0] + ',' + all[1]);
        QCOMPARE(p.problem(), QString());
    }

    void completionInsideOtherWords() {
        Folder f;
        for (const char* n : {"deep dir/x.vhd", "tb.vhd", "top.v", "init.mem", "notes.md"})
            put(n, "x");
        ConsoleCompleter c;
        c.setWorkingDir(f.dir.path());
        const auto of = [&](const QString& t) { return c.complete(t, int(t.size())); };
        QCOMPARE(of("bp t").candidates, QStringList({"tb.vhd", "top.v"}));
        QCOMPARE(of("vlog t").candidates, QStringList{"top.v"});
        QCOMPARE(of("vcom t").candidates, QStringList{"tb.vhd"});
        QVERIFY(of("vcom nowhere/t").candidates.isEmpty());
        // a command inside brackets, after a finished one, after quotes and braces
        QVERIFY(of("puts [exam").candidates.contains("examine"));
        QCOMPARE(of("puts [exam").start, 6);
        QVERIFY(of("puts [now] ; exam").candidates.contains("examine"));
        QVERIFY(of("puts \"a [b\" ; exam").kind == Completion::Kind::Command);
        QVERIFY(of("when {{a} b} {ru").kind != Completion::Kind::Path);
        QCOMPARE(of("vcom a\\ b tb").candidates, QStringList{"tb.vhd"});
        QVERIFY(of("add memory -ra").candidates.contains("-radix"));
        QCOMPARE(of("add wa").candidates, QStringList{"wave"});
        const Completion none = of("frobnicate xyz");
        QCOMPARE(none.commonPrefix(), none.prefix);
        // a large folder is not listed as a whole
        for (int i = 0; i < 510; ++i)
            put(QStringLiteral("many/f%1.vhd").arg(i), {});
        QCOMPARE(of("vcom many/").candidates.size(), 500);
    }

    void columnsAndKindsOfTheObjects() {
        ObjectsPane o;
        o.resize(600, 400);
        o.show();
        QSignalSpy settings(&o, &ObjectsPane::viewSettingsChanged);
        const auto entry = [&](const QString& text) -> QAction* {
            for (QToolButton* b : o.findChildren<QToolButton*>())
                if (b->menu() != nullptr)
                    for (QAction* a : b->menu()->actions())
                        if (a->text().remove('&') == text)
                            return a;
            return nullptr;
        };
        QVERIFY(entry("All") != nullptr);
        QAction* kind = entry("All")->associatedObjects().isEmpty() ? nullptr : [&] {
            for (QObject* m : entry("All")->associatedObjects())
                if (auto* menu = qobject_cast<QMenu*>(m))
                    return menu->actions().first();
            return static_cast<QAction*>(nullptr);
        }();
        QVERIFY(kind != nullptr && kind->isChecked());
        kind->trigger();
        QCOMPARE(o.kindFilter(), unsigned(ObjectsPane::kAllKinds) & ~kind->data().toUInt());
        kind->trigger();
        QCOMPARE(o.kindFilter(), unsigned(ObjectsPane::kAllKinds));
        kind->trigger();
        entry("All")->trigger();
        QCOMPARE(o.kindFilter(), unsigned(ObjectsPane::kAllKinds));
        QVERIFY(kind->isChecked());
        QCOMPARE(settings.count(), 4);
        o.setColumnShown(ObjectsPane::kNameColumn, false); // the names always stay
        QVERIFY(o.columnShown(ObjectsPane::kNameColumn));
        QAction* hex = nullptr;
        for (QToolButton* b : o.findChildren<QToolButton*>())
            if (b->menu() != nullptr)
                for (QAction* a : b->menu()->actions())
                    if (a->data().toInt() == int(lvd::wave::Radix::Hex) && a->actionGroup() != nullptr)
                        hex = a;
        QVERIFY(hex != nullptr);
        hex->trigger();
        QCOMPARE(o.radix(), lvd::wave::Radix::Hex);
        QCOMPARE(settings.count(), 5);

        // objects the waveform does not have, sorted by value while the values change
        o.setLiveObjects(true);
        o.sortBy(ObjectsPane::kValueColumn, Qt::DescendingOrder);
        QCOMPARE(o.viewSettings().value("descending").toBool(), true);
        QVERIFY(o.setRegionValues("/nowhere", {}));
        QCOMPARE(o.itemOfObject("/nobody"), nullptr);
        QCOMPARE(o.shellPathOf(nullptr), QString());
    }
};

QTEST_MAIN(TestDialogDetails)
#include "test_dialog_details.moc"
