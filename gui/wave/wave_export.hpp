// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QLabel;
class QLineEdit;
class QSpinBox;

namespace lvd::gui {

/// What an exported picture of the wave window shows.
struct WaveExportOptions {
    enum class Range { Visible, Whole, Cursors, FromTo };
    Range range = Range::Visible;
    double from = 0.0, to = 0.0; ///< FromTo, in units of the waveform
    bool allRows = false;        ///< else the rows in view (one that is cut off is shown whole)
    bool light = true;           ///< dark traces on white, for paper; else the colours of the window
    int width = 1400;            ///< pixels of the picture at 96 per inch, names and values included
    int scale = 2;               ///< PNG: image pixels per pixel of the window; no effect on a PDF
};

/// The dialog in front of an export: what to show, and the file. Times are checked while they are typed.
///
/// Object names, for tests: rangeCombo, fromEdit, toEdit, rowsCombo, lightCheck, widthSpin, scaleSpin,
/// message, buttonBox.
class WaveExportDialog : public QDialog {
    Q_OBJECT
public:
    /// `canCursors`: there are two cursors at different times.
    WaveExportDialog(const WaveExportOptions& start, int timescaleExponent, bool canCursors,
                     QWidget* parent = nullptr);

    WaveExportOptions options() const;
    bool isValid() const;
    /// The file to write; empty: ask with a file dialog after this one.
    QString file() const { return file_; }
    void setFile(const QString& file) { file_ = file; }

private:
    void check();

    int exponent_;
    QComboBox* range_ = nullptr;
    QLineEdit* from_ = nullptr;
    QLineEdit* to_ = nullptr;
    QComboBox* rows_ = nullptr;
    QCheckBox* light_ = nullptr;
    QSpinBox* width_ = nullptr;
    QSpinBox* scale_ = nullptr;
    QLabel* message_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
    QString file_;
};

} // namespace lvd::gui
