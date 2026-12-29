// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/sim_inspector.hpp"

#include "app/breakpoint_dialogs.hpp"
#include "app/breakpoint_pane.hpp"
#include "app/declaration_locator.hpp"
#include "app/force_dialogs.hpp"
#include "app/forces_pane.hpp"
#include "app/locals_pane.hpp"
#include "app/objects_pane.hpp"
#include "app/portable_mode.hpp"
#include "app/processes_pane.hpp"
#include "app/sim_window.hpp"
#include "app/source_names.hpp"
#include "app/source_pane.hpp"
#include "app/transcript_widget.hpp"
#include "app/watch_pane.hpp"
#include "sim/parsers/memory_replies.hpp"
#include "sim/shell_queries.hpp"
#include "wave/icons.hpp"
#include "wave/memory_window.hpp"
#include "wave/wave_widget.hpp"

#include <lvdwave/wave_space.hpp>

#include <QAction>
#include <QDockWidget>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QStatusBar>
#include <QToolTip>

#include <cmath>

namespace lvd::gui {

namespace {

constexpr char kObjectsViewKey[] = "objects/view";

QString conditionKey(const QString& design) {
    return QStringLiteral("debug/conditions/") + design;
}
QString watchKey(const QString& design) {
    return QStringLiteral("debug/watch/") + design;
}

/// The design part of the settings keys, the same as for the line breakpoints.
QString designOf(const QStringList& vsimArgs) {
    return SimWindow::lineBreakpointKey(vsimArgs).section(QLatin1Char('/'), -1);
}

} // namespace

SimInspector::SimInspector(SimWindow& window)
    : QObject(&window)
    , w_(window) {
    watch_ = new WatchPane(&w_);
    auto* watchDock = new QDockWidget(tr("Watch"), &w_);
    watchDock->setObjectName("watchDock");
    watchDock->setWidget(watch_);
    forces_ = new ForcesPane(&w_);
    auto* forcesDock = new QDockWidget(tr("Forces"), &w_);
    forcesDock->setObjectName("forcesDock");
    forcesDock->setWidget(forces_);

    runToCursor_ = new QAction(makeIcon(Icon::RunToCursor), tr("Run to cursor"), this);
    runToCursor_->setObjectName("runToCursor");
    runToCursor_->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F10));
    runToCursor_->setShortcutContext(Qt::WindowShortcut);
    connect(runToCursor_, &QAction::triggered, this, [this] { runToCursor(); });
    watch_->clearValues(tr("no simulation"));
    forces_->setBlocked(tr("No simulation is running"));
}

SimInspector::~SimInspector() = default;

void SimInspector::askObjects(const QString& region) {
    quiet(objectsQuery(regionInKernel_.value(region, region)), [this, region](const QString& json) {
        // The simulator prefers its own paths: ask again for the instance the waveform has at this one.
        if (const QString other = otherRegionOf(json);
            !other.isEmpty() && !regionInKernel_.contains(region)) {
            regionInKernel_.insert(region, other);
            askObjects(region);
            return;
        }
        auto r = parseObjectsReply(json);
        if (!r.ok()) {
            w_.objects_->setRegionFailed(region);
            return;
        }
        QVector<SimObject> objects = r.value();
        if (const QString there = regionInKernel_.value(region); !there.isEmpty())
            for (SimObject& o : objects)
                if (o.inside.isEmpty() && o.path.startsWith(there))
                    o.inside = o.path.mid(there.size());
        w_.objects_->setRegionObjects(region, objects);
    });
}

void SimInspector::connectPanes() {
    w_.memory_->setLiveReader([this](const LiveMemory& m, std::size_t first, std::size_t count,
                                     std::function<void(const LiveWords&)> done) {
        return readMemory(m, first, count, std::move(done));
    });
    connect(w_.memory_, &MemoryWindow::requestFailed, this,
            [this](const QString& error) { w_.transcript_->appendNote(tr("** add mem: %1").arg(error)); });
    ObjectsPane* objects = w_.objects_;
    {
        auto s = openGuiSettings(w_.settingsFile_);
        objects->applyViewSettings(s->value(QLatin1String(kObjectsViewKey)).toMap());
    }
    connect(objects, &ObjectsPane::viewSettingsChanged, this, [this] {
        auto s = openGuiSettings(w_.settingsFile_);
        s->setValue(QLatin1String(kObjectsViewKey), w_.objects_->viewSettings());
        s->sync();
    });
    objects->setForceGate([this] { return forceBlocker(); });
    connect(objects, &ObjectsPane::regionWanted, this, &SimInspector::askObjects);
    connect(objects, &ObjectsPane::valuesWanted, this, [this](const QString& region) {
        quiet(objectValuesQuery(regionInKernel_.value(region, region)), [this, region](const QString& json) {
            const auto r = parseValuesReply(json);
            if (r.ok())
                w_.objects_->setRegionValues(region, r.value());
            else
                w_.objects_->setRegionFailed(region);
        });
    });
    connect(objects, &ObjectsPane::viewObjectDeclarationRequested, this,
            [this](const QString& path) { w_.viewDeclaration(path); });
    connect(objects, &ObjectsPane::addToWatch, this, &SimInspector::addToWatch);
    connect(objects, &ObjectsPane::forceRequested, this, &SimInspector::openForce);
    connect(objects, &ObjectsPane::clockRequested, this, &SimInspector::openClock);
    connect(objects, &ObjectsPane::releaseRequested, this, &SimInspector::release);

    connect(watch_, &WatchPane::valuesWanted, this, &SimInspector::askWatch);
    connect(watch_, &WatchPane::itemsChanged, this, [this] {
        if (designKey_.isEmpty())
            designKey_ = designOf({});
        auto s = openGuiSettings(w_.settingsFile_);
        if (watch_->count() == 0)
            s->remove(watchKey(designKey_));
        else
            s->setValue(watchKey(designKey_), watch_->serialize());
        s->sync();
    });
    connect(forces_, &ForcesPane::releaseRequested, this, &SimInspector::release);
    connect(forces_, &ForcesPane::releaseAllRequested, this,
            [this] { release({QStringLiteral("*")}); }); // `noforce *`

    w_.locals_->setWatchGate([this]() -> QString {
        if (!w_.stoppedAtSource_)
            return tr("Not stopped at a source line");
        if (w_.frames_.value(w_.selectedFrame_).kind != QLatin1String("process"))
            return tr("Only the variables of a process can be watched, not those of a subprogram");
        return {};
    });
    connect(w_.locals_, &LocalsPane::addToWatchRequested, this, [this](const QString& variable) {
        addToWatch(
            {w_.frames_.value(w_.selectedFrame_).name + QLatin1Char('/') + w_.locals_->pathName(variable)});
    });

    SourceView* view = w_.source_->view();
    view->setMenuExtender([this](QMenu* menu, const QString& name) { extendSourceMenu(menu, name); });
    connect(view, &SourceView::nameHovered, this, [this](const QString& name, const QPoint& at) {
        const int serial = ++hoverSerial_;
        valueOfName(name, [this, serial, at](const QString& text) {
            if (serial == hoverSerial_)
                QToolTip::showText(at, text, w_.source_->view()->viewport());
        });
    });
    connect(w_.source_, &SourcePane::breakpointEnableRequested, this,
            [this](const QString& f, int l, bool on) { w_.setLineBreakpointEnabled(f, l, on); });
    connect(w_.source_, &SourcePane::breakpointPropertiesRequested, this,
            &SimInspector::openBreakpointProperties);
    w_.wave_->setMenuExtender(
        [this](QMenu* menu, const QString& path, int bit) { extendWaveMenu(menu, path, bit); });

    BreakpointPane* bps = w_.breakpoints_;
    connect(bps, &BreakpointPane::linePropertiesRequested, this, &SimInspector::openBreakpointProperties);
    connect(bps, &BreakpointPane::conditionAddRequested, this, [this] { openConditionDialog(0); });
    connect(bps, &BreakpointPane::conditionPropertiesRequested, this, &SimInspector::openConditionDialog);
    connect(bps, &BreakpointPane::conditionEnableRequested, this, &SimInspector::enableCondition);
    connect(bps, &BreakpointPane::conditionDeleteRequested, this, &SimInspector::deleteCondition);
}

// ---- life of a session
// -------------------------------------------------------------------------------------

void SimInspector::loadDesign(const QStringList& vsimArgs) {
    const QString key = designOf(vsimArgs);
    if (key == designKey_)
        return;
    auto s = openGuiSettings(w_.settingsFile_);
    const QStringList watched = s->value(watchKey(key)).toStringList();
    ConditionList conditions = ConditionList::deserialize(s->value(conditionKey(key)).toStringList());
    savedConditions_ = conditions.serialize();
    if (!designKnown_ && !vsimArgs.isEmpty()) {
        // Made before any design was known: they go with the first design that is started, in addition to
        // what that one has.
        const QStringList made = watch_->serialize();
        watch_->load(watched + made);
        if (!made.isEmpty()) {
            s->remove(watchKey(designKey_));
            s->setValue(watchKey(key), watch_->serialize());
        }
        if (!conditions_.isEmpty()) {
            s->remove(conditionKey(designKey_));
            conditions.addMissing(conditions_);
        }
        designKnown_ = true;
    } else {
        watch_->load(watched);
    }
    designKey_ = key;
    conditions_ = conditions;
    s->sync();
    conditionsChanged();
}

void SimInspector::addStartCommands(QStringList& commands, bool again) {
    if (forceDialog_)
        forceDialog_->giveUp(tr("The simulation was started again before the answer came"));
    if (!again)
        conditions_.removeMadeByScript(); // the script makes them again
    conditions_.resetKernelState();
    deletedIds_.clear();
    startKeys_.clear();
    regionInKernel_.clear();
    features_ = {};
    ready_ = false;
    for (const WhenCondition& c : conditions_.items()) {
        if (!c.enabled)
            continue;
        // Quiet: a kernel without conditions says so in the list, not with an error in the transcript.
        commands << quietCommand(whenCommand(c.condition, c.script, c.label));
        WhenCondition* own = conditions_.find(c.key);
        own->state = LineBreakpoint::State::Pending;
        startKeys_.push_back({own->key, ++own->sent});
    }
    w_.objects_->setLiveObjects(false);
    w_.objects_->setPaused(true);
    watch_->clearValues(tr("the design is starting"));
    memoriesAsked_ = false;
    w_.memory_->clearLiveMemories(MemoryWindow::LiveState::Waiting);
    forces_->setForces({});
}

void SimInspector::started(const QVector<int>& indices) {
    for (int i = 0; i < indices.size() && i < startKeys_.size(); ++i) {
        const int key = startKeys_[i].first, serial = startKeys_[i].second;
        w_.pending_.insert(
            indices[i], [this, key, serial](const QString& json) { conditionAnswered(key, serial, json); });
    }
    dirty_ = true;
    conditionsChanged();
}

void SimInspector::firstPrompt() {
    quiet(shellFeaturesQuery(), [this](const QString& json) {
        const auto f = parseShellFeatures(json);
        features_ = f.ok() ? f.value() : ShellFeatures{};
        ready_ = true;
        dirty_ = true;
        w_.objects_->setLiveObjects(features_.objects);
        if (!features_.objects)
            w_.memory_->clearLiveMemories(MemoryWindow::LiveState::None);
    });
}

void SimInspector::commandSent(const QString& command) {
    // Reading again would clear the marks of the values that the last run changed.
    static const QRegularExpression shows(QStringLiteral(
        "^\\s*(add|bd|bp|breakpoint|configure|delete|describe|echo|examine|exa|find|help|locals|nowhen|"
        "processes|puts|radix|show|stack|transcript|view|wave|when|write)\\b[^;\\[\\n]*$"));
    if (command.trimmed().isEmpty() || shows.match(command).hasMatch())
        return;
    dirty_ = true;
    w_.objects_->setPaused(true);
}

void SimInspector::restarted() {
    for (const WhenCondition& c : conditions_.items())
        conditions_.find(c.key)->hits = 0;
    conditionsChanged();
    dirty_ = true;
}

void SimInspector::idle() {
    if (!ready_ || !w_.session_.running())
        return;
    if (forceDialog_)
        forceDialog_->giveUp(tr("The simulator did not answer"));
    if (std::exchange(dirty_, false)) {
        w_.objects_->valuesOutdated();
        watch_->valuesOutdated();
        w_.memory_->liveValuesOutdated();
        askWatch();
        askForces();
    }
    askMemories();
    w_.objects_->setPaused(false);
}

void SimInspector::ended() {
    ready_ = false;
    features_ = {};
    ++hoverSerial_;
    if (forceDialog_)
        forceDialog_->giveUp(tr("The simulation ended before the answer came"));
    w_.objects_->setLiveObjects(false);
    watch_->clearValues(tr("no simulation"));
    w_.memory_->clearLiveMemories(MemoryWindow::LiveState::None);
    forces_->setForces({});
    conditions_.resetKernelState();
    conditionsChanged();
}

void SimInspector::updateActions() {
    const QString why = forceBlocker();
    forces_->setBlocked(why);
    if (forceDialog_)
        forceDialog_->setBlocked(why);
    const bool live = w_.session_.running();
    runToCursor_->setEnabled(live && !w_.stoppedAtSource_);
    runToCursor_->setToolTip(
        !live                 ? tr("Run to the time of the active wave cursor (no simulation is running)")
        : w_.stoppedAtSource_ ? tr("Run to the time of the active wave cursor (stopped at a source line: "
                                   "Continue first)")
                              : tr("Run to the time of the active wave cursor (Ctrl+F10)"));
}

int SimInspector::quiet(const QString& command, std::function<void(const QString&)> done) {
    if (!w_.session_.running())
        return -1;
    return w_.request(command.startsWith(QLatin1String(kQuietPrefix)) ? command : quietCommand(command),
                      std::move(done));
}

// ---- values
// ------------------------------------------------------------------------------------------------

void SimInspector::askWatch() {
    if (!ready_ || !watch_->isVisible() || watch_->count() == 0)
        return;
    if (w_.session_.busy() && dirty_)
        return; // a run is going: asked when it is over
    const QStringList paths = watch_->paths();
    quiet(namedValuesQuery(paths, watch_->typesWanted()), [this, paths](const QString& json) {
        if (const auto r = parseNamedValues(json); r.ok())
            watch_->setValues(paths, r.value());
    });
}

bool SimInspector::canAsk() const {
    return ready_ && w_.session_.running() && !(w_.session_.busy() && dirty_);
}

void SimInspector::askMemories() {
    const auto* dock = w_.findChild<QDockWidget*>("memoryDock");
    if (memoriesAsked_ || !canAsk() || !features_.objects ||
        !(w_.memory_->requestWaiting() || (dock != nullptr && !dock->isHidden())))
        return;
    memoriesAsked_ =
        quiet(memoryListQuery(), [this](const QString& json) {
            QStringList tops;
            if (w_.store_)
                for (const lvd::wave::ScopeId id : w_.store_->scope(lvd::wave::kRootScope).children)
                    tops << QString::fromStdString(w_.store_->scope(id).name);
            const auto r = parseMemoryList(json, tops);
            w_.memory_->setLiveMemories(r.ok() ? r.value() : QVector<LiveMemory>{});
        }) >= 0;
}

bool SimInspector::readMemory(const LiveMemory& memory, std::size_t first, std::size_t count,
                              std::function<void(const LiveWords&)> done) {
    if (!canAsk())
        return false;
    const auto index = static_cast<qint64>(memory.low() + static_cast<std::int64_t>(first));
    return quiet(memoryWordsQuery(memory.shellPath, index, static_cast<qint64>(count)),
                 [width = memory.width, done = std::move(done)](const QString& json) {
                     auto r = parseMemoryWords(json, width);
                     done(r.ok() ? LiveWords(std::move(r.value())) : LiveWords());
                 }) >= 0;
}

void SimInspector::addToWatch(const QStringList& shellPaths) {
    if (watch_->addPaths(shellPaths) == 0) {
        w_.statusBar()->showMessage(tr("Already in the Watch dock"), 5000);
        return;
    }
    w_.setDockVisible(QStringLiteral("watch"), true);
}

QVector<NamePlace> SimInspector::placesOf(const QString& name) const {
    if (w_.stoppedAtSource_) {
        const SourceFrame f = w_.frames_.value(w_.selectedFrame_);
        const QString process = f.kind == QLatin1String("process") ? f.name : w_.lastStop_.process;
        return process.isEmpty() ? QVector<NamePlace>{} : namePlaces(name, process);
    }
    // The instances the file on view belongs to, the one selected in Sim first.
    QStringList regions;
    const QString scope = w_.objects_->scope();
    const QString selected = scope.isEmpty() ? QString() : shellPathOfStoreScope(scope);
    for (const ProcessInfo& p : w_.processes_->processes()) {
        if (p.path.isEmpty() || p.file.isEmpty() ||
            !sameSourceFile(w_.resolveSourceFile(p.file), w_.source_->filePath()))
            continue;
        const QString region = p.path.left(p.path.lastIndexOf(QLatin1Char('/')) + 1);
        if (regions.contains(region))
            continue;
        regions << region;
    }
    if (const qsizetype at = selected.isEmpty() ? -1 : indexOfPath(regions, selected); at >= 0)
        return namePlaces(name, regions[at]);
    if (regions.isEmpty() && !selected.isEmpty())
        regions << selected;
    if (regions.size() > 1)
        return {}; // several instances and none chosen: a value would be a guess
    return regions.isEmpty() ? QVector<NamePlace>{} : namePlaces(name, regions.first());
}

void SimInspector::findPlaces(const QString& name, std::function<void(const QVector<NamePlace>&)> then) {
    const QString scope = w_.objects_->scope();
    const QString selected = scope.isEmpty() ? QString() : shellPathOfStoreScope(scope);
    const QVector<NamePlace> known = placesOf(name);
    if (w_.stoppedAtSource_ || selected.isEmpty() ||
        (!known.isEmpty() && indexOfPath({known.first().region}, selected) == 0)) {
        then(known);
        return;
    }
    // An instance without processes in this file: it counts all the same when its unit is there.
    w_.locator_.describe(selected, [this, name, selected, known,
                                    then](const lvd::Result<DescribedObject>& r) {
        const bool here = r.ok() && !r.value().unitFile.isEmpty() &&
                          sameSourceFile(w_.resolveSourceFile(r.value().unitFile), w_.source_->filePath());
        then(here ? namePlaces(name, selected) : known);
    });
}

void SimInspector::valueOfName(const QString& name, std::function<void(const QString&)> done) {
    if (!ready_ || w_.session_.busy() || name.isEmpty())
        return;
    constexpr int kTipLength = 300;
    if (w_.stoppedAtSource_) {
        // The Locals of the selected frame hide everything of the same name around them.
        for (const QString& n : {name, name.toLower(), name.toUpper()})
            if (const QString v = w_.locals_->valueOf(n); !v.isEmpty()) {
                done(QStringLiteral("%1 = %2").arg(name, v.left(kTipLength)));
                return;
            }
    }
    findPlaces(name, [this, name, done = std::move(done)](const QVector<NamePlace>& places) {
        if (places.isEmpty())
            return;
        quiet(firstValueQuery(places), [name, done](const QString& json) {
            if (quietError(json))
                return;
            if (const auto v = parseExamineReply(json); v.ok())
                done(QStringLiteral("%1 = %2").arg(name, v.value().value.left(kTipLength)));
        });
    });
}

void SimInspector::extendSourceMenu(QMenu* menu, const QString& name) {
    menu->setToolTipsVisible(true);
    menu->addSeparator();
    QAction* a = menu->addAction(name.isEmpty() ? tr("Add to Watch") : tr("Add \"%1\" to Watch").arg(name));
    a->setObjectName("addToWatch");
    const bool noPlace =
        name.isEmpty() || !ready_ ||
        (placesOf(name).isEmpty() && (w_.stoppedAtSource_ || w_.objects_->scope().isEmpty()));
    QString why;
    if (name.isEmpty())
        why = tr("Click on a name");
    else if (!ready_)
        why = tr("Needs a running simulation");
    else if (w_.session_.busy())
        why = tr("Not while a run is going");
    else if (noPlace)
        why = tr("Several instances use this file, or none: select one in Sim");
    a->setEnabled(why.isEmpty());
    a->setToolTip(why);
    connect(a, &QAction::triggered, this, [this, name] {
        findPlaces(name, [this, name](const QVector<NamePlace>& places) {
            const auto nothing = [this, name] {
                w_.statusBar()->showMessage(tr("%1 has no value to watch").arg(name), 8000);
            };
            if (places.isEmpty()) {
                nothing();
                return;
            }
            // The first of them that has a value.
            quiet(firstValueQuery(places), [this, nothing](const QString& json) {
                const auto v = parseExamineReply(json);
                if (quietError(json) || !v.ok() || v.value().name.isEmpty())
                    nothing();
                else
                    addToWatch({v.value().name});
            });
        });
    });
}

// ---- forces
// ------------------------------------------------------------------------------------------------

QString SimInspector::forceBlocker() const {
    if (!w_.session_.running())
        return tr("No simulation is running");
    if (w_.stoppedAtSource_)
        return tr("Not while a process is stopped at a source line: Continue first");
    if (!ready_)
        return tr("The design is starting");
    if (w_.session_.busy() && dirty_)
        return tr("Not while a run is going");
    return {};
}

void SimInspector::askForces() {
    quiet(QStringLiteral("force -json"), [this](const QString& json) {
        const auto r = parseForcesReply(json);
        forces_->setForces(r.ok() ? r.value() : QVector<ForceInfo>{});
    });
}

ForceDialogBase* SimInspector::forceDialog() const {
    return forceDialog_.data();
}

void SimInspector::openForce(const QString& shellPath) {
    showForceDialog(new ForceDialog(shellPath, &w_));
}

void SimInspector::openClock(const QString& shellPath) {
    showForceDialog(new ClockDialog(shellPath, &w_));
}

void SimInspector::showForceDialog(ForceDialogBase* dialog) {
    if (forceDialog_)
        forceDialog_->close();
    forceDialog_ = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setBlocked(forceBlocker());
    connect(dialog, &ForceDialogBase::submitted, this, [this, dialog] { submitForce(dialog); });
    dialog->open();
}

void SimInspector::submitForce(ForceDialogBase* dialog) {
    const ForceCommand c = dialog->command();
    const QPointer<ForceDialogBase> open(dialog);
    const auto send = [this, open, command = c.command] {
        quiet(command, [this, open, command](const QString& json) {
            const auto error = quietError(json);
            if (!error) {
                w_.noteCommand(command);
                dirty_ = true;
            }
            if (open)
                open->finish(error.value_or(QString()));
        });
    };
    const QString value = dialog->valueToCheck();
    const QString blocked = !c.ok() ? c.error : forceBlocker();
    if (!blocked.isEmpty()) {
        dialog->finish(blocked);
        return;
    }
    if (value.isEmpty()) {
        send();
        return;
    }
    quiet(checkForceValueQuery(dialog->signalPath(), value), [open, send](const QString& json) {
        if (!open)
            return; // closed meanwhile: nothing is forced
        if (const auto error = quietError(json))
            open->finish(*error);
        else
            send();
    });
}

void SimInspector::release(const QStringList& shellPaths) {
    if (const QString why = forceBlocker(); !why.isEmpty()) {
        w_.statusBar()->showMessage(tr("Release: %1").arg(why), 8000);
        return;
    }
    for (const QString& path : shellPaths) {
        const QString command = releaseCommand(path);
        const bool one = shellPaths.size() == 1;
        quiet(command, [this, command, one](const QString& json) {
            const auto error = quietError(json);
            if (!error)
                w_.noteCommand(command);
            else if (one || !error->contains(QLatin1String("not forced")))
                // A port and the signal connected to it are listed both and released together.
                w_.transcript_->appendNote(QStringLiteral("** ") + *error);
            dirty_ = true;
        });
    }
}

void SimInspector::extendWaveMenu(QMenu* menu, const QString& storePath, int bit) {
    menu->setToolTipsVisible(true);
    const bool other = !lvd::wave::WaveSpace::split(storePath.toStdString()).dataset.empty();
    // The word of a memory or the bit the row shows, not the whole signal.
    const ShellElement element =
        storePath.isEmpty() || other ? ShellElement{} : shellElementOfStoreSignal(storePath, bit);
    const QString path = element.path;
    const QString noSignal = other                   ? tr("Only for signals of the running simulation")
                             : element.why.isEmpty() ? tr("Select a signal row")
                                                     : element.why;
    const QString gate = forceBlocker();
    const auto add = [menu](const QString& text, const char* name, const QString& why) {
        QAction* a = menu->addAction(text);
        a->setObjectName(QLatin1String(name));
        a->setEnabled(why.isEmpty());
        a->setToolTip(why);
        return a;
    };
    const QString force = path.isEmpty() ? noSignal : gate;
    connect(add(tr("Force..."), "force", force), &QAction::triggered, this,
            [this, path] { openForce(path); });
    const lvd::wave::WaveStore* store = w_.store_.get();
    const auto id = store != nullptr && !path.isEmpty() ? store->findSignal(storePath.toStdString())
                                                        : lvd::wave::kNoSignal;
    const bool wide = bit < 0 && id != lvd::wave::kNoSignal && store->signal(id).width() > 1;
    connect(add(tr("Clock..."), "clock", force.isEmpty() && wide ? tr("Only for signals of one bit") : force),
            &QAction::triggered, this, [this, path] { openClock(path); });
    connect(add(tr("Release"), "release", force), &QAction::triggered, this,
            [this, path] { release({path}); });
    connect(add(tr("Add to Watch"), "addToWatch", path.isEmpty() ? noSignal : QString()), &QAction::triggered,
            this, [this, path] { addToWatch({path}); });
    menu->addAction(runToCursor_);
    menu->addSeparator();
    w_.extendLogMenu(menu, storePath);
    menu->addSeparator();
}

// ---- conditions
// --------------------------------------------------------------------------------------------

void SimInspector::conditionsChanged() {
    w_.breakpoints_->setConditions(conditions_.items());
    if (designKey_.isEmpty())
        designKey_ = designOf({});
    const QStringList now = conditions_.serialize();
    if (now == savedConditions_)
        return;
    savedConditions_ = now;
    auto s = openGuiSettings(w_.settingsFile_);
    if (now.isEmpty())
        s->remove(conditionKey(designKey_));
    else
        s->setValue(conditionKey(designKey_), now);
    s->sync();
}

void SimInspector::mergeConditions(const QString& json, bool fromScript) {
    const auto r = parseWhenList(json);
    if (!r.ok())
        return;
    conditions_.mergeKernelList(r.value(), deletedIds_, fromScript);
    conditionsChanged();
}

int SimInspector::addCondition(const QString& condition, const QString& script) {
    const int key = conditions_.add(condition, script);
    sendCondition(key);
    conditionsChanged();
    return key;
}

void SimInspector::sendCondition(int key) {
    WhenCondition* c = conditions_.find(key);
    if (c == nullptr || !c->enabled || !w_.session_.running())
        return;
    c->state = LineBreakpoint::State::Pending;
    c->note.clear();
    const QString command = whenCommand(c->condition, c->script, c->label);
    const int serial = ++c->sent;
    quiet(command, [this, key, serial](const QString& json) {
        conditionAnswered(key, serial, json);
        const WhenCondition* now = conditions_.find(key);
        if (now == nullptr || now->sent != serial)
            return;
        // Without -json it is the command a script would use.
        if (now->state == LineBreakpoint::State::Verified)
            w_.noteCommand(whenCommand(now->condition, now->script, now->label).remove("-json "));
        else if (now->state == LineBreakpoint::State::Rejected)
            w_.transcript_->appendNote(tr("** Condition not set: %1").arg(now->note));
    });
}

void SimInspector::conditionAnswered(int key, int serial, const QString& json) {
    WhenCondition* c = conditions_.find(key);
    const auto error = quietError(json);
    const auto r = parseWhenAdded(json);
    if (c == nullptr || !c->enabled || c->sent != serial) {
        if (!error && r.ok()) // deleted, disabled or changed meanwhile
            deleteKernelCondition(r.value().id, false);
        return;
    }
    if (error || !r.ok()) {
        c->state = LineBreakpoint::State::Rejected;
        c->note = error ? *error : QString::fromStdString(r.error());
        if (c->note.contains(QLatin1String("invalid command name")))
            c->note = tr("this simulator has no conditions");
    } else {
        c->state = LineBreakpoint::State::Verified;
        c->id = r.value().id;
        if (r.value().alreadyTrue)
            w_.transcript_->appendNote(
                tr("# Condition %1 is true now; it acts when it becomes true the next time").arg(c->id));
    }
    conditionsChanged();
}

void SimInspector::deleteKernelCondition(int id, bool forUser) {
    if (id <= 0 || !w_.session_.running())
        return;
    deletedIds_.insert(id);
    quiet(QStringLiteral("nowhen -json %1").arg(id), [](const QString&) {});
    if (forUser)
        w_.noteCommand(QStringLiteral("nowhen %1").arg(id));
}

void SimInspector::editCondition(int key, const QString& condition, const QString& script) {
    WhenCondition* c = conditions_.find(key);
    if (c == nullptr || (c->condition == condition && c->script == script))
        return;
    deleteKernelCondition(c->id);
    c->id = 0;
    c->hits = 0;
    c->condition = condition;
    c->script = script;
    c->state = LineBreakpoint::State::Planned;
    sendCondition(key);
    conditionsChanged();
}

void SimInspector::enableCondition(int key, bool on) {
    WhenCondition* c = conditions_.find(key);
    if (c == nullptr || c->enabled == on)
        return;
    c->enabled = on;
    if (on) {
        sendCondition(key);
    } else {
        deleteKernelCondition(c->id);
        c->id = 0;
        c->hits = 0;
        c->state = LineBreakpoint::State::Planned;
    }
    conditionsChanged();
}

void SimInspector::deleteCondition(int key) {
    if (const WhenCondition* c = conditions_.find(key)) {
        deleteKernelCondition(c->id);
        conditions_.remove(key);
        conditionsChanged();
    }
}

void SimInspector::deleteAllConditions() {
    for (const WhenCondition& c : conditions_.items())
        if (c.id > 0)
            deletedIds_.insert(c.id);
    conditions_.clear();
    conditionsChanged();
}

void SimInspector::openConditionDialog(int key) {
    const WhenCondition* c = conditions_.find(key);
    auto* d = new ConditionDialog(c != nullptr ? c->condition : QString(),
                                  c != nullptr ? c->script : QString(), &w_);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, key] {
        if (conditions_.find(key) != nullptr)
            editCondition(key, d->condition(), d->script());
        else
            addCondition(d->condition(), d->script());
    });
    d->open();
}

void SimInspector::openBreakpointProperties(const QString& file, int line) {
    const int i = w_.lineBps_.indexOf(file, line);
    const LineBreakpoint b = i >= 0 ? w_.lineBps_[i] : LineBreakpoint{};
    auto* d = new LineBreakpointDialog(QStringLiteral("%1:%2").arg(QFileInfo(file).fileName()).arg(line),
                                       b.condition, b.stopHits, b.command, &w_);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, file, line] {
        w_.setLineBreakpointProperties(file, line, d->condition(), d->stopHits(), d->command());
    });
    d->open();
}

// ---- run to cursor
// -----------------------------------------------------------------------------------------

void SimInspector::runNotPossible(const QString& why) {
    w_.transcript_->appendNote(tr("** Run to cursor: %1").arg(why));
    w_.statusBar()->showMessage(tr("Run to cursor: %1").arg(why), 8000);
}

void SimInspector::runToCursor() {
    if (!w_.session_.running())
        return runNotPossible(tr("no simulation is running"));
    if (w_.stoppedAtSource_)
        return runNotPossible(tr("a process is stopped at a source line; Continue first"));
    if (!ready_ || w_.session_.busy())
        return runNotPossible(tr("a run is going"));
    const auto cursor = w_.wave_->cursorTime(w_.wave_->activeCursor());
    if (!cursor || !w_.store_)
        return runNotPossible(tr("there is no cursor in the wave window"));
    // Whole femtoseconds: the wave window counts in the unit of the waveform.
    const double unit = std::pow(10.0, w_.store_->timescaleExponent() + 15);
    const auto fs = static_cast<qint64>(std::llround(static_cast<double>(*cursor) * unit));
    quiet(QStringLiteral(R"(format {{"v":1,"now":"%s"}} $::now)"), [this, fs](const QString& json) {
        const auto error = quietError(json);
        bool ok = false;
        const qint64 now =
            QJsonDocument::fromJson(json.toUtf8()).object().value("now").toString().toLongLong(&ok);
        if (error || !ok)
            return runNotPossible(error ? *error : tr("the present time is not known"));
        if (fs <= now)
            return runNotPossible(tr("the cursor is at %1, not after the present time %2")
                                      .arg(formatFemtoseconds(fs), formatFemtoseconds(now)));
        w_.sendCommand(QStringLiteral("run @%1").arg(formatFemtoseconds(fs).remove(QLatin1Char(' '))));
    });
}

} // namespace lvd::gui
