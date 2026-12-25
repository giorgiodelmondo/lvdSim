// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>

class QTextBrowser;
class QUrl;

namespace lvd::gui {

/// Shows a Markdown document of the program (Help > Tutorial, Command reference). Links to other Markdown
/// files and to headings stay in the window, others go to the desktop.
class DocumentViewer : public QDialog {
    Q_OBJECT
public:
    explicit DocumentViewer(QWidget* parent = nullptr);

    /// False when the file cannot be read.
    bool openDocument(const QString& file);
    /// Scrolls to the heading with that anchor (see headingAnchor()); false when there is none.
    bool showHeading(const QString& anchor);
    QTextBrowser* browser() const noexcept { return browser_; }

private:
    void followLink(const QUrl& link);

    QTextBrowser* browser_ = nullptr;
};

} // namespace lvd::gui
