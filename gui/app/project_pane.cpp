// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/project_pane.hpp"

#include "app/project_dialogs.hpp"
#include "app/project_session.hpp"

#include <QAction>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <set>
#include <utility>

namespace lvd::gui {

namespace build = lvd::tools::build;

namespace {

enum Kind { kLibrary = 1, kFile, kTestsRoot, kTest };
constexpr int kKindRole = Qt::UserRole;
constexpr int kLibRole = Qt::UserRole + 1;
constexpr int kFileRole = Qt::UserRole + 2;
constexpr int kNameRole = Qt::UserRole + 3;

QPixmap drawStatus(StatusIcon kind, int size) {
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal s = size;
    const QRectF r(s * 0.1, s * 0.1, s * 0.8, s * 0.8);
    auto disc = [&](const QColor& c) {
        p.setPen(QPen(c.darker(130), s / 16));
        p.setBrush(c);
        p.drawEllipse(r);
    };
    QPen mark(Qt::white, s / 8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    switch (kind) {
    case StatusIcon::Ok: {
        disc(QColor(0x2e, 0x9d, 0x48));
        p.setPen(mark);
        QPainterPath path;
        path.moveTo(s * 0.3, s * 0.52);
        path.lineTo(s * 0.45, s * 0.67);
        path.lineTo(s * 0.72, s * 0.36);
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
        break;
    }
    case StatusIcon::OutOfDate:
        disc(QColor(0xe0, 0xa0, 0x1c));
        p.setPen(mark);
        p.drawLine(QPointF(s * 0.5, s * 0.28), QPointF(s * 0.5, s * 0.52));
        p.drawLine(QPointF(s * 0.5, s * 0.52), QPointF(s * 0.66, s * 0.62));
        break;
    case StatusIcon::Failed:
    case StatusIcon::TimedOut:
        disc(kind == StatusIcon::Failed ? QColor(0xd0, 0x33, 0x2b) : QColor(0x9b, 0x3c, 0xb0));
        p.setPen(mark);
        if (kind == StatusIcon::Failed) {
            p.drawLine(QPointF(s * 0.34, s * 0.34), QPointF(s * 0.66, s * 0.66));
            p.drawLine(QPointF(s * 0.66, s * 0.34), QPointF(s * 0.34, s * 0.66));
        } else {
            p.drawLine(QPointF(s * 0.5, s * 0.3), QPointF(s * 0.5, s * 0.5));
            p.drawLine(QPointF(s * 0.5, s * 0.5), QPointF(s * 0.35, s * 0.62));
        }
        break;
    case StatusIcon::Missing:
        p.setPen(QPen(QColor(0x90, 0x90, 0x90), s / 10, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(r);
        break;
    case StatusIcon::Busy:
        disc(QColor(0x2f, 0x6f, 0xd6));
        p.setPen(Qt::NoPen);
        p.setBrush(Qt::white);
        for (int i = 0; i < 3; ++i)
            p.drawEllipse(QPointF(s * (0.3 + 0.2 * i), s * 0.5), s * 0.06, s * 0.06);
        break;
    case StatusIcon::Pending:
        p.setPen(QPen(QColor(0x70, 0x70, 0x70), s / 12));
        p.setBrush(QColor(0xe8, 0xe8, 0xe8));
        p.drawEllipse(r);
        break;
    }
    return pm;
}

} // namespace

QIcon statusIcon(StatusIcon kind) {
    QIcon icon;
    for (const int size : {16, 20, 24, 32})
        icon.addPixmap(drawStatus(kind, size));
    return icon;
}

ProjectPane::ProjectPane(ProjectSession* session, QWidget* parent)
    : QWidget(parent)
    , session_(session) {
    toolBar_ = new QToolBar(this);
    toolBar_->setIconSize(QSize(16, 16));
    toolBar_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto add = [this](const char* name, const QString& text, const QString& tip, auto fn) {
        QAction* a = toolBar_->addAction(text);
        a->setObjectName(name);
        a->setToolTip(tip);
        connect(a, &QAction::triggered, this, fn);
        return a;
    };
    add("compileOutOfDate", tr("Compile"),
        tr("Analyse the files that changed and the files that depend on them"),
        [this] { compile(build::Mode::OutOfDate); });
    add("compileAll", tr("All"), tr("Analyse every file of the project"),
        [this] { compile(build::Mode::All); });
    add("compileSelected", tr("Selected"), tr("Analyse the selected files and the files that depend on them"),
        [this] { compileSelected(); });
    toolBar_->addSeparator();
    add("addFiles", tr("Add..."), tr("Add source files to the selected library"),
        [this] { addFilesDialog(); });
    add("removeItem", tr("Remove"),
        tr("Remove what is selected from the project; the files stay on the disk"),
        [this] { removeSelected(); });
    add("moveUp", tr("Up"), tr("Move the file up in the compile order, or the library or test in its list"),
        [this] { moveSelected(-1); });
    add("moveDown", tr("Down"),
        tr("Move the file down in the compile order, or the library or test in its list"),
        [this] { moveSelected(1); });
    add("editOptions", tr("Options..."),
        tr("Options of the selected files, library or test; of the project when nothing is selected"),
        [this] { editSelected(); });
    toolBar_->addSeparator();
    add("simulateTest", tr("Simulate"), tr("Start the selected test in the simulator"), [this] {
        if (!selectedTest().isEmpty())
            emit simulateRequested(selectedTest());
    });
    add("regressTests", tr("Regress"), tr("Run the selected test, or all tests, as a batch regression"),
        [this] {
            const QString t = selectedTest();
            emit regressionRequested(t.isEmpty() ? QStringList() : QStringList{t});
        });

    const auto addToMenu = [this](const char* name, const QString& text, auto fn) {
        auto* a = new QAction(text, this);
        a->setObjectName(name);
        connect(a, &QAction::triggered, this, fn);
        menuActions_ << a;
    };
    addToMenu("addLibrary", tr("Add library..."), [this] { addLibraryDialog(); });
    addToMenu("addTest", tr("Add test..."), [this] { addTestDialog(); });
    addToMenu("projectSettings", tr("Project settings..."), [this] { projectSettingsDialog(); });

    diskBar_ = new QFrame(this);
    diskBar_->setObjectName("diskBar");
    diskBar_->setFrameShape(QFrame::StyledPanel);
    diskBar_->setAutoFillBackground(true);
    diskBar_->setBackgroundRole(QPalette::ToolTipBase);
    diskBar_->setForegroundRole(QPalette::ToolTipText);
    diskText_ = new QLabel;
    diskText_->setWordWrap(true);
    diskText_->setForegroundRole(QPalette::ToolTipText);
    auto* reload = new QPushButton(tr("Reload"));
    reload->setObjectName("diskReload");
    auto* keep = new QPushButton(tr("Keep mine"));
    keep->setObjectName("diskKeep");
    auto* barLayout = new QHBoxLayout(diskBar_);
    barLayout->setContentsMargins(6, 3, 6, 3);
    barLayout->addWidget(diskText_, 1);
    barLayout->addWidget(reload);
    barLayout->addWidget(keep);
    diskBar_->hide();
    connect(reload, &QPushButton::clicked, this, [this] {
        if (!session_->reload())
            diskText_->setText(tr("It cannot be read again: %1").arg(session_->lastError()));
    });
    connect(keep, &QPushButton::clicked, session_, &ProjectSession::keepMine);
    connect(session_, &ProjectSession::diskChanged, this, [this] { updateDiskBar(); });

    tree_ = new QTreeWidget(this);
    tree_->setColumnCount(2);
    tree_->setHeaderLabels({tr("Library / file / test"), tr("Status")});
    tree_->setUniformRowHeights(true);
    tree_->header()->setStretchLastSection(false);
    tree_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    tree_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    // The same actions as the tool bar in a context menu (the tool bar may be cut off in a narrow dock).
    tree_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(tree_, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (QTreeWidgetItem* it = tree_->itemAt(pos); it != nullptr && !it->isSelected())
            tree_->setCurrentItem(it);
        QMenu menu(this);
        for (QAction* a : toolBar_->actions())
            if (a->isSeparator())
                menu.addSeparator();
            else if (qobject_cast<QWidgetAction*>(a) == nullptr)
                menu.addAction(a);
        menu.addSeparator();
        menu.addActions(menuActions_.toList());
        menu.exec(tree_->viewport()->mapToGlobal(pos));
    });
    connect(tree_, &QTreeWidget::itemSelectionChanged, this, [this] { updateActions(); });
    connect(tree_, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem* it, int) {
        const int kind = it->data(0, kKindRole).toInt();
        if (kind == kFile) {
            const auto& lib = session_->project().libraries.at(it->data(0, kLibRole).toUInt());
            emit sourceRequested(session_->absolute(QString::fromStdString(
                                     lib.files.at(it->data(0, kFileRole).toUInt()).path)),
                                 0);
        } else if (kind == kTest) {
            emit simulateRequested(it->data(0, kNameRole).toString());
        }
    });

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(toolBar_);
    layout->addWidget(diskBar_);
    layout->addWidget(tree_);

    connect(session_, &ProjectSession::projectChanged, this, [this] {
        rebuild();
        updateDiskBar();
    });
    connect(session_, &ProjectSession::statusChanged, this, [this] { updateStatus(); });
    connect(session_, &ProjectSession::compileProgress, this, [this](int) { updateStatus(); });
    connect(session_, &ProjectSession::compileStarted, this, [this](int) { updateActions(); });
    connect(session_, &ProjectSession::compileFinished, this, [this](int) { updateActions(); });
    rebuild();
}

QAction* ProjectPane::action(const QString& objectName) const {
    for (QAction* a : toolBar_->actions())
        if (a->objectName() == objectName)
            return a;
    for (QAction* a : menuActions_)
        if (a->objectName() == objectName)
            return a;
    return nullptr;
}

void ProjectPane::rebuild() {
    const auto sel = selectedFile();
    const int selLibrary = selectedLibrary();
    const QString selTest = selectedTest();
    tree_->clear();
    if (!session_->isOpen()) {
        updateActions();
        return;
    }
    const auto& p = session_->project();
    for (std::size_t l = 0; l < p.libraries.size(); ++l) {
        const auto& lib = p.libraries[l];
        auto* li = new QTreeWidgetItem(tree_);
        li->setText(0, QString::fromStdString(lib.name));
        li->setToolTip(0, session_->absolute(QString::fromStdString(p.libraryPath(lib))));
        li->setData(0, kKindRole, kLibrary);
        li->setData(0, kLibRole, static_cast<int>(l));
        QFont f = li->font(0);
        f.setBold(true);
        li->setFont(0, f);
        for (std::size_t k = 0; k < lib.files.size(); ++k) {
            const auto& sf = lib.files[k];
            auto* fi = new QTreeWidgetItem(li);
            fi->setText(0, QString::fromStdString(sf.path));
            fi->setData(0, kKindRole, kFile);
            fi->setData(0, kLibRole, static_cast<int>(l));
            fi->setData(0, kFileRole, static_cast<int>(k));
            QStringList opts;
            if (sf.isVerilog())
                opts << (sf.effectiveLanguage() == lvd::tools::proj::Language::SystemVerilog
                             ? tr("SystemVerilog")
                             : tr("Verilog"));
            else
                opts << tr("VHDL-%1").arg(QString::fromStdString(p.vhdlOf(sf)));
            if (sf.relaxed)
                opts << tr("relaxed");
            for (const std::string& d : sf.defines)
                opts << QStringLiteral("+define+") + QString::fromStdString(d);
            for (const std::string& d : sf.incdirs)
                opts << QStringLiteral("+incdir+") + QString::fromStdString(d);
            fi->setToolTip(0, session_->absolute(QString::fromStdString(sf.path)) + "\n" + opts.join(", "));
        }
    }
    auto* tests = new QTreeWidgetItem(tree_);
    tests->setText(0, tr("Tests"));
    tests->setData(0, kKindRole, kTestsRoot);
    QFont f = tests->font(0);
    f.setBold(true);
    tests->setFont(0, f);
    for (const auto& t : p.tests) {
        auto* ti = new QTreeWidgetItem(tests);
        ti->setText(0, QString::fromStdString(t.name));
        ti->setText(1, QString::fromStdString(t.top));
        ti->setData(0, kKindRole, kTest);
        ti->setData(0, kNameRole, QString::fromStdString(t.name));
        QStringList tip;
        for (const auto& g : t.generics)
            tip << "-g" + QString::fromStdString(g);
        if (!t.seeds.empty())
            tip << tr("%n seed(s)", "", static_cast<int>(t.seeds.size()));
        ti->setToolTip(0, tip.join(' '));
    }
    tree_->expandAll();
    updateStatus();
    if (sel.first >= 0)
        selectFile(sel.first, sel.second);
    else if (selLibrary >= 0)
        selectLibrary(selLibrary);
    else if (!selTest.isEmpty())
        selectTest(selTest);
    updateActions();
}

void ProjectPane::updateStatus() {
    if (!session_->isOpen())
        return;
    const auto& st = session_->statuses();
    for (int l = 0; l < tree_->topLevelItemCount(); ++l) {
        QTreeWidgetItem* li = tree_->topLevelItem(l);
        if (li->data(0, kKindRole).toInt() != kLibrary)
            continue;
        int stale = 0;
        for (int k = 0; k < li->childCount(); ++k) {
            QTreeWidgetItem* fi = li->child(k);
            const int idx =
                session_->fileIndex(fi->data(0, kLibRole).toInt(), fi->data(0, kFileRole).toInt());
            if (idx < 0 || idx >= static_cast<int>(st.size()))
                continue;
            const build::FileStatus& s = st[static_cast<std::size_t>(idx)];
            StatusIcon icon = StatusIcon::Ok;
            QString text = tr("up to date");
            if (idx == session_->compilingFile()) {
                icon = StatusIcon::Busy;
                text = tr("analysing");
            } else if (s.state == build::FileState::Failed) {
                icon = StatusIcon::Failed;
                text = tr("failed");
            } else if (s.state == build::FileState::Missing) {
                icon = StatusIcon::Missing;
                text = tr("file missing");
            } else if (s.state == build::FileState::OutOfDate) {
                icon = StatusIcon::OutOfDate;
                text = QString::fromLatin1(build::reasonText(s.reason));
                if (s.reason == build::Reason::Dependency && s.cause >= 0) {
                    const auto files = build::projectFiles(session_->project());
                    const auto c = files[static_cast<std::size_t>(s.cause)];
                    text += " " + QString::fromStdString(session_->project()
                                                             .libraries[static_cast<std::size_t>(c.library)]
                                                             .files[static_cast<std::size_t>(c.file)]
                                                             .path)
                                      .section('/', -1);
                }
            }
            stale += s.state == build::FileState::UpToDate ? 0 : 1;
            fi->setIcon(0, statusIcon(icon));
            fi->setText(1, text);
        }
        li->setText(1, stale == 0 ? tr("%n file(s)", "", li->childCount())
                                  : tr("%1 of %2 to compile").arg(stale).arg(li->childCount()));
    }
}

std::pair<int, int> ProjectPane::selectedFile() const {
    const QList<QTreeWidgetItem*> sel = tree_->selectedItems();
    if (sel.isEmpty() || sel.front()->data(0, kKindRole).toInt() != kFile)
        return {-1, -1};
    return {sel.front()->data(0, kLibRole).toInt(), sel.front()->data(0, kFileRole).toInt()};
}

QVector<std::pair<int, int>> ProjectPane::selectedFiles() const {
    QVector<std::pair<int, int>> out;
    for (const QTreeWidgetItem* it : tree_->selectedItems())
        if (it->data(0, kKindRole).toInt() == kFile)
            out.push_back({it->data(0, kLibRole).toInt(), it->data(0, kFileRole).toInt()});
    std::sort(out.begin(), out.end());
    return out;
}

bool ProjectPane::selectLibrary(int library) {
    for (int i = 0; i < tree_->topLevelItemCount(); ++i)
        if (QTreeWidgetItem* it = tree_->topLevelItem(i);
            it->data(0, kKindRole).toInt() == kLibrary && it->data(0, kLibRole).toInt() == library) {
            tree_->setCurrentItem(it);
            return true;
        }
    return false;
}

int ProjectPane::selectedTestIndex() const {
    const std::string name = selectedTest().toStdString();
    const auto& tests = session_->project().tests;
    for (std::size_t i = 0; i < tests.size(); ++i)
        if (!name.empty() && tests[i].name == name)
            return static_cast<int>(i);
    return -1;
}

int ProjectPane::selectedLibrary() const {
    const QList<QTreeWidgetItem*> sel = tree_->selectedItems();
    if (sel.isEmpty())
        return -1;
    const int kind = sel.front()->data(0, kKindRole).toInt();
    return (kind == kFile || kind == kLibrary) ? sel.front()->data(0, kLibRole).toInt() : -1;
}

QString ProjectPane::selectedTest() const {
    const QList<QTreeWidgetItem*> sel = tree_->selectedItems();
    if (sel.isEmpty() || sel.front()->data(0, kKindRole).toInt() != kTest)
        return {};
    return sel.front()->data(0, kNameRole).toString();
}

bool ProjectPane::selectFile(int library, int file) {
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        if ((*it)->data(0, kKindRole).toInt() == kFile && (*it)->data(0, kLibRole).toInt() == library &&
            (*it)->data(0, kFileRole).toInt() == file) {
            tree_->setCurrentItem(*it);
            return true;
        }
    return false;
}

bool ProjectPane::selectTest(const QString& name) {
    for (QTreeWidgetItemIterator it(tree_); *it; ++it)
        if ((*it)->data(0, kKindRole).toInt() == kTest && (*it)->data(0, kNameRole).toString() == name) {
            tree_->setCurrentItem(*it);
            return true;
        }
    return false;
}

void ProjectPane::updateActions() {
    const bool open = session_->isOpen();
    const bool busy = session_->compiling();
    const auto file = selectedFile();
    const bool hasFile = file.first >= 0;
    const bool hasTest = !selectedTest().isEmpty();
    auto set = [this](const char* name, bool on) {
        if (QAction* a = action(name))
            a->setEnabled(on);
    };
    set("compileOutOfDate", open && !busy);
    set("compileAll", open && !busy);
    set("compileSelected", open && !busy && hasFile);
    set("addFiles", open && (selectedLibrary() >= 0 || session_->project().libraries.size() == 1));
    const auto& p = session_->project();
    const int lib = hasFile ? -1 : selectedLibrary(), test = selectedTestIndex();
    set("removeItem", open && (hasFile || hasTest || lib >= 0));
    int at = -1, count = 0; // what Up and Down move
    if (hasFile && selectedFiles().size() == 1) {
        at = file.second;
        count = static_cast<int>(p.libraries[static_cast<std::size_t>(file.first)].files.size());
    } else if (!hasFile && lib >= 0) {
        at = lib;
        count = static_cast<int>(p.libraries.size());
    } else if (test >= 0) {
        at = test;
        count = static_cast<int>(p.tests.size());
    }
    set("moveUp", at > 0);
    set("moveDown", at >= 0 && at + 1 < count);
    for (const char* n : {"editOptions", "addLibrary", "addTest", "projectSettings"})
        set(n, open);
    set("simulateTest", hasTest);
    set("regressTests", open && !session_->project().tests.empty() && !session_->regressionRunning());
}

void ProjectPane::addFilesDialog() {
    const int lib = std::max(selectedLibrary(), session_->project().libraries.size() == 1 ? 0 : -1);
    if (lib < 0 || !dialogs_)
        return;
    const QStringList files =
        QFileDialog::getOpenFileNames(this, tr("Add source files"), session_->dir(),
                                      tr("HDL sources (*.vhd *.vhdl *.v *.sv *.vh *.svh);;All files (*)"));
    session_->addFiles(lib, files);
}

void ProjectPane::removeSelected() {
    auto files = selectedFiles();
    if (!files.isEmpty()) {
        std::reverse(files.begin(), files.end()); // the places of the others stay right
        for (const auto& [l, f] : std::as_const(files))
            session_->removeFile(l, f);
        return;
    }
    if (const int t = selectedTestIndex(); t >= 0) {
        session_->removeTest(t);
        return;
    }
    const int lib = selectedLibrary();
    if (lib < 0)
        return;
    const auto& l = session_->project().libraries[static_cast<std::size_t>(lib)];
    const QString text =
        tr("Remove library %1 with %n file(s) from the project?\n\nNothing is deleted on the disk.", "",
           static_cast<int>(l.files.size()))
            .arg(QString::fromStdString(l.name));
    const bool yes =
        question_   ? question_(text)
        : !dialogs_ ? false
                    : l.files.empty() || QMessageBox::question(this, tr("lvdsim"), text) == QMessageBox::Yes;
    if (yes)
        session_->removeLibrary(lib);
}

void ProjectPane::moveSelected(int delta) {
    const auto f = selectedFile();
    if (f.first >= 0) {
        if (session_->moveFile(f.first, f.second, delta))
            selectFile(f.first, f.second + delta);
        return;
    }
    if (const int t = selectedTestIndex(); t >= 0) {
        session_->moveTest(t, delta); // the selection follows its name
        return;
    }
    if (const int l = selectedLibrary(); session_->moveLibrary(l, delta))
        selectLibrary(l + delta);
}

void ProjectPane::compileSelected() {
    std::set<int> files;
    for (const auto& [l, f] : selectedFiles())
        files.insert(session_->fileIndex(l, f));
    if (!files.empty())
        compile(build::Mode::Selected, files);
}

void ProjectPane::compile(build::Mode mode, const std::set<int>& files) {
    if (!session_->compile(mode, files))
        emit problem(session_->lastError());
}

void ProjectPane::updateDiskBar() {
    const bool on = session_->changedOnDisk();
    diskBar_->setVisible(on);
    if (on)
        diskText_->setText(
            session_->modified()
                ? tr("%1 was changed by another program. Reload it (what you changed here is lost) or keep "
                     "your version, which the next save writes.")
                      .arg(QFileInfo(session_->path()).fileName())
                : tr("%1 was changed by another program.").arg(QFileInfo(session_->path()).fileName()));
}

namespace {

QDialog* opened(QDialog* d) {
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->open();
    return d;
}

} // namespace

QDialog* ProjectPane::editSelected() {
    if (!session_->isOpen())
        return nullptr;
    if (const auto files = selectedFiles(); !files.isEmpty())
        return opened(new FileOptionsDialog(session_, files, this));
    if (const int t = selectedTestIndex(); t >= 0)
        return opened(new TestDialog(session_, t, this));
    if (const int l = selectedLibrary(); l >= 0)
        return opened(new ProjectLibraryDialog(session_, l, this));
    return projectSettingsDialog();
}

QDialog* ProjectPane::addLibraryDialog() {
    return session_->isOpen() ? opened(new ProjectLibraryDialog(session_, -1, this)) : nullptr;
}

QDialog* ProjectPane::addTestDialog() {
    return session_->isOpen() ? opened(new TestDialog(session_, -1, this)) : nullptr;
}

QDialog* ProjectPane::projectSettingsDialog() {
    return session_->isOpen() ? opened(new ProjectSettingsDialog(session_, this)) : nullptr;
}

} // namespace lvd::gui
