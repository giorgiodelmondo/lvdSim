// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/compile_dialog.hpp"

#include "app/dialog_parts.hpp"

#include <lvdwave/wave_commands.hpp>

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <environment.hpp>
#include <text_util.hpp>
#include <utility>

namespace lvd::gui {

using lvd::tools::CompileChoices;

namespace {

constexpr const char* kStandards[] = {"93", "02", "08", "19"}; // the order of the combo box

QString joined(const std::vector<std::string>& words) {
    return QString::fromStdString(lvd::tools::text::tclCommand("", words)).trimmed();
}

} // namespace

CompileDialog::CompileDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Compile files"));
    setObjectName("compileDialog");
    setAcceptDrops(true);
    auto* top = new QVBoxLayout(this);
    pages_ = new QTabWidget;
    pages_->addTab(scrollPage(filesPage()), tr("&Files"));
    pages_->addTab(scrollPage(optionsPage()), tr("&Options"));
    pages_->addTab(scrollPage(librariesPage()), tr("Li&braries"));
    top->addWidget(pages_, 1);
    auto* label = new QLabel(tr("Com&mands:"));
    command_ = commandBox(4);
    command_->setObjectName("command");
    label->setBuddy(command_);
    top->addWidget(label);
    top->addWidget(command_);
    status_ = new QLabel;
    status_->setObjectName("status");
    status_->setWordWrap(true);
    top->addWidget(status_);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    compile_ = buttons->addButton(tr("&Compile"), QDialogButtonBox::ActionRole);
    compile_->setObjectName("compile");
    stop_ = buttons->addButton(tr("Sto&p"), QDialogButtonBox::ActionRole);
    stop_->setAutoDefault(false);
    simulate_ = buttons->addButton(tr("&Simulate..."), QDialogButtonBox::ActionRole);
    simulate_->setObjectName("simulate");
    simulate_->setAutoDefault(false);
    top->addWidget(buttons);
    buttons->button(QDialogButtonBox::Close)->setAutoDefault(false);
    compile_->setDefault(true); // once it is in the dialog
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(compile_, &QPushButton::clicked, this, [this] {
        if (problem().isEmpty() && !busy_)
            emit compileRequested(choices());
    });
    connect(stop_, &QPushButton::clicked, this, &CompileDialog::cancelRequested);
    connect(simulate_, &QPushButton::clicked, this, &CompileDialog::simulateRequested);
    setChoices({});
    sizeDialog(this, 100, 44);
}

QWidget* CompileDialog::filesPage() {
    auto* page = new QWidget;
    auto* col = new QVBoxLayout(page);
    auto* earlierRow = new QHBoxLayout;
    auto* earlierLabel = new QLabel(tr("&Earlier:"));
    earlier_ = new QComboBox;
    earlier_->setObjectName("earlier");
    earlier_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    earlier_->setMinimumContentsLength(20);
    earlierLabel->setBuddy(earlier_);
    earlierRow->addWidget(earlierLabel);
    earlierRow->addWidget(earlier_, 1);
    col->addLayout(earlierRow);
    auto* libRow = new QHBoxLayout;
    auto* libLabel = new QLabel(tr("Compile into &library:"));
    library_ = new QComboBox;
    library_->setObjectName("library");
    library_->setEditable(true);
    library_->setToolTip(tr("A name that does not exist yet is created in the current folder"));
    libLabel->setBuddy(library_);
    libRow->addWidget(libLabel);
    libRow->addWidget(library_, 1);
    col->addLayout(libRow);

    auto* filesLabel = new QLabel(tr("Source files, in the o&rder they are compiled:"));
    files_ = new QListWidget;
    files_->setObjectName("files");
    files_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    files_->setMinimumHeight(files_->fontMetrics().lineSpacing() * 8);
    filesLabel->setBuddy(files_);
    col->addWidget(filesLabel);
    auto* row = new QHBoxLayout;
    row->addWidget(files_, 1);
    auto* side = new QVBoxLayout;
    const auto button = [&](const QString& text, const char* name, auto fn) {
        auto* b = new QPushButton(text);
        b->setObjectName(name);
        b->setAutoDefault(false);
        side->addWidget(b);
        connect(b, &QPushButton::clicked, this, fn);
        return b;
    };
    button(tr("&Add..."), "addFiles", [this] {
        addFiles(QFileDialog::getOpenFileNames(
            this, tr("Source files"), QDir::currentPath(),
            tr("HDL sources (*.vhd *.vhdl *.v *.vh *.sv *.svh *.vlog);;All files (*)")));
    });
    button(tr("Remo&ve"), "removeFiles", [this] { removeSelected(); });
    button(tr("&Up"), "moveUp", [this] { move(-1); });
    button(tr("&Down"), "moveDown", [this] { move(1); });
    button(tr("Sor&t"), "sortFiles", [this] {
        sortFiles();
    })->setToolTip(tr("Put each file after the files it uses"));
    side->addStretch(1);
    row->addLayout(side);
    col->addLayout(row, 1);

    auto* del = new QShortcut(QKeySequence::Delete, files_, this, [this] { removeSelected(); });
    del->setContext(Qt::WidgetShortcut);
    connect(earlier_, &QComboBox::activated, this, [this](int i) {
        if (i >= 0 && i < static_cast<int>(earlierSets_.size()))
            setChoices(earlierSets_[static_cast<std::size_t>(i)]);
    });
    connect(library_, &QComboBox::currentTextChanged, this, [this] { refresh(); });
    return page;
}

QWidget* CompileDialog::optionsPage() {
    auto* page = new QWidget;
    auto* col = new QVBoxLayout(page);
    const auto box = [this](const QString& text, const QString& tip) {
        auto* c = new QCheckBox(text);
        c->setToolTip(tip);
        connect(c, &QCheckBox::toggled, this, [this] { refresh(); });
        return c;
    };
    auto* vhdl = new QGroupBox(tr("VHDL"));
    auto* vf = new QFormLayout(vhdl);
    std_ = new QComboBox;
    std_->setObjectName("standard");
    std_->addItems({tr("VHDL-1993"), tr("VHDL-2002"), tr("VHDL-2008"), tr("VHDL-2019")});
    vf->addRow(tr("Sta&ndard:"), std_);
    relaxed_ = box(tr("Accept code that older tools accept (-e&xplicit)"), {});
    synthesis_ = box(tr("Warn about incomplete sensitivity lists (-c&heck_synthesis)"), {});
    psl_ = box(tr("Read PS&L in comments (-lvdpsl)"), {});
    vf->addRow(relaxed_);
    vf->addRow(synthesis_);
    vf->addRow(psl_);
    extraVcom_ = new QLineEdit;
    extraVcom_->setObjectName("extraVcom");
    vf->addRow(tr("Other &vcom options:"), extraVcom_);
    col->addWidget(vhdl);

    auto* verilog = new QGroupBox(tr("Verilog and SystemVerilog"));
    auto* gf = new QFormLayout(verilog);
    allSv_ = box(tr("Read .v files as SystemVerilo&g too"), {});
    singleUnit_ = box(tr("Compile the files as one &unit (-mfcu)"),
                      tr("Macros and declarations outside modules are seen by the files that follow"));
    gf->addRow(allSv_);
    gf->addRow(singleUnit_);
    defines_ = new LinesEdit(false);
    defines_->edit()->setPlaceholderText(tr("NAME or NAME=VALUE, one per line"));
    gf->addRow(tr("&Defines:"), defines_);
    incdirs_ = new LinesEdit(true);
    incdirs_->edit()->setPlaceholderText(tr("one folder per line"));
    gf->addRow(tr("&Include folders:"), incdirs_);
    extraVlog_ = new QLineEdit;
    extraVlog_->setObjectName("extraVlog");
    gf->addRow(tr("Othe&r vlog options:"), extraVlog_);
    col->addWidget(verilog);
    col->addStretch(1);
    connect(std_, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
    connect(defines_, &LinesEdit::changed, this, [this] { refresh(); });
    connect(incdirs_, &LinesEdit::changed, this, [this] { refresh(); });
    connect(extraVcom_, &QLineEdit::textChanged, this, [this] { refresh(); });
    connect(extraVlog_, &QLineEdit::textChanged, this, [this] { refresh(); });
    return page;
}

QWidget* CompileDialog::librariesPage() {
    auto* page = new QWidget;
    auto* col = new QVBoxLayout(page);
    auto* label = new QLabel(tr("Other libr&aries the files use:"));
    searched_ = new CheckList;
    searched_->setObjectName("searched");
    label->setBuddy(searched_);
    col->addWidget(label);
    col->addWidget(searched_, 1);
    connect(searched_, &CheckList::changed, this, [this] { refresh(); });
    return page;
}

void CompileDialog::setLibraries(const QStringList& names) {
    const bool was = std::exchange(filling_, true);
    const QString text = library_->currentText();
    // A library that is new here is used by default, one the user switched off stays off.
    QStringList known;
    for (int i = 0; i < searched_->count(); ++i)
        known << searched_->item(i)->text();
    QStringList checked = searched_->checkedNames();
    for (const QString& n : names)
        if (!known.contains(n, Qt::CaseInsensitive))
            checked << n;
    library_->clear();
    library_->addItems(names);
    if (names.isEmpty())
        library_->addItem(QStringLiteral("work"));
    library_->setEditText(text.isEmpty() ? QStringLiteral("work") : text);
    searched_->setNames(names);
    searched_->setChecked(checked);
    filling_ = was;
    refresh();
}

void CompileDialog::setEarlier(const std::vector<CompileChoices>& sets) {
    earlierSets_ = sets;
    earlier_->clear();
    for (const CompileChoices& c : sets) {
        QStringList names;
        for (const std::string& f : c.files)
            names << QString::fromStdString(f).section(QLatin1Char('/'), -1);
        earlier_->addItem(
            tr("%1: %2").arg(QString::fromStdString(c.library),
                             names.mid(0, 6).join(QStringLiteral(", ")) +
                                 (names.size() > 6 ? tr(", ... (%1 files)").arg(names.size()) : QString())));
    }
    earlier_->setEnabled(!sets.empty());
}

void CompileDialog::setChoices(const CompileChoices& c) {
    const bool was = std::exchange(filling_, true);
    files_->clear();
    addFiles(toQtList(c.files));
    library_->setEditText(QString::fromStdString(c.library));
    for (int i = 0; i < std_->count(); ++i)
        if (c.vhdlStd == kStandards[i])
            std_->setCurrentIndex(i);
    relaxed_->setChecked(c.relaxed);
    psl_->setChecked(c.psl);
    synthesis_->setChecked(c.checkSynthesis);
    allSv_->setChecked(c.allSystemVerilog);
    singleUnit_->setChecked(c.singleUnit);
    defines_->setLines(toQtList(c.defines));
    incdirs_->setLines(toQtList(c.incdirs));
    if (!c.files.empty())
        searched_->setChecked(toQtList(c.searchLibraries));
    extraVcom_->setText(joined(c.extraVcom));
    extraVlog_->setText(joined(c.extraVlog));
    filling_ = was;
    refresh();
}

CompileChoices CompileDialog::choices() const {
    CompileChoices c;
    for (int i = 0; i < files_->count(); ++i)
        c.files.push_back(files_->item(i)->text().toStdString());
    c.library = library_->currentText().trimmed().toStdString();
    c.vhdlStd = kStandards[std::max(0, std_->currentIndex())];
    c.relaxed = relaxed_->isChecked();
    c.psl = psl_->isChecked();
    c.checkSynthesis = synthesis_->isChecked();
    c.allSystemVerilog = allSv_->isChecked();
    c.singleUnit = singleUnit_->isChecked();
    c.defines = toStdList(defines_->lines());
    c.incdirs = toStdList(incdirs_->lines());
    for (const QString& l : searched_->checkedNames())
        if (l.compare(library_->currentText().trimmed(), Qt::CaseInsensitive) != 0)
            c.searchLibraries.push_back(l.toStdString());
    c.extraVcom = lvd::wave::parseTclList(extraVcom_->text().toStdString());
    c.extraVlog = lvd::wave::parseTclList(extraVlog_->text().toStdString());
    return c;
}

void CompileDialog::addFiles(const QStringList& files) {
    for (const QString& f : files) {
        const QString name = shortPath(f);
        if (!name.isEmpty() && files_->findItems(name, Qt::MatchExactly).isEmpty())
            files_->addItem(name);
    }
    if (files_->currentRow() < 0 && files_->count() > 0)
        files_->setCurrentRow(0);
    refresh();
}

void CompileDialog::removeSelected() {
    const int row = files_->currentRow();
    qDeleteAll(files_->selectedItems());
    if (files_->count() > 0)
        files_->setCurrentRow(std::clamp(row, 0, files_->count() - 1));
    refresh();
}

void CompileDialog::move(int delta) {
    QList<int> rows;
    for (const QListWidgetItem* it : files_->selectedItems())
        rows << files_->row(it);
    std::sort(rows.begin(), rows.end());
    if (rows.isEmpty() || rows.front() + delta < 0 || rows.back() + delta >= files_->count())
        return;
    if (delta > 0)
        std::reverse(rows.begin(), rows.end());
    QList<QListWidgetItem*> moved;
    for (const int r : std::as_const(rows)) {
        QListWidgetItem* it = files_->takeItem(r);
        files_->insertItem(r + delta, it);
        moved << it;
    }
    files_->setCurrentItem(moved.front(), QItemSelectionModel::ClearAndSelect);
    for (QListWidgetItem* it : std::as_const(moved))
        it->setSelected(true);
    refresh();
}

void CompileDialog::sortFiles() {
    const auto sorted = lvd::tools::sortedForCompile(choices().files, lvd::tools::readTextFile);
    files_->clear();
    addFiles(toQtList(sorted));
}

QString CompileDialog::problem() const {
    const CompileChoices c = choices();
    if (c.files.empty())
        return tr("Add the source files to compile.");
    if (c.library.empty())
        return tr("Choose the library to compile into.");
    for (const std::string& f : c.files)
        if (!QFileInfo::exists(QString::fromStdString(f)))
            return tr("The file %1 does not exist.").arg(shownPath(QString::fromStdString(f)));
    return QString::fromStdString(lvd::tools::compileProblem(c));
}

void CompileDialog::refresh() {
    if (filling_ || compile_ == nullptr)
        return;
    QStringList lines;
    for (const lvd::tools::ToolCommand& c : lvd::tools::compileCommands(choices()))
        lines << QString::fromStdString(lvd::tools::text::tclCommand(c.tool, c.words));
    command_->setPlainText(lines.join(QLatin1Char('\n')));
    const QString why = problem();
    if (!busy_)
        status_->setText(why);
    compile_->setEnabled(why.isEmpty() && !busy_);
    stop_->setEnabled(busy_);
}

void CompileDialog::setBusy(bool busy) {
    busy_ = busy;
    refresh();
    if (busy)
        status_->setText(tr("Compiling..."));
}

void CompileDialog::setResult(bool ok, const QString& text) {
    const bool hadFocus = isActiveWindow();
    setBusy(false);
    status_->setText(text);
    if (hadFocus) // Return goes on with what comes next
        (ok ? simulate_ : compile_)->setFocus();
}

void CompileDialog::dragEnterEvent(QDragEnterEvent* e) {
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void CompileDialog::dropEvent(QDropEvent* e) {
    QStringList files;
    for (const QUrl& u : e->mimeData()->urls())
        if (u.isLocalFile() && QFileInfo(u.toLocalFile()).isFile())
            files << u.toLocalFile();
    addFiles(files);
    e->acceptProposedAction();
}

} // namespace lvd::gui
