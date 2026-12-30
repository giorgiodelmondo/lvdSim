// SPDX-License-Identifier: GPL-3.0-or-later
#include "test_support.hpp"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <libraries.hpp>
#include <plan_files.hpp>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

using namespace lvd::tools;
namespace fs = std::filesystem;

namespace {

struct Tree {
    fs::path root;
    Tree() {
        root = fs::temp_directory_path() /
               ("lvdsim_libscan_" + std::to_string(reinterpret_cast<std::uintptr_t>(this)));
        fs::remove_all(root);
        fs::create_directories(root);
    }
    ~Tree() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void file(const std::string& rel) const {
        fs::create_directories((root / rel).parent_path());
        std::ofstream(root / rel) << "x";
    }
};

Context ctxWith(const Tree& t) {
    Context c;
    c.dirExists = [](const std::string& p) { return fs::is_directory(p); };
    (void)t;
    return c;
}

} // namespace

TEST_CASE("libraries below the root are found by their marker file") {
    Tree t;
    t.file("work/_NVC_LIB");
    t.file("work/WORK.COUNTER");
    t.file("work/WORK.COUNTER-RTL");
    t.file("work/WORK.COUNTER-FAST");
    t.file("work/WORK.COUNTER.elab");
    t.file("work/WORK.ALU");
    t.file("work/WORK.ALU-A");
    t.file("work/_index");
    t.file("notalibrary/readme.txt");

    const auto libs = scanLibraries(ctxWith(t), t.root.string());
    REQUIRE(libs.size() == 1);
    REQUIRE(libs[0].name == "work");

    const auto& units = libs[0].units;
    REQUIRE(units.size() == 2);
    REQUIRE(units[0].name == "alu"); // sorted
    REQUIRE(units[0].architectures == std::vector<std::string>{"a"});
    REQUIRE_FALSE(units[0].elaborated);
    REQUIRE(units[1].name == "counter");
    REQUIRE(units[1].architectures == std::vector<std::string>{"fast", "rtl"});
    REQUIRE(units[1].elaborated);
}

TEST_CASE("mapped libraries elsewhere are listed too, once, sorted") {
    Tree t;
    t.file("work/_NVC_LIB");
    t.file("work/WORK.T");
    t.file("elsewhere/deep/MYLIB.PKG");
    t.file("elsewhere/deep/MYLIB.PKG-body");

    Context c = ctxWith(t);
    c.libs.set("Zlib", (t.root / "elsewhere" / "deep").generic_string());
    c.libs.set("work", (t.root / "work").generic_string()); // also found by scanning: listed once
    c.libs.set("ghost", (t.root / "does_not_exist").generic_string());

    const auto libs = scanLibraries(c, t.root.string());
    REQUIRE(libs.size() == 2);
    REQUIRE(libs[0].name == "work");
    REQUIRE(libs[1].name == "Zlib");
    REQUIRE(libs[1].units.size() == 1);
    REQUIRE(libs[1].units[0].name == "pkg");
    REQUIRE(libs[1].units[0].architectures ==
            std::vector<std::string>{"body"}); // package bodies look like architectures
}

TEST_CASE("an empty or missing root has no libraries") {
    Tree t;
    REQUIRE(scanLibraries(ctxWith(t), t.root.string()).empty());
    REQUIRE(scanLibraries(ctxWith(t), (t.root / "nope").string()).empty());
}

TEST_CASE("internal units of a library are not listed") {
    Tree t;
    t.file("lib/_NVC_LIB");
    t.file("lib/LIB.9ee2de32c41dacfe6c0d97f3ad7ba91328e07630$BIND$1");
    t.file("lib/LIB.TOP");
    const auto libs = scanLibraries(ctxWith(t), t.root.string());
    REQUIRE(libs.size() == 1);
    REQUIRE(libs[0].units.size() == 1);
    REQUIRE(libs[0].units[0].name == "top");
}

TEST_CASE("an empty library has no units") {
    Tree t;
    t.file("lib/_NVC_LIB");
    const auto libs = scanLibraries(ctxWith(t), t.root.string());
    REQUIRE(libs.size() == 1);
    REQUIRE(libs[0].units.empty());
}

#include "environment.hpp"

#include <algorithm>
#include <cstdlib>

TEST_CASE("LVDSIM_NVC_OPTS adds global nvc options") {
#ifdef _WIN32
    _putenv_s("LVDSIM_NVC_OPTS", "-M 128m  --foo");
#else
    setenv("LVDSIM_NVC_OPTS", "-M 128m  --foo", 1);
#endif
    const auto env = lvd::tools::discoverEnvironment();
    const auto& g = env.ctx.nvcGlobalArgs;
    const auto it = std::find(g.begin(), g.end(), "-M");
    REQUIRE(it != g.end());
    REQUIRE(*(it + 1) == "128m");
    REQUIRE(*(it + 2) == "--foo");
#ifdef _WIN32
    _putenv_s("LVDSIM_NVC_OPTS", "");
#else
    unsetenv("LVDSIM_NVC_OPTS");
#endif
}

TEST_CASE("nvc gets a larger unit heap unless LVDSIM_NVC_OPTS sets one") {
    const auto heaps = [] {
        const auto env = lvd::tools::discoverEnvironment();
        const auto& g = env.ctx.nvcGlobalArgs;
        std::vector<std::string> v;
        for (std::size_t i = 0; i < g.size(); ++i)
            if (g[i].rfind("-M", 0) == 0)
                v.push_back(g[i] == "-M" && i + 1 < g.size() ? g[i + 1] : g[i]);
        return v;
    };
#ifdef _WIN32
    _putenv_s("LVDSIM_NVC_OPTS", "");
#else
    unsetenv("LVDSIM_NVC_OPTS");
#endif
    REQUIRE(heaps() == std::vector<std::string>{lvd::tools::kDefaultNvcUnitHeap});
#ifdef _WIN32
    _putenv_s("LVDSIM_NVC_OPTS", "--relaxed -M 32m");
#else
    setenv("LVDSIM_NVC_OPTS", "--relaxed -M 32m", 1);
#endif
    REQUIRE(heaps() == std::vector<std::string>{"32m"});
#ifdef _WIN32
    _putenv_s("LVDSIM_NVC_OPTS", "-M512m");
#else
    setenv("LVDSIM_NVC_OPTS", "-M512m", 1);
#endif
    REQUIRE(heaps() == std::vector<std::string>{"-M512m"});
#ifdef _WIN32
    _putenv_s("LVDSIM_NVC_OPTS", "");
#else
    unsetenv("LVDSIM_NVC_OPTS");
#endif
}

TEST_CASE("only a directory that is an nvc library is deleted") {
    Tree t;
    const auto put = [&](const std::string& rel, const std::string& text) {
        fs::create_directories((t.root / rel).parent_path());
        std::ofstream(t.root / rel, std::ios::binary) << text;
    };
    const auto path = [&](const std::string& rel) { return (t.root / rel).string(); };

    put("lib/_NVC_LIB", "lvdsim\n");
    put("lib/_index", "FBUFZ-");
    put("lib/WORK.T", "FBUFZ-");
    SECTION("a library") {
        REQUIRE(deleteLibrary(path("lib")).empty());
        REQUIRE_FALSE(fs::exists(t.root / "lib"));
    }
    SECTION("a file of somebody else inside: nothing is deleted") {
        put("lib/notes.txt", "keep me");
        REQUIRE(deleteLibrary(path("lib")).find("notes.txt") != std::string::npos);
        REQUIRE(fs::exists(t.root / "lib/WORK.T"));
        REQUIRE(fs::exists(t.root / "lib/_index"));
    }
    SECTION("a directory inside: nothing is deleted") {
        put("lib/sub/WORK.T", "FBUFZ-");
        REQUIRE_FALSE(deleteLibrary(path("lib")).empty());
        REQUIRE(fs::exists(t.root / "lib/WORK.T"));
    }
    SECTION("nvc works with it: nothing is deleted") {
#ifdef _WIN32
        // as nvc opens it: others may read and write it
        std::ifstream held(t.root / "lib/_NVC_LIB", std::ios::binary);
#else
        const int fd = open((t.root / "lib/_NVC_LIB").c_str(), O_RDONLY);
        REQUIRE(flock(fd, LOCK_SH) == 0);
#endif
        REQUIRE(deleteLibrary(path("lib")).find("another program") != std::string::npos);
        REQUIRE(fs::exists(t.root / "lib/WORK.T"));
        REQUIRE(fs::exists(t.root / "lib/_index"));
#ifdef _WIN32
        held.close();
#else
        close(fd);
#endif
        REQUIRE(deleteLibrary(path("lib")).empty());
    }
    SECTION("no marker, not there, not a directory") {
        put("plain/WORK.T", "FBUFZ-");
        REQUIRE(deleteLibrary(path("plain")).find("not an nvc library") != std::string::npos);
        REQUIRE(fs::exists(t.root / "plain/WORK.T"));
        REQUIRE_FALSE(deleteLibrary(path("missing")).empty());
        REQUIRE_FALSE(deleteLibrary(path("lib/WORK.T")).empty());
    }
}

TEST_CASE("the kinds of the units of a library are read from nvc --list") {
    const auto units = parseUnitList("WORK.TB                  : Entity\n"
                                     "WORK.TB-SIM              : Architecture\r\n"
                                     "WORK.CFG : Configuration\n"
                                     "WORK.P : Package\n"
                                     "WORK.M : Verilog\n"
                                     "** Note: something else\n\n");
    const auto kind = [&](const std::string& name) {
        for (const auto& u : units)
            if (u.name == name)
                return u.kind + (u.canBeTop() ? "+" : "-");
        return std::string("none");
    };
    REQUIRE(kind("tb") == "Entity+");
    REQUIRE(kind("cfg") == "Configuration+");
    REQUIRE(kind("p") == "Package-");
    REQUIRE(kind("m") == "Verilog+");
    REQUIRE(parseUnitList("** Fatal: no such library\n").empty());

    // Declarations and bind directives outside of modules
    const std::string hash = "9ee2de32c41dacfe6c0d97f3ad7ba91328e07630";
    REQUIRE(parseUnitList("WORK." + hash + "$1  : Verilog\nWORK." + hash + "$BIND$1  : Verilog\n").empty());
    REQUIRE(parseUnitList("WORK." + hash + "  : Verilog\n").size() == 1);
}

TEST_CASE("a plan that cannot be carried out says at which file it stopped") {
    const TempDir d;
    d.write("blocked", "a file");
    std::string printed;
    const auto print = [&](const std::string& s) { printed += s; };
    Plan wrong;
    wrong.error = "bad";
    wrong.directories = {d.file("never")};
    CHECK(applyPlanFiles(wrong, d.file("x.ini"), print) == "bad");
    CHECK_FALSE(fs::exists(d.file("never")));

    Plan dir;
    dir.directories = {d.file("blocked/lib")};
    dir.message = "not said";
    CHECK(applyPlanFiles(dir, d.file("x.ini"), print)
              .find("cannot create directory '" + d.file("blocked/lib")) == 0);
    Plan map;
    map.mappings = {{"unisim", "/v"}};
    CHECK(applyPlanFiles(map, d.file("no/such/x.ini"), print) ==
          "cannot write '" + d.file("no/such/x.ini") + "'");
    CHECK(printed.empty());

    Plan good;
    good.directories = {d.file("lib")};
    good.keepFiles = {{d.file("lib/_NVC_LIB"), "lvdsim\n"}};
    good.mappings = {{"lib", "lib"}};
    good.message = "done\n";
    CHECK(applyPlanFiles(good, d.file("x.ini"), print).empty());
    CHECK(d.read("lib/_NVC_LIB") == "lvdsim\n");
    CHECK(d.read("x.ini").find("lib = lib") != std::string::npos);
    CHECK(printed == "done\n");
    Plan gone;
    gone.deleteLibrary = d.file("lib");
    CHECK(applyPlanFiles(gone, d.file("x.ini"), print).empty());
    CHECK_FALSE(fs::exists(d.file("lib")));
    CHECK(applyPlanFiles(gone, d.file("x.ini"), print).find("not a directory") != std::string::npos);
}
