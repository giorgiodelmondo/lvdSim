// SPDX-License-Identifier: GPL-3.0-or-later
// The choices of the Start Simulation and Compile dialogs as command words, and back.
#include "run_choices.hpp"
#include "text_util.hpp"

#include <catch2/catch_test_macros.hpp>
#include <map>
#include <random>
#include <sstream>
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
    c.recordAll = true;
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
    CHECK(p.tops == Args{"top(rtl)"});
    REQUIRE(p.generics.size() == 1);
    CHECK(p.generics[0].first == "N");
    CHECK(p.extra == Args{"-voptargs=+acc", "+acc"});
    CHECK(p.plusargs == Args{"+N=1", "+N=2"}); // in the order given, +acc is vsim's own
    CHECK(simChoices({}).tops.empty());
    CHECK(simChoices({"-do"}).extra == Args{"-do"}); // a missing value does not get lost
}

TEST_CASE("nothing a vsim command asks for gets lost in the choices", "[choices]") {
    // the dialog shows the first -do; the others stay behind it, in their order
    CHECK(vsimWords(simChoices({"-do", "a.do", "-do", "b.do", "-do", "c.do", "work.tb"})) ==
          Args{"-do", "a.do", "-do", "b.do", "-do", "c.do", "work.tb"});
    CHECK(simChoices({"-do", "a.do", "-do", "b.do", "tb"}).startup == "a.do");
    // every top keeps its library; nvc cannot start such a design, and vsim says so
    SimChoices c = simChoices({"liba.tb", "libb.cfg", "glbl"});
    CHECK(c.library == "liba");
    CHECK(c.tops == Args{"tb", "libb.cfg", "glbl"});
    CHECK(vsimWords(c) == Args{"liba.tb", "libb.cfg", "liba.glbl"});
    CHECK(vsimWords(simChoices({"-lib", "l", "tb", "x.u"})) == Args{"l.tb", "x.u"});
    CHECK(vsimWords(simChoices({"-work", "l", "tb"})) == Args{"l.tb"});
    CHECK(vsimWords(simChoices({"-work", "k", "-lib", "l", "-work", "m", "tb"})) == Args{"l.tb"});
    CHECK(vsimWords(simChoices({"-lib", "my.lib", "tb"})) == Args{"-lib", "my.lib", "tb"});
    CHECK(vsimWords(simChoices({"tb(rtl)"})) == Args{"work.tb(rtl)"});
    CHECK(vsimWords(simChoices({"-lvdcoverfile", "a.ncdb", "-lvdcover", "sb", "tb"})) ==
          Args{"-lvdcover", "sb", "-lvdcoverfile", "a.ncdb", "work.tb"});
    CHECK(vsimWords(simChoices({"-gA=", "-gA=1", "tb"})) == Args{"-gA=", "-gA=1", "work.tb"});
    // the first one counts
    CHECK(vsimWords(simChoices({"-lvdlog", "none", "-lvdlog", "all", "tb"})) ==
          Args{"-lvdlog", "none", "-lvdlog", "all", "work.tb"});
}

namespace {

/// Everything a plan does, as text. Warnings in any order.
std::string described(Plan p) {
    std::string s = p.ok() ? "" : "error\n";
    if (!p.ok())
        return s; // which of several mistakes is named first may differ
    // nvc prefers a full name to a pattern, so only the order of patterns counts.
    Args generics;
    for (const NvcCall& c : p.calls)
        for (const std::string& a : c.args)
            if (a.rfind("--generic-default=", 0) == 0 ||
                (a.rfind("-g", 0) == 0 && a.substr(0, a.find('=')).find('*') == std::string::npos))
                generics.push_back(a);
            else
                s += "<" + a + ">";
    std::sort(generics.begin(), generics.end());
    for (const std::string& g : generics)
        s += "\n" + g;
    for (const TempFile& f : p.files)
        s += "\nfile " + f.path + ": " + f.contents;
    for (const std::string& x : p.startupScripts)
        s += "\nscript " + x;
    s += "\ndo " + p.startupDo + "\ncoverage " + p.coverageFile + "\nlog " + p.logFile;
    std::sort(p.warnings.begin(), p.warnings.end());
    for (const std::string& w : p.warnings)
        s += "\n" + (w.find("accepted without effect") != std::string::npos ? std::string("no effect") : w);
    return s;
}

} // namespace

TEST_CASE("a vsim command means the same after a round trip through the choices", "[choices]") {
    Context ctx;
    ctx.dirExists = [](const std::string&) { return true; };
    ctx.readFile = [](const std::string& f) {
        return f.find(".do") != std::string::npos ? std::optional<std::string>("run") : std::nullopt;
    };
    ctx.compatTcl = "compat.tcl";

    // The options come from the help of the tool, so a new one is tested as well.
    Args options;
    std::istringstream help(toolHelp("vsim"));
    for (std::string line; std::getline(help, line);) {
        std::istringstream words(line);
        const bool effect = line.rfind("Accepted without effect:", 0) == 0;
        std::string w;
        if (effect || line.rfind("  -", 0) == 0 || line.rfind("  +", 0) == 0)
            while (words >> w && (effect || options.empty() || options.back() != w)) {
                if (w[0] == '-' || w[0] == '+')
                    options.push_back(w);
                if (!effect)
                    break;
            }
    }
    REQUIRE(options.size() > 25);
    for (const char* o : {"-pli", "-novopt", "-strict", "-voptargs=+acc", "+acc=rn", "+unknown", "+TEXT=a b",
                          "-unknown", "+nowarnX"})
        options.push_back(o);
    const Args generics = {"N=1",     "N=2",       "n=3",    "/tb/N=4", "/tb/u/N=5", "u.N=6",    "u.*.N=7",
                           "*.v.N=8", "S=\"a b\"", "S=x\"y", "S=",      "S=\"\"",    "H=16#FF#", "bad"};
    const Args values = {"a",           "b.do",      "",   "sb",     "statement,nonsense",
                         "/tb/u=x.sdf", "x=y=z.sdf", "=x", "my.lib", "run 1; quit"};
    const Args tops = {"tb",           "work.tb", "liba.tb", "libb.cfg", "tb(rtl)",
                       "liba.tb(a.b)", "liba.",   ".tb",     "a.b.c",    "glbl"};

    std::mt19937 random(1);
    const auto pick = [&](const Args& from) { return from[random() % from.size()]; };
    int fine = 0;
    for (int run = 0; run < 8000; ++run) {
        Args w;
        const std::size_t parts = 1 + random() % 6;
        for (std::size_t i = 0; i < parts; ++i) {
            // each option alone first, then in any company
            const std::string o = run < 20 * static_cast<int>(options.size()) && i == 0
                                      ? options[static_cast<std::size_t>(run) % options.size()]
                                      : pick(options);
            const bool isGeneric = o == "-g" || o == "-G" || o == "-g*" || o == "-G*";
            const std::string value = isGeneric ? pick(generics) : pick(values);
            const std::string name = isGeneric ? o.substr(0, 2) : o;
            const bool takesValue = optionGroups("vsim", {name, "x"}).size() == 1;
            if (isGeneric && random() % 2 == 0)
                w.push_back(name + value);
            else if (takesValue && random() % 4 == 0 && !isGeneric)
                w.push_back(name + "=" + value);
            else
                w.push_back(name);
            if (takesValue && w.back() == name)
                w.push_back(value);
            if (random() % 5 == 0)
                w.push_back(pick(tops));
        }
        w.push_back(pick(tops));
        const SimChoices c = simChoices(w);
        const Args back = vsimWords(c);
        INFO(text::tclCommand("vsim", w));
        INFO(text::tclCommand("vsim", back));
        CHECK(simChoices(back) == c);
        for (const char* wave : {"", "live.lvw"}) {
            ctx.guiWaveFile = wave;
            for (const bool batch : {false, true}) {
                Args x = w, y = back;
                if (batch) {
                    x.insert(x.begin(), "-c");
                    y.insert(y.begin(), "-c");
                }
                const std::string was = described(planVsim(x, ctx));
                REQUIRE(described(planVsim(y, ctx)) == was);
                fine += was.rfind("error", 0) == 0 ? 0 : 1;
            }
        }
    }
    CHECK(fine > 2000); // not only commands that are refused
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

TEST_CASE("an empty word is left for vsim to complain about", "[choices]") {
    const SimChoices c = simChoices({"", "work.t"});
    CHECK(c.extra == Args{""});
    CHECK(c.tops == Args{"t"});
}

TEST_CASE("compile choices: a library is needed, and every option has its word", "[choices]") {
    CompileChoices c;
    c.library.clear();
    c.files = {"a.vhd", "b.v"};
    CHECK(compileProblem(c) == "no library");
    c.library = "work";
    CHECK(compileProblem(c).empty());
    c.vhdlStd = "02";
    c.relaxed = c.checkSynthesis = c.psl = c.singleUnit = true;
    const std::vector<ToolCommand> cmds = compileCommands(c);
    REQUIRE(cmds.size() == 2);
    CHECK(cmds[0].tool == "vcom");
    CHECK(cmds[0].words ==
          Args{"-work", "work", "-2002", "-explicit", "-check_synthesis", "-lvdpsl", "a.vhd"});
    CHECK(cmds[1].tool == "vlog");
    CHECK(cmds[1].words == Args{"-work", "work", "-mfcu", "b.v"});
}
