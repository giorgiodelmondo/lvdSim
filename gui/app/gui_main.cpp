// SPDX-License-Identifier: GPL-3.0-or-later
// lvdsim-gui: the simulation window. Started by `vsim` without -c, or directly:
//   lvdsim-gui [vsim options] [<library>.]<top>
//   lvdsim-gui FILE.fst|FILE.vcd (a finished waveform, without a simulation)
// `lvdsim-gui --help` lists the options (the table is in app/gui_options.cpp). With --screenshot the program
// runs without user: it does what the options ask, saves the window as an image and exits (0, or the number
// of the step that failed). Without it the window stays open and app/startup_actions.cpp does the options
// that make sense there.
#include "app/about_dialog.hpp"
#include "app/compile_libs_dialog.hpp"
#include "app/console_input.hpp"
#include "app/coverage_pane.hpp"
#include "app/design_flow.hpp"
#include "app/gui_options.hpp"
#include "app/objects_pane.hpp"
#include "app/palette_repair.hpp"
#include "app/processes_pane.hpp"
#include "app/project_pane.hpp"
#include "app/project_session.hpp"
#include "app/sim_window.hpp"
#include "app/source_pane.hpp"
#include "app/startup_actions.hpp"
#include "app/transcript_widget.hpp"
#include "wave/find_value_dialog.hpp"
#include "wave/wave_widget.hpp"

#include <QAbstractItemView>
#include <QApplication>
#include <QCompleter>
#include <QDir>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QScopeGuard>
#include <QStringList>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>

#include <environment.hpp>
#include <functional>

using namespace lvd;

int main(int argc, char** argv) {
    {
        // Before QApplication: these must work without a screen and must not open a window.
        QStringList early;
        for (int i = 1; i < argc; ++i)
            early << QString::fromLocal8Bit(argv[i]);
        const gui::GuiOptions e = gui::parseGuiOptions(early);
        if (e.showVersion || e.showHelp) {
            gui::printToTerminal(e.showHelp ? gui::guiHelpText() : gui::guiVersionText() + "\n");
            return 0;
        }
    }
    QApplication app(argc, argv);
#ifdef Q_OS_MACOS
    if (QDir::currentPath() == QLatin1String("/")) // started from the Finder: nothing can be written there
        QDir::setCurrent(QDir::homePath());
#endif
    lvd::gui::installPaletteRepair(app); // some desktop themes give black placeholder text on dark fields
    const gui::GuiOptions o = gui::parseGuiOptions(QCoreApplication::arguments().mid(1));

    gui::SimWindow w(tools::discoverEnvironment(), o.settingsFile);
    const bool headless = o.headless();
    w.setDialogsEnabled(!headless);
    // Also when a step fails: the transcript tells why.
    const auto saveTranscript = qScopeGuard([&] {
        if (QFile f(o.transcriptFile);
            headless && !o.transcriptFile.isEmpty() && f.open(QIODevice::WriteOnly))
            f.write(w.transcript()->text().toUtf8());
    });
    if (o.windowSize.isValid())
        w.resize(o.windowSize);
    for (const QString& d : o.hideDocks)
        w.setDockVisible(d, false);
    for (const QString& d : o.showDocks)
        w.setDockVisible(d, true);
    w.show();

    if (!o.importDo.isEmpty() && !w.importProject(o.importDo, o.importOut) && headless)
        return 10;
    if (!o.projectFile.isEmpty() && !w.openProject(o.projectFile) && headless)
        return 10;
    if (!o.projectTouch.isEmpty()) {
        // An empty line at the end: the contents change, so the file and its dependents are out of date.
        if (QFile g(o.projectTouch); g.open(QIODevice::Append))
            g.write("\n");
        w.project()->refreshStatus();
    }
    if (o.projectCompile &&
        (!w.project()->compile(tools::build::Mode::OutOfDate) || !w.project()->waitForCompile()) && headless)
        return 11;
    if (o.regress && (!w.project()->runRegression() || !w.project()->waitForRegression()) && headless)
        return 12;
    if (!o.projectSelect.isEmpty() && !w.projectPane()->selectTest(o.projectSelect)) {
        const auto files = tools::build::projectFiles(w.project()->project());
        for (const auto& f : files)
            if (QString::fromStdString(w.project()
                                           ->project()
                                           .libraries[static_cast<std::size_t>(f.library)]
                                           .files[static_cast<std::size_t>(f.file)]
                                           .path) == o.projectSelect)
                w.projectPane()->selectFile(f.library, f.file);
    }

    bool simulationFailed = false;
    if (!o.waveFile.isEmpty() && !w.openWaveFile(o.waveFile) && headless)
        return 2;
    if (!o.vsimArgs.isEmpty()) {
        simulationFailed = !w.startSimulation(o.vsimArgs);
        if (simulationFailed && headless)
            return 2;
    }

    if (o.showDialog == "about") {
        gui::AboutDialog* d = w.showAbout();
        if (headless) {
            QElapsedTimer wait;
            wait.start();
            while (!d->nvcVersionKnown() && wait.elapsed() < 15000)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            const bool saved = d->grab().save(o.screenshot);
            d->close();
            w.close();
            return saved ? 0 : 1;
        }
    }

    if (!o.showDialog.isEmpty() && o.showDialog != "about" && o.showDialog != "compile-libs") {
        QDialog* d = w.flow()->openNamed(o.showDialog);
        if (d == nullptr) {
            w.transcript()->appendNote(
                QCoreApplication::translate("main", "** Warning: (lvdsim) no dialog named %1")
                    .arg(o.showDialog));
            if (headless)
                return 13;
        } else {
            if (auto* pages = d->findChild<QTabWidget*>())
                pages->setCurrentIndex(o.dialogPage);
            if (o.dialogSize.isValid())
                d->resize(o.dialogSize);
        }
        if (headless) {
            w.flow()->finder().waitForIdle();
            QCoreApplication::processEvents();
            const bool saved = d->grab().save(o.screenshot);
            d->close();
            w.close();
            return saved ? 0 : 1;
        }
    }

    if (o.showDialog == "compile-libs") {
        gui::CompileLibsDialog* d = w.showCompileLibraries();
        if (o.dialogVendor.compare("altera", Qt::CaseInsensitive) == 0)
            d->setVendor(tools::Vendor::Altera);
        else if (o.dialogVendor.compare("xilinx", Qt::CaseInsensitive) == 0)
            d->setVendor(tools::Vendor::Xilinx);
        if (!o.dialogInstall.isEmpty())
            d->setInstallDir(o.dialogInstall);
        if (!o.dialogOut.isEmpty())
            d->setOutputDir(o.dialogOut);
        if (o.dialogRun && (!d->start() || !d->waitUntilFinished(600000)))
            return 4;
        QCoreApplication::processEvents();
        if (headless) {
            const bool saved = d->grab().save(o.screenshot);
            d->close();
            w.close();
            return saved ? 0 : 1;
        }
    }

    if (headless) {
        if (!o.vsimArgs.isEmpty() && !w.waitUntilIdle())
            return 3;
        for (const QString& d : o.datasets) {
            const gui::DatasetSpec spec = gui::splitDatasetSpec(d);
            if (!w.openDataset(spec.file, spec.name))
                return 7;
        }
        for (const QString& b : o.lineBreakpoints) {
            const auto at = gui::splitLineSpec(b);
            if (!at)
                return 8;
            w.addLineBreakpoint(at->file, at->line);
            if (!w.waitUntilIdle())
                return 3;
        }
        for (const QString& s : o.sends) {
            w.sendCommand(s);
            if (!w.waitUntilIdle())
                return 3;
        }
        if (o.frame >= 0) {
            w.selectFrame(o.frame);
            if (!w.waitUntilIdle())
                return 3;
        }
        for (const QString& p : o.viewDeclarations) {
            // As a double-click on the row of the Objects pane (expanded and selected for the screenshot).
            QTreeWidgetItem* found = nullptr;
            std::function<void(QTreeWidgetItem*)> walk = [&](QTreeWidgetItem* it) {
                if (found == nullptr && w.objects()->declarationPathOf(it) == p)
                    found = it;
                for (int c = 0; found == nullptr && c < it->childCount(); ++c)
                    walk(it->child(c));
            };
            walk(w.objects()->tree()->invisibleRootItem());
            if (found != nullptr) {
                for (QTreeWidgetItem* up = found->parent(); up != nullptr; up = up->parent())
                    up->setExpanded(true);
                w.objects()->tree()->clearSelection();
                found->setSelected(true);
                w.objects()->tree()->setCurrentItem(found);
                w.objects()->tree()->scrollToItem(found);
                w.objects()->itemDoubleClicked(found);
            } else {
                w.viewDeclaration(lvd::gui::shellPathOfStoreSignal(p));
            }
            if (!w.waitUntilIdle())
                return 3;
        }
        if (!o.completeText.isEmpty()) {
            w.transcript()->setCommandText(o.completeText);
            w.transcript()->completeAtCursor();
            if (!w.waitUntilIdle()) // a command name may have asked the shell for its commands
                return 3;
        }
        if (!o.coverageFiles.isEmpty() || o.coverageRefresh) {
            // --coverage-refresh: Simulation > Refresh coverage of the running simulation (after the --send
            // commands); --coverage: databases opened with File > Open coverage.
            bool ok = o.coverageRefresh ? w.refreshCoverage() && w.waitUntilIdle() && w.waitForCoverageTool()
                                        : w.openCoverage(o.coverageFiles) && w.waitForCoverageTool();
            ok = ok && w.coverage()->database() != nullptr;
            if (ok) {
                w.coverage()->setUncoveredOnly(o.coverageUncovered);
                w.coverage()->setFilter(o.coverageFilter);
                ok = o.coverageSelect.isEmpty() || w.coverage()->selectInstance(o.coverageSelect);
            }
            if (!ok) {
                w.transcript()->appendNote(w.lastError());
                return 9;
            }
        }
        if (!o.loadFormat.isEmpty())
            w.loadWaveFormat(o.loadFormat);
        for (const QString& op : o.waveOps)
            if (!w.applyWaveOp(op))
                return 6;
        if (!o.saveFormat.isEmpty() && !w.saveWaveFormat(o.saveFormat))
            return 5;
        for (double t : o.cursors)
            w.wave()->addCursor(t);
        QCoreApplication::processEvents();
        if (!o.exportWave.isEmpty())
            if (const QString why = w.wave()->exportPicture(o.exportWave, {}); !why.isEmpty()) {
                w.transcript()->appendNote("** " + why);
                return 13;
            }
        if (!o.processName.isEmpty()) {
            for (int i = 0; i < w.processes()->processCount(); ++i) {
                const auto p = w.processes()->processes().at(i);
                if (p.name != o.processName)
                    continue;
                w.processes()->table()->selectRow(i);
                w.showSource(p.file, p.line);
            }
        }
        if (auto* d = w.findChild<QDockWidget*>(o.heightDock + "Dock"); d && o.dockHeight > 0)
            w.resizeDocks({d}, {o.dockHeight}, Qt::Vertical);
        if (auto* d = w.findChild<QDockWidget*>(o.widthDock + "Dock"); d && o.dockWidth > 0)
            w.resizeDocks({d}, {o.dockWidth}, Qt::Horizontal);
        w.settleLayout();
        if (w.wave()->requestedBackend() == lvd::gui::WaveWidget::Backend::Gpu &&
            w.wave()->renderBackend() == lvd::gui::WaveWidget::Backend::Gpu) {
            // The GPU canvas needs a moment for its first frame (device, shaders, tiles).
            QElapsedTimer wait;
            wait.start();
            while (wait.elapsed() < 800)
                QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
            w.settleLayout();
        }
        // The Objects pane asks for its values a moment after a command: have them in the picture.
        if (w.objects()->liveObjects()) {
            w.objects()->askNow();
            w.waitUntilIdle();
            w.settleLayout();
        }
        QImage img = w.grab().toImage();
        if (w.wave()->renderBackend() == lvd::gui::WaveWidget::Backend::Gpu) {
            QPainter p(&img);
            p.drawImage(w.wave()->mapTo(&w, QPoint(0, 0)), w.wave()->snapshot());
        }
        if (auto* fd = w.wave()->findDialog(); fd != nullptr && fd->isVisible()) {
            // The Find Value dialog is a separate window: paint it over the top right of the wave window.
            const QPixmap dp = fd->grab();
            const QPoint at = w.wave()->mapTo(&w, QPoint(w.wave()->width() - dp.width() - 24, 70));
            QPainter p(&img);
            p.fillRect(QRect(at, dp.size()).adjusted(-1, -1, 1, 1), QColor(0x80, 0x80, 0x80));
            p.drawPixmap(at, dp);
        }
        if (!o.openMenu.isEmpty()) {
            for (QAction* a : w.menuBar()->actions()) {
                if (!a->menu() || QString(a->text()).remove('&') != o.openMenu)
                    continue;
                const QRect r = w.menuBar()->actionGeometry(a);
                const QPoint at = w.menuBar()->mapTo(&w, r.bottomLeft());
                a->menu()->popup(w.mapToGlobal(at));
                QCoreApplication::processEvents();
                QPainter p(&img);
                p.drawPixmap(at, a->menu()->grab());
            }
        }
        if (!o.waveContextMenu.isEmpty()) {
            lvd::gui::WaveWidget* wv = w.wave();
            int row = -1;
            for (int i = 0; i < wv->rowCount() && row < 0; ++i)
                if (wv->rowBit(i) < 0 && QString::fromStdString(wv->rowName(i)) == o.waveContextMenu)
                    row = i;
            if (row < 0)
                return 6;
            QMenu* menu = wv->createContextMenu(row);
            const QPoint at(wv->width() / 4, wv->rowTop(row) + wv->rowHeight());
            menu->popup(wv->mapToGlobal(at));
            QCoreApplication::processEvents();
            QPainter p(&img);
            p.drawPixmap(wv->mapTo(&w, at), menu->grab());
            menu->close();
        }
        if (w.transcript()->completionPopupVisible()) {
            // The completion popup is a window of its own: paint it above the command line, at the cursor.
            QAbstractItemView* popup = w.transcript()->completionPopupCompleter()->popup();
            lvd::gui::ConsoleInput* in = w.transcript()->input();
            const QPixmap pp = popup->grab();
            const QRect cr = in->cursorRect();
            const QPoint at =
                in->viewport()->mapTo(&w, QPoint(cr.left(), -in->viewport()->y() - pp.height() - 2));
            QPainter p(&img);
            p.fillRect(QRect(at, pp.size()).adjusted(-1, -1, 1, 1), QColor(0x80, 0x80, 0x80));
            p.drawPixmap(at, pp);
        }
        if (!o.cropDock.isEmpty()) {
            auto* dock = w.findChild<QDockWidget*>(o.cropDock + "Dock");
            if (!dock)
                return 6;
            const QRect r(dock->mapTo(&w, QPoint(0, 0)), dock->size());
            img = img.copy(QRect(r.topLeft() * img.devicePixelRatio(), r.size() * img.devicePixelRatio()));
        }
        const bool saved = img.save(o.screenshot);
        w.close();
        return saved ? 0 : 1;
    }
    auto* startup = new gui::StartupActions(&w, o, simulationFailed); // owned by the window
    startup->start();
    return app.exec();
}
