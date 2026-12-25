// SPDX-License-Identifier: GPL-3.0-or-later
// SimWindow: the Help menu.
#include "app/about_dialog.hpp"
#include "app/about_info.hpp"
#include "app/document_viewer.hpp"
#include "app/sim_window.hpp"

#include <QAction>
#include <QApplication>
#include <QMenu>
#include <QMenuBar>

namespace lvd::gui {

void SimWindow::buildHelpMenu() {
    QMenu* help = menuBar()->addMenu(tr("&Help"));
    help->setObjectName("helpMenu");
    auto document = [this, help](const QString& title, const char* name, const QString& file) {
        const bool found = !findProgramDocument(QCoreApplication::applicationDirPath(), file).isEmpty();
        QAction* a = help->addAction(found ? title : tr("%1 (not installed)").arg(title), this,
                                     [this, file] { showDocument(file); });
        a->setObjectName(name);
        a->setEnabled(found);
    };
    document(tr("&Tutorial"), "helpTutorial", QStringLiteral("tutorial.md"));
    document(tr("&Command reference"), "helpCommands", QStringLiteral("command-compat.md"));
    help->addSeparator();
    QAction* about = help->addAction(tr("&About lvdsim..."), this, [this] { showAbout(); });
    about->setObjectName("helpAbout");
    about->setMenuRole(QAction::AboutRole);
    QAction* aboutQt = help->addAction(tr("About &Qt..."), qApp, &QApplication::aboutQt);
    aboutQt->setObjectName("helpAboutQt");
    aboutQt->setMenuRole(QAction::AboutQtRole);
}

bool SimWindow::showDocument(const QString& fileName) {
    const QString path = findProgramDocument(QCoreApplication::applicationDirPath(), fileName);
    if (documents_ == nullptr)
        documents_ = new DocumentViewer(this);
    if (path.isEmpty() || !documents_->openDocument(path)) {
        report(tr("cannot read the document %1").arg(path.isEmpty() ? fileName : path));
        return false;
    }
    documents_->show();
    documents_->raise();
    documents_->activateWindow();
    return true;
}

AboutDialog* SimWindow::showAbout() {
    if (!about_) {
        const QString nvc = QString::fromStdString(env_.nvc);
        about_ = new AboutDialog(nvc, this);
        about_->setAttribute(Qt::WA_DeleteOnClose);
        if (versionTool_ == nullptr)
            versionTool_ = new NvcTool(this);
        NvcTool::Setup s;
        s.nvc = nvc;
        if (!env_.nvcDllDir.empty())
            s.pathPrepend << QString::fromStdString(env_.nvcDllDir);
        versionTool_->setSetup(s);
        // Closed and opened again before nvc answered: the first question fills in the new dialog.
        versionTool_->start({QStringLiteral("--version")}, [this](int code, const QString& out) {
            if (about_)
                about_->setNvcVersion(code == 0 ? nvcVersionLine(out) : QString());
        });
    }
    about_->show();
    about_->raise();
    about_->activateWindow();
    return about_;
}

} // namespace lvd::gui
