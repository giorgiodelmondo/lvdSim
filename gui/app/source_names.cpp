// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/source_names.hpp"

#include <algorithm>

namespace lvd::gui {

namespace {
bool isNameChar(QChar c) {
    return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('$');
}
} // namespace

QString sourceNameAt(const QString& line, int column) {
    const auto size = static_cast<int>(line.size());
    int at = std::clamp(column, 0, size);
    if (at == size || !isNameChar(line[at]))
        --at; // the position between two characters belongs to the name before it
    if (at < 0 || !isNameChar(line[at]))
        return {};
    // Inside a string or a comment?
    bool quoted = false;
    for (int i = 0; i < at; ++i) {
        if (line[i] == QLatin1Char('"'))
            quoted = !quoted;
        else if (!quoted && (line.mid(i, 2) == QLatin1String("--") || line.mid(i, 2) == QLatin1String("//")))
            return {};
    }
    if (quoted)
        return {};
    int from = at, to = at + 1;
    while (to < size && isNameChar(line[to]))
        ++to;
    while (from > 0 && (isNameChar(line[from - 1]) || line[from - 1] == QLatin1Char('.')))
        --from;
    if (from > 0 && line[from - 1] == QLatin1Char('\'')) // 'event, '1', 8'hA5
        return {};
    const QString name = line.mid(from, to - from);
    return name.front().isLetter() || name.front() == QLatin1Char('_') ? name : QString();
}

QStringList namePathCandidates(const QString& name, const QString& processOrRegion) {
    QStringList out;
    QStringList spellings{name};
    if (name.toLower() != name)
        spellings << name.toLower();
    QString place = processOrRegion;
    if (!place.endsWith(QLatin1Char('/')))
        place += QLatin1Char('/');
    for (;;) {
        for (const QString& n : std::as_const(spellings)) {
            out << place + n;
            if (n.contains(QLatin1Char('.'))) // a record signal has its elements one level below
                out << place + QString(n).replace(QLatin1Char('.'), QLatin1Char('/'));
        }
        if (place.size() <= 1)
            return out;
        place = place.left(place.lastIndexOf(QLatin1Char('/'), place.size() - 2) + 1);
    }
}

} // namespace lvd::gui
