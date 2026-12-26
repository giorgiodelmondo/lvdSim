// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "app/unit_finder.hpp"

#include <QObject>
#include <QPointer>
#include <QStringList>

#include <functional>
#include <run_choices.hpp>
#include <vector>

class QDialog;
class QMenu;

namespace lvd::gui {

class CompileDialog;
class CompileJob;
class SimWindow;
class StartSimDialog;

/// From source files to a running simulation without typing: opens the Compile and Start Simulation dialogs,
/// carries out what they are told and what the Library pane asks for, and remembers the choices. Everything
/// goes through the planners of the command line tools, and every step is shown in the Transcript as the
/// command it stands for.
class DesignFlow : public QObject {
    Q_OBJECT
public:
    explicit DesignFlow(SimWindow* window);

    /// Compile files, compile again, new library, map library.
    void addMenuActions(QMenu* tools);

    // ---- simulation
    /// The Start Simulation dialog, for a unit ("library.unit") or with the last start.
    StartSimDialog* showStart(const QString& unit = {});
    /// Starts a unit at once, with what was chosen for it the last time.
    bool simulateNow(const QString& unit);
    /// Prints the command, starts the simulation and remembers the words. False when it did not start.
    bool start(const QStringList& vsimWords);
    QStringList remembered(const QString& library, const QStringList& tops) const;

    // ---- compilation
    CompileDialog* showCompile(const QStringList& files = {});
    bool compile(const lvd::tools::CompileChoices& c);
    bool compileAgain();
    bool recompileUnit(const QString& library, const QString& unit);
    /// The compilations of the current folder, the newest first.
    std::vector<lvd::tools::CompileChoices> compiledSets() const;
    CompileJob* job() const noexcept { return job_; }

    // ---- libraries. Each prints the commands; false with a report when it was refused or failed.
    bool createLibrary(const QString& name, const QString& folder = {});
    bool mapLibrary(const QString& name, const QString& folder);
    bool unmapLibrary(const QString& name);
    /// Asks first.
    bool deleteLibrary(const QString& name);
    /// Why an action of the Library pane cannot be used now; empty when it can.
    QString libraryActionBlocker(const QString& action, const QString& library, const QString& unit) const;

    /// Reads the mappings of lvdsim.ini again when the file changed (vmap, another folder).
    void reloadMappings();
    /// The window scanned the libraries again.
    void librariesChanged();
    UnitFinder& finder() noexcept { return finder_; }

    /// Opens a dialog by name for --show-dialog: compile[:file,file], simulate[:library.unit], new-library,
    /// map-library, project-settings, project-options (of the selection), project-test. nullptr for an
    /// unknown name or without a project.
    QDialog* openNamed(const QString& text);
    /// Replaces the question dialogs (tests). Without it nothing is confirmed when dialogs are off.
    using Question = std::function<bool(const QString& text)>;
    void setQuestion(Question q) { question_ = std::move(q); }

private:
    void libraryAction(const QString& action, const QString& library, const QString& unit);
    QDialog* libraryDialog(bool isNew);
    bool runPlan(const QString& tool, const QStringList& words);
    bool confirm(const QString& text, const QString& yes) const;
    QString compileKey() const;
    void rememberSet(const lvd::tools::CompileChoices& c);
    QStringList defaultWords(const QString& unit) const;
    QStringList alwaysSearched() const;
    QStringList libraryNames() const;
    QString simulationUses(const QString& library) const;
    /// What is reading or writing libraries now: an analysis, a compilation or a regression. Empty if
    /// nothing.
    QString busyWithLibraries() const;
    QString pathOfLibrary(const QString& name) const;
    lvd::tools::CompileChoices blankChoices() const;

    SimWindow* window_;
    UnitFinder finder_;
    CompileJob* job_ = nullptr;
    QPointer<StartSimDialog> startDialog_;
    QPointer<CompileDialog> compileDialog_;
    std::string iniText_;
    bool iniRead_ = false;
    Question question_;
};

} // namespace lvd::gui
