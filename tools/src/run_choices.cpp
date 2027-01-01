// SPDX-License-Identifier: GPL-3.0-or-later
#include "run_choices.hpp"

#include "compile_plan.hpp"
#include "text_util.hpp"
#include "translate.hpp"

#include <algorithm>
#include <set>
#include <utility>

namespace lvd::tools {

namespace {

constexpr std::pair<SdfChoice::Corner, const char*> kCorners[] = {{SdfChoice::Corner::Min, "-sdfmin"},
                                                                  {SdfChoice::Corner::Typ, "-sdftyp"},
                                                                  {SdfChoice::Corner::Max, "-sdfmax"}};

/// A command line of Windows holds 32767 characters; nvc gets some more words than vcom or vlog.
constexpr std::size_t kFilesPerCommand = 20000;

void add(std::vector<std::string>& out, std::initializer_list<std::string> words) {
    out.insert(out.end(), words);
}

void addAll(std::vector<std::string>& out, const std::vector<std::string>& words) {
    out.insert(out.end(), words.begin(), words.end());
}

/// `-option=value` as the two words it stands for, when the option takes one value.
std::vector<std::string> splitInline(const std::vector<std::string>& group) {
    const std::string& word = group.front();
    const std::size_t eq = word.find('=');
    if (group.size() != 1 || eq == std::string::npos || word.front() != '-')
        return group;
    const std::vector<std::string> two = {word.substr(0, eq), word.substr(eq + 1)};
    return optionGroups("vsim", two).size() == 1 ? two : group;
}

} // namespace

std::vector<std::string> vsimWords(const SimChoices& c) {
    std::vector<std::string> out;
    for (const std::string& l : c.searchLibraries)
        add(out, {"-L", l});
    if (c.coverage) {
        add(out, {"-coverage"});
        if (!c.coverageKinds.empty())
            add(out, {"-lvdcover", c.coverageKinds});
        if (!c.coverageFile.empty())
            add(out, {"-lvdcoverfile", c.coverageFile});
    }
    for (const SdfChoice& s : c.sdf)
        for (const auto& [corner, option] : kCorners)
            if (corner == s.corner)
                add(out, {option, s.instance.empty() ? s.file : s.instance + "=" + s.file});
    if (c.noTimingChecks)
        add(out, {"+notimingchecks"});
    if (c.recordMemories)
        add(out, {"-lvdarrays"});
    if (c.recordAll)
        add(out, {"-lvdlog", "all"});
    for (const auto& [name, value] : c.generics)
        add(out, {"-g" + name + "=" + value});
    if (!c.startup.empty())
        add(out, {"-do", c.startup});
    addAll(out, c.extra);
    addAll(out, c.plusargs);
    // The library of a unit ends at the first dot, so a library with a dot in its name has to be given apart.
    const bool apart = c.library.empty() || c.library.find('.') != std::string::npos;
    if (apart)
        add(out, {"-lib", c.library});
    for (const std::string& t : c.tops)
        add(out, {apart || !parseDesignUnit(t).library.empty() ? t : c.library + "." + t});
    return out;
}

SimChoices simChoices(const std::vector<std::string>& words) {
    SimChoices c;
    std::string lib;
    std::vector<std::string> units;
    std::set<std::string> seen;
    std::set<std::string> apart; // generics in `extra`: the last value counts, so later ones follow there
    for (const std::vector<std::string>& given : optionGroups("vsim", words)) {
        if (given.front().empty()) { // vsim says what is wrong with it
            addAll(c.extra, given);
            continue;
        }
        const std::vector<std::string> g = splitInline(given);
        const std::string& name = g.front();
        const bool value = g.size() == 2;
        // vsim takes the first one of these; an empty value has no field.
        const auto field = [&](const char* option, std::string& to) {
            if (name != option || !value)
                return false;
            if (seen.insert(name).second && !g[1].empty())
                to = g[1];
            else
                addAll(c.extra, given);
            return true;
        };
        const auto corner = std::find_if(std::begin(kCorners), std::end(kCorners),
                                         [&](const auto& k) { return name == k.second; });
        if (name == "-L" && value) {
            c.searchLibraries.push_back(g[1]);
        } else if ((name == "-lib" || name == "-work") && value) { // -lib counts more, in any order
            if (seen.count("-lib") == 0 && seen.insert(name).second)
                lib = g[1];
        } else if (name == "-coverage") {
            c.coverage = true;
        } else if (field("-lvdcover", c.coverageKinds) || field("-lvdcoverfile", c.coverageFile) ||
                   field("-do", c.startup)) {
        } else if (corner != std::end(kCorners) && value) {
            // As nvc reads it: what is before the first = is the instance.
            SdfChoice s;
            s.corner = corner->first;
            const std::size_t eq = g[1].find('=');
            s.instance = eq == std::string::npos ? std::string() : g[1].substr(0, eq);
            s.file = eq == std::string::npos ? g[1] : g[1].substr(eq + 1);
            // Their order counts: after one that does not fit into the fields all others stay with it.
            if (s.file.empty() || eq == 0 || seen.count("-sdf") != 0) {
                seen.insert("-sdf");
                addAll(c.extra, given);
            } else {
                c.sdf.push_back(std::move(s));
            }
        } else if (name == "+notimingchecks") {
            c.noTimingChecks = true;
        } else if (name == "-lvdarrays") {
            c.recordMemories = true;
        } else if (name == "-lvdlog" && value && seen.insert(name).second && text::lower(g[1]) == "all") {
            c.recordAll = true;
        } else if (name.rfind("-g", 0) == 0 && name != "-gui") {
            const std::string text = value ? g[1] : name.substr(2);
            const std::size_t eq = text.find('=');
            // An empty value cannot be shown as one: an empty field means the default. The order of patterns
            // (u.*.N) counts, also among those of -G.
            const std::string generic = text::lower(text.substr(0, eq));
            if (eq == std::string::npos || eq == 0 || genericValue(text.substr(eq + 1)).empty() ||
                generic.find('*') != std::string::npos || apart.count(generic) != 0) {
                apart.insert(generic);
                addAll(c.extra, given);
            } else {
                c.generics.emplace_back(text.substr(0, eq), text.substr(eq + 1));
            }
        } else if (isDesignPlusarg(name)) {
            c.plusargs.push_back(name);
        } else if (given.size() == 1 && name.front() != '-' && name.front() != '+') {
            units.push_back(name);
        } else if (name != "-gui") {
            addAll(c.extra, given);
        }
    }
    if (!c.coverage) { // without effect, but not lost
        if (!c.coverageFile.empty())
            c.extra.insert(c.extra.begin(), {"-lvdcoverfile", std::exchange(c.coverageFile, {})});
        if (!c.coverageKinds.empty())
            c.extra.insert(c.extra.begin(), {"-lvdcover", std::exchange(c.coverageKinds, {})});
    }
    // As vsim: the library of the first unit, else -lib, is the one of all units that name none.
    const std::string first = units.empty() ? std::string() : parseDesignUnit(units.front()).library;
    c.library = !first.empty() ? first : seen.count("-lib") + seen.count("-work") != 0 ? lib : c.library;
    for (const std::string& u : units) {
        const DesignUnitName n = parseDesignUnit(u);
        const std::string plain = n.library.empty() && u.front() != '.' ? u : u.substr(n.library.size() + 1);
        const bool own = !n.library.empty() && n.library != c.library;
        c.tops.push_back(own || n.unit.empty() || !parseDesignUnit(plain).library.empty() ? u : plain);
    }
    return c;
}

std::string compileProblem(const CompileChoices& c) {
    if (c.files.empty())
        return "no source files";
    if (c.library.empty())
        return "no library";
    // vlog joins several values with '+', so one value cannot contain it.
    for (const std::string& d : c.defines)
        if (d.find('+') != std::string::npos)
            return "a define cannot contain '+': " + d;
    for (const std::string& d : c.incdirs)
        if (d.find('+') != std::string::npos)
            return "an include folder cannot contain '+': " + d;
    return {};
}

std::vector<ToolCommand> compileCommands(const CompileChoices& c) {
    using proj::Language;
    std::vector<ToolCommand> out;
    std::optional<Language> last;
    std::size_t length = 0;
    for (const std::string& f : c.files) {
        Language lang = proj::languageOf(f);
        if (lang == Language::Verilog && c.allSystemVerilog)
            lang = Language::SystemVerilog;
        if (!last || *last != lang || (length + f.size() > kFilesPerCommand && !c.singleUnit)) {
            last = lang;
            length = 0;
            ToolCommand cmd;
            cmd.tool = lang == Language::Vhdl ? "vcom" : "vlog";
            std::vector<std::string>& w = cmd.words;
            add(w, {"-work", c.library});
            for (const std::string& l : c.searchLibraries)
                add(w, {"-L", l});
            if (lang == Language::Vhdl) {
                add(w, {c.vhdlStd == "93"   ? "-93"
                        : c.vhdlStd == "02" ? "-2002"
                        : c.vhdlStd == "19" ? "-2019"
                                            : "-2008"});
                if (c.relaxed)
                    add(w, {"-explicit"});
                if (c.checkSynthesis)
                    add(w, {"-check_synthesis"});
                if (c.psl)
                    add(w, {"-lvdpsl"});
                addAll(w, c.extraVcom);
            } else {
                if (lang == Language::SystemVerilog)
                    add(w, {"-sv"});
                if (c.singleUnit)
                    add(w, {"-mfcu"});
                for (const std::string& d : c.defines)
                    add(w, {"+define+" + d});
                for (const std::string& d : c.incdirs)
                    add(w, {"+incdir+" + d});
                addAll(w, c.extraVlog);
            }
            out.push_back(std::move(cmd));
        }
        length += f.size() + 3;
        out.back().words.push_back(f);
        out.back().files.push_back(f);
    }
    return out;
}

std::vector<std::string>
sortedForCompile(const std::vector<std::string>& files,
                 const std::function<std::optional<std::string>(const std::string&)>& readFile) {
    proj::Project p;
    p.libraries.push_back({});
    p.libraries.back().name = "work";
    std::vector<scan::ScanResult> scans;
    for (const std::string& f : files) {
        proj::SourceFile s;
        s.path = f;
        const std::string text = readFile(f).value_or("");
        scans.push_back(s.isVerilog() ? scan::scanVerilog(text) : scan::scanVhdl(text));
        p.libraries.back().files.push_back(std::move(s));
    }
    build::Graph g = build::buildGraph(p, scans);
    std::vector<std::string> out;
    for (const int i : build::compileOrder(g))
        out.push_back(files[static_cast<std::size_t>(i)]);
    return out;
}

CompileChoices onlyFiles(CompileChoices c, const std::vector<std::string>& files) {
    std::erase_if(c.files, [&](const std::string& f) {
        return std::find(files.begin(), files.end(), f) == files.end();
    });
    return c;
}

} // namespace lvd::tools
