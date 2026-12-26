// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "app/line_breakpoints.hpp"
#include "sim/parsers/object_replies.hpp"

#include <QSet>

namespace lvd::gui {

/// A condition of the `when` command as the GUI keeps it. As for line breakpoints, the kernel knows only the
/// enabled ones.
struct WhenCondition {
    QString condition;
    QString script; ///< empty: the run ends
    QString label;  ///< given in the shell, kept for the next start
    bool enabled = true;
    LineBreakpoint::State state = LineBreakpoint::State::Planned;
    int id = 0; ///< kernel id, 0 when the kernel does not have it
    int hits = 0;
    QString note; ///< reason of a rejection
    int sent = 0; ///< times it was sent: tells the answer to the last one from those to earlier forms
    bool fromScript = false; ///< a script set it: it does so again at the next start, so it is not stored
    int key = 0;  ///< identity in the GUI, never reused
};

/// The conditions of one design, kept in the settings and merged with what the kernel lists. Plain data.
class ConditionList {
public:
    const QVector<WhenCondition>& items() const noexcept { return items_; }
    int size() const noexcept { return static_cast<int>(items_.size()); }
    bool isEmpty() const noexcept { return items_.isEmpty(); }
    const WhenCondition& operator[](int i) const { return items_[i]; }

    /// Adds an enabled condition (state Planned) and returns its key.
    int add(const QString& condition, const QString& script, const QString& label = {}, bool enabled = true);
    WhenCondition* find(int key);
    const WhenCondition* findId(int id) const;
    void remove(int key);
    void clear() { items_.clear(); }
    void removeMadeByScript();
    /// Adds the conditions of `other` that are not here (same condition, commands and label).
    void addMissing(const ConditionList& other);
    void resetKernelState(); ///< a new simulation: everything is Planned again
    /// Applies the list of the kernel: hit counts, conditions added in the shell, and conditions deleted
    /// there. Ids in `ignored` were deleted by the GUI after the list was asked for. New ones were set by a
    /// script, or typed.
    void mergeKernelList(const QVector<WhenInfo>& list, const QSet<int>& ignored, bool fromScript = false);

    QStringList serialize() const; ///< one JSON object per condition, without those of scripts
    static ConditionList deserialize(const QStringList& entries);

private:
    QVector<WhenCondition> items_;
    int nextKey_ = 1;
};

} // namespace lvd::gui
