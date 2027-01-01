// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_support.hpp"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <environment.hpp>
#include <filesystem>
#include <fstream>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using namespace lvd::tools;

namespace {

fs::path freshDir(const char* tag) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path d = fs::temp_directory_path() / (std::string("lvd_env_") + tag + std::to_string(stamp));
    fs::create_directories(d);
    return d;
}

void touch(const fs::path& p) {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << "x";
}

#ifdef _WIN32
const char* kNvcName = "nvc.exe";
#else
const char* kNvcName = "nvc";
#endif

} // namespace

TEST_CASE("a bundled nvc is found next to the program") {
    const fs::path root = freshDir("a");
    touch(root / "nvc" / "bin" / kNvcName);
    touch(root / "nvc" / "lib" / "std" / "_index");
    const auto b = findBundledNvc(root.string());
    REQUIRE(b.has_value());
    CHECK(b->exe.find(kNvcName) != std::string::npos);
    CHECK(b->libDir.size() >= 7);
    CHECK(b->libDir.substr(b->libDir.size() - 7) == "nvc/lib");
#ifdef _WIN32
    CHECK(!b->dllDir.empty());
#endif
}

TEST_CASE("a bundled nvc is found one directory up (bin/ layout)") {
    const fs::path root = freshDir("b");
    touch(root / "bin" / "placeholder");
    touch(root / "nvc" / "bin" / kNvcName);
    touch(root / "nvc" / "lib" / "std" / "_index");
    REQUIRE(findBundledNvc((root / "bin").string()).has_value());
}

TEST_CASE("a bundled nvc is found in the resources of a macOS bundle") {
    const fs::path contents = freshDir("mac") / "lvdsim.app" / "Contents";
    touch(contents / "MacOS" / "placeholder");
    touch(contents / "Resources" / "nvc" / "bin" / kNvcName);
    touch(contents / "Resources" / "nvc" / "lib" / "std" / "_index");
    REQUIRE(findBundledNvc((contents / "MacOS").string()).has_value());
}

TEST_CASE("an incomplete bundle is not used") {
    const fs::path noLib = freshDir("c");
    touch(noLib / "nvc" / "bin" / kNvcName);
    CHECK(!findBundledNvc(noLib.string()).has_value());
    const fs::path noExe = freshDir("d");
    touch(noExe / "nvc" / "lib" / "std" / "_index");
    CHECK(!findBundledNvc(noExe.string()).has_value());
    CHECK(!findBundledNvc("").has_value());
}

TEST_CASE("the environment variables decide what is used") {
    const TempDir d;
    d.write("my.ini", "[Library]\nunisim = /v/unisim\n");
    d.write("tcl/lvdcompat.tcl", "# here\n");
    const ScopedEnv vars[] = {{"LVDSIM_INI", d.file("my.ini")},
                              {"LVDSIM_NVC", "/opt/nvc"},
                              {"LVDSIM_GUI", "/opt/gui"},
                              {"LVDSIM_NVC_DLLDIR", "/opt/dll"},
                              {"LVDSIM_NVC_LIBDIR", "/opt/lib"},
                              {"LVDSIM_TCL_DIR", d.file("tcl")},
                              {"LVDSIM_NVC_OPTS", " -M 64m\t-H 1g "},
                              {"LVDSIM_STD", "2002"},
                              {"LVDSIM_STRICT", "1"}};
    const Environment e = discoverEnvironment();
    CHECK(e.iniPath == d.file("my.ini"));
    CHECK(e.nvc == "/opt/nvc");
    CHECK(e.guiExe == "/opt/gui");
    CHECK(e.processOptions().pathPrepend == std::vector<std::string>{"/opt/dll"});
    CHECK(e.ctx.libs.pathOf("unisim") == "/v/unisim");
    CHECK(e.ctx.nvcGlobalArgs ==
          std::vector<std::string>{"-L", ".", "-L", "/opt/lib", "-M", "64m", "-H", "1g"});
    CHECK(fs::equivalent(e.ctx.compatTcl, d.file("tcl/lvdcompat.tcl")));
    CHECK(e.ctx.defaultStd == "02");
    CHECK(e.ctx.strict);
    CHECK(e.ctx.dirExists(d.str()));
    CHECK_FALSE(e.ctx.dirExists(d.file("my.ini")));
}

TEST_CASE("without environment variables nvc comes from the PATH, with a larger heap") {
    const TempDir d;
    const ScopedEnv vars[] = {
        {"LVDSIM_INI", d.file("none.ini")}, {"LVDSIM_NVC", ""},        {"LVDSIM_GUI", ""},
        {"LVDSIM_NVC_DLLDIR", ""},          {"LVDSIM_NVC_LIBDIR", ""}, {"LVDSIM_TCL_DIR", ""},
        {"LVDSIM_NVC_OPTS", "-H 1g"},       {"LVDSIM_STD", ""},        {"LVDSIM_STRICT", ""}};
    const Environment e = discoverEnvironment();
    CHECK_FALSE(e.nvc.empty());
    CHECK(e.ctx.libs.entries().empty());
    CHECK(e.ctx.nvcGlobalArgs == std::vector<std::string>{"-L", ".", "-M", kDefaultNvcUnitHeap, "-H", "1g"});
    CHECK_FALSE(e.ctx.strict);
    CHECK_FALSE(e.ctx.stdIsSet);
    CHECK(e.processOptions().pathPrepend.empty());
}

TEST_CASE("reading a text file that is none") {
    const TempDir d;
    CHECK(readTextFile(d.write("a.txt", "a\r\nb")) == "a\r\nb");
    CHECK_FALSE(readTextFile(d.str()).has_value());
    CHECK_FALSE(readTextFile(d.file("none")).has_value());
#ifndef _WIN32
    fs::permissions(d.file("a.txt"), fs::perms::none);
    if (geteuid() != 0) // root reads everything
        CHECK_FALSE(readTextFile(d.file("a.txt")).has_value());
#endif
}
