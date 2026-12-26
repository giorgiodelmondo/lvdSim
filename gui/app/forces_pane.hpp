// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sim/parsers/object_replies.hpp"

#include <QStringList>
#include <QVector>
#include <QWidget>

class QLabel;
class QPushButton;
class QTreeWidget;

namespace lvd::gui {

/// Forces dock: the signals that are forced now (`force -json`), the values still to come, and buttons to
/// release them.
class ForcesPane : public QWidget {
    Q_OBJECT
public:
    explicit ForcesPane(QWidget* parent = nullptr);

    void setForces(const QVector<ForceInfo>& forces);
    const QVector<ForceInfo>& forces() const noexcept { return forces_; }
    /// Why nothing can be released now (empty: it can).
    void setBlocked(const QString& why);
    QTreeWidget* tree() const noexcept { return tree_; }
    /// "0 at 12 ns, 1 at 17 ns, every 10 ns, until 1 us"
    static QString scheduleText(const ForceInfo& force);
    void releaseSelected();

signals:
    void releaseRequested(const QStringList& paths);
    void releaseAllRequested();

private:
    void updateButtons();

    QVector<ForceInfo> forces_;
    QString blocked_;
    QTreeWidget* tree_ = nullptr;
    QPushButton* release_ = nullptr;
    QPushButton* releaseAll_ = nullptr;
    QLabel* note_ = nullptr;
};

} // namespace lvd::gui
