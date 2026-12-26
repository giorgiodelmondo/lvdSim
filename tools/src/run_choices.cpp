// SPDX-License-Identifier: GPL-3.0-or-later
#include "run_choices.hpp"

#include "compile_plan.hpp"
#include "text_util.hpp"
#include "translate.hpp"

#include <algorithm>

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
    for (const auto& [name, value] : c.generics)
        add(out, {"-g" + name + "=" + value});
    addAll(out, c.extra);
    addAll(out, c.plusargs);
    if (!c.startup.empty())
        add(out, {"-do", c.startup});
    for (const std::string& t : c.tops)
        add(out, {c.library + "." + t});
    return out;
}

SimChoices simChoices(const std::vector<std::string>& words) {
    SimChoices c;
    std::string lib;
    for (const std::vector<std::string>& g : optionGroups("vsim", words)) {
        const std::string& name = g.front();
        const bool value = g.size() == 2;
        const auto corner = std::find_if(std::begin(kCorners), std::end(kCorners),
                                         [&](const auto& k) { return name == k.second; });
        const bool joinedGeneric = !value && name.size() > 2 && name.rfind("-g", 0) == 0 && name != "-gui" &&
                                   name.find('=') != std::string::npos;
        if (name == "-L" && value) {
            c.searchLibraries.push_back(g[1]);
        } else if (name == "-lib" && value) {
            lib = g[1];
        } else if (name == "-coverage") {
            c.coverage = true;
        } else if (name == "-lvdcover" && value) {
            c.coverageKinds = g[1];
        } else if (name == "-lvdcoverfile" && value) {
            c.coverageFile = g[1];
        } else if (corner != std::end(kCorners) && value) {
            // As nvc reads it: a path that starts with / up to the first = is the instance.
            SdfChoice s;
            s.corner = corner->first;
            const std::size_t eq = g[1].find('=');
            s.instance = eq == std::string::npos ? std::string() : g[1].substr(0, eq);
            s.file = eq == std::string::npos ? g[1] : g[1].substr(eq + 1);
            c.sdf.push_back(std::move(s));
        } else if (name == "+notimingchecks") {
            c.noTimingChecks = true;
        } else if (name == "-lvdarrays") {
            c.recordMemories = true;
        } else if (name == "-do" && value) {
            c.startup = g[1];
        } else if (joinedGeneric || (name == "-g" && value && g[1].find('=') != std::string::npos)) {
            const std::string text = joinedGeneric ? name.substr(2) : g[1];
            const std::size_t eq = text.find('=');
            c.generics.emplace_back(text.substr(0, eq), text.substr(eq + 1));
        } else if (isDesignPlusarg(name)) {
            c.plusargs.push_back(name);
        } else if (g.size() == 1 && name.front() != '-' && name.front() != '+') {
            const DesignUnitName u = parseDesignUnit(name);
            if (!u.library.empty())
                lib = u.library;
            c.tops.push_back(u.unit);
        } else if (name != "-gui") {
            addAll(c.extra, g);
        }
    }
    if (!lib.empty())
        c.library = lib;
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
