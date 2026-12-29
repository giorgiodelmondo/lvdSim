// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "app/condition_list.hpp"
#include "sim/nvc_session.hpp"
#include "sim/parsers/object_replies.hpp"
#include "sim/shell_queries.hpp"
#include "wave/live_memory.hpp"

#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QSet>
#include <QStringList>

#include <functional>

class QAction;
class QMenu;

namespace lvd::gui {

class ConditionDialog;
class ForceDialogBase;
class ForcesPane;
class LineBreakpointDialog;
class SimWindow;
class WatchPane;

/// The part of the main window that looks into the design while the simulator waits: values in the Objects
/// and Watch docks and in the Source tool tips, forces, conditions, and Run to cursor. Its questions are
/// quiet commands (sim/shell_queries.hpp); it asks nothing while a run is going. Conditions belong to a
/// design like the line breakpoints and are sent when it starts.
class SimInspector : public QObject {
    Q_OBJECT
public:
    explicit SimInspector(SimWindow& window);
    ~SimInspector() override;

    WatchPane* watch() const noexcept { return watch_; }
    ForcesPane* forces() const noexcept { return forces_; }
    const ConditionList& conditions() const noexcept { return conditions_; }
    /// What the running simulator can do; all false before its first prompt and without a simulation.
    const ShellFeatures& features() const noexcept { return features_; }

    // ---- hooks of SimWindow -----------------------------------------------------------------------------
    void connectPanes();                          ///< once all docks exist
    void loadDesign(const QStringList& vsimArgs); ///< watch list and conditions of the design
    /// A session is about to start: adds the commands that set the conditions.
    /// With `again` the startup script does not run: what it had set is sent, too.
    void addStartCommands(QStringList& commands, bool again);
    /// It started; `indices` are the command numbers of what addStartCommands added.
    void started(const QVector<int>& indices);
    void firstPrompt();
    /// A command was typed or chosen: values and forces are read again after it, unless it only shows
    /// something.
    void commandSent(const QString& command);
    void restarted();
    void idle();
    void ended();
    void updateActions();
    /// "whens" of a breakpoint list reply; new ones come from a script or were typed.
    void mergeConditions(const QString& breakpointListJson, bool fromScript);
    void deleteAllConditions(); ///< the kernel is told by `breakpoint delete all`

    // ---- values and forces --------------------------------------------------------------------------------
    /// Why no signal can be forced now, empty when one can.
    QString forceBlocker() const;
    void openForce(const QString& shellPath);
    void openClock(const QString& shellPath);
    void release(const QStringList& shellPaths);
    void addToWatch(const QStringList& shellPaths);
    ForceDialogBase* forceDialog() const; ///< the one on view, or nullptr
    /// Where a name in the Source dock may be found, best first (see namePlaces), from what is known about
    /// the processes: those of the stop, or of the instances that use the file on view.
    QVector<NamePlace> placesOf(const QString& name) const;
    /// The same, after a question about the selected instance if it has no process in that file. `then` is
    /// always called, perhaps later, with an empty list when no instance can be told.
    void findPlaces(const QString& name, std::function<void(const QVector<NamePlace>&)> then);
    /// The value of a name of the source at the present stop, as "count = 5"; `done` is not called without
    /// one.
    void valueOfName(const QString& name, std::function<void(const QString&)> done);

    // ---- memories that are not in the waveform ------------------------------------------------------------
    /// Asks for the list of memories when the Memory window needs it and the simulator waits.
    void askMemories();

    // ---- conditions and breakpoint properties -------------------------------------------------------------
    int addCondition(const QString& condition, const QString& script);
    void editCondition(int key, const QString& condition, const QString& script);
    void enableCondition(int key, bool on);
    void deleteCondition(int key);
    void openConditionDialog(int key); ///< 0: a new one
    void openBreakpointProperties(const QString& file, int line);

    // ---- run to cursor ------------------------------------------------------------------------------------
    QAction* runToCursorAction() const noexcept { return runToCursor_; }
    void runToCursor();

private:
    int quiet(const QString& command, std::function<void(const QString& json)> done);
    void askObjects(const QString& region);
    void askWatch();
    bool readMemory(const LiveMemory& memory, std::size_t first, std::size_t count,
                    std::function<void(const LiveWords&)> done);
    bool canAsk() const; ///< the simulator waits and answers at once
    void askForces();
    void showForceDialog(ForceDialogBase* dialog);
    void submitForce(ForceDialogBase* dialog);
    void extendWaveMenu(QMenu* menu, const QString& storePath, int bit);
    void extendSourceMenu(QMenu* menu, const QString& name);
    void sendCondition(int key);
    void conditionAnswered(int key, int serial, const QString& json);
    void deleteKernelCondition(int id, bool forUser = true);
    void conditionsChanged(); ///< show and store
    void runNotPossible(const QString& why);

    SimWindow& w_;
    WatchPane* watch_ = nullptr;
    ForcesPane* forces_ = nullptr;
    QAction* runToCursor_ = nullptr;
    ShellFeatures features_;
    bool ready_ = false; ///< the first prompt of the session was there
    bool memoriesAsked_ = false;
    bool dirty_ = false; ///< values and forces may have changed since they were asked for
    QPointer<ForceDialogBase> forceDialog_;
    ConditionList conditions_;
    QSet<int> deletedIds_;               ///< ids the GUI deleted in this simulation
    QVector<QPair<int, int>> startKeys_; ///< key and WhenCondition::sent of the start commands
    QString designKey_;
    bool designKnown_ = false; ///< as SimWindow::designKnown_
    QStringList savedConditions_;
    int hoverSerial_ = 0;
    QHash<QString, QString> regionInKernel_; ///< instances the simulator has under another path
};

} // namespace lvd::gui
