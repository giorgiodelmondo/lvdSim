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
#include <cctype>

namespace lvd::gui {

namespace {
constexpr char kGroup[] = "waveSetups";
constexpr int kMaxSetups = 20; ///< the oldest go
/// Packed: some thousand rows. More does not belong into the settings (the registry on Windows).
constexpr qsizetype kMaxRowsBytes = 32 * 1024;

/// Whether rows show signals of a dataset: its name with a colon stands in their paths and expressions.
bool rowsUse(const std::string& rows, const QString& dataset) {
    const std::string prefix = dataset.toStdString() + ":";
    for (std::size_t at = rows.find(prefix); at != std::string::npos; at = rows.find(prefix, at + 1))
        if (at == 0 || !(std::isalnum(static_cast<unsigned char>(rows[at - 1])) || rows[at - 1] == '_'))
            return true;
    return false;
}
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

QByteArray SimWindow::packedRows() const {
    if (wave_->rowCount() == 0)
        return {};
    const QByteArray rows = qCompress(QByteArray::fromStdString(wave_->displayModel().serialize()));
    return rows.size() <= kMaxRowsBytes ? rows : QByteArray();
}

void SimWindow::storeWaveSetup() {
    const bool discarded = std::exchange(waveSetupDiscarded_, false);
    // Not before the setup of the design was shown: a design that did not start must not overwrite it.
    if (waveSetupKey_.isEmpty() || waveSetupPending_ || discarded || wave_->store() == nullptr ||
        rowsOfAnotherDesign() || !restoreWaveSetups())
        return;
    auto s = openGuiSettings(settingsFile_);
    s->beginGroup(kGroup);
    s->remove(waveSetupKey_);
    if (!userLogs_.isEmpty()) { // also without rows
        s->setValue(waveSetupKey_ + "/name", waveSetupName_);
        s->setValue(waveSetupKey_ + "/saved", QDateTime::currentDateTimeUtc());
        s->setValue(waveSetupKey_ + "/logged", userLogs_);
    }
    if (const QByteArray rows = packedRows(); !rows.isEmpty()) {
        s->beginGroup(waveSetupKey_);
        s->setValue("name", waveSetupName_);
        s->setValue("saved", QDateTime::currentDateTimeUtc());
        s->setValue("rows", rows);
        s->setValue("view", wave_->viewScript());
        const std::string text = wave_->displayModel().serialize();
        QStringList datasets; // name, file, name, file ...: not those another design left open
        for (auto it = datasets_.cbegin(); it != datasets_.cend(); ++it)
            if (it->key == waveSetupKey_ || rowsUse(text, it.key()))
                datasets << it.key() << it->file;
        s->setValue("datasets", datasets);
        s->endGroup();
    } else if (wave_->rowCount() > 0) {
        transcript_->appendNote(
            tr("** Warning: the wave window has too many rows to be kept for the next start of %1; "
               "File > Save wave format keeps them in a file")
                .arg(waveSetupName_));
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
    if (key == waveSetupKey_) { // the same design again: the rows are there, a new run starts without cursors
        waveSetupDiscarded_ = false;
        return;
    }
    storeWaveSetup();
    waveSetupKey_ = key;
    waveSetupName_ = name;
    waveSetupPending_ = true;
    userLogs_ = restoreWaveSetups() ? openGuiSettings(settingsFile_)
                                          ->value(QLatin1String(kGroup) + '/' + key + "/logged")
                                          .toStringList()
                                    : QStringList();
    for (OpenDataset& d : datasets_)
        if (d.key.isEmpty()) // opened before any design: for this one
            d.key = key;
}

lvd::wave::DisplayModel SimWindow::storedRows() const {
    const QByteArray packed = openGuiSettings(settingsFile_)
                                  ->value(QLatin1String(kGroup) + '/' + waveSetupKey_ + "/rows")
                                  .toByteArray();
    if (packed.isEmpty())
        return {};
    auto rows = lvd::wave::DisplayModel::parse(qUncompress(packed).toStdString());
    return rows.ok() ? std::move(rows).value() : lvd::wave::DisplayModel();
}

void SimWindow::clearRowsOfAnotherDesign() {
    applyingScript_ = true;
    wave_->clearWave();
    applyingScript_ = false;
    waveUserEdited_ = false;
}

void SimWindow::restorePendingWaveSetup() {
    if (!waveSetupPending_ || !storeAttached_ || (session_.running() ? session_.busy() : !waveFileOpen()))
        return;
    waveSetupPending_ = false;
    // Rows that a script or the user put there for this design stay. Those of the design before were stored
    // for it: they give way to stored ones, and stay when there are none and they show something here
    // (another run in another file, say).
    const bool own = wave_->rowCount() > 0 && !rowsOfAnotherDesign() &&
                     (!waveRowsKey_.isEmpty() || wave_->rowsFitWaveform());
    const bool on = restoreWaveSetups();
    if (on && rowsOfAnotherDesign() && !wave_->rowsFitWaveform())
        clearRowsOfAnotherDesign();
    waveRowsKey_ = waveSetupKey_;
    if (!on)
        return;
    auto s = openGuiSettings(settingsFile_);
    s->beginGroup(kGroup);
    s->beginGroup(waveSetupKey_);
    if (!s->contains("rows"))
        return;
    const QStringList datasets = s->value("datasets").toStringList();
    for (qsizetype i = 0; i + 1 < datasets.size(); i += 2) {
        const QString &name = datasets[i], &file = datasets[i + 1];
        if (const auto open = datasets_.find(name); open != datasets_.end()) {
            if (open->file == file)
                open->key = waveSetupKey_;
            if (open->key == waveSetupKey_)
                continue; // the same, or one a script opened for this design
            closeDataset(name);
        }
        if (openDataset(file, name)) // says so when the file is gone
            datasets_[name].restored = true;
    }

    if (!own) {
        lvd::wave::DisplayModel rows = storedRows();
        if (!rows.root().children.empty()) {
            wave_->setDisplayModel(std::move(rows));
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

void SimWindow::makeRoomForScript(const std::function<std::size_t(lvd::wave::DisplayModel&)>& add) {
    if (!applyingScript_)
        return;
    if (wave_->rowCount() == 0) {
        waveRowsKey_ = waveSetupKey_; // the rows that come are of this design
        return;
    }
    if (!waveRowsRestored_ && !(waveSetupPending_ && rowsOfAnotherDesign() && restoreWaveSetups()))
        return;
    lvd::wave::DisplayModel trial;
    if (add(trial) == 0)
        return;
    waveRowsRestored_ = false;
    wave_->clearWave();
    waveUserEdited_ = false;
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
    connect(wave_, &WaveWidget::structureChanged, this, [this] {
        waveRowsRestored_ = waveRowsRestored_ && applyingScript_;
        // A startup script that only removes some of the earlier rows does not make the rest its own.
        if (!waveSetupPending_ || !applyingScript_ || wave_->rowCount() == 0)
            waveRowsKey_ = waveSetupKey_;
    });
}

} // namespace lvd::gui
