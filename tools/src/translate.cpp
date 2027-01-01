// SPDX-License-Identifier: GPL-3.0-or-later
#include "translate.hpp"

#include "coverage.hpp"
#include "text_util.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <regex>
#include <set>
#include <string>
#include <string_view>

namespace lvd::tools {

namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool startsWith(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::vector<std::string> splitOn(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while (pos <= s.size()) {
        const std::size_t e = s.find(sep, pos);
        const std::string part = s.substr(pos, e == std::string::npos ? std::string::npos : e - pos);
        if (!part.empty())
            out.push_back(part);
        if (e == std::string::npos)
            break;
        pos = e + 1;
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Option parsing

/// nargs value of an option whose value is joined to its name, as in -gWIDTH=8. The name must end in '*';
/// the option is recorded under the name without the '*' with the rest of the word as its value.
constexpr int kJoined = -1;

/// What an option does here.
enum class Use {
    Handled,   ///< translated or acted on
    AlreadySo, ///< asks for what happens anyway (no banner, full visibility of signals): silent
    NoEffect,  ///< accepted so that existing scripts run, but nothing changes: named in one warning
};

/// A known option. A name ending in '*' matches any option with that prefix (for example "-voptargs=*");
/// exact names are tried first.
struct OptSpec {
    const char* name;
    int nargs;
    Use use;
    const char* nvc = nullptr;  ///< Handled: the nvc option it stands for, when that is all there is to do
    const char* help = nullptr; ///< for -help; the argument, if any, comes first: "<lib>  compile into ..."
};

struct Option {
    std::string name;
    std::vector<std::string> values;
};

struct Parsed {
    std::vector<Option> options;
    std::vector<std::string> positional;
    std::vector<std::size_t> positionalAt; ///< where they were in the arguments
    std::vector<std::string> nvcOptions;   ///< from OptSpec::nvc, in the order given, each once

    const Option* find(const std::string& name) const {
        for (const Option& o : options)
            if (o.name == name)
                return &o;
        return nullptr;
    }
    bool has(const std::string& name) const { return find(name) != nullptr; }
    std::string value(const std::string& name, const std::string& fallback = {}) const {
        const Option* o = find(name);
        return (o != nullptr && !o->values.empty()) ? o->values.front() : fallback;
    }
    std::vector<std::string> allValues(const std::string& name) const {
        std::vector<std::string> v;
        for (const Option& o : options)
            if (o.name == name)
                v.insert(v.end(), o.values.begin(), o.values.end());
        return v;
    }
};

bool looksLikeOption(const std::string& a) {
    return a.size() > 1 && a[0] == '-';
}

/// The spellings of the VHDL editions: options of vcom (with a dash) and values of LVDSIM_STD.
struct Edition {
    const char* spelling;
    const char* nvc; ///< value of nvc's --std
};

const Edition* findEdition(const std::string& spelling) {
    static const Edition t[] = {
        {"87", "93"},
        {"1987", "93"},
        {"93", "93"},
        {"1993", "93"},
        {"00", "00"},
        {"2000", "00"},
        {"02", "02"},
        {"2002", "02"},
        {"08", "08"},
        {"2008", "08"},
        {"19", "19"},
        {"2019", "19"},
        // One digit: LVDSIM_STD only, there are no such options.
        {"0", "00"},
        {"2", "02"},
        {"8", "08"},
    };
    for (const Edition& e : t)
        if (spelling == e.spelling)
            return &e;
    return nullptr;
}

bool isVhdl87(const std::string& spelling) {
    return spelling == "87" || spelling == "1987";
}

constexpr const char* kNoVhdl87 = "VHDL-87 is not available, using VHDL-93";

const OptSpec* findSpec(const std::vector<OptSpec>& specs, const std::string& a) {
    for (const OptSpec& s : specs)
        if (a == s.name)
            return &s;
    for (const OptSpec& s : specs) {
        const std::string n = s.name;
        if (!n.empty() && n.back() == '*' && startsWith(a, n.substr(0, n.size() - 1)))
            return &s;
    }
    return nullptr;
}

void unsupported(const std::string& what, const Context& ctx, bool strict, Plan& plan,
                 const std::string& hint = {}) {
    const std::string msg = "(lvdsim) " + what + " is not supported";
    if (strict || ctx.strict) {
        if (plan.error.empty())
            plan.error = msg + " (strict mode)" + hint;
    } else {
        plan.warnings.push_back(msg + " and is ignored" + hint);
    }
}

void addOnce(std::vector<std::string>& list, const std::string& text) {
    if (std::find(list.begin(), list.end(), text) == list.end())
        list.push_back(text);
}

// Plus arguments that are not in the table are not supported, or, when `plusargs` is given (vsim), arguments
// for the design, which are collected there as they are.
Parsed parseArgs(const std::vector<std::string>& in, const std::vector<OptSpec>& specs, const Context& ctx,
                 bool strict, Plan& plan, std::vector<std::string>* plusargs = nullptr) {
    Parsed out;
    std::vector<std::string> noEffect;
    for (std::size_t i = 0; i < in.size() && plan.error.empty(); ++i) {
        const std::string& a = in[i];

        const bool plus = a.size() > 1 && a[0] == '+';
        if (plus && findSpec(specs, a) == nullptr) { // '+' options of the table go through the code below
            if (plusargs != nullptr)
                plusargs->push_back(a);
            else if (startsWith(a, "+define+"))
                out.options.push_back({"+define", splitOn(a.substr(8), '+')});
            else if (startsWith(a, "+incdir+"))
                out.options.push_back({"+incdir", splitOn(a.substr(8), '+')});
            else
                unsupported("option '" + a + "'", ctx, strict, plan);
            continue;
        }

        if (!plus && !looksLikeOption(a)) {
            out.positional.push_back(a);
            out.positionalAt.push_back(i);
            continue;
        }

        const OptSpec* spec = findSpec(specs, a);
        std::string inlineValue;
        bool hasInline = false;
        if (spec == nullptr) { // -opt=value for options that take one argument
            const std::size_t eq = a.find('=');
            if (eq != std::string::npos) {
                const OptSpec* s = findSpec(specs, a.substr(0, eq));
                if (s != nullptr && s->nargs == 1) {
                    spec = s;
                    inlineValue = a.substr(eq + 1);
                    hasInline = true;
                }
            }
        }
        if (spec == nullptr) {
            // A number stands for a VHDL edition where there are such options (vcom).
            const bool edition =
                std::isdigit(static_cast<unsigned char>(a[1])) != 0 && findSpec(specs, "-93") != nullptr;
            unsupported("option '" + a + "'", ctx, strict, plan,
                        edition ? "; the VHDL editions are -87 (compiled as -93), -93, -2000, -2002, -2008 "
                                  "and -2019"
                                : "");
            continue;
        }

        Option opt;
        opt.name = hasInline ? a.substr(0, a.find('=')) : a;
        if (spec->nargs == kJoined) {
            const std::string prefix(spec->name, std::char_traits<char>::length(spec->name) - 1);
            opt.name = prefix;
            opt.values.push_back(a.substr(prefix.size()));
        } else if (hasInline) {
            opt.values.push_back(inlineValue);
        } else {
            for (int k = 0; k < spec->nargs; ++k) {
                if (i + 1 >= in.size()) {
                    plan.error = "option " + a + " requires an argument";
                    break;
                }
                opt.values.push_back(in[++i]);
            }
        }
        if (spec->use == Use::NoEffect)
            addOnce(noEffect, hasInline ? opt.name : a);
        if (spec->use == Use::Handled) {
            if (spec->nvc != nullptr)
                addOnce(out.nvcOptions, spec->nvc);
            out.options.push_back(std::move(opt));
        }
    }
    if (!noEffect.empty()) {
        std::string names;
        for (const std::string& n : noEffect)
            names += (names.empty() ? "" : " ") + n;
        plan.warnings.push_back("(lvdsim) accepted without effect: " + names);
    }
    return out;
}

// -strict is ours: it turns unsupported options into errors.
bool takeStrict(std::vector<std::string>& args) {
    const auto it = std::remove(args.begin(), args.end(), "-strict");
    const bool found = it != args.end();
    args.erase(it, args.end());
    return found;
}

// +cover and +cover=<letters> of vcom and vlog. nvc chooses what to collect when the design is elaborated,
// not when it is compiled, so nothing is recorded here; the note says where the choice is made instead.
void noteCompileCoverage(const Parsed& p, Plan& plan) {
    if (!p.has("+cover") && !p.has("+cover="))
        return;
    const std::vector<std::string> letters = p.allValues("+cover=");
    std::string hint = "vsim -coverage";
    if (!letters.empty() && !letters.back().empty())
        hint += " -lvdcover " + letters.back();
    plan.message += "** Note: (lvdsim) +cover is accepted, but nvc selects coverage when the design is "
                    "elaborated, not when it is compiled; nothing is recorded now. Use: " +
                    hint + '\n';
}

// +notimingchecks of vcom and vlog: timing checks are switched off for the whole design by vsim.
void noteTimingChecks(const Parsed& p, Plan& plan) {
    if (p.has("+notimingchecks"))
        plan.message +=
            "** Note: (lvdsim) +notimingchecks is accepted, but timing checks are switched off when "
            "the design is elaborated, not when it is compiled. Use: vsim +notimingchecks\n";
}

// ---------------------------------------------------------------------------------------------
// Option tables

const std::vector<OptSpec>& vlibOptions() {
    static const std::vector<OptSpec> t = {
        {"-type", 1, Use::AlreadySo},
        {"-unix", 0, Use::AlreadySo},
        {"-dos", 0, Use::AlreadySo},
        {"-short", 0, Use::AlreadySo},
    };
    return t;
}

const std::vector<OptSpec>& vmapOptions() {
    static const std::vector<OptSpec> t = {
        {"-del", 0, Use::Handled, nullptr, "remove the mappings of the names given"},
        {"-c", 0, Use::NoEffect},
        {"-inifile", 1, Use::NoEffect},
    };
    return t;
}

const std::vector<OptSpec>& vdirOptions() {
    static const std::vector<OptSpec> t = {
        {"-lib", 1, Use::Handled, nullptr, "<lib>  library to list (default work)"},
        {"-l", 0, Use::NoEffect},
        {"-r", 0, Use::NoEffect},
        {"-all", 0, Use::AlreadySo},
    };
    return t;
}

const std::vector<OptSpec>& vdelOptions() {
    static const std::vector<OptSpec> t = {
        {"-all", 0, Use::Handled, nullptr, "delete the whole library, directory included"},
        {"-lib", 1, Use::Handled, nullptr, "<lib>  library to delete (default work)"},
        {"-verbose", 0, Use::AlreadySo},
    };
    return t;
}

const std::vector<OptSpec>& vcomOptions() {
    static const std::vector<OptSpec> t = {
        {"-work", 1, Use::Handled, nullptr, "<lib>  library to compile into (default work)"},
        {"-L", 1, Use::Handled, nullptr, "<lib>  make another library visible"},
        {"-f", 1, Use::Handled, nullptr, "<file>  read more arguments from a file"},
        {"-l", 1, Use::Handled, nullptr, "<file>  also write everything that is printed to a file"},
        {"-93", 0, Use::Handled, nullptr, "VHDL-1993 (also -1993)"},
        {"-1993", 0, Use::Handled},
        {"-2000", 0, Use::Handled, nullptr, "VHDL-2000 (also -00)"},
        {"-00", 0, Use::Handled},
        {"-2002", 0, Use::Handled, nullptr, "VHDL-2002 (also -02)"},
        {"-02", 0, Use::Handled},
        {"-2008", 0, Use::Handled, nullptr, "VHDL-2008 (also -08; the default)"},
        {"-08", 0, Use::Handled},
        {"-2019", 0, Use::Handled, nullptr, "VHDL-2019 (also -19)"},
        {"-19", 0, Use::Handled},
        {"-87", 0, Use::Handled, nullptr, "taken as -93, with a warning (also -1987)"},
        {"-1987", 0, Use::Handled},
        // Ambiguous operators resolve in favour of the explicitly declared one, which nvc does when relaxed.
        {"-explicit", 0, Use::Handled, "--relaxed",
         "an explicit operator hides an implicit one (older FPGA models)"},
        {"-check_synthesis", 0, Use::Handled, "--check-synthesis", "warn about common synthesis mistakes"},
        {"-lvdpsl", 0, Use::Handled, "--psl", "read PSL directives in comments (-- psl ...)"},
        {"+cover", 0, Use::Handled, nullptr, "accepted with a note: coverage is chosen with vsim -coverage"},
        {"+cover=*", kJoined, Use::Handled}, // +cover=sbt
        {"+notimingchecks", 0, Use::Handled, nullptr, "accepted with a note: give it to vsim"},
        {"-quiet", 0, Use::AlreadySo},
        {"-nologo", 0, Use::AlreadySo},
        {"-novopt", 0, Use::AlreadySo},
        {"-noaccel", 1, Use::AlreadySo},
        {"+acc*", 0, Use::AlreadySo},
        {"-vopt", 0, Use::NoEffect},
        {"-nocheck", 0, Use::NoEffect},
        {"-lint", 0, Use::NoEffect},
        {"-pedanticerrors", 0, Use::NoEffect},
        {"-suppress", 1, Use::NoEffect},
        {"-stats", 0, Use::NoEffect},
        {"-stats=*", 0, Use::NoEffect},
        {"-nowarn", 1, Use::NoEffect},
        {"+nowarn*", 0, Use::NoEffect},
        {"-O0", 0, Use::NoEffect},
        {"-O1", 0, Use::NoEffect},
        {"-O2", 0, Use::NoEffect},
        {"-O3", 0, Use::NoEffect},
        {"-O4", 0, Use::NoEffect},
        {"-O5", 0, Use::NoEffect},
    };
    return t;
}

const std::vector<OptSpec>& vlogOptions() {
    static const std::vector<OptSpec> t = {
        {"-work", 1, Use::Handled, nullptr, "<lib>  library to compile into (default work)"},
        {"-L", 1, Use::Handled, nullptr, "<lib>  make another library visible"},
        {"-f", 1, Use::Handled, nullptr, "<file>  read more arguments from a file"},
        {"-l", 1, Use::Handled, nullptr, "<file>  also write everything that is printed to a file"},
        {"-sv", 0, Use::Handled, "--keywords=1800-2017", "SystemVerilog"},
        {"-mfcu", 0, Use::Handled, "--single-unit", "all files are one compilation unit (macros carry over)"},
        {"-permissive", 0, Use::Handled, "--relaxed", "warnings for some violations of the standard"},
        {"-nosva", 0, Use::Handled, "--no-assertions", "leave the concurrent assertions out"},
        {"+cover", 0, Use::Handled, nullptr, "accepted with a note: coverage is chosen with vsim -coverage"},
        {"+cover=*", kJoined, Use::Handled},
        {"+notimingchecks", 0, Use::Handled, nullptr, "accepted with a note: give it to vsim"},
        {"-quiet", 0, Use::AlreadySo},
        {"-nologo", 0, Use::AlreadySo},
        {"-novopt", 0, Use::AlreadySo},
        {"-sfcu", 0, Use::AlreadySo},
        {"+acc*", 0, Use::AlreadySo},
        {"-incr", 0, Use::NoEffect},
        {"-lint", 0, Use::NoEffect},
        {"-pedanticerrors", 0, Use::NoEffect},
        {"-timescale", 1, Use::NoEffect},
        {"-suppress", 1, Use::NoEffect},
        {"-stats", 0, Use::NoEffect},
        {"-stats=*", 0, Use::NoEffect},
        {"-nowarn", 1, Use::NoEffect},
        {"+nowarn*", 0, Use::NoEffect},
        {"+nospecify", 0, Use::NoEffect},
        {"-vopt", 0, Use::NoEffect},
        {"-v2k5", 0, Use::NoEffect},
        {"-O0", 0, Use::NoEffect},
        {"-O1", 0, Use::NoEffect},
        {"-O2", 0, Use::NoEffect},
        {"-O3", 0, Use::NoEffect},
        {"-O4", 0, Use::NoEffect},
        {"-O5", 0, Use::NoEffect},
    };
    return t;
}

const std::vector<OptSpec>& voptOptions() {
    static const std::vector<OptSpec> t = {
        {"-o", 1, Use::Handled, nullptr, "<name>  the name vsim will use for this design"},
        {"-work", 1, Use::Handled, nullptr, "<lib>  library of the design unit (default work)"},
        {"-L", 1, Use::Handled, nullptr, "<lib>  make another library visible"},
        {"-g", 1, Use::Handled, nullptr, "<name>=<value>  set a generic, as with vsim"},
        {"-G", 1, Use::Handled, nullptr, "<name>=<value>  set a generic, as with vsim"},
        {"-g*", kJoined, Use::Handled},
        {"-G*", kJoined, Use::Handled},
        {"-l", 1, Use::Handled, nullptr, "<file>  also write everything that is printed to a file"},
        {"-quiet", 0, Use::AlreadySo},
        {"-nologo", 0, Use::AlreadySo},
        {"-debug", 0, Use::AlreadySo},
        {"+acc*", 0, Use::AlreadySo},
        {"-suppress", 1, Use::NoEffect},
        {"-stats", 0, Use::NoEffect},
        {"-stats=*", 0, Use::NoEffect},
        {"+cover", 0, Use::NoEffect},
        {"+cover=*", 0, Use::NoEffect},
        {"+nowarn*", 0, Use::NoEffect},
        {"-O0", 0, Use::NoEffect},
        {"-O1", 0, Use::NoEffect},
        {"-O2", 0, Use::NoEffect},
        {"-O3", 0, Use::NoEffect},
        {"-O4", 0, Use::NoEffect},
        {"-O5", 0, Use::NoEffect},
    };
    return t;
}

const std::vector<OptSpec>& vsimOptions() {
    static const std::vector<OptSpec> t = {
        {"-c", 0, Use::Handled, nullptr, "batch mode; without it the GUI opens"},
        {"-batch", 0, Use::Handled, nullptr, "the same as -c"},
        {"-gui", 0, Use::Handled, nullptr, "open the GUI (the default)"},
        {"-do", 1, Use::Handled, nullptr,
         "<file or commands>  run a script, or commands separated by ; (several: in the order given)"},
        {"-view", 1, Use::Handled, nullptr,
         "<file>  show a finished waveform (FST or VCD) in the GUI, without a simulation; repeatable"},
        {"-lib", 1, Use::Handled, nullptr, "<lib>  library of the design unit (default work)"},
        {"-work", 1, Use::Handled, nullptr, "<lib>  the same as -lib"},
        {"-L", 1, Use::Handled, nullptr, "<lib>  make another library visible"},
        {"-l", 1, Use::Handled, nullptr,
         "<file>  also write everything that is printed to a file (batch mode)"},
        {"-g", 1, Use::Handled, nullptr, "<name>=<value>  set a generic that has no value in a generic map"},
        {"-G", 1, Use::Handled, nullptr, "<name>=<value>  set a generic, also over a generic map"},
        {"-g*", kJoined, Use::Handled}, // -gNAME=VALUE, -g/top/inst/NAME=VALUE
        {"-G*", kJoined, Use::Handled},
        {"-wlf", 1, Use::Handled, nullptr, "<file>  record the waveform as <file>.fst"},
        {"-lvdwave", 1, Use::Handled, nullptr, "<file>  record the waveform in exactly this FST file"},
        {"-lvdlive", 1, Use::Handled, nullptr, "<file>  record a live waveform stream"},
        {"-lvdarrays", 0, Use::Handled, nullptr, "record memories too"},
        {"-lvdarraylimit", 1, Use::Handled, nullptr,
         "<n>  with -lvdarrays: not the arrays of more than n elements (default: no limit; in the GUI "
         "65536)"},
        {"-lvdlog", 1, Use::Handled, nullptr,
         "<all|none>  signals that are recorded from the start; none: only those of log and add wave "
         "(default "
         "all; in the GUI as Simulation > Record all signals says)"},
        {"-coverage", 0, Use::Handled, nullptr, "collect code coverage"},
        {"-lvdcover", 1, Use::Handled, nullptr, "<kinds>  kinds of coverage, e.g. statement,branch or sb"},
        {"-lvdcoverfile", 1, Use::Handled, nullptr, "<file>  coverage database (default <top>.ncdb)"},
        {"-sdfmin", 1, Use::Handled, nullptr,
         "[<instance>=]<file>  annotate the minimum delays of an SDF file"},
        {"-sdftyp", 1, Use::Handled, nullptr, "[<instance>=]<file>  annotate the typical delays"},
        {"-sdfmax", 1, Use::Handled, nullptr, "[<instance>=]<file>  annotate the maximum delays"},
        {"+notimingchecks", 0, Use::Handled, "--no-timing-checks", "switch the timing checks off"},
        {"+nospecify", 0, Use::Handled, "--no-specify",
         "ignore the delays and timing checks of specify blocks"},
        {"-nosva", 0, Use::Handled, "--no-assertions", "do not check the concurrent assertions"},
        {"-lvdnounique", 0, Use::Handled, "--no-unique-checks",
         "no reports about violations of unique, unique0 and priority"},
        {"-sv_lib", 1, Use::Handled, nullptr,
         "<file>  load a library of C functions that the design imports with DPI-C (the extension .dll or "
         ".so "
         "can be left out); repeatable"},
        {"-sv_root", 1, Use::Handled, nullptr,
         "<dir>  directory of the -sv_lib files given without a full path"},
        {"-pli", 1, Use::Handled},
        {"-foreign", 1, Use::Handled},
        {"-quiet", 0, Use::AlreadySo},
        {"-novopt", 0, Use::AlreadySo},
        {"-vopt", 0, Use::AlreadySo},
        {"-voptargs", 1, Use::AlreadySo},
        {"-voptargs=*", 0, Use::AlreadySo},
        {"-nolog", 0, Use::AlreadySo},
        {"-nowlf", 0, Use::AlreadySo},
        // Every other plus argument goes to the design ($test$plusargs, $value$plusargs), so the names are
        // written out here as far as possible: +accuracy=3 belongs to the design.
        {"+acc", 0, Use::AlreadySo},
        {"+acc=*", 0, Use::AlreadySo},
        {"+access", 0, Use::AlreadySo},
        {"+access+*", 0, Use::AlreadySo},
        {"-t", 1, Use::NoEffect},
        {"-sv_seed", 1, Use::NoEffect},
        {"-msgmode", 1, Use::NoEffect},
        {"-title", 1, Use::NoEffect},
        {"-onfinish", 1, Use::NoEffect},
        {"-assertdebug", 0, Use::NoEffect},
        {"-wlfdeleteonquit", 0, Use::NoEffect},
        {"-displaymsgmode", 1, Use::NoEffect},
        {"-suppress", 1, Use::NoEffect},
        {"-stats", 0, Use::NoEffect},
        {"-stats=*", 0, Use::NoEffect},
        {"+cover", 0, Use::NoEffect},
        {"+cover=*", 0, Use::NoEffect},
        {"+nowarn*", 0, Use::NoEffect},
        {"+delay_mode_path", 0, Use::NoEffect},
        {"+delay_mode_distributed", 0, Use::NoEffect},
        {"+delay_mode_unit", 0, Use::NoEffect},
        {"+delay_mode_zero", 0, Use::NoEffect},
        {"+mindelays", 0, Use::NoEffect},
        {"+typdelays", 0, Use::NoEffect},
        {"+maxdelays", 0, Use::NoEffect},
        {"+transport_int_delays", 0, Use::NoEffect},
        {"+transport_path_delays", 0, Use::NoEffect},
        {"+pulse_e/*", 0, Use::NoEffect},
        {"+pulse_r/*", 0, Use::NoEffect},
        {"+pulse_int_e/*", 0, Use::NoEffect},
        {"+pulse_int_r/*", 0, Use::NoEffect},
        {"+sdf_verbose", 0, Use::NoEffect},
        {"+sdf_nocheck_celltype", 0, Use::NoEffect},
        {"+nosdferror", 0, Use::NoEffect},
        {"+nosdfwarn", 0, Use::NoEffect},
        {"+no_notifier", 0, Use::NoEffect},
        {"+no_neg_tchk", 0, Use::NoEffect},
        {"+no_tchk_msg", 0, Use::NoEffect},
        // Compile options, given to vsim by mistake or from a shared list of options.
        {"+define+*", 0, Use::NoEffect},
        {"+incdir+*", 0, Use::NoEffect},
        {"+libext+*", 0, Use::NoEffect},
    };
    return t;
}

/// The tools, their planners and what -help says about them.
struct ToolSpec {
    const char* name;
    Planner planner;
    const std::vector<OptSpec>& (*options)();
    const char* usage;
    const char* summary;
};

const std::vector<ToolSpec>& toolSpecs() {
    static const std::vector<ToolSpec> t = {
        {"vlib", planVlib, vlibOptions, "vlib <library>...", "Creates library directories."},
        {"vmap", planVmap, vmapOptions, "vmap [<name> [<directory>]]  or  vmap -del <name>...",
         "Records which directory a library name stands for (in lvdsim.ini), shows one mapping or all."},
        {"vdir", planVdir, vdirOptions, "vdir [-lib <library>]", "Lists the design units of a library."},
        {"vdel", planVdel, vdelOptions, "vdel [-lib <library>] -all",
         "Deletes a library. A directory that holds anything but an nvc library is refused."},
        {"vcom", planVcom, vcomOptions, "vcom [options] <file>...", "Compiles VHDL files."},
        {"vlog", planVlog, vlogOptions, "vlog [options] [+define+<name>=<value>] [+incdir+<dir>] <file>...",
         "Compiles Verilog and SystemVerilog files."},
        {"vopt", planVopt, voptOptions, "vopt [options] [<library>.]<top>... -o <name>",
         "There is no optimisation step: gives a design, with its options, a name that vsim takes."},
        {"vsim", planVsim, vsimOptions, "vsim [options] [<library>.]<top> [<top>...] [+<name>[=<value>]...]",
         "Loads a design and simulates it, in the GUI or in batch mode (-c). Plus arguments that are not in "
         "the list\nbelow go to the design ($test$plusargs, $value$plusargs)."},
    };
    return t;
}

// ---------------------------------------------------------------------------------------------
// Libraries and standards

// The logical name of a library: one that is given by its directory has the name of the directory.
std::string logicalName(std::string lib) {
    while (lib.size() > 1 && (lib.back() == '/' || lib.back() == '\\'))
        lib.pop_back();
    const std::size_t slash = lib.find_last_of("/\\:");
    return slash == std::string::npos || slash + 1 == lib.size() ? lib : lib.substr(slash + 1);
}

// Plans the directory of a new library, with the marker NVC looks for; without it NVC warns that the
// directory is not a library.
void createLibrary(const std::string& name, Plan& plan) {
    plan.directories.push_back(name);
    plan.keepFiles.push_back({name + "/_NVC_LIB", "lvdsim\n"});
    plan.message += "Creating library '" + name + "'.\n";
}

// Adds --work and --map arguments. A missing work library is created for a compiler that got -work; else the
// result is false (with plan.error set).
bool addLibraryArgs(const std::string& work, const std::vector<std::string>& others, const Context& ctx,
                    Plan& plan, std::vector<std::string>& args, bool create = false) {
    auto p = resolveLibrary(work, ctx.libs, ctx.dirExists);
    if (!p && create) {
        createLibrary(work, plan);
        p = work;
    }
    if (!p) {
        plan.error = "library '" + work + "' not found; create it with: vlib " + work;
        return false;
    }
    args.push_back("--work=" + logicalName(work) + ":" + *p);
    for (const std::string& lib : others) {
        if (lower(lib) == lower(work))
            continue;
        if (const auto q = resolveLibrary(lib, ctx.libs, ctx.dirExists))
            args.push_back("--map=" + logicalName(lib) + ":" + *q);
    }
    // The libraries recorded with vmap are visible to VHDL library clauses without -L. They are opened only
    // when a source names them: else their modules and entities would be bound to instances that no -L
    // allows. One in the current directory is found by nvc in the same way (environment.cpp).
    for (const auto& [name, path] : ctx.libs.entries()) {
        const auto isThis = [&n = name](const std::string& l) { return lower(logicalName(l)) == lower(n); };
        if (isThis("work") || isThis(work) || std::any_of(others.begin(), others.end(), isThis))
            continue;
        if (ctx.dirExists(path))
            args.push_back("--lazy-map=" + name + ":" + path);
    }
    return true;
}

// What LVDSIM_STD says. Returns false (with plan.error set) if that is not an edition.
bool takeDefaultStandard(const Context& ctx, Plan& plan, std::string& std) {
    if (!ctx.stdError.empty()) {
        plan.error = ctx.stdError;
        return false;
    }
    if (!ctx.stdWarning.empty())
        plan.warnings.push_back("(lvdsim) " + ctx.stdWarning);
    std = ctx.defaultStd;
    return true;
}

// The edition for vcom: the last option wins, without one LVDSIM_STD decides. Returns false (with plan.error
// set) if there is none.
bool pickStandard(const Parsed& p, const Context& ctx, Plan& plan, std::string& std) {
    std::string chosen;
    for (const Option& o : p.options)
        if (findEdition(o.name.substr(1)) != nullptr)
            chosen = o.name.substr(1);
    if (chosen.empty())
        return takeDefaultStandard(ctx, plan, std);
    if (isVhdl87(chosen))
        plan.warnings.push_back(std::string("(lvdsim) ") + kNoVhdl87);
    std = findEdition(chosen)->nvc;
    return true;
}

// ---------------------------------------------------------------------------------------------
// Names given with vopt -o

std::string joinWords(const std::vector<std::string>& words) {
    std::string out;
    for (const std::string& w : words)
        out += (out.empty() ? "" : " ") + text::quoteWord(w);
    return out;
}

// The library a vopt name belongs to: what vopt -work named, else that of its first top level.
std::string libraryOfOptimized(const std::vector<std::string>& words) {
    for (std::size_t i = 0; i < words.size(); ++i) {
        if (words[i] == "-lib" && i + 1 < words.size())
            return words[i + 1];
        if (words[i] == "-L")
            ++i;
        else if (!words[i].starts_with("-"))
            return parseDesignUnit(words[i]).library;
    }
    return "work";
}

bool sameLibrary(const std::string& a, const std::string& b, const Context& ctx) {
    if (lower(a) == lower(b))
        return true;
    const auto pathA = resolveLibrary(a, ctx.libs, ctx.dirExists);
    const auto pathB = resolveLibrary(b, ctx.libs, ctx.dirExists);
    return pathA && pathB && *pathA == *pathB;
}

// The vsim arguments with every design unit that is a vopt name replaced by what the name stands for.
std::vector<std::string> withOptimizedNames(const std::vector<std::string>& args, const Context& ctx) {
    if (ctx.optimized.entries().empty())
        return args;
    Plan ignored; // the messages come when the result is read
    std::vector<std::string> plusargs;
    const Parsed p = parseArgs(args, vsimOptions(), ctx, false, ignored, &plusargs);
    std::vector<std::string> out = args;
    for (std::size_t k = p.positional.size(); k-- > 0;) {
        const DesignUnitName given = parseDesignUnit(p.positional[k]);
        const auto stands = ctx.optimized.pathOf(given.unit);
        if (!stands)
            continue;
        const std::vector<std::string> words = text::splitWords(*stands);
        const std::string library =
            !given.library.empty() ? given.library : p.value("-lib", p.value("-work"));
        if (!library.empty() && !sameLibrary(library, libraryOfOptimized(words), ctx))
            continue; // a unit of that name in another library
        const auto at = out.erase(out.begin() + static_cast<std::ptrdiff_t>(p.positionalAt[k]));
        out.insert(at, words.begin(), words.end());
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Scripts

// True when a script, or one it runs with do or source under a literal name, may use `transcript file`.
bool mentionsTranscriptFile(const std::string& script, const Context& ctx, std::set<std::string>& seen) {
    static const std::regex transcript(R"(\btranscript\s+file\b)");
    static const std::regex nested(R"((?:^|[\n;{\[])\s*(?:do|source)\s+([^\s;{}"$\[\]]+))");
    if (std::regex_search(script, transcript))
        return true;
    for (std::sregex_iterator it(script.begin(), script.end(), nested), end; it != end; ++it) {
        const std::string name = (*it)[1].str();
        if (!seen.insert(name).second)
            continue;
        const auto text = ctx.readFile(name);
        if (text && mentionsTranscriptFile(*text, ctx, seen))
            return true;
    }
    return false;
}

} // namespace

void setDefaultStandard(Context& ctx, const std::string& value) {
    ctx.stdIsSet = true;
    ctx.stdWarning.clear();
    ctx.stdError.clear();
    if (const Edition* e = findEdition(value)) {
        ctx.defaultStd = e->nvc;
        if (isVhdl87(value))
            ctx.stdWarning = "LVDSIM_STD=" + value + ": " + kNoVhdl87;
    } else {
        ctx.stdError = "the environment variable LVDSIM_STD is '" + value +
                       "', which is not a VHDL edition; use 93, 2000, 2002, 2008 or 2019 (87 is taken as 93)";
    }
}

void addScripts(const std::vector<std::string>& doArgs, const Context& ctx, Plan& plan,
                std::vector<std::string>& scripts, bool gui) {
    if (ctx.compatTcl.empty())
        plan.warnings.push_back("(lvdsim) Command compatibility script not found: quit, run -all, add "
                                "wave and similar commands are unavailable");
    else
        scripts.push_back(ctx.compatTcl);

    std::vector<std::string> userScripts;
    int commandFiles = 0;
    for (const std::string& arg : doArgs) {
        const auto text = ctx.readFile(arg);
        if (!gui && !ctx.compatTcl.empty() && !plan.transcriptRequests) {
            std::set<std::string> seen;
            plan.transcriptRequests = mentionsTranscriptFile(text.value_or(arg), ctx, seen);
        }
        if (text) {
            userScripts.push_back(arg);
            continue;
        }
        TempFile f;
        f.path = ctx.tempDir + "/lvdsim_vsim_cmds" +
                 (++commandFiles == 1 ? "" : "_" + std::to_string(commandFiles)) + ".do";
        f.contents = arg + "\n";
        userScripts.push_back(f.path);
        plan.files.push_back(std::move(f));
    }
    if (ctx.compatTcl.empty()) { // no `do` without the compatibility layer: sourced as they are
        scripts.insert(scripts.end(), userScripts.begin(), userScripts.end());
        return;
    }
    if (userScripts.size() > 1) {
        TempFile all;
        all.path = ctx.tempDir + "/lvdsim_vsim_scripts.do";
        for (const std::string& u : userScripts)
            all.contents += "do " + text::tclAsciiWord(u) + "\n";
        userScripts = {all.path};
        plan.files.push_back(std::move(all));
    }

    TempFile w;
    w.path = ctx.tempDir + "/lvdsim_vsim_do.tcl";
    if (!ctx.toolExe.empty())
        w.contents += "namespace eval ::lvd {variable toolExe " + text::tclAsciiWord(ctx.toolExe) + "}\n";
    if (plan.transcriptRequests)
        w.contents += "namespace eval ::lvd {variable hostWritesTranscript 1}\n";
    if (!userScripts.empty()) {
        if (gui) // the GUI sends `do <script>` itself (the transcript shows the name)
            plan.startupDo = userScripts.front();
        else
            w.contents += "do " + text::tclAsciiWord(userScripts.front()) + "\n";
    }
    if (!w.contents.empty()) {
        scripts.push_back(w.path);
        plan.files.push_back(std::move(w));
    }
}

namespace {

// ---------------------------------------------------------------------------------------------
// Generic overrides (vsim -g / -G)

// A VHDL based literal such as 16#FF# or 2#1010_0101# (optionally negative) as a decimal string; nullopt if
// the text is not one. nvc parses only decimal integers for an overridden generic.
std::optional<std::string> basedToDecimal(const std::string& text) {
    std::string t = text;
    const bool negative = !t.empty() && t[0] == '-';
    if (negative)
        t.erase(0, 1);
    const std::size_t h1 = t.find('#');
    if (h1 == std::string::npos || h1 == 0 || t.back() != '#' || t.size() < h1 + 3)
        return std::nullopt;
    const std::string baseText = t.substr(0, h1);
    if (baseText.size() > 2 ||
        !std::all_of(baseText.begin(), baseText.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
        return std::nullopt;
    const int base = std::stoi(baseText);
    if (base < 2 || base > 16)
        return std::nullopt;
    unsigned long long sum = 0;
    int digits = 0;
    for (std::size_t i = h1 + 1; i + 1 < t.size(); ++i) {
        const char c = t[i];
        if (c == '_')
            continue;
        int d = -1;
        if (c >= '0' && c <= '9')
            d = c - '0';
        else if (std::isxdigit(static_cast<unsigned char>(c)))
            d = 10 + std::tolower(static_cast<unsigned char>(c)) - 'a';
        if (d < 0 || d >= base)
            return std::nullopt;
        if (sum > (static_cast<unsigned long long>(INT64_MAX) - static_cast<unsigned long long>(d)) /
                      static_cast<unsigned long long>(base))
            return std::nullopt; // too large for a VHDL integer; let nvc report it
        sum = sum * static_cast<unsigned long long>(base) + static_cast<unsigned long long>(d);
        ++digits;
    }
    if (digits == 0)
        return std::nullopt;
    return (negative ? "-" : "") + std::to_string(sum);
}

} // namespace

std::string genericValue(const std::string& v) {
    if (v.size() >= 2 && v.front() == '"' && v.back() == '"') {
        std::string out;
        for (std::size_t i = 1; i + 1 < v.size(); ++i) {
            out += v[i];
            if (v[i] == '"' && i + 2 < v.size() && v[i + 1] == '"')
                ++i;
        }
        return out;
    }
    if (const auto d = basedToDecimal(v))
        return *d;
    return v;
}

namespace {

struct GenericOverride {
    std::string name; ///< as nvc wants it: GENERIC or inst.inst.GENERIC (labels below the top level)
    std::string value;
    bool all = false;  ///< came from -G
    bool path = false; ///< named with a path (also /top/NAME): that instance only
};

// The nvc option for one override. A name without a path applies to every instance: -G replaces
// generic map values (-g with the pattern *.NAME), -g only sets generics that have no value in a
// generic map (--generic-default). Both include the top level.
std::string nvcGenericArg(const GenericOverride& g) {
    if (g.path)
        return "-g" + g.name + "=" + g.value;
    else if (g.all)
        return "-g*." + g.name + "=" + g.value;
    else
        return "--generic-default=*." + g.name + "=" + g.value;
}

// "NAME=VALUE", "/top/inst/NAME=VALUE" or "inst/NAME=VALUE" in nvc form. Sets *error on failure.
std::optional<GenericOverride> parseGeneric(const std::string& opt, const std::string& text,
                                            const std::vector<DesignUnitName>& tops, std::string* error) {
    const std::size_t eq = text.find('=');
    if (eq == std::string::npos || eq == 0 || eq + 1 == text.size()) {
        *error = "invalid generic '" + opt + text + "'; use " + opt + "<name>=<value>";
        return std::nullopt;
    }
    std::string name = text.substr(0, eq);
    const bool path = name.find_first_of("/.") != std::string::npos;
    // MSYS shells (Git Bash, make under MSYS2) turn "-g/tb/u/W=1" into "-gC:/Program Files/Git/tb/u/W=1".
    const bool drive = name.size() > 2 && std::isalpha(static_cast<unsigned char>(name[0])) != 0 &&
                       name[1] == ':' && (name[2] == '/' || name[2] == '\\');
    if (drive) {
        *error = "generic name '" + name +
                 "' looks like a path converted by an MSYS shell; set MSYS_NO_PATHCONV=1 " +
                 "or use the dotted form " + opt + "inst.NAME=VALUE";
        return std::nullopt;
    }
    if (name.find('/') != std::string::npos) {
        const bool absolute = name.front() == '/';
        std::vector<std::string> parts = splitOn(name, '/');
        if (absolute && !parts.empty()) {
            const std::string root = lower(parts.front());
            const bool isTop = std::any_of(tops.begin(), tops.end(),
                                           [&](const DesignUnitName& u) { return lower(u.unit) == root; });
            if (!isTop) {
                *error = "generic path '" + name + "' does not start at a top-level unit ('/" +
                         tops.front().unit + "/...')";
                return std::nullopt;
            }
            parts.erase(parts.begin());
        }
        if (parts.empty()) {
            *error = "invalid generic name '" + name + "'";
            return std::nullopt;
        }
        name.clear();
        for (const std::string& p : parts)
            name += (name.empty() ? "" : ".") + p;
    }
    GenericOverride g;
    g.name = name;
    g.value = genericValue(text.substr(eq + 1));
    g.all = opt == "-G";
    g.path = path;
    return g;
}

} // namespace

// ---------------------------------------------------------------------------------------------

std::vector<std::string>
expandArgFiles(const std::vector<std::string>& args,
               const std::function<std::optional<std::string>(const std::string&)>& readFile,
               std::string* error) {
    std::function<bool(const std::vector<std::string>&, std::vector<std::string>&, int)> expand;
    expand = [&](const std::vector<std::string>& in, std::vector<std::string>& out, int depth) {
        for (std::size_t i = 0; i < in.size(); ++i) {
            if (in[i] != "-f" || i + 1 >= in.size()) {
                out.push_back(in[i]);
                continue;
            }
            const std::string& file = in[++i];
            if (depth > 8) {
                *error = "-f files nested too deeply: " + file;
                return false;
            }
            const auto text = readFile(file);
            if (!text) {
                *error = "cannot read argument file '" + file + "'";
                return false;
            }
            std::vector<std::string> words;
            std::size_t pos = 0;
            const std::string& t = *text;
            while (pos < t.size()) {
                const char c = t[pos];
                if (std::isspace(static_cast<unsigned char>(c))) {
                    ++pos;
                } else if (c == '#' || (c == '/' && pos + 1 < t.size() && t[pos + 1] == '/')) {
                    while (pos < t.size() && t[pos] != '\n')
                        ++pos;
                } else if (c == '"') {
                    std::string w;
                    for (++pos; pos < t.size() && t[pos] != '"'; ++pos)
                        w += t[pos];
                    ++pos;
                    words.push_back(w);
                } else {
                    std::string w;
                    while (pos < t.size() && !std::isspace(static_cast<unsigned char>(t[pos])))
                        w += t[pos++];
                    words.push_back(w);
                }
            }
            if (!expand(words, out, depth + 1))
                return false;
        }
        return true;
    };

    std::vector<std::string> out;
    if (!expand(args, out, 0))
        return args;
    return out;
}

bool isDesignPlusarg(const std::string& arg) {
    return arg.size() > 1 && arg[0] == '+' && findSpec(vsimOptions(), arg) == nullptr;
}

DesignUnitName parseDesignUnit(const std::string& text) {
    DesignUnitName r;
    std::string t = text;
    const std::size_t paren = t.find('(');
    if (paren != std::string::npos && t.back() == ')') {
        r.architecture = t.substr(paren + 1, t.size() - paren - 2);
        t = t.substr(0, paren);
    }
    const std::size_t dot = t.find('.');
    if (dot != std::string::npos) {
        r.library = t.substr(0, dot);
        r.unit = t.substr(dot + 1);
    } else {
        r.unit = t;
    }
    return r;
}

// ---------------------------------------------------------------------------------------------

Planner plannerFor(const std::string& tool) {
    for (const ToolSpec& t : toolSpecs())
        if (tool == t.name)
            return t.planner;
    return nullptr;
}

std::vector<std::vector<std::string>> optionGroups(const std::string& tool,
                                                   const std::vector<std::string>& args) {
    std::vector<std::vector<std::string>> out;
    for (const ToolSpec& t : toolSpecs()) {
        if (tool != t.name)
            continue;
        for (std::size_t i = 0; i < args.size(); ++i) {
            out.push_back({args[i]});
            if (!looksLikeOption(args[i]))
                continue;
            const OptSpec* spec = findSpec(t.options(), args[i]);
            for (int k = 0; spec != nullptr && k < spec->nargs && i + 1 < args.size(); ++k)
                out.back().push_back(args[++i]);
        }
    }
    return out;
}

std::string toolHelp(const std::string& tool) {
    for (const ToolSpec& t : toolSpecs()) {
        if (tool != t.name)
            continue;
        std::string out = std::string("usage: ") + t.usage + "\n" + t.summary + "\n\nOptions:\n";
        const auto row = [&out](const std::string& name, const std::string& text) {
            const std::size_t width = 34;
            out +=
                "  " + name + std::string(name.size() < width ? width - name.size() : 1, ' ') + text + "\n";
        };
        std::string noEffect;
        for (const OptSpec& o : t.options()) {
            if (o.use == Use::NoEffect)
                noEffect += std::string(" ") + o.name;
            if (o.help == nullptr)
                continue;
            const std::string help = o.help;
            const std::size_t gap = help.find("  "); // "<argument>  text"
            if (gap == std::string::npos)
                row(o.name, help);
            else
                row(std::string(o.name) + " " + help.substr(0, gap), help.substr(gap + 2));
        }
        row("-strict", "an option that is not supported is an error, not a warning");
        row("-version, -help", "print the version, or this text");
        if (!noEffect.empty())
            out += "\nAccepted without effect:" + noEffect + "\n";
        return out;
    }
    return {};
}

Plan planVlib(std::vector<std::string> args, const Context& ctx) {
    Plan plan;
    const bool strict = takeStrict(args);
    const Parsed p = parseArgs(args, vlibOptions(), ctx, strict, plan);
    if (!plan.ok())
        return plan;
    if (p.positional.empty()) {
        plan.error = "usage: vlib [-type directory] <library_name>...";
        return plan;
    }
    for (const std::string& name : p.positional) {
        if (ctx.dirExists(name)) {
            plan.message += "Library '" + name + "' already exists.\n";
        } else {
            createLibrary(name, plan);
        }
    }
    return plan;
}

Plan planVmap(std::vector<std::string> args, const Context& ctx) {
    Plan plan;
    const bool strict = takeStrict(args);
    const Parsed p = parseArgs(args, vmapOptions(), ctx, strict, plan);
    if (!plan.ok())
        return plan;

    if (p.has("-del")) {
        if (p.positional.empty())
            plan.error = "usage: vmap -del <logical_name>...";
        for (const std::string& name : p.positional) {
            if (ctx.libs.pathOf(name)) {
                plan.removedMappings.push_back(name);
                plan.message += "Removing the mapping of library '" + name + "'.\n";
            } else {
                plan.warnings.push_back("(lvdsim) library '" + name + "' is not mapped");
            }
        }
    } else if (p.positional.empty()) {
        for (const auto& [name, path] : ctx.libs.entries())
            plan.message += name + " = " + path + "\n";
        if (plan.message.empty())
            plan.message = "No library mappings.\n";
    } else if (p.positional.size() == 1) {
        const auto path = ctx.libs.pathOf(p.positional[0]);
        if (!path)
            plan.error = "library '" + p.positional[0] + "' is not mapped";
        else
            plan.message = p.positional[0] + " = " + *path + "\n";
    } else if (p.positional.size() == 2) {
        plan.mappings.emplace_back(p.positional[0], p.positional[1]);
        plan.message = "Mapping library '" + p.positional[0] + "' to '" + p.positional[1] + "'.\n";
    } else {
        plan.error = "usage: vmap [<logical_name> [<path>]]";
    }
    return plan;
}

Plan planVdir(std::vector<std::string> args, const Context& ctx) {
    Plan plan;
    const bool strict = takeStrict(args);
    const Parsed p = parseArgs(args, vdirOptions(), ctx, strict, plan);
    if (!plan.ok())
        return plan;
    if (p.positional.size() > (p.has("-lib") ? 0U : 1U)) {
        plan.error = "usage: vdir [-lib <library>]; single design units cannot be chosen";
        return plan;
    }
    const std::string lib = p.positional.empty() ? p.value("-lib", "work") : p.positional.front();
    const auto path = resolveLibrary(lib, ctx.libs, ctx.dirExists);
    if (!path) {
        plan.error = "library '" + lib + "' not found";
        return plan;
    }
    NvcCall call;
    call.args = ctx.nvcGlobalArgs;
    call.args.push_back("--work=" + logicalName(lib) + ":" + *path);
    call.args.push_back("--list");
    plan.calls.push_back(std::move(call));
    return plan;
}

Plan planVdel(std::vector<std::string> args, const Context& ctx) {
    Plan plan;
    const bool strict = takeStrict(args);
    const Parsed p = parseArgs(args, vdelOptions(), ctx, strict, plan);
    if (!plan.ok())
        return plan;
    if (!p.positional.empty()) {
        // nvc keeps an index of the library; without the unit's file it calls the library corrupt.
        plan.error =
            "single design units cannot be deleted; use vdel [-lib <library>] -all and compile again";
        return plan;
    }
    if (!p.has("-all")) {
        plan.error = "usage: vdel [-lib <library>] -all";
        return plan;
    }
    const std::string lib = p.value("-lib", "work");
    const auto path = resolveLibrary(lib, ctx.libs, ctx.dirExists);
    if (!path)
        plan.error = "library '" + lib + "' not found";
    else
        plan.deleteLibrary = *path;
    return plan;
}

Plan planVcom(std::vector<std::string> args, const Context& ctx) {
    Plan plan;
    const bool strict = takeStrict(args);
    std::string fileError;
    args = expandArgFiles(args, ctx.readFile, &fileError);
    if (!fileError.empty()) {
        plan.error = fileError;
        return plan;
    }

    const Parsed p = parseArgs(args, vcomOptions(), ctx, strict, plan);
    if (!plan.ok())
        return plan;
    if (p.positional.empty()) {
        plan.error = "no VHDL source files given";
        return plan;
    }
    plan.logFile = p.value("-l");
    noteCompileCoverage(p, plan);
    noteTimingChecks(p, plan);

    std::string std;
    if (!pickStandard(p, ctx, plan, std))
        return plan;
    NvcCall call;
    call.args = ctx.nvcGlobalArgs;
    call.args.push_back("--std=" + std);
    if (!addLibraryArgs(p.value("-work", "work"), p.allValues("-L"), ctx, plan, call.args, p.has("-work")))
        return plan;
    call.args.push_back("-a");
    call.args.insert(call.args.end(), p.nvcOptions.begin(), p.nvcOptions.end());
    call.args.insert(call.args.end(), p.positional.begin(), p.positional.end());
    plan.calls.push_back(std::move(call));
    return plan;
}

Plan planVlog(std::vector<std::string> args, const Context& ctx) {
    Plan plan;
    const bool strict = takeStrict(args);
    std::string fileError;
    args = expandArgFiles(args, ctx.readFile, &fileError);
    if (!fileError.empty()) {
        plan.error = fileError;
        return plan;
    }

    const Parsed p = parseArgs(args, vlogOptions(), ctx, strict, plan);
    if (!plan.ok())
        return plan;
    if (p.positional.empty()) {
        plan.error = "no Verilog source files given";
        return plan;
    }
    plan.logFile = p.value("-l");
    noteCompileCoverage(p, plan);
    noteTimingChecks(p, plan);

    NvcCall call;
    call.args = ctx.nvcGlobalArgs;
    if (!addLibraryArgs(p.value("-work", "work"), p.allValues("-L"), ctx, plan, call.args, p.has("-work")))
        return plan;
    call.args.push_back("-a");
    call.args.insert(call.args.end(), p.nvcOptions.begin(), p.nvcOptions.end());
    for (const std::string& d : p.allValues("+define")) {
        call.args.push_back("-D");
        call.args.push_back(d);
    }
    for (const std::string& d : p.allValues("+incdir")) {
        call.args.push_back("-I");
        call.args.push_back(d);
    }
    call.args.insert(call.args.end(), p.positional.begin(), p.positional.end());
    plan.calls.push_back(std::move(call));
    return plan;
}

Plan planVopt(std::vector<std::string> args, const Context& ctx) {
    Plan plan;
    const bool strict = takeStrict(args);
    const Parsed p = parseArgs(args, voptOptions(), ctx, strict, plan);
    if (!plan.ok())
        return plan;
    if (p.positional.empty()) {
        plan.error = "no design unit given; usage: vopt [<library>.]<top>... -o <name>";
        return plan;
    }
    plan.logFile = p.value("-l");
    const std::string work = p.value("-work", "work");
    std::vector<std::string> stands;
    if (const std::string of = parseDesignUnit(p.positional.front()).library;
        !of.empty() && p.has("-work") && lower(of) != lower(work))
        stands.insert(stands.end(), {"-lib", work});
    for (const Option& o : p.options) {
        if (o.name == "-L")
            stands.insert(stands.end(), {"-L", o.values.front()});
        else if (o.name == "-g" || o.name == "-G")
            stands.push_back(o.name + o.values.front());
    }
    const std::string name = p.value("-o");
    for (const std::string& text : p.positional) {
        const DesignUnitName u = parseDesignUnit(text);
        const std::string lib = u.library.empty() ? work : u.library;
        if (!resolveLibrary(lib, ctx.libs, ctx.dirExists)) {
            plan.error = "library '" + lib + "' not found; create it with: vlib " + lib;
            return plan;
        }
        if (lower(u.unit) == lower(name)) {
            plan.error =
                "the name '" + name + "' given with -o is the design unit itself; choose another one";
            return plan;
        }
        stands.push_back(u.library.empty() ? lib + "." + text : text);
    }
    if (name.empty()) {
        plan.warnings.push_back(
            "(lvdsim) vopt without -o <name> does nothing: there is no optimisation step");
        return plan;
    }
    if (name.find_first_of(".()=[]#; \t") != std::string::npos) {
        plan.error = "'" + name + "' cannot be the name of a design";
        return plan;
    }
    plan.optimized.emplace_back(name, joinWords(stands));
    plan.message = "'" + name + "' now stands for: " + joinWords(stands) + "\n";
    return plan;
}

// A file of -sv_lib in the directory of -sv_root, unless it has a full path already.
std::string underRoot(const std::string& root, const std::string& file) {
    const bool drive = file.size() > 1 && file[1] == ':';
    if (root.empty() || file.empty() || drive || file[0] == '/' || file[0] == '\\')
        return file;
    return root.back() == '/' || root.back() == '\\' ? root + file : root + "/" + file;
}

Plan planVsim(std::vector<std::string> args, const Context& ctx) {
    Plan plan;
    const bool strict = takeStrict(args);
    args = withOptimizedNames(args, ctx);

    const Parsed p = parseArgs(args, vsimOptions(), ctx, strict, plan, &plan.plusargs);
    if (!plan.ok())
        return plan;

    for (const char* n : {"-pli", "-foreign"})
        if (p.has(n))
            unsupported(std::string("option '") + n + "'", ctx, strict, plan);
    if (!plan.ok())
        return plan;

    const bool batch = p.has("-c") || p.has("-batch");
    if (p.has("-view")) {
        if (batch)
            plan.error = "-view shows a waveform in the GUI, it does not go with -c";
        else if (!p.positional.empty())
            plan.error = "-view shows a waveform without a simulation: the design unit '" +
                         p.positional.front() + "' does not go with it";
        if (plan.ok()) {
            plan.gui = true;
            for (const std::string& f : p.allValues("-view"))
                plan.guiArgs.insert(plan.guiArgs.end(), {"-view", f});
            for (const std::string& s : p.allValues("-do"))
                plan.guiArgs.insert(plan.guiArgs.end(), {"-do", s});
        }
        return plan;
    }
    const bool gui = !batch;
    // Without a design the script of -do loads one itself, with vsim.
    const bool noDesign = p.positional.empty();
    if (noDesign && (gui || !p.has("-do") || ctx.compatTcl.empty())) {
        plan.error = "no design unit given; usage: vsim -c [options] [<library>.]<top>";
        return plan;
    }
    if (batch)
        plan.logFile = p.value("-l");
    else if (p.has("-l"))
        plan.warnings.push_back(
            "(lvdsim) -l <file> has no effect in GUI mode; the transcript can be saved there");

    // Several design units are elaborated together as top levels, e.g. `vsim work.top work.glbl`. NVC
    // elaborates all of them from the work library, so every unit must come from the same library.
    std::vector<DesignUnitName> units;
    for (const std::string& text : p.positional) {
        const DesignUnitName u = parseDesignUnit(text);
        if (u.unit.empty()) {
            plan.error = "invalid design unit '" + text + "'";
            return plan;
        }
        if (!u.architecture.empty())
            plan.warnings.push_back("(lvdsim) architecture selection '(" + u.architecture +
                                    ")' is ignored, the last analysed one is used");
        units.push_back(u);
        plan.designUnits.push_back(text);
    }
    if (noDesign) {
        std::string useless;
        for (const Option& o : p.options)
            if (o.name != "-c" && o.name != "-batch" && o.name != "-do" && o.name != "-l")
                useless += " " + o.name;
        for (const std::string& a : plan.plusargs)
            useless += " " + a;
        if (!useless.empty())
            plan.warnings.push_back("(lvdsim) without a design unit these have no effect, give them to the "
                                    "vsim command in the script:" +
                                    useless);
        NvcCall call;
        call.args = ctx.nvcGlobalArgs;
        call.args.push_back("--do");
        addScripts(p.allValues("-do"), ctx, plan, call.args);
        plan.calls.push_back(std::move(call));
        return plan;
    }
    const DesignUnitName& first = units.front();
    const std::string lib =
        !first.library.empty() ? first.library : p.value("-lib", p.value("-work", "work"));
    for (const DesignUnitName& u : units) {
        if (!u.library.empty() && u.library != lib) {
            plan.error = "design units '" + lib + "." + first.unit + "' and '" + u.library + "." + u.unit +
                         "' are in different libraries; all top levels must be in one library";
            return plan;
        }
    }

    NvcCall call;
    call.args = ctx.nvcGlobalArgs;
    // Without --std nvc elaborates with the standard the design was analysed with (vcom -93 ...).
    if (ctx.stdIsSet) {
        std::string std;
        if (!takeDefaultStandard(ctx, plan, std))
            return plan;
        call.args.push_back("--std=" + std);
    }
    if (!addLibraryArgs(lib, p.allValues("-L"), ctx, plan, call.args))
        return plan;

    // Generic overrides. nvc has one form (-gNAME=VALUE), which also replaces values set in a generic map, so
    // -g and -G map to the same thing. nvc refuses a name given twice: -G wins over -g, otherwise the last
    // wins.
    std::vector<GenericOverride> generics;
    for (const Option& o : p.options) {
        if (o.name != "-g" && o.name != "-G")
            continue;
        std::string gerr;
        auto g = parseGeneric(o.name, o.values.front(), units, &gerr);
        if (!g) {
            plan.error = gerr;
            return plan;
        }
        const auto same = std::find_if(generics.begin(), generics.end(), [&](const GenericOverride& x) {
            return lower(x.name) == lower(g->name);
        });
        if (same == generics.end()) {
            generics.push_back(std::move(*g));
        } else if (g->all || !same->all) {
            if (g->all == same->all && g->value != same->value)
                plan.warnings.push_back("(lvdsim) generic " + g->name + " is given more than once; using " +
                                        g->value);
            *same = std::move(*g);
        }
    }

    // C functions imported with DPI-C: a global option of nvc, which adds the extension itself.
    for (const std::string& f : p.allValues("-sv_lib"))
        call.args.push_back("--dpi-lib=" + underRoot(p.value("-sv_root"), f));
    if (p.has("-sv_root") && !p.has("-sv_lib"))
        plan.warnings.push_back("(lvdsim) -sv_root has no effect without -sv_lib");

    call.args.push_back("-e");
    std::vector<std::string> switches =
        p.nvcOptions; // independent of each other: one order, however they were given
    std::sort(switches.begin(), switches.end());
    for (const std::string& o : switches) // --no-specify includes --no-timing-checks
        if (o != "--no-timing-checks" || !p.has("+nospecify"))
            call.args.push_back(o);
    for (const GenericOverride& g : generics)
        call.args.push_back(nvcGenericArg(g));

    // SDF back-annotation: -sdfmax [<instance>=]<file> becomes nvc -e --sdf=max=[<instance>=]<file>, in the
    // order given (needs the fork, change set 38).
    static const std::pair<const char*, const char*> kSdfOptions[] = {
        {"-sdfmin", "min"}, {"-sdftyp", "typ"}, {"-sdfmax", "max"}};
    for (const Option& o : p.options)
        for (const auto& [name, which] : kSdfOptions)
            if (o.name == name)
                call.args.push_back(std::string("--sdf=") + which + "=" + o.values.front());

    for (const DesignUnitName& u : units)
        call.args.push_back(u.unit);

    // Code coverage: nvc collects it when the design is elaborated with --cover=<kinds> and writes the
    // database named by --cover-file (default <top>.ncdb in the working directory).
    if (p.has("-coverage")) {
        std::vector<cov::Kind> kinds;
        if (p.has("-lvdcover")) {
            const std::string text = p.value("-lvdcover");
            kinds = cov::parseKinds(text);
            if (kinds.empty())
                plan.warnings.push_back("(lvdsim) -lvdcover '" + text +
                                        "' names no coverage kind; every kind is collected");
        }
        plan.coverageFile = p.value("-lvdcoverfile", lower(first.unit) + ".ncdb");
        cov::addElaborationOptions(call.args, kinds, plan.coverageFile);
    } else if (p.has("-lvdcover") || p.has("-lvdcoverfile")) {
        plan.warnings.push_back("(lvdsim) -lvdcover and -lvdcoverfile have no effect without -coverage");
    }

    // Waveform output: -lvdlive (live stream), -lvdwave (FST as named), -wlf (FST, extension replaced).
    std::string wave = p.value("-lvdwave");
    bool live = false;
    if (wave.empty() && p.has("-lvdlive")) {
        wave = p.value("-lvdlive");
        live = true;
    }
    if (wave.empty() && p.has("-wlf")) {
        wave = p.value("-wlf");
        wave = endsWith(lower(wave), ".wlf") ? wave.substr(0, wave.size() - 4) + ".fst" : wave + ".fst";
    }
    if (gui) {
        if (!wave.empty())
            plan.warnings.push_back("(lvdsim) waveform file options are ignored in GUI mode; the GUI records "
                                    "its own live waveform");
        wave = ctx.guiWaveFile;
        live = true;
    }
    // Which signals are recorded from the start. Without the option nvc records all of them, and one that
    // does not know --log is not asked to do anything else.
    const std::string recorded = lower(p.value("-lvdlog", "all"));
    if (recorded != "all" && recorded != "none") {
        plan.error = "vsim: -lvdlog takes all or none, not '" + p.value("-lvdlog") + "'";
        return plan;
    }
    // Every word is a signal of its own: the GUI would not cope with the millions of a large memory. It reads
    // those from the simulator instead.
    const std::string arrayLimit = p.value("-lvdarraylimit", gui ? "65536" : "");
    if (p.has("-lvdarraylimit") &&
        (arrayLimit.empty() || arrayLimit.size() > 9 || arrayLimit.front() == '0' ||
         arrayLimit.find_first_not_of("0123456789") != std::string::npos)) {
        plan.error = "vsim: -lvdarraylimit takes a number of elements, not '" + arrayLimit + "'";
        return plan;
    }
    auto addWave = [&] {
        if (recorded == "none" && !wave.empty())
            call.args.push_back("--log=none");
        // Arrays of composite elements (memories) are only in the waveform when asked for.
        if (p.has("-lvdarrays") && !wave.empty())
            call.args.push_back("--dump-arrays" + (arrayLimit.empty() ? "" : "=" + arrayLimit));
        if (live)
            call.args.push_back("--format=live");
        if (!wave.empty())
            call.args.push_back("--wave=" + wave);
    };

    if (p.has("-lvdarrays") && !gui && wave.empty())
        plan.warnings.push_back(
            "(lvdsim) -lvdarrays has no effect without a waveform (-wlf, -lvdwave or -lvdlive)");
    if (p.has("-lvdlog") && !gui && wave.empty())
        plan.warnings.push_back(
            "(lvdsim) -lvdlog has no effect without a waveform (-wlf, -lvdwave or -lvdlive)");

    std::vector<std::string> scripts;
    if (gui || p.has("-do"))
        addScripts(p.allValues("-do"), ctx, plan, scripts, gui);

    if (gui) {
        call.args.push_back("-i");
        addWave();
        call.args.insert(call.args.end(), plan.plusargs.begin(), plan.plusargs.end());
        plan.gui = true;
        plan.guiArgs = args;
        if (!ctx.guiWaveFile.empty()) {
            plan.startupScripts = scripts;
            plan.calls.push_back(std::move(call));
        } else {
            plan.files.clear(); // the command line tool only validates; the GUI writes its own
        }
        return plan;
    }

    if (!p.has("-do")) {
        call.args.push_back("-i");
        addWave();
    } else {
        call.args.push_back("--do");
        addWave();
        call.args.insert(call.args.end(), scripts.begin(), scripts.end());
    }
    call.args.insert(call.args.end(), plan.plusargs.begin(), plan.plusargs.end());
    plan.calls.push_back(std::move(call));
    return plan;
}

} // namespace lvd::tools
