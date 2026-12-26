// SPDX-License-Identifier: GPL-3.0-or-later
// The choices of the Start Simulation and Compile dialogs as command words, and back.
#include "run_choices.hpp"
#include "text_util.hpp"

#include <catch2/catch_test_macros.hpp>
#include <map>
#include <translate.hpp>

using namespace lvd::tools;
using Args = std::vector<std::string>;

namespace {

SimChoices everything() {
    SimChoices c;
    c.library = "core";
    c.tops = {"tb", "glbl"};
    c.generics = {{"NAME", "\"a \"\"b\"\"\""}, {"/tb/u/W", "-3"}, {"T", "10 ns"}};
    c.sdf = {{SdfChoice::Corner::Max, "/tb/dut", "C:/my dir/net.sdf"},
             {SdfChoice::Corner::Min, "", "all.sdf"}};
    c.coverage = true;
    c.coverageKinds = "statement,branch";
    c.coverageFile = "run 1.ncdb";
    c.searchLibraries = {"unisim", "util"};
    c.noTimingChecks = true;
    c.recordMemories = true;
    c.startup = "add wave -r /*; run 1 us";
    c.extra = {"-GDEPTH=4", "-t", "1ps"};
    c.plusargs = {"+FAST", "+TEXT=a b"};
    return c;
}

} // namespace

TEST_CASE("simulation choices become vsim words and come back", "[choices]") {
    const SimChoices c = everything();
    const Args w = vsimWords(c);
    CHECK(w.back() == "core.glbl");
    CHECK(simChoices(w) == c);
    CHECK(simChoices(vsimWords(simChoices(w))) == c);

    CHECK(vsimWords(simChoices({"work.t"})) == Args{"work.t"});
    const SimChoices p = simChoices(
        {"-lib", "mylib", "-g", "N=1", "-gui", "-voptargs=+acc", "+acc", "+N=1", "top(rtl)", "+N=2"});
    CHECK(p.library == "mylib");
    CHECK(p.tops == Args{"top"});
    REQUIRE(p.generics.size() == 1);
    CHECK(p.generics[0].first == "N");
    CHECK(p.extra == Args{"-voptargs=+acc", "+acc"});
    CHECK(p.plusargs == Args{"+N=1", "+N=2"}); // in the order given, +acc is vsim's own
    CHECK(simChoices({}).tops.empty());
    CHECK(simChoices({"-do"}).extra == Args{"-do"}); // a missing value does not get lost
}

TEST_CASE("the vsim planner takes every choice", "[choices]") {
    Context ctx;
    ctx.dirExists = [](const std::string&) { return true; };
    ctx.readFile = [](const std::string&) { return std::nullopt; };
    ctx.compatTcl = "compat.tcl";
    Args w = vsimWords(everything());
    w.insert(w.begin(), "-c");
    const Plan p = planVsim(w, ctx);
    REQUIRE(p.ok());
    const Args& a = p.calls.at(0).args;
    const auto has = [&](const std::string& s) { return std::find(a.begin(), a.end(), s) != a.end(); };
    CHECK(has("--generic-default=*.NAME=a \"b\""));
    CHECK(has("-gu.W=-3"));
    CHECK(has("--generic-default=*.T=10 ns"));
    CHECK(has("--sdf=max=/tb/dut=C:/my dir/net.sdf"));
    CHECK(has("--no-timing-checks"));
    CHECK(p.coverageFile == "run 1.ncdb");
    CHECK(p.plusargs == Args{"+FAST", "+TEXT=a b"});
    CHECK(has("+TEXT=a b"));
}

TEST_CASE("compile choices become vcom and vlog commands", "[choices]") {
    CompileChoices c;
    CHECK_FALSE(compileProblem(c).empty());
    c.library = "lib";
    c.files = {"a.vhd", "b b.vhd", "c.v", "d.sv", "e.vhd"};
    c.vhdlStd = "93";
    c.relaxed = true;
    c.defines = {"SIM", "W=8"};
    c.incdirs = {"inc dir"};
    c.searchLibraries = {"util"};
    c.extraVlog = {"-l", "x.log"};
    CHECK(compileProblem(c).empty());
    const auto cmds = compileCommands(c);
    REQUIRE(cmds.size() == 4);
    CHECK(cmds[0].tool == "vcom");
    CHECK(cmds[0].words == Args{"-work", "lib", "-L", "util", "-93", "-explicit", "a.vhd", "b b.vhd"});
    CHECK(cmds[1].tool == "vlog");
    CHECK(cmds[1].words == Args{"-work", "lib", "-L", "util", "+define+SIM", "+define+W=8", "+incdir+inc dir",
                                "-l", "x.log", "c.v"});
    CHECK(cmds[2].words[4] == "-sv");
    CHECK(cmds[3].files == Args{"e.vhd"});
    c.allSystemVerilog = true;
    CHECK(compileCommands(c).size() == 3); // c.v and d.sv together

    c.defines = {"A=1+2"};
    CHECK(compileProblem(c).find("'+'") != std::string::npos);
    c.defines.clear();
    c.incdirs = {"c++"};
    CHECK(compileProblem(c).find("'+'") != std::string::npos);
    CHECK(onlyFiles(c, {"c.v", "zz.v"}).files == Args{"c.v"});
}

TEST_CASE("files are sorted by what they use", "[choices]") {
    const std::map<std::string, std::string> texts = {
        {"tb.vhd",
         "use work.p.all; entity tb is end; architecture a of tb is begin u : entity work.dut; end;"},
        {"dut.vhd", "use work.p.all; entity dut is end;"},
        {"p.vhd", "package p is end;"}};
    const auto read = [&](const std::string& f) -> std::optional<std::string> {
        const auto it = texts.find(f);
        return it == texts.end() ? std::nullopt : std::optional(it->second);
    };
    CHECK(sortedForCompile({"tb.vhd", "dut.vhd", "p.vhd"}, read) == Args{"p.vhd", "dut.vhd", "tb.vhd"});
    CHECK(sortedForCompile({"gone.vhd", "p.vhd"}, read) == Args{"gone.vhd", "p.vhd"});
}

TEST_CASE("commands are written with Tcl quoting", "[choices]") {
    CHECK(text::tclCommand("vsim", {"-L", "a", "-gS=\"x y\"", "", "$v", "{", "C:\\a b\\"}) ==
          "vsim -L a {-gS=\"x y\"} {} {$v} \\{ C:\\\\a\\ b\\\\");
}

TEST_CASE("many files are compiled with several commands") {
    CompileChoices c;
    for (int i = 0; i < 1000; ++i)
        c.files.push_back("some/folder/with/a/long/name/file_" + std::to_string(i) + ".vhd");
    const auto cmds = compileCommands(c);
    REQUIRE(cmds.size() > 1);
    std::vector<std::string> all;
    for (const auto& cmd : cmds) {
        REQUIRE(cmd.words.front() == "-work");
        std::size_t length = 0;
        for (const auto& w : cmd.words)
            length += w.size() + 3;
        REQUIRE(length < 30000);
        all.insert(all.end(), cmd.files.begin(), cmd.files.end());
    }
    REQUIRE(all == c.files);
}
