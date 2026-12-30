// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/display_edit.hpp>
#include <lvdwave/wave_commands.hpp>

#include <catch2/catch_test_macros.hpp>
#include <memory>

using namespace lvd::wave;
using Words = std::vector<std::string>;

namespace {

// tb
//   clk, rst, data[2]  (signals)
//   dut
//     count, valid
//     core
//       state
WaveStore makeStore() {
    WaveStore st;
    const ScopeId tb = st.addScope(kRootScope, "tb");
    st.addSignal(tb, "clk", SignalKind::Logic, 1);
    st.addSignal(tb, "rst", SignalKind::Logic, 1);
    st.addSignal(tb, "data[0]", SignalKind::Logic, 1);
    st.addSignal(tb, "data[1]", SignalKind::Logic, 1);
    const ScopeId dut = st.addScope(tb, "dut");
    st.addSignal(dut, "count", SignalKind::Logic, 8);
    st.addSignal(dut, "valid", SignalKind::Logic, 1);
    const ScopeId core = st.addScope(dut, "core");
    st.addSignal(core, "state", SignalKind::String, 0);
    const ScopeId pkg = st.addScope(kRootScope, "some_pkg");
    st.addSignal(pkg, "pkgsig", SignalKind::Logic, 1);
    return st;
}

} // namespace

TEST_CASE("Tcl lists are split like Tcl does") {
    REQUIRE(parseTclList("a b c") == Words{"a", "b", "c"});
    REQUIRE(parseTclList("  a   {b c}  \"d e\"  ") == Words{"a", "b c", "d e"});
    REQUIRE(parseTclList("{a {nested b} c} x") == Words{"a {nested b} c", "x"});
    REQUIRE(parseTclList("a\\ b c") == Words{"a b", "c"});
    REQUIRE(parseTclList("\"q\\\"uote\" z") == Words{"q\"uote", "z"});
    REQUIRE(parseTclList("").empty());
    REQUIRE(parseTclList("{} x") == Words{"", "x"});
    REQUIRE(parseTclList("{unterminated brace").size() == 1); // does not crash
}

TEST_CASE("colours by name and by value") {
    REQUIRE(parseColor("red").value() == 0xff6060);
    REQUIRE(parseColor("Gray").value() == 0x909090);
    REQUIRE(parseColor("#10ff20").value() == 0x10ff20);
    REQUIRE_FALSE(parseColor("chartreuse").has_value());
    REQUIRE_FALSE(parseColor("#12").has_value());
    REQUIRE_FALSE(parseColor("#12345g").has_value());
}

TEST_CASE("add wave options are parsed") {
    auto r = parseAddWave(
        {"-r", "-radix", "hex", "-color", "orange", "-label", "Counter", "-group", "Core", "/tb/dut/count"});
    REQUIRE(r.ok());
    const auto& q = r.value();
    REQUIRE(q.recursive);
    REQUIRE(q.radix.value() == Radix::Hex);
    REQUIRE(q.color.value() == 0xffa030);
    REQUIRE(q.label == "Counter");
    REQUIRE(q.group == "Core");
    REQUIRE(q.patterns == Words{"/tb/dut/count"});

    REQUIRE(parseAddWave({"-binary", "/a"}).value().radix.value() == Radix::Binary);
    REQUIRE(parseAddWave({"-unsigned", "/a"}).value().radix.value() == Radix::Unsigned);
    REQUIRE(parseAddWave({"-decimal", "/a"}).value().radix.value() == Radix::Unsigned);

    auto analog =
        parseAddWave({"-format", "analog-step", "-min", "-1.5", "-max", "3", "-height", "88", "/v"});
    REQUIRE(analog.ok());
    REQUIRE(analog.value().analog);
    REQUIRE(analog.value().min.value() == -1.5);
    REQUIRE(analog.value().max.value() == 3.0);
    REQUIRE(analog.value().heightRows == 4); // 88 pixels is 4 rows of 22

    auto many = parseAddWave({"/a", "/b", "-noupdate", "-position", "end", "/c", "-expand"});
    REQUIRE(many.value().patterns == Words{"/a", "/b", "/c"}); // known flags and their values are skipped
    REQUIRE(parseAddWave({"-someunknownflag", "/a"}).value().patterns == Words{"/a"});

    auto div = parseAddWave({"-divider", "Control"});
    REQUIRE(div.ok());
    REQUIRE(div.value().divider.value() == "Control");
}

TEST_CASE("add wave errors") {
    REQUIRE_FALSE(parseAddWave({}).ok());
    REQUIRE_FALSE(parseAddWave({"-r"}).ok()); // no signals
    REQUIRE_FALSE(parseAddWave({"-radix"}).ok());
    REQUIRE_FALSE(parseAddWave({"-radix", "base7", "/a"}).ok());
    REQUIRE_FALSE(parseAddWave({"-color", "nope", "/a"}).ok());
    REQUIRE_FALSE(parseAddWave({"-label"}).ok());
}

TEST_CASE("patterns relative to the design top, as in the NVC shell") {
    const WaveStore st = makeStore();
    REQUIRE(expandWavePattern(st, "/clk", false) == Words{"tb.clk"});
    REQUIRE(expandWavePattern(st, "clk", false) == Words{"tb.clk"});
    REQUIRE(expandWavePattern(st, "/dut/count", false) == Words{"tb.dut.count"});
    REQUIRE(expandWavePattern(st, "/dut/core/state", false) == Words{"tb.dut.core.state"});
    REQUIRE(expandWavePattern(st, "/nothere", false).empty());
    REQUIRE(expandWavePattern(st, "", false).empty());
}

TEST_CASE("patterns that start with the top's name, as in common simulator scripts") {
    const WaveStore st = makeStore();
    REQUIRE(expandWavePattern(st, "/tb/clk", false) == Words{"tb.clk"});
    REQUIRE(expandWavePattern(st, "/tb/dut/valid", false) == Words{"tb.dut.valid"});
    REQUIRE(expandWavePattern(st, "/TB/DUT/VALID", false) == Words{"tb.dut.valid"}); // case-insensitive
    REQUIRE(expandWavePattern(st, "/some_pkg/pkgsig", false) == Words{"some_pkg.pkgsig"});
}

TEST_CASE("wildcards and recursion") {
    const WaveStore st = makeStore();
    REQUIRE(expandWavePattern(st, "/*", false) == Words{"tb.clk", "tb.rst", "tb.data[0]", "tb.data[1]"});
    REQUIRE(expandWavePattern(st, "/data*", false) == Words{"tb.data[0]", "tb.data[1]"});
    REQUIRE(expandWavePattern(st, "/data[?]", false) ==
            Words{"tb.data[0]", "tb.data[1]"}); // brackets are literal
    REQUIRE(expandWavePattern(st, "/tb/dut/*", false) == Words{"tb.dut.count", "tb.dut.valid"});
    REQUIRE(expandWavePattern(st, "/dut/*", false) == Words{"tb.dut.count", "tb.dut.valid"});

    const auto all = expandWavePattern(st, "/*", true);
    REQUIRE(all.size() == 7); // everything below the top
    REQUIRE(all.back() == "tb.dut.core.state");
    REQUIRE(expandWavePattern(st, "/tb/dut/*", true).size() == 3);
    REQUIRE(expandWavePattern(st, "/*/count", false) == Words{"tb.dut.count"}); // a wildcard scope component

    REQUIRE(expandWavePattern(st, "/C*", false) == Words{"tb.clk"}); // case-insensitive
}

TEST_CASE("the name of a structure or record stands for its members") {
    WaveStore st;
    const ScopeId tb = st.addScope(kRootScope, "tb");
    st.addSignal(tb, "clk", SignalKind::Logic, 1);
    const ScopeId rec = st.addScope(tb, "rec", 6);
    st.addSignal(rec, "st", SignalKind::String, 0);
    const ScopeId in = st.addScope(rec, "in", 6);
    st.addSignal(in, "p[4:0]", SignalKind::Logic, 5);
    const ScopeId vhdl = st.addScope(tb, "vrec", 15);
    st.addSignal(vhdl, "a", SignalKind::Logic, 1);
    const ScopeId dut = st.addScope(tb, "dut", 0);
    st.addSignal(dut, "q", SignalKind::Logic, 1);

    REQUIRE(expandWavePattern(st, "/tb/rec", false) == Words{"tb.rec.st", "tb.rec.in.p[4:0]"});
    REQUIRE(expandWavePattern(st, "/tb/rec/in", false) == Words{"tb.rec.in.p[4:0]"});
    REQUIRE(expandWavePattern(st, "/tb/rec/st", false) == Words{"tb.rec.st"});
    REQUIRE(expandWavePattern(st, "/tb/vrec", false) == Words{"tb.vrec.a"});
    REQUIRE(expandWavePattern(st, "/tb/*", false) ==
            Words{"tb.clk", "tb.rec.st", "tb.rec.in.p[4:0]", "tb.vrec.a"});
    REQUIRE(expandWavePattern(st, "/tb/dut", false).empty());
}

TEST_CASE("an empty store matches nothing") {
    const WaveStore empty;
    REQUIRE(expandWavePattern(empty, "/*", true).empty());
}

TEST_CASE("applying add wave to the display model") {
    const WaveStore st = makeStore();
    DisplayModel m;

    auto req = parseAddWave({"-radix", "hex", "-color", "#112233", "/dut/*"}).value();
    REQUIRE(applyAddWave(m, st, req) == 2);
    REQUIRE(m.root().children.size() == 2);
    REQUIRE(m.root().children[0].path == "tb.dut.count");
    REQUIRE(m.root().children[0].radix == Radix::Hex);
    REQUIRE(m.root().children[0].color.value() == 0x112233);

    auto labelled = parseAddWave({"-label", "Clock", "/clk"}).value();
    REQUIRE(applyAddWave(m, st, labelled) == 1);
    REQUIRE(m.root().children.back().label == "Clock");

    auto notLabelled =
        parseAddWave({"-label", "Ignored", "/data*"}).value(); // label only for a single signal
    REQUIRE(applyAddWave(m, st, notLabelled) == 2);
    REQUIRE(m.root().children[m.root().children.size() - 1].label.empty());

    auto grouped = parseAddWave({"-group", "Core", "/dut/core/state"}).value();
    REQUIRE(applyAddWave(m, st, grouped) == 1);
    REQUIRE(applyAddWave(m, st, parseAddWave({"-group", "Core", "/rst"}).value()) == 1); // reuses the group
    int groups = 0;
    for (const auto& c : m.root().children)
        if (c.kind == ItemKind::Group) {
            ++groups;
            REQUIRE(c.label == "Core");
            REQUIRE(c.children.size() == 2);
        }
    REQUIRE(groups == 1);

    REQUIRE(applyAddWave(m, st, parseAddWave({"-divider", "Control"}).value()) == 1);
    REQUIRE(m.root().children.back().kind == ItemKind::Divider);
    REQUIRE(m.root().children.back().label == "Control");

    REQUIRE(applyAddWave(m, st, parseAddWave({"/nothere"}).value()) == 0);

    auto analog = parseAddWave({"-format", "analog", "-min", "0", "-max", "10", "/dut/count"}).value();
    REQUIRE(applyAddWave(m, st, analog) == 1);
    const DisplayItem& a = m.root().children.back();
    REQUIRE(a.analog.enabled);
    REQUIRE_FALSE(a.analog.autoRange);
    REQUIRE(a.analog.max == 10.0);
}

TEST_CASE("a vector named with its range matches the plain name, as in common simulator scripts") {
    WaveStore st;
    const ScopeId top = st.addScope(kRootScope, "demo");
    st.addSignal(top, "count[7:0]", SignalKind::Logic, 8);
    st.addSignal(top, "bus16[15:0]", SignalKind::Logic, 16);
    st.addSignal(top, "data[0]", SignalKind::Logic, 1);
    st.addSignal(top, "[3:0]", SignalKind::Logic, 4);  // odd name: nothing before the bracket

    REQUIRE(expandWavePattern(st, "/count", false) == Words{"demo.count[7:0]"});
    REQUIRE(expandWavePattern(st, "/demo/count", false) == Words{"demo.count[7:0]"});
    REQUIRE(expandWavePattern(st, "/count[7:0]", false) == Words{"demo.count[7:0]"});  // the full name still works
    REQUIRE(expandWavePattern(st, "/COUNT", false) == Words{"demo.count[7:0]"});
    REQUIRE(expandWavePattern(st, "/bus*", false) == Words{"demo.bus16[15:0]"});
    REQUIRE(expandWavePattern(st, "/data", false).empty());  // an element index is not a range
    REQUIRE(expandWavePattern(st, "/data[0]", false) == Words{"demo.data[0]"});
    REQUIRE(expandWavePattern(st, "/*", false).size() == 4);  // wildcards still see every signal once
}

// ---------------------------------------------------------------------------------------------
// .do export and import

namespace {

WaveStore doStore() {
    WaveStore st;
    const ScopeId top = st.addScope(kRootScope, "tb");
    st.addSignal(top, "clk", SignalKind::Logic, 1);
    st.addSignal(top, "count[7:0]", SignalKind::Logic, 8);
    st.addSignal(top, "data[3]", SignalKind::Logic, 1);
    st.addSignal(top, "volt", SignalKind::Real, 64);
    const ScopeId dut = st.addScope(top, "dut");
    st.addSignal(dut, "state", SignalKind::String, 0);
    st.addSignal(dut, "q", SignalKind::Logic, 4);
    return st;
}

}  // namespace

TEST_CASE("the exported script is made of add wave commands") {
    DisplayModel m;
    m.root().children.push_back(DisplayModel::makeSignal("tb.clk"));
    DisplayItem c = DisplayModel::makeSignal("tb.count[7:0]", Radix::Hex);
    c.color = 0xff8000;
    c.label = "Two words";
    m.root().children.push_back(std::move(c));
    m.root().children.push_back(DisplayModel::makeDivider("alu stage"));

    const std::string script = exportDoScript(m);
    REQUIRE(script.find("# lvdsim wave layout") == 0);
    REQUIRE(script.find("add wave /tb/clk\n") != std::string::npos);
    REQUIRE(script.find("add wave -radix hex -color #ff8000 -label {Two words} {/tb/count[7:0]}\n") != std::string::npos);
    REQUIRE(script.find("add wave -divider {alu stage}\n") != std::string::npos);
}

TEST_CASE("export then import rebuilds the same rows") {
    const WaveStore st = doStore();
    DisplayModel m;

    m.root().children.push_back(DisplayModel::makeSignal("tb.clk", Radix::Binary));

    DisplayItem count = DisplayModel::makeSignal("tb.count[7:0]", Radix::Unsigned);
    count.color = 0x40e040;
    count.label = "Counter value";
    count.showBits = true;
    m.root().children.push_back(std::move(count));

    DisplayItem volt = DisplayModel::makeSignal("tb.volt");
    volt.analog.enabled = true;
    volt.analog.autoRange = false;
    volt.analog.min = -1.5;
    volt.analog.max = 3.25;
    volt.analog.heightRows = 4;
    volt.analog.interpolation = Interpolation::Linear;
    m.root().children.push_back(std::move(volt));

    DisplayItem g = DisplayModel::makeGroup("Core", false);  // collapsed
    g.children.push_back(DisplayModel::makeSignal("tb.dut.state"));
    g.children.push_back(DisplayModel::makeDivider("regs"));
    g.children.push_back(DisplayModel::makeSignal("tb.dut.q", Radix::Hex));
    m.root().children.push_back(std::move(g));

    DisplayItem bus = DisplayModel::makeBus("sparse", {{"tb.count[7:0]", 7}, {"tb.clk"}, {"tb.count[7:0]", 0}}, Radix::Binary);
    bus.color = 0x00aaff;
    m.root().children.push_back(std::move(bus));

    m.root().children.push_back(DisplayModel::makeSignal("tb.data[3]"));

    const std::string script = exportDoScript(m);
    DisplayModel back;
    const ImportResult r = importDoScript(script, back, st);
    INFO(script);
    REQUIRE(r.errors.empty());
    REQUIRE(r.skipped == 0);
    REQUIRE(back.serialize() == m.serialize());
}

TEST_CASE("nested groups are exported as a path and imported as nested groups") {
    const WaveStore st = doStore();
    DisplayModel m;
    DisplayItem outer = DisplayModel::makeGroup("A");
    DisplayItem inner = DisplayModel::makeGroup("B");
    inner.children.push_back(DisplayModel::makeSignal("tb.clk"));
    outer.children.push_back(std::move(inner));
    m.root().children.push_back(std::move(outer));

    const std::string script = exportDoScript(m);
    REQUIRE(script.find("-group A/B") != std::string::npos);
    DisplayModel back;
    REQUIRE(importDoScript(script, back, st).errors.empty());
    REQUIRE(back.serialize() == m.serialize());
    REQUIRE(back.root().children.size() == 1);
    REQUIRE(back.root().children[0].label == "A");
    REQUIRE(back.root().children[0].children[0].label == "B");
}

TEST_CASE("the first row of a collapsed group carries -collapse once") {
    DisplayModel m;
    DisplayItem g = DisplayModel::makeGroup("G", false);
    g.children.push_back(DisplayModel::makeSignal("tb.clk"));
    g.children.push_back(DisplayModel::makeSignal("tb.volt"));
    m.root().children.push_back(std::move(g));
    const std::string script = exportDoScript(m);
    REQUIRE(script.find("-collapse") == script.rfind("-collapse"));
    REQUIRE(script.find("-collapse") != std::string::npos);
}

TEST_CASE("importing a hand written do file") {
    const WaveStore st = doStore();
    DisplayModel m;
    const std::string script =
        "# comment\r\n"
        "\r\n"
        "vsim work.tb\r\n"                                 // not an add wave command
        "add wave -noupdate -radix hex /tb/count\r\n"
        "add wave -noupdate -divider {Control signals}\r\n"
        "add wave -group {Core} /tb/dut/* \\\r\n"           // a continued line
        "   -r\r\n"
        "wave zoom full\r\n"
        "add wave /tb/nothing\r\n"
        "add wave -radix base9 /tb/clk\r\n";
    const ImportResult r = importDoScript(script, m, st);
    REQUIRE(r.rowsAdded == 4);  // count, divider, state, q
    REQUIRE(r.skipped == 1);    // vsim
    REQUIRE(r.view.size() == 1); // wave zoom
    REQUIRE(r.errors.size() == 2);
    REQUIRE(r.errors[0].find("line 9") != std::string::npos);
    REQUIRE(r.errors[0].find("no signal matches") != std::string::npos);
    REQUIRE(r.errors[1].find("line 10") != std::string::npos);
    REQUIRE(m.root().children.size() == 3);  // count, divider, group Core
    REQUIRE(m.root().children[2].children.size() == 2);
    REQUIRE(m.root().children[0].path == "tb.count[7:0]");
}

TEST_CASE("add wave extensions parse") {
    auto r = parseAddWave({"-vbus", "mybus", "-radix", "binary", "-group", "G", "-collapse", "/tb/clk", "/tb/count@3"});
    REQUIRE(r.ok());
    REQUIRE(r.value().vbus.value() == "mybus");
    REQUIRE(r.value().collapse);
    REQUIRE(r.value().patterns == Words{"/tb/clk", "/tb/count@3"});
    REQUIRE(parseAddWave({"-bits", "/tb/count"}).value().showBits);
    REQUIRE(parseAddWave({"-format", "analog-interpolated", "/tb/volt"}).value().linear);
    REQUIRE_FALSE(parseAddWave({"-format", "analog-step", "/tb/volt"}).value().linear);
    REQUIRE_FALSE(parseAddWave({"-vbus"}).ok());
}

TEST_CASE("a virtual bus whose members do not exist is not added") {
    const WaveStore st = doStore();
    DisplayModel m;
    REQUIRE(applyAddWave(m, st, parseAddWave({"-vbus", "x", "/tb/nothing@1"}).value()) == 0);
    REQUIRE(m.root().children.empty());
}

// ---------------------------------------------------------------------------------------------
// Arranging rows: the exported script keeps order, group membership, names and collapsed state

namespace {

DisplayModel roundTrip(const DisplayModel& m, const WaveStore& st, std::string* scriptOut = nullptr) {
    const std::string script = exportDoScript(m);
    if (scriptOut != nullptr)
        *scriptOut = script;
    DisplayModel back;
    const ImportResult r = importDoScript(script, back, st);
    INFO(script);
    REQUIRE(r.errors.empty());
    REQUIRE(r.skipped == 0);
    return back;
}

}  // namespace

TEST_CASE("an empty group and a group that starts with a group survive the .do round trip") {
    const WaveStore st = doStore();
    DisplayModel m;
    m.root().children.push_back(DisplayModel::makeGroup("Empty"));
    m.root().children.push_back(DisplayModel::makeGroup("Closed", false));
    DisplayItem outer = DisplayModel::makeGroup("Outer", false);  // collapsed, first child is a group
    DisplayItem inner = DisplayModel::makeGroup("Inner");
    inner.children.push_back(DisplayModel::makeSignal("tb.clk"));
    outer.children.push_back(std::move(inner));
    outer.children.push_back(DisplayModel::makeSignal("tb.volt"));
    outer.children.push_back(DisplayModel::makeGroup("Last", false));
    m.root().children.push_back(std::move(outer));
    m.root().children.push_back(DisplayModel::makeSignal("tb.data[3]"));
    std::string script;
    const DisplayModel back = roundTrip(m, st, &script);
    REQUIRE(back.serialize() == m.serialize());
    REQUIRE(script.find("add wave -group Empty\n") != std::string::npos);
    REQUIRE(script.find("add wave -group Closed -collapse\n") != std::string::npos);
}

TEST_CASE("dividers keep their label, an empty one included, inside and outside groups") {
    const WaveStore st = doStore();
    DisplayModel m;
    m.root().children.push_back(DisplayModel::makeDivider(""));
    DisplayItem g = DisplayModel::makeGroup("G");
    g.children.push_back(DisplayModel::makeDivider("in group"));
    g.children.push_back(DisplayModel::makeDivider(""));
    g.children.push_back(DisplayModel::makeSignal("tb.clk"));
    m.root().children.push_back(std::move(g));
    const DisplayModel back = roundTrip(m, st);
    REQUIRE(back.serialize() == m.serialize());
}

TEST_CASE("a group, signal and divider with awkward names round trip") {
    const WaveStore st = doStore();
    DisplayModel m;
    DisplayItem g = DisplayModel::makeGroup("Name with {braces} and $dollar [x]");
    DisplayItem s = DisplayModel::makeSignal("tb.clk");
    s.label = "label \"quoted\" ; semi";
    g.children.push_back(std::move(s));
    g.children.push_back(DisplayModel::makeDivider("a b c"));
    m.root().children.push_back(std::move(g));
    const DisplayModel back = roundTrip(m, st);
    REQUIRE(back.serialize() == m.serialize());
}

TEST_CASE("a virtual bus keeps its radix, including default, through the .do script") {
    const WaveStore st = doStore();
    for (Radix r : {Radix::Hex, Radix::Default, Radix::Binary, Radix::Unsigned}) {
        DisplayModel m;
        m.root().children.push_back(DisplayModel::makeBus("b", {{"tb.clk"}, {"tb.count[7:0]", 2}}, r));
        REQUIRE(roundTrip(m, st).serialize() == m.serialize());
    }
}

TEST_CASE("rows moved, grouped, renamed and ungrouped export and re-import in the same order") {
    const WaveStore st = doStore();
    DisplayModel m;
    for (const char* p : {"tb.clk", "tb.count[7:0]", "tb.data[3]", "tb.volt", "tb.dut.q", "tb.dut.state"})
        m.root().children.push_back(DisplayModel::makeSignal(p));
    m.root().children.push_back(DisplayModel::makeDivider("tail"));
    auto idOfPath = [&](const char* p) {
        for (ItemId id : allItemIds(m))
            if (findItem(m, id)->path == p)
                return id;
        return ItemId{0};
    };

    REQUIRE(moveItems(m, {idOfPath("tb.volt")}, -2).ok());
    auto g1 = wrapInGroup(m, {idOfPath("tb.clk"), idOfPath("tb.data[3]")}, "Control");
    REQUIRE(g1.ok());
    auto g2 = wrapInGroup(m, {idOfPath("tb.dut.q"), idOfPath("tb.dut.state"), g1.value().created[0]}, "All");
    REQUIRE(g2.ok());
    REQUIRE(renameItem(m, g1.value().created[0], "Ctl renamed").ok());
    findItem(m, g1.value().created[0])->expanded = false;
    REQUIRE(moveItemsToGroup(m, {idOfPath("tb.count[7:0]")}, g1.value().created[0], 0).ok());
    auto g3 = wrapInGroup(m, {idOfPath("tb.volt")}, "Analog");
    REQUIRE(g3.ok());
    REQUIRE(ungroup(m, g3.value().created).ok());
    REQUIRE(renameItem(m, idOfPath("tb.volt"), "Voltage").ok());

    std::string script;
    const DisplayModel back = roundTrip(m, st, &script);
    REQUIRE(back.serialize() == m.serialize());
    REQUIRE(script.find("-group {All/Ctl renamed} -collapse") != std::string::npos);
    REQUIRE(script.find("-label Voltage") != std::string::npos);
}

TEST_CASE("add wave -group with a path creates the levels and reuses them") {
    const WaveStore st = doStore();
    DisplayModel m;
    REQUIRE(applyAddWave(m, st, parseAddWave({"-group", "A/B", "/tb/clk"}).value()) == 1);
    REQUIRE(applyAddWave(m, st, parseAddWave({"-group", "A", "/tb/volt"}).value()) == 1);
    REQUIRE(applyAddWave(m, st, parseAddWave({"-group", "A/B", "/tb/data[3]"}).value()) == 1);
    REQUIRE(m.root().children.size() == 1);
    REQUIRE(m.root().children[0].children.size() == 2);
    REQUIRE(m.root().children[0].children[0].children.size() == 2);
    // only the innermost group created by the request is collapsed
    DisplayModel c;
    REQUIRE(applyAddWave(c, st, parseAddWave({"-group", "X/Y", "-collapse", "/tb/clk"}).value()) == 1);
    REQUIRE(c.root().children[0].expanded);
    REQUIRE_FALSE(c.root().children[0].children[0].expanded);
}

TEST_CASE("add wave -group NAME without signals declares an empty group") {
    const WaveStore st = doStore();
    auto r = parseAddWave({"-group", "Empty", "-collapse"});
    REQUIRE(r.ok());
    DisplayModel m;
    REQUIRE(applyAddWave(m, st, r.value()) == 1);
    REQUIRE(m.root().children.size() == 1);
    REQUIRE(m.root().children[0].kind == ItemKind::Group);
    REQUIRE_FALSE(m.root().children[0].expanded);
    REQUIRE_FALSE(parseAddWave({}).ok());
    REQUIRE_FALSE(parseAddWave({"-radix", "hex"}).ok());
}

TEST_CASE("add wave -min/-max: a manual analog range needs a valid pair, otherwise the range stays automatic") {
    WaveStore st;
    const ScopeId top = st.addScope(kRootScope, "dut");
    st.addSignal(top, "v", SignalKind::Real, 64);
    auto run = [&](std::initializer_list<std::string> args) {
        DisplayModel m;
        REQUIRE(applyAddWave(m, st, parseAddWave(std::vector<std::string>(args)).value()) == 1);
        return m.root().children.back().analog;
    };
    AnalogSettings a = run({"-format", "analog", "-min", "-2.5e-3", "-max", "4E2", "/dut/v"});
    REQUIRE_FALSE(a.autoRange);
    REQUIRE(a.min == -2.5e-3);
    REQUIRE(a.max == 400.0);
    a = run({"-format", "analog", "-min", "5", "-max", "5", "/dut/v"});  // empty range
    REQUIRE(a.enabled);
    REQUIRE(a.autoRange);
    a = run({"-format", "analog", "-min", "9", "/dut/v"});  // only Min, above the default Max of 1
    REQUIRE(a.autoRange);
    a = run({"-format", "analog", "/dut/v"});
    REQUIRE(a.autoRange);

    // export writes -min/-max in a form that imports to the same numbers
    DisplayModel m;
    DisplayItem it = DisplayModel::makeSignal("dut.v");
    it.analog.enabled = true;
    it.analog.autoRange = false;
    it.analog.min = -1e-12;
    it.analog.max = 2.5e9;
    m.root().children.push_back(it);
    const std::string script = exportDoScript(m);
    DisplayModel back;
    REQUIRE(importDoScript(script, back, st).rowsAdded == 1);
    REQUIRE_FALSE(back.root().children[0].analog.autoRange);
    REQUIRE(back.root().children[0].analog.min == -1e-12);
    REQUIRE(back.root().children[0].analog.max == 2.5e9);
}

TEST_CASE("add wave -vbus with -format analog makes an analog bus, and the do script keeps it") {
    const WaveStore st = makeStore();
    DisplayModel m;
    REQUIRE(applyAddWave(m, st,
                         parseAddWave({"-vbus", "vb", "-radix", "signed", "-format", "analog-interpolated", "-min",
                                       "-4", "-max", "3", "-height", "66", "/tb/dut/count@3", "/tb/clk"})
                             .value()) == 1);
    const DisplayItem& bus = m.root().children.back();
    REQUIRE(bus.kind == ItemKind::VirtualBus);
    CHECK(bus.analog.enabled);
    CHECK_FALSE(bus.analog.autoRange);
    CHECK(bus.analog.min == -4.0);
    CHECK(bus.analog.max == 3.0);
    CHECK(bus.analog.heightRows == 3);
    CHECK(bus.analog.interpolation == Interpolation::Linear);
    CHECK(analogSigned(bus));

    const std::string script = exportDoScript(m);
    CHECK(script.find("add wave -vbus vb -radix signed -format analog-interpolated -min -4 -max 3 -height 66") !=
          std::string::npos);
    DisplayModel back;
    importDoScript(script, back, st);
    REQUIRE(back.root().children.size() == 1);
    const DisplayItem& again = back.root().children.back();
    CHECK(again.analog.enabled);
    CHECK(again.analog.min == -4.0);
    CHECK(again.members == bus.members);

    // without -format the bus is a plain bus, and its line has no analog options
    DisplayModel plain;
    applyAddWave(plain, st, parseAddWave({"-vbus", "p", "/tb/clk", "/tb/rst"}).value());
    CHECK_FALSE(plain.root().children.back().analog.enabled);
    CHECK(exportDoScript(plain).find("-format") == std::string::npos);
}

TEST_CASE("analog rows read bits as signed with the signed setting or the signed radix") {
    DisplayItem it = DisplayModel::makeSignal("x", Radix::Hex);
    CHECK_FALSE(analogSigned(it));
    it.radix = Radix::Signed;
    CHECK(analogSigned(it));
    it.radix = Radix::Unsigned;
    it.analog.isSigned = true;
    CHECK(analogSigned(it));
    DisplayItem bus = DisplayModel::makeBus("b", {"x", "y"}, Radix::Signed);
    CHECK(analogSigned(bus));
}

TEST_CASE("add wave -height sets the row height in pixels of every row kind and the script keeps it") {
    const WaveStore st = makeStore();
    DisplayModel m;
    REQUIRE(applyAddWave(m, st, parseAddWave({"-height", "35", "/tb/clk"}).value()) == 1);
    REQUIRE(applyAddWave(m, st, parseAddWave({"-height", "50", "-vbus", "vb", "/tb/clk", "/tb/rst"}).value()) == 1);
    REQUIRE(applyAddWave(m, st, parseAddWave({"-height", "28", "-divider", "D"}).value()) == 1);
    REQUIRE(applyAddWave(m, st, parseAddWave({"-height", "19", "-label", "e", "-expr", "/tb/clk"}).value()) == 1);
    REQUIRE(applyAddWave(m, st, parseAddWave({"-format", "analog", "-height", "80", "/tb/dut/count"}).value()) ==
            1);
    REQUIRE(applyAddWave(m, st, parseAddWave({"-height", "5", "/tb/rst"}).value()) == 1);
    const auto& c = m.root().children;
    CHECK(c[0].heightPx == 35);
    CHECK(c[1].heightPx == 50);
    CHECK(c[2].heightPx == 28);
    CHECK(c[3].heightPx == 19);
    CHECK(c[4].heightPx == 80); // exactly what was asked, not rounded to lines
    CHECK(c[4].analog.heightRows == 4);
    CHECK(c[5].heightPx == kMinRowHeightPx);

    const std::string script = exportDoScript(m);
    DisplayModel back;
    importDoScript(script, back, st);
    REQUIRE(back.root().children.size() == c.size());
    for (std::size_t i = 0; i < c.size(); ++i) {
        INFO(script);
        CHECK(back.root().children[i].heightPx == c[i].heightPx);
    }
    // one -height per row, never two
    std::size_t pos = 0, count = 0;
    while ((pos = script.find("-height", pos)) != std::string::npos) {
        ++count;
        ++pos;
    }
    CHECK(count == c.size());
}

namespace {

WaveStore makePortStore() {
    WaveStore st;
    const ScopeId tb = st.addScope(kRootScope, "tb");
    st.setDirection(st.addSignal(tb, "clk", SignalKind::Logic, 1), PortDirection::Internal);
    const ScopeId u = st.addScope(tb, "u");
    st.setDirection(st.addSignal(u, "i", SignalKind::Logic, 1), PortDirection::In);
    st.setDirection(st.addSignal(u, "o[7:0]", SignalKind::Logic, 8), PortDirection::Out);
    st.setDirection(st.addSignal(u, "io", SignalKind::Logic, 1), PortDirection::InOut);
    st.setDirection(st.addSignal(u, "b", SignalKind::Logic, 1), PortDirection::Buffer);
    st.setDirection(st.addSignal(u, "l", SignalKind::Logic, 1), PortDirection::Linkage);
    st.setDirection(st.addSignal(u, "s", SignalKind::Logic, 1), PortDirection::Internal);
    st.addSignal(u, "x", SignalKind::Logic, 1); // a waveform that does not tell the mode
    return st;
}

WaveSpace spaceOf(const WaveStore& st) {
    WaveSpace space;
    space.setCurrent(std::shared_ptr<const WaveStore>(std::shared_ptr<const WaveStore>(), &st));
    return space;
}

Words expandWords(const WaveStore& st, const Words& words, std::string* why = nullptr) {
    return expandRequest(spaceOf(st), parseAddWave(words).value(), why);
}

} // namespace

TEST_CASE("add wave port filters keep the signals of the modes asked for") {
    const WaveStore st = makePortStore();
    CHECK(expandWords(st, {"-in", "/u/*"}) == Words{"tb.u.i"});
    CHECK(expandWords(st, {"-out", "/u/*"}) == Words{"tb.u.o[7:0]", "tb.u.b"}); // buffer is an output
    CHECK(expandWords(st, {"-inout", "/u/*"}) == Words{"tb.u.io"});
    CHECK(expandWords(st, {"-internal", "/u/*"}) == Words{"tb.u.s"});
    CHECK(expandWords(st, {"-ports", "/u/*"}) ==
          Words{"tb.u.i", "tb.u.o[7:0]", "tb.u.io", "tb.u.b", "tb.u.l"});
    CHECK(expandWords(st, {"-in", "-inout", "/u/*"}) == Words{"tb.u.i", "tb.u.io"}); // they add up
    CHECK(expandWords(st, {"-internal", "-r", "/*"}) == Words{"tb.clk", "tb.u.s"});
    CHECK(expandWords(st, {"/u/*"}).size() == 7); // no filter: also the unknown one

    std::string why;
    CHECK(expandWords(st, {"-in", "/clk"}, &why).empty());
    CHECK(why == "no signal with that port mode matches");
    CHECK(expandWords(st, {"-in", "/u/x"}, &why).empty());
    CHECK(why.find("does not tell") != std::string::npos);
    why.clear();
    CHECK(expandWords(st, {"-in", "/nothere"}, &why).empty());
    CHECK(why.empty());

    DisplayModel m;
    REQUIRE(applyAddWave(m, st, parseAddWave({"-ports", "-vbus", "p", "/u/*"}).value()) == 1);
    CHECK(m.root().children.front().members.size() == 5);
}

TEST_CASE("delete wave options are parsed, and a mistake deletes nothing") {
    CHECK(parseDeleteRows({}, "delete wave").value().all);
    CHECK(parseDeleteRows({"*"}, "delete wave").value().all);
    CHECK(parseDeleteRows({"-window", ".w", "*"}, "delete wave").value().all);
    const auto one = parseDeleteRows({"-r", "/tb/u/*"}, "delete wave");
    CHECK_FALSE(one.value().all);
    CHECK(one.value().recursive);
    CHECK(one.value().patterns == Words{"/tb/u/*"});
    CHECK_FALSE(parseDeleteRows({"-in"}, "delete wave").ok());
    CHECK_FALSE(parseDeleteRows({"-r"}, "delete wave").ok());
    CHECK_FALSE(parseDeleteRows({"-window"}, "delete wave").ok());
}

TEST_CASE("delete wave removes the rows of the matching signals only") {
    const WaveStore st = makePortStore();
    const WaveSpace space = spaceOf(st);
    auto fresh = [&] {
        DisplayModel m;
        applyAddWave(m, st, parseAddWave({"/clk"}).value());
        applyAddWave(m, st, parseAddWave({"-divider", "io"}).value());
        applyAddWave(m, st, parseAddWave({"-group", "G", "/u/i", "/u/o"}).value());
        applyAddWave(m, st, parseAddWave({"-group", "Empty"}).value());
        applyAddWave(m, st, parseAddWave({"-label", "again", "/clk"}).value());
        m.root().children.push_back(DisplayModel::makeSignal("old.dut.gone")); // of another design
        return m;
    };
    auto remove = [&](DisplayModel& m, const Words& w) {
        return removeSignalRows(m, space, parseDeleteRows(w, "delete wave").value());
    };
    DisplayModel m = fresh();
    CHECK(remove(m, {"/clk"}) == 2); // every row of the signal, whatever its label
    CHECK(m.root().children.size() == 4);
    CHECK(remove(m, {"/nothere"}) == 0);
    CHECK(remove(m, {"/tb/u/o"}) == 1); // with the name of the top, without the range
    REQUIRE(m.root().children[1].children.size() == 1);
    CHECK(remove(m, {"/u/*"}) == 1);
    REQUIRE(m.root().children.size() == 3); // G went with its last row, the group that was empty stays
    CHECK(m.root().children[1].label == "Empty");

    m = fresh();
    CHECK(remove(m, {"/*"}) == 2); // the signals of the top, as add wave /*
    CHECK(remove(m, {"-r", "/*"}) == 3);
    m = fresh();
    CHECK(remove(m, {"/dut/gone"}) == 1);
    m = fresh();
    CHECK(remove(m, {"/old/dut/*"}) == 1);
    m = fresh();
    CHECK(remove(m, {"/old/*"}) == 0);
    CHECK(remove(m, {"-r", "/old/*"}) == 1);
    CHECK(remove(m, {"*"}) == 5);
    CHECK(m.root().children.empty());
}

TEST_CASE("a fixed point radix in commands and formats") {
    const Radix s8 = fixedRadix(true, 8);
    CHECK(parseAddWave({"-radix", "sfixed8", "/x"}).value().radix == s8);
    CHECK(parseAddWave({"-fraction=8", "-radix", "signed", "/x"}).value().radix == s8);
    CHECK(parseAddWave({"-fraction=3", "/x"}).value().radix == fixedRadix(false, 3));
    CHECK_FALSE(parseAddWave({"-fraction=61", "/x"}).ok());
    CHECK_FALSE(parseAddWave({"-fraction=", "/x"}).ok());

    WaveStore st;
    st.addSignal(st.addScope(kRootScope, "t"), "x", SignalKind::Logic, 16);
    DisplayModel m;
    m.root().children.push_back(DisplayModel::makeSignal("t.x", s8));
    const std::string script = exportDoScript(m);
    CHECK(script.find("-radix signed -fraction=8 ") != std::string::npos); // readable for versions without it
    DisplayModel again;
    importDoScript(script, again, st);
    REQUIRE(again.root().children.size() == 1);
    CHECK(again.root().children[0].radix == s8);
    const auto layout = DisplayModel::parse(m.serialize());
    REQUIRE(layout.ok());
    CHECK(layout.value().root().children[0].radix == s8);
}

TEST_CASE("rows with escaped names load again from a wave format") {
    WaveStore st;
    const ScopeId t = st.addScope(kRootScope, "t");
    const ScopeId odd = st.addScope(t, "\\u.1/x");
    st.addSignal(t, "\\a.b", SignalKind::Logic, 1);
    st.addSignal(t, "\\bus[3][7:0]", SignalKind::Logic, 8);
    st.addSignal(t, "\\x/y[3:0]", SignalKind::Logic, 4);
    st.addSignal(t, "\\end\\", SignalKind::Logic, 1); // the VHDL form ends with a backslash too
    st.addSignal(t, "\\b{c", SignalKind::Logic, 1);
    st.addSignal(odd, "clk", SignalKind::Logic, 1);
    st.addSignal(t, "plain", SignalKind::Logic, 1);

    DisplayModel m;
    AddWaveRequest all;
    all.patterns = {"*"};
    all.recursive = true;
    REQUIRE(applyAddWave(m, st, all) == 7);
    const std::string script = exportDoScript(m);
    INFO(script);
    DisplayModel back;
    const ImportResult r = importDoScript(script, back, st);
    CHECK(r.errors.empty());
    REQUIRE(back.root().children.size() == 7);
    for (std::size_t i = 0; i < 7; ++i)
        CHECK(back.root().children[i].path == m.root().children[i].path);
    CHECK(script.find("/t/\\\\end\\\\\n") != std::string::npos); // what the Tcl shell reads as the name

    CHECK(expandWavePattern(st, "/t/\\x/y", false).size() == 1); // without the range
    CHECK(expandWavePattern(st, "/\\a.b", false).size() == 1);   // below the top
    CHECK(expandWavePattern(st, "/t/a/b", false).empty());
}

TEST_CASE("add wave options without their value are errors that name the option") {
    for (const char* option : {"-color", "-label", "-name", "-group", "-divider", "-format", "-min", "-max",
                               "-height", "-vbus", "-expr", "-tolerance", "-radix"}) {
        INFO(option);
        const auto r = parseAddWave({"/tb/clk", option});
        REQUIRE_FALSE(r.ok());
        CHECK(r.error().rfind("add wave: -", 0) == 0);
        CHECK(r.error().find("needs a") != std::string::npos);
    }
}

TEST_CASE("wildcards: several stars, stars at the end") {
    const WaveStore st = makeStore();
    CHECK(expandWavePattern(st, "/cl**", false) == Words{"tb.clk"});
    CHECK(expandWavePattern(st, "/clk*", false) == Words{"tb.clk"}); // a star may stand for nothing
    CHECK(expandWavePattern(st, "/*l*", false) == Words{"tb.clk"});
    CHECK(expandWavePattern(st, "/cl?x", false).empty());
}

TEST_CASE("an expression row takes the colour, the height and the analog format, and the script keeps them") {
    const WaveStore st = makeStore();
    DisplayModel m;
    REQUIRE(applyAddWave(m, st,
                         parseAddWave({"-expr", "dut/count + 1", "-label", "next", "-color", "#102030",
                                       "-format", "analog-interpolated", "-height", "66"})
                             .value()) == 1);
    const DisplayItem& it = m.root().children[0];
    CHECK(it.kind == ItemKind::Expression);
    CHECK(it.color == 0x102030u);
    CHECK(it.analog.enabled);
    CHECK(it.analog.interpolation == Interpolation::Linear);
    CHECK(it.analog.heightRows == 3);
    std::string script;
    const DisplayModel back = roundTrip(m, st, &script);
    CHECK(script.find("-format analog-interpolated -height 66") != std::string::npos);
    CHECK(back.serialize() == m.serialize());

    m.root().children[0].analog.interpolation = Interpolation::Step;
    m.root().children[0].heightPx = 50;
    CHECK(roundTrip(m, st, &script).root().children[0].heightPx == 50);
    CHECK(script.find("-format analog-step -height 50") != std::string::npos);
}

TEST_CASE("compare rows that cannot be made say why") {
    const WaveStore st = makeStore();
    WaveSpace space;
    space.setCurrent(std::shared_ptr<const WaveStore>(std::shared_ptr<const WaveStore>(), &st));
    const auto why = [&](Words patterns, const char* tolerance = "") {
        AddWaveRequest req;
        req.compare = true;
        req.patterns = std::move(patterns);
        req.tolerance = tolerance;
        DisplayModel m;
        std::string error;
        CHECK(applyAddWave(m, space, req, &error) == 0);
        CHECK(m.root().children.empty());
        CHECK(applyAddWave(m, space, req) == 0); // nobody has to ask for the reason
        return error;
    };
    CHECK(why({"/clk"}) == "-compare needs a reference and a test signal");
    CHECK(why({"/nope", "/clk"}) == "no signal matches /nope");
    CHECK(why({"/clk", "/nope"}) == "no signal matches /nope");
    CHECK(why({"/data*", "/clk"}) == "the reference matches 2 signals, the test 1");
    CHECK(why({"/clk", "/rst"}, "soon") == "bad tolerance 'soon'");
}

TEST_CASE("a do file whose last line ends in a backslash still runs that line") {
    const WaveStore st = makeStore();
    DisplayModel m;
    const ImportResult r = importDoScript("add wave \\\n  /clk \\", m, st);
    CHECK(r.errors.empty());
    CHECK(r.rowsAdded == 1);
    REQUIRE(m.root().children.size() == 1);
    CHECK(m.root().children[0].path == "tb.clk");
}

TEST_CASE("delete wave with every pattern removes signals whose waveform is gone") {
    const WaveStore st = makeStore();
    WaveSpace space;
    space.setCurrent(std::shared_ptr<const WaveStore>(std::shared_ptr<const WaveStore>(), &st));
    const auto all = signalMatcher(space, parseDeleteRows({"*"}, "delete wave").value());
    CHECK(all("tb.clk"));
    CHECK(all("old.gone"));
    const auto some = signalMatcher(space, parseDeleteRows({"/old/*"}, "delete wave").value());
    CHECK(some("old.gone"));
    CHECK_FALSE(some("tb.clk"));
}

TEST_CASE("empty levels in a group path do not count") {
    const WaveStore st = makeStore();
    DisplayModel m;
    REQUIRE(applyAddWave(m, st, parseAddWave({"-group", "/A//B/", "/clk"}).value()) == 1);
    REQUIRE(m.root().children.size() == 1);
    CHECK(m.root().children[0].label == "A");
    REQUIRE(m.root().children[0].children.size() == 1);
    CHECK(m.root().children[0].children[0].label == "B");
    CHECK(m.root().children[0].children[0].children.size() == 1);
}
