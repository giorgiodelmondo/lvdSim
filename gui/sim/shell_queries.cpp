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

QString memoryListQuery() {
    // Everything with two dimensions or more. Of VHDL arrays the simulator does not say whether the innermost
    // dimension is the one of a vector, and an array of integers looks like a vector: reading the first
    // element tells ("depth": how many indexes lead to a word). One look per type is enough for those with
    // one dimension.
    return quietCommand(QStringLiteral(
        R"tcl(apply {{} {set out {}; foreach m [regexp -all -inline {\{"name":[^\{\}]*"ranges":\[[^\]]*\][^\{\}]*\}} [find objects -r -json -kind signal,variable /]] {if {![regexp {"path":"((?:[^"\\]|\\.)*)"} $m - path] || ![regexp {"type":"([^"]*)"} $m - type] || ![regexp {"ranges":\["([^\]]*)"\]} $m - ranges]} {continue}; set dims [split [string map [list {","} |] $ranges] |]; if {[string first : [lindex $dims 0]] >= 0} {if {[llength $dims] > 1 || [regexp {^(int|integer|shortint|longint|byte|time|enum)\M} $type]} {lappend out "{\"object\":$m}"}; continue}; set one [expr {[llength $dims] == 1}]; if {$one && [info exists plain($type)]} {continue}; set at [string map [list {\\} \\] $path]; set depth 0; set int false; foreach d [lrange $dims 0 2] {append at "([lindex $d 0])"; incr depth; if {[catch {examine -limit 100 -json $at} r] || ![regexp {"value":"(.*)"\}\]} $r - v]} {set depth 0; break}; if {[regexp {^-?[0-9]+$} $v]} {set int true; break}; if {[string index $v 0] eq "\\"} {break}; if {[string index $v 0] ne "("} {set depth 0; break}}; if {$depth == 0} {if {$one} {set plain($type) 1}; continue}; lappend out "{\"object\":$m,\"depth\":$depth,\"integer\":$int}"}; return "{\"v\":1,\"memories\":\[[join $out ,]\]}"}})tcl"));
}

QString memoryWordsQuery(const QString& memory, qint64 first, qint64 count) {
    // A word that cannot be read does not spoil the others. An array of vectors as word: its bits in a row.
    return quietCommand(
        QStringLiteral(
            R"tcl(apply {{p i n} {set out {}; for {set e [expr {$i + $n}]} {$i < $e} {incr i} {if {[catch {examine -radix binary "${p}($i)"} v]} {set v {}}; lappend out "\"[string map [list \" {} ( {} ) {} , {} { } {}] $v]\""}; return "{\"v\":1,\"words\":\[[join $out ,]\]}"}} )tcl") +
        tclWord(memory) + QStringLiteral(" %1 %2").arg(first).arg(count));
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
