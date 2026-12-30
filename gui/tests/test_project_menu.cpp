// SPDX-License-Identifier: GPL-3.0-or-later
// The Project menu used as a person does: the file dialogs are answered, questions get a chosen button.
#include "app/project_session.hpp"
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "nvc_test_design.hpp"

#include <QAbstractButton>
#include <QApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QtTest>

using namespace lvd::gui;

namespace {

const char* kSource = R"(
entity tb is end;
architecture a of tb is
begin
  process begin
    wait for 10 ns;
    report "done tb";
    wait;
  end process;
end;
)";

/// Answers the dialogs in the order given: a file name for a file dialog, the text of a button for a
/// question. "" cancels.
class Answers {
public:
    explicit Answers(QStringList answers)
        : answers_(std::move(answers)) {
        QObject::connect(&timer_, &QTimer::timeout, [this] {
            QWidget* m = QApplication::activeModalWidget();
            if (m == nullptr || m == last_)
                return;
            last_ = m;
            const QString a = answers_.isEmpty() ? QString() : answers_.takeFirst();
            auto* d = qobject_cast<QDialog*>(m);
            if (d == nullptr)
                return;
            seen << d->windowTitle();
            if (a.isEmpty()) {
                d->reject();
            } else if (auto* f = qobject_cast<QFileDialog*>(d)) {
                f->findChild<QLineEdit*>("fileNameEdit")->setText(a);
                // Through the button, as a click does it.
                f->findChild<QDialogButtonBox*>()
                    ->button(f->acceptMode() == QFileDialog::AcceptSave ? QDialogButtonBox::Save
                                                                        : QDialogButtonBox::Open)
                    ->click();
            } else {
                for (QAbstractButton* b : d->findChildren<QAbstractButton*>())
                    if (b->text().remove('&') == a) {
                        b->click();
                        return;
                    }
                seen << "no button " + a;
                d->reject();
            }
        });
        timer_.start(5);
    }
    qsizetype left() const { return answers_.size(); }
    QStringList seen;

private:
    QStringList answers_;
    QTimer timer_;
    QPointer<QWidget> last_; // the next dialog can have the same address
};

void put(const QString& name, const QByteArray& text) {
    QFile f(name);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}

/// Opens the menu, which sets what is enabled, and triggers the entry with this text.
bool choose(SimWindow& w, const QString& text) {
    auto* menu = w.findChild<QMenu*>("projectMenu");
    emit menu->aboutToShow();
    for (QAction* a : menu->actions())
        if (a->text().remove('&') == text) {
            if (!a->isEnabled())
                return false;
            a->trigger();
            return true;
        }
    return false;
}

} // namespace

class TestProjectMenu : public QObject {
    Q_OBJECT
private slots:
    void newImportSaveAndClose() {
        testing::AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare(kSource, "tb.vhd"));
        SimWindow w(d.environment(), d.file("settings.ini"));
        w.show();

        for (const char* entry : {"Save project", "Save project as...", "Close project", "Compile all",
                                  "Compile out-of-date", "Run regression", "Rerun failed tests"})
            QVERIFY2(!choose(w, entry), entry); // nothing is open
        {
            Answers a({d.file("one.lvdproj")});
            QVERIFY(choose(w, "New project..."));
            QCOMPARE(a.seen, QStringList{"New project"});
        }
        QVERIFY(w.project()->isOpen());
        QVERIFY(QFileInfo::exists(d.file("one.lvdproj")));

        // A change, and each of the three answers to the question.
        QVERIFY(w.project()->addLibrary("extra"));
        QVERIFY(w.project()->modified());
        {
            Answers a({"Cancel"});
            QVERIFY(choose(w, "Close project"));
            QCOMPARE(a.left(), 0);
        }
        QVERIFY(w.project()->isOpen());
        QVERIFY(w.project()->modified());
        QVERIFY(choose(w, "Save project"));
        QVERIFY(!w.project()->modified());
        QVERIFY(w.project()->addLibrary("lost"));
        {
            Answers a({"Discard"});
            QVERIFY(choose(w, "Close project"));
            QCOMPARE(a.left(), 0);
        }
        QVERIFY(!w.project()->isOpen());
        QFile f(d.file("one.lvdproj"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray text = f.readAll();
        QVERIFY(text.contains("extra"));
        QVERIFY(!text.contains("lost"));
        f.close();

        // Import a compile script; the new project is analysed and its file is in the recent ones.
        put("build.do", "vlib work\nvcom -2008 tb.vhd\nvsim work.tb\n");
        {
            Answers a({d.file("build.do"), d.file("two.lvdproj")});
            QVERIFY(choose(w, "Import compile script (.do)..."));
            QCOMPARE(a.seen, (QStringList{"Import compile script", "Save the new project as"}));
        }
        QVERIFY2(w.project()->isOpen(), qPrintable(w.transcript()->text()));
        QCOMPARE(w.project()->project().fileCount(), 1);
        QVERIFY(choose(w, "Compile all"));
        QVERIFY(w.project()->waitForCompile());
        QVERIFY(choose(w, "Compile out-of-date"));
        QVERIFY(w.project()->waitForCompile());
        QVERIFY(choose(w, "Run regression"));
        QVERIFY(w.project()->waitForRegression());
        {
            Answers a({}); // no test failed: a message
            QVERIFY(choose(w, "Rerun failed tests"));
            QCOMPARE(a.seen.size(), 1);
        }
        {
            Answers a({d.file("three.lvdproj")});
            QVERIFY(choose(w, "Save project as..."));
            QCOMPARE(a.left(), 0);
        }
        QVERIFY(QFileInfo::exists(d.file("three.lvdproj")));
        QCOMPARE(QFileInfo(w.project()->path()).fileName(), QString("three.lvdproj"));

        auto* recent = w.findChild<QMenu*>("recentProjects");
        emit recent->aboutToShow();
        QCOMPARE(recent->actions().size(), 3);
        recent->actions().last()->trigger(); // the oldest: one.lvdproj
        QCOMPARE(QFileInfo(w.project()->path()).fileName(), QString("one.lvdproj"));
        {
            Answers a({d.file("two.lvdproj")});
            QVERIFY(choose(w, "Open project..."));
            QCOMPARE(a.seen, QStringList{"Open project"});
        }
        QCOMPARE(QFileInfo(w.project()->path()).fileName(), QString("two.lvdproj"));
    }

    void aProjectChangedByAnotherProgram() {
        testing::AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare(kSource, "tb.vhd"));
        SimWindow w(d.environment(), d.file("settings.ini"));
        w.show();
        put("p.lvdproj", "[project]\nname = p\n[library work]\nfile = tb.vhd\n");
        QVERIFY(w.openProject(d.file("p.lvdproj")));
        const auto other = [] { put("p.lvdproj", "[project]\nname = p\n[library theirs]\nfile = tb.vhd\n"); };
        const auto text = [] {
            QFile f("p.lvdproj");
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };

        QVERIFY(w.project()->addLibrary("mine"));
        other();
        {
            Answers a({"Cancel"});
            QVERIFY(choose(w, "Save project"));
            QCOMPARE(a.left(), 0);
        }
        QVERIFY(text().contains("theirs"));
        QVERIFY(w.project()->modified());
        {
            Answers a({"Reload"});
            QVERIFY(choose(w, "Save project"));
            QCOMPARE(a.left(), 0);
        }
        QVERIFY(!w.project()->modified());
        QCOMPARE(w.project()->project().libraries.size(), 1u);
        QCOMPARE(w.project()->project().libraries[0].name, std::string("theirs"));

        QVERIFY(w.project()->addLibrary("mine"));
        put("p.lvdproj", "[project]\nname = p\n[library newer]\nfile = tb.vhd\n");
        {
            Answers a({"Overwrite"});
            QVERIFY(choose(w, "Save project"));
            QCOMPARE(a.left(), 0);
        }
        QVERIFY(text().contains("mine"));
        QVERIFY(!text().contains("newer"));
        QVERIFY(!w.project()->modified());
    }

    void wrongFilesAreReported() {
        testing::AnalysedDesign d;
        if (!d.nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QVERIFY(d.prepare(kSource, "tb.vhd"));
        SimWindow w(d.environment(), d.file("settings.ini"));
        w.show();
        Answers messages({d.file("bad.lvdproj")});
        put("bad.lvdproj", "this is not a project\n[library\n");
        QVERIFY(choose(w, "Open project..."));
        QCOMPARE(messages.seen.size(), 2); // the file dialog and the message
        QVERIFY(!w.project()->isOpen());
        QVERIFY2(w.transcript()->text().contains("bad.lvdproj"), qPrintable(w.transcript()->text()));
        QVERIFY(!w.importProject("missing.do", "x.lvdproj"));
        QVERIFY(w.lastError().contains("missing.do"));
        QVERIFY(!w.simulateTest("none"));
        QVERIFY(w.transcript()->text().contains("no test 'none'"));

        // A design that does not analyse: the test is not started.
        put("broken.vhd", "entity broken is\n");
        put("p.lvdproj", "[project]\nname = p\n[library work]\nfile = broken.vhd\n[test t]\ntop = broken\n");
        QVERIFY(w.openProject(d.file("p.lvdproj")));
        QVERIFY(w.simulateTest("t"));
        QVERIFY(w.project()->waitForCompile());
        QTRY_VERIFY(w.transcript()->text().contains("test t was not started"));
        QVERIFY(!w.simulationRunning());
    }
};

QTEST_MAIN(TestProjectMenu)
#include "test_project_menu.moc"
