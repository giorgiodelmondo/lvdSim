// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/view_commands.hpp>
#include <lvdwave/wave_commands.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace lvd::wave;
using Kind = ViewCommand::Kind;

namespace {

std::vector<ViewCommand> parsed(const std::string& line) {
    const auto r = parseViewCommand(parseTclList(line));
    INFO(line << ": " << (r.ok() ? "" : r.error()));
    REQUIRE(r.ok());
    return r.value();
}

std::string errorOf(const std::string& line) {
    const auto r = parseViewCommand(parseTclList(line));
    return r.ok() ? std::string() : r.error();
}

} // namespace

TEST_CASE("wave zoom commands") {
    CHECK(parsed("wave zoom full").front().kind == Kind::ZoomFull);
    CHECK(parsed("wave zoom last").front().kind == Kind::ZoomPrevious);
    CHECK(parsed("wave zoom next").front().kind == Kind::ZoomNext);
    CHECK(parsed("wave zoom cursors").front().kind == Kind::ZoomCursors);
    CHECK(parsed("wave zoom in").front().factor == 2.0);
    CHECK(parsed("wave zoom out 3.5").front().factor == 3.5);
    for (const char* line : {"wave zoom range 10ns {1.5 us}", "wave zoom range 10ns 1.5 us",
                             "wave -window .w zoom range 10ns \"1.5 us\"", "WaveRestoreZoom 10ns {1.5 us}"}) {
        const ViewCommand c = parsed(line).front();
        CHECK(c.kind == Kind::ZoomRange);
        CHECK(c.from == "10ns");
        CHECK(c.to == "1.5 us");
    }
    CHECK(errorOf("wave zoom range 10ns").find("start and an end") != std::string::npos);
    CHECK(errorOf("wave zoom sideways").find("not 'sideways'") != std::string::npos);
    CHECK(errorOf("wave zoom in 0").find("bad factor") != std::string::npos);
    CHECK(errorOf("wave zoom full now").find("unexpected 'now'") != std::string::npos);
    CHECK(errorOf("wave").find("zoom or cursor") != std::string::npos);
    CHECK(errorOf("wave zoom").find("takes full") != std::string::npos);
}

TEST_CASE("wave cursor commands") {
    const ViewCommand add = parsed("wave cursor add -time 40 ns -name {start of frame} -lock 1").front();
    CHECK(add.kind == Kind::CursorAdd);
    CHECK(add.time == "40 ns");
    CHECK(add.name == "start of frame");
    CHECK(add.lock == true);
    CHECK(!parsed("wave cursor add").front().time);
    CHECK(parsed("wave cursor active 2").front().cursor == "2");
    const ViewCommand conf = parsed("wave cursor configure 2 -lock off").front();
    CHECK(conf.kind == Kind::CursorConfigure);
    CHECK(conf.cursor == "2");
    CHECK(conf.lock == false);
    CHECK(parsed("wave cursor delete").front().cursor.empty());
    CHECK(parsed("wave cursor delete -all").front().kind == Kind::CursorDeleteAll);
    CHECK(parsed("wave cursor see -at 50 3").front().cursor == "3");
    CHECK(!errorOf("wave cursor active").empty());
    CHECK(!errorOf("wave cursor add 40ns").empty());
    CHECK(!errorOf("wave cursor add -time").empty());
    CHECK(!errorOf("wave cursor add -lock maybe").empty());
    CHECK(!errorOf("wave cursor jump").empty());

    const auto restore = parsed("WaveRestoreCursors {{Cursor 1} {100 ns} 0} {{Reset end} {25 ns} 1}");
    REQUIRE(restore.size() == 3);
    CHECK(restore[0].kind == Kind::CursorDeleteAll);
    CHECK(!restore[1].name);
    CHECK(restore[2].name == "Reset end");
    CHECK(restore[2].time == "25 ns");
    CHECK(restore[2].lock == true);
}

TEST_CASE("configure wave takes the columns and skips the rest") {
    const ViewCommand c =
        parsed("configure wave -namecolwidth 180 -justifyvalue left -signalnamewidth 1 -valuecolwidth 60")
            .front();
    CHECK(c.kind == Kind::Columns);
    CHECK(c.nameWidth == 180);
    CHECK(c.valueWidth == 60);
    CHECK(c.nameLevels == 1);
    CHECK(parsed("configure wave -timelineunits ns").empty());
    CHECK(!errorOf("configure wave -namecolwidth wide").empty());
    CHECK(!isViewCommand({"configure", "list"}));
    CHECK(!isViewCommand({}));
}

TEST_CASE("exactTime keeps whole store units") {
    CHECK(exactTime(1500, -12) == "1500 ps");
    CHECK(exactTime(7, -10) == "700 ps");
    CHECK(exactTime(3, -8) == "30 ns");
    CHECK(exactTime(2, 1) == "20 s");
    CHECK(exactTime(123456789012345.0, -15) == "123456789012345 fs");
}

TEST_CASE("the exported view reads back, also inside a format file") {
    ViewSetup s;
    s.cursors = {{40, "a {b}", true}, {90, "half {", false}};
    s.active = 1;
    s.range = {{10.4, 99.6}};
    s.nameWidth = 200;
    s.valueWidth = 90;
    WaveStore st;
    const ScopeId top = st.addScope(kRootScope, "t");
    st.addSignal(top, "x", SignalKind::Logic, 1);

    const std::string script = "add wave /x\n" + exportViewScript(s, -9) + "run 10 ns\nwave zoom askew\n";
    DisplayModel m;
    const ImportResult r = importDoScript(script, m, st);
    CHECK(r.rowsAdded == 1);
    CHECK(r.skipped == 1); // run
    REQUIRE(r.errors.size() == 1);
    CHECK(r.errors[0].find("askew") != std::string::npos);
    REQUIRE(r.view.size() == 7);
    CHECK(r.view[0].nameWidth == 200);
    CHECK(r.view[1].valueWidth == 90);
    CHECK(r.view[2].kind == Kind::CursorDeleteAll);
    CHECK(r.view[3].time == "40 ns");
    CHECK(r.view[3].name == "a {b}");
    CHECK(r.view[3].lock == true);
    CHECK(r.view[4].time == "90 ns");
    CHECK(r.view[4].name == "half "); // a brace without its partner would swallow the rest of the line
    CHECK(r.view[5].cursor == "2");
    CHECK(r.view[6].from == "10 ns");
    CHECK(r.view[6].to == "100 ns");
    CHECK(exportViewScript({}, -9) == "wave cursor delete -all\nwave zoom full\n");
}

TEST_CASE("patterns reach every top of a file") {
    WaveStore st;
    const ScopeId a = st.addScope(kRootScope, "a"), b = st.addScope(kRootScope, "b");
    st.addSignal(a, "x", SignalKind::Logic, 1);
    st.addSignal(b, "x", SignalKind::Logic, 1);
    st.addSignal(b, "y", SignalKind::Logic, 1);
    st.addSignal(kRootScope, "loose", SignalKind::Logic, 1);
    CHECK(expandWavePattern(st, "/x", false) == std::vector<std::string>{"a.x"}); // a name means one signal
    CHECK(expandWavePattern(st, "/y", false) == std::vector<std::string>{"b.y"});
    CHECK(expandWavePattern(st, "/b/x", false) == std::vector<std::string>{"b.x"});
    CHECK(expandWavePattern(st, "/*", true) == std::vector<std::string>{"a.x", "loose"});
    CHECK(expandWavePattern(st, "/b/*", false).size() == 2);
    CHECK(expandWavePattern(st, "/loose", false) == std::vector<std::string>{"loose"});
}
