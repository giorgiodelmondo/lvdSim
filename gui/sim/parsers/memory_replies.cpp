// SPDX-License-Identifier: GPL-3.0-or-later
#include "sim/parsers/memory_replies.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <cstdlib>
#include <limits>

namespace lvd::gui {

namespace {

constexpr std::int64_t kMaxRows = 64; ///< memories made of one array of memories

struct Range {
    std::int64_t left = 0;
    std::int64_t right = 0;
    std::int64_t length() const noexcept { return std::abs(left - right) + 1; }
};

/// "7 downto 0", "0 to 3", Verilog "7:0".
std::optional<Range> parseRange(const QString& text) {
    static const QRegularExpression form(QStringLiteral("^\\s*(-?\\d+)\\s*(?:to|downto|:)\\s*(-?\\d+)\\s*$"));
    const QRegularExpressionMatch m = form.match(text);
    if (!m.hasMatch())
        return std::nullopt;
    bool okLeft = false, okRight = false;
    const Range r{m.captured(1).toLongLong(&okLeft), m.captured(2).toLongLong(&okRight)};
    constexpr std::int64_t limit = std::numeric_limits<std::int32_t>::max();
    if (!okLeft || !okRight || std::abs(r.left) > limit || std::abs(r.right) > limit)
        return std::nullopt;
    return r;
}

bool isVerilogRange(const QString& range) {
    return range.contains(QLatin1Char(':'));
}

/// The number of dimensions that are indexes of words in a Verilog array, 0 when there are none. The type
/// lists the ranges as in a declaration, first those of the word: "logic [7:0] [0:15]"; `ranges` has them
/// from the outside in: 0:15, 7:0.
int verilogWordDimensions(const QString& type, const QStringList& ranges) {
    static const QRegularExpression bracket(QStringLiteral("\\[([^\\]]*)\\]"));
    static const QStringList oneBit = {QStringLiteral("logic"), QStringLiteral("reg"), QStringLiteral("bit"),
                                       QStringLiteral("wire")};
    static const QStringList integers = {QStringLiteral("int"),      QStringLiteral("integer"),
                                         QStringLiteral("shortint"), QStringLiteral("longint"),
                                         QStringLiteral("byte"),     QStringLiteral("time"),
                                         QStringLiteral("enum")};
    QStringList declared;
    for (auto it = bracket.globalMatch(type); it.hasNext();)
        declared << it.next().captured(1);
    const int n = static_cast<int>(ranges.size());
    if (declared.size() != n)
        return 0;
    const QString base = type.section(QLatin1Char(' '), 0, 0);
    if (integers.contains(base))
        return n;
    if (!oneBit.contains(base) && !type.startsWith(QLatin1String("struct")))
        return 0; // real, string, ...
    for (int words = n - 1; words > 0; --words)
        if (declared.mid(n - words) + declared.mid(0, n - words) == ranges)
            return words;
    return 0;
}

} // namespace

bool mayBeMemory(const SimObject& object) {
    if (object.ranges.isEmpty() ||
        (object.kind != SimObject::Kind::Signal && object.kind != SimObject::Kind::Variable))
        return false;
    if (isVerilogRange(object.ranges.first()))
        return verilogWordDimensions(object.type, object.ranges) > 0;
    static const QStringList vectors = {QStringLiteral("STD_LOGIC_VECTOR"),
                                        QStringLiteral("STD_ULOGIC_VECTOR"),
                                        QStringLiteral("UNSIGNED"),
                                        QStringLiteral("SIGNED"),
                                        QStringLiteral("UNRESOLVED_UNSIGNED"),
                                        QStringLiteral("UNRESOLVED_SIGNED"),
                                        QStringLiteral("BIT_VECTOR"),
                                        QStringLiteral("STRING"),
                                        QStringLiteral("REAL_VECTOR"),
                                        QStringLiteral("BOOLEAN_VECTOR"),
                                        QStringLiteral("UFIXED"),
                                        QStringLiteral("SFIXED")};
    return object.ranges.size() > 1 || !vectors.contains(object.type);
}

lvd::Result<QVector<LiveMemory>> parseMemoryList(const QString& json, const QStringList& tops) {
    using R = lvd::Result<QVector<LiveMemory>>;
    if (const auto error = quietError(json))
        return R::failure(error->toStdString());
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject() || !doc.object().value("memories").isArray())
        return R::failure("no list of memories");
    QVector<LiveMemory> out;
    for (const QJsonValue& v : doc.object().value("memories").toArray()) {
        const QJsonObject entry = v.toObject();
        const QJsonObject o = entry.value("object").toObject();
        const QString path = o.value("path").toString();
        QStringList ranges;
        std::vector<Range> dims;
        bool known = !path.isEmpty();
        for (const QJsonValue& r : o.value("ranges").toArray()) {
            ranges << r.toString();
            const auto parsed = parseRange(r.toString());
            known = known && parsed;
            dims.push_back(parsed.value_or(Range{}));
        }
        if (!known || dims.empty())
            continue;
        const bool verilog = isVerilogRange(ranges.first());
        const bool integers = !verilog && entry.value("integer").toBool();
        std::size_t words =
            verilog ? static_cast<std::size_t>(verilogWordDimensions(o.value("type").toString(), ranges))
                    : static_cast<std::size_t>(std::max(0, entry.value("depth").toInt()));
        if (words == 0 || words > dims.size())
            continue;
        // The rows of the outer arrays, unless there are too many.
        std::int64_t rows = 1;
        for (std::size_t d = 0; d + 1 < words && rows <= kMaxRows; ++d)
            rows *= dims[d].length();
        if (rows > kMaxRows) {
            if (integers)
                continue;
            rows = 1;
            words = 1;
        }
        std::int64_t cells = 1;
        for (std::size_t d = 0; d < words; ++d)
            cells *= dims[d].length();
        const std::int64_t bits =
            integers ? 32 : static_cast<std::int64_t>(o.value("width").toDouble()) / cells;
        if (bits < 1 || (bits == 1 && !integers))
            continue;
        for (std::int64_t row = 0; row < rows; ++row) {
            LiveMemory m;
            std::int64_t rest = row, size = rows;
            for (std::size_t d = 0; d + 1 < words; ++d) {
                size /= dims[d].length();
                const std::int64_t at = rest / size;
                rest %= size;
                m.shellPath += QStringLiteral("(%1)").arg(dims[d].left <= dims[d].right ? dims[d].left + at
                                                                                        : dims[d].left - at);
            }
            m.path = path.mid(path.startsWith(QLatin1Char('/')) ? 1 : 0) + m.shellPath;
            m.path.replace(QLatin1Char('/'), QLatin1Char('.'));
            const QString first = m.path.section(QLatin1Char('.'), 0, 0);
            const bool named = m.path.contains(QLatin1Char('.')) &&
                               tops.mid(1).contains(first, Qt::CaseInsensitive); // a package, another top
            if (!tops.isEmpty() && !named)
                m.path = tops.first() + QLatin1Char('.') + m.path;
            m.shellPath = path + m.shellPath;
            m.left = dims[words - 1].left;
            m.right = dims[words - 1].right;
            m.width = static_cast<std::uint32_t>(bits);
            out.push_back(m);
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const LiveMemory& a, const LiveMemory& b) { return a.path < b.path; });
    return out;
}

lvd::Result<std::vector<std::string>> parseMemoryWords(const QString& json, std::uint32_t width) {
    using R = lvd::Result<std::vector<std::string>>;
    if (const auto error = quietError(json))
        return R::failure(error->toStdString());
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isObject() || !doc.object().value("words").isArray())
        return R::failure("no words of a memory");
    const QJsonArray words = doc.object().value("words").toArray();
    std::vector<std::string> out;
    out.reserve(static_cast<std::size_t>(words.size()));
    for (const QJsonValue& v : words) {
        std::string text = v.toString().toUpper().toStdString();
        if (text.size() == width && text.find_first_not_of("01UXZWLH-") == std::string::npos) {
            out.push_back(std::move(text));
            continue;
        }
        bool ok = false;
        const qint64 n = v.toString().toLongLong(&ok);
        text.clear();
        if (ok && width <= 64)
            for (std::uint32_t b = width; b-- > 0;)
                text += ((static_cast<quint64>(n) >> b) & 1u) != 0 ? '1' : '0';
        out.push_back(std::move(text));
    }
    return out;
}

} // namespace lvd::gui
