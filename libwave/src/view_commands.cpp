// SPDX-License-Identifier: GPL-3.0-or-later
#include "parse_real.hpp"

#include <lvdwave/view_commands.hpp>
#include <lvdwave/wave_commands.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace lvd::wave {

namespace {

using Kind = ViewCommand::Kind;
using Commands = std::vector<ViewCommand>;
using R = Result<Commands>;

bool isUnit(std::string_view w) {
    std::string u(w);
    std::transform(u.begin(), u.end(), u.begin(), [](unsigned char c) { return std::tolower(c); });
    return u == "fs" || u == "ps" || u == "ns" || u == "us" || u == "ms" || u == "s" || u == "sec";
}

/// The words of one command, taken from the front.
class Words {
public:
    Words(const std::vector<std::string>& w, std::size_t from)
        : words_(w)
        , pos_(from) {}

    bool empty() const { return pos_ >= words_.size(); }
    std::string next() { return empty() ? std::string() : words_[pos_++]; }
    /// A time: "100ns", "100 ns" in one word, or the number and the unit in two.
    std::string time() {
        std::string t = next();
        if (!t.empty() && std::isdigit(static_cast<unsigned char>(t.back())) && !empty() &&
            isUnit(words_[pos_]))
            t += " " + next();
        return t;
    }

private:
    const std::vector<std::string>& words_;
    std::size_t pos_;
};

std::optional<bool> parseSwitch(const std::string& w) {
    if (w == "1" || w == "on" || w == "true" || w == "yes")
        return true;
    if (w == "0" || w == "off" || w == "false" || w == "no")
        return false;
    return std::nullopt;
}

std::optional<int> parseCount(const std::string& w) {
    int v = 0;
    const auto [end, ec] = std::from_chars(w.data(), w.data() + w.size(), v);
    if (ec != std::errc{} || end != w.data() + w.size() || v < 0)
        return std::nullopt;
    return v;
}

R parseZoom(Words w) {
    const std::string sub = w.next();
    ViewCommand c;
    if (sub == "full") {
        c.kind = Kind::ZoomFull;
    } else if (sub == "range") {
        c.kind = Kind::ZoomRange;
        c.from = w.time();
        c.to = w.time();
        if (c.to.empty())
            return R::failure("wave zoom range needs a start and an end time");
    } else if (sub == "in" || sub == "out") {
        c.kind = sub == "in" ? Kind::ZoomIn : Kind::ZoomOut;
        if (!w.empty()) {
            const std::string f = w.next();
            const auto [end, ec] = parseReal(f.data(), f.data() + f.size(), c.factor);
            if (ec != std::errc{} || end != f.data() + f.size() || !(c.factor > 0.0) ||
                !std::isfinite(c.factor))
                return R::failure("wave zoom " + sub + ": bad factor '" + f + "'");
        }
    } else if (sub == "last" || sub == "previous") {
        c.kind = Kind::ZoomPrevious;
    } else if (sub == "next") {
        c.kind = Kind::ZoomNext;
    } else if (sub == "cursors") {
        c.kind = Kind::ZoomCursors;
    } else {
        return R::failure("wave zoom takes full, range, in, out, last, next or cursors" +
                          (sub.empty() ? std::string() : ", not '" + sub + "'"));
    }
    if (!w.empty())
        return R::failure("wave zoom " + sub + ": unexpected '" + w.next() + "'");
    return Commands{c};
}

R parseCursor(Words w) {
    const std::string sub = w.next();
    ViewCommand c;
    if (sub == "add")
        c.kind = Kind::CursorAdd;
    else if (sub == "active")
        c.kind = Kind::CursorActive;
    else if (sub == "configure")
        c.kind = Kind::CursorConfigure;
    else if (sub == "delete")
        c.kind = Kind::CursorDelete;
    else if (sub == "see")
        c.kind = Kind::CursorSee;
    else
        return R::failure("wave cursor takes add, active, configure, delete or see" +
                          (sub.empty() ? std::string() : ", not '" + sub + "'"));
    const bool settings = c.kind == Kind::CursorAdd || c.kind == Kind::CursorConfigure;
    while (!w.empty()) {
        const std::string a = w.next();
        const bool option = a.size() > 1 && a[0] == '-';
        if (settings && (a == "-time" || a == "-name" || a == "-lock" || a == "-locked")) {
            if (w.empty())
                return R::failure("wave cursor " + sub + ": " + a + " needs a value");
            if (a == "-time") {
                c.time = w.time();
            } else if (a == "-name") {
                c.name = w.next();
            } else {
                const std::string v = w.next();
                c.lock = parseSwitch(v);
                if (!c.lock)
                    return R::failure("wave cursor " + sub + ": -lock takes 0 or 1, not '" + v + "'");
            }
        } else if (c.kind == Kind::CursorDelete && a == "-all") {
            c.kind = Kind::CursorDeleteAll;
        } else if (c.kind == Kind::CursorSee && a == "-at") {
            w.next(); // where in the window: lvdsim scrolls only as far as needed
        } else if (option || !c.cursor.empty() || c.kind == Kind::CursorAdd) {
            return R::failure("wave cursor " + sub + ": unexpected '" + a + "'");
        } else {
            c.cursor = a;
        }
    }
    if (c.kind == Kind::CursorActive && c.cursor.empty())
        return R::failure("wave cursor active needs the number or name of a cursor");
    return Commands{c};
}

R parseConfigure(Words w) {
    ViewCommand c;
    c.kind = Kind::Columns;
    while (!w.empty()) {
        const std::string option = w.next();
        if (option.size() < 2 || option[0] != '-')
            return R::failure("configure wave: unexpected '" + option + "'");
        if (w.empty())
            return R::failure("configure wave: " + option + " needs a value");
        const std::string value = w.next();
        std::optional<int>* target = option == "-namecolwidth"      ? &c.nameWidth
                                     : option == "-valuecolwidth"   ? &c.valueWidth
                                     : option == "-signalnamewidth" ? &c.nameLevels
                                                                    : nullptr;
        if (target == nullptr)
            continue; // grid, justification, colours of the column headers and the like
        *target = parseCount(value);
        if (!*target)
            return R::failure("configure wave: " + option + " takes a number, not '" + value + "'");
    }
    if (!c.nameWidth && !c.valueWidth && !c.nameLevels)
        return Commands{};
    return Commands{c};
}

/// `WaveRestoreCursors {{Cursor 1} {100 ns} 0} ...`: the cursors as they were saved, in place of those shown.
R parseRestoreCursors(Words w) {
    Commands out(1);
    out[0].kind = Kind::CursorDeleteAll;
    while (!w.empty()) {
        const std::string item = w.next();
        const std::vector<std::string> parts = parseTclList(item);
        if (parts.size() < 2)
            return R::failure("WaveRestoreCursors: a cursor needs a name and a time, not '" + item + "'");
        ViewCommand c;
        c.kind = Kind::CursorAdd;
        if (parts[0].rfind("Cursor ", 0) != 0) // the name cursors have when nobody gave them one
            c.name = parts[0];
        c.time = parts[1];
        if (parts.size() > 2)
            c.lock = parseSwitch(parts[2]);
        out.push_back(std::move(c));
    }
    return out;
}

/// A name inside braces, for a line of a script. Braces that do not pair up, backslashes and line ends would
/// change what the line means and are left out.
std::string braced(const std::string& text) {
    int depth = 0;
    bool paired = true;
    for (const char c : text) {
        depth += c == '{' ? 1 : c == '}' ? -1 : 0;
        paired = paired && depth >= 0;
    }
    paired = paired && depth == 0;
    std::string s = "{";
    for (const char c : text)
        if (c != '\\' && c != '\n' && c != '\r' && (paired || (c != '{' && c != '}')))
            s += c;
    return s + "}";
}

} // namespace

bool isViewCommand(const std::vector<std::string>& w) {
    if (w.empty())
        return false;
    return w[0] == "wave" || (w[0] == "configure" && w.size() > 1 && w[1] == "wave") ||
           w[0] == "WaveRestoreZoom" || w[0] == "WaveRestoreCursors";
}

R parseViewCommand(const std::vector<std::string>& words) {
    if (!isViewCommand(words))
        return R::failure("not a command of the wave view");
    if (words[0] == "configure")
        return parseConfigure(Words(words, 2));
    if (words[0] == "WaveRestoreCursors")
        return parseRestoreCursors(Words(words, 1));
    if (words[0] == "WaveRestoreZoom") {
        ViewCommand c;
        c.kind = Kind::ZoomRange;
        Words w(words, 1);
        c.from = w.time();
        c.to = w.time();
        if (c.to.empty())
            return R::failure("WaveRestoreZoom needs a start and an end time");
        return Commands{c};
    }
    std::size_t at = 1;
    while (at + 1 < words.size() && words[at] == "-window") // there is one wave window
        at += 2;
    const std::string sub = at < words.size() ? words[at] : std::string();
    if (sub == "zoom")
        return parseZoom(Words(words, at + 1));
    if (sub == "cursor")
        return parseCursor(Words(words, at + 1));
    return R::failure("wave takes zoom or cursor" + (sub.empty() ? std::string() : ", not '" + sub + "'"));
}

std::string exactTime(double time, int exponent) {
    static constexpr const char* kUnits[] = {"fs", "ps", "ns", "us", "ms", "s"};
    // The largest unit that is not larger than the store's, so that the number stays whole.
    const int exp = std::clamp(exponent, -15, 0);
    const int unit = (exp + 15) / 3;
    const double scale = std::pow(10.0, exponent - (unit * 3 - 15));
    const double v = std::clamp(std::round(std::max(0.0, time) * scale), 0.0, 9.2e18);
    return std::to_string(static_cast<std::uint64_t>(v)) + " " + kUnits[unit];
}

std::string exportViewScript(const ViewSetup& s, int exponent) {
    std::string out;
    if (s.nameWidth > 0)
        out += "configure wave -namecolwidth " + std::to_string(s.nameWidth) + "\n";
    if (s.valueWidth > 0)
        out += "configure wave -valuecolwidth " + std::to_string(s.valueWidth) + "\n";
    out += "wave cursor delete -all\n"; // loading the file twice does not double the cursors
    for (const ViewSetup::Cursor& c : s.cursors) {
        out += "wave cursor add -time {" + exactTime(c.time, exponent) + "}";
        if (!c.name.empty())
            out += " -name " + braced(c.name);
        if (c.locked)
            out += " -lock 1";
        out += "\n";
    }
    if (s.cursors.size() > 1)
        out += "wave cursor active " + std::to_string(s.active + 1) + "\n";
    if (s.range)
        out += "wave zoom range {" + exactTime(std::floor(s.range->first), exponent) + "} {" +
               exactTime(std::max(std::ceil(s.range->second), std::floor(s.range->first) + 1.0), exponent) +
               "}\n";
    else
        out += "wave zoom full\n";
    return out;
}

} // namespace lvd::wave
