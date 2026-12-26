// SPDX-License-Identifier: GPL-3.0-or-later
#include "plan_files.hpp"

#include "environment.hpp"
#include "libraries.hpp"
#include "library_map.hpp"

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace lvd::tools {

namespace {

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
    std::ofstream out(fs::path(iniPath), std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    return !out.fail();
}

} // namespace

std::string applyPlanFiles(const Plan& plan, const std::string& iniPath,
                           const std::function<void(const std::string&)>& print) {
    if (!plan.ok())
        return plan.error;
    for (const std::string& d : plan.directories) {
        std::error_code ec;
        fs::create_directories(d, ec);
        if (ec)
            return "cannot create directory '" + d + "': " + ec.message();
    }
    if (!updateMappings(plan, iniPath))
        return "cannot write '" + iniPath + "'";
    if (!plan.deleteLibrary.empty()) {
        const std::string problem = deleteLibrary(plan.deleteLibrary);
        if (!problem.empty())
            return problem;
        print("Deleted library '" + plan.deleteLibrary + "'.\n");
    }
    if (!plan.message.empty())
        print(plan.message);
    for (const TempFile& f : plan.keepFiles) {
        std::ofstream out(fs::path(f.path), std::ios::binary | std::ios::trunc);
        out << f.contents;
    }
    return {};
}

} // namespace lvd::tools
