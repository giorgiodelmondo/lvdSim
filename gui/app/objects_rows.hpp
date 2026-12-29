// SPDX-License-Identifier: GPL-3.0-or-later
// Shared by the source files of ObjectsPane: what its rows carry and how they are ordered.
#pragma once

#include <lvdwave/store.hpp>

#include <QString>
#include <QTreeWidgetItem>

namespace lvd::gui::objects_rows {

constexpr int kPathRole = Qt::UserRole; // dotted store path of a signal
constexpr int kIsSignalRole = Qt::UserRole + 1;
constexpr int kModeRole = Qt::UserRole + 2;   // PortMode as int
constexpr int kMemoryRole = Qt::UserRole + 3; // dotted path of the memory a group item stands for
constexpr int kOrderRole = Qt::UserRole + 4;  // creation order
constexpr int kRegionRole = Qt::UserRole + 5; // region of a scope row, "/dut/"
constexpr int kObjectRole = Qt::UserRole + 6; // SimObject::Kind of a row that only the simulator knows
constexpr int kShellRole = Qt::UserRole + 7;  // path in the simulator of such a row
constexpr int kTipRole = Qt::UserRole + 8;    // tool tip without the value
constexpr int kArrayRole = Qt::UserRole + 10; // such a row may be a memory (mayBeMemory)
constexpr int kRowRole = Qt::UserRole + 9;    // path of the row in the waveform (see SimObject::inside)

/// Rows sort by the column's text (numbers by value), instances always first.
class ObjectsItem : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem& other) const override;
};

/// The region `find objects` takes for a scope: "/dut/", for a record signal "/dut/rec"; empty for a package.
QString regionOf(const lvd::wave::WaveStore& store, lvd::wave::ScopeId scope);

} // namespace lvd::gui::objects_rows
