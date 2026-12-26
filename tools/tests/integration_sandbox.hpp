// SPDX-License-Identifier: GPL-3.0-or-later
// What the tests with the real tools and a real nvc share: where nvc is, and a scratch directory.
#pragma once

#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <process.hpp>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define LVD_PID _getpid()
#else
#include <unistd.h>
#define LVD_PID getpid()
#endif

namespace fs = std::filesystem;
using namespace lvd::tools;

namespace {

std::string envOr(const char* name, const std::string& fallback) {
    const char* v = std::getenv(name);
    return (v != nullptr && *v != '\0') ? v : fallback;
}

struct Nvc {
    std::string exe, libDir, dllDir;
    bool found = false;
};

Nvc findNvc() {
    Nvc n;
    const fs::path build = LVD_KERNEL_BUILD;
#ifdef _WIN32
    const std::string defaultExe = (build / "bin" / "nvc.exe").generic_string();
    const std::string defaultDll = fs::exists("C:/msys64/mingw64/bin") ? "C:/msys64/mingw64/bin" : "";
#else
    const std::string defaultExe = (build / "bin" / "nvc").generic_string();
    const std::string defaultDll;
#endif
    n.exe = envOr("LVDSIM_NVC", defaultExe);
    n.libDir = envOr("LVDSIM_NVC_LIBDIR", (build / "lib").generic_string());
    n.dllDir = envOr("LVDSIM_NVC_DLLDIR", defaultDll);
    n.found = fs::exists(n.exe);
    return n;
}

// A scratch directory per test case, removed afterwards.
struct Sandbox {
    fs::path dir;
    Nvc nvc = findNvc();

    Sandbox() {
        dir = fs::temp_directory_path() / ("lvdsim_it_" + std::to_string(LVD_PID));
        fs::remove_all(dir);
        fs::create_directories(dir);
    }
    ~Sandbox() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    void write(const std::string& name, const std::string& text) const {
        std::ofstream(dir / name, std::ios::binary) << text;
    }

    ProcessResult run(const std::string& tool, std::vector<std::string> args,
                      std::vector<std::pair<std::string, std::string>> extraEnv = {}) const {
        std::vector<std::string> argv{LVD_CLI_EXE, tool};
        argv.insert(argv.end(), args.begin(), args.end());
        ProcessOptions o;
        o.workingDir = dir.string();
        o.capture = true;
        o.env = {{"LVDSIM_NVC", nvc.exe}, {"LVDSIM_NVC_LIBDIR", nvc.libDir}};
        if (!nvc.dllDir.empty())
            o.env.emplace_back("LVDSIM_NVC_DLLDIR", nvc.dllDir);
        o.env.insert(o.env.end(), extraEnv.begin(), extraEnv.end());
        return runProcess(argv, o);
    }

    /// nvc itself (not through the tools), in the sandbox.
    ProcessResult nvcRun(std::vector<std::string> args) const {
        std::vector<std::string> argv{nvc.exe, "-L", nvc.libDir};
        argv.insert(argv.end(), args.begin(), args.end());
        ProcessOptions o;
        o.workingDir = dir.string();
        o.capture = true;
        if (!nvc.dllDir.empty())
            o.pathPrepend.push_back(nvc.dllDir);
        return runProcess(argv, o);
    }
};

} // namespace

#define REQUIRE_NVC(sb)                                                                                      \
    if (!(sb).nvc.found)                                                                                     \
    SKIP("nvc not found (set LVDSIM_NVC); looked for " + (sb).nvc.exe)
