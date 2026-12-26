// SPDX-License-Identifier: GPL-3.0-or-later
// SimWindow: saving and loading the wave rows (layout and format files), and the question about rows the user
// changed and did not save.
#include "app/portable_mode.hpp"
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "wave/wave_widget.hpp"

#include <lvdwave/display_model.hpp>
#include <lvdwave/wave_commands.hpp>

#include <QAction>
#include <QCheckBox>
#include <QFile>
#include <QFileDialog>
#include <QGuiApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>

namespace lvd::gui {

namespace {

/// Writes a whole text file; the reason of a failure, or an empty string.
QString writeTextFile(const QString& path, const QByteArray& text) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
        return f.errorString();
    if (f.write(text) != text.size() || !f.flush()) // for example a full disk
        return f.errorString();
    return {};
}

} // namespace

bool SimWindow::saveWaveLayout(const QString& path) {
    const QString why = writeTextFile(path, QByteArray::fromStdString(wave_->displayModel().serialize()));
    if (!why.isEmpty()) {
        report(tr("The wave layout was not saved: cannot write %1: %2").arg(path, why));
        return false;
    }
    waveLayoutModified_ = false;
    waveUserEdited_ = false;
    return true;
}

bool SimWindow::loadWaveLayout(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        report(tr("The wave layout was not loaded: cannot read %1: %2").arg(path, f.errorString()));
        return false;
    }
    auto parsed = lvd::wave::DisplayModel::parse(f.readAll().toStdString());
    if (!parsed.ok()) {
        report(
            tr("The wave layout was not loaded: %1: %2").arg(path, QString::fromStdString(parsed.error())));
        return false;
    }
    wave_->setDisplayModel(std::move(parsed).value());
    waveRowsKey_ = waveSetupKey_;
    waveRowsRestored_ = false;
    waveLayoutModified_ = false;
    waveUserEdited_ = false;
    return true;
}

void SimWindow::saveLayout() {
    const QString p =
        QFileDialog::getSaveFileName(this, tr("Save wave layout"), {}, tr("Layouts (*.lvdlayout)"));
    if (!p.isEmpty())
        saveWaveLayout(p);
}

void SimWindow::loadLayout() {
    const QString p =
        QFileDialog::getOpenFileName(this, tr("Load wave layout"), {}, tr("Layouts (*.lvdlayout)"));
    if (!p.isEmpty())
        loadWaveLayout(p);
}

bool SimWindow::saveWaveFormat(const QString& path) {
    const QString why = writeTextFile(path, QByteArray::fromStdString(wave_->doScript()));
    if (!why.isEmpty()) {
        report(tr("The wave format was not saved: cannot write %1: %2").arg(path, why));
        return false;
    }
    waveLayoutModified_ = false;
    waveUserEdited_ = false;
    return true;
}

bool SimWindow::loadWaveFormat(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        report(tr("The wave format was not loaded: cannot read %1: %2").arg(path, f.errorString()));
        return false;
    }
    if (wave_->store() == nullptr) {
        report(tr("The wave format was not loaded: no signals are known yet, start a simulation first"));
        return false;
    }
    return applyWaveFormat(f.readAll().toStdString(), path);
}

bool SimWindow::applyWaveFormat(const std::string& script, const QString& path) {
    applyingScript_ = true; // rows that come from a file are not lost with the window
    makeRoomForScript([&](lvd::wave::DisplayModel& m) {
        return lvd::wave::importDoScript(script, m, wave_->space()).rowsAdded;
    });
    const lvd::wave::ImportResult r = wave_->loadDoScript(script);
    applyingScript_ = false;
    transcript_->appendNote(tr("Loaded %1 row(s) from %2").arg(r.rowsAdded).arg(path));
    for (const std::string& e : r.errors)
        transcript_->appendNote("** " + QString::fromStdString(e));
    if (r.rowsAdded == 0 && !r.errors.empty()) {
        report(tr("The wave format was not loaded: no line of %1 could be applied (%2)")
                   .arg(path, QString::fromStdString(r.errors.front())));
    } else if (r.rowsAdded == 0 && r.skipped != 0) {
        report(tr("The wave format was not loaded: %1 has no add wave command").arg(path));
        return false;
    } else if (!r.errors.empty()) {
        statusBar()->showMessage(tr("%n line(s) of the wave format could not be applied, see the Transcript",
                                    "", static_cast<int>(r.errors.size())),
                                 15000);
    }
    return r.errors.empty();
}

bool SimWindow::saveWaveFormatDialog() {
    const QString p =
        QFileDialog::getSaveFileName(this, tr("Save wave format"), {}, tr("Do files (*.do);;All files (*)"));
    return !p.isEmpty() && saveWaveFormat(p);
}

void SimWindow::loadWaveFormatDialog() {
    const QString p =
        QFileDialog::getOpenFileName(this, tr("Load wave format"), {}, tr("Do files (*.do);;All files (*)"));
    if (!p.isEmpty())
        loadWaveFormat(p);
}

// ---- unsaved rows ----------------------------------------------------------------------------------

bool SimWindow::waveSetupUnsaved() const {
    return waveUserEdited_ && wave_->rowCount() > 0;
}

bool SimWindow::askToSaveWaveSetup() const {
    return openGuiSettings(settingsFile_)->value(kAskSaveWaveKey, true).toBool();
}

void SimWindow::setAskToSaveWaveSetup(bool on) {
    auto s = openGuiSettings(settingsFile_);
    s->setValue(kAskSaveWaveKey, on);
    s->sync();
    if (askSaveWaveAction_ != nullptr) {
        const QSignalBlocker block(askSaveWaveAction_);
        askSaveWaveAction_->setChecked(on);
    }
}

bool SimWindow::maybeSaveWaveSetup(const QString& question) {
    if (!waveSetupUnsaved() || !askToSaveWaveSetup())
        return true;
    WaveSetupAnswer a;
    if (waveSetupPrompt_) {
        a = waveSetupPrompt_(question);
    } else {
        const QString platform = QGuiApplication::platformName();
        if (!dialogs_ || platform == QLatin1String("offscreen") || platform == QLatin1String("minimal"))
            return true; // nobody is there to answer
        QMessageBox box(QMessageBox::Question, tr("lvdsim"),
                        tr("The rows of the wave window were changed and not saved."),
                        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
        box.setInformativeText(question);
        box.setDefaultButton(QMessageBox::Save);
        QPushButton* keep = nullptr;
        if (restoreWaveSetups() && !packedRows().isEmpty()) {
            keep = box.addButton(tr("&Keep for the next start"), QMessageBox::AcceptRole);
            keep->setToolTip(
                tr("No file: the rows come back when this design or waveform file is opened again"));
            box.setDefaultButton(keep);
            box.button(QMessageBox::Save)->setText(tr("&Save to a file..."));
        }
        auto* never = new QCheckBox(tr("Do not ask again"), &box);
        box.setCheckBox(never);
        const int b = box.exec();
        a.choice = keep != nullptr && box.clickedButton() == keep ? WaveSetupAnswer::Keep
                   : b == QMessageBox::Save                       ? WaveSetupAnswer::Save
                   : b == QMessageBox::Discard                    ? WaveSetupAnswer::Discard
                                                                  : WaveSetupAnswer::Cancel;
        a.dontAskAgain = never->isChecked();
    }
    if (a.choice == WaveSetupAnswer::Cancel)
        return false; // with it the check mark: a cancelled question decides nothing
    if (a.choice == WaveSetupAnswer::Save &&
        !(a.file.isEmpty() ? saveWaveFormatDialog() : saveWaveFormat(a.file)))
        return false; // not saved: stay
    waveSetupDiscarded_ = a.choice == WaveSetupAnswer::Discard;
    if (a.dontAskAgain)
        setAskToSaveWaveSetup(false);
    waveUserEdited_ = false;
    return true;
}

bool SimWindow::confirmDesign(const QStringList& vsimArgs) {
    // The first design of the window, or the same one again: the rows stay useful.
    if (lastArgs_.isEmpty() || lineBreakpointKey(vsimArgs) == lineBreakpointKey(lastArgs_))
        return true;
    return maybeSaveWaveSetup(tr("Save them before starting %1?").arg(vsimArgs.value(vsimArgs.size() - 1)));
}

void SimWindow::nothingOpened(bool edited) {
    waveSetupDiscarded_ = false;
    waveUserEdited_ = edited && waveLayoutModified_; // not modified: they were saved
}

bool SimWindow::startChosenDesign(const QStringList& vsimArgs) {
    const bool edited = waveUserEdited_;
    if (!confirmDesign(vsimArgs))
        return false;
    if (startSimulation(vsimArgs))
        return true;
    nothingOpened(edited);
    return false;
}

} // namespace lvd::gui
