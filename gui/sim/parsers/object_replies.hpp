// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sim/parsers/json_replies.hpp"

#include <QStringList>
#include <QVector>

#include <optional>

namespace lvd::gui {

/// Readers for the replies of `find objects`, `examine -all`, `force` and `when` (docs/protocol.md). They
/// follow the rules of json_replies.hpp: no exceptions, unknown members are ignored.

/// The error text of a quiet command that failed (see quietCommand), nothing for any other line.
std::optional<QString> quietError(const QString& text);

/// What the simulator offers (shellFeaturesQuery).
struct ShellFeatures {
    bool objects = false;    ///< find objects, examine -all, values of generics, constants and variables
    bool conditions = false; ///< the `when` command
};
lvd::Result<ShellFeatures> parseShellFeatures(const QString& text);

/// One entry of `find objects -json`.
struct SimObject {
    enum class Kind { Signal, Generic, Constant, Parameter, Localparam, Variable, Other };
    QString name;
    QString path; ///< as `examine` takes it
    /// The path below the instance that was asked for, when the waveform does not have all of `path`: the
    /// block of the unit bound to a component is left out there. Empty otherwise.
    QString inside;
    Kind kind = Kind::Other;
    PortMode mode = PortMode::Unknown;
    QString type;
    int width = 0; ///< scalar elements of a signal, 0 when not given
    QStringList ranges;
    QString process; ///< objects of a process: its name
    bool shared = false;
    std::optional<QString> value;
    bool isSignal() const noexcept { return kind == Kind::Signal; }
};
/// "signal", "generic", ... as the kernel writes them.
QString simObjectKindName(SimObject::Kind kind);

lvd::Result<QVector<SimObject>> parseObjectsReply(const QString& text);
/// The instance that has the path that was asked for in the waveform, when the simulator answered for the
/// block of a component with the same path. Empty when there is just one.
QString otherRegionOf(const QString& objectsReply);
/// `examine -all -json`: one value per object, nothing for one that cannot be shown.
lvd::Result<QVector<std::optional<QString>>> parseValuesReply(const QString& text);

/// `examine -json name`: the first value.
struct NamedValue {
    QString name;
    QString value;
};
lvd::Result<NamedValue> parseExamineReply(const QString& text);

/// One entry of namedValuesQuery().
struct WatchedValue {
    std::optional<QString> value;
    QString error;
    QString type; ///< empty when it was not asked for or is not known
};
lvd::Result<QVector<WatchedValue>> parseNamedValues(const QString& text);

/// One forced signal of `force -json`.
struct ForceInfo {
    struct Pending {
        qint64 timeFs = 0;
        QString value;
    };
    QString name;
    std::optional<QString> value; ///< nothing while the first value is still to come
    QVector<Pending> pending;
    std::optional<qint64> repeatFs;
    std::optional<qint64> cancelFs;
};
lvd::Result<QVector<ForceInfo>> parseForcesReply(const QString& text);

/// One condition of `when -json`, or of "whens" in `breakpoint list -json`.
struct WhenInfo {
    int id = 0;
    QString label;
    QString condition;
    QString script; ///< empty: only stops
    int hits = 0;
};
/// The conditions of a list reply. A `breakpoint list` without conditions (or of an older kernel) has no
/// "whens" and gives an empty list.
lvd::Result<QVector<WhenInfo>> parseWhenList(const QString& text);
struct WhenAdded {
    int id = 0;
    bool alreadyTrue = false; ///< fires when it becomes true the next time
};
lvd::Result<WhenAdded> parseWhenAdded(const QString& text);

} // namespace lvd::gui
