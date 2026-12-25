// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>

class QLabel;

namespace lvd::gui {

/// Help > About lvdsim: the versions of lvdsim, the simulator and Qt, the licence and the third-party parts.
/// The simulator's version is asked by the caller in the background and filled in with setNvcVersion().
class AboutDialog : public QDialog {
    Q_OBJECT
public:
    explicit AboutDialog(const QString& nvcProgram, QWidget* parent = nullptr);

    /// The version line of nvc; an empty line says that the program did not answer.
    void setNvcVersion(const QString& line);
    bool nvcVersionKnown() const noexcept { return nvcKnown_; }
    QLabel* nvcLabel() const noexcept { return nvc_; }
    /// Everything the dialog says, as plain text (tests).
    QString text() const;

private:
    QString nvcProgram_;
    QLabel* nvc_ = nullptr;
    bool nvcKnown_ = false;
};

} // namespace lvd::gui
