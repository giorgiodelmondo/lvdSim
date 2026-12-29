// SPDX-License-Identifier: GPL-3.0-or-later
#include "sim/shell_queries.hpp"

#include "sim/debug_commands.hpp"

#include <QRegularExpression>

namespace lvd::gui {

QString quietCommand(const QString& command) {
    // The result is returned, not printed with puts: the shell then echoes the line before the reply.
    return QLatin1String(kQuietPrefix) + QStringLiteral(" if {[catch {") + command +
           QStringLiteral(
               R"(} ::lvdsim_quiet]} {set ::lvdsim_quiet "{\"v\":1,\"error\":\"[string map {\\ \\\\ \" \\\" \n { } \r { } \t { }} $::lvdsim_quiet]\"}"} elseif {![string match "?\"v\":*" $::lvdsim_quiet]} {set ::lvdsim_quiet "{\"v\":1,\"ok\":true}"} else {set ::lvdsim_quiet})");
}

QString unseenCommand(const QString& command) {
    return QLatin1String(kQuietPrefix) + QLatin1Char(' ') + command;
}

QString shellFeaturesQuery() {
    // Asked by trying them: the command layer has a `when` of its own that only explains that there is none.
    return quietCommand(QStringLiteral(
        R"(apply {{} {set o [expr {![catch {find objects -json -kind generic /} r] && [string match "*\"objects\"*" $r]}]; set w [expr {![catch {when -json} r] && [string match "*\"whens\"*" $r]}]; return "{\"v\":1,\"objects\":$o,\"when\":$w}"}})"));
}

QString objectsQuery(const QString& region) {
    return quietCommand(QStringLiteral("find objects -json -value ") + tclWord(region));
}

QString objectValuesQuery(const QString& region) {
    return quietCommand(QStringLiteral("examine -all -json ") + tclWord(region));
}

QString objectOfElement(const QString& path) {
    static const QRegularExpression element(QStringLiteral("[\\(\\[.][^/]*$"));
    const QRegularExpressionMatch m = element.match(path, path.lastIndexOf(QLatin1Char('/')) + 1);
    return m.hasMatch() && !path.contains(QLatin1Char('\\')) ? path.left(m.capturedStart()) : path;
}

// The limit keeps a large memory from sending all of its contents at every pause: 8 MB are 67 million bits.
QString namedValuesQuery(const QStringList& paths, const QVector<bool>& types) {
    QString list;
    for (int i = 0; i < paths.size(); ++i)
        list += (i > 0 ? QStringLiteral(" ") : QString()) + tclWord(paths[i]) + QLatin1Char(' ') +
                tclWord(types.value(i) ? objectOfElement(paths[i]) : QString());
    return quietCommand(
        QStringLiteral(
            R"(apply {{l} {set out {}; foreach {p t} $l {if {[catch {examine -limit 4096 -json $p} r]} {set r "{\"error\":\"[string map {\\ \\\\ \" \\\" \n { } \r { } \t { }} $r]\"}"}; if {$t eq {} || [catch {describe -json $t} d]} {set d null}; lappend out "{\"value\":$r,\"about\":$d}"}; return "{\"v\":1,\"named\":\[[join $out ,]\]}"}} )") +
        QLatin1Char('{') + list + QLatin1Char('}'));
}

QString firstValueQuery(const QVector<NamePlace>& places) {
    QStringList list;
    for (const NamePlace& place : places) {
        QStringList words;
        for (const QString& p : place.paths)
            words << tclWord(p);
        list << tclWord(place.region) + QStringLiteral(" {") + words.join(QLatin1Char(' ')) +
                    QLatin1Char('}');
    }
    // The unit of an instance is "lib.unit", that of a block or generate statement its label. A region the
    // simulator cannot describe ends the search, too.
    const QString search = QStringLiteral(
        R"tcl(apply {{l} {foreach {region paths} $l {foreach p $paths {if {![catch {examine -limit 4096 -json $p} r]} {return $r}}; if {$region ne {} && ([catch {describe -json -location $region} d] || ![regexp {"unit":"([^"]*)"} $d - unit] || [string first . $unit] >= 0)} {break}}; error {no value}}} )tcl");
    return quietCommand(search + QLatin1Char('{') + list.join(QLatin1Char(' ')) + QLatin1Char('}'));
}

QString checkForceValueQuery(const QString& signal, const QString& value) {
    return quietCommand(
        QStringLiteral("::lvd::signalValues [::lvd::signalName %1] %2").arg(tclWord(signal), tclWord(value)));
}

QString whenCommand(const QString& condition, const QString& script, const QString& label) {
    QString cmd = QStringLiteral("when -json ");
    if (!label.isEmpty())
        cmd += QStringLiteral("-label ") + tclWord(label) + QLatin1Char(' ');
    cmd += tclWord(condition);
    if (!script.trimmed().isEmpty())
        cmd += QLatin1Char(' ') + tclWord(script);
    return cmd;
}

} // namespace lvd::gui
