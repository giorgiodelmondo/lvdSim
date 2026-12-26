// SPDX-License-Identifier: GPL-3.0-or-later
#include "sim/value_text.hpp"

#include <QCoreApplication>
#include <QHash>
#include <QRegularExpression>

namespace lvd::gui {

using lvd::wave::Radix;

namespace {

QString bitsInRadix(const QString& bits, Radix radix) {
    if (radix == Radix::Binary)
        return bits;
    return QString::fromStdString(lvd::wave::formatBits(bits.toUpper().toStdString(), radix));
}

QString integerInRadix(const QString& text, Radix radix) {
    bool ok = false;
    const qint64 n = text.toLongLong(&ok);
    if (!ok || n < 0) // a negative number has no width to complement it in
        return text;
    switch (radix) {
    case Radix::Binary:
        return QStringLiteral("0b") + QString::number(n, 2);
    case Radix::Octal:
        return QStringLiteral("0o") + QString::number(n, 8);
    case Radix::Hex:
        return QStringLiteral("0x") + QString::number(n, 16).toUpper();
    default:
        return text;
    }
}

/// VHDL type names are in upper case or extended identifiers, Verilog ones are keywords.
bool isVhdlType(const QString& type) {
    return !type.isEmpty() && !type.front().isLower() && type.front() != QLatin1Char('[');
}

/// A Verilog vector prints as bits without quotes. The variables of the integer types do too, their
/// parameters print as a decimal number.
bool isVerilogBits(const QString& value, const QString& type) {
    static const QRegularExpression bits(QStringLiteral("^[01xzXZ]+$"));
    if (!bits.match(value).hasMatch())
        return false;
    static const QHash<QString, int> widths = {{"integer", 32}, {"int", 32},      {"shortint", 16},
                                               {"longint", 64}, {"byte", 8},      {"time", 64},
                                               {"real", 0},     {"shortreal", 0}, {"realtime", 0}};
    const auto w = widths.constFind(type.section(QLatin1Char(' '), 0, 0));
    if (w != widths.constEnd())
        return value.size() == *w;
    return !type.isEmpty() || value.size() > 1;
}

} // namespace

QString valueInRadix(const QString& value, const QString& type, Radix radix) {
    if (radix == Radix::Default || value.isEmpty() || type == QLatin1String("STRING"))
        return value;
    static const QRegularExpression integer(QStringLiteral("^-?[0-9]+$"));
    if (!isVhdlType(type) && isVerilogBits(value, type))
        return bitsInRadix(value, radix);
    if (integer.match(value).hasMatch())
        return integerInRadix(value, radix);
    // Every bit string literal, alone or inside an aggregate. An unfinished one (a value cut at the limit)
    // stays.
    static const QRegularExpression literal(QStringLiteral("\"([01UXZWLHuxzwlh-]+)\""));
    QString out;
    qsizetype done = 0;
    for (auto it = literal.globalMatch(value); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        out += value.mid(done, m.capturedStart() - done);
        out += radix == Radix::Binary ? m.captured(0) : bitsInRadix(m.captured(1), radix);
        done = m.capturedEnd();
    }
    return out + value.mid(done);
}

QString valueWithReadings(const QString& value) {
    static const QRegularExpression bits(QStringLiteral("^\"?([01LH]{2,64})\"?$"));
    static const QRegularExpression decimal(QStringLiteral("^[1-9][0-9]*$"));
    const QRegularExpressionMatch m = bits.match(value);
    if (!m.hasMatch() || (!value.startsWith(QLatin1Char('"')) && m.captured(1).size() < 2))
        return value;
    if (decimal.match(value).hasMatch())
        return value; // 10 may be the number ten
    return QCoreApplication::translate("lvd::gui::ValueText", "%1 (hex %2, unsigned %3)")
        .arg(value, bitsInRadix(m.captured(1), Radix::Hex), bitsInRadix(m.captured(1), Radix::Unsigned));
}

QString valueRadixText(Radix radix) {
    const char* text = "As printed";
    switch (radix) {
    case Radix::Binary:
        text = "Binary";
        break;
    case Radix::Octal:
        text = "Octal";
        break;
    case Radix::Hex:
        text = "Hexadecimal";
        break;
    case Radix::Unsigned:
        text = "Unsigned";
        break;
    case Radix::Signed:
        text = "Decimal";
        break;
    case Radix::Ascii:
    case Radix::Default:
        break;
    }
    return QCoreApplication::translate("lvd::gui::ValueText", text);
}

} // namespace lvd::gui
