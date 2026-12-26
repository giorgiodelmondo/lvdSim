// SPDX-License-Identifier: GPL-3.0-or-later
// SimWindow: the wave window as it was left, per design and per waveform file: rows, cursors, zoom, column
// widths and the open datasets, kept in the settings and shown again when the design or file is opened the
// next time.
#include "app/portable_mode.hpp"
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "wave/wave_widget.hpp"

#include <lvdwave/display_model.hpp>

#include <QAction>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QMenu>
#include <QSettings>

#include <algorithm>

namespace lvd::gui {

namespace {
constexpr char kGroup[] = "waveSetups";
constexpr int kMaxSetups = 20;               ///< the oldest go
constexpr qsizetype kMaxRowsBytes = 1 << 20; ///< packed; more does not belong into a settings file
} // namespace

QString SimWindow::waveSetupKeyOf(const QString& what) {
    return QString::fromLatin1(QCryptographicHash::hash(what.toUtf8(), QCryptographicHash::Sha1).toHex());
}

bool SimWindow::restoreWaveSetups() const {
    return openGuiSettings(settingsFile_)->value(kRestoreWaveKey, true).toBool();
}

void SimWindow::setRestoreWaveSetups(bool on) {
    auto s = openGuiSettings(settingsFile_);
    s->setValue(kRestoreWaveKey, on);
    s->sync();
}

void SimWindow::storeWaveSetup() {
    const bool discarded = std::exchange(waveSetupDiscarded_, false);
    // Not before the setup of the design was shown: a design that did not start must not overwrite it.
    if (waveSetupKey_.isEmpty() || waveSetupPending_ || discarded || wave_->store() == nullptr ||
        !restoreWaveSetups())
        return;
    auto s = openGuiSettings(settingsFile_);
    s->beginGroup(kGroup);
    s->remove(waveSetupKey_);
    if (wave_->rowCount() > 0) {
        const QByteArray rows = qCompress(QByteArray::fromStdString(wave_->displayModel().serialize()));
        if (rows.size() <= kMaxRowsBytes) {
            s->beginGroup(waveSetupKey_);
            s->setValue("name", waveSetupName_);
            s->setValue("saved", QDateTime::currentDateTimeUtc());
            s->setValue("rows", rows);
            s->setValue("view", wave_->viewScript());
            QStringList datasets; // name, file, name, file ...
            for (const QString& n : wave_->datasetNames())
                if (datasetFiles_.contains(n))
                    datasets << n << datasetFiles_.value(n);
            s->setValue("datasets", datasets);
            s->endGroup();
        }
    }
    QStringList keys = s->childGroups();
    std::sort(keys.begin(), keys.end(), [&](const QString& a, const QString& b) {
        return s->value(a + "/saved").toDateTime() > s->value(b + "/saved").toDateTime();
    });
    for (const QString& k : keys.mid(kMaxSetups))
        s->remove(k);
    s->endGroup();
    s->sync();
}

void SimWindow::enterWaveSetup(const QString& what, const QString& name) {
    const QString key = waveSetupKeyOf(what);
    if (key == waveSetupKey_)
        return; // the same design again: the rows are there, a new run starts without cursors
    storeWaveSetup();
    waveSetupKey_ = key;
    waveSetupName_ = name;
    waveSetupPending_ = true;
}

void SimWindow::restorePendingWaveSetup() {
    if (!waveSetupPending_ || !storeAttached_ || (session_.running() ? session_.busy() : !waveFileOpen()))
        return;
    waveSetupPending_ = false;
    if (!restoreWaveSetups())
        return;
    auto s = openGuiSettings(settingsFile_);
    s->beginGroup(kGroup);
    s->beginGroup(waveSetupKey_);
    if (!s->contains("rows"))
        return;
    const QStringList datasets = s->value("datasets").toStringList();
    for (qsizetype i = 0; i + 1 < datasets.size(); i += 2)
        if (!wave_->datasetNames().contains(datasets[i]))
            openDataset(datasets[i + 1], datasets[i]); // says so when the file is gone

    // Rows that a script or the user put there stay; rows of another design give way.
    if (!wave_->rowsFitWaveform()) {
        auto rows = lvd::wave::DisplayModel::parse(qUncompress(s->value("rows").toByteArray()).toStdString());
        if (rows.ok() && !rows.value().root().children.empty()) {
            wave_->setDisplayModel(std::move(rows).value());
            waveUserEdited_ = false;
            waveLayoutModified_ = false;
            waveRowsRestored_ = true;
            transcript_->appendNote(
                tr("The wave window is as it was left the last time (%1 rows)").arg(wave_->rowCount()));
        }
    }
    if (wave_->cursorCount() == 0 && wave_->autoFit()) // else the script chose
        wave_->runViewScript(s->value("view").toString());
}

void SimWindow::dropRestoredRows() {
    if (!waveRowsRestored_ || !applyingScript_)
        return;
    waveRowsRestored_ = false;
    wave_->clearWave();
}

void SimWindow::setupWaveRestore(QMenu* file) {
    QAction* restore = file->addAction(tr("Restore the wave window of each design"));
    restore->setObjectName("restoreWaveSetup");
    restore->setCheckable(true);
    restore->setToolTip(
        tr("Keep rows, cursors, zoom, column widths and datasets for the next start of the same "
           "design or waveform file"));
    connect(restore, &QAction::triggered, this, [this](bool on) { setRestoreWaveSetups(on); });
    connect(file, &QMenu::aboutToShow, this, [this, restore] { restore->setChecked(restoreWaveSetups()); });
    connect(wave_, &WaveWidget::structureChanged, this,
            [this] { waveRowsRestored_ = waveRowsRestored_ && applyingScript_; });
}

} // namespace lvd::gui
