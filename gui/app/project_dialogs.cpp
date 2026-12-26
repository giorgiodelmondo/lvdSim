// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/project_dialogs.hpp"

#include "app/dialog_parts.hpp"
#include "app/generics_table.hpp"
#include "app/project_session.hpp"
#include "app/unit_source.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <coverage.hpp>
#include <hdl_generics.hpp>
#include <hdl_scanner.hpp>
#include <regex>
#include <translate.hpp>

namespace lvd::gui {

namespace cov = lvd::tools::cov;
namespace proj = lvd::tools::proj;
namespace scan = lvd::tools::scan;
using proj::Language;
using proj::SourceFile;

namespace {

constexpr const char* kStandards[] = {"93", "02", "08", "19"};

QString q(const std::string& s) {
    return QString::fromStdString(s);
}

QStringList standardNames() {
    return {QStringLiteral("VHDL-1993"), QStringLiteral("VHDL-2002"), QStringLiteral("VHDL-2008"),
            QStringLiteral("VHDL-2019")};
}

int standardIndex(const std::string& std) {
    for (int i = 0; i < 4; ++i)
        if (std == kStandards[i])
            return i;
    return 2;
}

/// "Project setting", "On", "Off" for a setting a test can override.
QComboBox* overrideBox(const std::optional<bool>& value, bool project) {
    auto* b = new QComboBox;
    b->addItems({project ? QObject::tr("As the project (on)") : QObject::tr("As the project (off)"),
                 QObject::tr("On"), QObject::tr("Off")});
    b->setCurrentIndex(!value ? 0 : *value ? 1 : 2);
    return b;
}

std::optional<bool> overrideOf(const QComboBox* b) {
    return b->currentIndex() == 0 ? std::nullopt : std::optional<bool>(b->currentIndex() == 1);
}

} // namespace

bool parseSeeds(const QString& text, std::vector<std::uint64_t>* seeds) {
    static const QRegularExpression item(QStringLiteral("^(\\d+)(?:-(\\d+))?$"));
    seeds->clear();
    static const QRegularExpression separators(QStringLiteral("[\\s,;]+"));
    for (const QString& w : text.split(separators, Qt::SkipEmptyParts)) {
        const auto m = item.match(w);
        bool ok = m.hasMatch(), ok2 = true;
        const std::uint64_t from = m.captured(1).toULongLong(&ok);
        const std::uint64_t to = m.captured(2).isEmpty() ? from : m.captured(2).toULongLong(&ok2);
        if (!m.hasMatch() || !ok || !ok2 || to < from || to - from > 9999)
            return false;
        for (std::uint64_t s = from;; ++s) {
            seeds->push_back(s);
            if (s == to)
                break;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------------------------

ProjectDialog::ProjectDialog(ProjectSession* session, const QString& title, QWidget* parent)
    : QDialog(parent)
    , session_(session) {
    setWindowTitle(title);
    top_ = new QVBoxLayout(this);
}

void ProjectDialog::finish(QWidget* page, int columns, int lines) {
    top_->addWidget(scrollPage(page), 1);
    problem_ = new QLabel;
    problem_->setObjectName("problem");
    problem_->setWordWrap(true);
    top_->addWidget(problem_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    top_->addWidget(buttons);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    ok_->setDefault(true);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (!problem().isEmpty())
            return;
        if (apply())
            accept();
        else
            problem_->setText(session_->lastError());
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    // Every field tells about its changes; none has to be connected by hand.
    for (QLineEdit* e : page->findChildren<QLineEdit*>())
        connect(e, &QLineEdit::textChanged, this, [this] { refresh(); });
    for (QComboBox* b : page->findChildren<QComboBox*>())
        connect(b, &QComboBox::currentTextChanged, this, [this] { refresh(); });
    for (LinesEdit* e : page->findChildren<LinesEdit*>())
        connect(e, &LinesEdit::changed, this, [this] { refresh(); });
    refresh();
    sizeDialog(this, columns, lines);
}

void ProjectDialog::refresh() {
    if (ok_ == nullptr)
        return;
    const QString why = problem();
    problem_->setText(why);
    ok_->setEnabled(why.isEmpty());
}

// ---------------------------------------------------------------------------------------------

FileOptionsDialog::FileOptionsDialog(ProjectSession* session, const QVector<std::pair<int, int>>& files,
                                     QWidget* parent)
    : ProjectDialog(session, tr("File options"), parent)
    , files_(files) {
    std::vector<SourceFile> all;
    for (const auto& [l, f] : files_)
        if (session_->fileIndex(l, f) >= 0)
            all.push_back(session_->project()
                              .libraries[static_cast<std::size_t>(l)]
                              .files[static_cast<std::size_t>(f)]);
    const SourceFile first = all.empty() ? SourceFile{} : all.front();
    const auto same = [&](auto member) {
        return std::all_of(all.begin(), all.end(),
                           [&](const SourceFile& f) { return f.*member == first.*member; });
    };

    auto* page = new QWidget;
    auto* form = new QFormLayout(page);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto* names =
        new QLabel(all.size() == 1 ? q(first.path) : tr("%n files", "", static_cast<int>(all.size())));
    names->setObjectName("files");
    names->setWordWrap(true);
    QStringList paths;
    for (const SourceFile& f : all)
        paths << q(f.path);
    names->setToolTip(paths.join(QLatin1Char('\n')));
    form->addRow(all.size() == 1 ? tr("File:") : tr("Files:"), names);

    const QString different = tr("(different)"); // chosen at the start when it is; index 0 then
    language_ = new QComboBox;
    language_->setObjectName("language");
    language_->addItems({tr("From the file name"), tr("VHDL"), tr("Verilog"), tr("SystemVerilog")});
    if (same(&SourceFile::language)) {
        language_->setCurrentIndex(first.language ? static_cast<int>(*first.language) + 1 : 0);
    } else {
        language_->addItem(different);
        language_->setCurrentIndex(4);
    }
    form->addRow(tr("&Language:"), language_);
    std_ = new QComboBox;
    std_->setObjectName("standard");
    std_->addItem(
        tr("As the project (%1)").arg(standardNames().at(standardIndex(session_->project().settings.vhdl))));
    std_->addItems(standardNames());
    if (same(&SourceFile::vhdl)) {
        std_->setCurrentIndex(first.vhdl.empty() ? 0 : standardIndex(first.vhdl) + 1);
    } else {
        std_->addItem(different);
        std_->setCurrentIndex(5);
    }
    form->addRow(tr("VHDL &standard:"), std_);
    relaxed_ = new QCheckBox(tr("Accept VHDL code that older tools accept (&relaxed)"));
    relaxed_->setObjectName("relaxed");
    if (same(&SourceFile::relaxed)) {
        relaxed_->setChecked(first.relaxed);
    } else {
        relaxed_->setTristate(true);
        relaxed_->setCheckState(Qt::PartiallyChecked);
    }
    form->addRow(relaxed_);
    defines_ = new LinesEdit(false);
    incdirs_ = new LinesEdit(true);
    incdirs_->setBase(session_->dir());
    definesDiffer_ = !same(&SourceFile::defines);
    incdirsDiffer_ = !same(&SourceFile::incdirs);
    const QString keep = tr("The files have different ones; what is typed here replaces them");
    defines_->edit()->setPlaceholderText(definesDiffer_ ? keep : tr("NAME or NAME=VALUE, one per line"));
    incdirs_->edit()->setPlaceholderText(incdirsDiffer_ ? keep : tr("one folder per line"));
    if (!definesDiffer_)
        defines_->setLines(toQtList(first.defines));
    if (!incdirsDiffer_)
        incdirs_->setLines(toQtList(first.incdirs));
    form->addRow(tr("Verilog &defines:"), defines_);
    form->addRow(tr("&Include folders:"), incdirs_);
    finish(page, 84, 26);
}

QString FileOptionsDialog::problem() const {
    for (const QString& d : defines_->lines())
        if (d.startsWith(QLatin1Char('=')) || d.contains(QLatin1Char('+')))
            return tr("%1 is not a define (NAME or NAME=VALUE, without '+').").arg(d);
    return {};
}

bool FileOptionsDialog::apply() {
    const int lang = language_->currentIndex(), std = std_->currentIndex();
    return session_->editFiles(files_, [&](SourceFile& f) {
        if (lang == 0)
            f.language.reset();
        else if (lang <= 3)
            f.language = static_cast<Language>(lang - 1);
        if (std <= 4)
            f.vhdl = std == 0 ? "" : kStandards[std - 1];
        if (relaxed_->checkState() != Qt::PartiallyChecked)
            f.relaxed = relaxed_->isChecked();
        if (!definesDiffer_ || !defines_->lines().isEmpty())
            f.defines = toStdList(defines_->lines());
        if (!incdirsDiffer_ || !incdirs_->lines().isEmpty())
            f.incdirs = toStdList(incdirs_->lines());
    });
}

// ---------------------------------------------------------------------------------------------

ProjectLibraryDialog::ProjectLibraryDialog(ProjectSession* session, int library, QWidget* parent)
    : ProjectDialog(session, library < 0 ? tr("Add library") : tr("Library"), parent)
    , library_(library) {
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    name_ = new QLineEdit;
    name_->setObjectName("name");
    folder_ = new PathEdit(PathEdit::Kind::Folder, tr("Folder of the library"));
    folder_->setBase(session_->dir());
    if (library_ >= 0) {
        const proj::Library& l = session_->project().libraries[static_cast<std::size_t>(library_)];
        name_->setText(q(l.name));
        folder_->setText(q(l.path));
    }
    form->addRow(tr("&Name:"), name_);
    form->addRow(tr("&Folder:"), folder_);
    const auto place = [this] {
        folder_->edit()->setPlaceholderText(q(session_->project().settings.libraryRoot) + "/" +
                                            (name_->text().isEmpty() ? tr("name") : name_->text()));
    };
    connect(name_, &QLineEdit::textChanged, this, place);
    place();
    finish(page, 70, 12);
}

QString ProjectLibraryDialog::problem() const {
    const std::string name = name_->text().trimmed().toStdString();
    if (name.empty())
        return tr("Give the library a name.");
    if (!proj::isValidName(name))
        return tr("The name of a library has letters, digits, '_', '-' and '.'.");
    const auto& libs = session_->project().libraries;
    const proj::Library* same = session_->project().findLibrary(name);
    if (same != nullptr && (library_ < 0 || same != &libs[static_cast<std::size_t>(library_)]))
        return tr("There is a library %1 already.").arg(q(name));
    return {};
}

bool ProjectLibraryDialog::apply() {
    const QString name = name_->text().trimmed(), path = QDir::fromNativeSeparators(folder_->text());
    if (library_ >= 0)
        return session_->setLibrary(library_, name, path);
    return session_->addLibrary(name) &&
           (path.isEmpty() ||
            session_->setLibrary(static_cast<int>(session_->project().libraries.size()) - 1, name, path));
}

// ---------------------------------------------------------------------------------------------

TestDialog::TestDialog(ProjectSession* session, int test, QWidget* parent)
    : ProjectDialog(session, test < 0 ? tr("Add test") : tr("Test"), parent)
    , index_(test) {
    const proj::Project& p = session_->project();
    if (test >= 0)
        before_ = p.tests[static_cast<std::size_t>(test)];
    auto* page = new QWidget;
    auto* col = new QVBoxLayout(page);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    col->addLayout(form);
    name_ = new QLineEdit(q(before_.name));
    name_->setObjectName("name");
    form->addRow(tr("&Name:"), name_);
    top_ = new QComboBox;
    top_->setObjectName("top");
    top_->setEditable(true);
    for (const proj::Library& l : p.libraries)
        for (const SourceFile& f : l.files) {
            const std::string text =
                lvd::tools::readTextFile(session_->absolute(q(f.path)).toStdString()).value_or("");
            for (const scan::UnitDecl& u :
                 (f.isVerilog() ? scan::scanVerilog(text) : scan::scanVhdl(text)).units)
                if (u.kind == scan::UnitKind::Entity || u.kind == scan::UnitKind::Configuration ||
                    u.kind == scan::UnitKind::Module)
                    top_->addItem(q(l.name + "." + u.name));
        }
    top_->setEditText(q(before_.top));
    top_->setToolTip(tr("Several units of one library are separated by spaces"));
    form->addRow(tr("&Top unit:"), top_);

    auto* genLabel = new QLabel(tr("&Generics (an empty value keeps the default):"));
    generics_ = new GenericsTable;
    generics_->setMinimumHeight(generics_->fontMetrics().lineSpacing() * 7);
    genLabel->setBuddy(generics_);
    col->addWidget(genLabel);
    col->addWidget(generics_, 1);
    auto* row = new QHBoxLayout;
    genericsNote_ = new QLabel;
    genericsNote_->setWordWrap(true);
    auto* add = new QPushButton(tr("&Add by name"));
    auto* clear = new QPushButton(tr("Clea&r"));
    for (QPushButton* b : {add, clear})
        b->setAutoDefault(false);
    row->addWidget(genericsNote_, 1);
    row->addWidget(add);
    row->addWidget(clear);
    col->addLayout(row);
    connect(add, &QPushButton::clicked, generics_, &GenericsTable::addRow);
    connect(clear, &QPushButton::clicked, generics_, &GenericsTable::clearCurrent);
    connect(generics_, &GenericsTable::changed, this, [this] { refresh(); });

    auto* more = new QFormLayout;
    more->setRowWrapPolicy(QFormLayout::WrapLongRows);
    col->addLayout(more);
    script_ = new PathEdit(PathEdit::Kind::File, tr("Script of the test"),
                           tr("Do scripts (*.do *.tcl);;All files (*)"));
    script_->setBase(session_->dir());
    script_->setText(q(before_.doScript));
    more->addRow(tr("&Script:"), script_);
    commands_ = new QLineEdit(q(before_.commands));
    commands_->setObjectName("commands");
    commands_->setPlaceholderText(tr("run 1 ms; quit      (used when there is no script)"));
    more->addRow(tr("&Commands:"), commands_);
    stopTime_ = new QLineEdit(q(before_.stopTime));
    stopTime_->setObjectName("stopTime");
    stopTime_->setPlaceholderText(tr("1 ms      (without script and commands)"));
    more->addRow(tr("Sto&p time:"), stopTime_);
    QStringList seeds;
    for (const std::uint64_t s : before_.seeds)
        seeds << QString::number(s);
    seeds_ = new QLineEdit(seeds.join(QLatin1Char(' ')));
    seeds_->setObjectName("seeds");
    seeds_->setPlaceholderText(tr("1 2 3 or 1-20: one run for each"));
    more->addRow(tr("See&ds:"), seeds_);
    seedGeneric_ = new QLineEdit(q(before_.seedGeneric));
    seedGeneric_->setObjectName("seedGeneric");
    more->addRow(tr("Generic for t&he seed:"), seedGeneric_);
    timeout_ = new QSpinBox;
    timeout_->setRange(0, 1000000);
    timeout_->setSuffix(tr(" s"));
    timeout_->setSpecialValueText(tr("As the project (%1 s)").arg(p.settings.timeoutSec));
    timeout_->setValue(before_.timeoutSec);
    more->addRow(tr("Ti&me limit:"), timeout_);
    expect_ = new QLineEdit(q(before_.expect));
    expect_->setObjectName("expect");
    expect_->setPlaceholderText(tr("a regular expression"));
    more->addRow(tr("&Output must contain:"), expect_);
    plusargs_ = new LinesEdit(false);
    plusargs_->setLines(toQtList(before_.plusargs));
    plusargs_->edit()->setPlaceholderText(tr("+name or +name=value, one per line"));
    more->addRow(tr("P&lus arguments:"), plusargs_);
    wave_ = overrideBox(before_.wave, p.settings.wave);
    more->addRow(tr("Record a &waveform:"), wave_);
    coverage_ = overrideBox(before_.coverage, p.settings.coverage);
    more->addRow(tr("Collect co&verage:"), coverage_);

    std::vector<std::pair<std::string, std::string>> values;
    for (const std::string& g : before_.generics) {
        const std::size_t eq = g.find('=');
        values.emplace_back(g.substr(0, eq), eq == std::string::npos ? std::string() : g.substr(eq + 1));
    }
    readGenerics();
    generics_->setAssignments(values);
    auto* timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setInterval(250);
    connect(top_, &QComboBox::currentTextChanged, timer, qOverload<>(&QTimer::start));
    connect(timer, &QTimer::timeout, this, [this] { readGenerics(); });
    finish(page, 92, 46);
    if (index_ < 0)
        name_->setFocus();
}

void TestDialog::readGenerics() {
    const proj::Project& p = session_->project();
    std::vector<scan::GenericDecl> list;
    bool editable = true;
    for (const QString& w : top_->currentText().split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        const lvd::tools::DesignUnitName u = lvd::tools::parseDesignUnit(w.toStdString());
        const QString lib = !u.library.empty() ? q(u.library)
                            : p.findLibrary("work") != nullptr || p.libraries.empty()
                                ? QStringLiteral("work")
                                : q(p.libraries.back().name);
        const auto absolute = [this](const QString& f) { return session_->absolute(f); };
        std::string unit = lvd::tools::parseDesignUnit(w.toLower().toStdString()).unit;
        for (int hop = 0; hop < 2; ++hop) { // a configuration has the generics of its entity
            const auto at = findUnitInProject(p, absolute, lib, q(unit), {});
            if (!at)
                break;
            const std::string text = lvd::tools::readTextFile(at->file.toStdString()).value_or("");
            if (proj::languageOf(at->file.toStdString()) != Language::Vhdl) {
                if (list.empty()) {
                    list = scan::verilogParameters(text, u.unit);
                    editable = false;
                }
                break;
            }
            std::string entity;
            for (const scan::UnitDecl& d : scan::scanVhdl(text).units)
                if (d.kind == scan::UnitKind::Configuration && d.name == unit)
                    entity = d.primary;
            if (entity.empty()) {
                const auto more = scan::vhdlGenerics(text, unit);
                if (!editable)
                    list.clear();
                editable = true;
                list.insert(list.end(), more.begin(), more.end());
                break;
            }
            unit = entity;
        }
    }
    generics_->setDeclared(list, editable);
    genericsNote_->setText(!editable ? tr("Parameters of a Verilog top unit cannot be changed at the start.")
                           : list.empty() ? tr("No generics.")
                                          : QString());
    refresh();
}

proj::Test TestDialog::test() const {
    proj::Test t = before_;
    t.name = name_->text().trimmed().toStdString();
    t.top = top_->currentText().simplified().toStdString();
    t.generics.clear();
    for (const auto& [n, v] : generics_->assignments())
        t.generics.push_back(n + "=" + v);
    t.doScript = QDir::fromNativeSeparators(script_->text()).toStdString();
    t.commands = commands_->text().trimmed().toStdString();
    t.stopTime = stopTime_->text().trimmed().toStdString();
    parseSeeds(seeds_->text(), &t.seeds);
    t.seedGeneric = seedGeneric_->text().trimmed().toStdString();
    t.timeoutSec = timeout_->value();
    t.expect = expect_->text().toStdString();
    t.plusargs.clear();
    for (const QString& a : plusargs_->lines())
        t.plusargs.push_back((a.startsWith(QLatin1Char('+')) ? a : QLatin1Char('+') + a).toStdString());
    t.wave = overrideOf(wave_);
    t.coverage = overrideOf(coverage_);
    return t;
}

QString TestDialog::problem() const {
    if (name_->text().trimmed().isEmpty())
        return tr("Give the test a name.");
    const proj::Test t = test();
    if (const QString why = session_->testProblem(index_, t); !why.isEmpty())
        return why;
    if (const QString why = generics_->problem(); !why.isEmpty())
        return why;
    std::vector<std::uint64_t> seeds;
    if (!parseSeeds(seeds_->text(), &seeds))
        return tr("Seeds are numbers or ranges: 1 2 3 or 1-20.");
    static const QRegularExpression time(QStringLiteral("^\\d+\\s*(fs|ps|ns|us|ms|sec|min|hr)$"),
                                         QRegularExpression::CaseInsensitiveOption);
    if (!t.stopTime.empty() && !time.match(q(t.stopTime)).hasMatch())
        return tr("The stop time is a number with a unit: 1 ms.");
    if (!t.doScript.empty() && !QFileInfo::exists(session_->absolute(q(t.doScript))))
        return tr("The script %1 does not exist.").arg(shownPath(q(t.doScript)));
    try {
        const std::regex check(t.expect); // as the regression reads it
    } catch (const std::regex_error&) {
        return tr("'%1' is not a regular expression.").arg(q(t.expect));
    }
    return {};
}

bool TestDialog::apply() {
    return index_ < 0 ? session_->addTest(test()) : session_->setTest(index_, test());
}

// ---------------------------------------------------------------------------------------------

ProjectSettingsDialog::ProjectSettingsDialog(ProjectSession* session, QWidget* parent)
    : ProjectDialog(session, tr("Project settings"), parent) {
    const proj::Settings& s = session_->project().settings;
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    name_ = new QLineEdit(q(s.name));
    name_->setObjectName("name");
    name_->setPlaceholderText(QFileInfo(session_->path()).completeBaseName());
    form->addRow(tr("&Name:"), name_);
    std_ = new QComboBox;
    std_->setObjectName("standard");
    std_->addItems(standardNames());
    std_->setCurrentIndex(standardIndex(s.vhdl));
    form->addRow(tr("VHDL &standard:"), std_);
    libraryRoot_ = new PathEdit(PathEdit::Kind::Folder, tr("Folder for the libraries"));
    libraryRoot_->setBase(session_->dir());
    libraryRoot_->setText(q(s.libraryRoot));
    libraryRoot_->edit()->setPlaceholderText(q(proj::Settings{}.libraryRoot));
    form->addRow(tr("&Libraries are created in:"), libraryRoot_);
    folders_ = new LinesEdit(true);
    folders_->setBase(session_->dir());
    folders_->setLines(toQtList(s.libraryFolders));
    folders_->edit()->setPlaceholderText(tr("every library in these folders can be used"));
    form->addRow(tr("&Folders of compiled libraries:"), folders_);
    mappings_ = new LinesEdit(false);
    QStringList maps;
    for (const auto& [n, d] : s.mappings)
        maps << q(n) + QLatin1Char(' ') + q(d);
    mappings_->setLines(maps);
    mappings_->edit()->setPlaceholderText(tr("NAME FOLDER, one per line"));
    form->addRow(tr("&Other compiled libraries:"), mappings_);

    auto* runs = new QGroupBox(tr("Regression"));
    auto* rf = new QFormLayout(runs);
    rf->setRowWrapPolicy(QFormLayout::DontWrapRows);
    jobs_ = new QSpinBox;
    jobs_->setRange(0, 1024);
    jobs_->setSpecialValueText(tr("One for each processor"));
    jobs_->setValue(s.jobs);
    rf->addRow(tr("Runs at the same &time:"), jobs_);
    timeout_ = new QSpinBox;
    timeout_->setRange(1, 1000000);
    timeout_->setSuffix(tr(" s"));
    timeout_->setValue(s.timeoutSec);
    rf->addRow(tr("Time li&mit of a run:"), timeout_);
    wave_ = new QCheckBox(tr("Record a &waveform of each run"));
    wave_->setChecked(s.wave);
    rf->addRow(wave_);
    coverage_ = new QCheckBox(tr("Collect co&verage"));
    coverage_->setChecked(s.coverage);
    rf->addRow(coverage_);
    kinds_ = new CheckList;
    kinds_->setObjectName("kinds");
    QStringList names, on;
    for (const cov::Kind k : cov::kAllKinds)
        names << QString::fromLatin1(cov::kindOption(k));
    for (const cov::Kind k : cov::parseKinds(s.coverageKinds))
        on << QString::fromLatin1(cov::kindOption(k));
    kinds_->setNames(names);
    kinds_->setChecked(s.coverageKinds.empty() ? names : on);
    kinds_->setFixedHeight(kinds_->fontMetrics().lineSpacing() * 7 + 12);
    rf->addRow(tr("Coverage &kinds:"), kinds_);
    regressionDir_ = new PathEdit(PathEdit::Kind::Folder, tr("Folder for the output of the runs"));
    regressionDir_->setBase(session_->dir());
    regressionDir_->setText(q(s.regressionDir));
    regressionDir_->edit()->setPlaceholderText(q(proj::Settings{}.regressionDir));
    rf->addRow(tr("Out&put folder:"), regressionDir_);
    form->addRow(runs);
    connect(kinds_, &CheckList::changed, this, [this] { refresh(); });
    connect(coverage_, &QCheckBox::toggled, this, [this] { refresh(); });
    finish(page, 90, 46);
}

proj::Settings ProjectSettingsDialog::settings() const {
    proj::Settings s = session_->project().settings;
    const auto path = [](const PathEdit* e, const std::string& fallback) {
        return e->text().isEmpty() ? fallback : QDir::fromNativeSeparators(e->text()).toStdString();
    };
    s.name = name_->text().trimmed().toStdString();
    s.vhdl = kStandards[std_->currentIndex()];
    s.libraryRoot = path(libraryRoot_, proj::Settings{}.libraryRoot);
    s.libraryFolders = toStdList(folders_->lines());
    s.mappings.clear();
    for (const QString& l : mappings_->lines())
        s.mappings.emplace_back(l.section(QLatin1Char(' '), 0, 0).toStdString(),
                                l.section(QLatin1Char(' '), 1).trimmed().toStdString());
    s.jobs = jobs_->value();
    s.timeoutSec = timeout_->value();
    s.wave = wave_->isChecked();
    s.coverage = coverage_->isChecked();
    const QStringList kinds = kinds_->checkedNames();
    // The spelling of the file ("sbt") stays when the kinds are the same.
    std::vector<cov::Kind> now = cov::parseKinds(kinds.join(QLatin1Char(',')).toStdString());
    std::vector<cov::Kind> was = cov::parseKinds(s.coverageKinds);
    std::sort(now.begin(), now.end());
    std::sort(was.begin(), was.end());
    if (kinds.size() == kinds_->count()) {
        if (was.size() != now.size())
            s.coverageKinds.clear();
    } else if (now != was) {
        s.coverageKinds = kinds.join(QLatin1Char(',')).toStdString();
    }
    s.regressionDir = path(regressionDir_, proj::Settings{}.regressionDir);
    return s;
}

QString ProjectSettingsDialog::problem() const {
    for (const QString& l : mappings_->lines())
        if (l.section(QLatin1Char(' '), 1).trimmed().isEmpty() ||
            !proj::isValidName(l.section(QLatin1Char(' '), 0, 0).toStdString()))
            return tr("'%1': write the name of the library, a space and its folder.").arg(l);
    if (coverage_->isChecked() && kinds_->checkedNames().isEmpty())
        return tr("Choose at least one kind of coverage.");
    return {};
}

bool ProjectSettingsDialog::apply() {
    return session_->setSettings(settings());
}

} // namespace lvd::gui
