// SPDX-License-Identifier: GPL-3.0-or-later
// The parts of compiling a project that touch the disk or start a program: stamps with include files, library
// lookup, the nvc call of one file, the state of every file, and the runner with a program in nvc's place.
#include "compile_plan.hpp"
#include "compile_runner.hpp"
#include "environment.hpp"
#include "test_support.hpp"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#ifndef _WIN32
#include <unistd.h>
#endif

using namespace lvd::tools;
using namespace lvd::tools::build;

namespace {

namespace fs = std::filesystem;

proj::Project project(const std::string& text) {
    const proj::ParseResult r = proj::parseProject(text);
    REQUIRE(r.ok());
    return r.project;
}

Context diskContext() {
    Context c;
    c.dirExists = [](const std::string& p) {
        std::error_code ec;
        return fs::is_directory(p, ec);
    };
    c.readFile = readTextFile;
    return c;
}

bool contains(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

std::uint64_t contentHash(const proj::Project& p, const std::string& dir) {
    const auto s = stampFile(p, dir, {0, 0});
    REQUIRE(s.has_value());
    return s->hash;
}

/// Two files, b.vhd uses the package of a.vhd, and other.vhd stands alone.
const char* kThreeFiles = "[library work]\nfile = a.vhd\nfile = b.vhd\nfile = other.vhd\n";

void writeThreeFiles(const TempDir& d) {
    d.write("a.vhd", "package a is end package;\n");
    d.write("b.vhd", "use work.a.all;\nentity b is end entity;\n");
    d.write("other.vhd", "entity other is end entity;\n");
}

} // namespace

TEST_CASE("a project path is absolute or relative to the project", "[build]") {
    CHECK(absolutePath("/p/q", "src/../a.vhd") == "/p/q/a.vhd");
    CHECK(absolutePath("", "src/./a.vhd") == "src/a.vhd");
    const TempDir d;
    CHECK(absolutePath("/p/q", d.file("a.vhd")) == d.file("a.vhd"));
}

TEST_CASE("the stamp of a Verilog file covers its include files", "[build]") {
    const TempDir d;
    d.write("src/top.v",
            "`include \"near.vh\"\n`include \"far.vh\"\n`include \"lost.vh\"\nmodule t; endmodule\n");
    d.write("src/near.vh", "`include \"deep.vh\"\n");
    d.write("inc/deep.vh", "// 1\n");
    d.write("inc/far.vh", "`include \"far.vh\"\n"); // includes itself: must end
    const proj::Project p = project("[library work]\nfile = src/top.v incdir=inc\n");

    const std::uint64_t first = contentHash(p, d.str());
    CHECK(contentHash(p, d.str()) == first);
    d.write("inc/deep.vh", "// 2\n");
    const std::uint64_t second = contentHash(p, d.str());
    CHECK(second != first);
    d.write("src/lost.vh", "// here now\n");
    CHECK(contentHash(p, d.str()) != second);
}

TEST_CASE("a file that is missing has no stamp and an empty scan", "[build]") {
    const TempDir d;
    d.write("a.vhd", "entity a is end entity;\n");
    const proj::Project p = project("[library work]\nfile = a.vhd\nfile = gone.vhd\n");
    CHECK(stampFile(p, d.str(), {0, 0}).has_value());
    CHECK_FALSE(stampFile(p, d.str(), {0, 1}).has_value());
    const auto scans = scanFiles(p, d.str(), projectFiles(p));
    REQUIRE(scans.size() == 2);
    CHECK(scans[0].units.size() == 1);
    CHECK(scans[1].units.empty());
    CHECK(scans[1].refs.empty());

    const auto st = assess(p, d.str());
    REQUIRE(st.size() == 2);
    CHECK(st[0].state == FileState::OutOfDate);
    CHECK(st[0].reason == Reason::LibraryMissing);
    CHECK(st[1].state == FileState::Missing);
}

TEST_CASE("a project sees its own, the mapped and the folder libraries", "[build]") {
    const TempDir d;
    d.write("vendor/unisim/_NVC_LIB", "x");
    d.write("vendor/simprim/_NVC_LIB", "x");
    d.write("mapped/_NVC_LIB", "x");
    const proj::Project p = project("[project]\nlibrary_root = out/\nlibrary_folder = vendor\n"
                                    "map = simprim mapped\nmap = lost nowhere\n"
                                    "[library work]\n[library ip]\npath = ipdir\n");
    Context base = diskContext();
    base.libs.set("unisim", "/from/ini"); // known before: the folder does not replace it
    base.libs.set("ip", "/other/ip");     // the project's library wins
    const Context c = projectContext(p, d.str(), base);
    CHECK(c.libs.pathOf("work") == d.file("out/work"));
    CHECK(c.libs.pathOf("ip") == d.file("ipdir"));
    CHECK(c.libs.pathOf("simprim") == d.file("mapped")); // `map` is stronger than the folder
    CHECK(c.libs.pathOf("unisim") == "/from/ini");

    using Lib = std::pair<std::string, std::string>;
    Context local = projectContext(p, d.str(), diskContext());
    local.libs.set("near", "vendor/unisim"); // as an entry of lvdsim.ini relative to the project
    const auto all = projectLibraries(p, d.str(), local);
    REQUIRE(all.size() >= 2);
    CHECK(all[0] == Lib{"work", d.file("out/work")});
    CHECK(all[1] == Lib{"ip", d.file("ipdir")});
    CHECK(std::count(all.begin(), all.end(), Lib{"simprim", d.file("mapped")}) == 1);
    CHECK(std::count(all.begin(), all.end(), Lib{"unisim", d.file("vendor/unisim")}) == 1);
    CHECK(std::count(all.begin(), all.end(), Lib{"near", d.file("vendor/unisim")}) == 1);
    for (const auto& [name, path] : all) // a directory that does not exist is left out
        CHECK(name != "lost");
}

TEST_CASE("the nvc call of a file follows its options", "[build]") {
    const TempDir d;
    d.write("libs/work/_NVC_LIB", "x");
    const proj::Project p =
        project("[project]\nlibrary_root = libs\nvhdl = 2019\n[library work]\nfile = a.vhd vhdl=93 relaxed\n"
                "file = b.vhd vhdl=2002\nfile = c.vhd\nfile = d.vhd vhdl=2008\n"
                "file = e.v define=W=8 define=FAST incdir=inc\nfile = f.v sv\nfile = -odd.vhd\n");
    const Context c = projectContext(p, d.str(), diskContext());
    const auto args = [&](int file) {
        const FileCall call = analyseCall(p, {0, file}, c);
        CHECK(call.error.empty());
        return call.args;
    };
    CHECK(contains(args(0), "--std=93"));
    CHECK(contains(args(0), "--relaxed"));
    CHECK(contains(args(0), "--work=work:" + d.file("libs/work")));
    CHECK(contains(args(1), "--std=02"));
    CHECK_FALSE(contains(args(1), "--relaxed"));
    CHECK(contains(args(2), "--std=19"));
    CHECK(contains(args(3), "--std=08"));
    const std::vector<std::string> v = args(4);
    CHECK(contains(v, "W=8"));
    CHECK(contains(v, "FAST"));
    CHECK(contains(v, "inc"));
    CHECK(v.back() == "e.v");
    CHECK(args(5).back() == "f.v");
    CHECK_FALSE(analyseCall(p, {0, 6}, c).error.empty()); // taken for an option: no file is left
}

TEST_CASE("the compile runner says why it cannot prepare", "[build]") {
    const TempDir d;
    d.write("blocked", "a file");
    std::string error;
    Runner root({d.str(), diskContext(), "nvc", {}});
    CHECK_FALSE(root.prepare(project("[project]\nlibrary_root = blocked/libs\n"), Mode::All, {}, &error));
    CHECK(error.find("cannot create '" + d.file("blocked/libs") + "'") != std::string::npos);
    Runner lib({d.str(), diskContext(), "nvc", {}});
    CHECK_FALSE(lib.prepare(project("[library ip]\npath = blocked/ip\n"), Mode::All, {}, &error));
    CHECK(error.find("directory of library ip") != std::string::npos);
}

TEST_CASE("the compile runner reports an nvc that does not start and skips what depends on it", "[build]") {
    const TempDir d;
    writeThreeFiles(d);
    const proj::Project p = project(kThreeFiles);
    Runner r({d.str(), diskContext(), d.file("no/such/nvc"), {}});
    std::string error;
    REQUIRE(r.prepare(p, Mode::OutOfDate, {}, &error));
    REQUIRE(r.plan().steps.size() == 3);
    std::vector<std::size_t> ended;
    r.onFinished = [&](std::size_t k) { ended.push_back(k); };
    r.runToEnd(1);
    CHECK(ended == std::vector<std::size_t>{0, 1, 2});
    CHECK(r.state(0) == Runner::StepState::Failed);
    CHECK(r.output(0).find("** Error: cannot start") == 0);
    CHECK(r.state(1) == Runner::StepState::Skipped);
    CHECK(r.output(1).find("a file it depends on failed") != std::string::npos);
    CHECK(r.state(2) == Runner::StepState::Failed);
    CHECK(r.failedCount() == 2);
    CHECK(r.okCount() == 0);
    REQUIRE(r.diagnostics(0).size() == 1);
    CHECK(r.diagnostics(0)[0].severity == diag::Severity::Error);

    const auto st = assess(p, d.str()); // the failure is remembered
    CHECK(st[0].state == FileState::Failed);
    CHECK(st[1].state == FileState::OutOfDate);
    CHECK(st[1].reason == Reason::New);
}

TEST_CASE("the compile runner fails a file it cannot make a call for", "[build]") {
    const TempDir d;
    d.write("-odd.vhd", "entity odd is end entity;\n");
    Runner r({d.str(), diskContext(), "nvc", {}});
    std::string error;
    REQUIRE(r.prepare(project("[library work]\nfile = -odd.vhd\n"), Mode::All, {}, &error));
    r.runToEnd(1);
    REQUIRE(r.finished());
    CHECK(r.state(0) == Runner::StepState::Failed);
    CHECK(r.output(0).find("** Error: no VHDL source files") == 0);
    CHECK(r.arguments(0).empty());
}

#ifndef _WIN32
TEST_CASE("the compile runner keeps the result of every file", "[build]") {
    const TempDir d;
    writeThreeFiles(d);
    // Fails other.vhd, and takes the rest with a warning.
    const std::string nvc = d.program("fake_nvc", "case \"$*\" in\n"
                                                  "*other.vhd) echo '** Error: no'; exit 1;;\n"
                                                  "esac\necho '** Warning: hm'\necho \"in $PWD\"");
    const proj::Project p = project(kThreeFiles);
    Runner r({d.str(), diskContext(), nvc, {}});
    std::string error;
    REQUIRE(r.prepare(p, Mode::OutOfDate, {}, &error));
    std::vector<std::string> started;
    r.onStarted = [&](std::size_t k) { started.push_back(r.libraryName(k) + ":" + r.fileName(k)); };
    r.runToEnd(1);
    CHECK(started == std::vector<std::string>{"work:a.vhd", "work:b.vhd", "work:other.vhd"});
    CHECK(r.okCount() == 2);
    CHECK(r.failedCount() == 1);
    CHECK(r.output(0).find("in " + fs::canonical(d.path).generic_string()) != std::string::npos);
    REQUIRE(r.diagnostics(1).size() == 1);
    CHECK(r.diagnostics(1)[0].message == "hm");

    auto st = assess(p, d.str());
    CHECK(st[0].state == FileState::UpToDate);
    CHECK(st[1].state == FileState::UpToDate);
    CHECK(st[2].state == FileState::Failed);
    d.write("a.vhd", "package a is constant k : bit := '1'; end package;\n");
    st = assess(p, d.str());
    CHECK(st[0].reason == Reason::Changed);
    CHECK(st[1].reason == Reason::Dependency);
    CHECK(st[1].cause == 0);
}

TEST_CASE("a compile run can be cancelled", "[build]") {
    const TempDir d;
    writeThreeFiles(d);
    const std::string nvc = d.program("fake_nvc", "sleep 60");
    Runner r({d.str(), diskContext(), nvc, {}});
    std::string error;
    REQUIRE(r.prepare(project(kThreeFiles), Mode::All, {}, &error));
    r.step();
    CHECK(r.state(0) == Runner::StepState::Running);
    r.step(); // still running: nothing changes
    CHECK_FALSE(r.finished());
    r.cancel();
    CHECK(r.finished());
    for (std::size_t k = 0; k < 3; ++k)
        CHECK(r.state(k) == Runner::StepState::Skipped);
    CHECK(r.output(0).find("** Note: cancelled") != std::string::npos);
    CHECK(r.failedCount() == 0);
    CHECK_FALSE(fs::exists(d.file("lvdsim_libs/.lvdsim-compile-state"))); // nothing was decided
}
#endif

#ifndef _WIN32
TEST_CASE("a source file that cannot be read is analysed so that nvc says so", "[build]") {
    if (geteuid() == 0)
        SKIP("root reads everything");
    const TempDir d;
    d.write("a.v", "`include \"i.vh\"\n");
    d.write("i.vh", "// 1\n");
    const proj::Project p = project("[library work]\nfile = a.v\n");
    const std::uint64_t readable = contentHash(p, d.str());
    fs::permissions(d.file("i.vh"), fs::perms::none);
    CHECK(contentHash(p, d.str()) != readable);
    fs::permissions(d.file("a.v"), fs::perms::none);
    CHECK_FALSE(stampFile(p, d.str(), {0, 0}).has_value());
}
#endif
