// SPDX-License-Identifier: GPL-3.0-or-later
// The Help menu: About with the version of the real nvc, the documents, and the Tools menu without its double
// entry.
#include "app/about_dialog.hpp"
#include "app/about_info.hpp"
#include "app/document_viewer.hpp"
#include "app/sim_window.hpp"
#include "nvc_test_design.hpp"

#include <QAction>
#include <QElapsedTimer>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QTextBlock>
#include <QTextBrowser>
#include <QtTest>

using namespace lvd::gui;

namespace {

bool writeFile(const QString& path, const QByteArray& text) {
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(text) == text.size();
}

} // namespace

class TestHelpAbout : public QObject {
    Q_OBJECT
private slots:
    void theVersionLineOfNvc() {
        QCOMPARE(nvcVersionLine("lvdsim-kernel 0.7.1 (based on NVC 1.24-devel) (abc)\r\nCopyright (C) x\r\n"),
                 QString("lvdsim-kernel 0.7.1 (based on NVC 1.24-devel) (abc)"));
        QCOMPARE(nvcVersionLine("nvc 2.0-lvdsim (abc)\nCopyright (C) x\n"), QString("nvc 2.0-lvdsim (abc)"));
        QVERIFY(nvcVersionLine("something else\n").isEmpty());
        QVERIFY(nvcVersionLine({}).isEmpty());
    }

    void documentsAreFoundNextToTheProgram() {
        QTemporaryDir dir;
        const QDir root(dir.path());
        QVERIFY(root.mkpath("bin") && root.mkpath("docs") && root.mkpath("deep/build/debug/bin"));
        QVERIFY(findProgramDocument(root.filePath("bin"), "tutorial.md").isEmpty());
        QVERIFY(writeFile(root.filePath("docs/tutorial.md"), "# T\n"));
        const QString expected = QDir::cleanPath(root.absoluteFilePath("docs/tutorial.md"));
        QCOMPARE(findProgramDocument(root.path(), "tutorial.md"), expected);          // Windows folder
        QCOMPARE(findProgramDocument(root.filePath("bin"), "tutorial.md"), expected); // bin/ next to docs/
        QVERIFY(findProgramDocument(root.filePath("deep/build/debug/bin"), "tutorial.md").isEmpty());
        QVERIFY(root.mkpath("a.app/MacOS") && root.mkpath("a.app/Resources/docs") &&
                writeFile(root.filePath("a.app/Resources/docs/x.md"), "# X\n"));
        QVERIFY(!findProgramDocument(root.filePath("a.app/MacOS"), "x.md").isEmpty()); // macOS bundle
        QVERIFY(root.mkpath("deep/docs") && writeFile(root.filePath("deep/docs/tutorial.md"), "# T\n"));
        QVERIFY(!findProgramDocument(root.filePath("deep/build/debug/bin"), "tutorial.md").isEmpty());
    }

    void linksToHeadingsAndFiles() {
        QCOMPARE(headingAnchor("2 Run a design in the GUI, live"), QString("2-run-a-design-in-the-gui-live"));
        QCOMPARE(headingAnchor("Tools > Compile libraries..."), QString("tools--compile-libraries"));
        QTemporaryDir dir;
        QByteArray text = "# First\n\n[down](#the-end-of-it) [other](b.md)\n\n";
        for (int i = 0; i < 200; ++i)
            text += "A line of text.\n\n";
        QVERIFY(writeFile(dir.filePath("a.md"), text + "## The end, of it\n"));
        QVERIFY(writeFile(dir.filePath("b.md"), "# Second file\n"));
        DocumentViewer v;
        QVERIFY(!v.openDocument(dir.filePath("none.md")));
        QVERIFY(v.openDocument(dir.filePath("a.md")));
        QVERIFY(v.browser()->toPlainText().startsWith("First")); // read as Markdown
        QVERIFY(v.windowTitle().contains("a.md"));
        emit v.browser()->anchorClicked(QUrl("#the-end-of-it"));
        QCOMPARE(v.browser()->textCursor().block().text(), QString("The end, of it"));
        QVERIFY(!v.showHeading("nothing"));
        emit v.browser()->anchorClicked(QUrl("b.md"));
        QVERIFY(v.browser()->toPlainText().startsWith("Second file"));
    }

    void aboutShowsTheVersions() {
        const auto nvc = lvd::gui::testing::findNvc();
        if (!nvc.found)
            QSKIP("nvc not found (set LVDSIM_NVC)");
        QTemporaryDir dir;
        lvd::tools::Environment e = lvd::tools::discoverEnvironment();
        e.nvc = nvc.exe.toStdString();
        e.nvcDllDir = nvc.dllDir.toStdString();
        SimWindow w(e, dir.path() + "/s.ini");
        w.setDialogsEnabled(false);
        AboutDialog* a = w.showAbout();
        QVERIFY(!a->nvcVersionKnown()); // asked in the background
        QTRY_VERIFY_WITH_TIMEOUT(a->nvcVersionKnown(), 15000);
        QVERIFY2(a->nvcLabel()->text().startsWith("lvdsim-kernel "), qPrintable(a->nvcLabel()->text()));
        QVERIFY(!a->nvcLabel()->text().contains("Copyright")); // the version line only
        const QString text = a->text();
        for (const QString& s : {programVersion(), QString(qVersion()), QString("GPL-3.0-or-later"),
                                 QString("LGPL-3.0"), QString("Tony Bybell")})
            QVERIFY2(text.contains(s), qPrintable(s));
        QCOMPARE(w.showAbout(), a); // one dialog
    }

    void aboutWithoutNvcSaysWhatToDo() {
        QTemporaryDir dir;
        lvd::tools::Environment e = lvd::tools::discoverEnvironment();
        e.nvc = "D:/no/such/nvc.exe";
        SimWindow w(e, dir.path() + "/s.ini");
        w.setDialogsEnabled(false);
        AboutDialog* a = w.showAbout();
        QTRY_VERIFY(a->nvcVersionKnown());
        QVERIFY(a->nvcLabel()->text().contains("LVDSIM_NVC"));
    }

    void theMenus() {
        QTemporaryDir dir;
        SimWindow w(lvd::tools::discoverEnvironment(), dir.path() + "/s.ini");
        w.setDialogsEnabled(false);
        QMenu* help = w.findChild<QMenu*>("helpMenu");
        QVERIFY(help != nullptr);
        QCOMPARE(w.menuBar()->actions().last()->menu(), help); // the last menu, as usual
        for (const char* n : {"helpTutorial", "helpCommands", "helpAbout", "helpAboutQt"})
            QVERIFY2(w.findChild<QAction*>(n) != nullptr, n);
        QVERIFY(w.findChild<QAction*>("helpAbout")->isEnabled());
        // Exit has a key of the keyboard: the standard key is a media key named "Exit" where there is no
        // other.
        const QList<QAction*> file = w.menuBar()->actions().first()->menu()->actions();
        QCOMPARE(file.last()->shortcut(), QKeySequence("Ctrl+Q"));
        QAction* tutorial = w.findChild<QAction*>("helpTutorial");
        const bool installed =
            !findProgramDocument(QCoreApplication::applicationDirPath(), "tutorial.md").isEmpty();
        QCOMPARE(tutorial->isEnabled(), installed);
        if (installed) {
            tutorial->trigger();
            QVERIFY(w.documentViewer() != nullptr);
            QVERIFY(w.documentViewer()->isVisible());
            QVERIFY(w.documentViewer()->browser()->toPlainText().size() > 1000);
        }

        // Tools has the work on designs and libraries; About is in Help only.
        QMenu* tools = nullptr;
        for (QAction* a : w.menuBar()->actions())
            if (a->text() == "&Tools")
                tools = a->menu();
        QVERIFY(tools != nullptr);
        QStringList texts;
        for (QAction* a : tools->actions())
            texts << a->text().remove('&');
        const QString all = texts.join('\n');
        for (const char* t : {"Compile files", "New library", "Map library", "Compile libraries"})
            QVERIFY2(all.contains(t), qPrintable(all));
        QVERIFY2(!all.contains("About"), qPrintable(all));
    }
};

QTEST_MAIN(TestHelpAbout)
#include "test_help_about.moc"
