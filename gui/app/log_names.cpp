// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/log_names.hpp"

#include "sim/debug_commands.hpp"

#include <QAction>
#include <QCoreApplication>
#include <QMenu>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <functional>

namespace lvd::gui {

using namespace lvd::wave;

namespace {

QString tr(const char* text) {
    return QCoreApplication::translate("Recording", text);
}

/// "count[7:0]" -> "count": the range belongs to the waveform, an index does not.
QString withoutRange(QString name) {
    static const QRegularExpression range(QStringLiteral("(?<=.)\\[[^\\[\\]]*:[^\\[\\]]*\\]$"));
    return name.remove(range);
}

/// Splits at the dots, but not inside an extended identifier (\a.b\).
QStringList pathParts(const QString& dotted) {
    QStringList out;
    QString part;
    bool extended = false;
    for (qsizetype i = 0; i < dotted.size(); ++i) {
        const QChar c = dotted[i];
        if (c == QLatin1Char('\\'))
            extended = part.isEmpty() ? dotted.indexOf(c, i + 1) > 0 : false;
        if (c == QLatin1Char('.') && !extended) {
            out << part;
            part.clear();
        } else {
            part += c;
        }
    }
    return out << part;
}

void walk(const DisplayItem& item, const std::function<void(const DisplayItem&)>& visit) {
    visit(item);
    for (const DisplayItem& c : item.children)
        walk(c, visit);
}

} // namespace

QString kernelSignalName(const WaveStore& store, SignalId id) {
    const Signal& s = store.entry(id);
    QString path = withoutRange(QString::fromStdString(s.name()));
    const auto& tops = store.scope(kRootScope).children;
    for (ScopeId sc = s.scope(); sc != kRootScope; sc = store.scope(sc).parent)
        if (tops.empty() || sc != tops.front())
            path = QString::fromStdString(store.scope(sc).name) + QLatin1Char('/') + path;
    return QLatin1Char('/') + path;
}

QString kernelSignalName(const std::string& dottedPath) {
    QStringList parts = pathParts(QString::fromStdString(dottedPath));
    if (parts.size() < 2)
        return {};
    parts.removeFirst();
    parts.last() = withoutRange(parts.last());
    return QLatin1Char('/') + parts.join(QLatin1Char('/'));
}

void addExpressionPaths(const std::string& text, const WaveSpace& space, std::set<std::string>& out) {
    const WaveStore* store = space.current();
    if (store == nullptr)
        return;
    // One that does not compile reads nothing: its names up to the mistake do not matter.
    (void)Expression::compile(text, [&](std::string_view name, std::string& error) -> const Signal* {
        const Signal* s = space.findName(name, error);
        if (s == nullptr || !WaveSpace::split(name).dataset.empty())
            return s;
        // As a pattern it may stand for more than the one signal: a path without a wildcard is exact.
        std::string pattern(name);
        if (pattern.find('/') == std::string::npos && pattern.find('\\') == std::string::npos)
            std::replace(pattern.begin(), pattern.end(), '.', '/');
        for (const std::string& p : space.expandPattern(pattern, false))
            if (space.findPath(p) == s)
                out.insert(p);
        return s;
    });
}

std::set<std::string> rowPaths(const DisplayModel& model) {
    std::set<std::string> out;
    walk(model.root(), [&](const DisplayItem& it) {
        if (it.kind == ItemKind::Signal)
            out.insert(it.path);
        else if (it.kind == ItemKind::VirtualBus || it.kind == ItemKind::Compare)
            for (const BusMember& m : it.members)
                out.insert(m.path);
    });
    return out;
}

std::set<std::string> shownSignalPaths(const DisplayModel& model, const WaveSpace& space) {
    std::set<std::string> out;
    const WaveStore* store = space.current();
    if (store == nullptr)
        return out;
    for (const std::string& path : rowPaths(model))
        if (WaveSpace::split(path).dataset.empty() && store->findSignal(path) != kNoSignal)
            out.insert(path);
    walk(model.root(), [&](const DisplayItem& it) {
        if (it.kind == ItemKind::Expression)
            addExpressionPaths(it.expr, space, out);
    });
    return out;
}

QStringList kernelNamesOfRows(const DisplayModel& model) {
    QStringList out;
    QSet<QString> seen;
    const auto add = [&](const QString& name) {
        if (!name.isEmpty() && !seen.contains(name)) {
            seen.insert(name);
            out << name;
        }
    };
    const auto addPath = [&](const std::string& path) {
        if (WaveSpace::split(path).dataset.empty())
            add(kernelSignalName(path));
    };
    walk(model.root(), [&](const DisplayItem& it) {
        if (it.kind == ItemKind::Signal) {
            addPath(it.path);
        } else if (it.kind == ItemKind::VirtualBus || it.kind == ItemKind::Compare) {
            for (const BusMember& m : it.members)
                addPath(m.path);
        } else if (it.kind == ItemKind::Expression) {
            // The words that can be names; the top level may stand in front or not, both are tried. Words
            // that name nothing do no harm.
            static const QRegularExpression literal(
                QStringLiteral("[bBoOxX]?\"[^\"]*\"|'[^']'|\\b[0-9]+#[0-9A-Fa-f_]+#?|/="));
            static const QRegularExpression word(QStringLiteral("(\\w+:)?[A-Za-z_/][\\w/.]*"));
            QString text = QString::fromStdString(it.expr);
            text.replace(literal, QStringLiteral(" "));
            for (auto m = word.globalMatch(text); m.hasNext();) {
                const QRegularExpressionMatch w = m.next();
                if (!w.captured(1).isEmpty())
                    continue;
                const QStringList parts = w.captured()
                                              .replace(QLatin1Char('.'), QLatin1Char('/'))
                                              .split(QLatin1Char('/'), Qt::SkipEmptyParts);
                if (parts.isEmpty())
                    continue;
                add(QLatin1Char('/') + parts.join(QLatin1Char('/')));
                if (parts.size() > 1)
                    add(QLatin1Char('/') + parts.mid(1).join(QLatin1Char('/')));
            }
        }
    });
    return out;
}

QStringList logCommands(const QString& command, const QStringList& names) {
    constexpr qsizetype kMaxLength = 8000;
    QStringList out;
    QString words;
    const auto finish = [&] {
        // The command layer knows the kernel's own command under another name; without the layer it is `log`.
        if (!words.isEmpty())
            out << QStringLiteral(
                       "if {[llength [info commands ::lvd::logNames]] > 0} {::lvd::logNames %1 {%2}} "
                       "else {%1 -- %2}")
                       .arg(command, words);
        words.clear();
    };
    for (const QString& n : names) {
        const QString w = tclWord(n);
        if (!words.isEmpty() && words.size() + w.size() > kMaxLength)
            finish();
        words += (words.isEmpty() ? QString() : QStringLiteral(" ")) + w;
    }
    finish();
    return out;
}

QString logAllCommand(const QString& command) {
    return QStringLiteral("if {[llength [info commands ::lvd::logNames]] > 0} {::lvd::logNames %1 /* 1} "
                          "else {%1 -r -- /*}")
        .arg(command);
}

void addLogActions(QMenu* menu, const QString& whyNot, bool someOn, bool someOff,
                   const std::function<void(bool)>& log) {
    const auto add = [&](const QString& text, const char* name, const QString& tip, bool on, bool useful,
                         const QString& already) {
        QAction* a = menu->addAction(text);
        a->setObjectName(QLatin1String(name));
        a->setEnabled(whyNot.isEmpty() && useful);
        a->setToolTip(!whyNot.isEmpty() ? whyNot : useful ? tip : already);
        QObject::connect(a, &QAction::triggered, menu, [log, on] { log(on); });
    };
    add(tr("Log"), "log", tr("Record the values in the waveform from now on"), true, someOff,
        tr("Recorded already"));
    add(tr("Stop logging"), "stopLogging", tr("Keep what is recorded and record no more"), false, someOn,
        tr("Not recorded"));
}

QStringList recordingAsIn(const WaveStore& store) {
    QStringList on, off;
    QSet<QString> seen;
    for (SignalId i = 0; i < store.signalCount(); ++i) {
        const bool recorded = store.recording(i);
        const QString name = kernelSignalName(store, i);
        if (seen.contains(name)) // the words of a memory
            continue;
        seen.insert(name);
        (recorded ? on : off) << name;
    }
    if (off.isEmpty())
        return on.isEmpty() ? QStringList() : QStringList{logAllCommand(QStringLiteral("log"))};
    if (on.size() <= off.size())
        return logCommands(QStringLiteral("log"), on);
    return QStringList{logAllCommand(QStringLiteral("log"))} + logCommands(QStringLiteral("nolog"), off);
}

} // namespace lvd::gui
