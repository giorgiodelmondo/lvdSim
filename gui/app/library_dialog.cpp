// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/library_dialog.hpp"

#include "app/dialog_parts.hpp"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QVBoxLayout>

namespace lvd::gui {

LibraryDialog::LibraryDialog(Kind kind, QWidget* parent)
    : QDialog(parent)
    , kind_(kind) {
    const bool isNew = kind == Kind::New;
    setWindowTitle(isNew ? tr("New library") : tr("Map library"));
    auto* top = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    name_ = new QLineEdit;
    name_->setObjectName("name");
    form->addRow(tr("&Name:"), name_);
    folder_ =
        new PathEdit(PathEdit::Kind::Folder, isNew ? tr("Folder of the library") : tr("Library folder"));
    folder_->edit()->setObjectName("folder");
    if (isNew)
        folder_->edit()->setPlaceholderText(tr("a folder with the name of the library, here"));
    form->addRow(tr("&Folder:"), folder_);
    top->addLayout(form);
    problem_ = new QLabel;
    problem_->setObjectName("problem");
    problem_->setWordWrap(true);
    top->addWidget(problem_);
    top->addStretch(1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    top->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(name_, &QLineEdit::textChanged, this, [this] { refresh(); });
    connect(folder_, &PathEdit::changed, this, [this] { refresh(); });
    refresh();
    sizeDialog(this, 70, 10);
}

QString LibraryDialog::name() const {
    return name_->text().trimmed();
}

QString LibraryDialog::folder() const {
    return QDir::fromNativeSeparators(folder_->text());
}

QString LibraryDialog::problem() const {
    static const QRegularExpression valid(QStringLiteral("^[A-Za-z][A-Za-z0-9_]*$"));
    if (name().isEmpty())
        return tr("Give the library a name.");
    if (!valid.match(name()).hasMatch())
        return tr("A library name has letters, digits and underscores and starts with a letter.");
    if (kind_ == Kind::New) {
        const QString dir = folder().isEmpty() ? name() : folder();
        const QFileInfo fi(dir);
        if (fi.exists() && !fi.isDir())
            return tr("%1 is a file.").arg(shownPath(dir));
        if (QFileInfo::exists(dir + "/_NVC_LIB"))
            return tr("There is a library in %1 already; use Map library for it.").arg(shownPath(dir));
        if (fi.isDir() && !QDir(dir).isEmpty())
            return tr("The folder %1 is not empty.").arg(shownPath(dir));
        return {};
    }
    if (folder().isEmpty())
        return tr("Choose the folder of the library.");
    if (!QFileInfo::exists(folder() + "/_NVC_LIB"))
        return tr("There is no library in %1.").arg(shownPath(folder()));
    return {};
}

void LibraryDialog::refresh() {
    const QString why = problem();
    problem_->setText(why);
    ok_->setEnabled(why.isEmpty());
}

} // namespace lvd::gui
