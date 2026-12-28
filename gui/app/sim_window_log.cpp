// SPDX-License-Identifier: GPL-3.0-or-later
// SimWindow: which signals the simulator records. With "Record all signals" off (the default) nvc starts with
// --log=none and is told to log what the windows show; what was logged stays so until `nolog`.
#include "app/log_names.hpp"
#include "app/objects_pane.hpp"
#include "app/portable_mode.hpp"
#include "app/sim_window.hpp"
#include "app/transcript_widget.hpp"
#include "sim/debug_commands.hpp"
#include "wave/list_model.hpp"
#include "wave/list_window.hpp"
#include "wave/memory_window.hpp"
#include "wave/view_state.hpp"
#include "wave/wave_widget.hpp"

#include <lvdwave/memory.hpp>
#include <lvdwave/wave_commands.hpp>

#include <QAction>
#include <QDockWidget>
#include <QMenu>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>

#include <algorithm>

namespace lvd::gui {

namespace {
const QString kLog = QStringLiteral("log");
const QString kNolog = QStringLiteral("nolog");
/// log and nolog commands of the user that are repeated for the next session of the design.
constexpr qsizetype kMaxUserLogs = 200;
} // namespace

void SimWindow::setupRecording(QMenu* sim) {
    recordAllAction_ = sim->addAction(tr("Record a&ll signals"));
    recordAllAction_->setObjectName("recordAll");
    recordAllAction_->setCheckable(true);
    recordAllAction_->setChecked(recordAll_);
    recordAllAction_->setToolTip(
        tr("Off: only the signals shown in Wave, List and Memory and those of the log command are recorded, "
           "which is much faster and takes less memory; a signal added later has no earlier history. "
           "Changes the running simulation, too."));
    connect(recordAllAction_, &QAction::toggled, this, [this](bool on) { setRecordAll(on); });

    connect(wave_, &WaveWidget::structureChanged, this, [this] { recordShownSignals(); });
    connect(list_->model(), &ListModel::columnsChanged, this, [this] { recordShownSignals(); });
    connect(memory_, &MemoryWindow::memorySelected, this, [this] { recordShownSignals(); });
    if (auto* dock = findChild<QDockWidget*>("memoryDock"))
        connect(dock, &QDockWidget::visibilityChanged, this, [this] { recordShownSignals(); });
    connect(objects_, &ObjectsPane::logRequested, this,
            [this](const QStringList& paths, bool on) { logSignals(paths, on); });
    objects_->setLogGate([this] { return logBlocker(); });
}

QString SimWindow::logBlocker() const {
    if (waveFileOpen())
        return tr("This is a waveform file: nothing is being recorded");
    if (!session_.running())
        return tr("Needs a running simulation");
    if (kernelWithoutLog_)
        return tr("This nvc records every signal");
    return {};
}

void SimWindow::setRecordAll(bool on) {
    const bool changed = recordAll_ != on;
    recordAll_ = on;
    if (recordAllAction_ != nullptr && recordAllAction_->isChecked() != on) {
        const QSignalBlocker block(recordAllAction_);
        recordAllAction_->setChecked(on);
    }
    auto s = openGuiSettings(settingsFile_);
    s->setValue(kRecordAllSettingKey, on);
    s->sync();
    if (!changed || !session_.running() || kernelWithoutLog_ || !storeAttached_)
        return;
    sessionRecordsAll_ = on;
    if (on) {
        sendLogCommands({logAllCommand(kLog)});
        noteRecording(tr("All signals are recorded %1").arg(recordingStart()));
        return;
    }
    // Back to what is shown, and what the user had asked for. A signal that is switched off and on at one
    // time loses nothing.
    recordShown_ = shownPaths();
    QStringList names;
    for (const std::string& p : recordShown_)
        names << kernelSignalName(*store_, store_->findSignal(p));
    sendLogCommands(QStringList{logAllCommand(kNolog)} + logCommands(kLog, names) + userLogs_);
    noteRecording(tr("Only the signals shown and logged are recorded %1").arg(recordingStart()));
}

std::set<std::string> SimWindow::shownPaths() const {
    std::set<std::string> out = shownSignalPaths(wave_->displayModel(), wave_->space());
    for (const ListModel::Column& c : list_->model()->signalColumns()) {
        if (!c.path.empty() && c.path.front() == '=')
            addExpressionPaths(c.path.substr(1), wave_->space(), out);
        else if (lvd::wave::WaveSpace::split(c.path).dataset.empty() && store_ &&
                 store_->findSignal(c.path) != lvd::wave::kNoSignal)
            out.insert(c.path);
    }
    // One word stands for the whole memory. The window picks a memory by itself: only one that can be seen.
    const auto* dock = findChild<QDockWidget*>("memoryDock");
    if (store_ && dock != nullptr && !dock->isHidden()) {
        const std::string current = memory_->currentMemory().toStdString();
        if (!current.empty())
            for (const lvd::wave::MemoryInfo& m : lvd::wave::findMemories(*store_))
                if (m.path == current)
                    for (const lvd::wave::SignalId id : m.words)
                        if (id != lvd::wave::kNoSignal) {
                            out.insert(store_->pathOf(id));
                            break;
                        }
    }
    return out;
}

void SimWindow::recordShownSignals() {
    // Until the first prompt only the commands of scripts count: what the stream says is not read yet, and
    // the rows that were there before are logged by the start itself.
    if (!session_.running() || !storeAttached_ || !store_ || (!recordingKnown_ && !inNotice_))
        return;
    std::set<std::string> shown = shownPaths();
    QStringList names;
    int off = 0;
    for (const std::string& p : shown) {
        if (recordShown_.count(p) != 0) // the user may have stopped it
            continue;
        const lvd::wave::SignalId id = store_->findSignal(p);
        const bool recorded = store_->recording(id);
        off += recorded ? 0 : 1;
        // The stream tells of a signal that was stopped only when the time step is over, so what seems to be
        // recorded is asked for, too. A command has done it itself.
        if (!recorded || !inNotice_)
            names << kernelSignalName(*store_, id);
    }
    recordShown_ = std::move(shown);
    if (names.isEmpty() || (off == 0 && sessionRecordsAll_))
        return;
    // Said by a command, the simulator has logged it already; this catches names the two read differently.
    const QString text = tr("%n signal(s) recorded %1", "", off);
    const QString start = recordingStart();
    sendLogCommands(logCommands(kLog, names));
    if (!inNotice_ && off > 0)
        noteRecording(text.arg(start));
}

QString SimWindow::recordingStart() const {
    if (session_.busy())
        return tr("from the end of this run");
    const double end = store_ ? static_cast<double>(store_->endTime()) : 0;
    if (end <= 0 || !store_)
        return tr("from the start");
    return tr("from %1").arg(QString::fromStdString(formatTime(end, store_->timescaleExponent())));
}

void SimWindow::noteRecording(const QString& text) {
    statusBar()->showMessage(text, 15000);
}

void SimWindow::sendLogCommands(const QStringList& commands) {
    // Quiet, and in the order of the shell: during a run they wait for its end.
    for (const QString& c : commands)
        ask(
            c, [this](const QString&) { pollNow(); },
            [this](const QString& error) {
                if (error.contains(QLatin1String("no log command"))) { // started with everything recorded
                    if (std::exchange(kernelWithoutLog_, true))
                        return;
                    statusBar()->clearMessage();
                }
                transcript_->appendNote(tr("** Recording: %1").arg(error));
            });
}

void SimWindow::logSignals(const QStringList& storePaths, bool on) {
    if (!logBlocker().isEmpty() || !store_)
        return;
    QStringList names;
    for (const QString& p : storePaths) {
        const lvd::wave::SignalId id = store_->findSignal(p.toStdString());
        if (id == lvd::wave::kNoSignal)
            continue;
        const QString n = kernelSignalName(*store_, id);
        if (!names.contains(n))
            names << n;
    }
    if (names.isEmpty())
        return;
    const QString command = on ? kLog : kNolog;
    const QStringList commands = logCommands(command, names);
    for (const QString& c : commands)
        rememberLog(c);
    const QString start = recordingStart();
    sendLogCommands(commands);
    noteCommand(command + QLatin1Char(' ') + names.mid(0, 5).join(QLatin1Char(' ')) +
                (names.size() > 5 ? QStringLiteral(" ...") : QString()));
    noteRecording(on ? tr("%n signal(s) recorded %1", "", static_cast<int>(names.size())).arg(start)
                     : tr("%n signal(s) not recorded %1", "", static_cast<int>(names.size())).arg(start));
}

void SimWindow::rememberLog(const QString& command) {
    userLogs_.removeAll(command);
    userLogs_ << command;
    if (userLogs_.size() > kMaxUserLogs)
        userLogs_.removeFirst();
}

void SimWindow::logNotice(const QStringList& words, bool byScript) {
    // The simulator did it. A command of the user is repeated for the next session of this design; a script
    // says it again itself.
    if (byScript)
        return;
    QString command = QStringLiteral("::lvd::repeatLog");
    for (const QString& w : words)
        command += QLatin1Char(' ') + tclWord(w);
    if (words.contains(QStringLiteral("/*")) &&
        (words.contains(QStringLiteral("-r")) || words.contains(QStringLiteral("-recursive"))) &&
        words.size() == 3)
        userLogs_.clear(); // it overrides all before
    rememberLog(command);
}

QStringList SimWindow::startLogCommands(const lvd::wave::WaveStore* before, bool sameDesign) {
    // Called when the rows, and the stored setup of the design, are known and nothing runs yet.
    recordingKnown_ = false;
    if (sessionRecordsAll_)
        return {};
    if (sameDesign && before != nullptr && before->signalCount() > 0 && !previousRecordedAll_) {
        // The state it had, also for signals that are not shown any more. Rows the design did not have before
        // are looked at when it is up; those the user stopped stay as they are.
        std::set<std::string> kept;
        for (const std::string& p : recordShown_)
            if (before->findSignal(p) != lvd::wave::kNoSignal)
                kept.insert(p);
        recordShown_ = std::move(kept);
        QStringList unknown; // rows of before the waveform had them
        for (const QString& n : kernelNamesOfRows(wave_->displayModel()))
            unknown << n;
        QStringList commands = recordingAsIn(*before);
        std::set<std::string> known;
        for (lvd::wave::SignalId i = 0; i < before->signalCount(); ++i)
            known.insert(kernelSignalName(*before, i).toStdString());
        unknown.removeIf([&](const QString& n) { return known.count(n.toStdString()) != 0; });
        return commands + logCommands(kLog, unknown);
    }
    recordShown_.clear();
    QStringList names = kernelNamesOfRows(wave_->displayModel());
    if (waveSetupPending_ && restoreWaveSetups()) {
        const lvd::wave::DisplayModel stored = storedRows();
        if (!stored.root().children.empty())
            names = kernelNamesOfRows(stored);
        recordShown_ = rowPaths(stored);
    }
    for (const ListModel::Column& c : list_->model()->signalColumns())
        if (!c.path.empty() && c.path.front() != '=' && lvd::wave::WaveSpace::split(c.path).dataset.empty())
            names << kernelSignalName(c.path);
    names.removeAll(QString());
    names.removeDuplicates();
    // Without a nolog of the user every row is recorded: then those whose name was not understood are found
    // when the design is up.
    if (std::none_of(userLogs_.begin(), userLogs_.end(),
                     [](const QString& c) { return c.contains(QLatin1String("nolog")); }))
        recordShown_.clear();
    return logCommands(kLog, names) + userLogs_;
}

void SimWindow::recordingUnderstood() {
    if (std::exchange(recordingKnown_, true))
        return;
    recordShownSignals();
}

void SimWindow::extendLogMenu(QMenu* menu, const QString& clickedPath) {
    // The rows that are selected; the one clicked on when nothing is.
    std::set<std::string> paths;
    if (store_) {
        const std::vector<lvd::wave::ItemId> ids = wave_->selectedItemIds();
        lvd::wave::DisplayModel chosen;
        const std::function<void(const lvd::wave::DisplayItem&)> pick =
            [&](const lvd::wave::DisplayItem& it) {
                if (std::find(ids.begin(), ids.end(), it.id) != ids.end()) {
                    chosen.root().children.push_back(it);
                    return;
                }
                for (const lvd::wave::DisplayItem& c : it.children)
                    pick(c);
            };
        pick(wave_->displayModel().root());
        paths = shownSignalPaths(chosen, wave_->space());
        if (paths.empty() && lvd::wave::WaveSpace::split(clickedPath.toStdString()).dataset.empty() &&
            store_->findSignal(clickedPath.toStdString()) != lvd::wave::kNoSignal)
            paths.insert(clickedPath.toStdString());
    }
    QStringList list;
    bool on = false, off = false;
    for (const std::string& p : paths) {
        (store_->recording(store_->findSignal(p)) ? on : off) = true;
        list << QString::fromStdString(p);
    }
    const QString why = list.isEmpty() ? tr("Only for signals of the running simulation") : logBlocker();
    addLogActions(menu, why, on, off, [this, list](bool start) { logSignals(list, start); });
}

bool SimWindow::restartWithoutLog() {
    if (!logRefused_ || kernelWithoutLog_ || session_.lastEnd().kind != SimulatorEnd::Kind::StartupFailure)
        return false;
    logRefused_ = false;
    kernelWithoutLog_ = true;
    transcript_->appendNote(
        tr("** Warning: this nvc cannot record selected signals only (it has no option --log): "
           "started again, recording every signal"));
    // The process is still on its way out. The same start again; restartSimulation() keeps other arguments.
    const QStringList args = previousArgs_, last = lastArgs_;
    const bool again = relaunched_;
    pending_.clear();
    failures_.clear();
    QMetaObject::invokeMethod(
        this,
        [this, args, last, again] {
            relaunching_ = again;
            startSimulation(args);
            relaunching_ = false;
            lastArgs_ = last;
        },
        Qt::QueuedConnection);
    return true;
}

} // namespace lvd::gui
