// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sim/parsers/object_replies.hpp"

#include <lvdwave/radix.hpp>

#include <QStringList>
#include <QVector>
#include <QWidget>

class QLineEdit;
class QMenu;
class QTreeWidget;

namespace lvd::gui {

/// Watch dock: chosen signals, variables, constants and elements by their path in the simulator, with the
/// present value in a radix of their own. Values that differ from the stop before are marked. The pane does
/// not talk to the simulator: valuesWanted() asks for the paths, setValues() brings the answers.
class WatchPane : public QWidget {
    Q_OBJECT
public:
    explicit WatchPane(QWidget* parent = nullptr);

    /// Adds paths that are not there yet; returns how many were added.
    int addPaths(const QStringList& paths);
    /// Same as pressing Return in the path box; false (and a hint) when the text is no path.
    bool submitPath();
    void removeSelected();
    int count() const noexcept { return static_cast<int>(items_.size()); }
    QStringList paths() const;
    void setRadixOfSelected(lvd::wave::Radix radix);

    /// The simulation went on: the next values are compared with the present ones. Answers without it (the
    /// dock was opened, an item was added) leave the marks as they are.
    void valuesOutdated() { ++serial_; }
    /// The question to ask now: the paths, and for which of them the type is still unknown.
    QVector<bool> typesWanted() const;
    /// Answers in the order of `asked` (the paths of the question). Paths removed since are skipped.
    void setValues(const QStringList& asked, const QVector<WatchedValue>& values);
    /// Another simulation, or none: no values, `note` says why.
    void clearValues(const QString& note);

    QString valueOf(const QString& path) const; ///< as shown
    QStringList changedPaths() const;
    QTreeWidget* tree() const noexcept { return tree_; }
    QLineEdit* pathEdit() const noexcept { return path_; }
    QMenu* createContextMenu();

    /// One string per item for the settings: "hex|/dut/count".
    QStringList serialize() const;
    void load(const QStringList& entries);
    /// Adds the entries whose paths are not in the list.
    void addEntries(const QStringList& entries);

signals:
    void itemsChanged(); ///< added, removed or another radix: to be stored
    void valuesWanted();

protected:
    void contextMenuEvent(QContextMenuEvent*) override;
    void showEvent(QShowEvent*) override;

private:
    struct Item {
        QString path;
        lvd::wave::Radix radix = lvd::wave::Radix::Default;
        QString type;
        std::optional<QString> value;
        QString error;
        bool changed = false;
        int serial = 0; ///< serial_ the value belongs to
    };
    int indexOf(const QString& path) const;
    void rebuild();
    void showItem(int index);
    QVector<int> selectedIndexes() const;

    QVector<Item> items_;
    int serial_ = 0;
    QString note_;
    QTreeWidget* tree_ = nullptr;
    QLineEdit* path_ = nullptr;
};

} // namespace lvd::gui
