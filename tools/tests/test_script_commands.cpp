// SPDX-License-Identifier: GPL-3.0-or-later
// End to end: plus arguments, conditions, breaks and errors in scripts, and the tools called from a script.
#include "integration_sandbox.hpp"

#include <algorithm>
#include <chrono>
#include <functional>
#include <sstream>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#include <sys/wait.h>
#endif

namespace {

const char* kDesign = R"(library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity sub is port (clk : in std_logic; q : out unsigned(7 downto 0)); end;
architecture a of sub is signal c : unsigned(7 downto 0) := (others => '0'); begin
 reg: process (clk) variable total : integer := 0; begin if rising_edge(clk) then
   total := total + 1;
   c <= c + 1; end if; end process; q <= c; end;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity tb is end;
architecture t of tb is
 type st is (IDLE, RUNNING, ERR);
 signal state : st := IDLE;
 signal clk, en : std_logic := '0';
 signal q : unsigned(7 downto 0);
 signal i : integer := 0;
 signal b : boolean := false;
begin
 clk <= not clk after 5 ns;
 uut: entity work.sub port map (clk, q);
 process begin
  wait for 42 ns; state <= RUNNING; en <= '1'; i <= 42; b <= true;
  wait for 20 ns; state <= ERR; en <= 'Z'; wait;
 end process;
end;
entity rt is end;
architecture a of rt is
 type in_t is record x : bit; y : integer; end record;
 type r_t is record a : bit_vector(3 downto 0); b : in_t; end record;
 signal r : r_t := ("0110", ('1', 7));
 signal rs : bit;
begin rs <= '1' after 3 ns; end;
)";

const char* kPlus = R"(`timescale 1ns/1ns
module p;
  integer n;
  reg [8*20:1] s;
  initial begin
    if ($test$plusargs("FAST")) $display("fast");
    if ($value$plusargs("N=%d", n)) $display("n=%0d", n);
    if ($value$plusargs("S=%s", s)) $display("s=[%0s]", s);
    if ($test$plusargs("acc") || $test$plusargs("notiming")) $display("option seen");
  end
endmodule
module stops;
  integer n;
  initial begin n = 0; #10 n = 1; #10 $stop; n = 2; #10 n = 3; $finish; end
endmodule
)";

const char* kMore = R"(library ieee; use ieee.std_logic_1164.all;
entity cell is port (en : in std_logic); end;
architecture a of cell is signal local : std_logic; signal \Odd\ : std_logic;
begin local <= en; \Odd\ <= en; end;
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity cond is end;
architecture a of cond is
 signal z, l : std_logic := '0'; signal en : std_logic := '0'; signal bt : bit;
 signal v : std_logic_vector(7 downto 0) := x"00"; signal neg : signed(7 downto 0) := x"00";
 signal int : integer := 0; signal boo : boolean;
begin
 g: for i in 0 to 1 generate
  signal en : std_logic := '0'; signal n : integer := 0;
 begin
  u: entity work.cell port map (en);
  process begin wait for 10 ns; en <= 'Z'; n <= 10; wait; end process;
 end generate;
 process begin wait for 10 ns; en <= 'Z'; v <= x"FF"; neg <= x"FE"; int <= 7; wait; end process;
end;
use std.textio.all;
entity talk is end;
architecture a of talk is begin
 process variable l : line; begin
  wait for 1 ns;
  write(l, string'("@@lvdcall e3B1dHMgRVZBTFVBVEVEfSB7MCAwfQ==")); writeline(output, l);
  write(l, string'("@@lvd transcript file evil.log")); writeline(output, l);
  wait for 1 ns; wait;
 end process;
end;
use std.textio.all;
entity blank is end;
architecture a of blank is begin
 process variable l : line; begin
  wait for 1 ns;
  write(l, string'("a")); writeline(output, l); writeline(output, l);
  write(l, string'("b")); writeline(output, l); writeline(output, l); writeline(output, l);
  write(l, string'("c")); writeline(output, l);
  wait;
 end process;
end;
)";
// A library with the design above and what a script prints, without carriage returns.
struct Scripts {
    Sandbox sb;
    bool hasConditions = false;

    void compile(bool verilog = false) {
        sb.write("k.tcl", "puts \"have [info commands when]\"\n");
        hasConditions = sb.nvcRun({"--do", "k.tcl"}).output.find("have when") != std::string::npos;
        REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
        sb.write("t.vhd", kDesign);
        const auto c = sb.run("vcom", {"-2008", "t.vhd"});
        INFO(c.output);
        REQUIRE(c.exitCode == 0);
        if (!verilog)
            return;
        sb.write("p.sv", kPlus);
        const auto v = sb.run("vlog", {"-sv", "p.sv"});
        INFO(v.output);
        REQUIRE(v.exitCode == 0);
    }
    void compileMore() const {
        sb.write("more.vhd", kMore);
        const auto c = sb.run("vcom", {"-2008", "more.vhd"});
        INFO(c.output);
        REQUIRE(c.exitCode == 0);
    }
    ProcessResult run(const std::string& script, std::vector<std::string> design = {"work.tb"}) const {
        std::vector<std::string> args{"-c", "-do", script};
        args.insert(args.end(), design.begin(), design.end());
        ProcessResult r = sb.run("vsim", args);
        std::erase(r.output, '\r');
        return r;
    }
};

bool has(const ProcessResult& r, const std::string& text) {
    return r.output.find(text) != std::string::npos;
}

int count(const std::string& in, const std::string& text) {
    int n = 0;
    for (std::size_t at = in.find(text); at != std::string::npos; at = in.find(text, at + 1))
        ++n;
    return n;
}

#define REQUIRE_CONDITIONS(s)                                                                                \
    if (!(s).hasConditions)                                                                                  \
    SKIP("this nvc has no conditions, script runs without a design or plus arguments: " + (s).sb.nvc.exe)

} // namespace

TEST_CASE("plus arguments reach the design") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile(true);
    REQUIRE_CONDITIONS(s);

    const char* script = "run -all; quit -f";
    auto r = s.run(script, {"+FAST", "+acc", "+N=42", "work.p", "+S=a b", "+notimingchecks"});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(r, "fast\n"));
    CHECK(has(r, "n=42\n"));
    CHECK(has(r, "s=[a b]\n"));
    CHECK_FALSE(has(r, "option seen")); // these are vsim's own

    r = s.run(script, {"work.p", "+N=1", "+N=2"}); // the first one counts
    CHECK(has(r, "n=1\n"));
    CHECK_FALSE(has(r, "fast"));

    r = s.run(script, {"work.p", "+delay_mode_path", "+nospecify", "+N=nonsense"});
    CHECK(count(r.output, "+delay_mode_path") == 1);
    CHECK(count(r.output, "** Warning: ") >= 1);
}

TEST_CASE("when runs commands when a condition becomes true") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);

    s.sb.write("w.do",
               "when {/STATE = RUNNING} {puts \"running $now\"}\n"
               "when -label ten {/q = 16#0A} {puts \"ten $now [examine -radix unsigned /q]\"; stop}\n"
               "when {/en = 1 and /b = 1} {puts \"en $now\"; nowhen gone}\n"
               "when -label gone {/i = 43} {puts never}\n"
               "when {/clk'event and /clk = 1 and /q = 8'h3} {puts \"three $now\"}\n"
               "run 300 ns\nputs \"at $now\"\nrun -continue\nputs \"end $now\"\n"
               "nowhen ten\nputs [llength [when]]\nnowhen *\nputs \"[llength [when]] left\"\nquit -f\n");
    const auto r = s.run("w.do");
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(r, "running 42000000\n"));
    CHECK(has(r, "en 42000000\n"));
    CHECK(has(r, "ten 95000000 10\n"));
    CHECK(has(r, "at 95000000\n"));
    CHECK(has(r, "end 300000000\n")); // run -continue: the rest of the 300 ns
    CHECK(has(r, "three 35000000\n"));
    CHECK(has(r, "3\n0 left\n"));
    CHECK_FALSE(has(r, "never"));
}

TEST_CASE("wrong conditions are errors and change nothing") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    for (const char* bad :
         {"when", "when {/nope = 1} {puts x}", "when {/q = 0010} {puts x}", "when {/q = 16#FFF} {puts x}",
          "when {/state = NOSUCH} {puts x}", "when {/clk = } {puts x}", "when -label", "when -foo {/clk = 1}",
          "when {/clk = 1} {puts x} more", "nowhen nothere", "bp t.vhd 5 -cond", "bp t.vhd 5 -hits x",
          "bp t.vhd 5 -cond {/nope = 1}", "bp t.vhd 5 -foo 1"}) {
        const std::string text = bad;
        const auto r = s.run("if {[catch {" + text + "} m]} {puts \"E: $m\"} else {puts \"R: $m\"}; puts " +
                             "\"[llength [when]] [llength [bp]]\"; quit -f");
        INFO(text << "\n" << r.output);
        CHECK(r.exitCode == 0);
        CHECK(has(r, text == "when" ? "R: " : "E: "));
        CHECK(has(r, "0 0\n"));
    }
}

TEST_CASE("bp stops on a condition or after a number of hits") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    auto r =
        s.run("bp t.vhd 5 {puts \"hit $now [examine /uut/reg/total]\"; run} -cond {total > 2 and total < 5}; "
              "run 80 ns; puts \"end $now\"; quit -f");
    INFO(r.output);
    CHECK(count(r.output, "hit ") == 2);
    CHECK(has(r, "hit 35000000 3\n"));
    CHECK(has(r, "hit 45000000 4\n"));
    CHECK(has(r, "end 80000000\n"));

    r = s.run("onbreak {resume}; bp t.vhd 5 -hits 3; run 80 ns; puts \"at $now\"; quit -f");
    INFO(r.output);
    CHECK(has(r, "at 25000000\n"));
}

TEST_CASE("run -continue and step in a script") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    const auto r = s.run("onbreak {resume}; bp t.vhd 5; run 20 ns; puts \"a $now\"; step -over; puts \"b "
                         "[examine /uut/reg/total]\"; "
                         "run -continue; puts \"c $now\"; run -continue; puts \"d $now\"; quit -f");
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(r, "a 5000000\n"));
    CHECK(has(r, "b 1\n"));
    CHECK(has(r, "c 15000000\n"));
    CHECK(has(r, "d 20000000\n"));
}

TEST_CASE("onbreak decides what a script does after a break") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    const std::string loop = "when {/q = 3}; run 100 ns; puts \"next $now\"; quit -code 6";
    SECTION("with resume the script goes on") {
        const auto r = s.run("onbreak {puts \"broke $now\"; resume}; " + loop);
        INFO(r.output);
        CHECK(has(r, "broke 25000000\n"));
        CHECK(has(r, "next 25000000\n"));
        CHECK(r.exitCode == 6);
    }
    SECTION("without resume the rest of the script is skipped") {
        const auto r = s.run("onbreak {puts \"broke $now\"}; " + loop);
        INFO(r.output);
        CHECK(has(r, "broke 25000000\n"));
        CHECK_FALSE(has(r, "next "));
    }
    SECTION("without onbreak the script goes on, as before") {
        CHECK(has(s.run(loop), "next 25000000\n"));
    }
    SECTION("abort ends the scripts around it as well") {
        s.sb.write("inner.do", "onbreak {abort}\nwhen {/q = 2}\nrun 100 ns\nputs inner_never\n");
        const auto r = s.run("do inner.do; puts outer_never");
        INFO(r.output);
        CHECK_FALSE(has(r, "inner_never\n"));
        CHECK_FALSE(has(r, "outer_never\n"));
    }
    SECTION("a process stopped at a line, in a loop") {
        const auto r =
            s.run("onbreak {resume}; bp t.vhd 5; foreach i {1 2 3} {run 10 ns}; puts \"next $now\"; "
                  "bd all; quit -f");
        INFO(r.output);
        CHECK(r.exitCode == 0);
        CHECK(count(r.output, "next 5000000\n") == 1);
    }
}

TEST_CASE("onerror decides what a script does after an error") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    auto r = s.run("onerror {puts bad; resume}; nosuch 1; puts after; quit -f");
    INFO(r.output);
    CHECK(has(r, "bad\n"));
    CHECK(has(r, "after\n"));
    CHECK(r.exitCode == 0);
    r = s.run("onerror {puts bad; quit -code 4}; nosuch 1; puts after");
    CHECK(r.exitCode == 4);
    CHECK_FALSE(has(r, "after\n"));
    r = s.run("onerror {puts bad}; nosuch 1; puts after");
    CHECK(has(r, "bad\n"));
    CHECK_FALSE(has(r, "after\n"));
    CHECK(s.run("nosuch 1; puts after").exitCode != 0); // no onerror: as before
}

TEST_CASE("transcript switches the echo and the file") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    const auto text = [&s](const char* name) {
        std::ifstream in(s.sb.dir / name, std::ios::binary);
        std::stringstream t;
        t << in.rdbuf();
        return t.str();
    };
    auto r =
        s.run("transcript on; run 1 ns; transcript off; run 2 ns; puts one; transcript file x.log; puts two; "
              "transcript file y.log; puts three; transcript file {}; puts four; quit -f");
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(r, "# run 1 ns\n"));
    CHECK_FALSE(has(r, "# run 2 ns\n"));
    CHECK(has(r, "one\ntwo\nthree\nfour\n"));
    CHECK_FALSE(has(r, "@@lvd"));
    CHECK(text("x.log") == "two\n");
    CHECK(text("y.log") == "three\n");
    // the name is not in the script itself: vsim cannot know in time
    r = s.run("set c transcript; if {[catch {$c file z.log} m]} {puts \"E: $m\"}; quit -f");
    INFO(r.output);
    CHECK(has(r, "E: transcript file: "));
    CHECK(has(s.run("transcript file nodir/x.log; quit -f"), "transcript file: cannot write"));
}

TEST_CASE("radix define shows values as names") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    const auto r =
        s.run("radix define st {0 \"ZERO\", 8'h02 TWO, 8'b000001?? \"FOUR UP\", -default hex}; "
              "run 1 ns; puts \"0 [examine -radix st /q]\"; run 20 ns; puts \"1 [examine -radix st /q]\"; "
              "run 30 ns; puts \"2 [examine -radix st /q]\"; run 40 ns; puts \"3 [examine -radix st /q]\"; "
              "puts \"4 [radix names]\"; radix delete st; "
              "foreach c {{examine -radix st /q} {radix define hex {1 A}} {radix define z {}} "
              "{radix define z {1}} {radix delete z}} {if {[catch $c m]} {puts \"E: $m\"}}; quit -f");
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(r, "0 ZERO\n"));
    CHECK(has(r, "1 TWO\n"));
    CHECK(has(r, "2 FOUR UP\n"));
    CHECK((has(r, "3 09\n") || has(r, "3 0x09\n") || has(r, "3 X\"09\"\n")));
    CHECK(has(r, "4 st\n"));
    CHECK(count(r.output, "E: ") == 5);
}

TEST_CASE("find options, slices and records") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    auto r = s.run(
        "puts \"a [lsort [find signals /*]]\"; puts \"b [lsort [find signals -r -in /*]]\"; "
        "puts \"c [lsort [find signals -recursive -out /*]]\"; puts \"d [find instances /*] [lsort [find "
        "signals [find instances /u*]/*]]\"; "
        "puts \"e [find signals /nothere*]\"; run 60 ns; puts \"f [examine /q(3 downto 0)]\"; "
        "puts \"g [examine {/q[2:0]}]\"; foreach c {{find} {find foo *} {find signals} "
        "{find signals -foo *} {examine /q(9 downto 0)}} {if {[catch $c m]} {puts \"E: $m\"}}; quit -f");
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(r, "a /b /clk /en /i /q /state\n"));
    CHECK(has(r, "b /uut/clk\n"));
    CHECK(has(r, "c /uut/q\n"));
    CHECK(has(r, "d /uut /uut/c /uut/clk /uut/q\n"));
    CHECK(has(r, "e \n"));
    CHECK(has(r, "f \"0110\"\n"));
    CHECK(has(r, "g \"110\"\n"));
    CHECK(count(r.output, "E: ") == 5);

    r = s.run("puts \"r [examine /r]\"; puts \"x [examine -hex /R]\"; puts \"y [examine /r.b.y]\"; quit -f",
              {"rt"});
    INFO(r.output);
    CHECK(has(r, "r (a => \"0110\", b => (x => '1', y => 7))\n"));
}

TEST_CASE("the tools in a script") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    s.sb.write("bad.vhd", "entity x is broken\n");
    // no design on the command line
    const auto r =
        s.run("vlib work2; vcom -2008 -work work2 t.vhd; vmap w2 work2; "
              "foreach c {{vcom bad.vhd} {vcom gone.vhd} {examine /q} {when {/q = 1}} {nowhen all}} "
              "{if {[catch $c m]} {puts \"E: $m\"}}; "
              "vsim -t ps work2.tb; run 42 ns; puts \"state $now [examine /state]\"; quit -code 5",
              {});
    INFO(r.output);
    CHECK(r.exitCode == 5);
    CHECK(fs::is_directory(s.sb.dir / "work2"));
    CHECK(count(r.output, "E: vcom failed (exit code 1)\n") == 2);
    for (const char* c : {"examine", "when", "nowhen"})
        CHECK(has(r, std::string("E: ") + c + ": no design is loaded"));
    CHECK(has(r, "state 42000000 "));
    // an error that is not caught ends the script
    const auto bad = s.run("vcom bad.vhd; puts never", {});
    CHECK(bad.exitCode != 0);
    CHECK_FALSE(has(bad, "never\n"));
}

TEST_CASE("vsim in a script loads one design after the other") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile(true);
    REQUIRE_CONDITIONS(s);
    auto r =
        s.run("foreach n {1 42} {vsim work.p +N=$n {+S=x y}; run -all}; quit -sim; "
              "if {[catch {run 1 ns} m]} {puts \"E: $m\"}; vsim -wlf w.wlf work.tb; "
              "when {/q = 3} {puts \"three $now\"}; bp t.vhd 5 -hits 2 {puts \"line $now\"; run}; run 40 ns; "
              "puts \"end $now [examine /q(1 downto 0)]\"; quit -f",
              {});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(r, "n=1\n"));
    CHECK(has(r, "n=42\n"));
    CHECK(count(r.output, "s=[x y]\n") == 2);
    CHECK(has(r, "E: "));
    CHECK(has(r, "three 25000000\n"));
    CHECK(has(r, "line 15000000\n"));
    CHECK(has(r, "end 40000000 \"00\"\n"));
    CHECK(fs::exists(s.sb.dir / "w.fst"));

    // $stop is a break for a design loaded by the script
    r = s.run("vsim work.stops; onbreak {puts \"stopped $now [examine -radix decimal /n]\"; resume}; run "
              "-all; run -all; "
              "puts \"end $now\"; quit -f",
              {});
    INFO(r.output);
    CHECK(has(r, "stopped 20000000 1\n"));
    CHECK(has(r, "end 30000000\n"));

    r = s.run("vsim work.nothere; puts never", {});
    INFO(r.output);
    CHECK(r.exitCode != 0);
    CHECK_FALSE(has(r, "never\n"));
    CHECK(has(s.run("vsim work.nothere", {}), "vsim: the design could not be loaded"));
}

TEST_CASE("vopt gives the top level another name") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile(true);
    REQUIRE_CONDITIONS(s);
    auto r = s.sb.run("vopt", {"+acc", "work.tb", "-o", "tb_opt"});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(s.run("run 42 ns; puts \"at $now\"; quit -f", {"tb_opt"}), "at 42000000\n"));
    CHECK(has(s.run("vopt work.p -o popt; vsim popt +FAST; run -all; quit -f", {}), "fast\n"));
    CHECK(s.sb.run("vopt", {"-o", "x"}).exitCode != 0);
    CHECK(s.run("quit -f", {"not_there_opt"}).exitCode != 0);
}

TEST_CASE("a script can leave the design in the commands of a condition") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    // of a design loaded by the script, and of the one on the command line; the clock never ends by itself
    for (const bool loaded : {true, false}) {
        CAPTURE(loaded);
        const std::string load = loaded ? "vsim -wlf w.wlf work.tb; " : "";
        const std::vector<std::string> design =
            loaded ? std::vector<std::string>{} : std::vector<std::string>{"-wlf", "w.wlf", "work.tb"};
        fs::remove(s.sb.dir / "w.fst");
        auto r = s.run(load + "when {/state = ERR} {puts leave; quit -code 5}; run -all; puts never", design);
        INFO(r.output);
        CHECK(r.exitCode == 5);
        CHECK(has(r, "leave\n"));
        CHECK_FALSE(has(r, "never\n"));
        CHECK(fs::exists(s.sb.dir / "w.fst"));

        r = s.run(load + "when {/state = ERR} {quit -sim}; run -all; puts after; "
                         "if {[catch {run 1 ns} m]} {puts \"E: $m\"}; quit -code 6",
                  design);
        INFO(r.output);
        CHECK(r.exitCode == 6);
        CHECK(has(r, "after\n"));
        CHECK(has(r, "E: run: no design is loaded"));

        r = s.run(load + "when {/state = ERR} {vsim work.rt; run 1 ns}; run -all; run 3 ns; "
                         "puts \"at $now [examine /rs]\"; quit -code 7",
                  design);
        INFO(r.output);
        CHECK(r.exitCode == 7);
        CHECK(has(r, "at 4000000 '1'\n"));
    }
}

TEST_CASE("an error stays an error after the onerror commands") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    auto r = s.run("onerror {puts bad; abort}; nosuch 1; puts after");
    INFO(r.output);
    CHECK(r.exitCode != 0);
    CHECK_FALSE(has(r, "after\n"));

    // once, also through the script around it, and abort ends that one as well
    s.sb.write("inner.do", "nosuch 1\nputs never\n");
    for (const char* end : {"", "; abort"}) {
        r = s.run(std::string("onerror {puts bad") + end + "}; do inner.do; puts never");
        INFO(r.output);
        CHECK(r.exitCode != 0);
        CHECK(count(r.output, "bad\n") == 1);
        CHECK_FALSE(has(r, "never\n"));
    }
    s.sb.write("own.do", "onerror {puts own; abort}\nnosuch 1\n");
    r = s.run("onerror {resume}; do own.do; puts never");
    CHECK(r.exitCode != 0);
    CHECK_FALSE(has(r, "never\n"));

    // while a process is stopped
    r = s.run("onbreak {resume}; onerror {puts bad}; bp t.vhd 5; run 100 ns; nosuch 1; puts never");
    INFO(r.output);
    CHECK(r.exitCode != 0);
    CHECK(count(r.output, "bad\n") == 1);
}

TEST_CASE("a stop inside catch does not hide what follows") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    const std::string stop = "onbreak {resume}; bp t.vhd 5; catch {run 100 ns}; ";
    auto r = s.run(stop + "puts on; nosuch 1; quit -code 5");
    INFO(r.output);
    CHECK(has(r, "on\n"));
    CHECK(r.exitCode == 1);
    CHECK(s.run(stop + "quit -code 5").exitCode == 5);
    r = s.run("onerror {puts bad; quit -code 4}; " + stop + "nosuch 1; quit -code 5");
    INFO(r.output);
    CHECK(count(r.output, "bad\n") == 1);
    CHECK(r.exitCode == 4);
}

TEST_CASE("an error in the commands of a condition is in the exit status") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    const std::string when = "when {/state = ERR} {nosuch 1}; run 100 ns; puts \"at $now\"";
    auto r = s.run(when + "; quit -f");
    INFO(r.output);
    CHECK(r.exitCode == 1);
    CHECK(has(r, "at 62000000\n"));
    CHECK(s.run(when).exitCode != 0);
    CHECK(s.run(when + "; quit -code 0").exitCode == 0);
    CHECK(s.run("vsim work.tb; " + when + "; quit -f", {}).exitCode == 1);
}

TEST_CASE("conditions on objects in generates, and values that never fit") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    s.compileMore();
    for (const char* good :
         {"/g(0)/en = z", "/g(1)/n = 16#0A", "/g(0)/u/local = Z", "/g(0)/u/\\Odd\\ = z", "/en = z", "/en = Z",
          "/v = 255", "/v = 11111111", "/neg = -2", "/int = 7", "/g(0)/en=z and /g(1)/en/='0'"}) {
        const std::string text = good;
        const auto r = s.run("when {" + text + "} {puts \"hit $now\"}; run 20 ns; quit -f", {"work.cond"});
        INFO(text << "\n" << r.output);
        CHECK(r.exitCode == 0);
        CHECK(count(r.output, "hit 10000000\n") == 1);
        CHECK_FALSE(has(r, "is true now")); // `z` is the value, not the signal /z
    }
    for (const char* bad : {"/v = 300", "/v = -1", "/v = 7.5", "/neg = 200", "/neg = -129", "/en = 2",
                            "/en = 0.5", "/bt = z", "/int = 7.5", "/boo = 2", "/g(0)/en = 2"}) {
        const std::string text = bad;
        const auto r = s.run("when {" + text + "} {puts x}; puts never", {"work.cond"});
        INFO(text << "\n" << r.output);
        CHECK(r.exitCode != 0);
        CHECK(has(r, "can never be a value of"));
        CHECK_FALSE(has(r, "never\n"));
    }
}

TEST_CASE("conditions on Verilog names with special characters") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    s.sb.write("e.v", "module esc; reg [7:0] \\a+b ; reg [7:0] \\c-d ; reg [7:0] n, N;\n"
                      "initial begin \\a+b = 0; \\c-d = 0; n = 0; N = 0;\n"
                      "#10 \\a+b = 8'h1f; \\c-d = 8'h2e; n = 8'h30; N = 8'h31; end endmodule\n");
    REQUIRE(s.sb.run("vlog", {"e.v"}).exitCode == 0);
    for (const char* good : {"/\\a+b == 16#1F", "/\\a+b = 31", "/\\a+b == 16#1F and /\\c-d == 16#2E"}) {
        const std::string text = good;
        const auto r = s.run("when {" + text + "} {puts \"hit $now\"}; run 20 ns; quit -f", {"work.esc"});
        INFO(text << "\n" << r.output);
        CHECK(r.exitCode == 0);
        CHECK(count(r.output, "hit 10\n") == 1);
    }
    const auto r =
        s.run("run 20 ns; puts \"[examine /n] [examine /N] [find signals /N]\"; quit -f", {"work.esc"});
    INFO(r.output);
    if (!has(r, "/N\n"))
        SKIP("this nvc gives n and N one path: " + s.sb.nvc.exe);
    CHECK(has(r, "00110000 00110001 /N\n"));
}

TEST_CASE("what the design prints is never a command") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    s.compileMore();
    for (const bool loaded : {true, false}) {
        CAPTURE(loaded);
        const std::string script = "run 10 ns; transcript file x.log; puts [info exists env(LVDSIM_KEY)]"
                                   "[info exists env(LVDSIM_LINK)]; quit -f";
        const auto r = loaded ? s.run("vsim work.talk; " + script, {}) : s.run(script, {"work.talk"});
        INFO(r.output);
        CHECK(r.exitCode == 0);
        CHECK(has(r, "@@lvdcall e3B1"));
        CHECK(has(r, "@@lvd transcript file evil.log"));
        CHECK_FALSE(has(r, "EVALUATED"));
        CHECK_FALSE(fs::exists(s.sb.dir / "evil.log"));
        CHECK(has(r, "00\n"));
    }
}

TEST_CASE("another program that connects first does not stop vsim in a script") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    s.sb.write("intruder.do", R"(rename socket realSocket
proc socket {args} {
    set s [realSocket {*}$args]
    if {[lindex $args 0] eq "-server"} {
        foreach text {{} wrong} {
            set c [realSocket 127.0.0.1 [lindex [fconfigure $s -sockname] 2]]
            lappend ::connections $c
            if {$text ne {}} { puts $c $text; flush $c }
        }
    }
    return $s
}
vsim work.tb
run 42 ns
puts "at $now [llength $connections]"
quit -f
)");
    const auto r = s.run("intruder.do", {});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(r, "at 42000000 2\n"));
}

TEST_CASE("arguments of the tools in a script arrive as they are") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile(true);
    REQUIRE_CONDITIONS(s);
    s.sb.write("in.txt", "");
    const auto r =
        s.run("vsim work.p +S=x -gX=<y; run -all; "
              "foreach f {<in.txt >out.txt |more} {if {[catch {vcom $f} m]} {puts \"E: $m\"}}; quit -f",
              {});
    INFO(r.output);
    CHECK_FALSE(fs::exists(s.sb.dir / "out.txt"));
    CHECK(has(r, "<in.txt"));
    CHECK(has(r, ">out.txt"));
    CHECK(has(r, "|more"));
}

TEST_CASE("blank lines of a loaded design are kept") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    s.compileMore();
    const auto r = s.run("vsim work.blank; run -all; quit -f", {});
    INFO(r.output);
    CHECK(has(r, "a\n\nb\n\n\nc\n"));
}

TEST_CASE("a design that a script loads prints like one on the command line") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    s.sb.write("w.sv",
               "`timescale 1ns/1ns\nmodule w; integer n; initial begin n = 0; #1 $display(\"a\"); "
               "$display(\"\"); $write(\"part\"); "
               "#1 n = 1; $write(\" of\"); #1 $display(\" a line\"); $display(\"\\n\"); $write(\"tail\"); "
               "end endmodule\n");
    REQUIRE(s.sb.run("vlog", {"-sv", "w.sv"}).exitCode == 0);
    const std::string script =
        "puts one; when {/n = 1} {puts <when>}; run 1 ns; puts <1>; run 1 ns; puts {}; "
        "transcript file log.txt; run 1 ns; puts <3>; transcript file {}; puts end; quit -f";
    const auto log = [&s] {
        std::ifstream in(s.sb.dir / "log.txt", std::ios::binary);
        std::stringstream t;
        t << in.rdbuf();
        return t.str();
    };
    const auto here = s.run(script, {"work.w"});
    INFO(here.output);
    if (!has(here, "a\n\npart<1>\n"))
        SKIP("this nvc does not keep the order of its output: " + s.sb.nvc.exe);
    CHECK(has(here, "a\n\npart<1>\n of<when>\n\n a line\n\n\ntail<3>\nend\n"));
    CHECK(log() == " a line\n\n\ntail<3>\n");
    const auto loaded = s.run("vsim work.w; " + script, {});
    INFO(loaded.output);
    CHECK(loaded.output == here.output);
    CHECK(log() == " a line\n\n\ntail<3>\n");
}

namespace {

// Starts lvdsim-cli vsim and ends that one process from outside.
void killVsim(const Sandbox& sb, const std::string& script, const std::function<bool()>& ready) {
    const std::vector<std::pair<std::string, std::string>> env = {{"LVDSIM_NVC", sb.nvc.exe},
                                                                  {"LVDSIM_NVC_LIBDIR", sb.nvc.libDir},
                                                                  {"LVDSIM_NVC_DLLDIR", sb.nvc.dllDir}};
    const auto wait = [&ready] {
        for (int i = 0; i < 600 && !ready(); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
    };
#ifdef _WIN32
    for (const auto& [k, v] : env)
        SetEnvironmentVariableA(k.c_str(), v.empty() ? nullptr : v.c_str());
    std::string command = std::string("\"") + LVD_CLI_EXE + "\" vsim -c -do " + script;
    STARTUPINFOA si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    REQUIRE(CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                           sb.dir.string().c_str(), &si, &pi));
    wait();
    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, 10000);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
#else
    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (pid == 0) {
        for (const auto& [k, v] : env)
            setenv(k.c_str(), v.c_str(), 1);
        if (chdir(sb.dir.c_str()) != 0)
            _exit(1);
        execl(LVD_CLI_EXE, LVD_CLI_EXE, "vsim", "-c", "-do", script.c_str(), static_cast<char*>(nullptr));
        _exit(1);
    }
    wait();
    ::kill(pid, SIGKILL);
    waitpid(pid, nullptr, 0);
#endif
}

bool isRunning(long pid) {
#ifdef _WIN32
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (h == nullptr)
        return false;
    const bool running = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return running;
#elif defined(__APPLE__)
    return ::kill(static_cast<pid_t>(pid), 0) == 0;
#else
    std::ifstream stat("/proc/" + std::to_string(pid) + "/stat");
    std::string text;
    std::getline(stat, text);
    const std::size_t end = text.rfind(')');
    return end != std::string::npos && text.compare(end, 3, ") Z") != 0;
#endif
}

} // namespace

TEST_CASE("no simulator goes on when vsim is ended from outside") {
    Scripts s;
    REQUIRE_NVC(s.sb);
    s.compile();
    REQUIRE_CONDITIONS(s);
    s.sb.write("two.do", "vsim work.tb\nset f [open pids.txt w]\n"
                         "puts $f \"[pid] [::lvd::remoteCall pid] end\"\nclose $f\nrun -all\n");
    long outer = 0, inner = 0;
    killVsim(s.sb, "two.do", [&] {
        std::ifstream in(s.sb.dir / "pids.txt");
        std::string end;
        return static_cast<bool>(in >> outer >> inner >> end) && end == "end" && isRunning(inner);
    });
    REQUIRE(outer > 0);
    REQUIRE(inner > 0);
    for (int i = 0; i < 100 && (isRunning(outer) || isRunning(inner)); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK_FALSE(isRunning(outer));
    CHECK_FALSE(isRunning(inner));
}

TEST_CASE("names with the top level in front and names without the first slash") {
    Sandbox sb;
    REQUIRE_NVC(sb);
    sb.write("t.vhd", R"(
entity sub is port (i : in bit); end;
architecture a of sub is signal s : integer := 4; begin end;
entity tb is end;
architecture a of tb is
  type rec is record a, b : integer; end record;
  signal cnt : integer := 7;
  signal bits : bit_vector(3 downto 0) := "1010";
  signal r : rec := (1, 2);
  signal go : bit;
begin
  u : entity work.sub port map (go);
end;
)");
    REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
    REQUIRE(sb.run("vcom", {"-2008", "t.vhd"}).exitCode == 0);
    sb.write("n.do", R"(
run 1 ns
foreach n {/tb/cnt tb/cnt cnt /cnt /TB/CNT /tb/u/s u/s /tb/bits(3) /tb/r.b} { puts "$n=[examine $n]" }
puts "slice=[examine /tb/bits(3 downto 2)] hex=[examine -hex /tb/bits]"
foreach n {/tb/nothing /other/cnt tb.cnt} { puts "$n:[catch {examine $n} m] $m" }
force -deposit /tb/cnt 9; run 1 ns; puts "forced=[examine /cnt]"
force -freeze u/s 5; run 1 ns; puts "sub=[examine /u/s]"; noforce /tb/u/s
puts "path=[dict get [describe /tb/u/s] path]"
puts "find=[find signals /tb/c*] [find signals cnt] [find instances /tb/*] [find signals -in /tb/u/*]"
puts "level=[lsort [find signals /tb/*]]"
quit -f
)");
    auto r = sb.run("vsim", {"-c", "-do", "n.do", "work.tb"});
    std::erase(r.output, '\r');
    INFO(r.output);
    REQUIRE(r.exitCode == 0);
    if (r.output.find("cannot find name '/tb/cnt'") != std::string::npos)
        SKIP("this nvc knows names below the top level only");
    for (const char* line :
         {"/tb/cnt=7\n", "tb/cnt=7\n", "\ncnt=7\n", "/TB/CNT=7\n", "/tb/u/s=4\n", "\nu/s=4\n",
          "/tb/bits(3)='1'\n", "/tb/r.b=2\n", "slice=\"10\" hex=A\n",
          "/tb/nothing:1 cannot find name '/tb/nothing'\n", "/other/cnt:1 cannot find name '/other/cnt'\n",
          "tb.cnt:1 cannot find name", "forced=9\n", "sub=5\n", "path=/u/s\n", "find=/cnt /cnt /u /u/i\n"}) {
        INFO(line);
        CHECK(r.output.find(line) != std::string::npos);
    }
    CHECK(r.output.find("level=/bits /cnt /go /r") != std::string::npos);
    CHECK(r.output.find("/u/s", r.output.find("level=")) == std::string::npos);
}
