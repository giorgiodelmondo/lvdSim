// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace lvd::gui {

/// Commands the GUI sends on its own account (values of the Objects, Watch and Forces docks, tool tips): they
/// leave no trace in the transcript, not even when they fail. See docs/protocol.md, "Quiet commands".

/// First words of every quiet command; OutputFilter removes the echo of a line that starts with them.
inline constexpr char kQuietPrefix[] = "set ::lvdsim_quiet 1;";

/// `command` so that it always answers with one JSON line: its own reply when that is JSON, {"v":1,"ok":true}
/// when it succeeds with another result, {"v":1,"error":"text"} when it fails (quietError() reads it).
QString quietCommand(const QString& command);

/// `command` without a trace of the line itself: its output and its errors are shown as always.
QString unseenCommand(const QString& command);

/// Asks which of the commands the docks need the simulator has; reply: parseShellFeatures.
QString shellFeaturesQuery();
/// What is declared in a region ("/", "/dut/", or a record signal), with the present values; reply:
/// parseObjectsReply.
QString objectsQuery(const QString& region);
/// The values only, in the order of objectsQuery; reply: parseValuesReply.
QString objectValuesQuery(const QString& region);
/// The present values of single names (signals, variables, elements); with `types` their type names too. A
/// name that cannot be read has an error instead. A value of more than 4096 characters is cut and ends in
/// "...". Reply: parseNamedValues.
QString namedValuesQuery(const QStringList& paths, const QVector<bool>& types);
/// "/dut/mem" of "/dut/mem(3)", "/dut/r" of "/dut/r.a"; other paths unchanged.
QString objectOfElement(const QString& path);
/// Where a name may be declared: a process or region of the design and the paths the name has there.
struct NamePlace {
    QString region; ///< ends in "/"; empty for a process
    QStringList paths;
    bool operator==(const NamePlace&) const = default;
};
/// The value of the first of these names that can be read; reply: parseExamineReply. The search ends at the
/// first place that is a design unit (an entity or module): what is around an instance is not visible inside.
QString firstValueQuery(const QVector<NamePlace>& places);
/// The arrays of the design that may be memories, with what is needed to tell; reply: parseMemoryList. Works
/// for memories that are not in the waveform.
QString memoryListQuery();
/// The present values of `count` words of a memory from index `first` on; reply: parseMemoryWords.
QString memoryWordsQuery(const QString& memory, qint64 first, qint64 count);
/// Does the command layer take this value for the signal? {"v":1,"ok":true} or the error it would give.
/// Nothing is changed. Only the size and form of the value are checked, names of enumeration values are not.
QString checkForceValueQuery(const QString& signal, const QString& value);

/// `when -json [-label l] {condition} [{script}]`; reply: parseWhenAdded.
QString whenCommand(const QString& condition, const QString& script, const QString& label = {});

} // namespace lvd::gui
