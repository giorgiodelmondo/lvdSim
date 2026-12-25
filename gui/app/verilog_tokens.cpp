// SPDX-License-Identifier: GPL-3.0-or-later
#include "app/verilog_tokens.hpp"

#include <QSet>

namespace lvd::gui {

namespace {

QSet<QString> wordSet(const char* words) {
    const QStringList l = QString::fromLatin1(words).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    return QSet<QString>(l.begin(), l.end());
}

const QSet<QString>& keywords() {
    static const QSet<QString> k = wordSet(
        "accept_on alias always always_comb always_ff always_latch and assert assign assume automatic before "
        "begin bind bins binsof break buf bufif0 bufif1 case casex casez cell checker class clocking cmos "
        "config const constraint context continue cover covergroup coverpoint cross deassign default "
        "defparam design disable dist do edge else end endcase endchecker endclass endclocking endconfig "
        "endfunction endgenerate endgroup endinterface endmodule endpackage endprimitive endprogram "
        "endproperty endsequence endspecify endtable endtask enum eventually expect export extends extern "
        "final first_match for force foreach forever fork forkjoin function generate genvar global highz0 "
        "highz1 if iff ifnone ignore_bins illegal_bins implements implies import incdir include initial "
        "inout input inside instance interconnect interface intersect join join_any join_none large let "
        "liblist library local localparam macromodule matches medium modport module nand negedge nettype new "
        "nexttime nmos nor noshowcancelled not notif0 notif1 null or output package packed parameter pmos "
        "posedge primitive priority program property protected pull0 pull1 pulldown pullup "
        "pulsestyle_ondetect pulsestyle_onevent pure rand randc randcase randsequence rcmos ref reject_on "
        "release repeat restrict return rnmos rpmos rtran rtranif0 rtranif1 s_always s_eventually "
        "s_nexttime s_until s_until_with scalared sequence showcancelled small soft solve specify specparam "
        "static strong strong0 strong1 struct super supply0 supply1 sync_accept_on sync_reject_on table "
        "tagged task this throughout timeprecision timeunit tran tranif0 tranif1 type typedef union unique "
        "unique0 until until_with untyped use var vectored virtual wait wait_order weak weak0 weak1 while "
        "wildcard with within xnor xor");
    return k;
}

const QSet<QString>& types() {
    static const QSet<QString> t = wordSet(
        "bit byte chandle event int integer logic longint real realtime reg shortint shortreal signed "
        "string time tri tri0 tri1 triand trior trireg unsigned uwire void wand wire wor");
    return t;
}

bool isWordStart(QChar c) {
    return c.isLetter() || c == QLatin1Char('_');
}
bool isWordChar(QChar c) {
    return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('$');
}
bool isDigitChar(QChar c) {
    return c.isDigit() || c == QLatin1Char('_');
}

/// The end of the based part of a number that starts with the apostrophe at `i` ('hFF, 'sb01, '0), or `i`.
int basedEnd(const QString& line, int i) {
    const int n = static_cast<int>(line.size());
    int j = i + 1;
    if (j < n && (line[j] == QLatin1Char('s') || line[j] == QLatin1Char('S')))
        ++j;
    if (j < n && QStringLiteral("bodhBODH").contains(line[j])) {
        ++j;
        while (j < n && line[j] == QLatin1Char(' '))
            ++j;
        const int digits = j;
        while (j < n &&
               (line[j].isLetterOrNumber() || line[j] == QLatin1Char('_') || line[j] == QLatin1Char('?')))
            ++j;
        return j > digits ? j : i;
    }
    // '0 '1 'x 'z: every bit
    if (i + 1 < n && QStringLiteral("01xzXZ").contains(line[i + 1]) &&
        (i + 2 >= n || !isWordChar(line[i + 2])))
        return i + 2;
    return i;
}

} // namespace

std::vector<VhdlSpan> tokenizeVerilogLine(const QString& line, bool& inBlock) {
    std::vector<VhdlSpan> spans;
    const int n = static_cast<int>(line.size());
    int i = 0;
    auto add = [&](int start, int end, VhdlToken kind) { spans.push_back({start, end - start, kind}); };
    const QLatin1String close("*/");

    if (inBlock) {
        const int end = static_cast<int>(line.indexOf(close));
        if (end < 0) {
            add(0, n, VhdlToken::Comment);
            return spans;
        }
        add(0, end + 2, VhdlToken::Comment);
        inBlock = false;
        i = end + 2;
    }
    while (i < n) {
        const QChar c = line[i];
        const QChar next = i + 1 < n ? line[i + 1] : QChar();
        int j = i + 1;
        if (c == QLatin1Char('/') && next == QLatin1Char('/')) {
            add(i, n, VhdlToken::Comment);
            return spans;
        }
        if (c == QLatin1Char('/') && next == QLatin1Char('*')) {
            const int end = static_cast<int>(line.indexOf(close, i + 2));
            if (end < 0) {
                add(i, n, VhdlToken::Comment);
                inBlock = true;
                return spans;
            }
            j = end + 2;
            add(i, j, VhdlToken::Comment);
        } else if (c == QLatin1Char('"')) {
            while (j < n && line[j] != QLatin1Char('"'))
                j += line[j] == QLatin1Char('\\') ? 2 : 1;
            j = qMin(j + 1, n);
            add(i, j, VhdlToken::String);
        } else if (c == QLatin1Char('\\')) { // escaped identifier: up to the next white space
            while (j < n && !line[j].isSpace())
                ++j;
        } else if (c == QLatin1Char('`') || c == QLatin1Char('$')) {
            while (j < n && isWordChar(line[j]))
                ++j;
            if (j > i + 1)
                add(i, j, VhdlToken::Attribute);
        } else if (c == QLatin1Char('\'')) {
            const int end = basedEnd(line, i);
            if (end > i) {
                add(i, end, VhdlToken::Number);
                j = end;
            }
        } else if (c.isDigit()) {
            while (j < n && isDigitChar(line[j]))
                ++j;
            if (j < n && line[j] == QLatin1Char('\'')) { // 8'hFF; a cast 8'(x) leaves the size alone
                j = basedEnd(line, j);
            } else {
                if (j + 1 < n && line[j] == QLatin1Char('.') && line[j + 1].isDigit())
                    for (++j; j < n && isDigitChar(line[j]);)
                        ++j;
                if (j < n && line[j].toLower() == QLatin1Char('e')) {
                    int k = j + 1;
                    if (k < n && (line[k] == QLatin1Char('+') || line[k] == QLatin1Char('-')))
                        ++k;
                    if (k < n && line[k].isDigit())
                        for (j = k; j < n && isDigitChar(line[j]);)
                            ++j;
                }
                while (j < n && line[j].isLetter()) // a time unit: 10ns
                    ++j;
            }
            add(i, j, VhdlToken::Number);
        } else if (isWordStart(c)) {
            while (j < n && isWordChar(line[j]))
                ++j;
            const QString word = line.mid(i, j - i);
            if (keywords().contains(word))
                add(i, j, VhdlToken::Keyword);
            else if (types().contains(word))
                add(i, j, VhdlToken::Type);
        }
        i = j;
    }
    return spans;
}

} // namespace lvd::gui
