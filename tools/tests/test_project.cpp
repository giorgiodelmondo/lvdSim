// SPDX-License-Identifier: GPL-3.0-or-later
#include "do_import.hpp"
#include "project.hpp"
#include "test_support.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace lvd::tools::proj;

namespace {

const char* kSample = R"(# a comment
[project]
name = demo
vhdl = 2002
library_root = libs
library_folder = C:/vendor libs
map = unisim "C:/x/unisim"
jobs = 4
timeout = 60
wave = on
coverage = yes
coverage_kinds = statement,branch

[library util]
path = out/util
file = src/pkg.vhd
file = "src/my file.vhd" vhdl=2008 relaxed
file = rtl/top.sv define=WIDTH=8 define=SIM incdir=inc

[library work]
file = tb/tb.vhd

[test smoke]
top = work.tb
generic = WIDTH=16#FF#
plusarg = verbose
do = sim/smoke.do
seeds = 1 2 3
seed_generic = SEED
timeout = 30
expect = ALL # PASSED
stop_time = 1 ms
wave = off
)";

} // namespace

TEST_CASE("project file: all keys are read", "[project]") {
    const ParseResult r = parseProject(kSample);
    REQUIRE(r.ok());
    CHECK(r.warnings.empty());
    const Project& p = r.project;
    CHECK(p.settings.name == "demo");
    CHECK(p.settings.vhdl == "02");
    CHECK(p.settings.libraryRoot == "libs");
    REQUIRE(p.settings.libraryFolders.size() == 1);
    CHECK(p.settings.libraryFolders[0] == "C:/vendor libs");
    REQUIRE(p.settings.mappings.size() == 1);
    CHECK(p.settings.mappings[0].second == "C:/x/unisim");
    CHECK(p.settings.jobs == 4);
    CHECK(p.settings.timeoutSec == 60);
    CHECK(p.settings.wave);
    CHECK(p.settings.coverage);
    REQUIRE(p.libraries.size() == 2);
    const Library& util = p.libraries[0];
    CHECK(util.path == "out/util");
    REQUIRE(util.files.size() == 3);
    CHECK(util.files[1].path == "src/my file.vhd");
    CHECK(util.files[1].vhdl == "08");
    CHECK(util.files[1].relaxed);
    CHECK(util.files[2].effectiveLanguage() == Language::SystemVerilog);
    CHECK(util.files[2].defines == std::vector<std::string>{"WIDTH=8", "SIM"});
    CHECK(util.files[2].incdirs == std::vector<std::string>{"inc"});
    CHECK(p.libraryPath(p.libraries[1]) == "libs/work");
    CHECK(p.vhdlOf(util.files[0]) == "02");
    REQUIRE(p.tests.size() == 1);
    const Test& t = p.tests[0];
    CHECK(t.generics == std::vector<std::string>{"WIDTH=16#FF#"}); // '#' inside a value is not a comment
    CHECK(t.plusargs == std::vector<std::string>{"+verbose"});
    CHECK(t.seeds == std::vector<std::uint64_t>{1, 2, 3});
    CHECK(t.expect == "ALL # PASSED");
    CHECK(t.timeoutSec == 30);
    CHECK(t.wave == false);
    CHECK_FALSE(t.coverage.has_value());
}

TEST_CASE("project file: write and read back gives the same project", "[project]") {
    const Project a = parseProject(kSample).project;
    const std::string text = writeProject(a);
    const ParseResult b = parseProject(text);
    REQUIRE(b.ok());
    CHECK(writeProject(b.project) == text);
    CHECK(b.project.libraries[0].files[1].path == "src/my file.vhd");
    CHECK(b.project.tests[0].expect == "ALL # PASSED");
}

TEST_CASE("project file: one line per file keeps diffs small", "[project]") {
    Project p = parseProject(kSample).project;
    const std::string before = writeProject(p);
    p.libraries[1].files.push_back({});
    p.libraries[1].files.back().path = "tb/extra.vhd";
    const std::string after = writeProject(p);
    // The new file is one inserted line, nothing else changes.
    CHECK(after.size() == before.size() + std::string("file = tb/extra.vhd\n").size());
}

TEST_CASE("project file: errors and warnings carry line numbers", "[project]") {
    const ParseResult r =
        parseProject("[project]\nvhdl = 1987\nfoo = 1\n[library a b]\n[library x]\nfile = a.vhd bogus\n"
                     "[test t]\n[weird]\nnot a key\n");
    CHECK_FALSE(r.ok());
    REQUIRE(r.warnings.size() == 1);
    CHECK(r.warnings[0].line == 3);
    std::vector<int> lines;
    for (const ParseMessage& m : r.errors)
        lines.push_back(m.line);
    CHECK(lines == std::vector<int>{2, 4, 6, 8, 9, 0}); // 0: test t has no top
    // Unknown keys are kept and written back.
    CHECK(writeProject(r.project).find("foo = 1") != std::string::npos);
}

TEST_CASE("project file: duplicate names are refused", "[project]") {
    CHECK_FALSE(parseProject("[library a]\n[library A]\n").ok());
    CHECK_FALSE(parseProject("[test t]\ntop=x\n[test t]\ntop=y\n").ok());
}

TEST_CASE("project file: helpers", "[project]") {
    CHECK(normaliseVhdlStd("-2008") == "08");
    CHECK(normaliseVhdlStd("93") == "93");
    CHECK(normaliseVhdlStd("2019") == "19");
    CHECK(normaliseVhdlStd("87").empty());
    CHECK(languageOf("a/b.SV") == Language::SystemVerilog);
    CHECK(languageOf("x.v") == Language::Verilog);
    CHECK(languageOf("x.vhdl") == Language::Vhdl);
    CHECK(isValidName("lib_1.x-y"));
    CHECK_FALSE(isValidName("a b"));
    CHECK_FALSE(isValidName(""));
}

TEST_CASE("Tcl splitting: quotes, braces, variables, continuation", "[import]") {
    const auto cmds = splitTclCommands(
        "set SRC ../rtl\n# comment ; vcom no\nvcom -work lib \\\n  $SRC/a.vhd \"${SRC}/b c.vhd\"; "
        "vlog {+define+A=1} [file join x y]\n",
        {});
    REQUIRE(cmds.size() == 3);
    CHECK(cmds[1] == std::vector<std::string>{"vcom", "-work", "lib", "../rtl/a.vhd", "../rtl/b c.vhd"});
    CHECK(cmds[2] == std::vector<std::string>{"vlog", "+define+A=1", "[file join x y]"});
}

TEST_CASE("import: a compile script becomes libraries, files and tests", "[import]") {
    const std::string script = R"(vlib work
vlib libs/util
vmap util libs/util
vcom -2008 -work util src/pkg.vhd src/pkg2.vhd
vcom -93 -work util src/old.vhd
vcom -2008 -explicit src/tb.vhd
vlog -sv +define+W=8+X +incdir+inc -work work rtl/a.v rtl/b.sv
do more.do
vsim -c -do "run -all; quit" -gN=3 work.tb
vsim -c -do sim.do +FAST -G/tb/M=1 tb +acc {+T=a b} +notimingchecks +delay_mode_path
vsim -c -do sim.do -do "run 1 us; quit" tb
mystery 1 2
)";
    ImportOptions o;
    o.scriptDir = "/p/scripts";
    o.projectDir = "/p";
    o.iniText = "[Library]\nunisim = /vendor/unisim\nutil = /elsewhere/util\n";
    o.readFile = [](const std::string& f) -> std::optional<std::string> {
        if (f == "/p/scripts/more.do")
            return std::string("vcom -2008 src/extra.vhd\n");
        if (f == "/p/scripts/sim.do")
            return std::string("run -all\n");
        return std::nullopt;
    };
    const ImportResult r = importDoScript(script, o);
    const Project& p = r.project;
    REQUIRE(p.libraries.size() == 2);
    CHECK(p.libraries[0].name == "work");
    CHECK(p.libraries[0].path == "scripts/work");
    CHECK(p.libraries[1].name == "util");
    CHECK(p.libraries[1].path == "scripts/libs/util"); // vmap beats the ini
    REQUIRE(p.libraries[1].files.size() == 3);
    CHECK(p.libraries[1].files[0].path == "scripts/src/pkg.vhd");
    CHECK(p.settings.vhdl == "08");
    CHECK(p.libraries[1].files[0].vhdl.empty());
    CHECK(p.libraries[1].files[2].vhdl == "93");
    const auto& work = p.libraries[0].files;
    REQUIRE(work.size() == 4);
    CHECK(work[0].relaxed);
    CHECK(work[1].effectiveLanguage() == Language::SystemVerilog); // -sv on a .v file
    CHECK(work[1].defines == std::vector<std::string>{"W=8", "X"});
    CHECK(work[1].incdirs == std::vector<std::string>{"scripts/inc"});
    CHECK(work[3].path == "scripts/src/extra.vhd"); // from more.do
    REQUIRE(p.settings.mappings.size() == 1);
    CHECK(p.settings.mappings[0].first == "unisim");
    REQUIRE(p.tests.size() == 3);
    CHECK(p.tests[0].name == "tb");
    CHECK(p.tests[0].top == "work.tb");
    CHECK(p.tests[0].commands == "run -all; quit");
    CHECK(p.tests[0].generics == std::vector<std::string>{"N=3"});
    CHECK(p.tests[1].name == "tb_2");
    CHECK(p.tests[1].doScript == "scripts/sim.do");
    CHECK(p.tests[1].generics == std::vector<std::string>{"/tb/M=1"});
    CHECK(p.tests[1].plusargs == std::vector<std::string>{"+FAST", "+T=a b"}); // only those of the design
    CHECK(p.tests[2].doScript.empty());
    CHECK(p.tests[2].commands == "do {scripts/sim.do}; run 1 us; quit"); // both, in order
    bool warned = false;
    for (const std::string& w : r.warnings)
        warned = warned || w.find("mystery") != std::string::npos;
    CHECK(warned);
}

TEST_CASE("Tcl splitting: escapes, nested braces and brackets, unknown and changed variables", "[import]") {
    const auto cmds =
        splitTclCommands("set A one; set A two\n"
                         "x $A ${A}b $B \"$A [f \"q\" [g]] \\\"q\\\"\" a\\ b \\$A $ \"tab\\tnl\\n\"\n"
                         "y {a {b $A} c} [f [g x] y]z ;; ; \n"
                         "# comment \\\n goes on\nz ${open",
                         {});
    REQUIRE(cmds.size() == 5);
    CHECK(cmds[2] == std::vector<std::string>{"x", "two", "twob", "$B", "two [f \"q\" [g]] \"q\"", "a b",
                                              "$A", "$", "tab\tnl\n"});
    CHECK(cmds[3] == std::vector<std::string>{"y", "a {b $A} c", "[f [g x] y]z"});
    CHECK(cmds[4].front() == "z");
    CHECK(splitTclCommands("", {}).empty());
    CHECK(splitTclCommands("a {unclosed", {}).size() == 1);
    CHECK(splitTclCommands("a \"unclosed", {}).size() == 1);
    CHECK(splitTclCommands("a [unclosed", {}).size() == 1);
    CHECK(splitTclCommands("a \\", {}).size() == 1);
}

TEST_CASE("import: less usual scripts", "[import]") {
    ImportOptions o;
    o.scriptDir = "/p";
    o.projectDir = "/p";
    o.readFile = [](const std::string& f) -> std::optional<std::string> {
        if (f == "/p/loop.do")
            return std::string("do loop.do\nvcom again.vhd\n");
        return std::nullopt;
    };
    const ImportResult r =
        importDoScript("vlib empty\nvcom -work ghost\n"
                       "vcom -work lib source.txt odd.v\n"
                       "vlog -work lib source.inc more.vhd\n"
                       "do missing.do\ndo loop.do\n"
                       "vsim -c\n"
                       "vsim -g N=4 -sv_seed 12 -sv_seed random -lib lib -t ps top!x other.y\n",
                       o);
    const Project& p = r.project;
    const auto warned = [&](const char* text) {
        for (const std::string& w : r.warnings)
            if (w.find(text) != std::string::npos)
                return true;
        return false;
    };
    CHECK(warned("library 'ghost' has no source files"));
    REQUIRE(p.settings.mappings.size() == 1); // a library without sources is a mapping
    CHECK(p.settings.mappings[0] == std::pair<std::string, std::string>("empty", "empty"));
    CHECK(warned("cannot read 'missing.do'"));
    CHECK(warned("nested too deeply"));
    CHECK(warned("vsim without a design unit"));
    REQUIRE_FALSE(p.libraries.empty());
    const auto& files = p.libraries[0].files;
    REQUIRE(files.size() == 4);
    CHECK(files[1].effectiveLanguage() == Language::Vhdl);    // vcom decides, not the name of the file
    CHECK(files[3].effectiveLanguage() == Language::Verilog); // vlog decides
    REQUIRE(p.tests.size() == 1);
    CHECK(p.tests[0].generics == std::vector<std::string>{"N=4"});
    CHECK(p.tests[0].seeds == std::vector<std::uint64_t>{12});
    CHECK(p.tests[0].top == "lib.top!x other.y");
    CHECK(p.tests[0].name == "top_x");
}

namespace {

/// The first error of a project text, "line: text".
std::string firstError(const std::string& text) {
    const ParseResult r = parseProject(text);
    return r.errors.empty() ? std::string() : std::to_string(r.errors[0].line) + ": " + r.errors[0].text;
}

bool warnedOf(const ImportResult& r, const std::string& text) {
    for (const std::string& w : r.warnings)
        if (w.find(text) != std::string::npos)
            return true;
    return false;
}

} // namespace

TEST_CASE("project file: every wrong value is an error with its line", "[project]") {
    CHECK(firstError("[project]\nwave = maybe\n") == "2: 'wave' must be on or off");
    CHECK(firstError("[project]\njobs = -1\n") == "2: 'jobs' must be a whole number");
    CHECK(firstError("[project]\njobs = 4x\n") == "2: 'jobs' must be a whole number");
    CHECK(firstError("[project]\ntimeout = 0\n") == "2: 'timeout' must be a whole number greater than 0");
    CHECK(firstError("[project]\nmap = unisim\n") == "2: 'map' needs a library name and a directory");
    CHECK(firstError("[project]\n = x\n") == "2: missing key before '='");
    CHECK(firstError("name = x\n") == "1: 'name' outside of a section");
    CHECK(firstError("[library x\n") == "1: section header must end with ']'");
    CHECK(firstError("[library a*b]\n").find("1: invalid library name 'a*b'") == 0);
    CHECK(firstError("[library x]\nfile =\n") == "2: 'file' needs a path");
    CHECK(firstError("[library x]\nfile = a.vhd vhdl=77\n") == "2: unknown VHDL standard '77' for a.vhd");
    CHECK(firstError("[library x]\nfile = a.v define=\n").find("2: unknown file option 'define='") == 0);
    CHECK(firstError("[test t]\ntop = x\ngeneric = WIDTH\n") == "3: 'generic' must be NAME=VALUE");
    CHECK(firstError("[test t]\ntop = x\ngeneric = =3\n") == "3: 'generic' must be NAME=VALUE");
    CHECK(firstError("[test t]\ntop = x\nseeds = 1 two\n") == "3: seed 'two' is not a whole number");
    CHECK(firstError("[test t]\ntop = x\ncoverage = 2\n") == "3: 'coverage' must be on or off");
}

TEST_CASE("project file: less common keys survive writing and reading", "[project]") {
    const std::string text = "[project]\nregression_dir = out/reg\nlibrary_root = libs/\ncoverage = off\n"
                             "[library ip]\nfile = a.inc verilog\nfile = b.sv vhdl\nfile = c.v sv\n"
                             "[test t]\ntop = x\ncoverage = on\nwave = no\nowner = me\n";
    const ParseResult r = parseProject(text);
    REQUIRE(r.ok());
    REQUIRE(r.warnings.size() == 1); // owner
    const auto& files = r.project.libraries[0].files;
    CHECK(files[0].effectiveLanguage() == Language::Verilog);
    CHECK(files[1].effectiveLanguage() == Language::Vhdl);
    CHECK(files[2].effectiveLanguage() == Language::SystemVerilog);
    CHECK(r.project.libraryPath(r.project.libraries[0]) == "libs/ip"); // no double slash
    const std::string out = writeProject(r.project);
    for (const char* line : {"regression_dir = out/reg\n", "file = a.inc verilog\n", "file = b.sv vhdl\n",
                             "file = c.v sv\n", "coverage = on\n", "wave = off\n", "owner = me\n"}) {
        INFO(line);
        CHECK(out.find(line) != std::string::npos);
    }
    CHECK(writeProject(parseProject(out).project) == out);
}

TEST_CASE("project file: saving to and loading from the disk", "[project]") {
    const TempDir d;
    Project p = parseProject("[project]\nname = d\n[library work]\nfile = a.vhd\n").project;
    std::string error;
    REQUIRE(saveProject(p, d.file("x.lvdproj"), &error));
    const LoadedProject l = loadProject(d.file("x.lvdproj"));
    REQUIRE(l.ok());
    CHECK(l.dir == d.str());
    CHECK(l.text == writeProject(p));
    CHECK(l.project.fileCount() == 1);
    CHECK_FALSE(saveProject(p, d.file("no/such/x.lvdproj"), &error));
    CHECK(error == "cannot write '" + d.file("no/such/x.lvdproj") + "'");
    CHECK_FALSE(loadProject(d.file("none.lvdproj")).ok());
    d.write("bad.lvdproj", "[project]\njobs = x\n[test t]\n");
    const LoadedProject bad = loadProject(d.file("bad.lvdproj"));
    CHECK(bad.error == d.file("bad.lvdproj") + ":2: 'jobs' must be a whole number\n" + d.file("bad.lvdproj") +
                           ": test 't' has no 'top'");
#ifdef __linux__
    CHECK_FALSE(saveProject(p, "/dev/full", &error)); // opens, but nothing can be written
    CHECK(error == "cannot write '/dev/full'");
#endif
}

TEST_CASE("Tcl splitting: files with CR LF line ends", "[import]") {
    const auto cmds = splitTclCommands("vcom -work lib \\\r\n  a.vhd \\\r\n  b.vhd\r\n"
                                       "# a comment \\\r\n goes on\r\nx \"one\\\r\n   two\"\r\n",
                                       {});
    REQUIRE(cmds.size() == 2);
    CHECK(cmds[0] == std::vector<std::string>{"vcom", "-work", "lib", "a.vhd", "b.vhd"});
    CHECK(cmds[1] == std::vector<std::string>{"x", "one two"});
}

TEST_CASE("import: commands over several lines fit into the project file", "[import]") {
    const ImportResult r = importDoScript("vcom a.vhd\nvsim -c -do {\n  # start\n  force a \\\n    1\n"
                                          "  run 1 us;\n\n  quit\n} a\n",
                                          {});
    REQUIRE(r.project.tests.size() == 1);
    CHECK(r.project.tests[0].commands == "force a      1; run 1 us; quit");
    const ParseResult back = parseProject(writeProject(r.project));
    REQUIRE(back.ok());
    CHECK(back.project.tests[0].commands == r.project.tests[0].commands);
}

TEST_CASE("import: without folders, with full paths and with broken argument files", "[import]") {
    const TempDir d;
    d.write("lost.do", "x");
    ImportOptions o;
    o.iniText = "[Library]\nunisim = /v/unisim\nip = /v/ip\n";
    const std::string script = "vlib ip\nvmap UNISIM u\nvcom src/../a.vhd " + d.file("b.vhd") +
                               "\nvcom -f gone.f\ndo\ndo " + d.file("lost.do") + "\nsource {$x ${y}}\n";
    const ImportResult r = importDoScript(script, o); // no readFile: nothing can be read
    REQUIRE(r.project.libraries.size() == 1);
    const auto& files = r.project.libraries[0].files;
    REQUIRE(files.size() >= 2);
    CHECK(files[0].path == "a.vhd");
    CHECK(files[1].path == d.file("b.vhd"));
    CHECK(warnedOf(r, "gone.f"));
    CHECK(warnedOf(r, "cannot read '" + d.file("lost.do") + "' (do)"));
    CHECK(warnedOf(r, "cannot read '$x ${y}' (source)"));
    // both libraries are known from the script: the ini adds nothing
    REQUIRE(r.project.settings.mappings.size() == 2);
    for (const auto& [name, path] : r.project.settings.mappings)
        CHECK((name == "ip" || name == "UNISIM"));
}

TEST_CASE("import: a project folder that cannot be related to the script", "[import]") {
    const TempDir d;
    ImportOptions o;
    o.scriptDir = d.str();
    o.projectDir = "elsewhere"; // relative: no way from it to a full path
    std::string asked;
    o.readFile = [&](const std::string& f) -> std::optional<std::string> {
        asked = f;
        return std::string("vcom b.vhd\n");
    };
    const ImportResult r = importDoScript("vmap ip\nvcom a.vhd\ndo " + d.file("sub/x.do") + "\n", o);
    CHECK(asked == d.file("sub/x.do"));
    REQUIRE(r.project.libraries.size() == 1); // `vmap ip` only asks
    REQUIRE(r.project.libraries[0].files.size() == 2);
    CHECK(r.project.libraries[0].files[0].path == d.file("a.vhd"));
    CHECK(r.project.settings.mappings.empty());
}
