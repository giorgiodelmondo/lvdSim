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

QVector<NamePlace> namePlaces(const QString& name, const QString& processOrRegion) {
    QVector<NamePlace> out;
    QStringList spellings{name};
    if (name.toLower() != name)
        spellings << name.toLower();
    const bool process = !processOrRegion.endsWith(QLatin1Char('/'));
    QString place = process ? processOrRegion + QLatin1Char('/') : processOrRegion;
    for (;;) {
        NamePlace here;
        if (!process || !out.isEmpty())
            here.region = place;
        for (const QString& n : std::as_const(spellings)) {
            here.paths << place + n;
            if (n.contains(QLatin1Char('.'))) // a record signal has its elements one level below
                here.paths << place + QString(n).replace(QLatin1Char('.'), QLatin1Char('/'));
        }
        out << here;
        if (place.size() <= 1)
            return out;
        place = place.left(place.lastIndexOf(QLatin1Char('/'), place.size() - 2) + 1);
    }
}

} // namespace lvd::gui
