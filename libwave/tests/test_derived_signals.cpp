// SPDX-License-Identifier: GPL-3.0-or-later
// Bits of a vector and virtual buses that follow their signals: however the data is cut into updates, the
// result is the one a plain evaluation from the first change gives.
#include <lvdwave/derived_signals.hpp>
#include <lvdwave/lod.hpp>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace lvd::wave;

namespace {

using Rng = std::mt19937_64;

struct Change {
    Time time;
    std::string value;
    bool operator==(const Change&) const = default;
};

std::vector<Change> changesOf(const Signal& s) {
    std::vector<Change> out;
    for (std::size_t i = 0; i < s.changeCount(); ++i)
        out.push_back({s.time(i), s.bits(i)});
    return out;
}

/// One bit as the change list of the signal has it.
std::vector<Change> bitReference(const Signal& s, std::uint32_t bit) {
    std::vector<Change> out;
    for (const std::size_t i : s.bitChanges(bit))
        out.push_back({s.time(i), std::string(1, toChar(s.bit(i, bit)))});
    return out;
}

/// The bus looked up at every time at which a member changes.
std::vector<Change> busReference(const WaveSpace& space, const std::vector<BusMember>& members,
                                 Time until = DerivedSignals::kEverything) {
    std::set<Time> times;
    for (const BusMember& m : members)
        if (const Signal* s = space.findPath(m.path); s != nullptr && s->kind() == SignalKind::Logic)
            for (std::size_t i = 0; i < s->changeCount(); ++i)
                if (s->time(i) <= until && (m.bit < 0 || static_cast<std::uint32_t>(m.bit) < s->width()))
                    times.insert(s->time(i));
    std::vector<Change> out;
    for (const Time t : times) {
        std::string v;
        for (const BusMember& m : members) {
            const Signal* s = space.findPath(m.path);
            if (s == nullptr) {
                v += 'U';
                continue;
            }
            if (s->kind() != SignalKind::Logic)
                continue;
            const std::size_t i = s->holdIndex(t);
            const bool outside = m.bit >= 0 && static_cast<std::uint32_t>(m.bit) >= s->width();
            if (i == kNoIndex || outside)
                v += std::string(m.bit >= 0 ? 1 : s->width(), 'U');
            else if (m.bit >= 0)
                v += toChar(s->bit(i, static_cast<std::uint32_t>(m.bit)));
            else
                v += s->bits(i);
        }
        if (out.empty() || out.back().value != v)
            out.push_back({t, v});
    }
    return out;
}

std::string randomValue(Rng& r, std::uint32_t width, int style) {
    static const char kNine[] = "01XZUWLH-";
    std::string v;
    for (std::uint32_t b = 0; b < width; ++b)
        v += style == 0 || r() % 40 != 0 ? "01"[r() % 2] : kNine[r() % 9];
    if (r() % 5 == 0) // mostly weak levels, which count as 0 and 1 in numbers
        for (char& c : v)
            c = c == '0' ? 'L' : c == '1' ? 'H' : c;
    return v;
}

/// A design with signals of several widths that grows by random pieces, with delta cycles and repeated
/// values.
struct Growing {
    std::shared_ptr<WaveStore> store = std::make_shared<WaveStore>();
    WaveSpace space;
    std::vector<SignalId> ids;
    Rng rng;
    Time now = 0;

    explicit Growing(std::uint64_t seed)
        : rng(seed) {
        const ScopeId top = store->addScope(kRootScope, "t");
        for (const auto& [name, width] : std::vector<std::pair<const char*, std::uint32_t>>{
                 {"a", 1}, {"b", 1}, {"v", 8}, {"w", 64}, {"x", 100}})
            ids.push_back(store->addSignal(top, name, SignalKind::Logic, width));
        ids.push_back(store->addSignal(top, "r", SignalKind::Real, 64));
        space.setCurrent(store);
    }
    const Signal& at(const char* path) const { return *space.findPath(path); }

    void grow(std::size_t changes) {
        for (std::size_t i = 0; i < changes; ++i) {
            now += rng() % 3 == 0 ? rng() % 50 : 0; // else another delta cycle
            Signal& s = store->mutableSignal(ids[rng() % ids.size()]);
            if (s.kind() == SignalKind::Real)
                s.appendReal(now, static_cast<double>(rng() % 100));
            else if (s.changeCount() != 0 && rng() % 8 == 0)
                s.appendLogic(now, s.bits(s.changeCount() - 1));
            else
                s.appendLogic(now, randomValue(rng, s.width(), static_cast<int>(rng() % 3)));
            store->extendTimeRange(now);
        }
    }
    void restart() {
        store->clearValues();
        now = 0;
    }
};

std::vector<std::vector<BusMember>> busesOf() {
    std::vector<BusMember> mixed = {"t.a",
                                    BusMember("t.v", 7),
                                    "t.nope",
                                    BusMember("t.v", 0),
                                    "t.r",
                                    "t.b",
                                    BusMember("t.v", 7),
                                    BusMember("t.x", 99),
                                    BusMember("t.a", 5)};
    return {{"t.a"},
            {"t.a", "t.b"},
            {"t.v"},
            {"t.a", "t.w"},
            {"t.w", "t.x", "t.v"},
            {"t.w"},
            mixed,
            {"t.no"},
            {"t.r"},
            {"t.v", "t.v"},
            {"t.v", "t.r"},
            {BusMember("t.v", 3), BusMember("t.w", 63), BusMember("t.w", 0)}};
}

} // namespace

TEST_CASE("derived signals do not depend on how the data was cut into updates") {
    for (std::uint64_t seed = 1; seed <= 12; ++seed) {
        INFO("seed " << seed);
        Growing g(seed);
        SignalBits v(g.at("t.v")), w(g.at("t.w")), x(g.at("t.x"));
        std::vector<std::unique_ptr<BusSignal>> buses;
        for (const auto& members : busesOf())
            buses.push_back(std::make_unique<BusSignal>(g.space, members));
        const Signal* address = &v.bit(3);

        const auto check = [&] {
            for (auto [bits, path] : {std::pair{&v, "t.v"}, {&w, "t.w"}, {&x, "t.x"}})
                for (std::uint32_t b = 0; b < g.at(path).width(); b += b % 7 + 1)
                    REQUIRE(changesOf(bits->bit(b)) == bitReference(g.at(path), b));
            const auto members = busesOf();
            for (std::size_t k = 0; k < buses.size(); ++k) {
                INFO("bus " << k);
                REQUIRE(changesOf(buses[k]->signal()) == busReference(g.space, members[k]));
            }
        };
        for (int run = 0; run < 3; ++run) {
            for (int poll = 0; poll < 25; ++poll) {
                g.grow(g.rng() % (poll % 5 == 0 ? 3000 : 20));
                // Some updates stop early
                const std::size_t limit = g.rng() % 2 ? 1 + g.rng() % 500 : kNoIndex;
                std::vector<DerivedSignals*> all = {&v, &w, &x};
                for (const auto& b : buses)
                    all.push_back(b.get());
                for (DerivedSignals* d : all) {
                    const bool done = d->update(limit);
                    REQUIRE(done == d->complete());
                    REQUIRE((done || limit != kNoIndex));
                }
            }
            v.update();
            w.update();
            x.update();
            for (const auto& b : buses)
                REQUIRE(b->update());
            check();
            // The next run is sometimes longer than the last one before anybody looks
            g.restart();
            g.grow(run == 0 ? 60000 : 10);
        }
        CHECK(address == &v.bit(3));
    }
}

TEST_CASE("a derived signal is right up to the time it names") {
    Growing g(77);
    g.grow(20000);
    const std::vector<BusMember> members = {"t.v", "t.a", BusMember("t.w", 5)};
    BusSignal bus(g.space, members);
    SignalBits bits(g.at("t.v"));
    CHECK_FALSE(bus.complete());
    CHECK(bus.signal().changeCount() == 0);
    const auto upTo = [](std::vector<Change> all, Time t) {
        std::erase_if(all, [&](const Change& c) { return c.time > t; });
        return all;
    };
    const auto busAll = busReference(g.space, members);
    const auto bitAll = bitReference(g.at("t.v"), 2);
    int steps = 0;
    while (!bus.update(100) || !bits.update(100)) {
        ++steps;
        if (!bus.complete())
            REQUIRE(upTo(changesOf(bus.signal()), bus.knownUntil()) == upTo(busAll, bus.knownUntil()));
        if (!bits.complete())
            REQUIRE(upTo(changesOf(bits.bit(2)), bits.knownUntil()) == upTo(bitAll, bits.knownUntil()));
    }
    CHECK(steps > 10);
    CHECK(changesOf(bus.signal()) == busAll);
}

TEST_CASE("weak and unknown levels of a bus stay as they are") {
    WaveStore st;
    Signal& v = st.mutableSignal(st.addSignal(kRootScope, "v", SignalKind::Logic, 9));
    v.appendLogic(0, "000000000");
    v.appendLogic(1, "LLLLLLLLL"); // the same number, not the same value
    v.appendLogic(2, "01XZUWLH-");
    v.appendLogic(3, "HHHHHHHHH");
    v.appendLogic(4, "111111111");
    WaveSpace space;
    space.setCurrent(std::shared_ptr<const WaveStore>(std::shared_ptr<const WaveStore>(), &st));
    BusSignal bus(space, {"v"});
    SignalBits bits(v);
    REQUIRE(bus.update());
    REQUIRE(bits.update());
    CHECK(changesOf(bus.signal()) == changesOf(v));
    for (std::uint32_t b = 0; b < 9; ++b)
        CHECK(changesOf(bits.bit(b)) == bitReference(v, b));
    CHECK(changesOf(bits.bit(0)) == std::vector<Change>{{0, "0"}, {1, "L"}, {2, "-"}, {3, "H"}, {4, "1"}});
}

TEST_CASE("later delta cycles replace the last change of a bus and its number") {
    WaveStore st;
    Signal& a = st.mutableSignal(st.addSignal(kRootScope, "a", SignalKind::Logic, 4));
    WaveSpace space;
    space.setCurrent(std::shared_ptr<const WaveStore>(std::shared_ptr<const WaveStore>(), &st));
    BusSignal bus(space, {"a"});
    NumericIndex idx = NumericIndex::build(bus.signal());
    for (Time t = 0; t < 15; ++t)
        a.appendLogic(t, t % 2 ? "0001" : "0010");
    a.appendLogic(20, "1111");
    bus.update();
    idx.update(bus.signal());
    CHECK(idx.range(0, idx.size()).max == 15.0);
    a.appendLogic(20, "0011"); // the same time step
    bus.update();
    idx.update(bus.signal());
    CHECK(bus.signal().changeCount() == 16);
    CHECK(idx.range(0, idx.size()).max == 3.0);
    a.appendLogic(20, "0010"); // back to what it was: no change at all
    bus.update();
    idx.update(bus.signal());
    CHECK(bus.signal().changeCount() == 15);
    CHECK(idx.size() == 15);
    CHECK(idx.range(0, idx.size()).max == 2.0);
    a.appendLogic(20, "0111");
    bus.update();
    idx.update(bus.signal());
    CHECK(bus.signal().changeCount() == 16);
    CHECK(idx.range(0, idx.size()).max == 7.0);
}

TEST_CASE("a bus of a running simulation and a longer dataset ends with the simulation") {
    Growing live(5), ref(6);
    ref.grow(30000);
    live.grow(100);
    REQUIRE(live.space.addDataset("ref", ref.store).empty());
    const std::vector<BusMember> members = {"t.v", "ref:t.v", BusMember("ref:t.w", 12), "gone:t.v"};
    BusSignal bus(live.space, members);
    for (int poll = 0; poll < 40; ++poll) {
        REQUIRE(bus.update());
        REQUIRE(changesOf(bus.signal()) == busReference(live.space, members, live.store->endTime()));
        if (poll == 20) {
            live.restart(); // the dataset stays
            live.store->extendTimeRange(0);
        }
        live.grow(live.rng() % 300);
    }
}

TEST_CASE("derived signals give their memory back at a restart") {
    Growing g(9);
    g.grow(60000);
    SignalBits bits(g.at("t.x"));
    BusSignal bus(g.space, {"t.w", "t.x"});
    bits.update();
    bus.update();
    const std::size_t full = bits.memoryBytes() + bus.memoryBytes();
    g.restart();
    bits.update();
    bus.update();
    CHECK(bits.bit(0).changeCount() == 0);
    CHECK(bits.memoryBytes() + bus.memoryBytes() < full);
}

TEST_CASE("derived signals of a cleared source know nothing until they are updated") {
    WaveStore st;
    const SignalId v = st.addSignal(kRootScope, "v", SignalKind::Logic, 2);
    const SignalId text = st.addSignal(kRootScope, "s", SignalKind::String, 0);
    st.mutableSignal(v).appendLogic(0, "01");
    st.mutableSignal(v).appendLogic(10, "10");
    st.mutableSignal(text).appendText(5, "on");
    st.extendTimeRange(20);
    WaveSpace space;
    space.setCurrent(std::shared_ptr<const WaveStore>(std::shared_ptr<const WaveStore>(), &st));
    SignalBits bits(st.signal(v));
    BusSignal bus(space, {"v"});
    bits.update();
    bus.update();
    CHECK(bits.knownUntil() >= 10);
    CHECK(bus.knownUntil() >= 10);
    st.mutableSignal(v).clearChanges(std::make_shared<BlockArena>());
    CHECK(bits.knownUntil() == 0);
    CHECK(bus.knownUntil() == 0);

    SignalBits none(st.signal(text)); // a text has no bits: there is nothing to read
    CHECK(none.update());
    CHECK(none.memoryBytes() == 0);
}
