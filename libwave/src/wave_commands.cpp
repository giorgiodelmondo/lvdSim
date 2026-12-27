// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/compare.hpp>
#include <lvdwave/wave_commands.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>

namespace lvd::wave {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Case-insensitive glob with * and ?
bool globMatch(const std::string& pattern, const std::string& text) {
    const std::string p = lower(pattern), t = lower(text);
    std::size_t pi = 0, ti = 0, star = std::string::npos, mark = 0;
    while (ti < t.size()) {
        if (pi < p.size() && (p[pi] == '?' || p[pi] == t[ti])) {
            ++pi;
            ++ti;
        } else if (pi < p.size() && p[pi] == '*') {
            star = pi++;
            mark = ti;
        } else if (star != std::string::npos) {
            pi = star + 1;
            ti = ++mark;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == '*')
        ++pi;
    return pi == p.size();
}

std::vector<std::string> splitPath(const std::string& path) {
    std::vector<std::string> segs;
    std::size_t pos = 0;
    while (pos <= path.size()) {
        const std::size_t e = path.find('/', pos);
        const std::string seg = path.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
        if (!seg.empty())
            segs.push_back(seg);
        if (e == std::string::npos)
            break;
        pos = e + 1;
    }
    return segs;
}

// "count[7:0]" -> "count". Only a trailing bracket group that holds a range (with a colon) is removed,
// so the element "data[3]" keeps its name.
std::string withoutRange(const std::string& name) {
    if (name.size() < 4 || name.back() != ']')
        return name;
    const std::size_t open = name.rfind('[');
    if (open == std::string::npos || open == 0 || name.find(':', open) == std::string::npos)
        return name;
    return name.substr(0, open);
}

// Scope type numbers of the FST format: Verilog structure and VHDL record.
bool isRecord(const Scope& s) {
    return s.type == 6 || s.type == 15;
}

struct Matcher {
    const WaveStore& store;
    bool recursive;
    std::vector<SignalId> out;
    std::set<SignalId> seen;

    void add(SignalId id) {
        if (seen.insert(id).second)
            out.push_back(id);
    }

    void signalsIn(ScopeId scope, const std::string& glob, bool descend) {
        for (SignalId id : store.scope(scope).signalIds) {
            const std::string& name = store.entry(id).name();
            // NVC names a vector "count[7:0]"; scripts say "count"
            if (globMatch(glob, name) || globMatch(glob, withoutRange(name)))
                add(id);
        }
        for (ScopeId c : store.scope(scope).children) {
            // A structure or record is an object made of the variables of its members
            if (isRecord(store.scope(c)) && globMatch(glob, store.scope(c).name))
                signalsIn(c, "*", true);
            if (descend)
                signalsIn(c, glob, true);
        }
    }

    // segs[idx] is the next component to match below `scope`
    void walk(ScopeId scope, const std::vector<std::string>& segs, std::size_t idx) {
        if (idx + 1 == segs.size()) {
            signalsIn(scope, segs[idx], recursive);
            return;
        }
        for (ScopeId c : store.scope(scope).children)
            if (globMatch(segs[idx], store.scope(c).name))
                walk(c, segs, idx + 1);
    }
};

/// Signals whose path holds a name with '.' or '/' in it (escaped identifiers: "\a.b", "\x/y"), which cannot
/// be split at the separators: the pattern is compared with the whole path.
std::vector<SignalId> matchWholePath(const WaveStore& store, const std::string& pattern) {
    const auto odd = [](const std::string& name) { return name.find_first_of("./") != std::string::npos; };
    const auto slashed = [](std::string s) {
        std::replace(s.begin(), s.end(), '.', '/');
        return s;
    };
    const std::string wanted =
        slashed(pattern.substr(std::min(pattern.find_first_not_of('/'), pattern.size())));
    std::vector<bool> oddScope(store.scopeCount(), false); // a scope comes after its parent
    for (ScopeId i = 1; i < store.scopeCount(); ++i)
        oddScope[i] = oddScope[store.scope(i).parent] || odd(store.scope(i).name);
    std::vector<SignalId> out;
    for (SignalId i = 0; i < store.signalCount(); ++i) {
        const Signal& s = store.entry(i);
        if (!oddScope[s.scope()] && !odd(s.name()))
            continue;
        const std::string path = slashed(store.pathOf(i));
        ScopeId top = s.scope();
        while (top != kRootScope && store.scope(top).parent != kRootScope)
            top = store.scope(top).parent;
        const std::size_t below = top == kRootScope ? 0 : store.scope(top).name.size() + 1;
        const std::size_t range = s.name().size() - withoutRange(s.name()).size();
        const std::string_view whole(path);
        for (const std::string_view p : {whole, whole.substr(below)})
            if (p == wanted || p.substr(0, p.size() - range) == wanted) {
                out.push_back(i);
                break;
            }
    }
    return out;
}

} // namespace

std::vector<std::string> parseTclList(std::string_view text) {
    std::vector<std::string> out;
    std::size_t i = 0;
    const std::size_t n = text.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        if (i >= n)
            break;

        std::string word;
        if (text[i] == '{') {
            int depth = 1;
            for (++i; i < n; ++i) {
                if (text[i] == '{')
                    ++depth;
                else if (text[i] == '}' && --depth == 0) {
                    ++i;
                    break;
                }
                word += text[i];
            }
        } else if (text[i] == '"') {
            for (++i; i < n && text[i] != '"'; ++i) {
                if (text[i] == '\\' && i + 1 < n)
                    ++i;
                word += text[i];
            }
            if (i < n)
                ++i;
        } else {
            while (i < n && !std::isspace(static_cast<unsigned char>(text[i]))) {
                if (text[i] == '\\' && i + 1 < n)
                    ++i;
                word += text[i++];
            }
        }
        out.push_back(std::move(word));
    }
    return out;
}

std::optional<std::uint32_t> parseColor(std::string_view text) {
    const std::string t = lower(std::string(text));
    static const struct {
        const char* name;
        std::uint32_t rgb;
    } kNames[] = {{"red", 0xff6060},    {"green", 0x40e040}, {"blue", 0x7090ff}, {"yellow", 0xffe040},
                  {"orange", 0xffa030}, {"white", 0xf0f0f0}, {"cyan", 0x40d0e0}, {"magenta", 0xff70ff},
                  {"gray", 0x909090},   {"grey", 0x909090},  {"pink", 0xff90c0}};
    for (const auto& e : kNames)
        if (t == e.name)
            return e.rgb;
    if (t.size() == 7 && t[0] == '#') {
        char* end = nullptr;
        const unsigned long v = std::strtoul(t.c_str() + 1, &end, 16);
        if (end != nullptr && *end == '\0')
            return static_cast<std::uint32_t>(v);
    }
    return std::nullopt;
}

Result<AddWaveRequest> parseAddWave(const std::vector<std::string>& words) {
    using R = Result<AddWaveRequest>;
    AddWaveRequest req;
    int fraction = 0;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        auto value = [&](const char* opt, std::string& dst) -> bool {
            if (i + 1 >= words.size())
                return false;
            dst = words[++i];
            (void)opt;
            return true;
        };

        if (w.size() > 1 && w[0] == '-' && !std::isdigit(static_cast<unsigned char>(w[1]))) {
            std::string v;
            if (w == "-r" || w == "-recursive") {
                req.recursive = true;
            } else if (w == "-radix") {
                if (!value("-radix", v))
                    return R::failure("add wave: -radix needs a value");
                Radix r;
                if (!parseRadix(v, r))
                    return R::failure("add wave: unknown radix '" + v + "'");
                req.radix = r;
            } else if (w.rfind("-fraction=", 0) == 0) { // one word: versions that do not know it skip it
                const auto [end, ec] = std::from_chars(w.data() + 10, w.data() + w.size(), fraction);
                if (ec != std::errc{} || end != w.data() + w.size() || fraction < 0 ||
                    fraction > kMaxFractionBits)
                    return R::failure("add wave: -fraction takes 0 to " + std::to_string(kMaxFractionBits) +
                                      " bits");
            } else if (w == "-hex" || w == "-hexadecimal" || w == "-binary" || w == "-bin" || w == "-octal" ||
                       w == "-decimal" || w == "-unsigned" || w == "-signed" || w == "-ascii") {
                Radix r = Radix::Default;
                parseRadix(w.substr(1), r);
                req.radix = r;
            } else if (w == "-color") {
                if (!value("-color", v))
                    return R::failure("add wave: -color needs a value");
                const auto c = parseColor(v);
                if (!c)
                    return R::failure("add wave: unknown color '" + v + "'");
                req.color = c;
            } else if (w == "-label" || w == "-name") {
                if (!value("-label", req.label))
                    return R::failure("add wave: -label needs a value");
            } else if (w == "-group") {
                if (!value("-group", req.group))
                    return R::failure("add wave: -group needs a value");
            } else if (w == "-divider") {
                std::string text;
                if (!value("-divider", text))
                    return R::failure("add wave: -divider needs a text");
                req.divider = text;
            } else if (w == "-format") {
                if (!value("-format", v))
                    return R::failure("add wave: -format needs a value");
                if (lower(v).rfind("analog", 0) == 0) {
                    req.analog = true;
                    if (lower(v).find("interpolated") != std::string::npos ||
                        lower(v).find("linear") != std::string::npos)
                        req.linear = true;
                }
            } else if (w == "-min" || w == "-max") {
                if (!value(w.c_str(), v))
                    return R::failure("add wave: " + w + " needs a value");
                (w == "-min" ? req.min : req.max) = std::strtod(v.c_str(), nullptr);
            } else if (w == "-height") {
                if (!value("-height", v))
                    return R::failure("add wave: -height needs a value");
                req.heightRows =
                    std::max(1, static_cast<int>((std::atoi(v.c_str()) + 21) / 22)); // pixels to rows
                req.heightPx = clampRowHeight(std::max(1, std::atoi(v.c_str())));
            } else if (w == "-vbus") {
                std::string label;
                if (!value("-vbus", label))
                    return R::failure("add wave: -vbus needs a label");
                req.vbus = label;
            } else if (w == "-expr" || w == "-expression") {
                std::string text;
                if (!value("-expr", text))
                    return R::failure("add wave: -expr needs an expression");
                req.expr = text;
            } else if (w == "-compare") {
                req.compare = true;
            } else if (w == "-tolerance") {
                if (!value("-tolerance", req.tolerance))
                    return R::failure("add wave: -tolerance needs a time");
            } else if (w == "-ports") {
                req.portFilter |= kPortFilterPorts;
            } else if (w == "-in") {
                req.portFilter |= kPortFilterIn;
            } else if (w == "-out") {
                req.portFilter |= kPortFilterOut;
            } else if (w == "-inout") {
                req.portFilter |= kPortFilterInOut;
            } else if (w == "-internal") {
                req.portFilter |= kPortFilterInternal;
            } else if (w == "-collapse") {
                req.collapse = true;
            } else if (w == "-bits") {
                req.showBits = true;
            } else if (w == "-position" || w == "-offset" || w == "-scale" || w == "-expand" ||
                       w == "-collapse" || w == "-noupdate" || w == "-time") {
                if (w == "-position" || w == "-offset" || w == "-scale" || w == "-time")
                    ++i; // these take a value
            }
            // any other flag is skipped
            continue;
        }
        req.patterns.push_back(w);
    }
    if (fraction > 0)
        req.radix = fixedRadix(baseRadix(req.radix.value_or(Radix::Unsigned)) == Radix::Signed, fraction);
    if (req.compare && req.patterns.size() != 2)
        return R::failure("add wave: -compare needs a reference and a test signal");
    if (req.patterns.empty() && !req.divider && req.group.empty() && !req.expr)
        return R::failure("add wave: no signals given");
    return req;
}

std::vector<std::string> expandWavePattern(const WaveStore& store, const std::string& pattern,
                                           bool recursive) {
    const std::vector<std::string> segs = splitPath(pattern);
    std::vector<std::string> result;
    if (segs.empty())
        return result;

    Matcher m{store, recursive, {}, {}};
    if (const auto& tops = store.scope(kRootScope).children; !tops.empty()) {
        m.walk(tops.front(), segs, 0); // relative to the design top, as the NVC shell does
        for (std::size_t i = 1; i < tops.size() && m.out.empty(); ++i)
            m.walk(tops[i], segs, 0);
    }
    if (segs.size() == 1) // variables of a VCD file that are in no scope
        m.signalsIn(kRootScope, segs[0], false);
    if (segs.size() >= 2) { // starting with the design name, as common simulator scripts do
        for (ScopeId c : store.scope(kRootScope).children)
            if (globMatch(segs[0], store.scope(c).name))
                m.walk(c, segs, 1);
    }
    if (m.out.empty())
        m.out = matchWholePath(store, pattern);
    for (SignalId id : m.out)
        result.push_back(store.pathOf(id));
    return result;
}

namespace {

unsigned portFilterBit(PortDirection d) {
    switch (d) {
    case PortDirection::In:
        return kPortFilterIn;
    case PortDirection::Out:
    case PortDirection::Buffer:
        return kPortFilterOut;
    case PortDirection::InOut:
        return kPortFilterInOut;
    case PortDirection::Linkage:
        return kPortFilterLinkage;
    case PortDirection::Internal:
        return kPortFilterInternal;
    case PortDirection::Unknown:
        break;
    }
    return kPortFilterNone;
}

PortDirection directionOf(const WaveSpace& space, const std::string& path) {
    const WaveSpace::Split s = WaveSpace::split(path);
    const WaveStore* st = space.store(s.dataset);
    const SignalId id = st != nullptr ? st->findSignal(s.path) : kNoSignal;
    return id == kNoSignal ? PortDirection::Unknown : st->entry(id).direction();
}

// `segs` (from `idx` on) against the scopes and the name of a dotted path, as Matcher does with a store.
bool pathMatches(const std::vector<std::string>& path, std::size_t from, const std::vector<std::string>& segs,
                 std::size_t idx, bool recursive) {
    if (from + (segs.size() - idx) > path.size() || (!recursive && from + (segs.size() - idx) != path.size()))
        return false;
    for (; idx + 1 < segs.size(); ++idx, ++from)
        if (!globMatch(segs[idx], path[from]))
            return false;
    return globMatch(segs[idx], path.back()) || globMatch(segs[idx], withoutRange(path.back()));
}

std::size_t removeSignals(DisplayItem& parent, const std::function<bool(const std::string&)>& matches) {
    std::size_t removed = 0;
    std::erase_if(parent.children, [&](DisplayItem& it) {
        if (it.kind == ItemKind::Signal && matches(it.path)) {
            ++removed;
            return true;
        }
        if (it.kind != ItemKind::Group)
            return false;
        const std::size_t inside = removeSignals(it, matches);
        removed += inside;
        return inside != 0 && it.children.empty();
    });
    return removed;
}

} // namespace

std::vector<std::string> expandRequest(const WaveSpace& space, const AddWaveRequest& req,
                                       std::string* error) {
    std::vector<std::string> out;
    std::size_t rejected = 0, unknown = 0;
    for (const std::string& pattern : req.patterns)
        for (std::string& p : space.expandPattern(pattern, req.recursive)) {
            if (req.portFilter != kPortFilterNone) {
                const PortDirection d = directionOf(space, p);
                if ((portFilterBit(d) & req.portFilter) == 0) {
                    ++rejected;
                    unknown += d == PortDirection::Unknown ? 1 : 0;
                    continue;
                }
            }
            out.push_back(std::move(p));
        }
    if (out.empty() && rejected != 0 && error != nullptr)
        *error = unknown == rejected ? "the waveform does not tell the port modes of these signals"
                                     : "no signal with that port mode matches";
    return out;
}

Result<DeleteRowsRequest> parseDeleteRows(const std::vector<std::string>& words, const std::string& command) {
    using R = Result<DeleteRowsRequest>;
    DeleteRowsRequest req;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const std::string& w = words[i];
        if (w == "-r" || w == "-recursive") {
            req.recursive = true;
        } else if (w == "-window") {
            if (++i >= words.size())
                return R::failure(command + ": -window needs a name");
        } else if (w.size() > 1 && w[0] == '-') {
            return R::failure(command + ": unknown option '" + w + "', nothing was deleted");
        } else {
            req.patterns.push_back(w);
        }
    }
    if (req.recursive && req.patterns.empty())
        return R::failure(command + ": -r needs a pattern, nothing was deleted");
    req.all = req.patterns.empty() ||
              std::find(req.patterns.begin(), req.patterns.end(), "*") != req.patterns.end();
    return req;
}

std::function<bool(const std::string&)> signalMatcher(const WaveSpace& space, const DeleteRowsRequest& req) {
    if (req.all)
        return [](const std::string&) { return true; };
    std::set<std::string> found;
    struct Pattern {
        std::string dataset;
        std::vector<std::string> segs;
    };
    std::vector<Pattern> patterns;
    for (const std::string& p : req.patterns) {
        for (std::string& path : space.expandPattern(p, req.recursive))
            found.insert(std::move(path));
        const WaveSpace::Split s = WaveSpace::split(p);
        if (std::vector<std::string> segs = splitPath(std::string(s.path)); !segs.empty())
            patterns.push_back({std::string(s.dataset), std::move(segs)});
    }
    return [&space, found = std::move(found), patterns = std::move(patterns),
            recursive = req.recursive](const std::string& path) {
        if (found.count(path) != 0)
            return true;
        if (space.findPath(path) != nullptr)
            return false; // the store knows the signal, and the patterns do not name it
        const WaveSpace::Split s = WaveSpace::split(path);
        std::string slashed(s.path);
        std::replace(slashed.begin(), slashed.end(), '.', '/');
        const std::vector<std::string> segs = splitPath(slashed);
        return std::any_of(patterns.begin(), patterns.end(), [&](const Pattern& p) {
            return p.dataset == s.dataset &&
                   ((segs.size() > 1 && pathMatches(segs, 1, p.segs, 0, recursive)) ||
                    (p.segs.size() > 1 && pathMatches(segs, 0, p.segs, 0, recursive)));
        });
    };
}

std::size_t removeSignalRows(DisplayModel& model, const WaveSpace& space, const DeleteRowsRequest& req) {
    if (req.all) {
        const std::size_t n = model.root().children.size();
        model.root().children.clear();
        return n;
    }
    return removeSignals(model.root(), signalMatcher(space, req));
}

namespace {

// The group a request puts its rows into: the model root, or the group named by a path ("outer/inner", one
// level per '/') created on demand. Only a group created by this request starts collapsed, and only the
// innermost one; outer levels created on the way start expanded.
DisplayItem* targetFor(DisplayModel& model, const AddWaveRequest& req) {
    if (req.group.empty())
        return &model.root();
    DisplayItem* cur = &model.root();
    std::size_t pos = 0;
    while (pos <= req.group.size()) {
        std::size_t slash = req.group.find('/', pos);
        if (slash == std::string::npos)
            slash = req.group.size();
        const std::string name = req.group.substr(pos, slash - pos);
        const bool last = slash >= req.group.size();
        pos = slash + 1;
        if (name.empty())
            continue;
        DisplayItem* found = nullptr;
        for (DisplayItem& c : cur->children)
            if (c.kind == ItemKind::Group && c.label == name) {
                found = &c;
                break;
            }
        if (found == nullptr) {
            cur->children.push_back(DisplayModel::makeGroup(name, !(last && req.collapse)));
            found = &cur->children.back();
        }
        cur = found;
    }
    return cur;
}

} // namespace

namespace {

/// The row height `-height` asks for; the default height is stored as "default" (0), so scripts round-trip.
int plainHeight(const AddWaveRequest& req) {
    return req.heightPx == kDefaultRowHeightPx ? 0 : req.heightPx;
}

/// An analog row whose `-height` is a whole number of lines keeps it as lines (analog.heightRows, the default
/// representation), any other height as pixels.
void analogHeight(DisplayItem& it, const AddWaveRequest& req) {
    if (req.heightRows > 0)
        it.analog.heightRows = req.heightRows;
    it.heightPx = req.heightPx % kDefaultRowHeightPx == 0 ? 0 : req.heightPx;
}

/// `-format analog*`, `-min`, `-max`, `-height` on a signal or virtual bus row.
void applyAnalogOptions(DisplayItem& it, const AddWaveRequest& req) {
    it.analog.enabled = true;
    if (req.min || req.max) {
        // A manual range needs both limits and Min < Max; anything else keeps the automatic range.
        const double lo = req.min.value_or(0.0), hi = req.max.value_or(1.0);
        if (analogRangeError(lo, hi).empty()) {
            it.analog.autoRange = false;
            it.analog.min = lo;
            it.analog.max = hi;
        }
    }
    analogHeight(it, req);
    if (req.linear)
        it.analog.interpolation = Interpolation::Linear;
}

} // namespace

std::size_t applyAddWave(DisplayModel& model, const WaveStore& store, const AddWaveRequest& req) {
    WaveSpace space;
    space.setCurrent(
        std::shared_ptr<const WaveStore>(std::shared_ptr<const WaveStore>(), &store)); // not owned
    return applyAddWave(model, space, req);
}

std::size_t applyAddWave(DisplayModel& model, const WaveSpace& space, const AddWaveRequest& req,
                         std::string* error) {
    auto failWith = [&](const std::string& why) -> std::size_t {
        if (error != nullptr)
            *error = why;
        return 0;
    };
    if (req.expr) {
        DisplayItem it = DisplayModel::makeExpression(req.label.empty() ? *req.expr : req.label, *req.expr,
                                                      req.radix.value_or(Radix::Default));
        if (req.color)
            it.color = req.color;
        it.heightPx = plainHeight(req);
        if (req.analog) {
            it.analog.enabled = true;
            analogHeight(it, req);
            if (req.linear)
                it.analog.interpolation = Interpolation::Linear;
        }
        targetFor(model, req)->children.push_back(std::move(it));
        return 1;
    }
    if (req.compare) {
        if (req.patterns.size() != 2)
            return failWith("-compare needs a reference and a test signal");
        const std::vector<std::string> refs = space.expandPattern(req.patterns[0], req.recursive);
        const std::vector<std::string> tests = space.expandPattern(req.patterns[1], req.recursive);
        if (refs.empty() || tests.empty())
            return failWith("no signal matches " + (refs.empty() ? req.patterns[0] : req.patterns[1]));
        if (refs.size() != tests.size())
            return failWith("the reference matches " + std::to_string(refs.size()) + " signals, the test " +
                            std::to_string(tests.size()));
        Time tol = 0;
        if (!req.tolerance.empty()) {
            const WaveStore* st = space.storeOf(tests.front());
            const auto t = parseDuration(req.tolerance, st != nullptr ? st->timescaleExponent() : -15);
            if (!t)
                return failWith("bad tolerance '" + req.tolerance + "'");
            tol = *t;
        }
        DisplayItem* target = targetFor(model, req);
        for (std::size_t i = 0; i < refs.size(); ++i) {
            std::string label =
                refs.size() == 1 && !req.label.empty() ? req.label : "diff " + commandPath(tests[i]);
            DisplayItem it = DisplayModel::makeCompare(std::move(label), refs[i], tests[i], tol);
            if (req.color)
                it.color = req.color;
            it.heightPx = plainHeight(req);
            target->children.push_back(std::move(it));
        }
        return refs.size();
    }
    if (!req.divider && !req.vbus && req.patterns.empty() && !req.group.empty()) {
        targetFor(model, req); // `add wave -group NAME`: just the (possibly empty) group
        return 1;
    }
    if (req.divider) {
        DisplayItem div = DisplayModel::makeDivider(*req.divider);
        div.heightPx = plainHeight(req);
        targetFor(model, req)->children.push_back(std::move(div));
        return 1;
    }

    if (req.vbus) {
        std::vector<BusMember> members;
        for (const std::string& pattern : req.patterns) {
            std::string base = pattern;
            int bit = -1;
            const std::size_t at = pattern.rfind('@');
            if (at != std::string::npos && at + 1 < pattern.size() &&
                std::all_of(pattern.begin() + static_cast<std::ptrdiff_t>(at) + 1, pattern.end(),
                            [](unsigned char c) { return std::isdigit(c); })) {
                base = pattern.substr(0, at);
                bit = std::atoi(pattern.c_str() + at + 1);
            }
            AddWaveRequest one;
            one.patterns = {base};
            one.recursive = req.recursive;
            one.portFilter = req.portFilter;
            for (std::string& p : expandRequest(space, one, error))
                members.push_back(BusMember{std::move(p), bit});
        }
        if (members.empty())
            return 0;
        DisplayItem bus =
            DisplayModel::makeBus(*req.vbus, std::move(members), req.radix.value_or(Radix::Hex));
        if (req.color)
            bus.color = req.color;
        bus.heightPx = plainHeight(req);
        if (req.analog)
            applyAnalogOptions(bus, req);
        targetFor(model, req)->children.push_back(std::move(bus));
        return 1;
    }

    const std::vector<std::string> paths = expandRequest(space, req, error);
    if (paths.empty())
        return 0;

    std::vector<DisplayItem> items;
    for (const std::string& p : paths) {
        DisplayItem it = DisplayModel::makeSignal(p, req.radix.value_or(Radix::Default));
        if (req.color)
            it.color = req.color;
        it.showBits = req.showBits;
        it.heightPx = plainHeight(req);
        if (req.analog)
            applyAnalogOptions(it, req);
        items.push_back(std::move(it));
    }
    if (items.size() == 1 && !req.label.empty())
        items.front().label = req.label;

    DisplayItem* target = targetFor(model, req);
    const std::size_t n = items.size();
    for (DisplayItem& it : items)
        target->children.push_back(std::move(it));
    return n;
}

// ---------------------------------------------------------------------------------------------
// .do scripts

namespace {

std::string tclWord(const std::string& s) {
    if (s.empty())
        return "{}";
    // Braces cannot hold every text: a backslash at the end would escape the closing one.
    int depth = 0;
    bool braces = s.back() != '\\';
    for (std::size_t i = 0; i < s.size(); ++i) {
        depth += s[i] == '{' ? 1 : s[i] == '}' ? -1 : 0;
        braces = braces && depth >= 0 && !(s[i] == '\\' && (s[i + 1] == '{' || s[i + 1] == '}'));
    }
    if (!braces || depth != 0) {
        std::string word;
        for (const char c : s) {
            if (c == ' ' || std::string_view("{}[]$\";\\").find(c) != std::string_view::npos)
                word += '\\';
            word += c;
        }
        return word;
    }
    for (unsigned char c : s)
        if (std::isspace(c) || std::string("{}[]$\";\\").find(static_cast<char>(c)) != std::string::npos)
            return "{" + s + "}";
    return s;
}

/// Fixed point as an integer radix and a word that older versions skip: they still load the row.
std::string radixOption(Radix r) {
    const int bits = fractionBits(r);
    return std::string(" -radix ") + radixName(baseRadix(r)) +
           (bits > 0 ? " -fraction=" + std::to_string(bits) : std::string());
}

std::string classicPath(const std::string& dotted) {
    return commandPath(dotted);
}

std::string colorOption(const DisplayItem& it) {
    if (!it.color)
        return {};
    char buf[32];
    std::snprintf(buf, sizeof buf, " -color #%06x", *it.color & 0xFFFFFFu);
    return buf;
}

// " -format analog-... [-min A -max B] -height H" for an analog signal or virtual bus row, else "".
std::string analogOptions(const DisplayItem& it) {
    if (!it.analog.enabled)
        return {};
    std::string o = " -format ";
    o += it.analog.interpolation == Interpolation::Linear ? "analog-interpolated" : "analog-step";
    if (!it.analog.autoRange) {
        char buf[96];
        std::snprintf(buf, sizeof buf, " -min %.17g -max %.17g", it.analog.min, it.analog.max);
        o += buf;
    }
    o += " -height " + std::to_string(it.heightPx > 0 ? it.heightPx : it.analog.heightRows * 22);
    return o;
}

// " -height N" for a row with its own height that analogOptions() does not cover, else "".
std::string heightOption(const DisplayItem& it) {
    if (it.heightPx <= 0 ||
        (it.analog.enabled && it.kind != ItemKind::Compare && it.kind != ItemKind::Divider))
        return {};
    return " -height " + std::to_string(it.heightPx);
}

struct Exporter {
    std::ostringstream os;

    // " -group PATH" plus " -collapse" on the line that first mentions a collapsed group.
    static std::string groupOptions(const std::string& group, bool* pendingCollapse) {
        if (group.empty())
            return {};
        std::string o = " -group " + tclWord(group);
        if (pendingCollapse != nullptr && *pendingCollapse) {
            o += " -collapse";
            *pendingCollapse = false;
        }
        return o;
    }

    // `group` is the path of the enclosing group ("outer/inner"), empty at the top level. `pendingCollapse`
    // is true while the line that creates a collapsed group has not been written.
    void item(const DisplayItem& it, const std::string& group, bool* pendingCollapse) {
        const std::string g = groupOptions(group, pendingCollapse);
        switch (it.kind) {
        case ItemKind::Group: {
            const std::string name = group.empty() ? it.label : group + "/" + it.label;
            // A group announces itself with its first row. One that is empty, or starts with another
            // group, gets a line of its own: `add wave -group NAME [-collapse]`.
            bool pending = !it.expanded;
            if (it.children.empty() || it.children.front().kind == ItemKind::Group) {
                os << "add wave" << groupOptions(name, &pending) << "\n";
                pending = false;
            }
            for (const DisplayItem& c : it.children)
                item(c, name, &pending);
            return;
        }
        case ItemKind::Divider:
            os << "add wave" << g << heightOption(it) << " -divider " << tclWord(it.label) << "\n";
            return;
        case ItemKind::VirtualBus:
            os << "add wave -vbus " << tclWord(it.label) << g;
            if (it.radix != Radix::Hex) // hex is what a bus gets when no radix is given
                os << radixOption(it.radix);
            os << colorOption(it) << analogOptions(it) << heightOption(it);
            for (const BusMember& m : it.members)
                os << ' ' << tclWord(classicPath(m.path) + (m.bit >= 0 ? "@" + std::to_string(m.bit) : ""));
            os << "\n";
            return;
        case ItemKind::Expression:
            os << "add wave" << g;
            if (it.radix != Radix::Default)
                os << radixOption(it.radix);
            os << colorOption(it);
            if (it.analog.enabled)
                os << " -format "
                   << (it.analog.interpolation == Interpolation::Linear ? "analog-interpolated"
                                                                        : "analog-step")
                   << " -height " << (it.heightPx > 0 ? it.heightPx : it.analog.heightRows * 22);
            os << heightOption(it);
            os << " -label " << tclWord(it.displayName()) << " -expr " << tclWord(it.expr) << "\n";
            return;
        case ItemKind::Compare:
            os << "add wave" << g << " -compare" << colorOption(it) << heightOption(it) << " -label "
               << tclWord(it.label);
            if (it.tolerance != 0)
                os << " -tolerance " << it.tolerance;
            for (const BusMember& m : it.members)
                os << ' ' << tclWord(classicPath(m.path));
            os << "\n";
            return;
        case ItemKind::Signal:
            os << "add wave" << g;
            if (it.radix != Radix::Default)
                os << radixOption(it.radix);
            os << colorOption(it);
            if (!it.label.empty())
                os << " -label " << tclWord(it.label);
            if (it.showBits)
                os << " -bits";
            os << analogOptions(it) << heightOption(it);
            os << ' ' << tclWord(classicPath(it.path)) << "\n";
            return;
        }
    }
};

} // namespace

std::string exportDoScript(const DisplayModel& model) {
    Exporter e;
    e.os << "# lvdsim wave layout: familiar add wave commands (virtual bus, group collapse, show-bits, "
            "nested group paths and empty groups are lvdsim extensions)\n";
    for (const DisplayItem& it : model.root().children)
        e.item(it, {}, nullptr);
    return e.os.str();
}

ImportResult importDoScript(std::string_view script, DisplayModel& model, const WaveStore& store) {
    WaveSpace space;
    space.setCurrent(
        std::shared_ptr<const WaveStore>(std::shared_ptr<const WaveStore>(), &store)); // not owned
    return importDoScript(script, model, space);
}

ImportResult importDoScript(std::string_view script, DisplayModel& model, const WaveSpace& space) {
    ImportResult res;
    // Logical lines (a trailing backslash continues the line) with the number of the physical line they start
    // on.
    std::vector<std::pair<int, std::string>> lines;
    {
        std::string cur;
        int startLine = 1, physical = 0;
        std::size_t pos = 0;
        while (pos <= script.size()) {
            ++physical;
            const std::size_t nl = script.find('\n', pos);
            std::string line(
                script.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos));
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (cur.empty())
                startLine = physical;
            const std::size_t text = line.find_last_not_of('\\') + 1; // two of them are one that is meant
            if ((line.size() - text) % 2 != 0) {
                line.pop_back();
                cur += line + " ";
            } else {
                lines.emplace_back(startLine, cur + line);
                cur.clear();
            }
            if (nl == std::string_view::npos)
                break;
            pos = nl + 1;
        }
        if (!cur.empty())
            lines.emplace_back(startLine, cur);
    }

    for (const auto& [lineNo, raw] : lines) {
        const std::vector<std::string> words = parseTclList(raw);
        if (words.empty() || words[0].empty() || words[0][0] == '#')
            continue;
        if (isViewCommand(words)) {
            auto view = parseViewCommand(words);
            if (view.ok())
                res.view.insert(res.view.end(), view.value().begin(), view.value().end());
            else
                res.errors.push_back("line " + std::to_string(lineNo) + ": " + view.error());
            continue;
        }
        if (words.size() < 2 || words[0] != "add" || words[1] != "wave") {
            ++res.skipped;
            continue;
        }
        const auto req = parseAddWave(std::vector<std::string>(words.begin() + 2, words.end()));
        if (!req.ok()) {
            res.errors.push_back("line " + std::to_string(lineNo) + ": " + req.error());
            continue;
        }
        std::string why;
        const std::size_t n = applyAddWave(model, space, req.value(), &why);
        if (n == 0)
            res.errors.push_back("line " + std::to_string(lineNo) + ": " +
                                 (why.empty() ? "no signal matches" : why));
        res.rowsAdded += n;
    }
    return res;
}

std::string commandPath(std::string_view prefixedDotted) {
    const WaveSpace::Split sp = WaveSpace::split(prefixedDotted);
    std::string p(sp.dataset);
    if (!p.empty())
        p += ':';
    p += '/';
    for (char c : sp.path)
        p += c == '.' ? '/' : c;
    return p;
}

} // namespace lvd::wave
