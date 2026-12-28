// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/start_sim_dialog.hpp"

#include "app/dialog_parts.hpp"
#include "app/generics_table.hpp"

#include <lvdwave/wave_commands.hpp>

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <coverage.hpp>
#include <memory>
#include <text_util.hpp>
#include <translate.hpp>
#include <utility>

namespace lvd::gui {

namespace cov = lvd::tools::cov;
using lvd::tools::SdfChoice;
using lvd::tools::SimChoices;

namespace {

constexpr int kKindRole = Qt::UserRole;

QPushButton* smallButton(const QString& text) {
    auto* b = new QPushButton(text);
    b->setAutoDefault(false); // Return in a field starts the simulation
    return b;
}

} // namespace

StartSimDialog::StartSimDialog(Services services, QWidget* parent)
    : QDialog(parent)
    , services_(std::move(services)) {
    setWindowTitle(tr("Start simulation"));
    setObjectName("startSimDialog");
    auto* top = new QVBoxLayout(this);
    pages_ = new QTabWidget;
    pages_->addTab(scrollPage(designPage()), tr("&Design"));
    pages_->addTab(scrollPage(librariesPage()), tr("&Libraries and coverage"));
    pages_->addTab(scrollPage(timingPage()), tr("&Timing (SDF)"));
    pages_->addTab(scrollPage(scriptPage()), tr("S&cript and options"));
    top->addWidget(pages_, 1);

    auto* commandLabel = new QLabel(tr("C&ommand:"));
    command_ = commandBox(3);
    command_->setObjectName("command");
    commandLabel->setBuddy(command_);
    top->addWidget(commandLabel);
    top->addWidget(command_);
    problem_ = new QLabel;
    problem_->setObjectName("problem");
    problem_->setWordWrap(true);
    top->addWidget(problem_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto* defaults = buttons->addButton(tr("D&efaults"), QDialogButtonBox::ResetRole);
    defaults->setAutoDefault(false);
    defaults->setToolTip(tr("Forget the generics and options chosen for these units"));
    connect(defaults, &QPushButton::clicked, this, [this] {
        QStringList units;
        for (const QString& t : topNames())
            units << (lvd::tools::parseDesignUnit(t.toStdString()).library.empty()
                          ? library_->currentText() + QLatin1Char('.') + t
                          : t);
        const QStringList all = searched_->allNames();
        generics_->setAssignments({});
        setWords(units);
        searched_->setChecked(all);
    });
    start_ = buttons->addButton(tr("&Start"), QDialogButtonBox::AcceptRole);
    start_->setObjectName("start");
    top->addWidget(buttons);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    start_->setDefault(true); // once it is in the dialog
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (problem().isEmpty()) {
            emit startRequested(words());
            accept();
        }
    });

    genericsTimer_ = new QTimer(this);
    genericsTimer_->setSingleShot(true);
    genericsTimer_->setInterval(250); // while a name is typed
    connect(genericsTimer_, &QTimer::timeout, this, [this] { readGenerics(); });

    for (const lvd::tools::LibraryInfo& l : services_.libraries)
        library_->addItem(QString::fromStdString(l.name));
    connect(library_, &QComboBox::currentTextChanged, this, [this] {
        listUnits();
        if (!filling_) {
            tops_->clear();
            refresh();
        }
    });
    setWords({});
    sizeDialog(this, 110, 46);
    filter_->setFocus();
}

QWidget* StartSimDialog::designPage() {
    auto* page = new QWidget;
    auto* col = new QVBoxLayout(page);

    auto* where = new QHBoxLayout;
    auto* libLabel = new QLabel(tr("Li&brary:"));
    library_ = new QComboBox;
    library_->setObjectName("library");
    library_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    libLabel->setBuddy(library_);
    auto* filterLabel = new QLabel(tr("&Filter:"));
    filter_ = new QLineEdit;
    filter_->setObjectName("unitFilter");
    filter_->setClearButtonEnabled(true);
    filterLabel->setBuddy(filter_);
    allUnits_ = new QCheckBox(tr("Sho&w packages too"));
    where->addWidget(libLabel);
    where->addWidget(library_);
    where->addWidget(filterLabel);
    where->addWidget(filter_, 1);
    where->addWidget(allUnits_);
    col->addLayout(where);

    units_ = new QTreeWidget;
    units_->setObjectName("units");
    units_->setColumnCount(2);
    units_->setHeaderLabels({tr("Design unit"), tr("Kind")});
    units_->setRootIsDecorated(false);
    units_->setUniformRowHeights(true);
    units_->header()->setStretchLastSection(false);
    units_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    units_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    units_->setMinimumHeight(units_->fontMetrics().lineSpacing() * 5);
    units_->setAccessibleName(tr("Design units"));
    units_->setToolTip(
        tr("Tick the units to simulate. The first one is the root of the design; tick a second "
           "one for a unit that has to be elaborated next to it."));
    col->addWidget(units_, 2);

    auto* topRow = new QHBoxLayout;
    auto* topLabel = new QLabel(tr("Top &units:"));
    tops_ = new QLineEdit;
    tops_->setObjectName("tops");
    tops_->setToolTip(tr("Names separated by spaces, the root of the design first"));
    topLabel->setBuddy(tops_);
    topRow->addWidget(topLabel);
    topRow->addWidget(tops_, 1);
    col->addLayout(topRow);

    auto* genLabel = new QLabel(tr("&Generics and parameters (an empty value keeps the default):"));
    generics_ = new GenericsTable;
    generics_->setObjectName("generics");
    generics_->setMinimumHeight(generics_->fontMetrics().lineSpacing() * 5);
    genLabel->setBuddy(generics_);
    col->addWidget(genLabel);
    col->addWidget(generics_, 3);
    auto* genRow = new QHBoxLayout;
    genericsNote_ = new QLabel;
    genericsNote_->setObjectName("genericsNote");
    genericsNote_->setWordWrap(true);
    auto* add = smallButton(tr("&Add by name"));
    add->setToolTip(tr("A generic of an instance, for example /tb/dut/WIDTH"));
    auto* remove = smallButton(tr("Clea&r"));
    genRow->addWidget(genericsNote_, 1);
    genRow->addWidget(add);
    genRow->addWidget(remove);
    col->addLayout(genRow);

    connect(filter_, &QLineEdit::textChanged, this, [this] { filterUnits(); });
    connect(allUnits_, &QCheckBox::toggled, this, [this] { filterUnits(); });
    connect(units_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* it, int) {
        if (!filling_)
            toggleTop(it->text(0), it->checkState(0) == Qt::Checked);
    });
    connect(units_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* it, int) {
        tops_->setText(it->text(0)); // only this one
        topsEdited();
    });
    connect(tops_, &QLineEdit::textEdited, this, [this] { topsEdited(); });
    connect(generics_, &GenericsTable::changed, this, [this] { refresh(); });
    connect(add, &QPushButton::clicked, generics_, &GenericsTable::addRow);
    connect(remove, &QPushButton::clicked, generics_, &GenericsTable::clearCurrent);
    return page;
}

QWidget* StartSimDialog::timingPage() {
    auto* page = new QWidget;
    auto* col = new QVBoxLayout(page);
    auto* label = new QLabel(tr("Delays from SD&F files (an empty instance is the whole design):"));
    sdf_ = new QTableWidget(0, 3);
    sdf_->setObjectName("sdf");
    sdf_->setHorizontalHeaderLabels({tr("Delays"), tr("Instance"), tr("File")});
    sdf_->horizontalHeader()->setStretchLastSection(true);
    sdf_->verticalHeader()->hide();
    sdf_->setTabKeyNavigation(false);
    sdf_->setSelectionMode(QAbstractItemView::SingleSelection);
    sdf_->setMinimumHeight(sdf_->fontMetrics().lineSpacing() * 5);
    label->setBuddy(sdf_);
    col->addWidget(label);
    col->addWidget(sdf_, 1);
    auto* row = new QHBoxLayout;
    auto* add = smallButton(tr("&Add SDF file..."));
    add->setObjectName("addSdf");
    auto* remove = smallButton(tr("&Remove"));
    row->addWidget(add);
    row->addWidget(remove);
    row->addStretch(1);
    col->addLayout(row);
    noTimingChecks_ = new QCheckBox(tr("S&witch the timing checks off"));
    noTimingChecks_->setObjectName("noTimingChecks");
    col->addWidget(noTimingChecks_);

    connect(add, &QPushButton::clicked, this, [this] {
        const QString f =
            QFileDialog::getOpenFileName(this, tr("SDF file"), {}, tr("SDF files (*.sdf);;All files (*)"));
        if (!f.isEmpty())
            addSdfRow({SdfChoice::Corner::Typ, {}, shortPath(f).toStdString()});
        refresh();
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        sdf_->removeRow(sdf_->currentRow());
        refresh();
    });
    connect(sdf_, &QTableWidget::itemChanged, this, [this] { refresh(); });
    connect(noTimingChecks_, &QCheckBox::toggled, this, [this] { refresh(); });
    return page;
}

void StartSimDialog::addSdfRow(const SdfChoice& c) {
    const int row = sdf_->rowCount();
    sdf_->insertRow(row);
    auto* corner = new QComboBox;
    corner->addItems({tr("minimum"), tr("typical"), tr("maximum")}); // in the order of SdfChoice::Corner
    corner->setCurrentIndex(static_cast<int>(c.corner));
    sdf_->setCellWidget(row, 0, corner);
    sdf_->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(c.instance)));
    sdf_->setItem(row, 2, new QTableWidgetItem(QString::fromStdString(c.file)));
    sdf_->resizeColumnToContents(0);
    sdf_->setCurrentCell(row, 1);
    connect(corner, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
}

QWidget* StartSimDialog::librariesPage() {
    auto* page = new QWidget;
    auto* col = new QVBoxLayout(page);
    auto* label = new QLabel(tr("Libraries the desi&gn uses:"));
    searched_ = new CheckList;
    searched_->setObjectName("searched");
    searched_->setMinimumHeight(searched_->fontMetrics().lineSpacing() * 5);
    label->setBuddy(searched_);
    col->addWidget(label);
    col->addWidget(searched_, 1);
    if (!services_.alwaysSearched.isEmpty()) {
        auto* always = new QLabel(tr("Always searched (library folders and the open project): %1")
                                      .arg(services_.alwaysSearched.join(QStringLiteral(", "))));
        always->setWordWrap(true);
        col->addWidget(always);
    }
    coverage_ = new QGroupBox(tr("Collect code co&verage"));
    coverage_->setObjectName("coverage");
    coverage_->setCheckable(true);
    auto* form = new QFormLayout(coverage_);
    coverageKinds_ = new CheckList;
    coverageKinds_->setObjectName("coverageKinds");
    QStringList kinds;
    for (const cov::Kind k : cov::kAllKinds)
        kinds << QString::fromLatin1(cov::kindOption(k));
    coverageKinds_->setNames(kinds);
    coverageKinds_->setMinimumHeight(coverageKinds_->fontMetrics().lineSpacing() * 5);
    form->addRow(tr("&Kinds:"), coverageKinds_);
    coverageFile_ = new PathEdit(PathEdit::Kind::SaveFile, tr("Coverage database"),
                                 tr("Coverage databases (*.ncdb);;All files (*)"));
    coverageFile_->edit()->setPlaceholderText(tr("<top unit>.ncdb"));
    form->addRow(tr("Data&base:"), coverageFile_);
    col->addWidget(coverage_, 1);
    memories_ = new QCheckBox(tr("Record &memories (arrays) in the waveform"));
    memories_->setObjectName("memories");
    col->addWidget(memories_);
    recordAll_ = new QCheckBox(tr("Record all signals in the Record all si&gnals in the waveformwaveform"));
    recordAll_->setObjectName("recordAll");
    recordAll_->setToolTip(
        tr("Otherwise Simulation > Record all signals decides: when it is off, the signals of "
           "Wave, List and Memory and those of the log command are recorded"));
    col->addWidget(recordAll_);

    connect(searched_, &CheckList::changed, this, [this] { refresh(); });
    connect(coverage_, &QGroupBox::toggled, this, [this] { refresh(); });
    connect(coverageKinds_, &CheckList::changed, this, [this] { refresh(); });
    connect(coverageFile_, &PathEdit::changed, this, [this] { refresh(); });
    connect(memories_, &QCheckBox::toggled, this, [this] { refresh(); });
    connect(recordAll_, &QCheckBox::toggled, this, [this] { refresh(); });
    return page;
}

QWidget* StartSimDialog::scriptPage() {
    auto* page = new QWidget;
    auto* form = new QFormLayout(page);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    startup_ = new PathEdit(PathEdit::Kind::File, tr("Startup script"),
                            tr("Do scripts (*.do *.tcl);;All files (*)"));
    startup_->edit()->setObjectName("startup");
    startup_->edit()->setPlaceholderText(tr("wave.do   or   add wave -r /*; run 1 us"));
    form->addRow(tr("Startup scri&pt or commands:"), startup_);
    auto* help = new QLabel(tr("Runs once the design is loaded. Commands are separated by semicolons."));
    help->setWordWrap(true);
    form->addRow(help);
    plusargs_ = new LinesEdit(false);
    plusargs_->edit()->setPlaceholderText(tr("+name or +name=value, one per line"));
    form->addRow(tr("Pl&us arguments:"), plusargs_);
    extra_ = new QLineEdit;
    extra_->setObjectName("extra");
    form->addRow(tr("Other &vsim options:"), extra_);
    auto* help2 = new QLabel(tr("As in the transcript; a word with spaces goes in braces: {-GNAME=\"a b\"}. "
                                "Help > Command reference lists the options."));
    help2->setWordWrap(true);
    form->addRow(help2);
    connect(startup_, &PathEdit::changed, this, [this] { refresh(); });
    connect(plusargs_, &LinesEdit::changed, this, [this] { refresh(); });
    connect(extra_, &QLineEdit::textChanged, this, [this] { refresh(); });
    return page;
}

QLineEdit* StartSimDialog::startupEdit() const {
    return startup_->edit();
}

QStringList StartSimDialog::topNames() const {
    return tops_->text().split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

// ---------------------------------------------------------------------------------------------
// Units

void StartSimDialog::listUnits() {
    const bool was = std::exchange(filling_, true);
    units_->clear();
    QStringList others;
    for (const lvd::tools::LibraryInfo& l : services_.libraries) {
        const QString name = QString::fromStdString(l.name);
        if (name.compare(library_->currentText(), Qt::CaseInsensitive) != 0) {
            if (!services_.alwaysSearched.contains(name, Qt::CaseInsensitive))
                others << name;
            continue;
        }
        for (const lvd::tools::LibraryUnit& u : l.units) {
            auto* it = new QTreeWidgetItem(units_);
            it->setText(0, QString::fromStdString(u.name));
            it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            it->setCheckState(0, Qt::Unchecked);
        }
    }
    searched_->setNames(others);
    // nvc needs -L for every library that is not in a library folder. Most designs use all of theirs.
    searched_->setChecked(others);
    filling_ = was;
    markTops();
    filterUnits();
    if (services_.finder == nullptr || library_->currentText().isEmpty())
        return;
    const int asked = ++kindsAsked_;
    services_.finder->unitKinds(
        library_->currentText(),
        [self = QPointer(this), asked](const std::vector<lvd::tools::UnitKindEntry>& kinds) {
            if (self == nullptr || asked != self->kindsAsked_)
                return;
            const bool busy = std::exchange(self->filling_, true);
            for (int i = 0; i < self->units_->topLevelItemCount(); ++i) {
                QTreeWidgetItem* it = self->units_->topLevelItem(i);
                for (const lvd::tools::UnitKindEntry& k : kinds)
                    if (QString::fromStdString(k.name) == it->text(0)) {
                        it->setText(1, QString::fromStdString(k.kind));
                        it->setData(0, kKindRole, k.canBeTop() ? 1 : 2);
                    }
            }
            self->filling_ = busy;
            self->filterUnits();
        });
}

void StartSimDialog::filterUnits() {
    const QString f = filter_->text().trimmed();
    for (int i = 0; i < units_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* it = units_->topLevelItem(i);
        const bool package = it->data(0, kKindRole).toInt() == 2;
        it->setHidden((package && !allUnits_->isChecked()) || !it->text(0).contains(f, Qt::CaseInsensitive));
    }
}

lvd::tools::DesignUnitName StartSimDialog::topUnit(const QString& top) const {
    lvd::tools::DesignUnitName u = lvd::tools::parseDesignUnit(top.toStdString());
    if (u.library.empty())
        u.library = library_->currentText().toStdString();
    return u;
}

bool StartSimDialog::isUnit(const QString& top, const QString& unit) const {
    const lvd::tools::DesignUnitName u = topUnit(top);
    return QString::fromStdString(u.unit).compare(unit, Qt::CaseInsensitive) == 0 &&
           QString::fromStdString(u.library).compare(library_->currentText(), Qt::CaseInsensitive) == 0;
}

void StartSimDialog::markTops() {
    const QStringList tops = topNames();
    const bool was = std::exchange(filling_, true);
    for (int i = 0; i < units_->topLevelItemCount(); ++i) {
        QTreeWidgetItem* it = units_->topLevelItem(i);
        const bool on =
            std::any_of(tops.begin(), tops.end(), [&](const QString& t) { return isUnit(t, it->text(0)); });
        it->setCheckState(0, on ? Qt::Checked : Qt::Unchecked);
        if (on && units_->currentItem() == nullptr) {
            units_->setCurrentItem(it);
            units_->scrollToItem(it);
        }
    }
    filling_ = was;
}

void StartSimDialog::toggleTop(const QString& unit, bool on) {
    QStringList tops = topNames();
    tops.removeIf([&](const QString& t) { return isUnit(t, unit); });
    if (on)
        tops << unit;
    tops_->setText(tops.join(QLatin1Char(' ')));
    topsEdited();
}

void StartSimDialog::topsEdited() {
    markTops();
    genericsTimer_->start();
    refresh();
}

void StartSimDialog::readGenerics() {
    genericsTimer_->stop();
    const QStringList tops = topNames();
    const QStringList key = QStringList{library_->currentText()} + tops;
    if (key == genericsFor_)
        return;
    genericsFor_ = key;
    const int asked = ++genericsAsked_;
    if (services_.finder == nullptr || tops.isEmpty()) {
        generics_->setDeclared({});
        genericsNote_->clear();
        return;
    }
    // Every top is asked for; the table is filled when the last answer is there.
    struct Answers {
        std::vector<UnitGenerics> all;
        std::size_t missing = 0;
    };
    auto answers = std::make_shared<Answers>();
    answers->all.resize(static_cast<std::size_t>(tops.size()));
    answers->missing = answers->all.size();
    for (std::size_t i = 0; i < answers->all.size(); ++i) {
        const lvd::tools::DesignUnitName unit = topUnit(tops[static_cast<int>(i)]);
        services_.finder->findGenerics(
            QString::fromStdString(unit.library), QString::fromStdString(unit.unit),
            [self = QPointer(this), asked, answers, i, tops](const UnitGenerics& g) {
                answers->all[i] = g;
                if (--answers->missing > 0 || self == nullptr || asked != self->genericsAsked_)
                    return;
                std::vector<lvd::tools::scan::GenericDecl> list;
                bool editable = false, verilog = false;
                QStringList unknown;
                for (std::size_t k = 0; k < answers->all.size(); ++k) {
                    const UnitGenerics& u = answers->all[k];
                    if (u.file.isEmpty())
                        unknown << tops[static_cast<int>(k)];
                    verilog = verilog || (!u.editable && !u.generics.empty());
                    editable = editable || u.editable;
                    if (!u.editable && answers->all.size() > 1)
                        continue; // cannot be set: not worth a row next to those that can
                    for (const auto& d : u.generics)
                        if (std::none_of(list.begin(), list.end(), [&](const auto& x) {
                                return lvd::tools::text::lower(x.name) == lvd::tools::text::lower(d.name);
                            }))
                            list.push_back(d);
                }
                self->generics_->setDeclared(list, editable);
                QStringList notes;
                if (!unknown.isEmpty())
                    notes << self->tr("The source of %1 is not known: add its generics by name.")
                                 .arg(unknown.join(QStringLiteral(", ")));
                if (verilog)
                    notes << self->tr("Parameters of a Verilog top unit cannot be changed at the start.");
                if (list.empty() && notes.isEmpty())
                    notes << self->tr("No generics.");
                self->genericsNote_->setText(notes.join(QLatin1Char(' ')));
                self->refresh();
            });
    }
}

bool StartSimDialog::settle(int timeoutMs) {
    if (services_.finder == nullptr)
        return true;
    QElapsedTimer t;
    t.start();
    if (genericsTimer_->isActive())
        readGenerics();
    return services_.finder->waitForIdle(timeoutMs - static_cast<int>(t.elapsed()));
}

// ---------------------------------------------------------------------------------------------
// Choices

void StartSimDialog::setWords(const QStringList& vsimWords) {
    const SimChoices c = lvd::tools::simChoices(toStdList(vsimWords));
    const bool was = std::exchange(filling_, true);
    const QString lib = QString::fromStdString(c.library);
    int at = library_->findText(lib, Qt::MatchFixedString);
    if (at < 0 && !vsimWords.isEmpty()) {
        library_->addItem(lib);
        at = library_->count() - 1;
    }
    if (at >= 0)
        library_->setCurrentIndex(at);
    listUnits();
    tops_->setText(toQtList(c.tops).join(QLatin1Char(' ')));
    generics_->setAssignments(c.generics);
    while (sdf_->rowCount() > 0)
        sdf_->removeRow(0);
    for (const SdfChoice& s : c.sdf)
        addSdfRow(s);
    noTimingChecks_->setChecked(c.noTimingChecks);
    if (!vsimWords.isEmpty())
        searched_->setChecked(toQtList(c.searchLibraries));
    coverage_->setChecked(c.coverage);
    QStringList kinds;
    if (cov::parseKinds(c.coverageKinds).empty()) { // also for a word vsim does not know
        for (const cov::Kind k : cov::kAllKinds)
            kinds << QString::fromLatin1(cov::kindOption(k));
    } else {
        for (const cov::Kind k : cov::parseKinds(c.coverageKinds))
            kinds << QString::fromLatin1(cov::kindOption(k));
    }
    coverageKinds_->setChecked(kinds);
    coverageFile_->setText(QString::fromStdString(c.coverageFile));
    memories_->setChecked(c.recordMemories);
    recordAll_->setChecked(c.recordAll);
    startup_->setText(QString::fromStdString(c.startup));
    plusargs_->setLines(toQtList(c.plusargs));
    extra_->setText(QString::fromStdString(lvd::tools::text::tclCommand("", c.extra)).trimmed());
    filling_ = was;
    units_->setCurrentItem(nullptr);
    markTops();
    genericsFor_.clear();
    genericsTimer_->start(0);
    refresh();
}

void StartSimDialog::setLibraries(const std::vector<lvd::tools::LibraryInfo>& libraries,
                                  const QStringList& alwaysSearched) {
    const auto same = [](const lvd::tools::LibraryInfo& a, const lvd::tools::LibraryInfo& b) {
        return a.name == b.name && std::equal(a.units.begin(), a.units.end(), b.units.begin(), b.units.end(),
                                              [](const auto& x, const auto& y) { return x.name == y.name; });
    };
    if (services_.alwaysSearched == alwaysSearched &&
        std::equal(libraries.begin(), libraries.end(), services_.libraries.begin(), services_.libraries.end(),
                   same))
        return;
    const QStringList keep = words();
    const bool chosen = !topNames().isEmpty();
    const QString lib = library_->currentText();
    services_.libraries = libraries;
    services_.alwaysSearched = alwaysSearched;
    const bool was = std::exchange(filling_, true);
    library_->clear();
    for (const lvd::tools::LibraryInfo& l : libraries)
        library_->addItem(QString::fromStdString(l.name));
    library_->setCurrentIndex(std::max(0, library_->findText(lib, Qt::MatchFixedString)));
    filling_ = was;
    setWords(chosen ? keep : QStringList());
}

void StartSimDialog::chooseUnit(const QString& designUnit) {
    const QString lib = designUnit.section(QLatin1Char('.'), 0, 0);
    const QString unit = designUnit.section(QLatin1Char('.'), 1);
    const QStringList last = services_.remembered ? services_.remembered(lib, {unit}) : QStringList();
    setWords(last.isEmpty() ? QStringList{designUnit} : last);
    if (last.isEmpty()) // nothing was chosen yet: most designs use all their libraries
        searched_->setChecked(searched_->allNames());
}

SimChoices StartSimDialog::choices() const {
    SimChoices c;
    c.library = library_->currentText().toStdString();
    for (const QString& t : topNames())
        c.tops.push_back(t.toStdString());
    c.generics = generics_->assignments();
    for (int i = 0; i < sdf_->rowCount(); ++i) {
        SdfChoice s;
        const auto* corner = qobject_cast<QComboBox*>(sdf_->cellWidget(i, 0));
        const auto text = [this, i](int col) {
            const QTableWidgetItem* it = sdf_->item(i, col);
            return it == nullptr ? std::string() : it->text().trimmed().toStdString();
        };
        s.corner = static_cast<SdfChoice::Corner>(corner == nullptr ? 1 : corner->currentIndex());
        s.instance = text(1);
        s.file = text(2);
        if (!s.file.empty())
            c.sdf.push_back(std::move(s));
    }
    c.noTimingChecks = noTimingChecks_->isChecked();
    c.searchLibraries = toStdList(searched_->checkedNames());
    c.coverage = coverage_->isChecked();
    if (c.coverage) {
        const QStringList kinds = coverageKinds_->checkedNames();
        if (kinds.size() < coverageKinds_->count())
            c.coverageKinds = kinds.join(QLatin1Char(',')).toStdString();
        c.coverageFile = coverageFile_->text().toStdString();
    }
    c.recordMemories = memories_->isChecked();
    c.recordAll = recordAll_->isChecked();
    c.startup = startup_->text().toStdString();
    for (const QString& a : plusargs_->lines())
        c.plusargs.push_back((a.startsWith(QLatin1Char('+')) ? a : QLatin1Char('+') + a).toStdString());
    c.extra = lvd::wave::parseTclList(extra_->text().toStdString());
    return c;
}

QStringList StartSimDialog::words() const {
    return toQtList(lvd::tools::vsimWords(choices()));
}

QString StartSimDialog::problem() const {
    if (library_->currentText().isEmpty())
        return tr("There is no library yet: compile the sources first (Tools > Compile files).");
    if (topNames().isEmpty())
        return tr("Choose the design unit to simulate.");
    for (const QString& t : topNames()) {
        const lvd::tools::DesignUnitName top = topUnit(t);
        const QString lib = QString::fromStdString(top.library);
        for (const lvd::tools::LibraryInfo& l : services_.libraries)
            if (QString::fromStdString(l.name).compare(lib, Qt::CaseInsensitive) == 0 &&
                std::none_of(l.units.begin(), l.units.end(), [&](const auto& u) {
                    return lvd::tools::text::lower(u.name) == lvd::tools::text::lower(top.unit);
                }))
                return tr("Library %1 has no design unit %2.").arg(lib, QString::fromStdString(top.unit));
    }
    if (const QString g = generics_->problem(); !g.isEmpty())
        return g;
    if (coverage_->isChecked() && coverageKinds_->checkedNames().isEmpty())
        return tr("Choose at least one kind of coverage.");
    for (const lvd::tools::SdfChoice& s : choices().sdf)
        if (!QFileInfo::exists(QString::fromStdString(s.file)))
            return tr("The SDF file %1 does not exist.").arg(shownPath(QString::fromStdString(s.file)));
    return services_.check ? services_.check(words()) : QString();
}

void StartSimDialog::refresh() {
    if (filling_ || start_ == nullptr)
        return;
    command_->setPlainText(QString::fromStdString(lvd::tools::text::tclCommand("vsim", toStdList(words()))));
    const QString why = problem();
    problem_->setText(why);
    start_->setEnabled(why.isEmpty());
}

} // namespace lvd::gui
