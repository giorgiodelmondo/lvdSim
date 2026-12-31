// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/line_breakpoints.hpp"

#include <lvdwave/wave_commands.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <filesystem>
#include <system_error>

namespace lvd::gui {

QString absoluteSourcePath(const QString& file) {
    if (file.isEmpty())
        return {};
    return QDir::cleanPath(QFileInfo(file).absoluteFilePath());
}

bool sameSourceFile(const QString& a, const QString& b) {
    if (a.isEmpty() || b.isEmpty())
        return false;
#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    const QFileInfo fa(absoluteSourcePath(a));
    const QFileInfo fb(absoluteSourcePath(b));
    if (fa.filePath().compare(fb.filePath(), cs) == 0)
        return true;
    // The simulator knows the real folder, the user may have come through a link (/tmp and /var on macOS).
    // File systems of macOS give accented letters back in another form.
    const auto name = [](const QFileInfo& f) {
        return f.fileName().normalized(QString::NormalizationForm_C);
    };
    if (name(fa).compare(name(fb), Qt::CaseInsensitive) != 0)
        return false;
    std::error_code error;
    return std::filesystem::equivalent(fa.filesystemFilePath(), fb.filesystemFilePath(), error) && !error;
}

QString pathBelow(const QString& folder, const QString& file) {
    const auto elsewhere = [](const QString& p) {
        return p == QLatin1String("..") || p.startsWith(QLatin1String("../")) || QDir::isAbsolutePath(p);
    };
    const QString path = absoluteSourcePath(file);
    const QString rel = QDir(folder).relativeFilePath(path);
    if (!elsewhere(rel))
        return rel;
    // The file itself may be new, or a link that keeps its name: only its folder is followed.
    const QFileInfo fi(path);
    const QString realFolder = QDir(folder).canonicalPath();
    const QString realParent = QDir(fi.path()).canonicalPath();
    if (realFolder.isEmpty() || realParent.isEmpty())
        return rel;
    const QString real = QDir(realFolder).relativeFilePath(QDir(realParent).filePath(fi.fileName()));
    return elsewhere(real) ? rel : real;
}

QString LineBreakpoint::propertiesText() const {
    const auto tr = [](const char* t) { return QCoreApplication::translate("lvd::gui::LineBreakpoint", t); };
    QStringList l;
    if (!condition.isEmpty())
        l << tr("if %1").arg(condition);
    if (stopHits > 0)
        l << tr("from hit %1").arg(stopHits);
    if (!command.isEmpty())
        l << tr("runs %1").arg(command.simplified());
    return l.join(QStringLiteral(", "));
}

QString commandsOfTypedBreakpoint(const QString& typed) {
    QStringList words;
    for (const std::string& w : lvd::wave::parseTclList(typed.trimmed().toStdString()))
        words << QString::fromStdString(w);
    QString script;
    if (words.value(0) == QLatin1String("bp")) {
        QStringList plain;
        for (int i = 1; i < words.size(); ++i) {
            if (words[i] == QLatin1String("-cond") || words[i] == QLatin1String("-condition") ||
                words[i] == QLatin1String("-hits"))
                ++i;
            else
                plain << words[i];
        }
        script = plain.value(2);
    } else if (words.value(0) == QLatin1String("breakpoint") && words.value(1) == QLatin1String("add")) {
        if (const qsizetype at = words.indexOf(QLatin1String("-command")); at > 0)
            script = words.value(at + 1);
    }
    const QString braced = QLatin1Char('{') + script + QLatin1Char('}');
    if (script.trimmed().isEmpty() || !typed.contains(braced))
        return {};
    static const QRegularExpression shellOnly(QStringLiteral("[;$\\[\n]"));
    return QString(typed).remove(braced).contains(shellOnly) ? QString() : script;
}

int LineBreakpointList::indexOf(const QString& file, int line) const {
    for (int i = 0; i < size(); ++i)
        if (items_[i].line == line && sameSourceFile(items_[i].file, file))
            return i;
    return -1;
}

int LineBreakpointList::indexOfId(int id) const {
    for (int i = 0; i < size(); ++i)
        if (items_[i].ids.contains(id))
            return i;
    return -1;
}

int LineBreakpointList::add(const QString& file, int line, bool enabled) {
    const int existing = indexOf(file, line);
    if (existing >= 0)
        return existing;
    LineBreakpoint b;
    b.file = absoluteSourcePath(file);
    b.line = line;
    b.enabled = enabled;
    items_.push_back(b);
    return size() - 1;
}

bool LineBreakpointList::remove(const QString& file, int line) {
    const int i = indexOf(file, line);
    if (i < 0)
        return false;
    items_.remove(i);
    return true;
}

void LineBreakpointList::removeMadeByScript() {
    items_.removeIf([](const LineBreakpoint& b) { return b.fromScript; });
}

void LineBreakpointList::addMissing(const LineBreakpointList& other) {
    for (const LineBreakpoint& b : other.items_)
        if (indexOf(b.file, b.line) < 0)
            items_.push_back(b);
}

QVector<LineBreakpoint> LineBreakpointList::inFile(const QString& file) const {
    QVector<LineBreakpoint> out;
    for (const LineBreakpoint& b : items_)
        if (sameSourceFile(b.file, file))
            out.push_back(b);
    return out;
}

void LineBreakpointList::resetKernelState() {
    for (LineBreakpoint& b : items_) {
        b.state = LineBreakpoint::State::Planned;
        b.ids.clear();
        b.hits = 0;
        b.note.clear();
    }
}

void LineBreakpointList::mergeKernelList(const QVector<LineBreakpointInfo>& list,
                                         const std::function<QString(const QString&)>& resolve,
                                         bool fromScript, const QString& command) {
    const auto unknown = std::count_if(list.begin(), list.end(),
                                       [this](const LineBreakpointInfo& k) { return indexOfId(k.id) < 0; });
    QSet<int> listed;
    QVector<int> hits(size(), 0);
    for (const LineBreakpointInfo& k : list) {
        listed.insert(k.id);
        int i = indexOfId(k.id);
        if (i < 0) {
            // Added in the shell: join the breakpoint on that line, or a new entry.
            const QString file = resolve ? resolve(k.file) : absoluteSourcePath(k.file);
            i = indexOf(file, k.line);
            if (i < 0) {
                i = add(file, k.line);
                items_[i].fromScript = fromScript;
                hits.push_back(0);
            }
            LineBreakpoint& b = items_[i];
            if (b.ids.isEmpty()) { // otherwise the properties of the one that was there stay on view
                b.condition = k.condition;
                b.stopHits = k.stopHits;
                if (unknown == 1 && !command.isEmpty())
                    b.command = command;
            }
            b.ids.push_back(k.id);
            b.enabled = true;
            b.state = LineBreakpoint::State::Verified;
            b.note.clear();
        }
        hits[i] += k.hits;
    }
    for (int i = size() - 1; i >= 0; --i) {
        LineBreakpoint& b = items_[i];
        if (b.state != LineBreakpoint::State::Verified)
            continue;
        QVector<int> kept;
        for (int id : b.ids)
            if (listed.contains(id))
                kept.push_back(id);
        if (kept.isEmpty()) {
            items_.remove(i); // deleted in the shell
            continue;
        }
        b.ids = kept;
        b.hits = hits[i];
    }
}

QStringList LineBreakpointList::serialize() const {
    QStringList out;
    for (const LineBreakpoint& b : items_) {
        if (b.fromScript)
            continue;
        QString e = QStringLiteral("%1|%2|%3")
                        .arg(QString::number(b.enabled ? 1 : 0), QString::number(b.line), b.file);
        if (!b.plain()) {
            const QJsonObject o{{"condition", b.condition}, {"hits", b.stopHits}, {"command", b.command}};
            e += QLatin1Char('\n') + QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
        }
        out << e;
    }
    return out;
}

LineBreakpointList LineBreakpointList::deserialize(const QStringList& entries) {
    LineBreakpointList l;
    for (const QString& e : entries) {
        const qsizetype a = e.indexOf(QLatin1Char('|'));
        const qsizetype b = a < 0 ? -1 : e.indexOf(QLatin1Char('|'), a + 1);
        if (b < 0)
            continue;
        bool ok = false;
        const int line = e.mid(a + 1, b - a - 1).toInt(&ok);
        const QString file = e.mid(b + 1).section(QLatin1Char('\n'), 0, 0);
        if (!ok || line <= 0 || file.isEmpty())
            continue;
        LineBreakpoint& added = l[l.add(file, line, e.left(a) != QLatin1String("0"))];
        const QJsonObject o = QJsonDocument::fromJson(e.section(QLatin1Char('\n'), 1).toUtf8()).object();
        added.condition = o.value("condition").toString();
        added.stopHits = o.value("hits").toInt();
        added.command = o.value("command").toString();
    }
    return l;
}

} // namespace lvd::gui
