// SPDX-License-Identifier: GPL-3.0-or-later
// End to end: the real lvdsim-cli drives a real nvc through vlib, vcom and vsim -c.
#include "integration_sandbox.hpp"

#include <coverage.hpp>
#include <sstream>

namespace {

const char* kCounter = R"(
entity t is end;
architecture a of t is
  signal clk : bit := '0';
  signal cnt : integer := 0;
begin
  clk <= not clk after 5 ns;
  process (clk) begin if clk = '1' then cnt <= cnt + 1; end if; end process;
end;
)";

const char* kFinite = R"(
library std;
use std.env.all;
entity u is end;
architecture a of u is
  signal v : integer := 0;
begin
  process begin
    v <= 1; wait for 20 ns;
    v <= 2; wait for 30 ns;
    finish;
  end process;
end;
)";

} // namespace

TEST_CASE("vlib, vcom and vsim -c run a design") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);

    auto lib = sb.run("vlib", {"work"});
    REQUIRE(lib.exitCode == 0);
    REQUIRE(lib.output.find("Creating library 'work'") != std::string::npos);
    REQUIRE(fs::is_directory(sb.dir / "work"));

    auto com = sb.run("vcom", {"-2008", "t.vhd"});
    INFO(com.output);
    REQUIRE(com.exitCode == 0);
    REQUIRE(com.output.find("not an NVC library") == std::string::npos); // vlib made a proper library

    auto sim = sb.run("vsim", {"-c", "-do", "run 100 ns; puts \"cnt=[examine /cnt]\"; quit -f", "work.t"});
    INFO(sim.output);
    REQUIRE(sim.exitCode == 0);
    REQUIRE(sim.output.find("cnt=10") != std::string::npos);
}

TEST_CASE("a script with accented letters in its name") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"t.vhd"}).exitCode == 0);
    std::ofstream(sb.dir / fs::path(u8"avvio \u00e8.do"), std::ios::binary)
        << "puts \"script ran \xC3\xA8\"\ndo {altro \xC3\xA8.tcl}\nquit -f\n";
    std::ofstream(sb.dir / fs::path(u8"altro \u00e8.tcl"), std::ios::binary) << "puts \"second ran\"\n";
    auto r = sb.run("vsim", {"-c", "-do", "do {avvio \xC3\xA8.do}", "t"}, {{"LC_ALL", "C.UTF-8"}});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(r.output.find("script ran") != std::string::npos);
    CHECK(r.output.find("second ran") != std::string::npos);
#ifndef _WIN32 // on Windows the console code page decides
    CHECK(r.output.find("script ran \xC3\xA8\n") != std::string::npos);
#endif
    r = sb.run("vsim", {"-c", "-do", "avvio \xC3\xA8.do", "t"}, {{"LC_ALL", "C.UTF-8"}});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(r.output.find("second ran") != std::string::npos);
    // a script that is not UTF-8 still runs, and one with a byte order mark
    sb.write("latin.do", "puts \"caf\xE9 ok\" ;# \xE8\r\nquit -f\r\n");
    sb.write("bom.do", "\xEF\xBB\xBFputs \"bom ok\"\nquit -f\n");
    r = sb.run("vsim", {"-c", "-do", "latin.do", "t"});
    CHECK(r.output.find(" ok") != std::string::npos);
    r = sb.run("vsim", {"-c", "-do", "bom.do", "t"});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(r.output.find("bom ok") != std::string::npos);
}

TEST_CASE("familiar simulator commands in a script") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"t.vhd"}).exitCode == 0);

    SECTION("force, noforce and run with and without a space in the time") {
        auto r = sb.run(
            "vsim", {"-c", "-do",
                     "force -freeze /cnt 99; run 20ns; puts \"a=[examine /cnt]\"; noforce /cnt; run 20 ns; "
                     "puts \"b=[examine /cnt]\"; quit -f",
                     "t"});
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        REQUIRE(r.output.find("a=99") != std::string::npos);
        REQUIRE(r.output.find("b=102") !=
                std::string::npos); // released signals resume counting from the forced value
    }
    SECTION("based numbers in force") {
        auto r = sb.run("vsim",
                        {"-c", "-do", "force /cnt 16#2A; run 1 ns; puts \"v=[examine /cnt]\"; quit -f", "t"});
        INFO(r.output);
        REQUIRE(r.output.find("v=42") != std::string::npos);
    }
    SECTION("commands that only matter in a GUI are accepted") {
        auto r = sb.run(
            "vsim",
            {"-c", "-do",
             "add wave -r /*; log -r /*; radix hex; onerror {quit -f}; run 10 ns; puts alive; quit -f", "t"});
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        REQUIRE(r.output.find("alive") != std::string::npos);
    }
    SECTION("quit -code is the exit status") {
        auto r = sb.run("vsim", {"-c", "-do", "run 5 ns; quit -code 3", "t"});
        REQUIRE(r.exitCode == 3);
    }
    SECTION("a script file and the do command") {
        sb.write("inner.do", "puts inner_ran\n");
        sb.write("outer.do", "do inner.do\nrun 10 ns\nputs outer_done\nquit -f\n");
        auto r = sb.run("vsim", {"-c", "-do", "outer.do", "t"});
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        REQUIRE(r.output.find("inner_ran") != std::string::npos);
        REQUIRE(r.output.find("outer_done") != std::string::npos);
    }
    SECTION("unsupported commands fail with a clear message") {
        auto r = sb.run("vsim", {"-c", "-do", "vcd file x.vcd; quit -f", "t"});
        REQUIRE(r.exitCode != 0);
        REQUIRE(r.output.find("vcd is not supported") != std::string::npos);
    }
    SECTION("a bad time is an error") {
        auto r = sb.run("vsim", {"-c", "-do", "run soon; puts after; quit -f", "t"});
        REQUIRE(r.output.find("invalid time") != std::string::npos);
    }
}

TEST_CASE("examine: radix of vectors, VHDL names in any case, results printed by do scripts") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("v.vhd", R"(
library ieee;
use ieee.std_logic_1164.all;
entity v is end;
architecture a of v is
  signal Reg_Data : std_logic_vector(7 downto 0) := x"AD";
  signal meta : std_logic_vector(7 downto 0) := "UUUU01XZ";
  signal n : integer := 9;
begin
end;
)");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"-2008", "v.vhd"}).exitCode == 0);

    SECTION("radix and case") {
        auto r = sb.run("vsim", {"-c", "-do",
                                 "run 1 ns; "
                                 "puts \"bin=[examine /REG_DATA]\"; "
                                 "puts \"hex=[examine -radix hex /reg_data]\"; "
                                 "puts \"hex2=[exa -hexadecimal /Reg_Data]\"; "
                                 "puts \"uns=[examine -radix unsigned /reg_data]\"; "
                                 "puts \"dec=[examine -radix decimal /reg_data]\"; "
                                 "puts \"oct=[examine -radix octal /reg_data]\"; "
                                 "puts \"meta=[examine -hex /meta]\"; "
                                 "puts \"int=[examine -radix hex /N]\"; "
                                 "puts \"two=[examine -hex /reg_data /meta]\"; "
                                 "puts \"missing=[catch {examine /nothing} m] $m\"; quit -f",
                                 "v"});
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        CHECK(r.output.find("bin=\"10101101\"") != std::string::npos);
        CHECK(r.output.find("hex=AD") != std::string::npos);
        CHECK(r.output.find("hex2=AD") != std::string::npos);
        CHECK(r.output.find("uns=173") != std::string::npos);
        CHECK(r.output.find("dec=-83") != std::string::npos);
        CHECK(r.output.find("oct=255") != std::string::npos);
        CHECK(r.output.find("meta=UX") != std::string::npos); // all U in the upper digit, mixed in the lower
        CHECK(r.output.find("int=0x9") != std::string::npos);
        CHECK(r.output.find("two=AD UX") != std::string::npos);
        CHECK(r.output.find("missing=1 cannot find name '/nothing'") != std::string::npos);
    }
    SECTION("a do script prints each command's result, quietly does not") {
        sb.write("show.do", "run 1 ns\n"
                            "examine -hex /reg_data\n"
                            "set a first; set b second\n"
                            "quietly set c hidden\n"
                            "# a comment; set d not_run\n"
                            "examine \\\n  /n\n"
                            "if {1} { return }\n"
                            "puts not_reached\n");
        auto r = sb.run("vsim", {"-c", "-do", "do show.do; quit -f", "v"});
        std::erase(r.output, '\r'); // Tcl writes CRLF on Windows; the checks below span lines
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        // one result per command, also after ;
        CHECK(r.output.find("AD\nfirst\nsecond\n") != std::string::npos);
        CHECK(r.output.find("hidden") == std::string::npos);
        CHECK(r.output.find("not_run") == std::string::npos);
        CHECK(r.output.find("\n9\n") != std::string::npos);
        CHECK(r.output.find("not_reached") == std::string::npos);
    }
    SECTION("an error in a do script names the file and the line") {
        sb.write("bad.do", "run 1 ns\n\nexamine /nothing\nputs after\n");
        auto r = sb.run("vsim", {"-c", "-do", "bad.do", "v"});
        INFO(r.output);
        CHECK(r.exitCode != 0);
        CHECK(r.output.find("bad.do\" line 3") != std::string::npos);
        CHECK(r.output.find("after") == std::string::npos);
    }
}

// Signals of the types users force and examine.
const char* kTypes = R"(
library ieee;
use ieee.std_logic_1164.all;
use ieee.numeric_std.all;
entity ty is end;
architecture a of ty is
  type state_t is (idle, busy);
  type mem_t is array (0 to 3) of std_logic_vector(7 downto 0);
  signal clk : std_logic := '0';
  signal b : bit := '0';
  signal en : boolean := false;
  signal slv : std_logic_vector(7 downto 0) := x"AD";
  signal u : unsigned(7 downto 0) := x"3C";
  signal s : signed(7 downto 0) := x"F0";
  signal i : integer := 0;
  signal r : real := 1.5;
  signal d : time := 1 ns;
  signal st : state_t := idle;
  signal mem : mem_t := (others => x"11");
begin
end;
)";

// Runs each command and prints "<command> => <result>", "<command> => error: <message>" for a failure.
std::string traced(const std::vector<std::string>& commands) {
    std::string script =
        "proc traced {c} { if {[catch {uplevel #0 $c} r]} { set r \"error: $r\" }; puts \"$c => $r\" }\n";
    for (const std::string& c : commands)
        script += "traced {" + c + "}\n";
    return script + "quit -f\n";
}

std::string withoutCr(std::string s) {
    std::erase(s, '\r');
    return s;
}

TEST_CASE("force and deposit take values as scripts write them") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("ty.vhd", kTypes);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"-2008", "ty.vhd"}).exitCode == 0);

    // signal, value, what examine shows then; an empty expectation is an error that leaves the signal alone
    struct Case {
        const char *signal, *value, *shown;
    };
    const std::vector<Case> cases = {
        {"/clk", "1", "'1'"},
        {"/clk", "0", "'0'"},
        {"/clk", "x", "'X'"},
        {"/clk", "Z", "'Z'"},
        {"/clk", "u", "'U'"},
        {"/clk", "-", "'-'"},
        {"/clk", "'1'", "'1'"},
        {"/clk", "2#0", "'0'"},
        {"/CLK", "1", "'1'"},
        {"/clk", "5", ""},
        {"/b", "1", "'1'"},
        {"/b", "z", ""},
        {"/en", "1", "TRUE"},
        {"/en", "false", "FALSE"},
        {"/slv", "16#55", "\"01010101\""},
        {"/slv", "0x5a", "\"01011010\""},
        {"/slv", "2#1010", "\"00001010\""},
        {"/slv", "8#17", "\"00001111\""},
        {"/slv", "10#5", "\"00000101\""},
        {"/slv", "01100110", "\"01100110\""},
        {"/slv", "101", "\"00000101\""},
        {"/slv", "zzzz0011", "\"ZZZZ0011\""},
        {"/slv", "z", "\"ZZZZZZZZ\""},
        {"/slv", "x\"C3\"", "\"11000011\""},
        {"/slv", "16#0AA", "\"10101010\""},
        {"/slv", "16#1AA", ""},
        {"/slv", "10#256", ""},
        {"/slv", "101010101", ""},
        {"/slv", "7", ""},
        {"/slv", "16#GG", ""},
        {"/u", "16#F0", "\"11110000\""},
        {"/s", "10#-2", "\"11111110\""},
        {"/s", "10#-129", ""},
        {"/i", "16#2A", "42"},
        {"/i", "-7", "-7"},
        {"/r", "2.5", "2.5"},
        {"/d", "{5 ns}", "5000000 FS"},
        {"/st", "busy", "BUSY"},
        {"/mem(2)", "16#22", "\"00100010\""},
    };
    std::string script =
        "proc show {s v} { set e [catch {force $s $v}]; puts \"$s $v => $e [examine $s]\" }\n";
    for (const Case& c : cases)
        script += "show " + std::string(c.signal) + " {" + (c.value[0] == '{' ? "5 ns" : c.value) + "}\n";
    sb.write("f.do", script + "quit -f\n");
    const std::string out = withoutCr(sb.run("vsim", {"-c", "-do", "f.do", "ty"}).output);
    INFO(out);
    for (const Case& c : cases) {
        const std::string head =
            std::string(c.signal) + " " + (c.value[0] == '{' ? "5 ns" : c.value) + " => ";
        const std::string want = *c.shown != '\0' ? head + "0 " + c.shown + "\n" : head + "1 ";
        INFO(want);
        CHECK(out.find(want) != std::string::npos);
    }

    SECTION("deposit, the list of forces with a real, noforce") {
        sb.write("d.do", traced({"force -deposit /slv 16#77", "run 1 ns", "examine -hex /slv", "noforce /slv",
                                 "deposit /slv 0x78", "run 1 ns", "examine -radix hex /slv", "force /r 2.5",
                                 "force /i 3", "force", "noforce /R", "noforce *", "force"}));
        const std::string o = withoutCr(sb.run("vsim", {"-c", "-do", "d.do", "ty"}).output);
        INFO(o);
        CHECK(o.find("examine -hex /slv => 77\n") != std::string::npos);
        CHECK(o.find("noforce /slv => error:") != std::string::npos); // a deposit is not a force
        CHECK(o.find("examine -radix hex /slv => 78\n") != std::string::npos);
        // The kernel prints the list; into a pipe it may come later than the output of the script.
        CHECK(o.find("\nforce /i 3\n") != std::string::npos);
        CHECK(o.find("\nforce /r 2.5\n") != std::string::npos);
        CHECK(o.find("noforce /R => \n") != std::string::npos);
    }
    SECTION("every way to write a list of values and times") {
        sb.write("l.do", traced({"run 3 ns", "force -json /clk 0 0, 1 5ns", "force -json /clk 0 0,1 5ns",
                                 "force -json /clk {0 0, 1 5ns}", "force -json /clk 0 0 , 1 5 ns",
                                 "force -json /clk 0, 1 {5 ns}", "force -json /clk '0' 0 1 {0.005 us}",
                                 "force -json /slv 16#5 0, z 5ns, 8'h22 1 us -r 2 us -c 5 us",
                                 "force -json /d {5 ns} 0, {7 ns} 10ns", "force -json /en 0 0, 1 1ps",
                                 "force -json /i -7 0, 16#A 5 ns", "force -json /mem(1) 16#A 1 ns"}));
        const std::string o = withoutCr(sb.run("vsim", {"-c", "-do", "l.do", "ty"}).output);
        INFO(o);
        const std::string clk =
            "\"name\":\"/clk\",\"width\":1,\"pending\":[{\"time\":8000000,\"value\":\"'1'\"}]}\n";
        size_t found = 0;
        for (size_t at = o.find(clk); at != std::string::npos; at = o.find(clk, at + 1))
            ++found;
        CHECK(found == 6);
        CHECK(o.find("[{\"time\":8000000,\"value\":\"\\\"ZZZZZZZZ\\\"\"},{\"time\":1003000000,"
                     "\"value\":\"\\\"00100010\\\"\"},{\"time\":2003000000,\"value\":\"\\\"00000101\\\"\"}],"
                     "\"repeat\":2000000000,\"cancel\":5003000000}\n") != std::string::npos);
        CHECK(o.find("[{\"time\":13000000,\"value\":\"7000000 FS\"}]") != std::string::npos);
        CHECK(o.find("[{\"time\":3001000,\"value\":\"TRUE\"}]") != std::string::npos);
        CHECK(o.find("\"name\":\"/i\",\"width\":1,\"pending\":[{\"time\":8000000,\"value\":\"10\"}]") !=
              std::string::npos);
        CHECK(o.find("\"name\":\"/mem(1)\",\"width\":8,\"pending\":[{\"time\":4000000,") !=
              std::string::npos);
    }
    SECTION("mistakes in a list force nothing and say what is wrong") {
        const std::vector<std::pair<std::string, std::string>> mistakes = {
            {"force /clk 1 5", "invalid time \"5\""},
            {"force /clk 0 0, 1", "the value '1' has no time"},
            {"force /clk 0 0,, 1 5ns", "a value is missing"},
            {"force /clk 0 5ns, 1 5ns", "ascending order"},
            {"force /clk 0 0, 1 5ns -repeat 5ns", "the repeat time must be longer"},
            {"force /clk 1 5ns -cancel 5ns", "the cancel time must be after"},
            {"force /clk 1 -repeat", "-repeat needs a time"},
            {"force /clk 1 99999 sec", "too large"},
            {"force /clk 0 0, 2 5ns", "value ''2'' is not valid"},
            {"force /slv 0 0, 16#1FF 5ns", "does not fit into 8 bits"},
            {"force /nope 0 0, 1 5ns", "cannot find name '/nope'"},
            {"force -deposit /clk 1 0, 0 5ns", "takes one value"},
            {"force -deposit /clk 1 -cancel 5ns", "takes one value"},
        };
        std::vector<std::string> commands;
        for (const auto& m : mistakes)
            commands.push_back(m.first);
        commands.push_back("force -json");
        sb.write("m.do", traced(commands));
        const std::string o = withoutCr(sb.run("vsim", {"-c", "-do", "m.do", "ty"}).output);
        INFO(o);
        for (const auto& [command, message] : mistakes) {
            INFO(command);
            const size_t at = o.find(command + " => error:");
            REQUIRE(at != std::string::npos);
            CHECK(o.substr(at, o.find('\n', at) - at).find(message) != std::string::npos);
        }
        CHECK(o.find("force -json => {\"v\":1,\"forces\":[]}\n") != std::string::npos);
    }
    SECTION("examine of unsigned, signed and real, default radix") {
        sb.write("e.do",
                 traced({"examine /u /s", "examine -radix hex /u", "examine -radix unsigned /s",
                         "examine -radix decimal /s", "examine /r", "radix hex", "radix", "examine /u",
                         "examine -radix binary /u", "radix symbolic", "examine /slv"}));
        const std::string o = withoutCr(sb.run("vsim", {"-c", "-do", "e.do", "ty"}).output);
        INFO(o);
        CHECK(o.find("examine /u /s => {\"00111100\"} {\"11110000\"}\n") != std::string::npos);
        CHECK(o.find("examine -radix hex /u => 3C\n") != std::string::npos);
        CHECK(o.find("examine -radix unsigned /s => 240\n") != std::string::npos);
        CHECK(o.find("examine -radix decimal /s => -16\n") != std::string::npos);
        CHECK(o.find("examine /r => 1.5\n") != std::string::npos);
        CHECK(o.find("radix => hex\nexamine /u => 3C\n") != std::string::npos);
        CHECK(o.find("examine -radix binary /u => \"00111100\"\n") != std::string::npos);
        CHECK(o.find("examine /slv => \"10101101\"\n") != std::string::npos);
    }
}

TEST_CASE("force and examine of Verilog signals") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("m.v",
             "module m; reg clk = 0; reg [7:0] v = 8'h5A; wire [7:0] w = v; integer k = 7; real x = 1.5;\n"
             "initial #100 clk = 0; endmodule\n");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    auto com = sb.run("vlog", {"m.v"});
    INFO(com.output);
    if (com.exitCode != 0)
        SKIP("this nvc build cannot analyse the sample Verilog: " + com.output);
    sb.write("v.do", traced({"run 1 ns", "examine -radix hex /v", "force /clk 1", "examine /clk",
                             "force /v 16#5", "examine /v", "force /v 0xZ1", "examine /v", "force /v 16#1FF",
                             "force /k 10", "examine -radix decimal /k", "force /w 16#F", "examine /w",
                             "noforce /w", "examine -radix hex /w", "force /x 10", "examine -radix hex /x",
                             "force /x 2.5", "examine /x"}));
    const std::string o = withoutCr(sb.run("vsim", {"-c", "-do", "v.do", "m"}).output);
    INFO(o);
    CHECK(o.find("examine -radix hex /v => 5A\n") != std::string::npos);
    CHECK(o.find("examine /clk => 1\n") != std::string::npos);
    CHECK(o.find("examine /v => 00000101\n") != std::string::npos);
    CHECK(o.find("examine /v => zzzz0001\n") != std::string::npos);
    CHECK(o.find("force /v 16#1FF => error:") != std::string::npos);
    CHECK(o.find("examine -radix decimal /k => 10\n") != std::string::npos);
    CHECK(o.find("examine /w => 00001111\n") != std::string::npos);
    CHECK(o.find("examine -radix hex /w => 5A\n") != std::string::npos); // the driven value again
    CHECK(o.find("examine -radix hex /x => 10\n") != std::string::npos); // a real, not two bits
    CHECK(o.find("examine /x => 2.5\n") != std::string::npos);
}

// A design without a clock of its own: only force moves clk. rises and last tell what a process saw.
const char* kIdle = R"(
library ieee;
use ieee.std_logic_1164.all;
entity idle is end;
architecture a of idle is
  signal clk : std_logic := '0';
  signal rises : integer := 0;
  signal last : time := 0 ns;
begin
  process (clk) begin
    if rising_edge(clk) then rises <= rises + 1; last <= now; end if;
  end process;
end;
)";

TEST_CASE("a forced clock and forces between runs reach a VHDL design on time") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("idle.vhd", kIdle);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"idle.vhd"}).exitCode == 0);
    auto sim = [&](const std::vector<std::string>& commands) {
        sb.write("c.do", traced(commands));
        return withoutCr(sb.run("vsim", {"-c", "-do", "c.do", "idle"}).output);
    };

    SECTION("repeat and cancel") {
        const std::string o = sim({"run 3 ns", "force /CLK 0 0, 1 5 ns -repeat 10 ns", "run 5 ns",
                                   "examine /rises /last", "run 92 ns", "examine /rises /last", "set now",
                                   "force /clk 0 0, 1 1ns -repeat 2ns -cancel 4500ps", "run 50 ns",
                                   "examine /rises /last", "force", "run -all", "examine /rises"});
        INFO(o);
        CHECK(o.find("examine /rises /last => 1 {8000000 FS}\n") != std::string::npos);
        CHECK(o.find("examine /rises /last => 10 {98000000 FS}\nset now => 100000000\n") !=
              std::string::npos);
        // a list that is cancelled is over: edges at 101 and 103 ns, nothing forced afterwards
        CHECK(o.find("examine /rises /last => 12 {103000000 FS}\nforce => \nrun -all => \nexamine /rises => "
                     "12\n") != std::string::npos);
    }
    SECTION("a force between two runs acts at the time the run reached") {
        const std::string o = sim({"run 12 ns", "force /clk 1", "set now", "run 8 ns", "examine /rises /last",
                                   "noforce /clk", "run 5 ns", "force -deposit /clk 1", "run 5 ns",
                                   "examine /rises /last", "set now", "run @ 40 ns", "set now"});
        INFO(o);
        CHECK(o.find("set now => 12000000\nrun 8 ns => \nexamine /rises /last => 1 {12000000 FS}\n") !=
              std::string::npos);
        CHECK(o.find("examine /rises /last => 2 {25000000 FS}\nset now => 30000000\n") != std::string::npos);
        CHECK(o.find("run @ 40 ns => \nset now => 40000000\n") != std::string::npos);
    }
    SECTION("restart plays a list again, restart -noforce drops it") {
        const std::string o =
            sim({"run 7 ns", "force /clk 0 0, 1 5ns -repeat 10ns", "run 50 ns", "examine /rises /last",
                 "restart -f", "set now", "examine /rises", "run 27 ns", "examine /rises /last",
                 "restart -f -noforce", "force", "run 100 ns", "examine /rises"});
        INFO(o);
        CHECK(o.find("examine /rises /last => 5 {52000000 FS}\nrestart -f => \nset now => 0\nexamine /rises "
                     "=> 0\n") != std::string::npos);
        CHECK(o.find("run 27 ns => \nexamine /rises /last => 3 {25000000 FS}\n") != std::string::npos);
        CHECK(o.find("restart -f -noforce => \nforce => \nrun 100 ns => \nexamine /rises => 0\n") !=
              std::string::npos);
    }
    SECTION("noforce ends a list, noforce * all of them") {
        const std::string o = sim({"force /clk 0 0, 1 5ns -repeat 10ns", "run 20 ns", "noforce /CLK",
                                   "run 100 ns", "examine /rises", "force /clk 1 5ns", "noforce *",
                                   "run 10 ns", "examine /rises", "force -json"});
        INFO(o);
        CHECK(o.find("run 100 ns => \nexamine /rises => 2\n") != std::string::npos);
        CHECK(o.find("run 10 ns => \nexamine /rises => 2\nforce -json => {\"v\":1,\"forces\":[]}\n") !=
              std::string::npos);
    }
}

TEST_CASE("a forced clock reaches a Verilog design on time") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("c.v", "`timescale 1ns/1ps\n"
                    "module c; reg clk; wire net; integer rises = 0; integer netrises = 0;\n"
                    "always @(posedge clk) begin rises = rises + 1; $display(\"rise at %0t\", $time); end\n"
                    "always @(posedge net) netrises = netrises + 1;\nendmodule\n");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    auto com = sb.run("vlog", {"c.v"});
    INFO(com.output);
    REQUIRE(com.exitCode == 0);
    sb.write("c.do", traced({"run 2 ns", "force /clk 0 0, 1 5ns -repeat 10ns -cancel 23ns", "run 100 ns",
                             "examine -radix decimal /rises", "force /net 0 0, 1 1ns -repeat 2ns",
                             "run 10 ns", "examine -radix decimal /netrises"}));
    const std::string o = withoutCr(sb.run("vsim", {"-c", "-do", "c.do", "c"}).output);
    INFO(o);
    CHECK(o.find("rise at 7") != std::string::npos);
    CHECK(o.find("rise at 17") != std::string::npos);
    CHECK(o.find("rise at 27") == std::string::npos); // cancelled at 25 ns
    CHECK(o.find("examine -radix decimal /rises => 2\n") != std::string::npos);
    CHECK(o.find("examine -radix decimal /netrises => 5\n") != std::string::npos);
}

TEST_CASE("now is the time the run reached, in femtoseconds") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter); // an event every 5 ns
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"t.vhd"}).exitCode == 0);
    sb.write("n.do", traced({"set now",
                             "run 12 ns",
                             "set now",
                             "run @ 21 ns",
                             "set now",
                             "run @21ns",
                             "set now",
                             "run @ 1 ns",
                             "breakpoint add 23 ns",
                             "run 100 ns",
                             "set now",
                             "step -time",
                             "set now",
                             "run -json @ 26 ns",
                             "set now",
                             "proc p {} { global now; return $now }",
                             "p",
                             "restart -f",
                             "set now",
                             "run 3 ns",
                             "set now"}));
    const std::string o = withoutCr(sb.run("vsim", {"-c", "-do", "n.do", "t"}).output);
    INFO(o);
    CHECK(o.find("set now => 0\nrun 12 ns => \nset now => 12000000\n") != std::string::npos);
    CHECK(o.find("run @ 21 ns => \nset now => 21000000\nrun @21ns => \nset now => 21000000\n") !=
          std::string::npos);
    CHECK(o.find("run @ 1 ns => error:") != std::string::npos);
    CHECK(o.find("run 100 ns => breakpoint 1 at 23000000 fs\nset now => 23000000\n") != std::string::npos);
    CHECK(o.find("step -time => \nset now => 25000000\n") != std::string::npos);
    CHECK(o.find("\"now\":25000000") != std::string::npos); // the JSON reply is the kernel's own
    CHECK(o.find("set now => 26000000\n") != std::string::npos);
    CHECK(o.find("p => 26000000\n") != std::string::npos);
    CHECK(o.find("restart -f => \nset now => 0\nrun 3 ns => \nset now => 3000000\n") != std::string::npos);
}

TEST_CASE("quit -sim unloads the design and the script goes on") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"t.vhd"}).exitCode == 0);
    auto sim = [&](const std::string& script) {
        ProcessResult r = sb.run("vsim", {"-c", "-do", script, "t"});
        r.output = withoutCr(r.output);
        return r;
    };

    SECTION("a script that ends after it is a success, with one note") {
        for (const char* script :
             {"run 5 ns; quit -sim", "run 5 ns; quit -sim; quit -sim; puts alive; echo x; quit -f"}) {
            const auto r = sim(script);
            INFO(script << "\n" << r.output);
            CHECK(r.exitCode == 0);
            const size_t note = r.output.find("** Note: (lvdsim) quit -sim:");
            CHECK(note != std::string::npos);
            CHECK(r.output.find("** Note: (lvdsim) quit -sim:", note + 1) == std::string::npos);
            CHECK(r.output.find("rror") == std::string::npos);
        }
        CHECK(sim("quit -sim; puts alive").output.find("alive\n") != std::string::npos);
    }
    SECTION("the status of a later quit or exit counts") {
        CHECK(sim("quit -sim; quit -code 4").exitCode == 4);
        CHECK(sim("quit -sim; exit -code 5").exitCode == 5);
    }
    SECTION("commands that need the design fail") {
        for (const char* command : {"run 1 ns", "step", "restart -f", "examine /cnt", "exa /cnt",
                                    "force /cnt 1", "noforce /cnt", "deposit /cnt 1", "describe /cnt",
                                    "find signals *", "bp t.vhd 8", "bd all", "add wave /*", "log -r /*"}) {
            const auto r = sim("run 5 ns; quit -sim; " + std::string(command) + "; puts not_reached");
            INFO(command << "\n" << r.output);
            CHECK(r.exitCode != 0);
            CHECK(r.output.find("no design is loaded; vsim <design unit> loads one") != std::string::npos);
            CHECK(r.output.find("not_reached\n") == std::string::npos);
        }
    }
    SECTION("a procedure of the script keeps its name") {
        const auto r = sim("proc log {m} {puts \"my $m\"}; quit -sim; log text");
        INFO(r.output);
        CHECK(r.exitCode == 0);
        CHECK(r.output.find("my text\n") != std::string::npos);
    }
    SECTION("at a breakpoint it ends the run, also run -all") {
        auto r = sim("bp t.vhd 8 {quit -sim}; run -all; puts after; quit -code 3");
        INFO(r.output);
        CHECK(r.exitCode == 3);
        CHECK(r.output.find("after\n") != std::string::npos);
        r = sim("bp t.vhd 8 {quit -sim; run}; run -all; puts not_reached");
        INFO(r.output);
        CHECK(r.exitCode != 0);
        CHECK(r.output.find("not_reached\n") == std::string::npos);
    }
    SECTION("in the GUI it stays an error") {
        // The GUI sets this variable before it loads the commands.
        sb.write("gui.do", "namespace eval ::lvd {variable gui 1}\ncatch {quit -sim} m\nputs \"m=$m\"\nputs "
                           "[examine /cnt]\n");
        const auto r = sim("gui.do");
        INFO(r.output);
        CHECK(r.exitCode == 0);
        CHECK(r.output.find("m=quit -sim: the design cannot be unloaded") != std::string::npos);
    }
}

TEST_CASE("bp and bd set, list and delete source line breakpoints") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    // The breakpoint is on a statement alone on line 8: an `if` with it on one line stops for the `if`, too.
    std::string source = kCounter;
    source.replace(source.find("ns;\n  process"), 6, "ns; ");
    source.replace(source.find("then "), 5, "then\n    ");
    sb.write("t.vhd", source);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"t.vhd"}).exitCode == 0);
    sb.write("b.do", traced({"bp t.vhd 8", "bp", "bd t.vhd 8", "bp", "bp t.vhd 8 {puts hit; run}", "run 6 ns",
                             "bd 2", "run 20 ns", "bd 9", "bd t.vhd 8", "bp -cond {a} t.vhd 8", "bp t.vhd"}));
    const std::string o = withoutCr(sb.run("vsim", {"-c", "-do", "b.do", "t"}).output);
    INFO(o);
    CHECK(o.find("bp t.vhd 8 => 1\n") != std::string::npos);
    CHECK(o.find("bp => {id 1 file t.vhd line 8 hits 0}\n") != std::string::npos);
    CHECK(o.find("bd t.vhd 8 => \nbp => \n") != std::string::npos);
    CHECK(o.find("hit\n") != std::string::npos);
    CHECK(o.find("hit\n", o.find("bd 2 =>")) == std::string::npos);

    // the commands of a breakpoint see the global variables and the time of the stop
    sb.write("g.do", "set count 0\nbp t.vhd 8 {incr count; set seen $now; run}\nrun 22 ns\nputs \"$count "
                     "$seen $now\"\nquit -f\n");
    const std::string g = withoutCr(sb.run("vsim", {"-c", "-do", "g.do", "t"}).output);
    INFO(g);
    CHECK(g.find("2 15000000 22000000\n") != std::string::npos);

    CHECK(o.find("bd 9 => error:") != std::string::npos);
    CHECK(o.find("bd t.vhd 8 => error:") != std::string::npos);
    if (o.find("this nvc has no conditions") != std::string::npos)
        SKIP("this nvc has no conditions: bp -cond cannot be tested");
    CHECK(o.find("bp -cond {a} t.vhd 8 => error: cannot find name 'a'") !=
          std::string::npos); // not a condition
}

TEST_CASE("commands without effect say so once") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"t.vhd"}).exitCode == 0);
    const std::vector<std::string> names = {"wave", "configure", "log", "onElabError"};
    std::string script;
    for (int round = 0; round < 3; ++round)
        for (const std::string& n : names)
            script += n + " something\n";
    sb.write("q.do", script + "puts alive\nquit -f\n");
    auto r = sb.run("vsim", {"-c", "-do", "q.do", "t"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    CHECK(r.output.find("alive") != std::string::npos);
    for (const std::string& n : names) {
        const std::string note = "** Note: (lvdsim) " + n + " has no effect";
        INFO(note);
        CHECK(r.output.find(note) != std::string::npos);
        CHECK(r.output.find(note) == r.output.rfind(note));
    }
}

TEST_CASE("onfinish tells its mode and refuses others") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("u.vhd", kFinite);
    REQUIRE(sb.run("vcom", {"-work", "cells", "-vopt", "-stats=none", "u.vhd"}).exitCode == 0);
    auto r = sb.run("vsim", {"-work", "cells", "-onfinish", "stop", "-c", "-do",
                             "onfinish stop; onfinish exit; onfinish ask; puts \"mode [onfinish]\"; "
                             "puts \"bad [catch {onfinish never}]\"; run -all; puts after; exit",
                             "u"});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(r.output.find("mode stop") != std::string::npos);
    CHECK(r.output.find("bad 1") != std::string::npos);
    CHECK(r.output.find("after") != std::string::npos);
    const std::string note = "** Note: (lvdsim) onfinish has no effect";
    CHECK(r.output.find(note) != std::string::npos);
    CHECK(r.output.find(note) == r.output.rfind(note));
}

TEST_CASE("run -all stops when the design finishes") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("u.vhd", kFinite);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    auto com = sb.run("vcom", {"-2008", "u.vhd"});
    INFO(com.output);
    REQUIRE(com.exitCode == 0);

    auto r = sb.run("vsim", {"-c", "-do", "run -all; puts finished; quit -f", "u"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    REQUIRE(r.output.find("finished") != std::string::npos);
}

TEST_CASE("compile errors and missing libraries fail") {
    Sandbox sb;
    REQUIRE_NVC(sb);

    sb.write("bad.vhd", "entity broken is\narchitecture a of nothing is begin end;\n");
    auto noLib = sb.run("vcom", {"bad.vhd"});
    REQUIRE(noLib.exitCode != 0);
    REQUIRE(noLib.output.find("vlib work") != std::string::npos);

    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    auto bad = sb.run("vcom", {"bad.vhd"});
    REQUIRE(bad.exitCode != 0);

    auto noDesign = sb.run("vsim", {"-c", "-do", "quit -f", "work.missing"});
    REQUIRE(noDesign.exitCode != 0);
}

TEST_CASE("library clauses find local and mapped libraries without -L") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("p.vhd", "package p is constant c : integer := 7; end;\n");
    sb.write("q.vhd", "package q is constant d : integer := 5; end;\n");
    sb.write("t.vhd",
             "library near, far;\nentity t is end;\narchitecture a of t is\nbegin\n"
             "  process begin report \"sum \" & integer'image(near.p.c + far.q.d); wait; end process;\n"
             "end;\n");
    auto near = sb.run("vcom", {"-work", "near", "p.vhd"}); // creates the library
    INFO(near.output);
    REQUIRE(near.exitCode == 0);
    CHECK(near.output.find("Creating library 'near'") != std::string::npos);
    CHECK(sb.run("vcom", {"-work", "near", "p.vhd"}).output.find("Creating") == std::string::npos);
    REQUIRE(sb.run("vlib", {"elsewhere"}).exitCode == 0);
    REQUIRE(sb.run("vmap", {"far", "elsewhere"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"-work", "far", "q.vhd"}).exitCode == 0);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    auto com = sb.run("vcom", {"t.vhd"});
    INFO(com.output);
    REQUIRE(com.exitCode == 0);
    auto sim = sb.run("vsim", {"-c", "-do", "run -all; quit -f", "t"});
    INFO(sim.output);
    CHECK(sim.exitCode == 0);
    CHECK(sim.output.find("sum 12") != std::string::npos);
}

TEST_CASE("Verilog modules come only from the libraries given with -L") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("a.v", "module leaf; initial $display(\"leaf of A\"); endmodule\n");
    sb.write("b.v", "module leaf; initial $display(\"leaf of B\"); endmodule\n");
    sb.write("t.v", "module top; leaf u(); endmodule\n");
    for (const char* lib : {"la", "lb", "work"})
        REQUIRE(sb.run("vlib", {lib}).exitCode == 0);
    REQUIRE(sb.run("vmap", {"la", "la"}).exitCode == 0);
    REQUIRE(sb.run("vmap", {"lb", "lb"}).exitCode == 0);
    REQUIRE(sb.run("vlog", {"-work", "la", "a.v"}).exitCode == 0);
    REQUIRE(sb.run("vlog", {"-work", "lb", "b.v"}).exitCode == 0);
    REQUIRE(sb.run("vlog", {"t.v"}).exitCode == 0);
    const auto leaf = [&](const std::vector<std::string>& libs) {
        std::vector<std::string> args = {"-c", "-do", "run -all; quit -f"};
        args.insert(args.end(), libs.begin(), libs.end());
        args.push_back("top");
        const auto r = sb.run("vsim", args);
        const bool a = r.output.find("leaf of A") != std::string::npos;
        const bool b = r.output.find("leaf of B") != std::string::npos;
        return a && b ? "both" : a ? "A" : b ? "B" : r.exitCode != 0 ? "error" : "none";
    };
    CHECK(leaf({"-L", "la"}) == std::string("A"));
    CHECK(leaf({"-L", "lb"}) == std::string("B"));
    CHECK(leaf({}) == std::string("error"));
}

TEST_CASE("libraries can live elsewhere through lvdsim.ini and vmap") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    fs::create_directories(sb.dir / "libs" / "mylib");

    auto map = sb.run("vmap", {"mylib", "libs/mylib"});
    REQUIRE(map.exitCode == 0);
    std::ifstream ini(sb.dir / "lvdsim.ini");
    std::string text((std::istreambuf_iterator<char>(ini)), std::istreambuf_iterator<char>());
    REQUIRE(text.find("mylib = libs/mylib") != std::string::npos);

    REQUIRE(sb.run("vcom", {"-work", "mylib", "t.vhd"}).exitCode == 0);
    auto r = sb.run("vsim", {"-c", "-do", "run 50 ns; puts \"n=[examine /cnt]\"; quit -f", "mylib.t"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    REQUIRE(r.output.find("n=5") != std::string::npos);
}

TEST_CASE("wlf and lvdwave options write a waveform file") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"t.vhd"}).exitCode == 0);

    auto r = sb.run("vsim", {"-c", "-wlf", "run1.wlf", "-do", "run 100 ns; quit -f", "t"});
    INFO(r.output);
    if (r.exitCode != 0 && r.output.find("--wave") != std::string::npos)
        SKIP("this nvc build has no --wave for the interactive shell (kernel patch 0001)");
    REQUIRE(r.exitCode == 0);
    REQUIRE(fs::exists(sb.dir / "run1.fst"));
    REQUIRE(fs::file_size(sb.dir / "run1.fst") > 100);
}

TEST_CASE("vsim uses the VHDL standard the design was compiled with") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    sb.write("glbl.v", "module glbl; endmodule\n");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vlog", {"glbl.v"}).exitCode == 0); // Verilog units do not depend on the standard

    for (const char* std : {"-93", "-2002", "-2008", "-2019"}) {
        INFO(std);
        auto com = sb.run("vcom", {std, "t.vhd"});
        INFO(com.output);
        REQUIRE(com.exitCode == 0);
        for (const std::vector<std::string>& tops :
             {std::vector<std::string>{"work.t"}, {"work.t", "work.glbl"}, {"work.glbl", "work.t"}}) {
            std::vector<std::string> args = {"-c", "-do", "run 100 ns; puts done=$now; quit -f"};
            args.insert(args.end(), tops.begin(), tops.end());
            auto sim = sb.run("vsim", args);
            INFO(sim.output);
            REQUIRE(sim.exitCode == 0);
            REQUIRE(sim.output.find("done=") != std::string::npos);
        }
    }
}

TEST_CASE("vcom takes the VHDL editions in every obvious spelling and names the valid ones") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    // Protected types came with the edition 2000.
    sb.write("p.vhd", "package p is\n  type c is protected\n    procedure inc;\n  end protected;\nend;\n");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    const std::vector<std::string> batch = {"-c", "-do", "run 100 ns; puts \"cnt=[examine /cnt]\"; quit -f",
                                            "t"};
    for (const char* std : {"-1987", "-1993", "-2000", "-00", "-02", "-08", "-19"}) {
        INFO(std);
        const auto com = sb.run("vcom", {std, "t.vhd"});
        INFO(com.output);
        REQUIRE(com.exitCode == 0);
        CHECK((com.output.find("VHDL-87 is not available") != std::string::npos) ==
              (std::string(std) == "-1987"));
        const auto sim = sb.run("vsim", batch);
        INFO(sim.output);
        CHECK(sim.exitCode == 0);
        CHECK(sim.output.find("cnt=10") != std::string::npos);
    }
    CHECK(sb.run("vcom", {"-1993", "p.vhd"}).exitCode != 0);
    CHECK(sb.run("vcom", {"-1993", "-2000", "p.vhd"}).exitCode == 0);
    CHECK(sb.run("vcom", {"-2000", "-1993", "p.vhd"}).exitCode != 0); // the last one wins

    auto r = sb.run("vcom", {"-1995", "t.vhd"});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(r.output.find("option '-1995' is not supported and is ignored; the VHDL editions are") !=
          std::string::npos);
    CHECK(sb.run("vcom", {"-strict", "-1995", "t.vhd"}).exitCode == 1);
}

TEST_CASE("LVDSIM_STD for vcom and vsim") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    const std::vector<std::string> batch = {"-c", "-do", "run 100 ns; puts \"cnt=[examine /cnt]\"; quit -f",
                                            "t"};
    for (const char* value : {"87", "1993", "2000", "08"}) {
        INFO(value);
        for (const auto& r : {sb.run("vcom", {"t.vhd"}, {{"LVDSIM_STD", value}}),
                              sb.run("vsim", batch, {{"LVDSIM_STD", value}})}) {
            INFO(r.output);
            CHECK(r.exitCode == 0);
            CHECK((r.output.find("LVDSIM_STD=87: VHDL-87 is not available") != std::string::npos) ==
                  (std::string(value) == "87"));
        }
    }
    for (const auto& r : {sb.run("vcom", {"t.vhd"}, {{"LVDSIM_STD", "2005"}}),
                          sb.run("vsim", batch, {{"LVDSIM_STD", "2005"}})}) {
        INFO(r.output);
        CHECK(r.exitCode == 1);
        CHECK(r.output.find("LVDSIM_STD is '2005', which is not a VHDL edition") != std::string::npos);
    }
    CHECK(sb.run("vcom", {"-2008", "t.vhd"}, {{"LVDSIM_STD", "2005"}}).exitCode == 0);
}

TEST_CASE("Verilog goes through vlog") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("m.v", "module m; initial $display(\"hello from verilog\"); endmodule\n");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    auto r = sb.run("vlog", {"m.v"});
    INFO(r.output);
    if (r.exitCode != 0)
        SKIP("this nvc build cannot analyse the sample Verilog: " + r.output);
    REQUIRE(r.exitCode == 0);
}

TEST_CASE("several top levels: a Verilog design reads a global module by hierarchical name") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    // The Xilinx pattern: every unisim model reads glbl.GSR, glbl is a second top level.
    sb.write("glbl.v", R"(`timescale 1 ps / 1 ps
module glbl; reg GSR = 1; initial #(100000) GSR = 0; endmodule
)");
    sb.write("top.v", R"(`timescale 1 ps / 1 ps
module leaf(output o); assign o = glbl.GSR; endmodule
module top;
  wire g;
  leaf u(.o(g));
  initial begin
    #1000 $display("early=%b", g);
    #200000 $display("late=%b", g);
  end
endmodule
)");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    auto com = sb.run("vlog", {"glbl.v", "top.v"});
    INFO(com.output);
    if (com.exitCode != 0)
        SKIP("this nvc build cannot analyse the sample Verilog: " + com.output);

    auto one = sb.run("vsim", {"-c", "-do", "run 1 ns; quit -f", "work.top"});
    REQUIRE(one.exitCode != 0); // glbl is not part of the design
    REQUIRE(one.output.find("glbl") != std::string::npos);

    auto r = sb.run("vsim", {"-c", "-do", "run 300 ns; quit -f", "work.top", "work.glbl"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    REQUIRE(r.output.find("early=1") != std::string::npos);
    REQUIRE(r.output.find("late=0") !=
            std::string::npos); // the 100 ns delay is in picoseconds, not femtoseconds
}

TEST_CASE("a VHDL component binds to a Verilog module in another library") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    // The Xilinx XPM pattern: a component package and Verilog modules in library vl, a VHDL design in work.
    sb.write("vl.v", R"(module vl_child #(parameter integer W = 1) (input a, output y);
  assign y = ~a;
endmodule
module vl_parent #(parameter MODE = "inv", parameter integer D = 3) (input a, output y, output z);
  wire t;
  vl_child #(.W(D)) c (.a(a), .y(t));
  assign y = (MODE == "inv") ? t : a;
  assign z = (D == 9);
endmodule
)");
    sb.write("vcomp.vhd", R"(library ieee; use ieee.std_logic_1164.all;
package vcomp is
  component vl_parent is
    generic (MODE : string := "inv"; D : integer := 3);
    port (a : in std_logic; y : out std_logic; z : out std_logic);
  end component;
end package;
)");
    sb.write("t.vhd", R"(library ieee; use ieee.std_logic_1164.all;
library vl; use vl.vcomp.all;
entity t is end;
architecture a of t is
  signal i, y1, y2, z1, z2 : std_logic := '0';
begin
  u1 : vl_parent generic map (MODE => "inv", D => 9) port map (i, y1, z1);
  u2 : vl_parent generic map (MODE => "buf") port map (i, y2, z2);
end;
)");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vlib", {"vl"}).exitCode == 0);
    auto v = sb.run("vlog", {"-work", "vl", "vl.v"});
    INFO(v.output);
    if (v.exitCode != 0)
        SKIP("this nvc build cannot analyse the sample Verilog: " + v.output);
    REQUIRE(sb.run("vcom", {"-work", "vl", "vcomp.vhd"}).exitCode == 0);
    auto c = sb.run("vcom", {"-L", "vl", "t.vhd"});
    INFO(c.output);
    REQUIRE(c.exitCode == 0);

    auto r = sb.run("vsim", {"-c", "-L", "vl", "-do",
                             "run 1 ns; puts \"y1=[examine /y1] y2=[examine /y2]\"; "
                             "puts \"z1=[examine /z1] z2=[examine /z2]\"; quit -f",
                             "t"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    REQUIRE(r.output.find("y1='1' y2='0'") != std::string::npos); // inverter and buffer of i = '0'
    REQUIRE(r.output.find("z1='1'") !=
            std::string::npos); // integer generic reached the Verilog parameter (D = 9)
    REQUIRE(r.output.find("z2='0'") != std::string::npos); // default of the component generic
}

TEST_CASE("a Verilog design finds modules in a library given with -L") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("leaf.v", R"(module leaf(input a, output y);
  assign y = ~a;
endmodule
)");
    sb.write("top.v", R"(module top;
  reg a = 0;
  wire y;
  leaf u(.a(a), .y(y));
  initial begin
    #1 $display("y=%b", y);
    #1 a = 1;
    #1 $display("y=%b", y);
  end
endmodule
)");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vlib", {"cells"}).exitCode == 0);
    auto l = sb.run("vlog", {"-work", "cells", "leaf.v"});
    INFO(l.output);
    if (l.exitCode != 0)
        SKIP("this nvc build cannot analyse the sample Verilog: " + l.output);
    auto t = sb.run("vlog", {"-L", "cells", "top.v"});
    INFO(t.output);
    REQUIRE(t.exitCode == 0);

    auto r = sb.run("vsim", {"-c", "-L", "cells", "-do", "run 5 ns", "top"});
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    REQUIRE(r.output.find("y=1") != std::string::npos);
    REQUIRE(r.output.find("y=0") != std::string::npos);

    auto missing = sb.run("vsim", {"-c", "-do", "run 5 ns", "top"});
    REQUIRE(missing.exitCode != 0); // without -L the module cannot be found
    REQUIRE(missing.output.find("leaf") != std::string::npos);
}

TEST_CASE("generic overrides reach the elaboration") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("g.vhd", R"(
entity leaf is generic (WIDTH : integer := 4); end;
architecture a of leaf is
  signal w : integer := WIDTH;
begin
end;
entity tb is generic (BUG : integer := 0; MSG : string := "none"; V : bit_vector(7 downto 0) := x"00"); end;
architecture a of tb is
  signal bug_s : integer := BUG;
  signal v_s : bit_vector(7 downto 0) := V;
begin
  u : entity work.leaf;
  e : entity work.leaf generic map (WIDTH => 2);
  process begin
    report "MSG=<" & MSG & ">";
    assert BUG = 0 report "bug mode" severity failure;
    wait;
  end process;
end;
)");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    auto com = sb.run("vcom", {"-2008", "g.vhd"});
    INFO(com.output);
    REQUIRE(com.exitCode == 0);
    const std::string show = "run 1 ns; puts \"bug=[examine /bug_s] u=[examine /u/w] e=[examine /e/w] "
                             "v=[examine /v_s]\"; quit -f";

    SECTION("defaults without overrides") {
        auto r = sb.run("vsim", {"-c", "-do", show, "work.tb"});
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        REQUIRE(r.output.find("bug=0 u=4 e=2") != std::string::npos);
        REQUIRE(r.output.find("MSG=<none>") != std::string::npos);
    }
    SECTION("-gBUG=1 changes the behaviour of the testbench") {
        auto r = sb.run("vsim", {"-c", "-gBUG=1", "-do", "run 1 ns; quit -f", "work.tb"});
        INFO(r.output);
        REQUIRE(r.output.find("not supported") == std::string::npos);
        REQUIRE(r.output.find("bug mode") != std::string::npos);
    }
    SECTION("hierarchical names, -G over an explicit generic map, strings with spaces and quotes, based "
            "literals") {
        auto r = sb.run("vsim", {"-c", "-g/tb/u/WIDTH=8", "-G/tb/e/WIDTH=16#10#", "-gMSG=\"hello world\"",
                                 "-gV=x\"A5\"", "-do", show, "work.tb"});
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        REQUIRE(r.output.find("u=8 e=16") != std::string::npos);
        REQUIRE(r.output.find("MSG=<hello world>") != std::string::npos);
        REQUIRE(r.output.find("10100101") != std::string::npos);
    }
    SECTION("a plain -g sets instances without a generic map value, -G sets every instance") {
        auto g = sb.run("vsim", {"-c", "-gWIDTH=7", "-do", show, "work.tb"});
        INFO(g.output);
        REQUIRE(g.exitCode == 0);
        REQUIRE(g.output.find("u=7 e=2") != std::string::npos);
        auto big = sb.run("vsim", {"-c", "-GWIDTH=9", "-do", show, "work.tb"});
        INFO(big.output);
        REQUIRE(big.exitCode == 0);
        REQUIRE(big.output.find("u=9 e=9") != std::string::npos);
    }
    SECTION("a path through a generate statement names one iteration") {
        sb.write("gen.vhd", R"(
entity gtb is end;
architecture a of gtb is
begin
  g : for i in 1 to 2 generate
    u : entity work.leaf;
  end generate;
end;
)");
        REQUIRE(sb.run("vcom", {"-2008", "gen.vhd"}).exitCode == 0);
        auto r = sb.run("vsim", {"-c", "-g/gtb/g(2)/u/WIDTH=5", "-do",
                                 "run 1 ns; puts \"w=[examine /g(1)/u/w] [examine /g(2)/u/w]\"; quit -f",
                                 "work.gtb"});
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        REQUIRE(r.output.find("w=4 5") != std::string::npos);
    }
    SECTION("a value of the wrong type fails the elaboration") {
        auto r = sb.run("vsim", {"-c", "-gBUG=abc", "-do", "quit -f", "work.tb"});
        INFO(r.output);
        REQUIRE(r.exitCode != 0);
        REQUIRE(r.output.find("BUG") != std::string::npos);
    }
}

TEST_CASE("vsim -coverage writes a coverage database") {
    // Only that the database is written and can be exported: whether the Tcl shell stores the run-time counts
    // is checked by coverage_integration_tests.
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("u.vhd", kFinite);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);

    auto com = sb.run("vcom", {"-2008", "+cover=sbf", "u.vhd"});
    INFO(com.output);
    REQUIRE(com.exitCode == 0);
    REQUIRE(com.output.find("Warning") == std::string::npos);
    REQUIRE(com.output.find("vsim -coverage -lvdcover sbf") !=
            std::string::npos); // the note says where it goes

    const std::vector<std::pair<std::string, std::string>> oneThread = {{"NVC_MAX_THREADS", "1"}};
    auto exportDb = [&](const std::string& db) {
        const std::string xml = db + ".xml";
        const auto r =
            sb.nvcRun(cov::exportArgs({(sb.dir / db).generic_string()}, (sb.dir / xml).generic_string()));
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        std::ifstream in(sb.dir / xml, std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        return cov::parseExportXml(ss.str());
    };

    SECTION("every kind into <top>.ncdb") {
        auto r = sb.run("vsim", {"-c", "-coverage", "-do", "run -all; quit", "work.u"}, oneThread);
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        REQUIRE(fs::exists(sb.dir / "u.ncdb"));
        const cov::ParseResult x = exportDb("u.ncdb");
        REQUIRE(x.ok());
        CHECK(x.db.totals().has(cov::Kind::Statement));
        CHECK(x.db.findScope("/u") >= 0);
    }
    SECTION("chosen kinds into a named database") {
        auto r = sb.run("vsim",
                        {"-c", "-coverage", "-lvdcover", "b", "-lvdcoverfile", "only_branch.ncdb", "-do",
                         "run -all; quit", "u"},
                        oneThread);
        INFO(r.output);
        REQUIRE(r.exitCode == 0);
        REQUIRE_FALSE(fs::exists(sb.dir / "u.ncdb"));
        REQUIRE(fs::exists(sb.dir / "only_branch.ncdb"));
        const cov::ParseResult x = exportDb("only_branch.ncdb");
        REQUIRE(x.ok());
        CHECK_FALSE(x.db.totals().has(cov::Kind::Statement));
    }
    SECTION("no database without -coverage") {
        auto r = sb.run("vsim", {"-c", "-do", "run -all; quit", "u"}, oneThread);
        REQUIRE(r.exitCode == 0);
        REQUIRE_FALSE(fs::exists(sb.dir / "u.ncdb"));
    }
}

TEST_CASE("compile and elaboration options reach nvc") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);

    SECTION("vcom -check_synthesis") {
        sb.write("s.vhd",
                 "entity s is port (a, b : in bit; q : out bit); end;\narchitecture r of s is begin\n"
                 "process (a) begin q <= a and b; end process;\nend;\n");
        CHECK(sb.run("vcom", {"s.vhd"}).output.find("sensitivity list") == std::string::npos);
        CHECK(sb.run("vcom", {"-check_synthesis", "s.vhd"}).output.find("sensitivity list") !=
              std::string::npos);
    }
    SECTION("vcom -lvdpsl") {
        sb.write("p.vhd", "entity p is end;\narchitecture a of p is\n  signal clk, b : bit := '0';\nbegin\n"
                          "  clk <= '1' after 5 ns;\n  -- psl default clock is rising_edge(clk);\n"
                          "  -- psl assert always b report \"psl_seen\";\nend;\n");
        const std::vector<std::string> sim = {"-c", "-do", "run 10 ns; quit -f", "p"};
        REQUIRE(sb.run("vcom", {"p.vhd"}).exitCode == 0);
        CHECK(sb.run("vsim", sim).output.find("psl_seen") == std::string::npos);
        REQUIRE(sb.run("vcom", {"-lvdpsl", "p.vhd"}).exitCode == 0);
        CHECK(sb.run("vsim", sim).output.find("psl_seen") != std::string::npos);
    }
    SECTION("vlog -mfcu") {
        sb.write("a.v", "`define W 4\n");
        sb.write("b.v", "module b; reg [`W-1:0] r; endmodule\n");
        CHECK(sb.run("vlog", {"a.v", "b.v"}).output.find("undefined") != std::string::npos);
        const auto r = sb.run("vlog", {"-mfcu", "a.v", "b.v"});
        INFO(r.output);
        CHECK(r.exitCode == 0);
        CHECK(r.output.find("undefined") == std::string::npos);
    }
    SECTION("vsim -sv_lib") {
        // abs is a function of the C library, which is searched after the libraries given
        sb.write("dpi.sv", "module dpi;\n  import \"DPI-C\" function int abs(input int x);\n"
                           "  import \"DPI-C\" function int lvd_nowhere(input int x);\n"
                           "  initial if ($test$plusargs(\"BAD\")) $display(lvd_nowhere(1));\n"
                           "    else $display(\"abs %0d\", abs(-5));\nendmodule\n");
        const auto com = sb.run("vlog", {"dpi.sv"});
        INFO(com.output);
        REQUIRE(com.exitCode == 0);
        const auto none = sb.run("vsim", {"-c", "-do", "run -all; quit -f", "dpi"});
        INFO(none.output);
        CHECK(none.exitCode != 0);
        CHECK(none.output.find("lvd_nowhere was not found") != std::string::npos);
        const auto lib = sb.run("vsim", {"-c", "-sv_lib", "missing_lib", "-do", "run -all; quit -f", "dpi"});
        INFO(lib.output);
        CHECK(lib.exitCode != 0);
        CHECK(lib.output.find("cannot find library missing_lib") != std::string::npos);
        sb.write("ok.sv", "module ok;\n  import \"DPI-C\" function int abs(input int x);\n"
                          "  initial $display(\"abs %0d\", abs(-5));\nendmodule\n");
        REQUIRE(sb.run("vlog", {"ok.sv"}).exitCode == 0);
        const auto ok = sb.run("vsim", {"-c", "-do", "run -all; quit -f", "ok"});
        INFO(ok.output);
        CHECK(ok.exitCode == 0);
        CHECK(ok.output.find("abs 5") != std::string::npos);
    }
    SECTION("vsim +notimingchecks") {
        sb.write(
            "tc.v",
            "`timescale 1ns/1ns\nmodule ff(input d, input clk, output reg q);\n"
            "  always @(posedge clk) q <= d;\n  specify $setup(d, posedge clk, 5); endspecify\nendmodule\n"
            "module tc; reg d = 0, clk = 0; wire q; ff u(d, clk, q);\n"
            "  initial begin #10 d = 1; #1 clk = 1; #5; end\nendmodule\n");
        auto com = sb.run("vlog", {"tc.v"});
        INFO(com.output);
        REQUIRE(com.exitCode == 0);
        CHECK(
            sb.run("vsim", {"-c", "-do", "run -all; quit -f", "tc"}).output.find("timing check violation") !=
            std::string::npos);
        const auto off = sb.run("vsim", {"-c", "+notimingchecks", "-do", "run -all; quit -f", "tc"});
        INFO(off.output);
        CHECK(off.exitCode == 0);
        CHECK(off.output.find("timing check violation") == std::string::npos);
    }
    SECTION("vlog -permissive") {
        sb.write("dn.v", "`default_nettype none\nmodule b(input a, output y);\n  assign y = a;\nendmodule\n");
        const auto strict = sb.run("vlog", {"dn.v"});
        INFO(strict.output);
        CHECK(strict.exitCode != 0);
        CHECK(strict.output.find("must have an explicit net type") != std::string::npos);
        const auto relaxed = sb.run("vlog", {"-permissive", "dn.v"});
        INFO(relaxed.output);
        CHECK(relaxed.exitCode == 0);
        CHECK(relaxed.output.find("Warning") != std::string::npos);
    }
    SECTION("vsim +nospecify") {
        sb.write(
            "pd.v",
            "`timescale 1ns/1ns\nmodule b(input a, output y);\n  assign y = a;\n"
            "  specify (a => y) = 5; endspecify\nendmodule\n"
            "module pd; reg a = 0; wire y; b u(a, y);\n"
            "  initial begin #10 a = 1; @(posedge y) $display(\"seen at %0d\", $time); end\nendmodule\n");
        REQUIRE(sb.run("vlog", {"pd.v"}).exitCode == 0);
        const auto on = sb.run("vsim", {"-c", "-do", "run -all; quit -f", "pd"});
        INFO(on.output);
        CHECK(on.output.find("seen at 15") != std::string::npos);
        const auto off = sb.run("vsim", {"-c", "+nospecify", "-do", "run -all; quit -f", "pd"});
        INFO(off.output);
        CHECK(off.exitCode == 0);
        CHECK(off.output.find("seen at 10") != std::string::npos);
    }
}

TEST_CASE("the l option writes everything that is printed to a file") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    sb.write("bad.vhd", "entity broken is\n");
    const auto text = [&](const char* name) {
        std::ifstream in(sb.dir / name, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"-l", "ok.log", "-O5", "t.vhd"}).exitCode == 0);
    CHECK(text("ok.log") == "** Warning: (lvdsim) accepted without effect: -O5\n");
    CHECK(sb.run("vcom", {"-l", "bad.log", "bad.vhd"}).exitCode != 0);
    CHECK(text("bad.log").find("bad.vhd") != std::string::npos);

    const auto r =
        sb.run("vsim", {"-c", "-l", "run.log", "-do", "run 12 ns; puts logged; quit -code 3", "t"});
    INFO(r.output);
    CHECK(r.exitCode == 3);
    CHECK(r.output.find("logged") != std::string::npos);
    CHECK(text("run.log") == withoutCr(r.output));

    const auto no = sb.run("vsim", {"-c", "-l", "nodir/run.log", "-do", "puts started; quit", "t"});
    CHECK(no.exitCode == 1);
    CHECK(no.output.find("started") == std::string::npos);
}

TEST_CASE("version and help of every tool") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    for (const char* tool : {"vlib", "vmap", "vdir", "vdel", "vcom", "vlog", "vopt", "vsim"}) {
        INFO(tool);
        const auto v = sb.run(tool, {"-version"});
        INFO(v.output);
        CHECK(v.exitCode == 0);
        CHECK(v.output.find(std::string(tool) + " (lvdsim) " LVD_VERSION) == 0);
        CHECK(v.output.find(" (lvdsim-kernel ") != std::string::npos);
        const auto h = sb.run(tool, {"--help"});
        CHECK(h.exitCode == 0);
        CHECK(h.output.find(std::string("usage: ") + tool) == 0);
    }
    CHECK(sb.run("--version", {}).output.find("lvdsim-cli (lvdsim) " LVD_VERSION) == 0);
    CHECK(sb.run("--help", {}).exitCode == 0);
    const auto none = sb.run("vsim", {"--version"}, {{"LVDSIM_NVC", "/no/such/nvc"}});
    CHECK(none.exitCode == 0);
    CHECK(none.output.find("nvc: not found") != std::string::npos);
    CHECK(sb.run("nosuchtool", {}).exitCode == 2);
}

TEST_CASE("vmap -del, vdir and vdel work on real libraries") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    fs::create_directories(sb.dir / "libs");
    REQUIRE(sb.run("vlib", {"libs/mylib"}).exitCode == 0);
    REQUIRE(sb.run("vmap", {"mylib", "libs/mylib"}).exitCode == 0);
    REQUIRE(sb.run("vmap", {"other", "elsewhere"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"-work", "mylib", "t.vhd"}).exitCode == 0);
    REQUIRE(sb.run("vsim", {"-c", "-do", "quit", "mylib.t"}).exitCode ==
            0); // leaves an elaborated design there

    const auto dir = sb.run("vdir", {"-lib", "mylib"});
    INFO(dir.output);
    CHECK(dir.exitCode == 0);
    CHECK(dir.output.find("MYLIB.T-A") != std::string::npos);

    sb.write("libs/mylib/notes.txt", "keep");
    CHECK(sb.run("vdel", {"-lib", "mylib", "-all"}).exitCode == 1);
    CHECK(fs::exists(sb.dir / "libs/mylib/MYLIB.T"));
    fs::remove(sb.dir / "libs/mylib/notes.txt");
    const auto del = sb.run("vdel", {"-lib", "mylib", "-all"});
    INFO(del.output);
    CHECK(del.exitCode == 0);
    CHECK_FALSE(fs::exists(sb.dir / "libs/mylib"));

    CHECK(sb.run("vmap", {"-del", "mylib"}).exitCode == 0);
    std::ifstream ini(sb.dir / "lvdsim.ini", std::ios::binary);
    CHECK(std::string(std::istreambuf_iterator<char>(ini), {}) == "[Library]\nother = elsewhere\n");
}

TEST_CASE("several do options are one script after the other") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", kCounter);
    sb.write("first.do", "set a 1\nrun 12 ns\n");
    sb.write("stops.do", "puts second\nquit -code 3\n");
    sb.write("wrong.do", "puts second\nnosuch\n");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"t.vhd"}).exitCode == 0);
    const auto sim = [&](std::vector<std::string> args) {
        args.insert(args.begin(), "-c");
        ProcessResult r = sb.run("vsim", args);
        r.output = withoutCr(r.output);
        return r;
    };
    auto r =
        sim({"-do", "first.do", "t", "-do", "puts \"a=$a now=$now\"; run 3 ns", "-do", "puts \"end $now\""});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    const auto a = r.output.find("a=1 now=12000000\n");
    REQUIRE(a != std::string::npos);
    CHECK(r.output.find("end 15000000\n", a) != std::string::npos);

    r = sim({"-do", "first.do", "-do", "stops.do", "-do", "puts never", "t"}); // quit ends all of them
    CHECK(r.exitCode == 3);
    CHECK(r.output.find("second\n") != std::string::npos);
    CHECK(r.output.find("never\n") == std::string::npos);

    r = sim({"-do", "first.do", "-do", "wrong.do", "-do", "puts never", "t"}); // so does an error
    INFO(r.output);
    CHECK(r.exitCode == 1);
    CHECK(r.output.find("nosuch") != std::string::npos);
    CHECK(r.output.find("never\n") == std::string::npos);

    r = sim({"-do", "abort", "-do", "puts never", "t"});
    CHECK(r.output.find("never\n") == std::string::npos);
}

TEST_CASE("the exit status tells whether a failure ended the simulation") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.sv", "module bad; initial #1 $fatal(1, \"wanted\"); endmodule\n"
                     "module good; initial #1 $finish(2); endmodule\n"
                     "module err; initial begin #1 $error(\"e\"); $finish; end endmodule\n");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vlog", {"-sv", "t.sv"}).exitCode == 0);
    struct Case {
        const char* top;
        const char* script;
        int status;
    };
    const Case cases[] = {
        {"bad", "run -all; quit -f", 1},
        {"bad", "run -all", 1},
        {"bad", "run -all; quit -code 0", 0},
        {"bad", "run -all; quit -code 5", 5},
        {"bad", "quit -f", 0},
        {"bad", "run -all; restart -f; quit -f", 0},
        {"good", "run -all; quit -f", 0},
        {"err", "run -all; quit -f", 0},
        // Designs which the script loads
        {"good", "vsim bad; run -all; quit -f", 1},
        {"good", "vsim bad; run -all", 1},
        {"good", "vsim bad; run -all; quit -code 0", 0},
        {"good", "vsim err; run -all; quit -f", 0},
    };
    for (const Case& c : cases) {
        const ProcessResult r = sb.run("vsim", {"-c", "-do", c.script, c.top});
        INFO(c.top << ": " << c.script << "\n" << r.output);
        CHECK(r.exitCode == c.status);
    }
}

TEST_CASE("programs that are not there are named with the variable that sets them") {
    const Sandbox sb;
    sb.write("w.fst", "x");
    const ProcessResult gui =
        sb.run("vsim", {"-view", "w.fst"}, {{"LVDSIM_GUI", "definitely_not_a_program_xyz"}});
    CHECK(gui.exitCode == 1);
    CHECK(gui.output.find("** Error: (vsim) cannot start 'definitely_not_a_program_xyz'") !=
          std::string::npos);
    CHECK(gui.output.find("set LVDSIM_GUI to") != std::string::npos);

    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    const ProcessResult nvc = sb.run("vdir", {}, {{"LVDSIM_NVC", "definitely_not_a_program_xyz"}});
    CHECK(nvc.exitCode == 1);
    CHECK(nvc.output.find("set LVDSIM_NVC to") != std::string::npos);
}

TEST_CASE("vsim without -c starts the GUI with its arguments and gives its exit code") {
    const Sandbox sb;
    // cmake in the place of the GUI: it does not know the option and says so.
    const ProcessResult r = sb.run("vsim", {"-view", "w.fst"}, {{"LVDSIM_GUI", "cmake"}});
    CHECK(r.exitCode != 0);
    CHECK(r.output.find("set LVDSIM_GUI to") == std::string::npos);
    CHECK(r.output.find("-view") != std::string::npos);
}
