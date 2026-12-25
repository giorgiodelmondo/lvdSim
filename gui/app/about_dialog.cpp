// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/about_dialog.hpp"

#include "app/about_info.hpp"

#include <QDialogButtonBox>
#include <QDir>
#include <QFont>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QVBoxLayout>

namespace lvd::gui {

AboutDialog::AboutDialog(const QString& nvcProgram, QWidget* parent)
    : QDialog(parent)
    , nvcProgram_(nvcProgram) {
    setObjectName("aboutDialog");
    setWindowTitle(tr("About lvdsim"));
    auto label = [this](const QString& text, const char* name) {
        auto* l = new QLabel(text, this);
        l->setObjectName(name);
        l->setTextFormat(Qt::PlainText);
        l->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
        l->setWordWrap(true);
        return l;
    };

    QLabel* title = label(tr("lvdsim %1").arg(programVersion()), "aboutTitle");
    QFont big = title->font();
    big.setPointSizeF(big.pointSizeF() * 1.6);
    big.setBold(true);
    title->setFont(big);

    nvc_ = label(tr("asking %1 ...").arg(QDir::toNativeSeparators(nvcProgram_)), "aboutNvc");
    auto* versions = new QFormLayout;
    versions->addRow(tr("Simulator:"), nvc_);
    versions->addRow(tr("Qt:"), label(QString::fromLatin1(qVersion()), "aboutQt"));
    versions->addRow(
        tr("Licence:"),
        label(tr("GNU General Public License, version 3 or later (GPL-3.0-or-later). This program comes "
                 "with no warranty."),
              "aboutLicence"));

    auto* parts = new QGroupBox(tr("Third-party parts"), this);
    auto* form = new QFormLayout(parts);
    for (const ThirdPartyPart& p : thirdPartyParts())
        form->addRow(p.name + QLatin1Char(':'), label(tr("%1; %2").arg(p.licence, p.use), "aboutPart"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(title);
    layout->addWidget(label(tr("HDL simulation front end for the NVC simulator"), "aboutSubtitle"));
    layout->addSpacing(8);
    layout->addLayout(versions);
    layout->addWidget(parts);
    layout->addStretch(1);
    layout->addWidget(buttons);
    resize(560, layout->heightForWidth(560)); // the texts wrap
}

void AboutDialog::setNvcVersion(const QString& line) {
    nvcKnown_ = true;
    nvc_->setText(line.isEmpty()
                      ? tr("%1 does not answer; set LVDSIM_NVC to the full path of the nvc program")
                            .arg(QDir::toNativeSeparators(nvcProgram_))
                      : line);
}

QString AboutDialog::text() const {
    QStringList l;
    for (const QLabel* w : findChildren<QLabel*>())
        l << w->text();
    return l.join(QLatin1Char('\n'));
}

} // namespace lvd::gui
