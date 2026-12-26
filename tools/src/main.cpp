// SPDX-License-Identifier: GPL-3.0-or-later
// lvdsim-cli: one binary that behaves as vlib, vmap, vdir, vdel, vcom, vlog, vopt or vsim depending on the
// name it is started with (copies or links named like the tool), or as `lvdsim-cli <tool> ...`. The
// environment variables it understands are listed in docs/command-compat.md.
#include "environment.hpp"
#include "plan_files.hpp"
#include "process.hpp"
#include "project_cli.hpp"
#include "transcript_filter.hpp"
#include "translate.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#endif

namespace fs = std::filesystem;
using namespace lvd::tools;

namespace {

std::string toolNameFromProgram(const std::string& argv0) {
    std::string stem = fs::path(argv0).stem().string();
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return stem;
}

/// Prints to the terminal and, with -l, to the log file as well (there with plain line ends).
class Output {
public:
    /// Returns false when the file cannot be written.
    bool openLog(const std::string& path) {
        log_.open(fs::path(path), std::ios::binary | std::ios::trunc);
#ifdef _WIN32
        _setmode(_fileno(stdout), _O_BINARY); // the simulator's output comes with its own line ends
#endif
        return log_.is_open();
    }
    bool logging() const { return log_.is_open(); }
    void out(const std::string& text) {
        std::cout << text << std::flush;
        toLog(text);
    }
    void err(const std::string& text) {
        std::cerr << text << std::flush;
        toLog(text);
    }

private:
    void toLog(std::string text) {
        if (!log_.is_open())
            return;
        std::erase(text, '\r');
        log_ << text << std::flush;
    }
    std::ofstream log_;
};

int execute(const Plan& plan, const std::string& tool, const Environment& env) {
    Output output;
    const auto fail = [&](const std::string& text) {
        output.err("** Error: (" + tool + ") " + text + "\n");
        return 1;
    };
    if (!plan.logFile.empty() && !output.openLog(plan.logFile))
        return fail("cannot write the log file '" + plan.logFile + "'");

    for (const std::string& w : plan.warnings)
        output.err("** Warning: " + w + "\n");
    if (!plan.ok())
        return fail(plan.error);

    if (plan.gui) {
        std::vector<std::string> argv{env.guiExe};
        argv.insert(argv.end(), plan.guiArgs.begin(), plan.guiArgs.end());
        const ProcessResult r = runProcess(argv, env.processOptions());
        if (!r.started)
            return fail(r.error + "; set LVDSIM_GUI to the lvdsim-gui executable");
        return r.exitCode;
    }

    const std::string problem =
        applyPlanFiles(plan, env.iniPath, [&output](const std::string& text) { output.out(text); });
    if (!problem.empty())
        return fail(problem);

    std::vector<std::string> tempPaths;
    for (const TempFile& f : plan.files) {
        std::error_code ec;
        fs::create_directories(fs::path(f.path).parent_path(), ec);
        std::ofstream out(fs::path(f.path), std::ios::binary | std::ios::trunc);
        out << f.contents;
        tempPaths.push_back(f.path);
    }

    ProcessOptions options = env.processOptions();
    options.endWithParent = true;
    const SessionKeys keys = newSessionKeys();
    options.env.push_back(keys.environment());
    TranscriptFilter transcript(
        keys.output, [&output](const std::string& text) { output.out(text); },
        [&output](const std::string& text) { output.err(text); });
    if (plan.transcriptRequests)
        options.onOutput = [&transcript](const std::string& text) { transcript.feed(text); };
    else if (output.logging())
        options.onOutput = [&output](const std::string& text) { output.out(text); };
    int rc = 0;
    for (const NvcCall& call : plan.calls) {
        std::vector<std::string> argv{env.nvc};
        argv.insert(argv.end(), call.args.begin(), call.args.end());
        const ProcessResult r = runProcess(argv, options);
        if (!r.started) {
            rc = fail(r.error + "; set LVDSIM_NVC to the nvc executable");
            break;
        }
        transcript.finish();
        if (r.exitCode != 0) {
            rc = r.exitCode;
            break;
        }
    }

    for (const std::string& t : tempPaths) {
        std::error_code ec;
        fs::remove(t, ec);
        fs::remove(fs::path(t).parent_path(), ec); // only succeeds if empty
    }
    return rc;
}

/// `--hex-arguments x<hex>...`: how a script hands over words that its Tcl would take for a redirection.
std::vector<std::string> decodeArguments(const std::vector<std::string>& args) {
    if (args.empty() || args.front() != "--hex-arguments")
        return args;
    std::vector<std::string> out;
    for (std::size_t i = 1; i < args.size(); ++i) {
        std::string word;
        for (std::size_t k = 1; k + 1 < args[i].size(); k += 2)
            word += static_cast<char>(std::strtoul(args[i].substr(k, 2).c_str(), nullptr, 16));
        out.push_back(word);
    }
    return out;
}

/// A vsim that a script started (it has LVDSIM_LINK) does not outlive the simulator that runs the script.
void endWithSimulator() {
    if (!environmentValue("LVDSIM_LINK").empty())
        endWithParentProcess();
}

constexpr const char* kTools = "vlib, vmap, vdir, vdel, vcom, vlog, vopt, vsim, compile, regress or project";

/// -version and -help. Returns false when args ask for neither.
bool answerAboutTool(const std::string& tool, const std::vector<std::string>& args) {
    const auto given = [&args](std::string_view name) {
        return std::any_of(args.begin(), args.end(), [&](const std::string& a) {
            return a == name || (a[0] == '-' && a.substr(1) == name);
        });
    };
    if (given("-version")) {
        std::cout << tool << " (lvdsim) " << LVDSIM_VERSION << "\n";
        const Environment env = discoverEnvironment();
        ProcessOptions o = env.processOptions();
        o.capture = true;
        const ProcessResult r = runProcess({env.nvc, "--version"}, o);
        if (r.started && r.exitCode == 0)
            std::cout << r.output.substr(0, r.output.find_first_of("\r\n")) << "\n";
        else
            std::cout << "nvc: not found (LVDSIM_NVC names the executable)\n";
        return true;
    }
    if (given("-help")) {
        const std::string help = toolHelp(tool);
        if (!help.empty())
            std::cout << help;
        else
            std::cout << "usage: lvdsim-cli <tool> [options]\n"
                         "Runs one of the lvdsim tools: "
                      << kTools
                      << ".\nEach of the first eight is also a program of its own; `<tool> -help` lists its "
                         "options. compile, "
                         "regress and\nproject work on a project file (docs/projects.md).\n";
        return true;
    }
    return false;
}

} // namespace

int main(int argc, char** argv) {
    endWithSimulator();
    std::vector<std::string> args = decodeArguments(programArguments(argc, argv));
    std::string tool = toolNameFromProgram(argc > 0 ? argv[0] : "");
    if (tool == "lvdsim-cli" || tool == "lvdsim") {
        if (args.empty()) {
            std::cerr
                << "usage: lvdsim-cli <vlib|vmap|vdir|vdel|vcom|vlog|vopt|vsim|compile|regress|project> "
                   "[options]\n";
            return 2;
        }
        if (args.front().starts_with('-') && answerAboutTool("lvdsim-cli", {args.front()}))
            return 0;
        tool = args.front();
        args.erase(args.begin());
    }

    const Planner planner = plannerFor(tool);
    if (planner != nullptr && answerAboutTool(tool, args))
        return 0;

    const Environment env = discoverEnvironment();
    // Project commands (docs/projects.md): they run several nvc calls themselves instead of producing a plan.
    using ProjectCommand = int (*)(const std::vector<std::string>&, const Environment&);
    static const std::pair<const char*, ProjectCommand> kProjectCommands[] = {
        {"compile", runCompileCommand}, {"regress", runRegressCommand}, {"project", runProjectCommand}};
    for (const auto& [name, run] : kProjectCommands)
        if (tool == name)
            return run(args, env);

    if (planner == nullptr) {
        std::cerr << "lvdsim-cli: unknown tool '" << tool << "' (expected " << kTools << ")\n";
        return 2;
    }
    return execute(planner(args, env.ctx), tool, env);
}
