// SPDX-License-Identifier: GPL-3.0-or-later
// What a user chooses in the Start Simulation and Compile dialogs, turned into the words of a vsim, vcom or
// vlog command and back. Nothing here knows nvc: the words go through the planners of translate.hpp, as if
// they had been typed.
#pragma once

#include "project.hpp"

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace lvd::tools {

struct SdfChoice {
    enum class Corner { Min, Typ, Max } corner = Corner::Typ;
    std::string instance; ///< /top/dut; empty: the whole design
    std::string file;
    bool operator==(const SdfChoice&) const = default;
};

struct SimChoices {
    std::string library = "work";
    /// Units of the library, the first is the root; "other.unit" for one of another library. An architecture
    /// stays: "unit(rtl)".
    std::vector<std::string> tops;
    std::vector<std::pair<std::string, std::string>>
        generics; ///< name (or path) and value as vsim -g has them
    std::vector<SdfChoice> sdf;
    bool coverage = false;
    std::string coverageKinds; ///< -lvdcover; empty: every kind
    std::string coverageFile;  ///< -lvdcoverfile; empty: <top>.ncdb
    std::vector<std::string> searchLibraries;
    bool noTimingChecks = false;
    bool recordMemories = false;
    bool recordAll = false;            ///< -lvdlog all; without it the setting of the window decides
    std::string startup;               ///< a script file, or commands separated by ;
    std::vector<std::string> plusargs; ///< +name or +name=value for the design, not vsim's own such as +acc
    std::vector<std::string> extra;    ///< other vsim options, as typed; also those given again
    bool operator==(const SimChoices&) const = default;
};

/// The words after `vsim`; the design units come last.
std::vector<std::string> vsimWords(const SimChoices& c);
/// Reads the words of an earlier start. Options the dialog has no field for go to `extra`. vsimWords() of the
/// result means the same to planVsim(): of an option given twice the first counts, and the others stay after
/// it.
SimChoices simChoices(const std::vector<std::string>& vsimWords);

struct CompileChoices {
    std::string library = "work";
    std::vector<std::string> files; ///< in compile order
    std::string vhdlStd = "08";     ///< 93, 02, 08 or 19
    bool relaxed = false;           ///< vcom -explicit
    bool psl = false;               ///< vcom -lvdpsl
    bool checkSynthesis = false;    ///< vcom -check_synthesis
    bool allSystemVerilog = false;  ///< .v files are SystemVerilog as well
    bool singleUnit = false;        ///< vlog -mfcu
    std::vector<std::string> defines;
    std::vector<std::string> incdirs;
    std::vector<std::string> searchLibraries;
    std::vector<std::string> extraVcom, extraVlog;
    bool operator==(const CompileChoices&) const = default;
};

struct ToolCommand {
    std::string tool; ///< vcom or vlog
    std::vector<std::string> words;
    std::vector<std::string> files; ///< the source files among the words
};

/// One command per run of neighbouring files with the same language, in the order of the files (several when
/// one command line would be too long).
std::vector<ToolCommand> compileCommands(const CompileChoices& c);
/// Why these choices cannot be compiled ("no files"); empty when they can.
std::string compileProblem(const CompileChoices& c);
/// The files so that each comes after those it uses (found by the unit scanner), otherwise as given.
std::vector<std::string>
sortedForCompile(const std::vector<std::string>& files,
                 const std::function<std::optional<std::string>(const std::string&)>& readFile);
/// The choices with only the files that are named, for compiling a unit again.
CompileChoices onlyFiles(CompileChoices c, const std::vector<std::string>& files);

} // namespace lvd::tools
