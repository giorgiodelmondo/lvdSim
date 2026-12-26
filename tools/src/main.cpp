// SPDX-License-Identifier: GPL-3.0-or-later
// lvdsim-cli: one binary that behaves as vlib, vmap, vdir, vdel, vcom, vlog, vopt or vsim depending on the name it
// is started with (copies or links named like the tool), or as `lvdsim-cli <tool> ...`. The environment
// variables it understands are listed in docs/command-compat.md.
#include "environment.hpp"
#include "libraries.hpp"
#include "library_map.hpp"
#include "process.hpp"
#include "project_cli.hpp"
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

/// Prints to the terminal and, with -l, to the log file as well (there with plain line ends). Output of a
/// simulator whose script uses `transcript file` also goes to the file named there.
class Output {
public:
    /// Returns false when the file cannot be written.
    bool openLog(const std::string& path) {
        log_.open(path, std::ios::binary | std::ios::trunc);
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

    /// Output as it comes from the simulator. A line "@@lvd transcript file <name>" is a request, not text.
    void simulatorOutput(const std::string& text) {
        pending_ += text;
        for (;;) {
            if (pending_.starts_with(kRequest)) {
                const std::size_t nl = pending_.find('\n');
                if (nl == std::string::npos)
                    return;
                std::string name = pending_.substr(kRequest.size(), nl - kRequest.size());
                pending_.erase(0, nl + 1);
                std::erase(name, '\r');
                chooseFile(name);
                continue;
            }
            const std::size_t at = pending_.find(kRequestLine);
            if (at == std::string::npos)
                break;
            show(pending_.substr(0, at + 1));
            pending_.erase(0, at + 1);
        }
        // The end is held back while it can still become a request: a line end is shown at once.
        std::size_t keep = std::min(pending_.size(), kRequest.size());
        while (keep > 0 && !(kRequest.starts_with(std::string_view(pending_).substr(pending_.size() - keep)) &&
                             (keep == pending_.size() || pending_[pending_.size() - keep - 1] == '\n')))
            --keep;
        show(pending_.substr(0, pending_.size() - keep));
        pending_.erase(0, pending_.size() - keep);
    }
    void simulatorEnded() {
        show(pending_);
        pending_.clear();
    }

private:
    static constexpr std::string_view kRequest = "@@lvd transcript file ";
    static constexpr std::string_view kRequestLine = "\n@@lvd transcript file ";

    void show(const std::string& text) {
        out(text);
        std::string plain = text;
        std::erase(plain, '\r');
        if (transcript_.is_open())
            transcript_ << plain << std::flush;
    }
    void chooseFile(const std::string& name) {
        if (transcript_.is_open())
            transcript_.close();
        transcript_.clear();
        if (name.empty())
            return;
        transcript_.open(name, std::ios::binary | std::ios::trunc);
        if (!transcript_.is_open())
            err("** Warning: (lvdsim) transcript file: cannot write '" + name + "'\n");
    }
    void toLog(std::string text) {
        if (!log_.is_open())
            return;
        std::erase(text, '\r');
        log_ << text << std::flush;
    }
    std::ofstream log_;
    std::ofstream transcript_;
    std::string pending_;
};

/// The ini file with the plan's mappings added and removed. Returns false when it cannot be written.
bool updateMappings(const Plan& plan, const std::string& iniPath) {
    if (plan.mappings.empty() && plan.removedMappings.empty() && plan.optimized.empty())
        return true;
    std::string text = readTextFile(iniPath).value_or("");
    for (const auto& [name, path] : plan.mappings)
        text = withLibraryMapping(text, name, path);
    for (const std::string& name : plan.removedMappings)
        text = withoutLibraryMapping(text, name);
    for (const auto& [name, stands] : plan.optimized)
        text = withLibraryMapping(text, name, stands, "Optimized");
    std::ofstream out(iniPath, std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    return !out.fail();
}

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

    for (const std::string& d : plan.directories) {
        std::error_code ec;
        fs::create_directories(d, ec);
        if (ec)
            return fail("cannot create directory '" + d + "': " + ec.message());
    }

    if (!updateMappings(plan, env.iniPath))
        return fail("cannot write '" + env.iniPath + "'");

    if (!plan.deleteLibrary.empty()) {
        const std::string problem = deleteLibrary(plan.deleteLibrary);
        if (!problem.empty())
            return fail(problem);
        output.out("Deleted library '" + plan.deleteLibrary + "'.\n");
    }

    if (!plan.message.empty())
        output.out(plan.message);

    for (const TempFile& f : plan.keepFiles) {
        std::ofstream out(f.path, std::ios::binary | std::ios::trunc);
        out << f.contents;
    }

    std::vector<std::string> tempPaths;
    for (const TempFile& f : plan.files) {
        std::error_code ec;
        fs::create_directories(fs::path(f.path).parent_path(), ec);
        std::ofstream out(f.path, std::ios::binary | std::ios::trunc);
        out << f.contents;
        tempPaths.push_back(f.path);
    }

    ProcessOptions options = env.processOptions();
    if (plan.transcriptRequests)
        options.onOutput = [&output](const std::string& text) { output.simulatorOutput(text); };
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
        output.simulatorEnded();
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
    std::vector<std::string> args(argv + 1, argv + argc);
    std::string tool = toolNameFromProgram(argc > 0 ? argv[0] : "");
    if (tool == "lvdsim-cli" || tool == "lvdsim") {
        if (args.empty()) {
            std::cerr << "usage: lvdsim-cli <vlib|vmap|vdir|vdel|vcom|vlog|vopt|vsim|compile|regress|project> "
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
