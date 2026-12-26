// SPDX-License-Identifier: GPL-3.0-or-later
#include "project_edit.hpp"

#include "text_util.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace lvd::tools::proj {

using text::lower;
using text::trim;

namespace {

/// A `key = value` line, or a section header, with the comment and blank lines above it.
struct Line {
    std::vector<std::string> above;
    std::string raw; ///< as in the file, without its line end
    std::string key; ///< lower case; empty for the header
};

struct Section {
    std::string kind; ///< project, library, test; empty for the lines before the first header
    std::string name;
    Line header; ///< with the comment directly above it
    std::vector<Line> lines;
    std::vector<std::string>
        trailer;       ///< comments and blank lines up to the last blank one before the next header
    bool apart = true; ///< there is a blank line before the header
};

struct Text {
    std::vector<std::string>
        head; ///< comments at the start that a blank line sets apart from the first header
    std::vector<Section> sections;
    std::vector<std::string> tail; ///< comments and blank lines at the end of the file
};

bool isBlank(const std::string& s) {
    return trim(s).empty();
}

/// A renamed section still says something it said before; another one is new.
bool related(const Section& a, const Section& b) {
    if (a.lines.empty() && b.lines.empty())
        return true;
    const auto plain = [](std::string s) {
        std::erase_if(s, [](char c) { return c == ' ' || c == '\t' || c == '"'; });
        return s;
    };
    return std::any_of(a.lines.begin(), a.lines.end(), [&](const Line& x) {
        return std::any_of(b.lines.begin(), b.lines.end(),
                           [&](const Line& y) { return x.key == y.key && plain(x.raw) == plain(y.raw); });
    });
}

Text split(std::string_view input) {
    Text t;
    std::vector<std::string> above;
    std::size_t pos = 0;
    while (pos < input.size()) {
        const std::size_t nl = input.find('\n', pos);
        std::string raw(input.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos));
        pos = nl == std::string_view::npos ? input.size() : nl + 1;
        if (!raw.empty() && raw.back() == '\r')
            raw.pop_back();
        const std::string_view s = trim(raw);
        if (s.empty() || s.front() == '#' || s.front() == ';') {
            above.push_back(std::move(raw));
            continue;
        }
        Line line;
        line.above = std::move(above);
        above.clear();
        line.raw = std::move(raw);
        const std::string_view body = trim(line.raw);
        if (body.front() == '[') {
            // What a blank line sets apart from the header is not about this section.
            const auto blank = std::find_if(line.above.rbegin(), line.above.rend(), isBlank).base();
            std::vector<std::string> before(line.above.begin(), blank);
            line.above.erase(line.above.begin(), blank);
            const std::vector<std::string> w = text::splitWords(body.substr(1, body.size() - 2));
            Section sec;
            sec.kind = w.empty() ? std::string() : lower(w[0]);
            sec.name = w.size() > 1 ? w[1] : std::string();
            sec.header = std::move(line);
            sec.apart = !before.empty() || t.sections.empty();
            (t.sections.empty() ? t.head : t.sections.back().trailer) = std::move(before);
            t.sections.push_back(std::move(sec));
        } else {
            line.key = lower(trim(body.substr(0, body.find('='))));
            if (line.key == "seed")
                line.key = "seeds";
            if (t.sections.empty())
                t.sections.push_back({});
            t.sections.back().lines.push_back(std::move(line));
        }
    }
    t.tail = std::move(above);
    return t;
}

/// The canonical lines of a project: what writeProject() would write, section by section.
Text canonical(const Project& p) {
    return split(writeProject(p));
}

std::string valueOf(const Line& l) {
    return std::string(trim(std::string_view(l.raw).substr(l.raw.find('=') + 1)));
}

/// The line as the canonical form writes it, found by reading the line alone. Two lines that mean the same
/// give the same text.
std::string meaning(const std::string& kind, const Line& l) {
    std::string doc = "[" + kind + (kind == "project" ? "]\n" : " x]\n");
    doc += l.raw + "\n";
    if (kind == "test" && l.key != "top")
        doc += "top = t\n";
    const ParseResult r = parseProject(doc);
    if (!r.ok())
        return l.raw;
    const Text t = canonical(r.project);
    for (const Section& s : t.sections)
        for (const Line& k : s.lines)
            if (s.kind == kind && k.key == l.key)
                return l.key + "=" + valueOf(k);
    return l.key + "="; // a default value: not written by the canonical form
}

/// What identifies a `file` line whatever its options are.
std::string pathOf(const Line& l) {
    const std::vector<std::string> w = text::splitWords(valueOf(l));
    return w.empty() ? std::string() : w[0];
}

/// Keys of which only one value counts, however many lines give one (`seeds` adds up over its lines).
bool isSingle(const std::string& key) {
    static const std::set<std::string> kSingle = {
        "name",           "vhdl",      "library_root",  "jobs", "timeout",  "wave",  "coverage",
        "coverage_kinds", "path",      "top",           "do",   "commands", "seeds", "seed_generic",
        "expect",         "stop_time", "regression_dir"};
    return kSingle.count(key) != 0;
}

using Values = std::map<std::string, std::vector<std::string>>;

Values valuesOf(const Section& canonicalSection) {
    Values v;
    for (const Line& l : canonicalSection.lines)
        v[l.key].push_back(l.raw);
    return v;
}

void append(std::vector<std::string>& to, const std::vector<std::string>& more) {
    to.insert(to.end(), more.begin(), more.end());
}

bool hasComment(const std::vector<std::string>& lines) {
    return std::any_of(lines.begin(), lines.end(), [](const std::string& s) { return !isBlank(s); });
}

/// The new canonical lines written into the lines of the user. `before` is the canonical form of the old
/// text: the lines of a key with the same values as before are not touched at all.
void updateSection(Section& old, const Section& now, const Section& before) {
    const std::string& kind = now.kind;
    const Values wasValues = valuesOf(before), nowValues = valuesOf(now);
    const auto changed = [&](const std::string& key) {
        const auto a = wasValues.find(key), b = nowValues.find(key);
        const bool noA = a == wasValues.end(), noB = b == nowValues.end();
        return noA || noB ? noA != noB : a->second != b->second;
    };
    std::vector<Line> lines; // the new lines of the keys that changed
    std::vector<std::string> oldMeaning, newMeaning;
    for (const Line& l : old.lines)
        oldMeaning.push_back(changed(l.key) ? meaning(kind, l) : std::string());
    for (const Line& l : now.lines)
        if (changed(l.key)) {
            lines.push_back(l);
            newMeaning.push_back(l.key + "=" + valueOf(l));
        }

    // match[i]: the old line that new line i continues, -1 for a line that is really new.
    std::vector<int> match(lines.size(), -1);
    std::vector<bool> used(old.lines.size(), false);
    const auto take = [&](auto same) {
        for (std::size_t i = 0; i < lines.size(); ++i)
            for (std::size_t k = 0; match[i] < 0 && k < old.lines.size(); ++k)
                if (!used[k] && old.lines[k].key == lines[i].key && same(i, k)) {
                    match[i] = static_cast<int>(k);
                    used[k] = true;
                }
    };
    take([&](std::size_t i, std::size_t k) { return oldMeaning[k] == newMeaning[i]; });
    take([&](std::size_t i, std::size_t k) {
        return lines[i].key == "file" && pathOf(lines[i]) == pathOf(old.lines[k]);
    });
    // The same file seen from another folder ("save as" elsewhere), or moved to another one.
    take([&](std::size_t i, std::size_t k) {
        const auto nameOf = [](const Line& l) {
            const std::string p = pathOf(l);
            return p.substr(p.find_last_of("/\\") + 1);
        };
        return lines[i].key == "file" && nameOf(lines[i]) == nameOf(old.lines[k]);
    });
    // `generic = N=1` changed to `generic = N=2` is the same line.
    take([&](std::size_t i, std::size_t k) {
        if (lines[i].key != "generic" && lines[i].key != "map")
            return false;
        const std::string a = valueOf(lines[i]), b = valueOf(old.lines[k]);
        const auto cut = [](const std::string& s) { return s.substr(0, s.find_first_of("= ")); };
        return cut(a) == cut(b);
    });
    take([&](std::size_t i, std::size_t) { return lines[i].key != "file"; });

    // Keys that repeat keep their new order: their lines are written where the lines of that key were.
    std::map<std::string, std::vector<Line>> byKey;
    std::vector<std::string> keyOrder;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        Line l = lines[i];
        l.above.clear();
        if (match[i] >= 0) {
            const Line& was = old.lines[static_cast<std::size_t>(match[i])];
            if (isSingle(l.key)) { // several lines become one: it gets all their comments
                for (const Line& o : old.lines)
                    if (o.key == l.key)
                        append(l.above, o.above);
            } else {
                l.above = was.above;
            }
            if (oldMeaning[static_cast<std::size_t>(match[i])] == newMeaning[i])
                l.raw = was.raw;
            else
                l.raw = was.raw.substr(0, was.raw.find_first_not_of(" \t")) + l.raw;
        }
        if (byKey.find(l.key) == byKey.end())
            keyOrder.push_back(l.key);
        byKey[l.key].push_back(std::move(l));
    }

    std::vector<Line> out;
    std::map<std::string, std::size_t> next;
    std::map<std::string, std::size_t> left; // old lines of the key still to come
    for (const Line& l : old.lines)
        ++left[l.key];
    std::vector<std::string> orphan; // comments above a line that goes, kept when set apart
    const auto put = [&](Line l) {
        l.above.insert(l.above.begin(), orphan.begin(), orphan.end());
        orphan.clear();
        out.push_back(std::move(l));
    };
    for (std::size_t k = 0; k < old.lines.size(); ++k) {
        const std::string& key = old.lines[k].key;
        if (!changed(key)) {
            put(old.lines[k]);
            continue;
        }
        const std::vector<Line>& fresh = byKey[key];
        std::size_t& n = next[key];
        --left[key];
        if (!used[k] && (fresh.empty() || !isSingle(key))) {
            // The line goes, with the comment directly above it; what a blank line sets apart stays.
            std::vector<std::string> keep = old.lines[k].above;
            while (!keep.empty() && !isBlank(keep.back()))
                keep.pop_back();
            if (hasComment(keep))
                append(orphan, keep);
        }
        if (used[k] && n < fresh.size())
            put(fresh[n++]);
        while (left[key] == 0 && n < fresh.size())
            put(fresh[n++]); // new lines go after the last one of their key
    }
    for (const std::string& key : keyOrder) // keys that were not there at all
        for (std::size_t& n = next[key]; n < byKey[key].size(); ++n)
            put(byKey[key][n]);
    old.trailer.insert(old.trailer.begin(), orphan.begin(), orphan.end());
    old.lines = std::move(out);
}

/// Several [project] sections made one, with the comments of all of them.
void joinProjectSections(Text& t) {
    std::size_t first = t.sections.size();
    for (std::size_t k = 0; k < t.sections.size(); ++k) {
        if (t.sections[k].kind != "project")
            continue;
        if (first == t.sections.size()) {
            first = k;
            continue;
        }
        Section& to = t.sections[first];
        Section from = std::move(t.sections[k]);
        t.sections.erase(t.sections.begin() + static_cast<std::ptrdiff_t>(k));
        append(t.sections[k - 1].trailer, from.header.above);
        if (k - 1 == first && !from.lines.empty()) {
            std::vector<std::string>& above = from.lines.front().above;
            above.insert(above.begin(), to.trailer.begin(), to.trailer.end());
            to.trailer.clear();
        }
        to.lines.insert(to.lines.end(), from.lines.begin(), from.lines.end());
        append(t.sections[k - 1].trailer, from.trailer);
        --k;
    }
}

/// The section goes, with the comments directly after its last line; what a blank line sets apart from it
/// stays in the text.
void keepTrailer(Text& t, std::size_t k) {
    std::vector<std::string>& mine = t.sections[k].trailer;
    mine.erase(mine.begin(), std::find_if(mine.begin(), mine.end(), isBlank));
    std::vector<std::string>& to = k == 0 ? t.head : t.sections[k - 1].trailer;
    if (!hasComment(mine))
        return;
    if (to.empty() ? k == 0 : isBlank(to.back()))
        mine.erase(mine.begin());
    append(to, mine);
    mine.clear();
}

} // namespace

std::string updateProjectText(std::string_view original, const Project& project, bool* rewritten) {
    if (rewritten != nullptr)
        *rewritten = false;
    const std::string plain = writeProject(project);
    if (trim(original).empty())
        return plain;
    const auto giveUp = [&] {
        if (rewritten != nullptr)
            *rewritten = true;
        return plain;
    };
    const ParseResult parsed = parseProject(original);
    if (!parsed.ok())
        return giveUp();
    if (writeProject(parsed.project) == plain)
        return std::string(original);

    const bool crlf = original.find("\r\n") != std::string_view::npos;
    const bool bom = text::startsWith(original, "\xEF\xBB\xBF");
    Text was = split(bom ? original.substr(3) : original);
    const Text before = canonical(parsed.project);
    Text now = canonical(project);
    const auto oldForm = [&before](const Section& s) -> const Section& {
        return *std::find_if(before.sections.begin(), before.sections.end(), [&](const Section& b) {
            return b.kind == s.kind && lower(b.name) == lower(s.name);
        });
    };
    // The canonical form always has a [project] section, the first one.
    const bool sameSettings = valuesOf(now.sections[0]) == valuesOf(before.sections[0]);
    if (sameSettings)
        now.sections.erase(now.sections.begin()); // whatever the file has of it stays
    else
        joinProjectSections(was);

    // Sections by kind and name; what is left over in the same number and alike was renamed.
    std::vector<int> match(now.sections.size(), -1);
    std::vector<bool> used(was.sections.size(), false);
    for (const bool byName : {true, false}) {
        for (std::size_t i = 0; i < now.sections.size(); ++i) {
            const Section& n = now.sections[i];
            const auto open = [&](const std::vector<Section>& all, auto taken) {
                std::size_t c = 0;
                for (std::size_t k = 0; k < all.size(); ++k)
                    c += all[k].kind == n.kind && !taken(k) ? 1U : 0U;
                return c;
            };
            if (match[i] >= 0)
                continue;
            if (!byName && open(now.sections, [&](std::size_t k) { return match[k] >= 0; }) !=
                               open(was.sections, [&](std::size_t k) { return bool(used[k]); }))
                continue;
            for (std::size_t k = 0; match[i] < 0 && k < was.sections.size(); ++k)
                if (!used[k] && was.sections[k].kind == n.kind &&
                    (byName ? lower(was.sections[k].name) == lower(n.name) : related(was.sections[k], n))) {
                    match[i] = static_cast<int>(k);
                    used[k] = true;
                }
        }
    }

    for (std::size_t k = was.sections.size(); k-- > 0;)
        if (!used[k] && !(sameSettings && was.sections[k].kind == "project"))
            keepTrailer(was, k);

    std::vector<Section> out;
    std::vector<int> slots; // position in the file per section
    for (std::size_t k = 0; sameSettings && k < was.sections.size(); ++k)
        if (was.sections[k].kind == "project") {
            out.push_back(was.sections[k]);
            slots.push_back(static_cast<int>(k));
        }
    for (std::size_t i = 0; i < now.sections.size(); ++i) {
        const Section& n = now.sections[i];
        if (match[i] < 0) {
            Section fresh = n;
            fresh.header.above.clear();
            fresh.trailer.clear();
            if (n.kind == "project") // only what is not the default
                std::erase_if(fresh.lines, [&](const Line& l) {
                    return l.key == "vhdl" && project.settings.vhdl == Settings{}.vhdl;
                });
            out.push_back(std::move(fresh));
            slots.push_back(n.kind == "project" ? -1 : static_cast<int>(was.sections.size() + i));
            continue;
        }
        Section s = was.sections[static_cast<std::size_t>(match[i])];
        updateSection(s, n, oldForm(s));
        if (s.name != n.name)
            s.header.raw = n.header.raw;
        out.push_back(std::move(s));
        slots.push_back(match[i]);
    }

    // Sections keep the order of the file unless the project has another one within a kind.
    std::vector<int> order(out.size());
    for (const char* kind : {"project", "library", "test"}) {
        std::vector<std::size_t> mine;
        std::vector<int> places;
        for (std::size_t i = 0; i < out.size(); ++i)
            if (out[i].kind == kind) {
                mine.push_back(i);
                places.push_back(slots[i]);
            }
        std::sort(places.begin(), places.end());
        for (std::size_t k = 0; k < mine.size(); ++k)
            order[mine[k]] = places[k];
    }
    std::vector<std::size_t> index(out.size());
    for (std::size_t i = 0; i < index.size(); ++i)
        index[i] = i;
    std::stable_sort(index.begin(), index.end(),
                     [&](std::size_t a, std::size_t b) { return order[a] < order[b]; });

    std::vector<std::string> lines = was.head;
    const auto endsBlank = [&lines] { return !lines.empty() && isBlank(lines.back()); };
    for (const std::size_t i : index) {
        const Section& s = out[i];
        if (s.apart && !lines.empty() && !endsBlank())
            lines.emplace_back();
        append(lines, s.header.above);
        lines.push_back(s.header.raw);
        for (const Line& l : s.lines) {
            append(lines, l.above);
            lines.push_back(l.raw);
        }
        append(lines, s.trailer);
    }
    if ((index.empty() || !out[index.back()].trailer.empty()) &&
        (was.tail.empty() || isBlank(was.tail.front())))
        while (endsBlank())
            lines.pop_back();
    append(lines, was.tail);

    std::string result;
    for (const std::string& l : lines)
        result += l + (crlf ? "\r\n" : "\n");
    const ParseResult check = parseProject(result);
    if (!check.ok() || writeProject(check.project) != plain)
        return giveUp();
    return bom ? "\xEF\xBB\xBF" + result : result;
}

} // namespace lvd::tools::proj
