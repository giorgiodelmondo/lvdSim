// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/expression.hpp>
#include <lvdwave/search.hpp>
#include <lvdwave/wave_space.hpp>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

using namespace lvd::wave;

namespace {

/// tb.a, tb.b (1 bit), tb.bus[7:0], tb.cnt[15:0], tb.v (real), tb.state (text), all in a top scope "tb".
struct Fixture {
    std::shared_ptr<WaveStore> store = std::make_shared<WaveStore>();
    WaveSpace space;
    SignalId a, b, bus, cnt, v, state;

    Fixture() {
        const ScopeId tb = store->addScope(kRootScope, "tb");
        a = store->addSignal(tb, "a", SignalKind::Logic, 1);
        b = store->addSignal(tb, "b", SignalKind::Logic, 1);
        bus = store->addSignal(tb, "bus[7:0]", SignalKind::Logic, 8);
        cnt = store->addSignal(tb, "cnt[15:0]", SignalKind::Logic, 16);
        v = store->addSignal(tb, "v", SignalKind::Real, 1);
        state = store->addSignal(tb, "state", SignalKind::String, 1);
        space.setCurrent(store);
    }
    Signal& sig(SignalId id) { return store->mutableSignal(id); }

    std::unique_ptr<ExpressionSignal> make(std::string_view text) {
        auto r = ExpressionSignal::create(text, space);
        INFO(text << ": " << (r.ok() ? std::string() : r.error()));
        REQUIRE(r.ok());
        return std::move(r).value();
    }
    std::string error(std::string_view text) {
        auto r = Expression::compile(text, space.resolver());
        REQUIRE_FALSE(r.ok());
        return r.error();
    }
};

/// (time, value) pairs of a Logic signal.
std::vector<std::pair<Time, std::string>> changes(const Signal& s) {
    std::vector<std::pair<Time, std::string>> out;
    for (std::size_t i = 0; i < s.changeCount(); ++i)
        out.emplace_back(s.time(i), s.kind() == SignalKind::Logic ? s.bits(i) : std::string(s.text(i)));
    return out;
}

using C = std::vector<std::pair<Time, std::string>>;

} // namespace

TEST_CASE("expression: and, not, or over two scalars") {
    Fixture f;
    f.sig(f.a).appendLogic(0, "0");
    f.sig(f.b).appendLogic(0, "0");
    f.sig(f.a).appendLogic(10, "1");
    f.sig(f.b).appendLogic(20, "1");
    f.sig(f.a).appendLogic(30, "0");
    f.sig(f.b).appendLogic(40, "0");

    auto e = f.make("a and not b");
    CHECK(e->expression().describe() == "1 bit");
    CHECK(changes(e->signal()) == C{{0, "0"}, {10, "1"}, {20, "0"}});

    auto o = f.make("/tb/a or tb.b");
    CHECK(changes(o->signal()) == C{{0, "0"}, {10, "1"}, {40, "0"}});
    auto x = f.make("a ^ b");
    CHECK(changes(x->signal()) == C{{0, "0"}, {10, "1"}, {20, "0"}, {30, "1"}, {40, "0"}});
    auto n = f.make("a nand b");
    CHECK(changes(n->signal()) == C{{0, "1"}, {20, "0"}, {30, "1"}});
}

TEST_CASE("expression: unknown bits follow std_logic rules") {
    Fixture f;
    f.sig(f.a).appendLogic(0, "0");
    f.sig(f.b).appendLogic(0, "X");
    f.sig(f.a).appendLogic(10, "1");
    f.sig(f.a).appendLogic(20, "H");
    f.sig(f.b).appendLogic(30, "1");

    CHECK(changes(f.make("a and b")->signal()) == C{{0, "0"}, {10, "X"}, {30, "1"}});
    CHECK(changes(f.make("a or b")->signal()) == C{{0, "X"}, {10, "1"}});
    CHECK(changes(f.make("not b")->signal()) == C{{0, "X"}, {30, "0"}});
    // before its first change a signal reads as U
    Fixture g;
    g.sig(g.a).appendLogic(10, "1");
    g.sig(g.b).appendLogic(20, "1");
    CHECK(changes(g.make("a and b")->signal()) == C{{10, "U"}, {20, "1"}});
}

TEST_CASE("expression: comparing a vector with constants in every notation") {
    Fixture f;
    f.sig(f.bus).appendLogic(0, "00000000");
    f.sig(f.bus).appendLogic(10, "00111111");
    f.sig(f.bus).appendLogic(20, "0011111X");
    f.sig(f.bus).appendLogic(30, "00111111");
    f.sig(f.bus).appendLogic(40, "11111111");

    const C expected{{0, "0"}, {10, "1"}, {20, "X"}, {30, "1"}, {40, "0"}};
    for (const char* text :
         {"bus = 16#3F", "bus = 16#3F#", "bus == 0x3F", "bus = x\"3F\"", "bus = 63", "bus = \"00111111\"",
          "bus = 8'h3F", "bus = b\"0011_1111\"", "bus = 2#111111#", "16#3F# = /tb/bus"}) {
        INFO(text);
        CHECK(changes(f.make(text)->signal()) == expected);
    }
    CHECK(changes(f.make("bus /= 63")->signal()) == C{{0, "1"}, {10, "0"}, {20, "X"}, {30, "0"}, {40, "1"}});
    // exact comparison never gives X
    CHECK(changes(f.make("bus === 8'b0011111x")->signal()) == C{{0, "0"}, {20, "1"}, {30, "0"}});
    CHECK(changes(f.make("bus !== 63")->signal()) == C{{0, "1"}, {10, "0"}, {20, "1"}, {30, "0"}, {40, "1"}});
}

TEST_CASE("expression: relations, signed() and arithmetic") {
    Fixture f;
    f.sig(f.cnt).appendLogic(0, "0000000001100100");  // 100
    f.sig(f.cnt).appendLogic(10, "0000000001100101"); // 101
    f.sig(f.cnt).appendLogic(20, "0000000000000000");
    CHECK(changes(f.make("cnt > 100")->signal()) == C{{0, "0"}, {10, "1"}, {20, "0"}});
    CHECK(changes(f.make("cnt >= 100")->signal()) == C{{0, "1"}, {20, "0"}});
    CHECK(changes(f.make("cnt < 1")->signal()) == C{{0, "0"}, {20, "1"}});
    CHECK(changes(f.make("cnt <= 100")->signal()) == C{{0, "1"}, {10, "0"}, {20, "1"}});

    f.sig(f.bus).appendLogic(0, "11111111"); // 255 unsigned, -1 signed
    f.sig(f.bus).appendLogic(10, "00000001");
    CHECK(changes(f.make("bus > 1")->signal()) == C{{0, "1"}, {10, "0"}});
    CHECK(changes(f.make("signed(bus) < 0")->signal()) == C{{0, "1"}, {10, "0"}});
    CHECK(changes(f.make("signed(bus) = -1")->signal()) == C{{0, "1"}, {10, "0"}});
    CHECK(changes(f.make("signed(bus) > -2")->signal()) == C{{0, "1"}});

    auto plus = f.make("bus + 1");
    CHECK(plus->expression().describe() == "8 bit vector");
    CHECK(changes(plus->signal()) == C{{0, "00000000"}, {10, "00000010"}});
    CHECK(changes(f.make("bus - 2")->signal()) == C{{0, "11111101"}, {10, "11111111"}});
    CHECK(changes(f.make("-bus")->signal()) == C{{0, "00000001"}, {10, "11111111"}});
}

TEST_CASE("expression: slices, bits and concatenation") {
    Fixture f;
    f.sig(f.bus).appendLogic(0, "10100101");
    f.sig(f.a).appendLogic(0, "1");
    f.sig(f.b).appendLogic(0, "0");

    auto hi = f.make("bus(7 downto 4)");
    CHECK(hi->expression().describe() == "4 bit vector");
    CHECK(changes(hi->signal()) == C{{0, "1010"}});
    CHECK(changes(f.make("bus[3:0]")->signal()) == C{{0, "0101"}});
    CHECK(changes(f.make("bus(4 to 7)")->signal()) == C{{0, "1010"}});
    CHECK(changes(f.make("bus(0)")->signal()) == C{{0, "1"}});
    CHECK(changes(f.make("bus[6]")->signal()) == C{{0, "0"}});
    CHECK(changes(f.make("a & b")->signal()) == C{{0, "10"}});
    CHECK(changes(f.make("{a, bus[1:0], b}")->signal()) == C{{0, "1010"}});
    CHECK(changes(f.make("(bus(7 downto 4) & a) = 2#10101#")->signal()) == C{{0, "1"}});
    CHECK(changes(f.make("bus and x\"0F\"")->signal()) == C{{0, "00000101"}});
    CHECK(changes(f.make("~bus")->signal()) == C{{0, "01011010"}});
}

TEST_CASE("expression: logical operators reduce to one bit") {
    Fixture f;
    f.sig(f.bus).appendLogic(0, "00000000");
    f.sig(f.a).appendLogic(0, "1");
    f.sig(f.bus).appendLogic(10, "00010000");
    f.sig(f.bus).appendLogic(20, "0000000X");
    CHECK(changes(f.make("bus && a")->signal()) == C{{0, "0"}, {10, "1"}, {20, "X"}});
    CHECK(changes(f.make("!bus")->signal()) == C{{0, "1"}, {10, "0"}, {20, "X"}});
    CHECK(changes(f.make("bus || !a")->signal()) == C{{0, "0"}, {10, "1"}, {20, "X"}});
    CHECK(changes(f.make("true and a")->signal()) == C{{0, "1"}});
}

TEST_CASE("expression: reals and text") {
    Fixture f;
    f.sig(f.v).appendReal(0, 1.0);
    f.sig(f.v).appendReal(10, 2.0);
    f.sig(f.v).appendReal(20, 1.5);
    CHECK(changes(f.make("v > 1.5")->signal()) == C{{0, "0"}, {10, "1"}, {20, "0"}});
    auto sum = f.make("v + 1");
    REQUIRE(sum->signal().kind() == SignalKind::Real);
    REQUIRE(sum->signal().changeCount() == 3);
    CHECK(sum->signal().real(1) == 3.0);

    f.sig(f.state).appendText(0, "idle");
    f.sig(f.state).appendText(10, "run");
    f.sig(f.state).appendText(20, "idle");
    CHECK(changes(f.make("state = IDLE")->signal()) == C{{0, "1"}, {10, "0"}, {20, "1"}});
    CHECK(changes(f.make("state /= \"run\"")->signal()) == C{{0, "1"}, {10, "0"}, {20, "1"}});
    auto copy = f.make("state");
    CHECK(copy->signal().kind() == SignalKind::String);
    CHECK(changes(copy->signal()) == C{{0, "idle"}, {10, "run"}, {20, "idle"}});
}

TEST_CASE("expression: errors name the column and the problem") {
    Fixture f;
    CHECK(f.error("a and nosuch") == "col 7: unknown signal 'nosuch'");
    CHECK(f.error("a and") == "col 6: expression incomplete");
    CHECK(f.error("(a") == "col 3: ')' expected");
    CHECK(f.error("a b") == "col 3: unexpected 'b'");
    CHECK(f.error("bus(8)").find("outside the 8 bit value") != std::string::npos);
    CHECK(f.error("bus(2 downto 5)") == "col 4: empty range");
    CHECK(f.error("state + 1") == "col 7: cannot add or subtract text");
    CHECK(f.error("state = a") == "col 7: text can only be compared with text");
    CHECK(f.error("v and a") == "col 3: 'and' needs bit vectors");
    CHECK(f.error("1 and 0") == "the expression reads no signal");
    CHECK(f.error("") == "empty expression");
    CHECK(f.error("a # b") == "col 3: unexpected character '#'");
    CHECK(f.error("bus = 16#3G") == "col 7: bad digit 'G'");
    CHECK(f.error("/tb/*") == "col 1: wildcards are not allowed in '/tb/*'");
    CHECK(f.error("other:/tb/a") == "col 1: no dataset named 'other'");
    CHECK(f.error("bus = \"12\"").find("not a bit string") != std::string::npos);
    CHECK(f.error("bus < state").find("text") != std::string::npos);
}

TEST_CASE("expression: delta cycles at one time are one step") {
    Fixture f;
    f.sig(f.a).appendLogic(0, "0");
    f.sig(f.b).appendLogic(0, "1");
    f.sig(f.a).appendLogic(10, "1");
    f.sig(f.a).appendLogic(10, "0"); // a glitch inside one time step
    f.sig(f.b).appendLogic(10, "1");
    CHECK(changes(f.make("a and b")->signal()) == C{{0, "0"}});
}

TEST_CASE("expression: incremental update follows a growing run") {
    Fixture f;
    auto e = f.make("a xor b");
    CHECK(e->signal().changeCount() == 0);

    f.sig(f.a).appendLogic(0, "0");
    f.sig(f.b).appendLogic(0, "0");
    CHECK(e->update() == 1);
    f.sig(f.a).appendLogic(10, "1");
    CHECK(e->update() == 1);
    // more delta cycles of the last evaluated time arrive in the next chunk
    f.sig(f.b).appendLogic(10, "1");
    CHECK(e->update() == 1);
    CHECK(changes(e->signal()) == C{{0, "0"}, {10, "1"}, {10, "0"}});
    // the value at 10 is the last change at 10
    CHECK(e->signal().holdIndex(10) == 2);
    CHECK(e->update() == 0);

    // random input, chunked updates give the same values as one evaluation over everything
    Fixture g;
    std::mt19937 rng(7);
    auto inc = g.make("(bus(3 downto 0) = 5) or (a and not b)");
    Time t = 0;
    for (int chunk = 0; chunk < 50; ++chunk) {
        for (int k = 0; k < 40; ++k) {
            t += rng() % 3; // repeated times make delta cycles
            const unsigned which = rng() % 3;
            if (which == 0)
                g.sig(g.a).appendLogic(t, rng() % 2 ? "1" : "0");
            else if (which == 1)
                g.sig(g.b).appendLogic(t, rng() % 5 == 0 ? "X" : rng() % 2 ? "1" : "0");
            else
                g.sig(g.bus).appendLogic(t, std::string("0000") + (rng() % 2 ? "0101" : "0100"));
        }
        inc->update();
    }
    auto full = g.make("(bus(3 downto 0) = 5) or (a and not b)");
    // compare the value in effect at every time step
    for (Time q = 0; q <= t; ++q) {
        const std::size_t i = inc->signal().holdIndex(q), j = full->signal().holdIndex(q);
        REQUIRE((i == kNoIndex) == (j == kNoIndex));
        if (i != kNoIndex)
            REQUIRE(inc->signal().bits(i) == full->signal().bits(j));
    }
}

TEST_CASE("expression: dataset names and searching the result") {
    Fixture f;
    auto ref = std::make_shared<WaveStore>();
    const ScopeId tb = ref->addScope(kRootScope, "tb");
    Signal& ra = ref->mutableSignal(ref->addSignal(tb, "a", SignalKind::Logic, 1));
    ra.appendLogic(0, "0");
    ra.appendLogic(10, "1");
    ra.appendLogic(30, "0");
    REQUIRE(f.space.addDataset("ref", ref).empty());
    f.sig(f.a).appendLogic(0, "0");
    f.sig(f.a).appendLogic(12, "1");
    f.sig(f.a).appendLogic(30, "0");
    ref->extendTimeRange(30);
    f.store->extendTimeRange(30);

    auto d = f.make("ref:/tb/a xor /tb/a");
    CHECK(changes(d->signal()) == C{{0, "0"}, {10, "1"}, {12, "0"}});
    // the result is a normal signal for the searches
    CHECK(findEdge(SearchTarget{&d->signal(), -1}, std::nullopt, SearchDirection::Forward,
                   EdgeKind::Rising) == Time{10});
    CHECK(f.make("ref:tb.a = a")->signal().changeCount() == 3);
}

TEST_CASE("expression: the result ends with the shortest waveform and goes on with it") {
    // The last value of every time step, without repeats: what a reader sees
    const auto steps = [](const Signal& s) {
        std::vector<std::pair<Time, std::string>> last, out;
        for (std::size_t i = 0; i < s.changeCount(); ++i) {
            if (!last.empty()) {
                REQUIRE(s.time(i) >= last.back().first); // never back in time
                if (s.time(i) == last.back().first)
                    last.pop_back();
            }
            last.emplace_back(s.time(i), s.bits(i));
        }
        for (const auto& c : last)
            if (out.empty() || out.back().second != c.second)
                out.push_back(c);
        return out;
    };
    const auto addSignals = [](WaveStore& st) {
        const ScopeId tb = st.addScope(kRootScope, "tb");
        st.addSignal(tb, "a", SignalKind::Logic, 1);
        st.addSignal(tb, "v", SignalKind::Logic, 4);
        st.extendTimeRange(0);
    };
    const auto grow = [](WaveStore& st, std::mt19937& rng, Time& t, unsigned changes) {
        for (unsigned i = 0; i < changes; ++i) {
            t += rng() % 3 == 0 ? rng() % 9 : 0; // else a delta cycle
            Signal& s = st.mutableSignal(static_cast<SignalId>(rng() % 2));
            std::string v;
            for (std::uint32_t b = 0; b < s.width(); ++b)
                v += "01X"[rng() % 20 == 0 ? 2 : rng() % 2];
            s.appendLogic(t, v);
        }
        st.extendTimeRange(t);
    };
    const char* exprs[] = {"tb.a xor ref:tb.a", "tb.v & ref:tb.v", "ref:tb.v = tb.v", "tb.v + 1",
                           "ref:tb.a and other:tb.a"};
    for (const unsigned length :
         {0u, 60u, 1500u, 20000u}) { // of the dataset; the live run has about 1500 changes
        for (std::uint32_t seed = 1; seed <= 4; ++seed) {
            INFO("dataset of " << length << ", seed " << seed);
            std::mt19937 rng(seed);
            WaveSpace space;
            auto live = std::make_shared<WaveStore>(), ref = std::make_shared<WaveStore>(),
                 other = std::make_shared<WaveStore>();
            Time now = 0, refEnd = 0, otherEnd = 0;
            for (WaveStore* st : {live.get(), ref.get(), other.get()})
                addSignals(*st);
            grow(*ref, rng, refEnd, length);
            grow(*other, rng, otherEnd, 300);
            space.setCurrent(live);
            REQUIRE(space.addDataset("ref", ref).empty());
            REQUIRE(space.addDataset("other", other).empty());
            std::vector<std::unique_ptr<ExpressionSignal>> rows;
            for (const char* e : exprs)
                rows.push_back(ExpressionSignal::create(e, space).value());
            for (int poll = 0; poll < 60; ++poll) {
                if (poll ==
                    30) { // a restart, with a new run that is at once longer or shorter than the old one
                    live->clearValues();
                    live->extendTimeRange(0);
                    now = 0;
                    grow(*live, rng, now, seed % 2 ? 2000 : 1);
                }
                grow(*live, rng, now, rng() % 50);
                for (std::size_t k = 0; k < rows.size(); ++k) {
                    INFO("poll " << poll << ", " << exprs[k]);
                    rows[k]->update();
                    const auto fresh = ExpressionSignal::create(exprs[k], space).value();
                    const auto got = steps(rows[k]->signal());
                    REQUIRE(got == steps(fresh->signal()));
                    REQUIRE(rows[k]->end() == fresh->end());
                    if (!got.empty())
                        REQUIRE(got.back().first <= rows[k]->end());
                }
            }
            CHECK(rows[0]->end() == std::min(now, refEnd));
        }
    }
}

TEST_CASE("expression: every way to write a number") {
    Fixture f;
    f.sig(f.bus).appendLogic(0, "00011010"); // 26
    f.sig(f.cnt).appendLogic(0, "0000000000011010");
    f.sig(f.v).appendReal(0, 1500.0);
    f.sig(f.a).appendLogic(0, "1");
    for (const char* text :
         {"bus = 26",      "bus = 2_6",    "bus = 3#222#",  "bus = 5#101",   "bus = 12#2_2#",   "bus = 8#32#",
          "bus = 0b11010", "bus = 0o32",   "bus = o\"32\"", "bus = X\"1A\"", "bus = 'h1A",      "bus = 'd26",
          "bus = 8'd2_6",  "bus = 8'sh1a", "bus = 8'o32",   "bus = 10'h1A",  "bus = 4'hA + 16", "v = 1500.0",
          "v = 1.5e3",     "v = 15E2",     "v = 1_500.0",   "v = 15000e-1",  "v = 1.5e+3",      "a = '1'",
          "cnt = bus",     "bus >= 26",    "bus < 27",      "bus + 1 = 27"}) {
        INFO(text);
        CHECK(changes(f.make(text)->signal()) == C{{0, "1"}});
    }
    // A width in front cuts the value or fills it, with the unknown bit when that is the first one.
    CHECK(changes(f.make("bus & 4'hFA")->signal()) == C{{0, "000110101010"}});
    CHECK(changes(f.make("a & 6'bx1")->signal()) == C{{0, "1XXXXX1"}});
    CHECK(changes(f.make("a & 6'b1")->signal()) == C{{0, "1000001"}});
    CHECK(changes(f.make("a & 'd5")->signal()) == C{{0, "1101"}});
}

TEST_CASE("expression: wrong numbers and wrong syntax are errors") {
    Fixture f;
    const std::vector<std::pair<const char*, const char*>> wrong = {
        {"bus = 5#17", "bad digit '7'"},
        {"bus = 5#", "digits expected"},
        {"bus = 16##", "digits expected"},
        {"bus = 1#0#", "base must be 2 to 16"},
        {"bus = 17#0#", "base must be 2 to 16"},
        {"bus = 0'h1", "bad width"},
        {"bus = 5000'h1", "bad width"},
        {"bus = 8'q1", "expected h, b, o or d"},
        {"bus = 8'd", "bad decimal digits"},
        {"bus = 8'd99999999999999999999", "bad decimal digits"},
        {"bus = 99999999999999999999", "too large"},
        {"bus = 12#99999999999999999999999#", "too large"},
        {"a = '7'", "bad bit '7'"},
        {"state = \"idle", "unterminated string"},
        {"bus = x\"1A", "unterminated bit string"},
        {"bus = \"\"", "empty bit string"},
        {"bus(", "bit index expected"},
        {"bus(a)", "bit index expected"},
        {"bus(99999999999)", "too large"},
        {"bus(3", "')' expected"},
        {"bus[3", "']' expected"},
        {"bus(3 downto", "bit index expected"},
        {"signed(bus", "')' expected"},
        {"signed(v)", "needs a bit vector"},
        {"signed(nosuch)", "unknown signal"},
        {"{a, b", "'}' or ',' expected"},
        {"{a, v}", "only bit vectors can be concatenated"},
        {"{a, nosuch}", "unknown signal"},
        {"a & v", "only bit vectors can be concatenated"},
        {"v(1)", "only bit vectors can be indexed"},
        {"-state", "cannot negate text"},
        {"~v", "needs a bit vector"},
        {"!state", "needs a bit vector or a number"},
        {"not nosuch", "unknown signal"},
        {"nosuch and a", "unknown signal"},
        {"state < \"run\"", "text can only be compared for equality"},
        {"state && a", "needs bit vectors or numbers"},
        {"a and 12", "a and 12"},
        {"a = 12 34", "unexpected '34'"},
        {"a 1.5", "unexpected"},
        {"a \"x\"", "unexpected '\"x\"'"},
    };
    for (const auto& [text, message] : wrong) {
        INFO(text);
        const auto r = Expression::compile(text, f.space.resolver());
        if (std::string(message) == text)
            continue; // either answer will do, but no crash
        CHECK_FALSE(r.ok());
        if (!r.ok()) {
            INFO(r.error());
            CHECK(r.error().find(message) != std::string::npos);
        }
    }
}

TEST_CASE("expression: nor, xnor, signed comparisons and conversions of reals") {
    Fixture f;
    f.sig(f.a).appendLogic(0, "0");
    f.sig(f.b).appendLogic(0, "0");
    f.sig(f.a).appendLogic(10, "1");
    f.sig(f.b).appendLogic(20, "1");
    CHECK(changes(f.make("a nor b")->signal()) == C{{0, "1"}, {10, "0"}});
    CHECK(changes(f.make("a xnor b")->signal()) == C{{0, "1"}, {10, "0"}, {20, "1"}});
    f.sig(f.v).appendReal(0, -2.5);
    f.sig(f.v).appendReal(10, 0.0);
    CHECK(changes(f.make("!v")->signal()) == C{{0, "0"}, {10, "1"}});
    CHECK(changes(f.make("v && a")->signal()) == C{{0, "0"}});
    CHECK(changes(f.make("v < 0")->signal()) == C{{0, "1"}, {10, "0"}});
    auto minus = f.make("-v");
    REQUIRE(minus->signal().kind() == SignalKind::Real);
    CHECK(minus->signal().real(0) == 2.5);
    CHECK(minus->expression().describe() == "real");
    f.sig(f.state).appendText(0, "x");
    CHECK(f.make("state")->expression().describe() == "text");
}

TEST_CASE("expression: a minus after a based literal is a subtraction") {
    Fixture f;
    f.sig(f.bus).appendLogic(0, "00000100");
    // '-' is a digit (don't care) only between quotes; "0x5-1" was read as one number of eight bits
    for (const char* text : {"bus = 0x5-1", "bus = 8'h5-1", "bus = 'b101-1", "bus = 16#5#-1", "bus = 16#5-1",
                             "bus = 0b101-1", "bus = 5-1"}) {
        INFO(text);
        CHECK(changes(f.make(text)->signal()) == C{{0, "1"}});
    }
    CHECK(changes(f.make("bus & b\"1-0\"")->signal()) == C{{0, "000001001-0"}});
}

TEST_CASE("expression: an error inside an operand is the one reported") {
    Fixture f;
    const std::vector<std::pair<const char*, const char*>> wrong = {
        {"a and )", "unexpected ')'"},
        {"a = )", "unexpected ')'"},
        {") = a", "unexpected ')'"},
        {"not )", "unexpected ')'"},
        {"+ )", "unexpected ')'"},
        {"signed( )", "unexpected ')'"},
        {"( )", "unexpected ')'"},
        {"{ }", "unexpected '}'"},
        {"(a", "')' expected"},
        {"bus(1 to", "bit index expected"},
        {"bus[1:", "bit index expected"},
        {"bus(9)", "outside the 8 bit value"},
        {"bus(1 downto 3)", "empty range"},
        {"a # b", "#"},
        {"bus = 16#1L#", "bad digit 'L'"},
        {"bus = x\"1H\"", "bad digit 'H'"},
        {"bus = nosuch", "unknown signal 'nosuch'"},
        {"nosuch = bus", "unknown signal 'nosuch'"},
        {"bus = \"01q\"", "is not a bit string"},
        {"\"01q\" = bus", "is not a bit string"},
        {"bus = (nosuch and a)", "unknown signal 'nosuch'"},
        {"(nosuch and a) = bus", "unknown signal 'nosuch'"},
        {"nosuch(1)", "unknown signal 'nosuch'"},
        {"a and nosuch", "unknown signal 'nosuch'"},
        {"state = 1", "text can only be compared with text"},
        {"state + 1", "cannot add or subtract text"},
    };
    for (const auto& [text, message] : wrong) {
        INFO(text);
        const std::string e = f.error(text);
        INFO(e);
        CHECK(e.find(message) != std::string::npos);
        CHECK(e.rfind("col ", 0) == 0);
    }
    CHECK(f.error("a and )").rfind("col 7:", 0) == 0);
}

TEST_CASE("expression: bit strings as operands, a repeated signal and a moved expression") {
    Fixture f;
    f.sig(f.a).appendLogic(0, "1");
    f.sig(f.bus).appendLogic(0, "10000001");
    CHECK(changes(f.make("a & \"0_1\"")->signal()) == C{{0, "101"}});
    CHECK(changes(f.make("\"01\" = {a, a}")->signal()) == C{{0, "0"}});
    CHECK(changes(f.make("+bus")->signal()) == C{{0, "10000001"}});
    CHECK(changes(f.make("bus xor bus")->signal()) == C{{0, "00000000"}});

    auto one = Expression::compile("a and a", f.space.resolver());
    auto two = Expression::compile("bus + 1", f.space.resolver());
    REQUIRE(one.ok());
    REQUIRE(two.ok());
    Expression e = std::move(one).value();
    CHECK(e.describe() == "1 bit");
    e = std::move(two).value();
    CHECK(e.describe() == "8 bit vector");
    CHECK(e.resultKind() == SignalKind::Logic);
}

TEST_CASE("expression: reals against vectors, and what is not known yet") {
    Fixture f;
    f.sig(f.bus).appendLogic(0, "11111110"); // -2 signed, 254 unsigned
    f.sig(f.a).appendLogic(0, "0");
    f.sig(f.v).appendReal(10, 0.5);
    f.sig(f.v).appendReal(20, 2.0);
    f.sig(f.bus).appendLogic(30, "0000001X");
    f.sig(f.a).appendLogic(30, "1");
    CHECK(changes(f.make("signed(bus) < 0.5")->signal()) == C{{0, "1"}, {30, "X"}});
    CHECK(changes(f.make("bus < 0.5")->signal()) == C{{0, "0"}, {30, "X"}});
    CHECK(changes(f.make("{v >= 2.0, a}")->signal()) == C{{0, "X0"}, {10, "00"}, {20, "10"}, {30, "11"}});
    CHECK(changes(f.make("{v <= 0.5, a}")->signal()) == C{{0, "X0"}, {10, "10"}, {20, "00"}, {30, "01"}});
    // Exact comparisons always have an answer
    CHECK(changes(f.make("{v === 0.5, a}")->signal()) == C{{0, "00"}, {10, "10"}, {20, "00"}, {30, "01"}});
    CHECK(changes(f.make("{v !== 0.5, a}")->signal()) == C{{0, "10"}, {10, "00"}, {20, "10"}, {30, "11"}});
    CHECK(changes(f.make("v === v")->signal()).front().second == "1");
}

TEST_CASE("expression: texts of any length compare, before the first value too") {
    Fixture f;
    f.sig(f.a).appendLogic(0, "0");
    f.sig(f.state).appendText(10, "run");
    f.sig(f.state).appendText(20, "RUNNING");
    f.store->extendTimeRange(30);
    CHECK(changes(f.make("(state = run) and '1'")->signal()).back().second == "0");
    CHECK(changes(f.make("(state = running) or a")->signal()) == C{{0, "0"}, {20, "1"}});
    CHECK(changes(f.make("(state = cat) or a")->signal()) == C{{0, "0"}});           // as long as "run"
    CHECK(changes(f.make("(state === \"running\") or a")->signal()) == C{{0, "0"}}); // the case counts
    CHECK(changes(f.make("(state /= run) and not a")->signal()) == C{{0, "1"}, {10, "0"}, {20, "1"}});
}
