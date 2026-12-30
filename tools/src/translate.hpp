// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "library_map.hpp"

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace lvd::tools {

/// Everything the planners need to know about the environment. All file system access goes through
/// the callbacks so the planners can be tested without touching the disk.
struct Context {
    LibraryMap libs;                                   ///< from lvdsim.ini
    std::function<bool(const std::string&)> dirExists; ///< is there a directory with this path
    std::function<std::optional<std::string>(const std::string&)>
        readFile;         ///< file contents, nullopt if missing
    LibraryMap optimized; ///< names given with vopt -o, each with the vsim arguments it stands for
    std::vector<std::string> nvcGlobalArgs; ///< put in front of every nvc call, e.g. {"-L", "<libdir>"}
    std::string compatTcl;                  ///< path of tcl/compat/lvdcompat.tcl, empty if not found
    std::string toolExe;                    ///< lvdsim-cli, for vcom, vlog and vsim in scripts; empty: none
    std::string tempDir = ".";              ///< where temporary scripts are written
    std::string defaultStd = "08";          ///< VHDL standard without an edition option (93, 00, 02, 08, 19)
    bool stdIsSet = false;                  ///< defaultStd was chosen by the user (LVDSIM_STD)
    std::string stdWarning;                 ///< what to say when defaultStd is used (LVDSIM_STD=87)
    std::string stdError;                   ///< LVDSIM_STD is not an edition: commands that need it fail
    bool strict = false;                    ///< unsupported options are errors instead of warnings
    std::string guiWaveFile;                ///< set by the GUI: live waveform stream nvc should write
};

struct NvcCall {
    std::vector<std::string> args; ///< arguments after the nvc executable
};

struct TempFile {
    std::string path;
    std::string contents;
};

/// Takes the value of LVDSIM_STD, in any spelling (93, 1993, 08, 2008 ...), as the default standard.
void setDefaultStandard(Context& ctx, const std::string& value);

/// What to do for one tool invocation. The planner never executes anything.
struct Plan {
    std::vector<NvcCall> calls;           ///< run in order, stop at the first failure
    std::vector<std::string> directories; ///< create before running
    std::vector<TempFile> files;          ///< write before running, delete afterwards
    std::vector<TempFile> keepFiles;      ///< write before running and keep (library markers)
    std::vector<std::pair<std::string, std::string>>
        mappings;                             ///< library name -> path to record in lvdsim.ini
    std::vector<std::string> removedMappings; ///< library names to take out of lvdsim.ini (vmap -del)
    std::vector<std::pair<std::string, std::string>> optimized; ///< vopt -o: to record in lvdsim.ini
    std::string deleteLibrary; ///< library directory to delete (vdel -all; the caller checks what is in it)
    std::string logFile;       ///< -l: file that gets everything the command prints, empty without
    /// The script uses `transcript file`: the caller reads the output through a TranscriptFilter
    /// (transcript_filter.hpp), which writes the files.
    bool transcriptRequests = false;
    std::vector<std::string> warnings;
    std::string message; ///< informational text for stdout
    std::string error;   ///< non-empty: print and exit with 1, run nothing
    /// vsim -coverage: the coverage database the elaboration writes (relative to the working directory unless
    /// -lvdcoverfile gave an absolute path); empty without coverage.
    std::string coverageFile;
    /// vsim: the plus arguments for the design (+NAME, +NAME=value), in the order given and without vsim's
    /// own
    /// (+notimingchecks, +acc ...). They are in the arguments of the nvc call already.
    std::vector<std::string> plusargs;
    /// vsim: the top levels as they were written ("work.top", "glbl").
    std::vector<std::string> designUnits;

    /// vsim without -c. A plan with gui set carries no calls when produced for the command line tools:
    /// they start the GUI with guiArgs. The GUI itself asks for a plan with Context::guiWaveFile set and
    /// then runs calls[0] as an interactive shell, sending startupScripts to it.
    bool gui = false;
    std::vector<std::string> guiArgs;
    std::vector<std::string> startupScripts; ///< sourced in order once the shell is up (GUI only)
    std::string startupDo; ///< the user's -do script (or one that runs several), run with `do` after
                           ///< startupScripts (GUI only)

    bool ok() const noexcept { return error.empty(); }
};

/// vlib [-type directory] [-unix|-dos] <name>...
Plan planVlib(std::vector<std::string> args, const Context& ctx);
/// vmap [<name> [<path>]]: with a path records a mapping, with a name shows it, without arguments lists all;
/// vmap -del <name>... removes mappings.
Plan planVmap(std::vector<std::string> args, const Context& ctx);
/// vdir [-lib lib] [lib]: lists the units of a library.
Plan planVdir(std::vector<std::string> args, const Context& ctx);
/// vdel [-lib lib] -all: deletes a library directory.
Plan planVdel(std::vector<std::string> args, const Context& ctx);
/// vcom [-work lib] [-93|-2000|-2002|-2008|-2019] [-L lib] [-f file] files...
Plan planVcom(std::vector<std::string> args, const Context& ctx);
/// vlog [-work lib] [-sv] [+define+X=1] [+incdir+dir] [-L lib] [-f file] files...
Plan planVlog(std::vector<std::string> args, const Context& ctx);
/// With -c and -do a design is not needed: the script can load one with vsim.
/// vsim [-c] [-do script|"cmds"] [-lib lib] [-L lib] [-g<name>=<value>] [-G<name>=<value>] [-wlf
/// file|-lvdlive file] [-coverage [-lvdcover kinds] [-lvdcoverfile db]] [lib.]top [+NAME[=value]...]. Generic
/// names may be hierarchical (/top/inst/NAME or inst/NAME) and become nvc's inst.NAME.
Plan planVsim(std::vector<std::string> args, const Context& ctx);

/// The scripts nvc runs, added to `scripts`: the command compatibility layer, what it has to know from here,
/// then the user's scripts (files, or the commands given as they are). They run through the `do` command of
/// the layer, so that each command's result is printed like at the prompt; several run in the order given,
/// from one script, so that whatever ends that one (quit, abort, an error) ends the rest. The files to write
/// come in plan.files. vsim and the tests of a project both start their scripts with this.
void addScripts(const std::vector<std::string>& doArgs, const Context& ctx, Plan& plan,
                std::vector<std::string>& scripts, bool gui = false);

/// True for a plus argument that vsim hands to the design, false for one of its own and any other word.
bool isDesignPlusarg(const std::string& arg);

/// vopt [-work lib] [-L lib] [-g<name>=<value>] top... [-o name]: there is no optimisation step. The name is
/// recorded in lvdsim.ini, and vsim takes it for the top levels and options given here.
Plan planVopt(std::vector<std::string> args, const Context& ctx);

/// The planner of a tool (vlib, vmap, vdir, vdel, vcom, vlog, vopt, vsim), nullptr for any other name.
using Planner = Plan (*)(std::vector<std::string> args, const Context& ctx);
Planner plannerFor(const std::string& tool);

/// The words of a tool's command line in groups: an option together with its values ({"-L", "ieee"}), any
/// other word alone.
std::vector<std::vector<std::string>> optionGroups(const std::string& tool,
                                                   const std::vector<std::string>& args);

/// The value of a generic (vsim -g, a project's `generic`) as nvc expects it: surrounding double quotes
/// removed (a doubled quote inside stands for one), based integers converted to decimal. Everything else
/// (integers, reals, enumeration literals, x"..") is passed as is.
std::string genericValue(const std::string& value);

/// What `<tool> -help` prints, made from the tool's option table; empty for an unknown tool.
std::string toolHelp(const std::string& tool);

/// Replace every "-f file" in args by the whitespace separated words of that file (recursively, quotes
/// group words). Sets *error and returns the input unchanged if a file cannot be read.
std::vector<std::string>
expandArgFiles(const std::vector<std::string>& args,
               const std::function<std::optional<std::string>(const std::string&)>& readFile,
               std::string* error);

/// Splits "work.top(arch)" or "top" into library, unit and architecture (empty if absent).
struct DesignUnitName {
    std::string library;
    std::string unit;
    std::string architecture;
};
DesignUnitName parseDesignUnit(const std::string& text);

} // namespace lvd::tools
