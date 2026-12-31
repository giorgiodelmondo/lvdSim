// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/dialog_parts.hpp"

#include "app/line_breakpoints.hpp"

#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace lvd::gui {

std::vector<std::string> toStdList(const QStringList& l) {
    std::vector<std::string> v;
    v.reserve(static_cast<std::size_t>(l.size()));
    for (const QString& s : l)
        v.push_back(s.toStdString());
    return v;
}

QStringList toQtList(const std::vector<std::string>& v) {
    QStringList l;
    for (const std::string& s : v)
        l << QString::fromStdString(s);
    return l;
}

QScrollArea* scrollPage(QWidget* page) {
    auto* area = new QScrollArea;
    area->setWidget(page);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setFocusPolicy(Qt::NoFocus); // the fields inside get the focus and are scrolled into view
    // Qt scrolls when the focus moves inside the area only, not when it comes in from a button below it.
    QObject::connect(qApp, &QApplication::focusChanged, area, [area](QWidget*, QWidget* now) {
        if (now != nullptr && area->widget() != nullptr && area->widget()->isAncestorOf(now))
            area->ensureWidgetVisible(now);
    });
    return area;
}

void sizeDialog(QDialog* dialog, int columns, int lines) {
    const QFontMetrics fm(dialog->font());
    QSize size(fm.averageCharWidth() * columns, fm.lineSpacing() * lines);
    const QScreen* screen =
        dialog->parentWidget() != nullptr ? dialog->parentWidget()->screen() : dialog->screen();
    if (screen != nullptr) {
        const QSize room = screen->availableGeometry().size();
        size = size.boundedTo(QSize(room.width() * 95 / 100, room.height() * 90 / 100));
    }
    dialog->resize(size);
    dialog->setSizeGripEnabled(true);
}

namespace {

QString below(const QString& path, const QString& base) {
    const QString clean = QDir::cleanPath(QDir::fromNativeSeparators(path));
    if (!QDir::isAbsolutePath(clean))
        return clean;
    const QString rel = pathBelow(base.isEmpty() ? QDir::currentPath() : base, clean);
    return rel.startsWith(QLatin1String("..")) || QDir::isAbsolutePath(rel) ? clean : rel;
}

} // namespace

QString shortPath(const QString& path) {
    return path.isEmpty() ? QString() : below(path, {});
}

QString shownPath(const QString& path) {
    return QDir::toNativeSeparators(path);
}

PathEdit::PathEdit(Kind kind, QString title, QString filter, QWidget* parent)
    : QWidget(parent)
    , kind_(kind)
    , title_(std::move(title))
    , filter_(std::move(filter)) {
    edit_ = new QLineEdit;
    auto* button = new QPushButton(tr("Browse..."));
    button->setAutoDefault(false);
    button->setAccessibleName(title_);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(edit_, 1);
    row->addWidget(button);
    setFocusProxy(edit_);
    connect(edit_, &QLineEdit::textChanged, this, &PathEdit::changed);
    connect(button, &QPushButton::clicked, this, [this] { browse(); });
}

void PathEdit::browse() {
    const QDir base(base_.isEmpty() ? QDir::currentPath() : base_);
    const QString start = text().isEmpty() ? base.path() : base.absoluteFilePath(text());
    QString p;
    if (kind_ == Kind::Folder)
        p = QFileDialog::getExistingDirectory(this, title_, start);
    else if (kind_ == Kind::SaveFile)
        p = QFileDialog::getSaveFileName(this, title_, start, filter_);
    else
        p = QFileDialog::getOpenFileName(this, title_, start, filter_);
    if (!p.isEmpty())
        setText(below(p, base.path()));
}

LinesEdit::LinesEdit(bool folders, QWidget* parent)
    : QWidget(parent) {
    edit_ = new QPlainTextEdit;
    edit_->setTabChangesFocus(true);
    edit_->setLineWrapMode(QPlainTextEdit::NoWrap);
    edit_->setFixedHeight(edit_->fontMetrics().lineSpacing() * 4 + 14);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->addWidget(edit_, 1);
    if (folders) {
        auto* add = new QPushButton(tr("Add folder..."));
        add->setAutoDefault(false);
        row->addWidget(add, 0, Qt::AlignTop);
        connect(add, &QPushButton::clicked, this, [this] {
            const QString base = base_.isEmpty() ? QDir::currentPath() : base_;
            const QString d = QFileDialog::getExistingDirectory(this, tr("Add folder"), base);
            if (!d.isEmpty())
                setLines(lines() << below(d, base));
        });
    }
    setFocusProxy(edit_);
    connect(edit_, &QPlainTextEdit::textChanged, this, &LinesEdit::changed);
}

QStringList LinesEdit::lines() const {
    QStringList out;
    for (const QString& l : edit_->toPlainText().split(QLatin1Char('\n')))
        if (!l.trimmed().isEmpty())
            out << l.trimmed();
    return out;
}

void LinesEdit::setLines(const QStringList& l) {
    edit_->setPlainText(l.join(QLatin1Char('\n')));
}

CheckList::CheckList(QWidget* parent)
    : QListWidget(parent) {
    setUniformItemSizes(true);
    connect(this, &QListWidget::itemChanged, this, [this] {
        if (!filling_)
            emit changed();
    });
}

void CheckList::setNames(const QStringList& names) {
    const QStringList checked = checkedNames();
    filling_ = true;
    clear();
    for (const QString& n : names) {
        auto* it = new QListWidgetItem(n, this);
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Unchecked);
    }
    filling_ = false;
    setChecked(checked);
}

void CheckList::setChecked(const QStringList& names) {
    filling_ = true;
    QStringList rest = names;
    for (int i = 0; i < count(); ++i) {
        const bool on = names.contains(item(i)->text(), Qt::CaseInsensitive);
        item(i)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        rest.removeIf([&](const QString& n) { return n.compare(item(i)->text(), Qt::CaseInsensitive) == 0; });
    }
    for (const QString& n : std::as_const(rest)) {
        auto* it = new QListWidgetItem(n, this);
        it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
        it->setCheckState(Qt::Checked);
    }
    filling_ = false;
    emit changed();
}

QStringList CheckList::checkedNames() const {
    QStringList out;
    for (int i = 0; i < count(); ++i)
        if (item(i)->checkState() == Qt::Checked)
            out << item(i)->text();
    return out;
}

QStringList CheckList::allNames() const {
    QStringList out;
    for (int i = 0; i < count(); ++i)
        out << item(i)->text();
    return out;
}

QPlainTextEdit* commandBox(int lines) {
    auto* box = new QPlainTextEdit;
    box->setReadOnly(true);
    box->setTabChangesFocus(true);
    box->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    box->setFixedHeight(QFontMetrics(box->font()).lineSpacing() * lines + 14);
    return box;
}

} // namespace lvd::gui
