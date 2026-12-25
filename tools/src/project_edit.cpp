// SPDX-License-Identifier: GPL-3.0-or-later
#include "project_edit.hpp"

#include "text_util.hpp"

#include <algorithm>
#include <map>
#include <optional>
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
    Line header;
    std::vector<Line> lines;
};

struct Text {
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
            const std::vector<std::string> w = text::splitWords(body.substr(1, body.size() - 2));
            Section sec;
            sec.kind = w.empty() ? std::string() : lower(w[0]);
            sec.name = w.size() > 1 ? w[1] : std::string();
            // What is separated from the header by a blank line ends the section before it.
            sec.header = std::move(line);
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

/// New canonical lines matched to the lines the user wrote.
void updateSection(Section& old, const Section& now) {
    const std::string& kind = now.kind;
    std::vector<std::string> oldMeaning, newMeaning;
    for (const Line& l : old.lines)
        oldMeaning.push_back(meaning(kind, l));
    for (const Line& l : now.lines)
        newMeaning.push_back(l.key + "=" + valueOf(l));

    // match[i]: the old line that new line i continues, -1 for a line that is really new.
    std::vector<int> match(now.lines.size(), -1);
    std::vector<bool> used(old.lines.size(), false);
    const auto take = [&](auto same) {
        for (std::size_t i = 0; i < now.lines.size(); ++i)
            for (std::size_t k = 0; match[i] < 0 && k < old.lines.size(); ++k)
                if (!used[k] && old.lines[k].key == now.lines[i].key && same(i, k)) {
                    match[i] = static_cast<int>(k);
                    used[k] = true;
                }
    };
    take([&](std::size_t i, std::size_t k) { return oldMeaning[k] == newMeaning[i]; });
    take([&](std::size_t i, std::size_t k) {
        return now.lines[i].key == "file" && pathOf(now.lines[i]) == pathOf(old.lines[k]);
    });
    // The same file seen from another folder ("save as" elsewhere), or moved to another one.
    take([&](std::size_t i, std::size_t k) {
        const auto nameOf = [](const Line& l) {
            const std::string p = pathOf(l);
            return p.substr(p.find_last_of("/\\") + 1);
        };
        return now.lines[i].key == "file" && nameOf(now.lines[i]) == nameOf(old.lines[k]);
    });
    // `generic = N=1` changed to `generic = N=2` is the same line.
    take([&](std::size_t i, std::size_t k) {
        if (now.lines[i].key != "generic" && now.lines[i].key != "map")
            return false;
        const std::string a = valueOf(now.lines[i]), b = valueOf(old.lines[k]);
        const auto cut = [](const std::string& s) { return s.substr(0, s.find_first_of("= ")); };
        return cut(a) == cut(b);
    });
    take([&](std::size_t i, std::size_t) { return now.lines[i].key != "file"; });

    // Keys that repeat keep their new order: their lines are written where the lines of that key were.
    std::map<std::string, std::vector<Line>> byKey;
    std::vector<std::string> keyOrder;
    for (std::size_t i = 0; i < now.lines.size(); ++i) {
        Line l = now.lines[i];
        l.above.clear();
        if (match[i] >= 0) {
            const Line& was = old.lines[static_cast<std::size_t>(match[i])];
            l.above = was.above;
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
    std::vector<std::string> orphan; // section comments above a line that goes, kept when set apart
    for (std::size_t k = 0; k < old.lines.size(); ++k) {
        const std::string& key = old.lines[k].key;
        std::vector<Line>& lines = byKey[key];
        std::size_t& n = next[key];
        --left[key];
        if (!used[k]) {
            // A setting written with its default value is no difference: keep it.
            if (oldMeaning[k] == key + "=" && lines.empty()) {
                out.push_back(old.lines[k]);
                continue;
            }
            // The line goes, with the comment directly above it; what a blank line sets apart stays.
            std::vector<std::string> keep = old.lines[k].above;
            while (!keep.empty() && !isBlank(keep.back()))
                keep.pop_back();
            if (std::any_of(keep.begin(), keep.end(), [](const std::string& s) { return !isBlank(s); }))
                orphan.insert(orphan.end(), keep.begin(), keep.end());
        }
        const auto put = [&] {
            Line l = lines[n++];
            if (!orphan.empty()) {
                l.above.insert(l.above.begin(), orphan.begin(), orphan.end());
                orphan.clear();
            }
            out.push_back(std::move(l));
        };
        if (used[k] && n < lines.size())
            put();
        while (left[key] == 0 && n < lines.size())
            put(); // new lines go after the last one of their key
    }
    for (const std::string& key : keyOrder) // keys that were not there at all
        for (std::size_t& n = next[key]; n < byKey[key].size(); ++n)
            out.push_back(byKey[key][n]);
    if (!orphan.empty() && !out.empty())
        out.front().above.insert(out.front().above.begin(), orphan.begin(), orphan.end());
    old.lines = std::move(out);
}

} // namespace

std::string updateProjectText(std::string_view original, const Project& project) {
    const std::string plain = writeProject(project);
    const bool crlf = original.find("\r\n") != std::string_view::npos;
    const bool bom = text::startsWith(original, "\xEF\xBB\xBF");
    if (trim(original).empty() || !parseProject(original).ok())
        return plain;

    Text was = split(bom ? original.substr(3) : original);
    const Text now = canonical(project);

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

    std::vector<Section> out;
    for (std::size_t i = 0; i < now.sections.size(); ++i) {
        const Section& n = now.sections[i];
        if (match[i] < 0) {
            Section fresh = n;
            fresh.header.above = {""};
            out.push_back(std::move(fresh));
            continue;
        }
        Section s = was.sections[static_cast<std::size_t>(match[i])];
        // The canonical form always writes the standard; a file that leaves the default out keeps it so.
        Section wanted = n;
        if (n.kind == "project" &&
            std::none_of(s.lines.begin(), s.lines.end(), [](const Line& l) { return l.key == "vhdl"; }) &&
            project.settings.vhdl == Settings{}.vhdl)
            std::erase_if(wanted.lines, [](const Line& l) { return l.key == "vhdl"; });
        updateSection(s, wanted);
        if (s.name != n.name)
            s.header.raw = n.header.raw;
        out.push_back(std::move(s));
    }

    // Sections keep the order of the file unless the project has another one within a kind.
    std::vector<std::size_t> slots; // position in the file per matched section
    for (std::size_t i = 0; i < out.size(); ++i)
        slots.push_back(match[i] >= 0 ? static_cast<std::size_t>(match[i]) : was.sections.size() + i);
    std::vector<std::size_t> order(out.size());
    for (const char* kind : {"project", "library", "test"}) {
        std::vector<std::size_t> mine, places;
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

    std::string result;
    const auto put = [&](const std::string& s) { result += s + (crlf ? "\r\n" : "\n"); };
    const auto putLine = [&](const Line& l) {
        for (const std::string& a : l.above)
            if (!(result.empty() && a.empty()))
                put(a);
        put(l.raw);
    };
    for (const std::size_t i : index) {
        putLine(out[i].header);
        for (const Line& l : out[i].lines)
            putLine(l);
    }
    for (const std::string& a : was.tail)
        put(a);

    const ParseResult check = parseProject(result);
    if (!check.ok() || writeProject(check.project) != plain)
        return plain;
    return bom ? "\xEF\xBB\xBF" + result : result;
}

} // namespace lvd::tools::proj
