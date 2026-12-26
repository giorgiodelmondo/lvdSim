// SPDX-License-Identifier: GPL-3.0-or-later
// SimWindow without a simulation: a waveform file (FST or VCD) in the wave window, with its hierarchy in Sim
// and Objects, and the commands that make sense on it. Also what the wave menu has beside arranging rows.
#include "app/console_text.hpp"
#include "app/objects_pane.hpp"
#include "app/portable_mode.hpp"
#include "app/sim_window.hpp"
#include "app/structure_pane.hpp"
#include "app/transcript_widget.hpp"
#include "app/wave_file.hpp"
#include "wave/list_window.hpp"
#include "wave/memory_window.hpp"
#include "wave/wave_widget.hpp"

#include <lvdwave/view_commands.hpp>
#include <lvdwave/wave_commands.hpp>
#include <lvdwave/wave_space.hpp>

#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QMenu>
#include <QRegularExpression>
#include <QSettings>
#include <QStatusBar>

namespace lvd::gui {

using lvd::wave::WaveStore;

// ---------------------------------------------------------------------------------------------
// Commands about the view (from the simulator's shell, or typed while a file is open)

void SimWindow::viewNotice(const QStringList& words) {
    std::vector<std::string> w;
    for (const QString& s : words)
        w.push_back(s.toStdString());
    const auto commands = lvd::wave::parseViewCommand(w);
    if (!commands.ok()) {
        transcript_->appendNote("** " + QString::fromStdString(commands.error()));
        return;
    }
    for (const lvd::wave::ViewCommand& c : commands.value())
        if (const QString why = wave_->runViewCommand(c); !why.isEmpty()) {
            transcript_->appendNote("** " + why);
            return;
        }
}

void SimWindow::waveFileCommand(const QString& line, bool typed) {
    transcript_->appendNote("> " + line.trimmed());
    for (const QString& command : splitCommandLine(line)) {
        const QStringList words = [&] {
            QStringList l;
            for (const std::string& s : lvd::wave::parseTclList(command.toStdString()))
                l << QString::fromStdString(s);
            return l;
        }();
        const QString first = words.value(0);
        if (first.isEmpty() || first.startsWith(QLatin1Char('#')))
            continue;
        if (first == QLatin1String("do") && words.size() >= 2)
            loadWaveFormat(words[1]);
        else if (!windowCommand(words, !typed))
            transcript_->appendNote(tr("** %1 needs a simulation: a waveform file is open (Simulation > "
                                       "Start simulation...). Here "
                                       "work: add, delete, wave, configure wave, view, do")
                                        .arg(first));
    }
}

// ---------------------------------------------------------------------------------------------
// Open, close, reload

void SimWindow::setupWaveFile() {
    waveFile_ = new WaveFile(this);
    waveFile_->setAutoReload(openGuiSettings(settingsFile_)->value(kAutoReloadKey, true).toBool());
    connect(waveFile_, &WaveFile::reloaded, this,
            [this](const std::shared_ptr<WaveStore>& store, const QStringList& warnings) {
                showFileStore(store, true);
                noteFileWarnings(untold(warnings));
                statusBar()->showMessage(tr("%1 was read again").arg(waveFile_->path()), 8000);
                emit waveFileReloaded();
            });
    connect(waveFile_, &WaveFile::reloadFailed, this, [this](const QString& why) {
        lastError_ =
            tr("%1 changed but could not be read, the old data stays: %2").arg(waveFile_->path(), why);
        if (!untold({why}).isEmpty())
            transcript_->appendNote("** " + lastError_);
        else
            statusBar()->showMessage(lastError_, 8000);
    });
    connect(waveFile_, &WaveFile::changedOnDisk, this, [this] {
        statusBar()->showMessage(
            tr("%1 changed on disk (File > Reload waveform file)").arg(waveFile_->path()));
    });
    new WaveFileDrop(this, [this](const QStringList& files) {
        // The first file is shown (next to a running simulation it is a dataset), the others are datasets.
        if (openChosenWaveFile(files.first()))
            for (const QString& f : files.mid(1))
                openDataset(f);
    });

    wave_->setNameLevels(openGuiSettings(settingsFile_)->value(kNameLevelsKey, 0).toInt());
    connect(wave_, &WaveWidget::nameLevelsChanged, this, [this](int levels) {
        auto s = openGuiSettings(settingsFile_);
        s->setValue(kNameLevelsKey, levels);
        s->sync();
    });
}

void SimWindow::addWaveFileActions(QMenu* file) {
    QAction* open = file->addAction(tr("Open wave&form file..."), QKeySequence::Open, this, [this] {
        const QString p = QFileDialog::getOpenFileName(this, tr("Open waveform file"), {}, waveFileFilter());
        if (!p.isEmpty())
            openChosenWaveFile(p);
    });
    open->setObjectName("openWaveFile");
    open->setToolTip(tr("Show a finished waveform (FST or VCD) without a simulation"));
    QAction* reload = file->addAction(tr("&Reload waveform file"), this, [this] { reloadWaveFile(); });
    reload->setObjectName("reloadWaveFile");
    QAction* close = file->addAction(tr("Close waveform file"), this, [this] {
        if (maybeSaveWaveSetup(tr("Save them before closing the file?")))
            closeWaveFile();
    });
    close->setObjectName("closeWaveFile");
    QAction* automatic = file->addAction(tr("Reload when the file c&hanges"));
    automatic->setObjectName("autoReloadWaveFile");
    automatic->setCheckable(true);
    connect(automatic, &QAction::triggered, this, [this](bool on) {
        waveFile_->setAutoReload(on);
        auto s = openGuiSettings(settingsFile_);
        s->setValue(kAutoReloadKey, on);
        s->sync();
    });
    file->addAction(tr("Export waveform &image..."), this, [this] { wave_->showExportDialog(); });
    connect(file, &QMenu::aboutToShow, this, [this, reload, close, automatic] {
        reload->setEnabled(waveFile_->isOpen());
        close->setEnabled(waveFile_->isOpen());
        automatic->setChecked(waveFile_->autoReload());
    });
    file->addSeparator();
}

bool SimWindow::waveFileOpen() const {
    return waveFile_ != nullptr && waveFile_->isOpen();
}

QString SimWindow::waveFilePath() const {
    return waveFile_ != nullptr ? waveFile_->path() : QString();
}

bool SimWindow::openChosenWaveFile(const QString& path) {
    if (session_.running())
        return openWaveFile(path);
    const bool edited = waveUserEdited_;
    if (!maybeSaveWaveSetup(tr("Save them before opening %1?").arg(path)))
        return false;
    if (openWaveFile(path))
        return true;
    nothingOpened(edited);
    return false;
}

QStringList SimWindow::untold(const QStringList& messages) {
    static const QRegularExpression numbers(QStringLiteral("[0-9]+"));
    QStringList out;
    for (const QString& m : messages) {
        QString key = m;
        // ", 3 times" comes and goes with the count
        key.remove(QRegularExpression(QStringLiteral(", [0-9]+ times$")))
            .replace(numbers, QStringLiteral("0"));
        if (!toldOfFile_.contains(key)) {
            toldOfFile_.insert(key);
            out << m;
        }
    }
    return out;
}

void SimWindow::noteFileWarnings(const QStringList& warnings) {
    constexpr int kShown = 10;
    for (const QString& w : warnings.mid(0, kShown))
        transcript_->appendNote(tr("** Warning: %1").arg(w));
    if (warnings.size() > kShown)
        transcript_->appendNote(tr("** Warning: ... and %1 more").arg(warnings.size() - kShown));
}

bool SimWindow::openWaveFile(const QString& path) {
    if (session_.running()) {
        transcript_->appendNote(
            tr("A simulation is running: %1 is opened as a dataset next to it").arg(path));
        return openDataset(path);
    }
    lastError_.clear();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const WaveFileContents c = waveFile_->open(path);
    QApplication::restoreOverrideCursor();
    if (!c.store) {
        report(tr("The waveform file was not opened: %1").arg(c.error));
        return false;
    }
    // What is left of a simulation that ended goes; Restart can still start it again.
    reader_.reset();
    pollTimer_.stop();
    finished_ = false;
    resetDebugState();
    enterWaveSetup(QStringLiteral("file|") + QFileInfo(path).canonicalFilePath(), QFileInfo(path).fileName());
    wave_->clearEventMarkers();
    showFileStore(c.store, false);
    transcript_->setInputEnabled(true);
    transcript_->appendNote(
        tr("---- %1 (%2 signals), no simulation; add signals from Objects or with add wave ----")
            .arg(QFileInfo(path).fileName())
            .arg(c.store->signalCount()));
    toldOfFile_.clear();
    noteFileWarnings(untold(c.warnings));
    setWindowTitle(tr("lvdsim - %1").arg(QFileInfo(path).fileName()));
    if (auto* sd = findChild<QDockWidget*>("structureDock"); sd && !sd->isHidden())
        sd->raise();
    restorePendingWaveSetup();
    updateStatus();
    return true;
}

void SimWindow::showFileStore(const std::shared_ptr<WaveStore>& store, bool sameFile) {
    const std::shared_ptr<WaveStore> old = store_; // the panes point into it until they have the new one
    const QString scope = structure_->currentScope();
    const QString memory = memory_->currentMemory();
    store_ = store;
    storeAttached_ = true;
    if (sameFile) {
        wave_->replaceStore(store_);
    } else {
        // Rows of another design say nothing here; those of another run of the same design are what is
        // wanted.
        wave_->setStore(store_);
        if (!wave_->rowsFitWaveform() && wave_->rowCount() > 0) {
            applyingScript_ = true;
            wave_->clearWave();
            applyingScript_ = false;
            waveUserEdited_ = false;
        }
    }
    retimeDatasets();
    objects_->setStore(store_.get());
    transcript_->completer().setStore(store_.get());
    list_->setStore(store_);
    memory_->setStore(store_);
    structure_->setStore(store_.get());
    if (sameFile) {
        structure_->selectScope(scope);
        if (!memory.isEmpty())
            memory_->showMemory(memory);
    }
    updateStatus();
}

bool SimWindow::showDataset(const QString& name, QString* why) {
    std::shared_ptr<const WaveStore> st = datasets_.value(name).original;
    const int unit = store_ ? store_->timescaleExponent() : st->timescaleExponent();
    if (st->timescaleExponent() != unit) {
        std::uint64_t rounded = 0;
        auto r = lvd::wave::retimeStore(*st, unit, &rounded);
        if (!r.ok()) {
            *why = QString::fromStdString(r.error());
            return false;
        }
        if (rounded != 0)
            transcript_->appendNote(
                tr("** Warning: dataset %1 has a finer time unit than the waveform: %2 of "
                   "its changes are shown at a rounded time")
                    .arg(name)
                    .arg(rounded));
        st = std::make_shared<WaveStore>(std::move(r).value());
    }
    *why = wave_->addDataset(name, st);
    return why->isEmpty();
}

void SimWindow::retimeDatasets() {
    if (!store_)
        return;
    const QStringList names = datasets_.keys();
    for (const QString& name : names) {
        const auto shown = wave_->space().datasetShared(name.toStdString());
        if (shown && shown->timescaleExponent() == store_->timescaleExponent())
            continue;
        if (QString why; !showDataset(name, &why)) {
            wave_->removeDataset(name);
            transcript_->appendNote(tr("** Warning: dataset %1 cannot be shown with this waveform, it comes "
                                       "back with another one: %2")
                                        .arg(name, why));
        }
    }
}

void SimWindow::leaveWaveFile() {
    if (!waveFileOpen())
        return;
    waveFile_->close();
    const std::shared_ptr<WaveStore> old = store_;
    store_.reset();
    storeAttached_ = false;
    wave_->setStore(nullptr); // the rows stay: a simulation of the same design fills them
    objects_->setStore(nullptr);
    transcript_->completer().setStore(nullptr);
    list_->setStore(nullptr);
    memory_->setStore(nullptr);
    structure_->setStore(nullptr);
    setWindowTitle(tr("lvdsim"));
}

void SimWindow::closeWaveFile() {
    if (!waveFileOpen())
        return;
    storeWaveSetup();
    waveSetupKey_.clear();
    transcript_->appendNote(tr("---- %1 closed ----").arg(QFileInfo(waveFile_->path()).fileName()));
    leaveWaveFile();
    updateStatus();
}

void SimWindow::reloadWaveFile() {
    if (!waveFileOpen())
        return;
    toldOfFile_.clear();
    waveFile_->reload();
}

bool SimWindow::waitForWaveFile(int timeoutMs) {
    return waveFile_->waitForReload(timeoutMs);
}

} // namespace lvd::gui
