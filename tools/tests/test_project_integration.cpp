// SPDX-License-Identifier: GPL-3.0-or-later
// End to end: lvdsim-cli compile / regress / project on a small project of three libraries with a real nvc.
// Skipped when nvc cannot be found (LVDSIM_NVC, LVDSIM_NVC_LIBDIR, LVDSIM_NVC_DLLDIR override the defaults).
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <process.hpp>
#include <sstream>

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

struct Sandbox {
    fs::path dir;
    std::string nvc, libDir, dllDir;
    bool found = false;

    explicit Sandbox(const char* tag) {
        const fs::path build = LVD_KERNEL_BUILD;
#ifdef _WIN32
        nvc = envOr("LVDSIM_NVC", (build / "bin" / "nvc.exe").generic_string());
        dllDir =
            envOr("LVDSIM_NVC_DLLDIR", fs::exists("C:/msys64/mingw64/bin") ? "C:/msys64/mingw64/bin" : "");
#else
        nvc = envOr("LVDSIM_NVC", (build / "bin" / "nvc").generic_string());
        dllDir = envOr("LVDSIM_NVC_DLLDIR", "");
#endif
        libDir = envOr("LVDSIM_NVC_LIBDIR", (build / "lib").generic_string());
        found = fs::exists(nvc);
        dir = fs::temp_directory_path() / ("lvdsim_proj_" + std::string(tag) + "_" + std::to_string(LVD_PID));
        fs::remove_all(dir);
        fs::create_directories(dir / "src");
    }
    ~Sandbox() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    void write(const std::string& name, const std::string& text) const {
        fs::create_directories((dir / name).parent_path());
        std::ofstream(dir / name, std::ios::binary) << text;
    }
    std::string read(const std::string& name) const {
        std::ifstream in(dir / name, std::ios::binary);
        std::ostringstream ss;
        ss << in.rdbuf();
        return ss.str();
    }
    ProcessResult cli(std::vector<std::string> args) const {
        std::vector<std::string> argv{LVD_CLI_EXE};
        argv.insert(argv.end(), args.begin(), args.end());
        ProcessOptions o;
        o.workingDir = dir.string();
        o.capture = true;
        o.env = {{"LVDSIM_NVC", nvc}, {"LVDSIM_NVC_LIBDIR", libDir}};
        if (!dllDir.empty())
            o.env.emplace_back("LVDSIM_NVC_DLLDIR", dllDir);
        return runProcess(argv, o);
    }
};

int countLines(const std::string& text, const std::string& what) {
    int n = 0;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);)
        n += line.find(what) != std::string::npos ? 1 : 0;
    return n;
}

void writeDesign(const Sandbox& s) {
    s.write("src/util_pkg.vhd",
            "package util_pkg is\n  function double(x : integer) return integer;\nend package;\n"
            "package body util_pkg is\n  function double(x : integer) return integer is\n"
            "  begin return 2 * x; end function;\nend package body;\n");
    s.write("src/unrelated.vhd", "package unrelated is constant K : integer := 1; end package;\n");
    s.write("src/core.vhd",
            "library util; use util.util_pkg.all;\nentity core is port (a : in integer; y : out integer);\n"
            "end entity;\narchitecture rtl of core is begin y <= double(a); end architecture;\n");
    s.write("src/tb.vhd", R"(library core_lib;
entity tb is generic (MODE : integer := 0); end entity;
architecture sim of tb is
  signal a, y : integer := 0;
begin
  dut : entity core_lib.core port map (a => a, y => y);
  process begin
    a <= 21;
    wait for 10 ns;
    if MODE = 0 then
      assert y = 42 report "wrong result" severity error;
      report "TEST PASSED";
    elsif MODE = 1 then
      assert y = 43 report "y is not 43" severity error;
    else
      loop wait for 1 ns; end loop;
    end if;
    wait;
  end process;
end architecture;
)");
    // Listed out of order on purpose: the dependencies decide the analysis order.
    s.write("demo.lvdproj", R"([project]
name = demo
[library work]
file = src/tb.vhd
[library core_lib]
file = src/core.vhd
[library util]
file = src/util_pkg.vhd
file = src/unrelated.vhd
[test pass]
top = work.tb
expect = TEST PASSED
[test fail]
top = work.tb
generic = MODE=1
[test hang]
top = work.tb
generic = MODE=2
timeout = 3
[test scripted]
top = tb
commands = run -all
seeds = 1 2
coverage = on
)");
}

} // namespace

TEST_CASE("project compile: dependency order, then only changed files and their dependents", "[project-it]") {
    Sandbox s("compile");
    if (!s.found)
        SKIP("nvc not found at " + s.nvc);
    writeDesign(s);

    ProcessResult r = s.cli({"compile", "demo.lvdproj"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    CHECK(countLines(r.output, "-- Analysing") == 4);
    const auto pos = [&](const std::string& f) { return r.output.find("-- Analysing " + f); };
    CHECK(pos("util: src/util_pkg.vhd") < pos("core_lib: src/core.vhd"));
    CHECK(pos("core_lib: src/core.vhd") < pos("work: src/tb.vhd"));

    r = s.cli({"compile", "demo.lvdproj"});
    CHECK(r.output.find("All 4 files are up to date") != std::string::npos);

    // Change the package of library util: it, core (core_lib) and tb (work) are analysed again, unrelated is
    // not.
    s.write("src/util_pkg.vhd", s.read("src/util_pkg.vhd") + "-- changed\n");
    r = s.cli({"compile", "demo.lvdproj"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    CHECK(countLines(r.output, "-- Analysing") == 3);
    CHECK(r.output.find("unrelated.vhd") == std::string::npos);
    CHECK(r.output.find("core.vhd (depends on src/util_pkg.vhd)") != std::string::npos);

    // An error: the file fails, its dependents are skipped, the exit code says so.
    s.write("src/core.vhd",
            s.read("src/core.vhd") + "architecture broken of core is begin y <= nothing; end;\n");
    r = s.cli({"compile", "demo.lvdproj"});
    CHECK(r.exitCode == 1);
    CHECK(r.output.find("** Error:") != std::string::npos);
    CHECK(r.output.find("-- Skipped work: src/tb.vhd") != std::string::npos);
    r = s.cli({"project", "status", "demo.lvdproj"});
    CHECK(r.output.find("failed  core_lib: src/core.vhd") != std::string::npos);
}

TEST_CASE("project regress: pass, fail, timeout, seeds, coverage and JUnit", "[project-it]") {
    Sandbox s("regress");
    if (!s.found)
        SKIP("nvc not found at " + s.nvc);
    writeDesign(s);

    ProcessResult r = s.cli({"regress", "demo.lvdproj", "-j", "4", "--junit", "junit.xml"});
    INFO(r.output);
    CHECK(r.exitCode == 1);
    CHECK(r.output.find("PASS    pass") != std::string::npos);
    CHECK(r.output.find("FAIL    fail") != std::string::npos);
    CHECK(r.output.find("TIMEOUT hang") != std::string::npos);
    CHECK(r.output.find("PASS    scripted@1") != std::string::npos);
    CHECK(r.output.find("PASS    scripted@2") != std::string::npos);
    CHECK(r.output.find("3 of 5 passed") != std::string::npos);
    CHECK(r.output.find("Coverage of 2 runs merged") != std::string::npos);
    CHECK(fs::exists(s.dir / "lvdsim_regression" / "merged.ncdb"));
    CHECK(fs::exists(s.dir / "lvdsim_regression" / "fail" / "run.log"));
    CHECK(s.read("lvdsim_regression/fail/run.log").find("y is not 43") != std::string::npos);

    const std::string junit = s.read("junit.xml");
    CHECK(junit.find("tests=\"5\" failures=\"1\" errors=\"1\"") != std::string::npos);
    CHECK(junit.find("<error type=\"timeout\"") != std::string::npos);

    // Only the runs that did not pass.
    r = s.cli({"regress", "demo.lvdproj", "--rerun-failed", "--no-compile", "--timeout", "2"});
    CHECK(r.output.find("Running 2 test runs") != std::string::npos);
    CHECK(r.output.find("scripted") == std::string::npos);
}

TEST_CASE("project regress: plus arguments of plain and scripted tests", "[project-it]") {
    Sandbox s("plusargs");
    if (!s.found)
        SKIP("nvc not found at " + s.nvc);
    s.write("p.sv", "module p;\n  reg [8*20:1] s;\n  initial begin\n"
                    "    if ($test$plusargs(\"FAST\")) $display(\"it is fast\");\n"
                    "    if ($value$plusargs(\"TEXT=%s\", s)) $display(\"text [%0s]\", s);\n"
                    "    #1 $finish;\n  end\nendmodule\n");
    s.write("p.lvdproj",
            "[project]\nname = p\n[library work]\nfile = p.sv\n"
            "[test plain]\ntop = p\nplusarg = FAST\nplusarg = +TEXT=a b\nexpect = text .a b.\n"
            "[test scripted]\ntop = p\ncommands = run -all\nplusarg = +FAST\nexpect = it is fast\n"
            "[test without]\ntop = p\nexpect = it is fast\n");
    ProcessResult r = s.cli({"compile", "p.lvdproj"});
    if (r.output.find("plusargs") != std::string::npos)
        SKIP("this nvc does not know $test$plusargs");
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    r = s.cli({"regress", "p.lvdproj", "--no-compile"});
    INFO(r.output);
    if (s.read("lvdsim_regression/plain/run.log").find("$test$plusargs not registered") != std::string::npos)
        SKIP("this nvc has no plus arguments for the design");
    CHECK(r.exitCode == 1); // the test without the argument fails
    CHECK(s.read("lvdsim_regression/plain/run.log").find("it is fast") != std::string::npos);
    CHECK(s.read("lvdsim_regression/plain/run.log").find("text [a b]") != std::string::npos);
    CHECK(s.read("lvdsim_regression/scripted/run.log").find("it is fast") != std::string::npos);
    CHECK(s.read("lvdsim_regression/without/run.log").find("it is fast") == std::string::npos);
    CHECK(countLines(r.output, "FAIL") >= 1);
}

TEST_CASE("project regress: a script behaves as with vsim -c -do", "[project-it]") {
    Sandbox s("scripts");
    if (!s.found)
        SKIP("nvc not found at " + s.nvc);
    s.write("k.tcl", "puts \"have [info commands when]\"\n");
    ProcessOptions probe;
    probe.capture = true;
    probe.workingDir = s.dir.string();
    if (!s.dllDir.empty())
        probe.pathPrepend.push_back(s.dllDir);
    if (runProcess({s.nvc, "-L", s.libDir, "--do", "k.tcl"}, probe).output.find("have when") ==
        std::string::npos)
        SKIP("this nvc has no conditions: " + s.nvc);
    s.write("t.vhd", "entity t is end;\narchitecture a of t is type st is (IDLE, ERR); signal state : st;\n"
                     "begin state <= ERR after 62 ns; end;\n");
    s.write("other.vhd",
            "entity other is end;\narchitecture a of other is signal o : integer := 5; begin end;\n");
    s.write("good.do",
            "onbreak {puts \"broke $now\"; resume}\nwhen {/state = ERR}\nrun 100 ns\n"
            "transcript file t.log\nputs logged\ntranscript file {}\nputs [examine /state]\n"
            "vlib mine\nvcom -work mine other.vhd\nvsim mine.other\nputs \"o [examine /o]\"\nquit -f\n");
    s.write("p.lvdproj", "[project]\nname = p\n[library work]\nfile = t.vhd\n"
                         "[test break]\ntop = t\ncommands = onbreak {puts BAD; quit -code 1}; when {/state = "
                         "ERR}; run 100 ns; "
                         "quit -f\n"
                         "[test error]\ntop = t\ncommands = onerror {puts BAD; abort}; nosuch 1; quit -f\n"
                         "[test good]\ntop = t\ndo = good.do\nexpect = o 5\n"
                         "[test missing]\ntop = t\ndo = gone.do\n");
    ProcessResult r = s.cli({"regress", "p.lvdproj"});
    INFO(r.output);
    INFO(s.read("lvdsim_regression/good/run.log"));
    CHECK(r.exitCode == 1);
    CHECK(countLines(r.output, "FAIL    break") == 1);
    CHECK(countLines(r.output, "FAIL    error") == 1);
    CHECK(countLines(r.output, "PASS    good") == 1);
    CHECK(countLines(r.output, "FAIL    missing") == 1);
    CHECK(s.read("t.log") == "logged\n");
    const std::string log = s.read("lvdsim_regression/good/run.log");
    CHECK(countLines(log, "broke 62000000") == 1);
    CHECK(countLines(log, "logged") == 1);
    CHECK(countLines(log, "@@lvd") == 0);
}

TEST_CASE("project import: a compile script gives a project that compiles", "[project-it]") {
    Sandbox s("import");
    if (!s.found)
        SKIP("nvc not found at " + s.nvc);
    writeDesign(s);
    s.write("compile.do",
            "vlib util\nvlib core_lib\nvlib work\nvcom -2008 -work util src/util_pkg.vhd src/unrelated.vhd\n"
            "vcom -work core_lib src/core.vhd\nvcom src/tb.vhd\nvsim -c -do \"run -all\" work.tb\n");
    ProcessResult r = s.cli({"project", "import", "compile.do", "-o", "imported.lvdproj"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    CHECK(r.output.find("3 libraries, 4 files, 1 tests") != std::string::npos);
    r = s.cli({"compile", "imported.lvdproj"});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    r = s.cli({"regress", "imported.lvdproj", "--no-compile"});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    // Refuses to overwrite.
    CHECK(s.cli({"project", "import", "compile.do", "-o", "imported.lvdproj"}).exitCode == 2);
}

TEST_CASE("project compile: a changed include file and the options of the command", "[project-it]") {
    Sandbox s("include");
    if (!s.found)
        SKIP("nvc not found at " + s.nvc);
    s.write("rtl/top.v", "`include \"width.vh\"\nmodule top; reg [`W-1:0] r; endmodule\n");
    s.write("rtl/other.v", "module other; endmodule\n");
    s.write("inc/width.vh", "`include \"deep.vh\"\n`define W `DEEP\n");
    s.write("inc/deep.vh", "`define DEEP 4\n");
    s.write("p.lvdproj", "[project]\nname = p\n[library work]\nfile = rtl/top.v incdir=inc\nfile = "
                         "rtl/other.v\n");
    ProcessResult r = s.cli({"compile", "p.lvdproj", "--dry-run"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    CHECK(countLines(r.output, "-- Would analyse work: rtl/") == 2);
    r = s.cli({"compile", "p.lvdproj"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    CHECK(countLines(r.output, "-- Analysing") == 2);
    CHECK(s.cli({"compile", "p.lvdproj"}).output.find("All 2 files are up to date") != std::string::npos);

    // The file that the include file includes changes: only top.v is analysed again.
    s.write("inc/deep.vh", "`define DEEP 5\n");
    r = s.cli({"project", "status", "p.lvdproj"});
    INFO(r.output);
    CHECK(countLines(r.output, "stale") == 1);
    r = s.cli({"compile", "p.lvdproj"});
    INFO(r.output);
    CHECK(countLines(r.output, "-- Analysing") == 1);
    CHECK(r.output.find("rtl/top.v (") != std::string::npos);

    // Files by name, everything, and a name that is not in the project.
    CHECK(countLines(s.cli({"compile", "p.lvdproj", "rtl/other.v"}).output,
                     "-- Analysing work: rtl/other.v") == 1);
    CHECK(countLines(s.cli({"compile", "p.lvdproj", "--all"}).output, "-- Analysing") == 2);
    r = s.cli({"compile", "p.lvdproj", "rtl/none.v"});
    CHECK(r.exitCode == 2);
    CHECK(r.output.find("'rtl/none.v' is not a file of the project") != std::string::npos);
}

TEST_CASE("project commands: wrong calls end with status 2 and say why", "[project-it]") {
    Sandbox s("wrong");
    if (!s.found)
        SKIP("nvc not found at " + s.nvc);
    s.write("empty.lvdproj", "[project]\nname = empty\n");
    s.write("bad.lvdproj", "nonsense\n");
    s.write("broken.vhd", "entity broken is\n");
    s.write("broken.lvdproj",
            "[project]\nname = b\n[library work]\nfile = broken.vhd\n[test t]\ntop = broken\n");
    const std::vector<std::pair<std::vector<std::string>, const char*>> calls = {
        {{"compile"}, "usage: lvdsim-cli compile"},
        {{"compile", "none.lvdproj"}, "none.lvdproj"},
        {{"compile", "bad.lvdproj"}, "** Error"},
        {{"compile", "--nonsense", "empty.lvdproj"}, "unknown option '--nonsense'"},
        {{"regress"}, "usage: lvdsim-cli regress"},
        {{"regress", "empty.lvdproj"}, "has no tests"},
        {{"regress", "empty.lvdproj", "-j"}, "option -j needs a value"},
        {{"regress", "empty.lvdproj", "-j", "0"}, "bad value '0' for -j"},
        {{"regress", "empty.lvdproj", "--timeout", "soon"}, "bad value 'soon'"},
        {{"regress", "broken.lvdproj"}, "did not analyse; no test was run"},
        {{"regress", "broken.lvdproj", "--no-compile", "--test", "none"}, "none"},
        {{"project"}, "usage: lvdsim-cli project"},
        {{"project", "nonsense"}, "usage: lvdsim-cli project"},
        {{"project", "status"}, "usage: lvdsim-cli project status"},
        {{"project", "status", "none.lvdproj"}, "none.lvdproj"},
        {{"project", "import"}, "usage: lvdsim-cli project import"},
        {{"project", "import", "none.do"}, "cannot read 'none.do'"},
    };
    for (const auto& [args, message] : calls) {
        const ProcessResult r = s.cli(args);
        INFO(args.back() << ": " << r.output);
        CHECK(r.exitCode == 2);
        CHECK(r.output.find(message) != std::string::npos);
    }
}

TEST_CASE("project regress: chosen tests, only the failed ones, and options for all", "[project-it]") {
    Sandbox s("choose");
    if (!s.found)
        SKIP("nvc not found at " + s.nvc);
    writeDesign(s);
    ProcessResult r = s.cli({"regress", "demo.lvdproj", "--test", "pass", "--test", "fail", "--jobs", "2",
                             "--wave", "--coverage", "--timeout", "30", "--out", "res"});
    INFO(r.output);
    CHECK(r.exitCode == 1);
    CHECK(fs::exists(s.dir / "res" / "results.txt"));
    CHECK(r.output.find("hang") == std::string::npos);
    r = s.cli({"regress", "demo.lvdproj", "--rerun-failed", "--out", "res"});
    INFO(r.output);
    CHECK(r.exitCode == 1);
    CHECK(countLines(r.output, "pass") <= countLines(r.output, "passed"));
    s.write("src/tb.vhd", [&] {
        std::string text = s.read("src/tb.vhd");
        text.replace(text.find("y = 43"), 6, "y = 42");
        return text;
    }());
    r = s.cli({"regress", "demo.lvdproj", "--rerun-failed", "--out", "res"});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    r = s.cli({"regress", "demo.lvdproj", "--rerun-failed", "--out", "res"});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(r.output.find("No failed test in the last regression") != std::string::npos);
}

TEST_CASE("project commands warn about unknown keys and units declared twice", "[project-it]") {
    const Sandbox s("warn"); // nothing here runs nvc
    s.write("a.vhd", "package p is end package;\n");
    s.write("b.vhd", "package p is end package;\n");
    s.write("p.lvdproj", "[project]\nfuture = 1\n[library work]\nfile = a.vhd\nfile = b.vhd\n");
    const ProcessResult c = s.cli({"compile", "p.lvdproj", "--dry-run"});
    INFO(c.output);
    CHECK(c.exitCode == 0);
    CHECK(c.output.find("** Warning: (compile) p.lvdproj:2: unknown key 'future'") != std::string::npos);
    CHECK(c.output.find("** Warning: (compile) unit work.p is declared in a.vhd and in b.vhd") !=
          std::string::npos);
    const ProcessResult st = s.cli({"project", "status", "p.lvdproj"});
    CHECK(st.exitCode == 0);
    CHECK(st.output.find("** Warning: (project status) unit work.p is declared") != std::string::npos);
    CHECK(st.output.find("2 of 2 files need analysis") != std::string::npos);
}

TEST_CASE("project compile: a library folder that cannot be made", "[project-it]") {
    const Sandbox s("blocked");
    s.write("blocked", "a file");
    s.write("a.vhd", "entity a is end entity;\n");
    s.write("p.lvdproj", "[project]\nlibrary_root = blocked/libs\n[library work]\nfile = a.vhd\n");
    const ProcessResult r = s.cli({"compile", "p.lvdproj"});
    INFO(r.output);
    CHECK(r.exitCode == 2);
    CHECK(r.output.find("** Error: (compile) cannot create '") != std::string::npos);
}

TEST_CASE("project import: options, warnings and places it cannot write to", "[project-it]") {
    const Sandbox s("impopts");
    s.write("scripts/c.do", "vcom a.vhd\nmystery 1\nvsim -c a\n");
    s.write("other.ini", "[Library]\nunisim = /v/unisim\n");
    ProcessResult r = s.cli({"project", "import", "scripts/c.do", "--ini", "other.ini", "--name", "mine"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    CHECK(r.output.find("** Warning: (project import) command 'mystery' is not imported") !=
          std::string::npos);
    const std::string text = s.read("scripts/c.lvdproj"); // next to the script when no name is given
    CHECK(text.find("name = mine\n") != std::string::npos);
    CHECK(text.find("map = unisim ") != std::string::npos);
    CHECK(text.find("file = a.vhd\n") != std::string::npos);

    r = s.cli({"project", "import", "scripts/c.do", "-o", "no/such/x.lvdproj"});
    CHECK(r.exitCode == 2);
    CHECK(r.output.find("** Error: (project import) cannot write '") != std::string::npos);
    r = s.cli({"project", "import", "scripts/c.do", "--nonsense"});
    CHECK(r.exitCode == 2);
    CHECK(r.output.find("unknown option '--nonsense'") != std::string::npos);
    r = s.cli({"project", "import", "scripts/c.do", "--name", ""});
    CHECK(r.exitCode == 2);
    CHECK(r.output.find("bad value '' for --name") != std::string::npos);
}

#ifndef _WIN32
TEST_CASE("project regress: a report that cannot be written and coverage that cannot be merged",
          "[project-it]") {
    Sandbox s("fakenvc");
    // In the place of nvc: a run writes a database, merging fails.
    s.write("fake", "#!/bin/sh\nfor a in \"$@\"; do case \"$a\" in\n"
                    "--cover-merge) echo 'cannot merge these'; exit 1;;\n"
                    "--cover-file=*) echo db > \"${a#--cover-file=}\";;\nesac; done\n");
    fs::permissions(s.dir / "fake", fs::perms::owner_all);
    s.nvc = (s.dir / "fake").string();
    s.write("a.vhd", "entity a is end entity;\n");
    s.write("p.lvdproj", "[project]\ncoverage = on\n[library work]\nfile = a.vhd\n[test t]\ntop = a\n");
    ProcessResult r = s.cli({"regress", "p.lvdproj"});
    INFO(r.output);
    CHECK(r.exitCode == 0); // the tests passed all the same
    CHECK(r.output.find("** Warning: (regress) merging coverage failed\ncannot merge these") !=
          std::string::npos);
    CHECK(r.output.find("1 of 1 passed") != std::string::npos);
    r = s.cli({"regress", "p.lvdproj", "--junit", "no/such/j.xml"});
    CHECK(r.exitCode == 2);
    CHECK(r.output.find("** Error: (regress) cannot write 'no/such/j.xml'") != std::string::npos);
#ifdef __linux__
    CHECK(s.cli({"regress", "p.lvdproj", "--junit", "/dev/full"}).exitCode == 2); // a full disk
#endif
}
#endif

TEST_CASE("the command line tool without a tool prints how it is used", "[project-it]") {
    const Sandbox s("usage");
    const ProcessResult r = s.cli({});
    CHECK(r.exitCode == 2);
    CHECK(r.output.find("usage: lvdsim-cli <vlib|vmap|") == 0);
}
