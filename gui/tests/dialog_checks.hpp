// SPDX-License-Identifier: GPL-3.0-or-later
// Checks that a dialog can be used with the keyboard alone, for the GUI tests.
#pragma once

#include <QAbstractButton>
#include <QDialog>
#include <QGroupBox>
#include <QLabel>
#include <QMap>
#include <QScrollArea>
#include <QSet>
#include <QTabWidget>
#include <QtTest>

namespace lvd::gui::testing {

/// Every Alt key of what a page shows, with the buttons under the pages: each must be there once.
inline QStringList doubleMnemonics(QDialog& d, QTabWidget* pages) {
    QMap<QChar, QStringList> keys;
    const auto add = [&](const QString& text) {
        const QKeySequence k = QKeySequence::mnemonic(text);
        if (!k.isEmpty())
            keys[k.toString().back()] << text;
    };
    if (pages != nullptr)
        for (int i = 0; i < pages->count(); ++i)
            add(pages->tabText(i));
    for (QWidget* w : d.findChildren<QWidget*>()) {
        if (!w->isVisibleTo(&d))
            continue;
        if (const auto* b = qobject_cast<QAbstractButton*>(w))
            add(b->text());
        else if (const auto* l = qobject_cast<QLabel*>(w); l != nullptr && l->buddy() != nullptr)
            add(l->text());
        else if (const auto* g = qobject_cast<QGroupBox*>(w))
            add(g->title());
    }
    QStringList bad;
    for (const QStringList& l : std::as_const(keys))
        if (l.size() > 1)
            bad << l.join(" / ");
    return bad;
}

/// Tab goes through every page and comes back; the widget with the focus is always inside its scroll area.
inline bool tabReachesEverything(QDialog& d, QString* why) {
    QSet<QWidget*> seen;
    QWidget* first = d.focusWidget();
    for (int i = 0; i < 200; ++i) {
        QTest::keyClick(d.focusWidget(), Qt::Key_Tab);
        QWidget* w = d.focusWidget();
        seen.insert(w);
        for (QWidget* p = w; p != nullptr; p = p->parentWidget())
            if (auto* area = qobject_cast<QScrollArea*>(p)) {
                const QRect r(w->mapTo(area->viewport(), QPoint(0, 0)), w->size());
                if (!area->viewport()->rect().intersects(r)) {
                    *why = QString("%1 has the focus but is not visible (step %2, %3,%4 in %5x%6)")
                               .arg(w->objectName())
                               .arg(i)
                               .arg(r.x())
                               .arg(r.y())
                               .arg(area->viewport()->width())
                               .arg(area->viewport()->height());
                    return false;
                }
            }
        if (w == first)
            break;
    }
    if (d.focusWidget() != first) {
        *why = "Tab is caught in " + d.focusWidget()->objectName();
        return false;
    }
    for (QWidget* w : d.findChildren<QWidget*>())
        if (w->isVisibleTo(&d) && w->isEnabled() && (w->focusPolicy() & Qt::TabFocus) != 0 &&
            w->focusProxy() == nullptr && !seen.contains(w) && !w->objectName().startsWith("qt_")) {
            *why = QString("Tab does not reach %1 %2").arg(w->metaObject()->className(), w->objectName());
            return false;
        }
    return true;
}

} // namespace lvd::gui::testing
