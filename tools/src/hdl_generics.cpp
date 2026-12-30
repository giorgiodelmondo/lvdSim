// SPDX-License-Identifier: GPL-3.0-or-later
#include "hdl_generics.hpp"

#include "text_util.hpp"
#include "translate.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <regex>

namespace lvd::tools::scan {

using text::lower;
using text::trim;

namespace {

bool wordChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

/// The text with comments replaced by spaces (line ends stay) and a mask that is true inside string and
/// character literals, so that separators in them are not taken for the list's own.
struct Clean {
    std::string text;
    std::vector<bool> literal;
    bool verilog = false;
};

Clean clean(std::string_view s, bool verilog) {
    Clean c;
    c.verilog = verilog;
    c.text.assign(s);
    c.literal.assign(s.size(), false);
    const auto blank = [&](std::size_t i) {
        if (c.text[i] != '\n')
            c.text[i] = ' ';
    };
    std::size_t i = 0;
    while (i < s.size()) {
        const bool pair = i + 1 < s.size();
        if (pair && (verilog ? s[i] == '/' && s[i + 1] == '/' : s[i] == '-' && s[i + 1] == '-')) {
            for (; i < s.size() && s[i] != '\n'; ++i)
                blank(i);
        } else if (pair && s[i] == '/' && s[i + 1] == '*') {
            const std::size_t e = s.find("*/", i + 2);
            const std::size_t end = e == std::string_view::npos ? s.size() : e + 2;
            for (; i < end; ++i)
                blank(i);
        } else if (s[i] == '"') {
            c.literal[i++] = true;
            while (i < s.size() && s[i] != '"' && s[i] != '\n') {
                if (verilog && s[i] == '\\' && i + 1 < s.size())
                    c.literal[i++] = true;
                c.literal[i++] = true;
            }
            if (i < s.size() && s[i] == '"')
                c.literal[i++] = true;
        } else if (!verilog && s[i] == '\'' && i + 2 < s.size() && s[i + 2] == '\'' &&
                   (i == 0 || !wordChar(s[i - 1]))) {
            c.literal[i] = c.literal[i + 1] = c.literal[i + 2] = true;
            i += 3;
        } else {
            ++i;
        }
    }
    return c;
}

/// One line of text: white space runs become one space.
std::string oneLine(std::string_view s) {
    std::string out;
    for (const char c : trim(s)) {
        const bool space = std::isspace(static_cast<unsigned char>(c)) != 0;
        if (!space)
            out += c;
        else if (!out.empty() && out.back() != ' ')
            out += ' ';
    }
    return out;
}

class Cursor {
public:
    explicit Cursor(const Clean& c)
        : c_(c) {}
    std::size_t pos = 0;

    bool atEnd() const { return pos >= c_.text.size(); }
    /// The next word (lower case) or single character; empty at the end.
    std::string next() {
        while (!atEnd() && std::isspace(static_cast<unsigned char>(c_.text[pos])) != 0)
            ++pos;
        if (atEnd())
            return {};
        start = pos;
        if (c_.literal[pos]) {
            while (!atEnd() && c_.literal[pos])
                ++pos;
            return "\"";
        }
        if (c_.text[pos] == '\\') { // extended or escaped identifier
            ++pos;
            while (!atEnd() && c_.text[pos] != '\\' && c_.text[pos] != '\n' &&
                   (!c_.verilog || std::isspace(static_cast<unsigned char>(c_.text[pos])) == 0))
                ++pos;
            if (!atEnd() && c_.text[pos] == '\\')
                ++pos;
            return c_.text.substr(start, pos - start);
        }
        if (!wordChar(c_.text[pos]))
            return std::string(1, c_.text[pos++]);
        while (!atEnd() && (wordChar(c_.text[pos]) || c_.text[pos] == '$'))
            ++pos;
        return lower(c_.text.substr(start, pos - start));
    }
    std::string peek() {
        const std::size_t p = pos, s = start;
        std::string w = next();
        pos = p;
        start = s;
        return w;
    }
    std::size_t start = 0; ///< where the last word began

private:
    const Clean& c_;
};

/// Whether a word of the source is the name asked for. Extended and escaped identifiers keep their capitals;
/// the unit scanner gives them without the backslashes, so both forms are taken.
bool isUnit(std::string_view word, std::string_view unit) {
    if (word.empty() || word.front() != '\\')
        return word == lower(unit);
    const auto plain = [](std::string_view s) {
        if (!s.empty() && s.front() == '\\')
            s.remove_prefix(1);
        if (!s.empty() && s.back() == '\\')
            s.remove_suffix(1);
        return s;
    };
    return plain(word) == plain(unit);
}

/// The pieces of [from, to) between separators outside of brackets and literals.
std::vector<std::pair<std::size_t, std::size_t>> split(const Clean& c, std::size_t from, std::size_t to,
                                                       char sep) {
    std::vector<std::pair<std::size_t, std::size_t>> out;
    int depth = 0;
    std::size_t begin = from;
    for (std::size_t i = from; i < to; ++i) {
        if (c.literal[i])
            continue;
        const char ch = c.text[i];
        if (ch == '(' || ch == '[' || ch == '{')
            ++depth;
        else if (ch == ')' || ch == ']' || ch == '}')
            --depth;
        else if (ch == sep && depth == 0) {
            out.emplace_back(begin, i);
            begin = i + 1;
        }
    }
    out.emplace_back(begin, to);
    return out;
}

/// The position after the bracket that closes the one at `open`; the end of the text if none does.
std::size_t closing(const Clean& c, std::size_t open) {
    int depth = 0;
    for (std::size_t i = open; i < c.text.size(); ++i) {
        if (c.literal[i])
            continue;
        if (c.text[i] == '(')
            ++depth;
        else if (c.text[i] == ')' && --depth == 0)
            return i + 1;
    }
    return c.text.size();
}

/// The first occurrence of a word or symbol outside literals and brackets in [from, to).
std::size_t findOutside(const Clean& c, std::size_t from, std::size_t to, std::string_view what) {
    int depth = 0;
    for (std::size_t i = from; i < to; ++i) {
        if (c.literal[i])
            continue;
        const char ch = c.text[i];
        if (depth == 0 && std::string_view(c.text).substr(i, what.size()) == what)
            return i;
        if (ch == '(' || ch == '[' || ch == '{')
            ++depth;
        else if (ch == ')' || ch == ']' || ch == '}')
            --depth;
    }
    return to;
}

int lineAt(const Clean& c, std::size_t pos) {
    return 1 + static_cast<int>(
                   std::count(c.text.begin(), c.text.begin() + static_cast<std::ptrdiff_t>(pos), '\n'));
}

std::string slice(const Clean& c, std::size_t from, std::size_t to) {
    return c.text.substr(from, to > from ? to - from : 0);
}

} // namespace

ValueKind vhdlValueKind(std::string_view type) {
    std::string t = lower(trim(type));
    const std::size_t cut = t.find_first_of(" (\t\n");
    std::string base = t.substr(0, cut);
    base = base.substr(base.rfind('.') == std::string::npos ? 0 : base.rfind('.') + 1);
    const auto is = [&base](std::initializer_list<std::string_view> names) {
        return std::find(names.begin(), names.end(), std::string_view(base)) != names.end();
    };
    if (is({"integer", "natural", "positive"}))
        return ValueKind::Integer;
    if (is({"real"}))
        return ValueKind::Real;
    if (is({"time", "delay_length"}))
        return ValueKind::Time;
    if (is({"string"}))
        return ValueKind::String;
    if (is({"boolean"}))
        return ValueKind::Boolean;
    if (is({"character", "bit", "std_logic", "std_ulogic", "x01", "x01z", "ux01", "ux01z"}))
        return ValueKind::Character;
    if (is({"bit_vector", "std_logic_vector", "std_ulogic_vector", "unsigned", "signed", "u_unsigned",
            "u_signed", "unresolved_unsigned", "unresolved_signed"}))
        return ValueKind::Vector;
    return ValueKind::Other;
}

std::vector<GenericDecl> vhdlGenerics(std::string_view source, std::string_view unit) {
    const Clean c = clean(source, false);
    std::vector<GenericDecl> out;
    Cursor at(c);
    std::string before = ";";
    while (!at.atEnd()) {
        const std::string w = at.next();
        const bool declaration =
            w == "entity" && before != "end" && before != ":" && before != "use" && isUnit(at.peek(), unit);
        before = w;
        if (!declaration)
            continue;
        at.next(); // the name
        if (at.next() != "is" || at.next() != "generic" || at.next() != "(")
            return out;
        const std::size_t open = at.start;
        const std::size_t end = closing(c, open);
        for (const auto& [from, to] : split(c, open + 1, end > open + 1 ? end - 1 : end, ';')) {
            const std::size_t colon = findOutside(c, from, to, ":");
            Cursor first(c);
            first.pos = from;
            const std::string head = first.next();
            if (colon == to || head == "type" || head == "package" || head == "function" ||
                head == "procedure" || head == "pure" || head == "impure")
                continue;
            const std::size_t assign = findOutside(c, colon + 1, to, ":=");
            std::string type = oneLine(slice(c, colon + 1, assign));
            if (lower(type).rfind("in ", 0) == 0)
                type.erase(0, 3);
            const std::string value = assign == to ? std::string() : oneLine(slice(c, assign + 2, to));
            for (const auto& [nf, nt] : split(c, from, colon, ',')) {
                std::string name = oneLine(slice(c, nf, nt));
                if (lower(name).rfind("constant ", 0) == 0)
                    name = trim(std::string_view(name).substr(9));
                if (name.empty())
                    continue;
                GenericDecl g;
                g.name = name;
                g.type = type;
                g.defaultValue = value;
                g.kind = vhdlValueKind(type);
                std::size_t p = nf;
                while (p < nt && std::isspace(static_cast<unsigned char>(c.text[p])) != 0)
                    ++p;
                g.line = lineAt(c, p);
                out.push_back(std::move(g));
            }
        }
        return out;
    }
    return out;
}

namespace {

/// "signed [3:0] W = 4" -> type, name, default. `last` is the type of the parameter before, which a
/// parameter without one of its own takes over.
void addParameter(const Clean& c, std::size_t from, std::size_t to, std::string& last,
                  std::vector<GenericDecl>& out) {
    const std::size_t assign = findOutside(c, from, to, "=");
    std::string left = slice(c, from, assign);
    std::size_t end = left.size();
    // Unpacked dimensions after the name are not looked at.
    while (end > 0 && !wordChar(left[end - 1]))
        --end;
    std::size_t begin = end;
    while (begin > 0 && (wordChar(left[begin - 1]) || left[begin - 1] == '$'))
        --begin;
    if (begin == end)
        return;
    GenericDecl g;
    g.name = left.substr(begin, end - begin);
    g.type = oneLine(left.substr(0, begin));
    if (g.type.empty())
        g.type = last;
    last = g.type;
    g.defaultValue = assign == to ? std::string() : oneLine(slice(c, assign + 1, to));
    const std::string t = lower(g.type);
    const std::string& v = g.defaultValue;
    static const std::regex integer(R"(\s*-?\s*[0-9][0-9_]*\s*)"),
        real(R"(\s*-?[0-9_]+\.[0-9_]+([eE][-+]?[0-9]+)?\s*)");
    if (t == "string" || (t.empty() && !v.empty() && v.front() == '"'))
        g.kind = ValueKind::String;
    else if (t.find("real") != std::string::npos || (t.empty() && std::regex_match(v, real)))
        g.kind = ValueKind::Real;
    else if (t.find("int") != std::string::npos || (t.empty() && std::regex_match(v, integer)))
        g.kind = ValueKind::Integer;
    g.line = lineAt(c, from + begin);
    out.push_back(std::move(g));
}

} // namespace

std::vector<GenericDecl> verilogParameters(std::string_view source, std::string_view unit) {
    const Clean c = clean(source, true);
    std::vector<GenericDecl> out;
    Cursor at(c);
    std::string w;
    while (!at.atEnd()) {
        w = at.next();
        if (w != "module" && w != "macromodule" && w != "program" && w != "interface")
            continue;
        std::string name = at.next();
        if (name == "automatic" || name == "static")
            name = at.next();
        if (isUnit(name, unit))
            break;
        w.clear();
    }
    if (at.atEnd())
        return out;
    std::string t = at.next();
    while (t == "import") { // import pkg::*;
        while (!at.atEnd() && t != ";")
            t = at.next();
        t = at.next();
    }
    std::string last;
    if (t == "#" && at.next() == "(") {
        const std::size_t open = at.start;
        const std::size_t end = closing(c, open);
        bool local = false;
        for (auto [from, to] : split(c, open + 1, end > open + 1 ? end - 1 : end, ',')) {
            Cursor word(c);
            word.pos = from;
            const std::string head = word.next();
            if (word.start >= to)
                continue;
            if (head == "parameter" || head == "localparam") {
                local = head == "localparam";
                last.clear();
                from = word.pos;
            }
            if (!local)
                addParameter(c, from, to, last, out);
        }
        return out;
    }
    // Without a parameter list in the header: the parameter statements of the body.
    while (!at.atEnd()) {
        w = at.next();
        if (w == "endmodule" || w == "endprogram" || w == "endinterface")
            break;
        if (w != "parameter")
            continue;
        const std::size_t from = at.pos;
        const std::size_t end = findOutside(c, from, c.text.size(), ";");
        last.clear();
        for (const auto& [f, e] : split(c, from, end, ','))
            addParameter(c, f, e, last, out);
        at.pos = end;
    }
    return out;
}

// ---------------------------------------------------------------------------------------------

namespace {

bool quoted(std::string_view s, char q) {
    return s.size() >= 2 && s.front() == q && s.back() == q;
}

std::string unquote(std::string_view s) {
    std::string out;
    for (std::size_t i = 1; i + 1 < s.size(); ++i) {
        out += s[i];
        if (s[i] == '"' && i + 2 < s.size() && s[i + 1] == '"')
            ++i;
    }
    return out;
}

/// A whole string that is one VHDL string literal: every quote inside is doubled.
bool isStringLiteral(std::string_view s) {
    if (!quoted(s, '"'))
        return false;
    for (std::size_t i = 1; i + 1 < s.size(); ++i)
        if (s[i] == '"') {
            if (i + 2 >= s.size() || s[i + 1] != '"')
                return false;
            ++i;
        }
    return true;
}

std::string quote(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        out += c;
        if (c == '"')
            out += '"';
    }
    return out + '"';
}

GenericWord wrong(std::string why) {
    return {{}, std::move(why)};
}

} // namespace

GenericWord genericWord(const GenericDecl& decl, std::string_view typed) {
    const std::string t(trim(typed));
    static const std::regex integer(R"([-+]?[0-9][0-9_]*)"), based(R"(-?[0-9]{1,2}#[0-9a-fA-F_]+#)"),
        real(R"([-+]?[0-9][0-9_]*(\.[0-9_]+)?([eE][-+]?[0-9]+)?)"),
        time(R"([-+]?([0-9][0-9_]*(\.[0-9_]+)?)\s*(fs|ps|ns|us|ms|sec|min|hr))", std::regex::icase),
        bits(R"([01uxzwlhUXZWLH\-]+)"), quotedBits(R"("[01uxzwlhUXZWLH\-]+")"),
        hexBits(R"([xX]"[0-9a-fA-F]+")"), identifier(R"([A-Za-z][A-Za-z0-9_]*|'.')");
    // nvc knows no plus sign, and digit separators only in whole numbers.
    const auto number = [&t](bool separators) {
        std::string n = t.front() == '+' ? t.substr(1) : t;
        if (!separators)
            std::erase(n, '_');
        return n;
    };

    if (decl.kind == ValueKind::String) {
        // Spaces belong to the value here. Always quoted, so that vsim does not look into it.
        const std::string value = isStringLiteral(t) ? unquote(t) : std::string(typed);
        if (value.empty())
            return wrong("nvc cannot set an empty string");
        return {quote(value), {}};
    }
    if (t.empty())
        return wrong("a value is needed");
    switch (decl.kind) {
    case ValueKind::Integer: {
        if (!std::regex_match(t, integer) && !std::regex_match(t, based))
            return wrong("a whole number is needed, for example 12, -3 or 16#FF#");
        const std::string type = lower(decl.type);
        const bool zero = t.find_first_not_of("+-0_") == std::string::npos;
        if (t.front() == '-' && !zero &&
            (type.find("natural") != std::string::npos || type.find("positive") != std::string::npos))
            return wrong("a value of type " + decl.type + " cannot be negative");
        if (zero && type.find("positive") != std::string::npos)
            return wrong("a value of type " + decl.type + " cannot be 0");
        return {number(true), {}};
    }
    case ValueKind::Real:
        if (!std::regex_match(t, real))
            return wrong("a real number is needed, for example 2.5 or -1.0e3");
        return {number(false), {}};
    case ValueKind::Time:
        if (!std::regex_match(t, time))
            return wrong("a time with its unit is needed, for example 10 ns or 1.5 us");
        return {number(false), {}};
    case ValueKind::Boolean: {
        const std::string v = lower(t);
        if (v != "true" && v != "false")
            return wrong("true or false is needed");
        return {v, {}};
    }
    case ValueKind::Character: {
        const std::string ch = quoted(t, '\'') && t.size() == 3 ? t.substr(1, 1) : t;
        if (ch.size() != 1)
            return wrong("one character is needed, for example '1'");
        return {"'" + ch + "'", {}};
    }
    case ValueKind::Vector:
        if (std::regex_match(t, bits))
            return {t, {}};
        if (std::regex_match(t, quotedBits) || std::regex_match(t, hexBits))
            return {t, {}};
        return wrong("bits are needed, for example 0101, \"0101\" or x\"3C\"");
    case ValueKind::Other:
        if (!std::regex_match(t, identifier) && !std::regex_match(t, real) && !std::regex_match(t, time) &&
            !isStringLiteral(t) && !std::regex_match(t, hexBits) && !std::regex_match(t, based))
            return wrong("a single literal is needed (a name, a number or a text in quotes); nvc does not "
                         "evaluate expressions or aggregates here");
        return {t, {}};
    case ValueKind::String:
        break;
    }
    return wrong("no value");
}

std::string genericText(ValueKind kind, std::string_view word) {
    if (kind == ValueKind::String && isStringLiteral(word)) {
        const std::string plain = unquote(word);
        // A value that would be read differently when typed plain keeps its quotes.
        return isStringLiteral(trim(plain)) ? std::string(word) : plain;
    }
    if (kind == ValueKind::String) // without quotes vsim reads 16#FF# as a number
        return genericValue(std::string(word));
    return std::string(word);
}

} // namespace lvd::tools::scan
