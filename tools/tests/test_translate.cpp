// SPDX-License-Identifier: GPL-3.0-or-later
#include "text_util.hpp"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <map>
#include <set>
#include <translate.hpp>

using namespace lvd::tools;
using Args = std::vector<std::string>;

namespace {

Context makeCtx(std::set<std::string> dirs = {"work"}, std::map<std::string, std::string> files = {}) {
    Context c;
    c.dirExists = [dirs](const std::string& p) { return dirs.count(p) > 0; };
    c.readFile = [files](const std::string& p) -> std::optional<std::string> {
        auto it = files.find(p);
        if (it == files.end())
            return std::nullopt;
        return it->second;
    };
    c.compatTcl = "/x/lvdcompat.tcl";
    c.tempDir = "/tmp/t";
    return c;
}

} // namespace

// ---------------------------------------------------------------------------------------------
TEST_CASE("vlib creates directories and reports existing ones") {
    auto p = planVlib({"work", "libs"}, makeCtx({"libs"}));
    REQUIRE(p.ok());
    REQUIRE(p.directories == Args{"work"});
    REQUIRE(p.keepFiles.size() == 1);
    REQUIRE(p.keepFiles[0].path == "work/_NVC_LIB"); // marks the directory as a library for nvc
    REQUIRE(p.message.find("Creating library 'work'") != std::string::npos);
    REQUIRE(p.message.find("'libs' already exists") != std::string::npos);
    REQUIRE(p.calls.empty());

    REQUIRE_FALSE(planVlib({}, makeCtx()).ok());
    REQUIRE(planVlib({"-type", "directory", "x"}, makeCtx()).directories == Args{"x"});
}

TEST_CASE("vmap records, shows and lists mappings") {
    Context c = makeCtx();
    c.libs.set("unisim", "libs/unisim");

    auto set = planVmap({"mylib", "some/dir"}, c);
    REQUIRE(set.mappings.size() == 1);
    REQUIRE(set.mappings[0] == std::make_pair(std::string("mylib"), std::string("some/dir")));

    REQUIRE(planVmap({"unisim"}, c).message == "unisim = libs/unisim\n");
    REQUIRE_FALSE(planVmap({"nothere"}, c).ok());
    REQUIRE(planVmap({}, c).message == "unisim = libs/unisim\n");
    REQUIRE(planVmap({}, makeCtx()).message == "No library mappings.\n");
    REQUIRE_FALSE(planVmap({"a", "b", "c"}, c).ok());
}

TEST_CASE("vmap removes mappings") {
    Context c = makeCtx();
    c.libs.set("unisim", "libs/unisim");
    auto p = planVmap({"-del", "UNISIM"}, c);
    REQUIRE(p.ok());
    REQUIRE(p.removedMappings == Args{"UNISIM"});
    REQUIRE(p.mappings.empty());
    REQUIRE(p.warnings.empty());

    auto other = planVmap({"-del", "unisim", "nothere"}, c); // clean scripts must not fail on it
    REQUIRE(other.ok());
    REQUIRE(other.removedMappings == Args{"unisim"});
    REQUIRE(other.warnings.size() == 1);
    REQUIRE_FALSE(planVmap({"-del"}, c).ok());
}

TEST_CASE("vdir lists a library with nvc") {
    Context c = makeCtx({"work", "libs/cells"});
    c.libs.set("unisim", "libs/unisim");
    REQUIRE(planVdir({}, c).calls[0].args == Args{"--work=work:work", "--list"});
    REQUIRE(planVdir({"-lib", "unisim"}, c).calls[0].args == Args{"--work=unisim:libs/unisim", "--list"});
    REQUIRE(planVdir({"libs/cells"}, c).calls[0].args == Args{"--work=cells:libs/cells", "--list"});
    REQUIRE_FALSE(planVdir({"nothere"}, c).ok());
    REQUIRE_FALSE(planVdir({"-lib", "work", "unit"}, c).ok());
}

TEST_CASE("vdel deletes whole libraries only") {
    Context c = makeCtx();
    c.libs.set("mylib", "libs/mylib");
    REQUIRE(planVdel({"-all"}, c).deleteLibrary == "work");
    REQUIRE(planVdel({"-lib", "mylib", "-all"}, c).deleteLibrary == "libs/mylib");
    for (const Args& bad : {Args{}, Args{"top"}, Args{"-all", "top"}, Args{"-lib", "nothere", "-all"}}) {
        const auto p = planVdel(bad, c);
        CHECK_FALSE(p.ok());
        CHECK(p.deleteLibrary.empty());
    }
}

TEST_CASE("every tool has a planner and a help text") {
    for (const char* tool : {"vlib", "vmap", "vdir", "vdel", "vcom", "vlog", "vopt", "vsim"}) {
        INFO(tool);
        CHECK(plannerFor(tool) != nullptr);
        CHECK(toolHelp(tool).find(std::string("usage: ") + tool) == 0);
    }
    CHECK(plannerFor("nosuchtool") == nullptr);
    CHECK(toolHelp("nosuchtool").empty());
    CHECK(toolHelp("vsim").find("+notimingchecks") != std::string::npos);
    CHECK(toolHelp("vsim").find("Accepted without effect: -t ") != std::string::npos);
}

// ---------------------------------------------------------------------------------------------
TEST_CASE("vcom translates to nvc analysis") {
    auto p = planVcom({"a.vhd", "b.vhd"}, makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.warnings.empty());
    REQUIRE(p.calls.size() == 1);
    REQUIRE(p.calls[0].args == Args{"--std=08", "--work=work:work", "-a", "a.vhd", "b.vhd"});
}

TEST_CASE("vcom puts the global nvc arguments first") {
    Context c = makeCtx();
    c.nvcGlobalArgs = {"-L", "/nvc/lib"};
    REQUIRE(planVcom({"a.vhd"}, c).calls[0].args ==
            Args{"-L", "/nvc/lib", "--std=08", "--work=work:work", "-a", "a.vhd"});
}

TEST_CASE("vcom standard selection") {
    auto std = [](const Args& a) { return planVcom(a, makeCtx()).calls[0].args[0]; };
    REQUIRE(std({"-93", "a.vhd"}) == "--std=93");
    REQUIRE(std({"-2002", "a.vhd"}) == "--std=02");
    REQUIRE(std({"-2008", "a.vhd"}) == "--std=08");
    REQUIRE(std({"-2019", "a.vhd"}) == "--std=19");
    REQUIRE(std({"-2008", "-93", "a.vhd"}) == "--std=93"); // the last one wins

    auto p = planVcom({"-87", "a.vhd"}, makeCtx());
    REQUIRE(p.calls[0].args[0] == "--std=93");
    REQUIRE(p.warnings.size() == 1);

    Context c = makeCtx();
    c.defaultStd = "02";
    REQUIRE(planVcom({"a.vhd"}, c).calls[0].args[0] == "--std=02");
}

TEST_CASE("vcom takes the VHDL editions in every obvious spelling") {
    const std::vector<std::pair<const char*, const char*>> spellings = {
        {"-1993", "--std=93"}, {"-2000", "--std=00"}, {"-00", "--std=00"},
        {"-02", "--std=02"},   {"-08", "--std=08"},   {"-19", "--std=19"}};
    for (const auto& [option, expected] : spellings) {
        INFO(option);
        const auto p = planVcom({option, "a.vhd"}, makeCtx());
        REQUIRE(p.ok());
        CHECK(p.warnings.empty());
        CHECK(p.calls[0].args == Args{expected, "--work=work:work", "-a", "a.vhd"});
    }
    const auto old = planVcom({"-1987", "a.vhd"}, makeCtx());
    CHECK(old.calls[0].args[0] == "--std=93");
    REQUIRE(old.warnings.size() == 1);
    CHECK(old.warnings[0].find("VHDL-87") != std::string::npos);

    // the last one wins, and only that one is worth a warning
    const auto last = planVcom({"-1987", "-1993", "-2000", "-08", "a.vhd"}, makeCtx());
    CHECK(last.calls[0].args[0] == "--std=08");
    CHECK(last.warnings.empty());
    CHECK(planVcom({"-08", "a.vhd", "-2000"}, makeCtx()).calls[0].args[0] == "--std=00");
}

TEST_CASE("a number that is not a VHDL edition is named together with the editions") {
    for (const char* option : {"-1995", "-1", "-2005"}) {
        INFO(option);
        const auto p = planVcom({"-93", option, "a.vhd"}, makeCtx());
        REQUIRE(p.ok());
        CHECK(p.calls[0].args == Args{"--std=93", "--work=work:work", "-a", "a.vhd"});
        REQUIRE(p.warnings.size() == 1);
        CHECK(p.warnings[0].find(std::string("'") + option + "'") != std::string::npos);
        CHECK(p.warnings[0].find("-93, -2000, -2002, -2008 and -2019") != std::string::npos);
        const auto strict = planVcom({"-strict", option, "a.vhd"}, makeCtx());
        CHECK_FALSE(strict.ok());
        CHECK(strict.error.find("-2019") != std::string::npos);
    }
    // the other tools have no editions: an option like any other
    for (const auto& p :
         {planVlog({"-1995", "a.v"}, makeCtx()), planVsim({"-c", "-1993", "top"}, makeCtx())}) {
        REQUIRE(p.ok());
        REQUIRE(p.warnings.size() == 1);
        CHECK(p.warnings[0].find("editions") == std::string::npos);
    }
}

TEST_CASE("LVDSIM_STD: every spelling, VHDL-87 and values that are not an edition") {
    const std::vector<std::pair<const char*, const char*>> spellings = {
        {"93", "93"}, {"1993", "93"}, {"2000", "00"}, {"02", "02"},
        {"8", "08"},  {"2008", "08"}, {"19", "19"}};
    for (const auto& [value, expected] : spellings) {
        INFO(value);
        Context c = makeCtx();
        setDefaultStandard(c, value);
        CHECK(c.defaultStd == expected);
        for (const auto& p : {planVcom({"a.vhd"}, c), planVsim({"-c", "top"}, c)}) {
            REQUIRE(p.ok());
            CHECK(p.warnings.empty());
            CHECK(p.calls[0].args[0] == std::string("--std=") + expected);
        }
    }

    Context old = makeCtx();
    setDefaultStandard(old, "87");
    for (const auto& p : {planVcom({"a.vhd"}, old), planVsim({"-c", "top"}, old)}) {
        REQUIRE(p.ok());
        CHECK(p.calls[0].args[0] == "--std=93");
        REQUIRE(p.warnings.size() == 1);
        CHECK(p.warnings[0].find("LVDSIM_STD=87") != std::string::npos);
    }
    CHECK(planVcom({"-2008", "a.vhd"}, old).warnings.empty()); // not used

    Context bad = makeCtx();
    setDefaultStandard(bad, "2005");
    for (const auto& p : {planVcom({"a.vhd"}, bad), planVsim({"-c", "top"}, bad)}) {
        REQUIRE_FALSE(p.ok());
        CHECK(p.calls.empty());
        CHECK(p.error.find("LVDSIM_STD is '2005'") != std::string::npos);
        CHECK(p.error.find("2019") != std::string::npos);
    }
    CHECK(planVcom({"-2008", "a.vhd"}, bad).ok());
    CHECK(planVlog({"a.v"}, bad).ok());
}

TEST_CASE("vcom libraries: -work, -work=, mappings and -L") {
    SECTION("directory named like the library") {
        auto p = planVcom({"-work", "mylib", "a.vhd"}, makeCtx({"mylib"}));
        REQUIRE(p.calls[0].args[1] == "--work=mylib:mylib");
    }
    SECTION("inline form") {
        auto p = planVcom({"-work=mylib", "a.vhd"}, makeCtx({"mylib"}));
        REQUIRE(p.ok());
        REQUIRE(p.calls[0].args[1] == "--work=mylib:mylib");
    }
    SECTION("lvdsim.ini mapping") {
        Context c = makeCtx({});
        c.libs.set("mylib", "libs/mylib");
        REQUIRE(planVcom({"-work", "mylib", "a.vhd"}, c).calls[0].args[1] == "--work=mylib:libs/mylib");
    }
    SECTION("-L adds mapped libraries and skips unknown ones and the work library") {
        Context c = makeCtx();
        c.libs.set("unisim", "/u/unisim");
        auto p = planVcom({"-L", "unisim", "-L", "nothere", "-L", "work", "a.vhd"}, c);
        REQUIRE(p.ok());
        REQUIRE(p.calls[0].args ==
                Args{"--std=08", "--work=work:work", "--map=unisim:/u/unisim", "-a", "a.vhd"});
    }
    SECTION("the libraries of lvdsim.ini are visible without -L if they exist") {
        Context c = makeCtx({"work", "/u/unisim", "libs/w"});
        c.libs.set("unisim", "/u/unisim");
        c.libs.set("gone", "/u/gone");
        c.libs.set("work", "libs/w");
        REQUIRE(planVcom({"a.vhd"}, c).calls[0].args ==
                Args{"--std=08", "--work=work:libs/w", "--lazy-map=unisim:/u/unisim", "-a", "a.vhd"});
        REQUIRE(planVcom({"-L", "UNISIM", "a.vhd"}, c).calls[0].args ==
                Args{"--std=08", "--work=work:libs/w", "--map=UNISIM:/u/unisim", "-a", "a.vhd"});
        REQUIRE(planVcom({"-work", "unisim", "a.vhd"}, c).calls[0].args ==
                Args{"--std=08", "--work=unisim:/u/unisim", "-a", "a.vhd"});
    }
    SECTION("-work creates a missing library") {
        for (const auto& p : {planVcom({"-work", "cells", "a.vhd"}, makeCtx({})),
                              planVlog({"-work", "cells", "a.v"}, makeCtx({}))}) {
            REQUIRE(p.ok());
            CHECK(p.directories == Args{"cells"});
            REQUIRE(p.keepFiles.size() == 1);
            CHECK(p.keepFiles[0].path == "cells/_NVC_LIB");
            CHECK(p.message == "Creating library 'cells'.\n");
            CHECK(std::count(p.calls[0].args.begin(), p.calls[0].args.end(), "--work=cells:cells") == 1);
        }
        CHECK_FALSE(planVsim({"-c", "-lib", "cells", "top"}, makeCtx({})).ok());
    }
    SECTION("a missing work library is reported with the fix") {
        auto p = planVcom({"a.vhd"}, makeCtx({}));
        REQUIRE_FALSE(p.ok());
        REQUIRE(p.error.find("vlib work") != std::string::npos);
        REQUIRE(p.calls.empty());
    }
}

TEST_CASE("a library given by its directory has the name of the directory") {
    const Context c = makeCtx({"C:/p/libs/mylib", "../rel/other", "D:/x/work/"});
    auto p = planVsim({"-c", "-lib", "C:/p/libs/mylib", "-L", "../rel/other", "tb"}, c);
    REQUIRE(p.ok());
    const Args& a = p.calls.back().args;
    CHECK(std::count(a.begin(), a.end(), "--work=mylib:C:/p/libs/mylib") == 1);
    CHECK(std::count(a.begin(), a.end(), "--map=other:../rel/other") == 1);
    CHECK(planVcom({"-work", "D:/x/work/", "a.vhd"}, c).calls[0].args[1] == "--work=work:D:/x/work/");
}

TEST_CASE("vcom arguments and unsupported options") {
    REQUIRE_FALSE(planVcom({}, makeCtx()).ok());
    REQUIRE_FALSE(planVcom({"-2008"}, makeCtx()).ok()); // no files
    REQUIRE_FALSE(planVcom({"-work"}, makeCtx()).ok()); // missing argument

    SECTION("known options without effect are named in one warning") {
        auto p =
            planVcom({"-quiet", "-novopt", "-O0", "-suppress", "1234", "-suppress", "5", "a.vhd"}, makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.warnings == Args{"(lvdsim) accepted without effect: -O0 -suppress"});
        REQUIRE(planVcom({"-strict", "-O0", "a.vhd"}, makeCtx()).ok());
        REQUIRE(p.calls[0].args.back() == "a.vhd"); // -suppress consumed its argument
        REQUIRE(p.calls[0].args.size() == 4);
    }
    SECTION("options that ask for what happens anyway are silent") {
        auto p = planVcom({"-quiet", "-nologo", "-novopt", "+acc", "+acc=v", "a.vhd"}, makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.warnings.empty());
        REQUIRE(p.calls[0].args == Args{"--std=08", "--work=work:work", "-a", "a.vhd"});
    }
    SECTION("synthesis checks and PSL reach nvc") {
        auto p = planVcom({"-check_synthesis", "-lvdpsl", "-check_synthesis", "a.vhd"}, makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.warnings.empty());
        REQUIRE(p.calls[0].args ==
                Args{"--std=08", "--work=work:work", "-a", "--check-synthesis", "--psl", "a.vhd"});
    }
    SECTION("a log file") {
        REQUIRE(planVcom({"-l", "c.log", "a.vhd"}, makeCtx()).logFile == "c.log");
        REQUIRE(planVcom({"a.vhd"}, makeCtx()).logFile.empty());
    }
    SECTION("timing checks belong to vsim") {
        auto p = planVcom({"+notimingchecks", "a.vhd"}, makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.warnings.empty());
        REQUIRE(p.message.find("vsim +notimingchecks") != std::string::npos);
        REQUIRE(p.calls[0].args.size() == 4);
    }
    SECTION("-explicit relaxes operator resolution") {
        auto p = planVcom({"-explicit", "a.vhd"}, makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.warnings.empty());
        const auto& a = p.calls[0].args;
        REQUIRE(std::find(a.begin(), a.end(), "--relaxed") != a.end());
        REQUIRE(a.back() == "a.vhd");
    }
    SECTION("unknown options warn and are skipped") {
        auto p = planVcom({"-frobnicate", "a.vhd"}, makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.warnings.size() == 1);
        REQUIRE(p.warnings[0].find("-frobnicate") != std::string::npos);
    }
    SECTION("strict mode turns them into errors, by flag or by context") {
        REQUIRE_FALSE(planVcom({"-strict", "-frobnicate", "a.vhd"}, makeCtx()).ok());
        Context c = makeCtx();
        c.strict = true;
        REQUIRE_FALSE(planVcom({"-frobnicate", "a.vhd"}, c).ok());
        REQUIRE(planVcom({"-strict", "a.vhd"}, makeCtx()).ok()); // the flag itself is not passed on
    }
}

TEST_CASE("argument files given with -f are expanded") {
    auto files = std::map<std::string, std::string>{
        {"list.f", "a.vhd\n// comment\n# another\n\"dir with space/b.vhd\"\n-f more.f\n"},
        {"more.f", "-2002 c.vhd"},
    };
    auto p = planVcom({"-f", "list.f", "d.vhd"}, makeCtx({"work"}, files));
    REQUIRE(p.ok());
    REQUIRE(p.calls[0].args ==
            Args{"--std=02", "--work=work:work", "-a", "a.vhd", "dir with space/b.vhd", "c.vhd", "d.vhd"});

    auto missing = planVcom({"-f", "nope.f"}, makeCtx());
    REQUIRE_FALSE(missing.ok());
    REQUIRE(missing.error.find("nope.f") != std::string::npos);

    std::string err;
    REQUIRE(expandArgFiles({"x", "-f", "list.f"}, makeCtx({}, files).readFile, &err).size() == 5);

    auto loop = std::map<std::string, std::string>{{"a.f", "-f a.f"}};
    REQUIRE_FALSE(planVcom({"-f", "a.f"}, makeCtx({"work"}, loop)).ok()); // recursion is cut off
}

// ---------------------------------------------------------------------------------------------
TEST_CASE("vlog translates defines, include directories and -sv") {
    auto p = planVlog({"-sv", "+define+A=1+B", "+incdir+inc1+inc2", "x.sv", "y.v"}, makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.warnings.empty());
    REQUIRE(p.calls[0].args == Args{"--work=work:work", "-a", "--keywords=1800-2017", "-D", "A=1", "-D", "B",
                                    "-I", "inc1", "-I", "inc2", "x.sv", "y.v"});

    const auto nosva = planVlog({"-sv", "-nosva", "x.sv"}, makeCtx());
    REQUIRE(nosva.ok());
    const Args& na = nosva.calls.at(0).args;
    CHECK(std::count(na.begin(), na.end(), "--no-assertions") == 1);
    CHECK(na.back() == "x.sv");

    auto plain = planVlog({"x.v"}, makeCtx());
    REQUIRE(plain.calls[0].args == Args{"--work=work:work", "-a", "x.v"});
    REQUIRE_FALSE(planVlog({}, makeCtx()).ok());

    auto ign = planVlog({"+acc", "-timescale", "1ns/1ps", "-quiet", "x.v"}, makeCtx());
    REQUIRE(ign.warnings == Args{"(lvdsim) accepted without effect: -timescale"});
    REQUIRE(ign.calls[0].args.back() == "x.v");

    auto unit = planVlog({"-mfcu", "+notimingchecks", "-l", "v.log", "x.v", "y.v"}, makeCtx());
    REQUIRE(unit.warnings.empty());
    REQUIRE(unit.calls[0].args == Args{"--work=work:work", "-a", "--single-unit", "x.v", "y.v"});
    REQUIRE(unit.message.find("vsim +notimingchecks") != std::string::npos);
    REQUIRE(unit.logFile == "v.log");

    auto permissive = planVlog({"-permissive", "x.v"}, makeCtx());
    REQUIRE(permissive.warnings.empty());
    REQUIRE(permissive.calls[0].args == Args{"--work=work:work", "-a", "--relaxed", "x.v"});
}

// ---------------------------------------------------------------------------------------------
TEST_CASE("design unit names") {
    auto a = parseDesignUnit("work.top");
    REQUIRE(a.library == "work");
    REQUIRE(a.unit == "top");
    REQUIRE(a.architecture.empty());
    auto b = parseDesignUnit("top");
    REQUIRE(b.library.empty());
    REQUIRE(b.unit == "top");
    auto c = parseDesignUnit("lib.top(rtl)");
    REQUIRE(c.library == "lib");
    REQUIRE(c.unit == "top");
    REQUIRE(c.architecture == "rtl");
}

TEST_CASE("vsim names the VHDL standard only when the user chose one") {
    Context c = makeCtx();
    REQUIRE(planVsim({"-c", "top"}, c).calls[0].args[0] == "--work=work:work");
    c.defaultStd = "93";
    c.stdIsSet = true;
    REQUIRE(planVsim({"-c", "top"}, c).calls[0].args[0] == "--std=93");
}

TEST_CASE("vsim batch run with a command string") {
    auto p = planVsim({"-c", "-do", "run 100 ns; quit -f", "work.top"}, makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.warnings.empty());
    REQUIRE(p.calls.size() == 1);
    REQUIRE(p.calls[0].args ==
            Args{"--work=work:work", "-e", "top", "--do", "/x/lvdcompat.tcl", "/tmp/t/lvdsim_vsim_do.tcl"});
    // The commands go into a script of their own, run through `do` (results printed as at the prompt).
    REQUIRE(p.files.size() == 2);
    REQUIRE(p.files[0].path == "/tmp/t/lvdsim_vsim_cmds.do");
    REQUIRE(p.files[0].contents == "run 100 ns; quit -f\n");
    REQUIRE(p.files[1].path == "/tmp/t/lvdsim_vsim_do.tcl");
    REQUIRE(p.files[1].contents == "do {/tmp/t/lvdsim_vsim_cmds.do}\n");
}

TEST_CASE("vsim runs an existing script file through do") {
    auto p = planVsim({"-c", "-do", "run.do", "top"}, makeCtx({"work"}, {{"run.do", "run -all\n"}}));
    REQUIRE(p.ok());
    REQUIRE(p.files.size() == 1);
    REQUIRE(p.files[0].contents == "do {run.do}\n");
    REQUIRE(p.calls[0].args.back() == "/tmp/t/lvdsim_vsim_do.tcl");

    SECTION("a file name with braces or spaces stays one Tcl word") {
        auto q = planVsim({"-c", "-do", "my {x} run.do", "top"},
                          makeCtx({"work"}, {{"my {x} run.do", "run -all\n"}}));
        REQUIRE(q.files[0].contents == "do my\\ \\{x\\}\\ run.do\n");
    }
}

TEST_CASE("vsim without -do starts the interactive shell") {
    auto p = planVsim({"-c", "top"}, makeCtx());
    REQUIRE(p.calls[0].args == Args{"--work=work:work", "-e", "top", "-i"});
    REQUIRE(planVsim({"-batch", "top"}, makeCtx()).ok());
}

TEST_CASE("vsim -view shows files and needs no library") {
    const Context none = makeCtx({});
    auto p = planVsim({"-view", "a.fst", "-quiet", "-view", "b.vcd", "-do", "wave.do"}, none);
    REQUIRE(p.ok());
    REQUIRE(p.gui);
    REQUIRE(p.calls.empty());
    REQUIRE(p.guiArgs == Args{"-view", "a.fst", "-view", "b.vcd", "-do", "wave.do"});
    REQUIRE(planVsim({"-gui", "-view", "a.fst"}, none).ok());
    REQUIRE(planVsim({"-c", "-view", "a.fst"}, none).error.find("-c") != std::string::npos);
    REQUIRE(planVsim({"-view", "a.fst", "work.top"}, makeCtx()).error.find("work.top") != std::string::npos);
    REQUIRE_FALSE(planVsim({"-view"}, none).ok());
}

TEST_CASE("vsim generics, libraries and waveform files") {
    Context c = makeCtx({"work", "other"});
    c.libs.set("unisim", "/u/unisim");

    auto p = planVsim({"-c", "-g", "WIDTH=8", "-G", "MODE=fast", "-L", "unisim", "-lib", "other", "top"}, c);
    REQUIRE(p.ok());
    REQUIRE(p.calls[0].args == Args{"--work=other:other", "--map=unisim:/u/unisim", "-e",
                                    "--generic-default=*.WIDTH=8", "-g*.MODE=fast", "top", "-i"});

    auto lib = planVsim({"-c", "other.top"}, c); // library prefix on the unit wins over -lib
    REQUIRE(lib.calls[0].args[0] == "--work=other:other");

    auto wlf = planVsim({"-c", "-do", "run 1 ns", "-wlf", "out.wlf", "top"}, c);
    REQUIRE(wlf.calls[0].args[4] == "--wave=out.fst");
    auto raw = planVsim({"-c", "-do", "run 1 ns", "-wlf", "out", "top"}, c);
    REQUIRE(raw.calls[0].args[4] == "--wave=out.fst");
    auto own = planVsim({"-c", "-do", "run 1 ns", "-lvdwave", "x.fst", "top"}, c);
    REQUIRE(own.calls[0].args[4] == "--wave=x.fst");
}

TEST_CASE("vsim generic overrides joined to the option") {
    Context c = makeCtx();
    auto e = [&](Args a) {
        a.insert(a.begin(), "-c");
        a.push_back("tb");
        return planVsim(a, c);
    };
    auto generics = [](const Plan& p) {
        Args g;
        for (const std::string& a : p.calls.at(0).args)
            if (a.rfind("-g", 0) == 0 || a.rfind("--generic-default", 0) == 0)
                g.push_back(a);
        return g;
    };

    SECTION("-g and -G with the value attached are passed to the elaboration") {
        auto p = e({"-gBUG=1", "-GMODE=fast"});
        REQUIRE(p.ok());
        REQUIRE(p.warnings.empty()); // not an unsupported option any more
        REQUIRE(p.calls[0].args ==
                Args{"--work=work:work", "-e", "--generic-default=*.BUG=1", "-g*.MODE=fast", "tb", "-i"});
    }
    SECTION("-gui is still the GUI option, not a generic") {
        auto p = planVsim({"-gui", "tb"}, c);
        REQUIRE(p.ok());
        REQUIRE(p.gui);
    }
    SECTION("hierarchical names become dotted instance paths below the top level") {
        REQUIRE(generics(e({"-g/tb/u/WIDTH=8"})) == Args{"-gu.WIDTH=8"});
        REQUIRE(generics(e({"-G/TB/u/sub/WIDTH=8"})) == Args{"-gu.sub.WIDTH=8"}); // top matched without case
        REQUIRE(generics(e({"-gu/WIDTH=8"})) == Args{"-gu.WIDTH=8"});             // relative to the top
        REQUIRE(generics(e({"-g/tb/BUG=2"})) == Args{"-gBUG=2"});                 // the top level itself
        REQUIRE(generics(e({"-gu.WIDTH=8"})) == Args{"-gu.WIDTH=8"});             // nvc form is kept
    }
    SECTION("a path that does not start at the top level is an error") {
        auto p = e({"-g/other/u/WIDTH=8"});
        REQUIRE_FALSE(p.ok());
        REQUIRE(p.error.find("does not start at a top-level unit") != std::string::npos);
    }
    SECTION("a path rewritten by an MSYS shell is explained") {
        auto p = e({"-gC:/Program Files/Git/tb/u/WIDTH=8"});
        REQUIRE_FALSE(p.ok());
        REQUIRE(p.error.find("MSYS_NO_PATHCONV") != std::string::npos);
    }
    SECTION("paths through generate statements name the generate iteration") {
        auto p = e({"-g/tb/gen(1)/u/WIDTH=8"});
        REQUIRE(p.ok());
        REQUIRE(generics(p) == Args{"-ggen(1).u.WIDTH=8"});
    }
    SECTION("malformed overrides are errors") {
        REQUIRE_FALSE(e({"-gBUG"}).ok());
        REQUIRE_FALSE(e({"-gBUG="}).ok());
        REQUIRE_FALSE(e({"-G=1"}).ok());
        REQUIRE(e({"-gBUG"}).error.find("-g<name>=<value>") != std::string::npos);
    }
    SECTION("values: integers, quoted strings and based literals") {
        REQUIRE(generics(e({"-gN=-42"})) == Args{"--generic-default=*.N=-42"});
        REQUIRE(generics(e({"-gR=2.5"})) == Args{"--generic-default=*.R=2.5"});
        REQUIRE(generics(e({"-gMSG=\"hello world\""})) == Args{"--generic-default=*.MSG=hello world"});
        REQUIRE(generics(e({"-gMSG=\"say \"\"hi\"\"\""})) == Args{"--generic-default=*.MSG=say \"hi\""});
        REQUIRE(generics(e({"-gMSG=plain"})) == Args{"--generic-default=*.MSG=plain"});
        REQUIRE(generics(e({"-gV=x\"A5\""})) ==
                Args{"--generic-default=*.V=x\"A5\""}); // nvc reads hex bit strings itself
        REQUIRE(generics(e({"-gN=16#FF#"})) == Args{"--generic-default=*.N=255"});
        REQUIRE(generics(e({"-gN=2#1010_0101#"})) == Args{"--generic-default=*.N=165"});
        REQUIRE(generics(e({"-gN=-8#17#"})) == Args{"--generic-default=*.N=-15"});
        REQUIRE(generics(e({"-gN=2#102#"})) ==
                Args{"--generic-default=*.N=2#102#"}); // not a valid literal: nvc reports it
        REQUIRE(generics(e({"-gN=17#1#"})) == Args{"--generic-default=*.N=17#1#"});
        REQUIRE(generics(e({"-gB=true"})) == Args{"--generic-default=*.B=true"});
    }
    SECTION("the same generic twice: -G wins over -g, otherwise the last one") {
        REQUIRE(generics(e({"-GN=1", "-gN=2"})) == Args{"-g*.N=1"});
        REQUIRE(generics(e({"-gN=2", "-GN=1"})) == Args{"-g*.N=1"});
        auto twice = e({"-gN=1", "-gn=3"});
        REQUIRE(generics(twice) == Args{"--generic-default=*.n=3"});
        REQUIRE(twice.warnings.size() == 1);
        REQUIRE(generics(e({"-g/tb/u/W=1", "-gu.W=2"})) == Args{"-gu.W=2"});
    }
    SECTION("the separated form still works") {
        REQUIRE(generics(e({"-g", "N=3", "-G", "/tb/u/W=4"})) == Args{"--generic-default=*.N=3", "-gu.W=4"});
    }
    SECTION("the GUI plan carries the same overrides") {
        Context g = makeCtx();
        g.guiWaveFile = "live.lvw";
        auto p = planVsim({"-gBUG=1", "-g/tb/u/WIDTH=8", "tb"}, g);
        REQUIRE(p.ok());
        REQUIRE(p.gui);
        REQUIRE(generics(p) == Args{"--generic-default=*.BUG=1", "-gu.WIDTH=8"});
        auto cli = planVsim({"-gBUG=1", "tb"}, c); // the command line tool hands them on unchanged
        REQUIRE(cli.guiArgs == Args{"-gBUG=1", "tb"});
    }
}

TEST_CASE("vsim elaborates several design units together") {
    Context c = makeCtx({"work", "other"});
    auto p = planVsim({"-c", "work.top", "work.glbl"}, c);
    REQUIRE(p.ok());
    REQUIRE(p.warnings.empty());
    // The order is kept: the first unit is the root of the signal paths
    REQUIRE(p.calls[0].args == Args{"--work=work:work", "-e", "top", "glbl", "-i"});

    auto order = planVsim({"-c", "a", "b", "GLBL"}, c);
    REQUIRE(order.ok());
    REQUIRE(order.calls[0].args == Args{"--work=work:work", "-e", "a", "b", "GLBL", "-i"});

    // The library prefix is optional on later units and generics still come before the unit names.
    auto g = planVsim({"-c", "-g", "N=3", "-lib", "other", "top", "other.helper"}, c);
    REQUIRE(g.ok());
    REQUIRE(g.calls[0].args ==
            Args{"--work=other:other", "-e", "--generic-default=*.N=3", "top", "helper", "-i"});

    auto bad2 = planVsim({"-c", "top", "other.glbl"}, c); // the first unit comes from the default library
    REQUIRE_FALSE(bad2.ok());
    REQUIRE(bad2.error.find("different libraries") != std::string::npos);

    auto bad = planVsim({"-c", "work.top", "other.glbl"}, c);
    REQUIRE_FALSE(bad.ok());
    REQUIRE(bad.error.find("different libraries") != std::string::npos);
}

TEST_CASE("vsim ignores performance and debug options without eating the design name") {
    auto p = planVsim({"-c", "-voptargs=+acc", "-t", "ps", "-quiet", "-novopt", "-sv_seed", "5", "-msgmode",
                       "both", "-assertdebug", "top"},
                      makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.warnings == Args{"(lvdsim) accepted without effect: -t -sv_seed -msgmode -assertdebug"});
    REQUIRE(p.calls[0].args[2] == "top");
}

TEST_CASE("vsim switches timing checks off and writes a log") {
    auto p = planVsim({"-c", "+notimingchecks", "-l", "run.log", "-gW=1", "top"}, makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.warnings.empty());
    REQUIRE(p.logFile == "run.log");
    REQUIRE(p.calls[0].args ==
            Args{"--work=work:work", "-e", "--no-timing-checks", "--generic-default=*.W=1", "top", "-i"});

    auto gui = planVsim({"-l", "run.log", "top"}, makeCtx()); // the GUI has its own transcript
    REQUIRE(gui.ok());
    REQUIRE(gui.logFile.empty());
    REQUIRE(gui.warnings.size() == 1);
}

TEST_CASE("vsim loads libraries of C functions") {
    auto p = planVsim({"-c", "-sv_lib", "a", "-sv_lib", "sub/b.dll", "top"}, makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.warnings.empty());
    REQUIRE(p.calls[0].args ==
            Args{"--work=work:work", "--dpi-lib=a", "--dpi-lib=sub/b.dll", "-e", "top", "-i"});

    p = planVsim({"-c", "-sv_root", "libs", "-sv_lib", "a", "-sv_lib", "/x/b", "-sv_lib", "C:/y/c", "top"},
                 makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.calls[0].args == Args{"--work=work:work", "--dpi-lib=libs/a", "--dpi-lib=/x/b",
                                    "--dpi-lib=C:/y/c", "-e", "top", "-i"});
    CHECK(planVsim({"-c", "-sv_root", "libs/", "-sv_lib", "a", "top"}, makeCtx()).calls[0].args[1] ==
          "--dpi-lib=libs/a");

    REQUIRE(planVsim({"-c", "-sv_root", "libs", "top"}, makeCtx()).warnings.size() == 1);
}

TEST_CASE("vsim reports what it cannot do") {
    REQUIRE_FALSE(planVsim({"-c"}, makeCtx()).ok());          // no design
    REQUIRE_FALSE(planVsim({"-c", "-do"}, makeCtx()).ok());   // missing argument
    REQUIRE_FALSE(planVsim({"-c", "top"}, makeCtx({})).ok()); // no library

    auto pli = planVsim({"-c", "-pli", "x.dll", "top"}, makeCtx());
    REQUIRE(pli.ok());
    REQUIRE(pli.warnings.size() == 1);
    REQUIRE(pli.calls[0].args[2] == "top"); // the PLI argument was not mistaken for the design

    REQUIRE_FALSE(planVsim({"-strict", "-c", "-pli", "x", "top"}, makeCtx()).ok());

    auto arch = planVsim({"-c", "work.top(rtl)"}, makeCtx());
    REQUIRE(arch.ok());
    REQUIRE(arch.warnings.size() == 1); // architecture ignored

    Context noTcl = makeCtx();
    noTcl.compatTcl.clear();
    auto w = planVsim({"-c", "-do", "run 1 ns", "top"}, noTcl);
    REQUIRE(w.ok());
    REQUIRE(w.warnings.size() == 1);
    REQUIRE(w.calls[0].args.size() == 5); // no compat script argument
}

TEST_CASE("vsim SDF options become nvc elaboration options") {
    auto p = planVsim({"-c", "-sdfmax", "/tb/dut=net.sdf", "-sdfmin", "u2=b.sdo", "-sdftyp", "c.sdf", "tb"},
                      makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.warnings.empty());
    const auto& a = p.calls[0].args;
    const auto e = std::find(a.begin(), a.end(), std::string("-e"));
    REQUIRE(e != a.end());
    REQUIRE(a.end() - e >= 5);
    REQUIRE(*(e + 1) == "--sdf=max=/tb/dut=net.sdf");
    REQUIRE(*(e + 2) == "--sdf=min=u2=b.sdo");
    REQUIRE(*(e + 3) == "--sdf=typ=c.sdf");
    REQUIRE(*(e + 4) == "tb");

    // Strict mode accepts them as well
    REQUIRE(planVsim({"-strict", "-c", "-sdfmax", "x.sdf", "tb"}, makeCtx()).ok());
}

TEST_CASE("vsim without -c is a GUI session") {
    SECTION("the command line tool only validates and passes the arguments on") {
        auto p = planVsim({"-do", "run 10 ns", "-L", "unisim", "work.top"}, makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.gui);
        REQUIRE(p.calls.empty());
        REQUIRE(p.files.empty());
        REQUIRE(p.guiArgs == Args{"-do", "run 10 ns", "-L", "unisim", "work.top"});
    }
    SECTION("an invalid command line is still an error before the GUI starts") {
        REQUIRE_FALSE(planVsim({}, makeCtx()).ok());
        REQUIRE_FALSE(planVsim({"nolib.top"}, makeCtx({})).ok());
    }
    SECTION("the GUI gets an interactive shell writing a live stream and its startup scripts") {
        Context c = makeCtx();
        c.guiWaveFile = "/tmp/s/live.lvw";
        auto p = planVsim({"-do", "run 10 ns", "-g", "N=4", "top"}, c);
        REQUIRE(p.ok());
        REQUIRE(p.gui);
        REQUIRE(p.calls.size() == 1);
        REQUIRE(p.calls[0].args == Args{"--work=work:work", "-e", "--generic-default=*.N=4", "top", "-i",
                                        "--format=live", "--wave=/tmp/s/live.lvw"});
        REQUIRE(p.startupScripts == Args{"/x/lvdcompat.tcl"});
        REQUIRE(p.startupDo == "/tmp/t/lvdsim_vsim_cmds.do"); // run with `do` by the GUI
        REQUIRE(p.files.size() == 1);                         // the GUI writes the temporary script
    }
    SECTION("without -do only the compatibility script is sourced") {
        Context c = makeCtx();
        c.guiWaveFile = "live.lvw";
        auto p = planVsim({"top"}, c);
        REQUIRE(p.startupScripts == Args{"/x/lvdcompat.tcl"});
    }
    SECTION("waveform file options are ignored in GUI mode") {
        Context c = makeCtx();
        c.guiWaveFile = "live.lvw";
        auto p = planVsim({"-wlf", "x.wlf", "top"}, c);
        REQUIRE(p.warnings.size() == 1);
        REQUIRE(p.calls[0].args.back() == "--wave=live.lvw");
    }
}

TEST_CASE("the lvdlive option writes the live stream in batch mode") {
    auto p = planVsim({"-c", "-lvdlive", "run.lvw", "-do", "run 1 ns", "top"}, makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.calls[0].args == Args{"--work=work:work", "-e", "top", "--do", "--format=live",
                                    "--wave=run.lvw", "/x/lvdcompat.tcl", "/tmp/t/lvdsim_vsim_do.tcl"});
}

TEST_CASE("the lvdarrays option puts memories into the waveform") {
    auto p = planVsim({"-c", "-lvdlive", "run.lvw", "-lvdarrays", "-do", "run 1 ns", "top"}, makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.calls[0].args == Args{"--work=work:work", "-e", "top", "--do", "--dump-arrays", "--format=live",
                                    "--wave=run.lvw", "/x/lvdcompat.tcl", "/tmp/t/lvdsim_vsim_do.tcl"});
    REQUIRE(p.warnings.empty());

    SECTION("in GUI mode it goes with the live stream") {
        Context c = makeCtx();
        c.guiWaveFile = "live.lvw";
        auto g = planVsim({"-lvdarrays", "top"}, c);
        REQUIRE(g.ok());
        REQUIRE(g.calls[0].args == Args{"--work=work:work", "-e", "top", "-i", "--dump-arrays=65536",
                                        "--format=live", "--wave=live.lvw"});
    }
    SECTION("the limit can be chosen") {
        Context c = makeCtx();
        c.guiWaveFile = "live.lvw";
        auto g = planVsim({"-lvdarrays", "-lvdarraylimit", "1000000", "top"}, c);
        REQUIRE(g.ok());
        REQUIRE(g.calls[0].args[4] == "--dump-arrays=1000000");
        auto b =
            planVsim({"-c", "-lvdlive", "r.lvw", "-lvdarrays", "-lvdarraylimit", "16", "top"}, makeCtx());
        REQUIRE(b.ok());
        REQUIRE(std::count(b.calls[0].args.begin(), b.calls[0].args.end(), "--dump-arrays=16") == 1);
        for (const char* wrong : {"0", "-3", "many", "12345678901"})
            REQUIRE_FALSE(planVsim({"-lvdarrays", "-lvdarraylimit", wrong, "top"}, c).ok());
    }
    SECTION("without a waveform it only warns") {
        auto b = planVsim({"-c", "-lvdarrays", "top"}, makeCtx());
        REQUIRE(b.ok());
        REQUIRE(b.warnings.size() == 1);
        for (const std::string& a : b.calls[0].args)
            REQUIRE(a != "--dump-arrays");
    }
}

TEST_CASE("the lvdlog option chooses what is recorded from the start") {
    auto p = planVsim({"-c", "-lvdwave", "run.fst", "-lvdlog", "none", "-do", "run 1 ns", "top"}, makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.calls[0].args == Args{"--work=work:work", "-e", "top", "--do", "--log=none", "--wave=run.fst",
                                    "/x/lvdcompat.tcl", "/tmp/t/lvdsim_vsim_do.tcl"});
    REQUIRE(p.warnings.empty());

    const auto hasLog = [](const Plan& plan) {
        const Args& a = plan.calls.at(0).args;
        return std::any_of(a.begin(), a.end(), [](const std::string& w) { return w.rfind("--log", 0) == 0; });
    };
    // Recording everything is what nvc does without the option, also one that does not have it.
    CHECK_FALSE(hasLog(planVsim({"-c", "-lvdwave", "run.fst", "-lvdlog", "ALL", "top"}, makeCtx())));
    CHECK_FALSE(hasLog(planVsim({"-c", "-lvdwave", "run.fst", "top"}, makeCtx())));
    Context c = makeCtx();
    c.guiWaveFile = "live.lvw";
    CHECK_FALSE(hasLog(planVsim({"top"}, c)));
    CHECK(hasLog(planVsim({"-lvdlog", "none", "top"}, c)));

    const Plan without = planVsim({"-c", "-lvdlog", "none", "top"}, makeCtx());
    CHECK_FALSE(hasLog(without));
    CHECK(without.warnings.size() == 1);
    CHECK_FALSE(planVsim({"-c", "-lvdlog", "some", "top"}, makeCtx()).ok());
}

// ---------------------------------------------------------------------------------------------
TEST_CASE("vsim coverage options enable collection at the elaboration") {
    const std::string all = "--cover=statement,branch,expression,toggle,fsm-state,functional";
    SECTION("-coverage collects every kind into <top>.ncdb") {
        auto p = planVsim({"-c", "-coverage", "-do", "run -all", "work.Top_TB"}, makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.warnings.empty());
        REQUIRE(p.coverageFile == "top_tb.ncdb");
        REQUIRE(p.calls[0].args == Args{"--work=work:work", "-e", all, "--cover-file=top_tb.ncdb", "Top_TB",
                                        "--do", "/x/lvdcompat.tcl", "/tmp/t/lvdsim_vsim_do.tcl"});
    }
    SECTION("-lvdcover selects kinds by word or letter, -lvdcoverfile names the database") {
        auto p = planVsim(
            {"-c", "-coverage", "-lvdcover", "sbt", "-lvdcoverfile", "out/run1.ncdb", "-gN=1", "top"},
            makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.coverageFile == "out/run1.ncdb");
        REQUIRE(p.calls[0].args == Args{"--work=work:work", "-e", "--cover=statement,branch,toggle",
                                        "--cover-file=out/run1.ncdb", "--generic-default=*.N=1", "top",
                                        "-i"});
        auto w = planVsim({"-c", "-coverage", "-lvdcover=fsm,expression", "top"}, makeCtx());
        REQUIRE(w.calls[0].args[2] == "--cover=expression,fsm-state");
        auto ce = planVsim({"-c", "-coverage", "-lvdcover", "cf", "top"}, makeCtx());
        REQUIRE(ce.calls[0].args[2] == "--cover=expression,fsm-state");
    }
    SECTION("kinds that name nothing warn and collect everything") {
        auto p = planVsim({"-c", "-coverage", "-lvdcover", "zzz", "top"}, makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.warnings.size() == 1);
        REQUIRE(p.calls[0].args[2] == all);
    }
    SECTION("without -coverage nothing is collected and the lvd options only warn") {
        auto p = planVsim({"-c", "-lvdcover", "s", "-lvdcoverfile", "x.ncdb", "top"}, makeCtx());
        REQUIRE(p.ok());
        REQUIRE(p.coverageFile.empty());
        REQUIRE(p.warnings.size() == 1);
        REQUIRE(p.calls[0].args == Args{"--work=work:work", "-e", "top", "-i"});
    }
    SECTION("the GUI plan gets the same options") {
        Context c = makeCtx();
        c.guiWaveFile = "live.lvw";
        auto p = planVsim({"-coverage", "top", "glbl"}, c);
        REQUIRE(p.ok());
        REQUIRE(p.coverageFile == "top.ncdb");
        REQUIRE(p.calls[0].args == Args{"--work=work:work", "-e", all, "--cover-file=top.ncdb", "top", "glbl",
                                        "-i", "--format=live", "--wave=live.lvw"});
        auto cli =
            planVsim({"-coverage", "-lvdcover", "s", "top"}, makeCtx()); // handed on to the GUI unchanged
        REQUIRE(cli.guiArgs == Args{"-coverage", "-lvdcover", "s", "top"});
    }
    SECTION("a missing argument is an error") {
        REQUIRE_FALSE(planVsim({"-c", "-coverage", "top", "-lvdcover"}, makeCtx()).ok());
    }
}

TEST_CASE("vcom and vlog accept +cover with a note") {
    auto p = planVcom({"+cover", "a.vhd"}, makeCtx());
    REQUIRE(p.ok());
    REQUIRE(p.warnings.empty());
    REQUIRE(p.calls[0].args == Args{"--std=08", "--work=work:work", "-a", "a.vhd"}); // nothing reaches nvc
    REQUIRE(p.message.find("elaborated") != std::string::npos);
    REQUIRE(p.message.find("vsim -coverage") != std::string::npos);

    auto letters = planVcom({"+cover=sbceft", "a.vhd"}, makeCtx());
    REQUIRE(letters.ok());
    REQUIRE(letters.warnings.empty());
    REQUIRE(letters.message.find("-lvdcover sbceft") != std::string::npos);

    auto v = planVlog({"+cover=bs", "x.v"}, makeCtx());
    REQUIRE(v.ok());
    REQUIRE(v.warnings.empty());
    REQUIRE(v.calls[0].args == Args{"--work=work:work", "-a", "x.v"});
    REQUIRE(v.message.find("-lvdcover bs") != std::string::npos);

    REQUIRE(planVcom({"a.vhd"}, makeCtx()).message.empty());
    REQUIRE(planVcom({"-strict", "+cover", "a.vhd"}, makeCtx()).ok()); // known, so strict mode takes it
    auto other = planVcom({"+coverage_typo", "a.vhd"}, makeCtx());     // only +cover and +cover=...
    REQUIRE(other.warnings.size() == 1);
}

TEST_CASE("tclAsciiWord") {
    namespace text = lvd::tools::text;
    CHECK(text::tclAsciiWord("a b") == text::tclWord("a b"));
    CHECK(text::tclAsciiWord("D:/pr\xC3\xB6va [1]/$x.do") == R"("D:/pr\u00f6va \[1\]/\$x.do")");
    CHECK(text::tclAsciiWord("\xE2\x82\xAC") == R"("\u20ac")");
}

// ---------------------------------------------------------------------------------------------
TEST_CASE("vsim: plus arguments for the design") {
    const Context c = makeCtx();
    const auto indexOf = [](const Args& a, const std::string& s) {
        return std::find(a.begin(), a.end(), s) - a.begin();
    };
    auto p = planVsim(
        {"-c", "+B=x y", "+acc", "top", "+notimingchecks", "+A", "-do", "run", "+accuracy=3", "+B=2"}, c);
    REQUIRE(p.ok());
    CHECK(p.warnings.empty());
    CHECK(p.plusargs == Args{"+B=x y", "+A", "+accuracy=3", "+B=2"}); // in order, twice is twice
    const Args& a = p.calls.at(0).args;
    CHECK(Args(a.end() - 4, a.end()) == p.plusargs);
    CHECK(indexOf(a, "-e") < indexOf(a, "+B=x y"));
    CHECK(std::find(a.begin(), a.end(), "+acc") == a.end());
    CHECK(std::find(a.begin(), a.end(), "--no-timing-checks") != a.end());
    CHECK(p.designUnits == Args{"top"});

    // known options without effect give one warning together, and do not reach the design
    p = planVsim({"-c", "top", "+delay_mode_path", "+nospecify", "+pulse_e/10", "+X"}, c);
    CHECK(p.warnings.size() == 1);
    CHECK(p.plusargs == Args{"+X"});
    CHECK(indexOf(p.calls.at(0).args, "--no-specify") < indexOf(p.calls.at(0).args, "top"));

    // +nospecify includes +notimingchecks
    p = planVsim({"-c", "top", "+notimingchecks", "+nospecify"}, c);
    const Args& both = p.calls.at(0).args;
    CHECK(std::find(both.begin(), both.end(), "--no-specify") != both.end());
    CHECK(std::find(both.begin(), both.end(), "--no-timing-checks") == both.end());

    p = planVsim({"-c", "top", "-nosva", "-lvdnounique"}, c);
    CHECK(p.warnings.empty());
    CHECK(indexOf(p.calls.at(0).args, "--no-unique-checks") < indexOf(p.calls.at(0).args, "top"));
    CHECK(indexOf(p.calls.at(0).args, "--no-assertions") < indexOf(p.calls.at(0).args, "top"));

    // the value of an option is no plus argument
    p = planVsim({"-c", "-do", "+x.do", "top"}, c);
    CHECK(p.plusargs.empty());

    for (const char* own : {"+acc", "+acc=npr", "+access+r", "+notimingchecks", "+cover=bcst", "+define+X",
                            "top", "-c", "+", ""})
        CHECK_FALSE(isDesignPlusarg(own));
    for (const char* design : {"+FAST", "+accuracy=3", "+N=", "+UVM_TESTNAME=x"})
        CHECK(isDesignPlusarg(design));

    // the GUI gets them, too
    Context g = makeCtx();
    g.guiWaveFile = "w.lvw";
    p = planVsim({"top", "+N=1"}, g);
    REQUIRE(p.ok());
    CHECK(p.plusargs == Args{"+N=1"});
    CHECK(std::find(p.calls.at(0).args.begin(), p.calls.at(0).args.end(), "+N=1") !=
          p.calls.at(0).args.end());
    const Plan tool = planVsim({"top", "+N=a b"}, c); // vsim starts the GUI with the same words
    CHECK(tool.gui);
    CHECK(tool.guiArgs == Args{"top", "+N=a b"});
}

TEST_CASE("vlog keeps its plus options") {
    const auto p = planVlog({"+define+A=1+B", "+incdir+inc", "a.sv"}, makeCtx());
    REQUIRE(p.ok());
    CHECK(p.plusargs.empty());
    const Args& a = p.calls.at(0).args;
    CHECK(std::find(a.begin(), a.end(), "B") != a.end());
}

TEST_CASE("vopt names a design for vsim") {
    Context c = makeCtx({"work", "lib2"});
    auto p = planVopt({"+acc", "-L", "lib2", "-gN=3", "-gS=\"a b\"", "top", "glbl", "-o", "top_opt"}, c);
    REQUIRE(p.ok());
    CHECK(p.calls.empty());
    REQUIRE(p.optimized.size() == 1);
    CHECK(p.optimized[0].first == "top_opt");
    c.optimized.set("top_opt", p.optimized[0].second);
    const Plan direct =
        planVsim({"-c", "-L", "lib2", "-gN=3", "-gS=\"a b\"", "work.top", "work.glbl", "+X"}, c);
    const Plan named = planVsim({"-c", "top_opt", "+X"}, c);
    REQUIRE(direct.ok());
    REQUIRE(named.ok());
    CHECK(named.calls.at(0).args == direct.calls.at(0).args);
    CHECK(planVsim({"-c", "work.TOP_OPT"}, c).designUnits == Args{"work.top", "work.glbl"});

    CHECK(planVopt({"top"}, c).ok()); // without a name there is nothing to record
    CHECK_FALSE(planVopt({"-o", "x"}, c).ok());
    CHECK_FALSE(planVopt({"nolib.top", "-o", "x"}, c).ok());
    CHECK_FALSE(planVopt({"top", "-o"}, c).ok());
}

TEST_CASE("a vopt name belongs to its library") {
    Context c = makeCtx({"work", "other"});
    c.optimized.set("tb", planVopt({"work.tb_top", "-o", "tb"}, c).optimized.at(0).second);
    CHECK(planVsim({"-c", "tb"}, c).designUnits == Args{"work.tb_top"});
    CHECK(planVsim({"-c", "work.tb"}, c).designUnits == Args{"work.tb_top"});
    CHECK(planVsim({"-c", "other.tb"}, c).designUnits == Args{"other.tb"});
    CHECK(planVsim({"-c", "-lib", "other", "tb"}, c).designUnits == Args{"tb"});

    c.optimized.set("tb", planVopt({"-work", "other", "work.tb_top", "-o", "tb"}, c).optimized.at(0).second);
    CHECK(planVsim({"-c", "other.tb"}, c).designUnits == Args{"work.tb_top"});
    CHECK(planVsim({"-c", "work.tb"}, c).designUnits == Args{"work.tb"});
}

TEST_CASE("a script without a design") {
    Context c = makeCtx();
    c.toolExe = "C:/my tools/lvdsim-cli.exe";
    auto p = planVsim({"-c", "-do", "vsim top"}, c);
    REQUIRE(p.ok());
    const Args& a = p.calls.at(0).args;
    CHECK(std::find(a.begin(), a.end(), "-e") == a.end());
    CHECK(std::find(a.begin(), a.end(), "--do") != a.end());
    bool told = false;
    for (const TempFile& f : p.files)
        told = told || f.contents.find("variable toolExe {C:/my tools/lvdsim-cli.exe}") != std::string::npos;
    CHECK(told);
    CHECK_FALSE(planVsim({"-c"}, c).ok());                                    // nothing to do
    CHECK(planVsim({"-c", "-do", "vsim top", "+X"}, c).warnings.size() == 1); // belongs to a design
}

TEST_CASE("transcript file in a script is seen beforehand") {
    const Context c =
        makeCtx({"work"}, {{"a.do", "do b.do\n"}, {"b.do", "transcript file x.log\n"}, {"c.do", "run\n"}});
    CHECK(planVsim({"-c", "-do", "transcript file x.log; run", "top"}, c).transcriptRequests);
    CHECK(planVsim({"-c", "-do", "a.do", "top"}, c).transcriptRequests);
    CHECK(planVsim({"-c", "-do", "run; do a.do", "top"}, c).transcriptRequests);
    CHECK_FALSE(planVsim({"-c", "-do", "c.do", "top"}, c).transcriptRequests);
    CHECK_FALSE(planVsim({"-c", "-do", "transcript on; run", "top"}, c).transcriptRequests);
    // a script that runs itself
    CHECK_FALSE(planVsim({"-c", "-do", "l.do", "top"}, makeCtx({"work"}, {{"l.do", "do l.do\n"}}))
                    .transcriptRequests);
    // each file is read once, also when scripts call each other many times
    Context many = makeCtx({"work"}, {});
    int reads = 0;
    many.readFile = [&reads](const std::string& name) -> std::optional<std::string> {
        ++reads;
        return name == "a.do" ? "do b.do\ndo b.do\ndo a.do\n" : "do a.do\ndo a.do\ndo b.do\n";
    };
    CHECK_FALSE(planVsim({"-c", "-do", "a.do", "top"}, many).transcriptRequests);
    CHECK(reads <= 6);
}

TEST_CASE("several do options run in the order given") {
    const Context c = makeCtx({"work"}, {{"a.do", "run\n"}, {"b c.do", "transcript file x.log\n"}});
    const Args w = {"-c", "-do", "a.do", "-do", "run 1 ns; quit", "top", "-do", "b c.do", "-do", "puts x"};
    const auto contents = [](const Plan& p, const std::string& path) {
        for (const TempFile& f : p.files)
            if (f.path == path)
                return f.contents;
        return std::string("no file ") + path;
    };
    const auto p = planVsim(w, c);
    REQUIRE(p.ok());
    CHECK(contents(p, "/tmp/t/lvdsim_vsim_scripts.do") ==
          "do {a.do}\ndo {/tmp/t/lvdsim_vsim_cmds.do}\ndo {b c.do}\ndo {/tmp/t/lvdsim_vsim_cmds_2.do}\n");
    CHECK(contents(p, "/tmp/t/lvdsim_vsim_cmds.do") == "run 1 ns; quit\n");
    CHECK(contents(p, "/tmp/t/lvdsim_vsim_cmds_2.do") == "puts x\n");
    CHECK(contents(p, "/tmp/t/lvdsim_vsim_do.tcl").find("do {/tmp/t/lvdsim_vsim_scripts.do}\n") !=
          std::string::npos);
    CHECK(p.transcriptRequests); // in one of them

    Context g = c;
    g.guiWaveFile = "w.lvw";
    CHECK(planVsim(Args(w.begin() + 1, w.end()), g).startupDo == "/tmp/t/lvdsim_vsim_scripts.do");
    CHECK(planVsim({"-do", "a.do", "top"}, g).startupDo == "a.do"); // one: as it is

    Context noTcl = c;
    noTcl.compatTcl.clear();
    const Args a = planVsim(w, noTcl).calls.at(0).args;
    CHECK(Args(a.end() - 4, a.end()) ==
          Args{"a.do", "/tmp/t/lvdsim_vsim_cmds.do", "b c.do", "/tmp/t/lvdsim_vsim_cmds_2.do"});
}

TEST_CASE("strict mode: an unknown option is an error of every tool") {
    for (const char* tool : {"vlib", "vmap", "vdir", "vdel", "vcom", "vlog", "vopt", "vsim"}) {
        INFO(tool);
        const Planner plan = plannerFor(tool);
        REQUIRE(plan != nullptr);
        const Plan p = plan({"-strict", "-nosuchoption", "x"}, makeCtx());
        CHECK(p.error.find("'-nosuchoption' is not supported (strict mode)") != std::string::npos);
        CHECK(p.calls.empty());
    }
}

TEST_CASE("vlog says which argument file it cannot read") {
    CHECK(planVlog({"-f", "gone.f", "a.v"}, makeCtx()).error == "cannot read argument file 'gone.f'");
    CHECK(planVlog({"a.v"}, makeCtx({})).error.find("library 'work' not found") == 0);
    CHECK(planVlog({"-sv"}, makeCtx()).error == "no Verilog source files given");
}

TEST_CASE("based literals nvc could not read are left as they are") {
    CHECK(genericValue("-2#1010_0101#") == "-165");
    CHECK(genericValue("16#7FFF_FFFF_FFFF_FFFF#") == "9223372036854775807");
    for (const char* v : {"16#FFFFFFFFFFFFFFFF#", "1#0#", "17#1#", "123#1#", "x#1#", "2#12#", "16#G#",
                          "16#_#", "16##", "#1#", "16#1"}) {
        INFO(v);
        CHECK(genericValue(v) == v);
    }
}

TEST_CASE("vsim: a generic path without a generic") {
    const Context c = makeCtx();
    CHECK(planVsim({"-c", "-g/top=1", "top"}, c).error == "invalid generic name '/top'");
    CHECK(planVsim({"-c", "-g/=1", "top"}, c).error == "invalid generic name '/'");
    CHECK(planVsim({"-c", "-g/other/N=1", "top"}, c).error.find("does not start at a top-level unit") !=
          std::string::npos);
}

TEST_CASE("vopt: names and libraries it refuses") {
    const Context c = makeCtx();
    CHECK(planVopt({"lost.top", "-o", "fast"}, c).error.find("library 'lost' not found") == 0);
    CHECK(planVopt({"work.Top", "-o", "top"}, c).error.find("is the design unit itself") !=
          std::string::npos);
    CHECK(planVopt({"top", "-o", "a.b"}, c).error == "'a.b' cannot be the name of a design");
}

TEST_CASE("a vopt name written by hand without a unit belongs to work") {
    Context c = makeCtx({"work", "lib"});
    c.optimized.set("fast", "-L lib");
    // There is no top level in it: vsim says so instead of taking the name for a unit.
    CHECK(planVsim({"-c", "work.fast"}, c).error.find("no design unit given") == 0);
    CHECK(planVsim({"-c", "lib.fast"}, c).ok()); // a unit of that name in another library
}

TEST_CASE("vsim without a design names every option that waits for the script") {
    const Plan p = planVsim({"-c", "-do", "x.do", "-l", "run.log", "-L", "lib", "+FAST"}, makeCtx());
    REQUIRE(p.ok());
    CHECK(p.logFile == "run.log");
    REQUIRE(p.warnings.size() == 1);
    CHECK(p.warnings[0].find("in the script: -L +FAST") != std::string::npos);
}

TEST_CASE("vsim -work is -lib") {
    const Context c = makeCtx({"work", "cells"});
    const auto p = planVsim({"-c", "-work", "cells", "top"}, c);
    REQUIRE(p.ok());
    CHECK(p.warnings.empty());
    CHECK(p.calls.back().args == planVsim({"-c", "-lib", "cells", "top"}, c).calls.back().args);
    CHECK_FALSE(planVsim({"-c", "-work", "lost", "top"}, c).ok());
    CHECK(planVcom({"-vopt", "-stats=none", "a.vhd"}, c).warnings ==
          Args{"(lvdsim) accepted without effect: -vopt -stats=none"});
}
