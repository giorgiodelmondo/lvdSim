// SPDX-License-Identifier: GPL-3.0-or-later
// End to end: log, nolog and the commands of the windows choose which signals a waveform holds.
#include "integration_sandbox.hpp"

#include <lvdwave/live_reader.hpp>
#include <lvdwave/vcd_loader.hpp>

#include <algorithm>
#include <set>

namespace {

const char* kDesign = R"(library ieee; use ieee.std_logic_1164.all;
entity sub is port (clk : in std_logic; q : out std_logic_vector(3 downto 0)); end;
architecture a of sub is signal cnt : natural := 0; begin
 process (clk) begin if rising_edge(clk) then cnt <= cnt + 1; end if; end process;
 q <= "0011" when cnt mod 2 = 0 else "0100"; end;
library ieee; use ieee.std_logic_1164.all;
entity tb is end;
architecture a of tb is
 type rec is record a : std_logic; b : std_logic_vector(1 downto 0); end record;
 signal clk, other : std_logic := '0';
 signal r : rec := ('0', "00");
 signal q : std_logic_vector(3 downto 0);
begin
 clk <= not clk after 5 ns; other <= clk; r.a <= clk;
 u : entity work.sub port map (clk, q);
end;
)";

using Names = std::set<std::string>;

struct Logs {
    Sandbox sb;
    bool hasLog = false;

    void prepare() {
        sb.write("k.tcl", "puts \"have [info commands nolog]\"\n");
        hasLog = sb.nvcRun({"--do", "k.tcl"}).output.find("have nolog") != std::string::npos;
        REQUIRE(sb.run("vlib", {"work"}).exitCode == 0);
        sb.write("t.vhd", kDesign);
        const auto c = sb.run("vcom", {"-2008", "t.vhd"});
        INFO(c.output);
        REQUIRE(c.exitCode == 0);
    }
    ProcessResult run(const std::string& script, std::vector<std::string> options = {}) const {
        return runScript(script + "; quit -f", std::move(options));
    }
    ProcessResult runScript(const std::string& script, std::vector<std::string> options) const {
        std::vector<std::string> args{"-c", "-do", script};
        args.insert(args.end(), options.begin(), options.end());
        args.emplace_back("work.tb");
        // Its own folder for temporary files: on Windows the FST writer can lose one to another nvc that
        // starts at the same time.
        const std::string temporary = sb.dir.string();
        ProcessResult r = sb.run("vsim", args, {{"TMP", temporary}, {"TEMP", temporary}});
        std::erase(r.output, '\r');
        return r;
    }
    std::string path(const char* file) const { return (sb.dir / file).string(); }

    /// The signals of the waveform file a script gives.
    Names inFile(const std::string& script, std::vector<std::string> options = {}) const {
        options.insert(options.end(), {"-lvdwave", "x.fst"});
        const ProcessResult r = run(script, options);
        INFO(script << "\n" << r.output);
        REQUIRE(r.exitCode == 0);
        const auto loaded = lvd::wave::loadWaveFile(path("x.fst"));
        REQUIRE(loaded.ok());
        const lvd::wave::WaveStore& store = loaded.value();
        Names out;
        for (lvd::wave::SignalId i = 0; i < store.signalCount(); ++i)
            if (store.signal(i).changeCount() > 0)
                out.insert(store.pathOf(i));
        return out;
    }
};

bool has(const ProcessResult& r, std::string_view text) {
    return r.output.find(text) != std::string::npos;
}

const Names kAll = {"tb.clk",    "tb.other", "tb.r.a",      "tb.r.b[1:0]",
                    "tb.q[3:0]", "tb.u.clk", "tb.u.q[3:0]", "tb.u.cnt"};

} // namespace

#define REQUIRE_LOG(l)                                                                                       \
    REQUIRE_NVC((l).sb);                                                                                     \
    (l).prepare();                                                                                           \
    if (!(l).hasLog)                                                                                         \
    SKIP("this nvc has no log command")

TEST_CASE("log and nolog choose what a waveform file holds") {
    Logs l;
    REQUIRE_LOG(l);
    // A script without them records everything, also with add wave.
    CHECK(l.inFile("run 20 ns") == kAll);
    CHECK(l.inFile("add wave /tb/clk; add list /tb/q; run 20 ns") == kAll);
    CHECK(l.inFile("log -r /*; run 20 ns") == kAll);
    CHECK(l.inFile("add log -r /*; run 20 ns") == kAll);
    // The first log makes the choice; the ports of a signal come with it.
    CHECK(l.inFile("log /tb/clk; run 20 ns") == Names{"tb.clk", "tb.u.clk"});
    CHECK(l.inFile("log /tb/clk; log /tb/r; run 20 ns") ==
          Names{"tb.clk", "tb.u.clk", "tb.r.a", "tb.r.b[1:0]"});
    CHECK(l.inFile("log /tb/u/cnt; add wave /tb/other; run 20 ns") == Names{"tb.u.cnt", "tb.other"});
    CHECK(l.inFile("nolog -r /tb/u/*; run 20 ns") == Names{"tb.other", "tb.q[3:0]", "tb.r.a", "tb.r.b[1:0]"});
    // Nothing from the start, then what is asked for.
    CHECK(l.inFile("add wave -expr {u/cnt > 1}; run 20 ns", {"-lvdlog", "none"}) == Names{"tb.u.cnt"});
    CHECK(l.inFile("run 20 ns", {"-lvdlog", "all"}) == kAll);
}

TEST_CASE("the options of log") {
    Logs l;
    REQUIRE_LOG(l);
    const std::string script =
        "proc t {args} {if {[catch $args m]} {set m \"error $m\"}; puts \"<$args> $m;\"}\n"
        "t log -howmany -r /*\n"
        "t log -status\n"
        "t nolog -r /*\n"
        "t log -status\n"
        "t log -recursive -out /*; t log; nolog -all\n"
        "t log -in -internal -r -optcells /tb/u/*; t log; nolog -all\n"
        "t log TB/U/CNT {/tb/q[3:0]}; t log; nolog -all\n"
        "t log /tb/nosuch\n"
        "t log -foo /tb/clk\n"
        "t nolog\n"
        "t log -status\n";
    l.sb.write("o.do", script + "quit -f\n");
    ProcessResult r = l.runScript("o.do", {"-lvdwave", "x.fst"});
    INFO(r.output);
    CHECK(has(r, "<log -howmany -r /*> 8;"));
    CHECK(has(r, "<log -status> all;"));
    CHECK(has(r, "<nolog -r /*> ;"));
    CHECK(has(r, "<log -recursive -out /*> ;"));
    CHECK(has(r, "<log> /u/q;"));
    CHECK(has(r, "<log> /clk /u/cnt /u/clk;"));
    CHECK(has(r, "<log> /q /u/cnt;"));
    CHECK(has(r, "log: no signal in the waveform matches /tb/nosuch"));
    CHECK(has(r, "error log: unknown option -foo"));
    CHECK(has(r, "error usage: nolog"));
    CHECK(has(r, "<log -status> none;"));

    // Without a waveform a script goes on, with one note.
    r = l.run("log -r /*; log -r /*; run 1 ns; puts alive");
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(r, "alive"));
    CHECK(has(r, "no waveform is written"));
    CHECK(r.output.find("no waveform is written") == r.output.rfind("no waveform is written"));
}

TEST_CASE("the signals of a waveform file are fixed by the first run, those of a stream are not") {
    Logs l;
    REQUIRE_LOG(l);
    const auto r =
        l.run("log /tb/clk; run 20 ns; if {[catch {log /tb/other} m]} {puts \"E: $m\"}; log /tb/clk; "
              "puts alive",
              {"-lvdwave", "x.fst"});
    INFO(r.output);
    CHECK(has(r, "E: "));
    CHECK(has(r, "alive"));

    const auto s =
        l.run("log /tb/clk; run 20 ns; log /tb/other; nolog /tb/clk; run 20 ns", {"-lvdlive", "x.live"});
    INFO(s.output);
    CHECK(s.exitCode == 0);
    lvd::wave::LiveReader reader(l.path("x.live"));
    lvd::wave::WaveStore store;
    REQUIRE(reader.poll(store).ok());
    const auto signal = [&](const char* p) -> const lvd::wave::Signal& {
        const auto id = store.findSignal(p);
        REQUIRE(id != lvd::wave::kNoSignal);
        return store.signal(id);
    };
    constexpr lvd::wave::Time ns = 1000000;
    CHECK(signal("tb.clk").recordedAt(0));
    CHECK(signal("tb.clk").recordedAt(20 * ns));
    CHECK_FALSE(signal("tb.clk").recordedAt(30 * ns));
    CHECK_FALSE(signal("tb.other").recordedAt(10 * ns));
    CHECK(signal("tb.other").recordedAt(20 * ns));
    CHECK(signal("tb.other").recordedAt(40 * ns));
    CHECK_FALSE(signal("tb.u.cnt").recordedAt(1 * ns)); // the stream has begun with every signal
}

TEST_CASE("an nvc without log records everything and says so") {
    Logs l;
    REQUIRE_NVC(l.sb);
    l.prepare();
    if (l.hasLog)
        SKIP("this nvc has the log command");
    const auto r = l.run("log /tb/clk; run 20 ns; puts alive", {"-lvdwave", "x.fst"});
    INFO(r.output);
    CHECK(r.exitCode == 0);
    CHECK(has(r, "alive"));
    CHECK(has(r, "records every signal"));
    CHECK(l.inFile("log /tb/clk; run 20 ns") == kAll);
}
