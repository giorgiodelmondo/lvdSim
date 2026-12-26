// SPDX-License-Identifier: GPL-3.0-or-later
#include "sim/parsers/object_replies.hpp"

#include <QJsonArray>

#include <cmath>
#include <string>

namespace lvd::gui {

namespace {

QString str(const QJsonObject& o, const char* key) {
    return o.value(QLatin1String(key)).toString();
}

std::optional<QString> optionalText(const QJsonValue& v) {
    return v.isString() ? std::optional<QString>(v.toString()) : std::nullopt;
}

std::optional<qint64> number(const QJsonObject& o, const char* key) {
    const QJsonValue v = o.value(QLatin1String(key));
    const double d = v.toDouble();
    if (!v.isDouble() || !std::isfinite(d) || d != std::floor(d) || std::fabs(d) > 9.007199254740992e15)
        return std::nullopt;
    return static_cast<qint64>(d);
}

/// The array member of a reply, or why there is none.
lvd::Result<QJsonArray> arrayOf(const QString& text, const char* key) {
    using R = lvd::Result<QJsonArray>;
    const auto r = parseReply(text);
    if (!r.ok())
        return R::failure(r.error());
    const QJsonValue v = r.value().value(QLatin1String(key));
    if (!v.isArray())
        return R::failure(std::string("reply has no \"") + key + "\" array");
    return v.toArray();
}

SimObject::Kind kindFrom(const QString& s) {
    using K = SimObject::Kind;
    for (const K k : {K::Signal, K::Generic, K::Constant, K::Parameter, K::Localparam, K::Variable})
        if (s == simObjectKindName(k))
            return k;
    return K::Other;
}

} // namespace

std::optional<QString> quietError(const QString& text) {
    const auto r = parseReply(text);
    if (!r.ok())
        return std::nullopt;
    return optionalText(r.value().value(QLatin1String("error")));
}

lvd::Result<ShellFeatures> parseShellFeatures(const QString& text) {
    const auto r = parseReply(text);
    if (!r.ok())
        return lvd::Result<ShellFeatures>::failure(r.error());
    ShellFeatures f;
    f.objects = r.value().value(QLatin1String("objects")).toInt() != 0;
    f.conditions = r.value().value(QLatin1String("when")).toInt() != 0;
    return f;
}

QString simObjectKindName(SimObject::Kind kind) {
    switch (kind) {
    case SimObject::Kind::Signal:
        return QStringLiteral("signal");
    case SimObject::Kind::Generic:
        return QStringLiteral("generic");
    case SimObject::Kind::Constant:
        return QStringLiteral("constant");
    case SimObject::Kind::Parameter:
        return QStringLiteral("parameter");
    case SimObject::Kind::Localparam:
        return QStringLiteral("localparam");
    case SimObject::Kind::Variable:
        return QStringLiteral("variable");
    case SimObject::Kind::Other:
        break;
    }
    return QStringLiteral("object");
}

lvd::Result<QVector<SimObject>> parseObjectsReply(const QString& text) {
    using R = lvd::Result<QVector<SimObject>>;
    const auto list = arrayOf(text, "objects");
    if (!list.ok())
        return R::failure(list.error());
    const QJsonObject reply = parseReply(text).value();
    const QString region = str(reply, "region"), block = str(reply, "block");
    QVector<SimObject> out;
    out.reserve(list.value().size());
    for (const QJsonValue& v : list.value()) {
        const QJsonObject o = v.toObject();
        SimObject s;
        s.name = str(o, "name");
        s.path = str(o, "path");
        if (s.path.isEmpty())
            return R::failure("object without \"path\"");
        for (const QString& start : {block, region}) // the block is inside the region
            if (!start.isEmpty() && s.path.startsWith(start)) {
                s.inside = s.path.mid(start.size());
                break;
            }
        s.kind = kindFrom(str(o, "kind"));
        s.mode = portModeFromString(str(o, "mode"));
        s.type = str(o, "type");
        s.width = static_cast<int>(number(o, "width").value_or(0));
        for (const QJsonValue& r : o.value(QLatin1String("ranges")).toArray())
            s.ranges << r.toString();
        s.process = str(o, "process");
        s.shared = o.value(QLatin1String("shared")).toBool();
        s.value = optionalText(o.value(QLatin1String("value")));
        out.push_back(std::move(s));
    }
    return out;
}

QString otherRegionOf(const QString& objectsReply) {
    const auto r = parseReply(objectsReply);
    return r.ok() ? str(r.value(), "child") : QString();
}

lvd::Result<QVector<std::optional<QString>>> parseValuesReply(const QString& text) {
    using R = lvd::Result<QVector<std::optional<QString>>>;
    const auto list = arrayOf(text, "values");
    if (!list.ok())
        return R::failure(list.error());
    QVector<std::optional<QString>> out;
    out.reserve(list.value().size());
    for (const QJsonValue& v : list.value())
        out.push_back(optionalText(v));
    return out;
}

lvd::Result<NamedValue> parseExamineReply(const QString& text) {
    using R = lvd::Result<NamedValue>;
    const auto list = arrayOf(text, "values");
    if (!list.ok())
        return R::failure(list.error());
    const QJsonObject o = list.value().at(0).toObject();
    if (list.value().isEmpty() || !o.value(QLatin1String("value")).isString())
        return R::failure("reply has no value");
    return NamedValue{str(o, "name"), str(o, "value")};
}

lvd::Result<QVector<WatchedValue>> parseNamedValues(const QString& text) {
    using R = lvd::Result<QVector<WatchedValue>>;
    const auto list = arrayOf(text, "named");
    if (!list.ok())
        return R::failure(list.error());
    QVector<WatchedValue> out;
    for (const QJsonValue& v : list.value()) {
        const QJsonObject entry = v.toObject();
        const QJsonObject value = entry.value(QLatin1String("value")).toObject();
        WatchedValue w;
        w.error = str(value, "error");
        w.value = optionalText(
            value.value(QLatin1String("values")).toArray().at(0).toObject().value(QLatin1String("value")));
        w.type = str(entry.value(QLatin1String("about"))
                         .toObject()
                         .value(QLatin1String("objects"))
                         .toArray()
                         .at(0)
                         .toObject(),
                     "type");
        out.push_back(std::move(w));
    }
    return out;
}

lvd::Result<QVector<ForceInfo>> parseForcesReply(const QString& text) {
    using R = lvd::Result<QVector<ForceInfo>>;
    const auto list = arrayOf(text, "forces");
    if (!list.ok())
        return R::failure(list.error());
    QVector<ForceInfo> out;
    for (const QJsonValue& v : list.value()) {
        const QJsonObject o = v.toObject();
        ForceInfo f;
        f.name = str(o, "name");
        if (f.name.isEmpty())
            return R::failure("force without \"name\"");
        f.value = optionalText(o.value(QLatin1String("value")));
        for (const QJsonValue& p : o.value(QLatin1String("pending")).toArray())
            f.pending.push_back({number(p.toObject(), "time").value_or(0), str(p.toObject(), "value")});
        f.repeatFs = number(o, "repeat");
        f.cancelFs = number(o, "cancel");
        out.push_back(std::move(f));
    }
    return out;
}

lvd::Result<QVector<WhenInfo>> parseWhenList(const QString& text) {
    using R = lvd::Result<QVector<WhenInfo>>;
    const auto r = parseReply(text);
    if (!r.ok())
        return R::failure(r.error());
    QVector<WhenInfo> out;
    for (const QJsonValue& v : r.value().value(QLatin1String("whens")).toArray()) {
        const QJsonObject o = v.toObject();
        const auto id = number(o, "id");
        if (!id || !o.value(QLatin1String("condition")).isString())
            return R::failure("condition without \"id\" or \"condition\"");
        out.push_back({static_cast<int>(*id), str(o, "label"), str(o, "condition"), str(o, "script"),
                       static_cast<int>(number(o, "hits").value_or(0))});
    }
    return out;
}

lvd::Result<WhenAdded> parseWhenAdded(const QString& text) {
    using R = lvd::Result<WhenAdded>;
    const auto r = parseReply(text);
    if (!r.ok())
        return R::failure(r.error());
    const auto id = number(r.value(), "id");
    if (!id)
        return R::failure("reply has no \"id\"");
    return WhenAdded{static_cast<int>(*id), r.value().value(QLatin1String("true")).toBool()};
}

} // namespace lvd::gui
