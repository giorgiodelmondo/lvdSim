// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/document_viewer.hpp"

#include "app/about_info.hpp"

#include <QDesktopServices>
#include <QFileInfo>
#include <QPushButton>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>

namespace lvd::gui {

DocumentViewer::DocumentViewer(QWidget* parent)
    : QDialog(parent) {
    setObjectName("documentViewer");
    setWindowFlag(Qt::WindowMaximizeButtonHint);
    resize(900, 700);
    browser_ = new QTextBrowser(this);
    browser_->setObjectName("documentBrowser");
    browser_->setOpenLinks(false); // followLink() decides
    connect(browser_, &QTextBrowser::anchorClicked, this, &DocumentViewer::followLink);

    auto* back = new QPushButton(tr("&Back"), this);
    auto* forward = new QPushButton(tr("&Forward"), this);
    back->setAutoDefault(false);
    forward->setAutoDefault(false);
    back->setEnabled(false);
    forward->setEnabled(false);
    connect(back, &QPushButton::clicked, browser_, &QTextBrowser::backward);
    connect(forward, &QPushButton::clicked, browser_, &QTextBrowser::forward);
    connect(browser_, &QTextBrowser::backwardAvailable, back, &QPushButton::setEnabled);
    connect(browser_, &QTextBrowser::forwardAvailable, forward, &QPushButton::setEnabled);
    connect(browser_, &QTextBrowser::sourceChanged, this, [this](const QUrl& u) {
        setWindowTitle(tr("%1 - lvdsim").arg(QFileInfo(u.toLocalFile()).fileName()));
    });

    auto* bar = new QHBoxLayout;
    bar->addWidget(back);
    bar->addWidget(forward);
    bar->addStretch(1);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(bar);
    layout->addWidget(browser_, 1);
}

bool DocumentViewer::openDocument(const QString& file) {
    const QFileInfo fi(file);
    if (!fi.isFile() || !fi.isReadable())
        return false;
    browser_->setSource(QUrl::fromLocalFile(fi.absoluteFilePath()), QTextDocument::MarkdownResource);
    return true;
}

bool DocumentViewer::showHeading(const QString& anchor) {
    for (QTextBlock b = browser_->document()->begin(); b.isValid(); b = b.next()) {
        if (b.blockFormat().headingLevel() == 0 || headingAnchor(b.text()) != anchor)
            continue;
        QTextCursor end(browser_->document()); // from below, so that the heading ends up at the top
        end.movePosition(QTextCursor::End);
        browser_->setTextCursor(end);
        browser_->setTextCursor(QTextCursor(b));
        return true;
    }
    return false;
}

void DocumentViewer::followLink(const QUrl& link) {
    const QUrl target = browser_->source().resolved(link);
    if (!target.isLocalFile()) {
        QDesktopServices::openUrl(target);
        return;
    }
    const QString file = target.toLocalFile();
    if (!file.endsWith(QLatin1String(".md"), Qt::CaseInsensitive)) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(file));
        return;
    }
    if (file != browser_->source().toLocalFile() && !openDocument(file))
        return;
    if (target.hasFragment())
        showHeading(target.fragment(QUrl::FullyDecoded));
}

} // namespace lvd::gui
