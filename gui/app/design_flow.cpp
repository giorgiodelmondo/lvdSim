// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/design_flow.hpp"

#include "app/compile_dialog.hpp"
#include "app/compile_job.hpp"
#include "app/compile_libs_dialog.hpp"
#include "app/dialog_parts.hpp"
#include "app/library_dialog.hpp"
#include "app/library_pane.hpp"
#include "app/portable_mode.hpp"
#include "app/problems_pane.hpp"
#include "app/project_pane.hpp"
#include "app/project_session.hpp"
#include "app/sim_window.hpp"
#include "app/start_sim_dialog.hpp"
#include "app/transcript_widget.hpp"

#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStatusBar>

#include <algorithm>
#include <hdl_scanner.hpp>
#include <plan_files.hpp>
#include <text_util.hpp>

namespace lvd::gui {

namespace scan = lvd::tools::scan;
using lvd::tools::CompileChoices;
using lvd::tools::Plan;

namespace {

constexpr int kSetsKept = 10;

QString hashed(const QString& text) {
    return QString::fromLatin1(
        QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}

QString choicesKey(const QString& library, const QStringList& tops) {
    return QStringLiteral("simulation/choices/") +
           hashed(QDir::currentPath() + QLatin1Char('|') + library.toLower() + QLatin1Char('.') +
                  tops.join(QLatin1Char(' ')).toLower());
}

QJsonArray jsonList(const std::vector<std::string>& v) {
    return QJsonArray::fromStringList(toQtList(v));
}

std::vector<std::string> fromJsonList(const QJsonValue& v) {
    std::vector<std::string> out;
    for (const QJsonValue& x : v.toArray())
        out.push_back(x.toString().toStdString());
    return out;
}

QString toJson(const CompileChoices& c) {
    const QJsonObject o{{"library", QString::fromStdString(c.library)},
                        {"files", jsonList(c.files)},
                        {"vhdl", QString::fromStdString(c.vhdlStd)},
                        {"relaxed", c.relaxed},
                        {"psl", c.psl},
                        {"synthesis", c.checkSynthesis},
                        {"sv", c.allSystemVerilog},
                        {"unit", c.singleUnit},
                        {"defines", jsonList(c.defines)},
                        {"incdirs", jsonList(c.incdirs)},
                        {"search", jsonList(c.searchLibraries)},
                        {"vcom", jsonList(c.extraVcom)},
                        {"vlog", jsonList(c.extraVlog)}};
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

CompileChoices fromJson(const QString& text) {
    const QJsonObject o = QJsonDocument::fromJson(text.toUtf8()).object();
    CompileChoices c;
    c.library = o["library"].toString().toStdString();
    c.files = fromJsonList(o["files"]);
    c.vhdlStd = o["vhdl"].toString("08").toStdString();
    c.relaxed = o["relaxed"].toBool();
    c.psl = o["psl"].toBool();
    c.checkSynthesis = o["synthesis"].toBool();
    c.allSystemVerilog = o["sv"].toBool();
    c.singleUnit = o["unit"].toBool();
    c.defines = fromJsonList(o["defines"]);
    c.incdirs = fromJsonList(o["incdirs"]);
    c.searchLibraries = fromJsonList(o["search"]);
    c.extraVcom = fromJsonList(o["vcom"]);
    c.extraVlog = fromJsonList(o["vlog"]);
    return c;
}

template <class T>
void present(T* dialog) {
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

} // namespace

DesignFlow::DesignFlow(SimWindow* window)
    : QObject(window)
    , window_(window) {
    job_ = new CompileJob(this);
    NvcTool::Setup s;
    s.nvc = QString::fromStdString(window_->env_.nvc);
    s.globalArgs = toQtList(window_->env_.ctx.nvcGlobalArgs);
    if (!window_->env_.nvcDllDir.empty())
        s.pathPrepend << QString::fromStdString(window_->env_.nvcDllDir);
    finder_.setTool(s);
    finder_.setProject(window_->project_);

    connect(job_, &CompileJob::output, window_->transcript_, &TranscriptWidget::append);
    connect(job_, &CompileJob::finished, this, [this](bool ok) {
        const auto& problems = job_->problems();
        const auto errors = std::count_if(problems.begin(), problems.end(), [](const Problem& p) {
            return p.severity != lvd::tools::diag::Severity::Warning;
        });
        const auto warnings = problems.size() - errors;
        QString text = ok ? tr("Compiled") : tr("Compilation failed");
        if (errors > 0)
            text += tr(", %n error(s)", "", static_cast<int>(errors));
        if (warnings > 0)
            text += tr(", %n warning(s)", "", static_cast<int>(warnings));
        window_->transcript_->appendNote(QStringLiteral("(%1)").arg(text));
        window_->statusBar()->showMessage(text, 8000);
        window_->problems_->setProblems(problems);
        if (!problems.isEmpty())
            window_->showBottomDock(QStringLiteral("problems"));
        window_->refreshLibraries();
        if (compileDialog_)
            compileDialog_->setResult(ok, text + QLatin1Char('.'));
    });
    LibraryPane* pane = window_->library_;
    connect(pane, &LibraryPane::actionRequested, this, &DesignFlow::libraryAction);
    connect(pane, &LibraryPane::simulateRequested, this, [this](const QString& u) { simulateNow(u); });
    pane->setActionGate([this](const QString& a, const QString& l, const QString& u) {
        return libraryActionBlocker(a, l, u);
    });
}

void DesignFlow::addMenuActions(QMenu* tools) {
    const auto add = [&](const QString& text, const char* name, auto fn) {
        QAction* a = tools->addAction(text, this, fn);
        a->setObjectName(name);
        return a;
    };
    add(tr("Compile &files..."), "compileFiles", [this] { showCompile(); });
    QAction* again = add(tr("Compile the last files &again"), "compileAgain", [this] { compileAgain(); });
    connect(tools, &QMenu::aboutToShow, again,
            [this, again] { again->setEnabled(!job_->running() && !compiledSets().empty()); });
    tools->addSeparator();
    add(tr("&New library..."), "newLibrary", [this] { libraryDialog(true); });
    add(tr("&Map library..."), "mapLibrary", [this] { libraryDialog(false); });
    tools->addSeparator();
}

bool DesignFlow::confirm(const QString& text, const QString& yes) const {
    if (question_)
        return question_(text);
    if (!window_->dialogs_)
        return false;
    QMessageBox box(QMessageBox::Question, tr("lvdsim"), text, QMessageBox::Cancel, window_);
    QPushButton* ok = box.addButton(yes, QMessageBox::AcceptRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == ok;
}

// ---------------------------------------------------------------------------------------------
// Simulation

QStringList DesignFlow::alwaysSearched() const {
    QStringList extra, names;
    window_->planContext(&extra);
    for (int i = 0; i + 1 < extra.size(); i += 2)
        names << extra[i + 1];
    return names;
}

QStringList DesignFlow::libraryNames() const {
    QStringList l;
    for (const lvd::tools::LibraryInfo& i : window_->libraryInfos_)
        l << QString::fromStdString(i.name);
    return l;
}

QStringList DesignFlow::defaultWords(const QString& unit) const {
    // nvc looks for units in the libraries it is told about only.
    QStringList w;
    const QStringList always = alwaysSearched();
    for (const QString& l : libraryNames())
        if (!always.contains(l, Qt::CaseInsensitive) &&
            l.compare(unit.section(QLatin1Char('.'), 0, 0), Qt::CaseInsensitive) != 0)
            w << QStringLiteral("-L") << l;
    return w << unit;
}

QStringList DesignFlow::remembered(const QString& library, const QStringList& tops) const {
    auto s = openGuiSettings(window_->settingsFile_);
    return s->value(choicesKey(library, tops)).toStringList();
}

StartSimDialog* DesignFlow::showStart(const QString& unit) {
    if (!startDialog_) {
        StartSimDialog::Services v;
        v.libraries = window_->libraryInfos_;
        v.finder = &finder_;
        v.alwaysSearched = alwaysSearched();
        v.remembered = [this](const QString& l, const QStringList& t) { return remembered(l, t); };
        v.check = [this](const QStringList& words) {
            QStringList extra;
            lvd::tools::Context ctx = window_->planContext(&extra, words);
            ctx.guiWaveFile = "live.lvw"; // as the GUI starts it; nothing is run here
            const Plan plan = lvd::tools::planVsim(toStdList(extra + words), ctx);
            return QString::fromStdString(plan.error);
        };
        startDialog_ = new StartSimDialog(v, window_);
        startDialog_->setAttribute(Qt::WA_DeleteOnClose);
        connect(startDialog_, &StartSimDialog::startRequested, this, [this](const QStringList& w) {
            // After the dialog is gone: questions and messages of the start belong to the window.
            QMetaObject::invokeMethod(
                this, [this, w] { start(w); }, Qt::QueuedConnection);
        });
    }
    if (!unit.isEmpty()) {
        startDialog_->chooseUnit(unit);
    } else if (startDialog_->isHidden()) {
        const QStringList last = window_->lastArgs_.isEmpty() ? window_->previousArgs_ : window_->lastArgs_;
        if (!last.isEmpty())
            startDialog_->setWords(last);
    }
    present(startDialog_.data());
    return startDialog_;
}

bool DesignFlow::simulateNow(const QString& unit) {
    const QStringList last =
        remembered(unit.section(QLatin1Char('.'), 0, 0), {unit.section(QLatin1Char('.'), 1)});
    return start(last.isEmpty() ? defaultWords(unit) : last);
}

bool DesignFlow::start(const QStringList& words) {
    window_->transcript_->appendNote(
        "> " + QString::fromStdString(lvd::tools::text::tclCommand("vsim", toStdList(words))));
    if (!window_->startChosenDesign(words))
        return false;
    const lvd::tools::SimChoices c = lvd::tools::simChoices(toStdList(words));
    auto s = openGuiSettings(window_->settingsFile_);
    QStringList tops = toQtList(c.tops);
    for (QString& t : tops)
        t = t.section(QLatin1Char('('), 0, 0); // found again by the unit, whatever its architecture
    s->setValue(choicesKey(QString::fromStdString(c.library), tops), words);
    s->sync();
    return true;
}

// ---------------------------------------------------------------------------------------------
// Compilation

QString DesignFlow::compileKey() const {
    return QStringLiteral("compile/sets/") + hashed(QDir::currentPath());
}

std::vector<CompileChoices> DesignFlow::compiledSets() const {
    auto s = openGuiSettings(window_->settingsFile_);
    std::vector<CompileChoices> out;
    for (const QString& t : s->value(compileKey()).toStringList())
        if (CompileChoices c = fromJson(t); !c.files.empty())
            out.push_back(std::move(c));
    return out;
}

void DesignFlow::rememberSet(const CompileChoices& c) {
    QStringList l{toJson(c)};
    for (const CompileChoices& old : compiledSets())
        if ((old.library != c.library || old.files != c.files) && l.size() < kSetsKept)
            l << toJson(old);
    auto s = openGuiSettings(window_->settingsFile_);
    s->setValue(compileKey(), l);
    s->sync();
    librariesChanged();
}

CompileChoices DesignFlow::blankChoices() const {
    CompileChoices c;
    c.vhdlStd = window_->env_.ctx.defaultStd;
    return c;
}

CompileDialog* DesignFlow::showCompile(const QStringList& files) {
    if (!compileDialog_) {
        compileDialog_ = new CompileDialog(window_);
        compileDialog_->setAttribute(Qt::WA_DeleteOnClose);
        connect(compileDialog_, &CompileDialog::compileRequested, this,
                [this](const CompileChoices& c) { compile(c); });
        connect(compileDialog_, &CompileDialog::cancelRequested, job_, &CompileJob::cancel);
        connect(compileDialog_, &CompileDialog::simulateRequested, this, [this] {
            const QString lib = compileDialog_->libraryCombo()->currentText();
            compileDialog_->close();
            StartSimDialog* d = showStart();
            if (d->choices().tops.empty()) // no earlier start to offer: at least the right library
                d->libraryCombo()->setCurrentIndex(d->libraryCombo()->findText(lib, Qt::MatchFixedString));
        });
        compileDialog_->setLibraries(libraryNames());
        const auto sets = compiledSets();
        compileDialog_->setEarlier(sets);
        compileDialog_->setChoices(sets.empty() || !files.isEmpty() ? blankChoices() : sets.front());
        compileDialog_->setBusy(job_->running());
    }
    compileDialog_->addFiles(files);
    present(compileDialog_.data());
    return compileDialog_;
}

bool DesignFlow::compile(const CompileChoices& c) {
    lvd::tools::Environment env = window_->env_;
    env.ctx = window_->planContext();
    if (compileDialog_)
        compileDialog_->setBusy(true);
    QString why;
    if (!job_->start(env, c, &why)) {
        if (compileDialog_)
            compileDialog_->setResult(false, why);
        window_->report(tr("cannot compile: %1").arg(why));
        return false;
    }
    rememberSet(c);
    if (compileDialog_)
        compileDialog_->setEarlier(compiledSets());
    return true;
}

bool DesignFlow::compileAgain() {
    const auto sets = compiledSets();
    if (sets.empty()) {
        window_->report(tr("nothing was compiled in this folder yet (Tools > Compile files)"));
        return false;
    }
    return compile(sets.front());
}

bool DesignFlow::recompileUnit(const QString& library, const QString& unit) {
    finder_.findSource(library, unit, [this, library, unit](const UnitSource& s) {
        // The answer of nvc comes later than the click.
        if (const QString why = libraryActionBlocker(QStringLiteral("recompileUnit"), library, unit);
            !why.isEmpty()) {
            window_->report(why);
            return;
        }
        if (!s.known()) {
            window_->report(
                tr("the source file of %1.%2 is not known: use Tools > Compile files").arg(library, unit));
            return;
        }
        if (s.index >= 0) {
            const int file = window_->project_->fileIndex(s.library, s.index);
            if (!window_->project_->compile(lvd::tools::build::Mode::Selected, {file}))
                window_->report(window_->project_->lastError());
            return;
        }
        CompileChoices c = s.choices.value_or(blankChoices());
        c.library = library.toStdString();
        if (!s.choices) {
            window_->transcript_->appendNote(
                tr("(%1 was not compiled here: the standard options are used)").arg(shownPath(s.file)));
            c.files = {shortPath(s.file).toStdString()};
        } else {
            // The file of the unit, and those with its architectures or its body.
            const std::string name = unit.toLower().toStdString();
            std::erase_if(c.files, [&](const std::string& f) {
                const QString path = QString::fromStdString(f);
                if (QFileInfo(path).absoluteFilePath() == QFileInfo(s.file).absoluteFilePath())
                    return false;
                if (lvd::tools::proj::languageOf(f) != lvd::tools::proj::Language::Vhdl)
                    return true;
                const auto units = scan::scanVhdl(lvd::tools::readTextFile(f).value_or("")).units;
                return std::none_of(units.begin(), units.end(), [&](const scan::UnitDecl& u) {
                    return u.name == name || u.primary == name;
                });
            });
            for (std::string& f : c.files)
                f = shortPath(QString::fromStdString(f)).toStdString();
        }
        lvd::tools::Environment env = window_->env_;
        env.ctx = window_->planContext();
        QString why;
        if (!job_->start(env, c, &why))
            window_->report(tr("cannot compile: %1").arg(why));
    });
    return true;
}

// ---------------------------------------------------------------------------------------------
// Libraries

void DesignFlow::reloadMappings() {
    const std::string text = lvd::tools::readTextFile(window_->env_.iniPath).value_or("");
    if (iniRead_ && text != iniText_) {
        window_->env_.ctx.libs = lvd::tools::LibraryMap::parse(text);
        window_->env_.ctx.optimized = lvd::tools::LibraryMap::parse(text, "optimized");
        window_->project_->setMappings(window_->env_.ctx.libs);
    }
    iniRead_ = true;
    iniText_ = text;
}

void DesignFlow::librariesChanged() {
    finder_.setLibraries(window_->libraryInfos_);
    std::vector<CompileChoices> sets = compiledSets();
    for (CompileChoices& c : sets)
        for (std::string& f : c.files)
            f = QDir::cleanPath(QFileInfo(QString::fromStdString(f)).absoluteFilePath()).toStdString();
    finder_.setCompiled(sets);
    if (compileDialog_)
        compileDialog_->setLibraries(libraryNames());
    if (startDialog_)
        startDialog_->setLibraries(window_->libraryInfos_, alwaysSearched());
}

bool DesignFlow::runPlan(const QString& tool, const QStringList& words) {
    window_->transcript_->appendNote(
        "> " + QString::fromStdString(lvd::tools::text::tclCommand(tool.toStdString(), toStdList(words))));
    lvd::tools::Context ctx = window_->planContext();
    if (tool == QLatin1String("vmap"))
        ctx = window_->env_.ctx; // only what is written in lvdsim.ini
    const Plan plan = lvd::tools::plannerFor(tool.toStdString())(toStdList(words), ctx);
    for (const std::string& w : plan.warnings)
        window_->transcript_->appendNote("** Warning: " + QString::fromStdString(w));
    const std::string problem =
        lvd::tools::applyPlanFiles(plan, window_->env_.iniPath, [this](const std::string& t) {
            window_->transcript_->append(QString::fromStdString(t));
        });
    if (!problem.empty())
        window_->report(QString::fromStdString(problem));
    window_->refreshLibraries();
    return problem.empty();
}

bool DesignFlow::createLibrary(const QString& name, const QString& folder) {
    const QString dir = folder.isEmpty() ? name : folder;
    if (!runPlan(QStringLiteral("vlib"), {dir}))
        return false;
    // The name of a folder below the current one is found without a mapping.
    return dir == name || runPlan(QStringLiteral("vmap"), {name, dir});
}

bool DesignFlow::mapLibrary(const QString& name, const QString& folder) {
    return runPlan(QStringLiteral("vmap"), {name, folder});
}

bool DesignFlow::unmapLibrary(const QString& name) {
    return runPlan(QStringLiteral("vmap"), {QStringLiteral("-del"), name});
}

QString DesignFlow::simulationUses(const QString& library) const {
    if (!window_->simulationRunning())
        return {};
    const auto path = lvd::tools::resolveLibrary(
        library.toStdString(), window_->planContext().libs,
        [](const std::string& d) { return QFileInfo(QString::fromStdString(d)).isDir(); });
    if (!path)
        return {};
    const QString dir = QFileInfo(QString::fromStdString(*path)).canonicalFilePath();
    for (const QString& a : window_->sessionArgs_) {
        if (!a.startsWith(QLatin1String("--work=")) && !a.startsWith(QLatin1String("--map=")))
            continue;
        const QString used = a.section(QLatin1Char('='), 1).section(QLatin1Char(':'), 1);
        if (QFileInfo(QDir(window_->sessionDir_).absoluteFilePath(used)).canonicalFilePath() == dir)
            return tr("The running simulation uses this library (Simulation > Stop ends it)");
    }
    return {};
}

QString DesignFlow::busyWithLibraries() const {
    if (window_->project_->regressionPending())
        return tr("A regression is running");
    if (job_->running() || window_->project_->compiling() ||
        (window_->compileDialog_ && window_->compileDialog_->running()))
        return tr("A compilation is running");
    return {};
}

QString DesignFlow::pathOfLibrary(const QString& name) const {
    for (const lvd::tools::LibraryInfo& l : window_->libraryInfos_)
        if (QString::fromStdString(l.name).compare(name, Qt::CaseInsensitive) == 0)
            return QFileInfo(QString::fromStdString(l.path)).absoluteFilePath();
    return {};
}

bool DesignFlow::deleteLibrary(const QString& name) {
    const auto blocked = [this, &name] {
        const QString why = libraryActionBlocker(QStringLiteral("deleteLibrary"), name, {});
        if (!why.isEmpty())
            window_->report(why);
        return !why.isEmpty();
    };
    if (blocked())
        return false;
    const QString path = pathOfLibrary(name);
    if (path.isEmpty()) {
        window_->report(tr("there is no library %1").arg(name));
        return false;
    }
    std::size_t units = 0;
    for (const lvd::tools::LibraryInfo& l : window_->libraryInfos_)
        if (QString::fromStdString(l.name).compare(name, Qt::CaseInsensitive) == 0)
            units = l.units.size();
    if (!confirm(tr("Delete library %1 with %n unit(s)?\n\n%2\n\nThe source files are not touched.", "",
                    static_cast<int>(units))
                     .arg(name, shownPath(path)),
                 tr("&Delete")))
        return false;
    if (blocked()) // something started while the question was open
        return false;
    if (pathOfLibrary(name) != path) {
        window_->report(tr("library %1 is another one now; nothing was deleted").arg(name));
        return false;
    }
    // lvdsim.ini may map the name to another folder than the open project does.
    const auto mapped = window_->env_.ctx.libs.pathOf(name.toStdString());
    const bool mapsHere = mapped && QFileInfo(QString::fromStdString(*mapped)).canonicalFilePath() ==
                                        QFileInfo(path).canonicalFilePath();
    if (!runPlan(QStringLiteral("vdel"), {QStringLiteral("-lib"), name, QStringLiteral("-all")}))
        return false;
    return !mapsHere || unmapLibrary(name);
}

QString DesignFlow::libraryActionBlocker(const QString& action, const QString& library,
                                         const QString& unit) const {
    if (action == QLatin1String("deleteUnit"))
        return tr("A single unit cannot be deleted: delete the library and compile again");
    if (action == QLatin1String("recompileUnit"))
        return unit.isEmpty() ? tr("Select a design unit") : busyWithLibraries();
    if (action == QLatin1String("simulateWith"))
        return unit.isEmpty() ? tr("Select a design unit") : QString();
    if (action == QLatin1String("unmapLibrary"))
        return library.isEmpty() ? tr("Select a library")
               : window_->env_.ctx.libs.pathOf(library.toStdString())
                   ? QString()
                   : tr("This library has no mapping in lvdsim.ini");
    if (action == QLatin1String("deleteLibrary"))
        return library.isEmpty()                ? tr("Select a library")
               : !busyWithLibraries().isEmpty() ? busyWithLibraries()
                                                : simulationUses(library);
    return {};
}

void DesignFlow::libraryAction(const QString& action, const QString& library, const QString& unit) {
    if (action == QLatin1String("simulateWith"))
        showStart(library + QLatin1Char('.') + unit);
    else if (action == QLatin1String("recompileUnit"))
        recompileUnit(library, unit);
    else if (action == QLatin1String("newLibrary") || action == QLatin1String("mapLibrary"))
        libraryDialog(action == QLatin1String("newLibrary"));
    else if (action == QLatin1String("unmapLibrary"))
        unmapLibrary(library);
    else if (action == QLatin1String("deleteLibrary"))
        deleteLibrary(library);
    else if (action == QLatin1String("compileFiles"))
        showCompile();
}

QDialog* DesignFlow::libraryDialog(bool isNew) {
    auto* d = new LibraryDialog(isNew ? LibraryDialog::Kind::New : LibraryDialog::Kind::Map, window_);
    d->setAttribute(Qt::WA_DeleteOnClose);
    connect(d, &QDialog::accepted, this, [this, d, isNew] {
        if (isNew)
            createLibrary(d->name(), d->folder());
        else
            mapLibrary(d->name(), d->folder());
    });
    d->setModal(true);
    d->show();
    return d;
}

QDialog* DesignFlow::openNamed(const QString& text) {
    const QString name = text.section(QLatin1Char(':'), 0, 0), argument = text.section(QLatin1Char(':'), 1);
    if (name == QLatin1String("compile"))
        return showCompile(argument.isEmpty() ? QStringList() : argument.split(QLatin1Char(',')));
    if (name == QLatin1String("simulate")) {
        StartSimDialog* d = showStart(argument);
        d->settle();
        return d;
    }
    if (name == QLatin1String("new-library") || name == QLatin1String("map-library"))
        return libraryDialog(name == QLatin1String("new-library"));
    if (name == QLatin1String("project-settings"))
        return window_->projectPane_->projectSettingsDialog();
    if (name == QLatin1String("project-options")) // of what --project-select selected
        return window_->projectPane_->editSelected();
    if (name == QLatin1String("project-test"))
        return window_->projectPane_->addTestDialog();
    return nullptr;
}

} // namespace lvd::gui
