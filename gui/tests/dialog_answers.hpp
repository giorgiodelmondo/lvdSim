// SPDX-License-Identifier: GPL-3.0-or-later
// Answers modal dialogs from a timer, for GUI tests that use the menus as a person does.
#pragma once

#include <QAbstractButton>
#include <QApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QTimer>

namespace lvd::gui::testing {

/// Answers the dialogs in the order given: a file name for a file dialog, the text of a button for a
/// question. "" cancels.
class Answers {
public:
    explicit Answers(QStringList answers)
        : answers_(std::move(answers)) {
        QObject::connect(&timer_, &QTimer::timeout, [this] {
            QWidget* m = QApplication::activeModalWidget();
            if (m == nullptr)
                return;
            if (m == last_) { // the answer did not close it: a test must fail then, not wait for ever
                if (auto* stuck = qobject_cast<QDialog*>(m); stuck != nullptr && ++waited_ == 400) {
                    seen << "not closed by its answer";
                    stuck->reject();
                }
                return;
            }
            last_ = m;
            waited_ = 0;
            const QString a = answers_.isEmpty() ? QString() : answers_.takeFirst();
            auto* d = qobject_cast<QDialog*>(m);
            if (d == nullptr)
                return;
            seen << d->windowTitle();
            if (auto* box = qobject_cast<QMessageBox*>(d))
                texts << box->text() + QLatin1Char('\n') + box->informativeText();
            // Not from here: a second dialog that the click opens would keep this timer from firing again.
            QTimer::singleShot(0, d, [this, d, a] { give(d, a); });
        });
        timer_.start(5);
    }
    qsizetype left() const { return answers_.size(); }
    QStringList seen;  ///< titles
    QStringList texts; ///< of the message boxes

private:
    void give(QDialog* d, const QString& a) {
        if (a.isEmpty()) {
            d->reject();
        } else if (auto* f = qobject_cast<QFileDialog*>(d)) {
            f->findChild<QLineEdit*>("fileNameEdit")->setText(a);
            // Through the button, as a click does it.
            f->findChild<QDialogButtonBox*>()
                ->button(f->acceptMode() == QFileDialog::AcceptSave ? QDialogButtonBox::Save
                                                                    : QDialogButtonBox::Open)
                ->click();
        } else {
            for (QAbstractButton* b : d->findChildren<QAbstractButton*>())
                if (b->text().remove('&') == a)
                    return b->click();
            seen << "no button " + a;
            d->reject();
        }
    }

    QStringList answers_;
    QTimer timer_;
    int waited_ = 0;
    QPointer<QWidget> last_; // the next dialog can have the same address
};

} // namespace lvd::gui::testing
