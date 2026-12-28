// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/compare.hpp>
#include <lvdwave/derived_signals.hpp>
#include <lvdwave/expression.hpp>
#include <lvdwave/list_index.hpp>
#include <lvdwave/live_reader.hpp>
#include <lvdwave/memory.hpp>
#include <lvdwave/search.hpp>
#include <lvdwave/wave_space.hpp>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

using namespace lvd::wave;
namespace fs = std::filesystem;

namespace {

Signal bitSignal() {
    return Signal("s", kRootScope, SignalKind::Logic, 1);
}

struct Stream {
    fs::path path;
    LiveReader reader;
    WaveStore store;
    explicit Stream(const char* name)
        : path(fs::temp_directory_path() / name)
        , reader(path.string()) {
        fs::remove(path);
    }
    ~Stream() { fs::remove(path); }
    PollResult send(const std::string& text) {
        {
            std::ofstream f(path, std::ios::binary | std::ios::app);
            f << text;
        }
        auto r = reader.poll(store);
        REQUIRE(r.ok());
        return r.value();
    }
    const Signal& signal(const char* path_) const { return store.signal(store.findSignal(path_)); }
};

const char* kDefs =
    "LVW 1\nTS -15\nS 12 top\nV 1 23 1 L a\nV 2 1 8 L b\nV 3 3 64 R r\nV 4 21 0 S s\nV 1 23 1 L a2\nU\nE\n";

} // namespace

TEST_CASE("a signal without gaps is recorded everywhere") {
    Signal s = bitSignal();
    REQUIRE(s.gaps().empty());
    REQUIRE(s.recording());
    REQUIRE(s.recordedAt(0));
    REQUIRE_FALSE(s.neverRecorded());
    s.appendLogic(5, "1");
    REQUIRE(s.holdIndex(4) == kNoIndex);
    REQUIRE(s.holdIndex(100) == 0);
    REQUIRE_FALSE(s.gaps().before(0));
    REQUIRE_FALSE(s.gaps().before(1));
    REQUIRE(s.gaps().partAt(7)->to == Gap::kOpen);
}

TEST_CASE("gaps end the hold of a value and separate the changes") {
    Signal s = bitSignal();
    s.appendLogic(0, "0");
    s.appendLogic(10, "1");
    s.stopRecording(21);
    s.stopRecording(25); // no effect
    REQUIRE_FALSE(s.recording());
    REQUIRE(s.holdIndex(20) == 1);
    REQUIRE(s.holdIndex(21) == kNoIndex);
    REQUIRE(s.holdIndex(1000) == kNoIndex);
    REQUIRE(s.gaps().before(2) == Gap{21, Gap::kOpen, 2});

    s.startRecording(40);
    REQUIRE(s.holdIndex(50) == kNoIndex); // its value has not come yet
    s.appendLogic(40, "0");
    REQUIRE(s.gaps().size() == 1);
    REQUIRE(s.gaps()[0] == Gap{21, 40, 2});
    REQUIRE(s.gaps().before(2) == Gap{21, 40, 2});
    REQUIRE_FALSE(s.gaps().before(1));
    REQUIRE(s.holdIndex(39) == kNoIndex);
    REQUIRE(s.holdIndex(40) == 2);
    REQUIRE(s.recordedAt(20));
    REQUIRE_FALSE(s.recordedAt(30));
    const auto part = s.gaps().partAt(45);
    REQUIRE(part);
    REQUIRE(part->from == 40);
    REQUIRE(part->to == Gap::kOpen);
    REQUIRE(part->first == 2);
    REQUIRE_FALSE(s.gaps().partAt(30));
}

TEST_CASE("empty gaps vanish and gaps without a change in between are one") {
    Signal s = bitSignal();
    s.appendLogic(10, "1");
    s.stopRecording(11);
    s.startRecording(10); // on again at the same time
    REQUIRE(s.gaps().empty());
    s.stopRecording(20);
    s.startRecording(30);
    s.stopRecording(31);
    REQUIRE(s.gaps().size() == 1);
    REQUIRE(s.gaps()[0].from == 20);
    s.startRecording(35);
    REQUIRE(s.gaps().size() == 1);
    REQUIRE(s.gaps()[0] == Gap{20, 35, 1});
}

TEST_CASE("clearing keeps whether the signal is recorded") {
    Signal s = bitSignal();
    s.appendLogic(0, "0");
    s.stopRecording(5);
    s.startRecording(9);
    s.appendLogic(9, "1");
    s.clearChanges();
    REQUIRE(s.gaps().empty());
    s.appendLogic(3, "1");
    s.stopRecording(7);
    s.clearChanges();
    REQUIRE(s.neverRecorded());
    REQUIRE(s.gaps()[0] == Gap{0, Gap::kOpen, 0});
}

TEST_CASE("W records switch the recording of signals") {
    Stream f("lvdwave_gaps_basic.lvw");
    auto p = f.send(std::string(kDefs) + "W 1 4 0\n");
    REQUIRE(p.badLines == 0);
    REQUIRE(p.recordingChanged);
    REQUIRE(p.changed());
    const Signal& a = f.signal("top.a");
    const Signal& b = f.signal("top.b");
    REQUIRE(a.neverRecorded());
    REQUIRE_FALSE(f.store.recording(f.store.findSignal("top.a2")));

    p = f.send(
        "W 1 1 1\n#0\n1 L 0\n#10\n1 L 1\nW 2 1 1\n2 L 00000001\n#15\nW 1 1 0\n#30\nW 1 1 0\n2 L 11111111\n");
    REQUIRE(p.badLines == 0);
    REQUIRE(a.gaps().size() == 1);
    REQUIRE(a.gaps()[0] == Gap{16, Gap::kOpen, 2});
    REQUIRE(a.holdIndex(15) == 1);
    REQUIRE(b.gaps()[0] == Gap{0, 10, 0});
    REQUIRE(b.changeCount() == 2);
    REQUIRE(f.signal("top.r").neverRecorded());

    p = f.send("W 1 1 1\n1 L 0\n#40\n1 L 1\n");
    REQUIRE(p.badLines == 0);
    REQUIRE(a.gaps()[0] == Gap{16, 30, 2});
    REQUIRE(a.holdIndex(29) == kNoIndex);
    REQUIRE(a.holdIndex(30) == 2);
}

TEST_CASE("the state of recording survives a restart") {
    Stream f("lvdwave_gaps_restart.lvw");
    f.send(std::string(kDefs) + "W 1 4 0\nW 2 1 1\n#0\n2 L 0\n#9\n2 L 1\nW 1 1 1\n1 L 1\n#20\nW 2 1 0\n");
    const auto p = f.send("R 4\nW 6 3 0\n#0\n5 L 0\n");
    REQUIRE(p.badLines == 0);
    REQUIRE(f.signal("top.a").gaps().empty());
    REQUIRE(f.signal("top.a").changeCount() == 1);
    REQUIRE(f.signal("top.b").neverRecorded());
    REQUIRE(f.send("W 2 1 1\n").badLines == 1); // a handle of the old run
    REQUIRE(f.send("#7\nW 6 1 1\n6 L 1\n").badLines == 0);
    REQUIRE(f.signal("top.b").gaps()[0] == Gap{0, 7, 0});
}

TEST_CASE("W records that do not fit are skipped and change nothing") {
    Stream f("lvdwave_gaps_bad.lvw");
    REQUIRE(f.send("LVW 1\nTS -15\nV 1 23 1 L a\nV 2 23 1 L b\nW 1 1 0\nE\n").badLines == 1);
    const auto p = f.send(
        "W\nW 1\nW 1 1\nW 1 1 2\nW 0 1 0\nW 1 0 0\nW 1 3 0\nW 3 1 0\nW x 1 0\nW 2 18446744073709551615 0\n");
    REQUIRE(p.badLines == 10);
    REQUIRE_FALSE(p.changed());
    REQUIRE(f.signal("a").recording());
    // A value of a later time while nothing is recorded; one of the last recorded time still counts
    f.send("#5\nW 1 1 0\n1 L 1\n");
    REQUIRE(f.signal("a").changeCount() == 1);
    REQUIRE(f.signal("a").gaps()[0] == Gap{6, Gap::kOpen, 1});
    REQUIRE(f.send("#6\n1 L 0\n").badLines == 1);
}

TEST_CASE("many signals that are not recorded need no memory for it") {
    Stream f("lvdwave_gaps_many.lvw");
    std::string defs = "LVW 1\nTS -15\n";
    for (int i = 1; i <= 100000; ++i)
        defs += "V " + std::to_string(i) + " 23 1 L s" + std::to_string(i) + "\n";
    f.send(defs + "E\nW 1 100000 0\nW 500 20 1\n#0\n500 L 1\n");
    REQUIRE(f.store.signal(0).neverRecorded());
    REQUIRE(f.store.signal(505).recording());
    REQUIRE(f.store.memoryBytes() < 1000);
}

namespace {

/// A random stream over four signals of four bits with W records and restarts, and what each signal holds at
/// each time of the last run (-1: not recorded).
struct RandomStream {
    static constexpr std::size_t kSignals = 4, kEnd = 1200;
    std::string text;
    std::vector<std::vector<int>> model;
    std::vector<bool> on = std::vector<bool>(kSignals, true);

    RandomStream(std::mt19937& rng, bool startOff, int runs) {
        const auto pick = [&](std::size_t n) { return static_cast<std::size_t>(rng() % n); };
        text = "LVW 1\nTS -15\n";
        for (std::size_t i = 0; i < kSignals; ++i)
            text += "V " + std::to_string(i + 1) + " 1 4 L s" + std::to_string(i) + "\n";
        text += "E\n";
        if (startOff) {
            text += "W 1 4 0\n";
            on.assign(kSignals, false);
        }
        std::vector<int> value(kSignals, 0);
        std::size_t base = 0;
        const auto valueLine = [&](std::size_t k) {
            std::string line = std::to_string(base + k + 1) + " L ";
            for (int b = 3; b >= 0; --b)
                line += ((value[k] >> b) & 1) != 0 ? '1' : '0';
            return line + "\n";
        };
        const std::size_t often = 4 + pick(40);
        for (int run = 0; run < runs; ++run) {
            if (run > 0) {
                base += kSignals;
                text += "R " + std::to_string(base) + "\n";
                for (std::size_t k = 0; k < kSignals; ++k)
                    if (!on[k])
                        text += "W " + std::to_string(base + k + 1) + " 1 0\n";
            }
            model.assign(kSignals, std::vector<int>(kEnd, -1));
            for (std::size_t t = 0; t < kEnd; ++t) {
                std::string at;
                for (std::size_t k = 0; k < kSignals; ++k)
                    for (std::size_t n = t == 0 ? 1 : pick(4) == 0 ? 1 + pick(2) : 0; n > 0; --n) {
                        value[k] = static_cast<int>(pick(3) == 0 ? pick(16) : pick(3));
                        if (on[k])
                            at += valueLine(k);
                    }
                std::vector<bool> seen = on; // recorded at some moment of this time
                for (std::size_t n = pick(often) == 0 ? 1 + pick(3) : 0; n > 0; --n) {
                    const std::size_t first = pick(kSignals), count = 1 + pick(kSignals - first);
                    const bool to = pick(3) != 0;
                    at += "W " + std::to_string(base + first + 1) + " " + std::to_string(count) +
                          (to ? " 1\n" : " 0\n");
                    for (std::size_t k = first; k < first + count; ++k) {
                        if (to)
                            at += valueLine(k);
                        on[k] = to;
                        seen[k] = seen[k] || to;
                    }
                }
                if (!at.empty())
                    text += "#" + std::to_string(t) + "\n" + at;
                for (std::size_t k = 0; k < kSignals; ++k)
                    model[k][t] = seen[k] ? value[k] : -1;
            }
        }
        text += "#" + std::to_string(kEnd) + "\n";
    }
};

int heldAt(const Signal& s, Time t) {
    const std::size_t i = s.holdIndex(t);
    std::uint64_t v = 0;
    if (i == kNoIndex || !s.word(i, v))
        return -1;
    return static_cast<int>(v);
}

/// Does the signal hold these values (-1: not recorded)?
bool holds(const Signal& s, const std::vector<int>& want) {
    for (Time t = 0; t < want.size(); ++t)
        if (heldAt(s, t) != want[t] || s.recordedAt(t) != (want[t] >= 0))
            return false;
    // A gap knows the changes around it
    for (std::size_t g = 0; g < s.gaps().size(); ++g) {
        const Gap gap = s.gaps()[g];
        if (s.gaps().before(gap.next) != gap || (gap.next > 0 && s.time(gap.next - 1) >= gap.from) ||
            (gap.next < s.changeCount() && s.time(gap.next) != gap.to) ||
            (gap.next == s.changeCount()) != gap.open())
            return false;
    }
    return true;
}

/// All hits of a search from one end to the other.
template <class Find>
std::vector<Time> walk(SearchDirection dir, const Find& find) {
    std::vector<Time> out;
    for (std::optional<Time> t = find(std::nullopt, dir); t; t = find(t, dir))
        out.push_back(*t);
    if (dir == SearchDirection::Backward)
        std::reverse(out.begin(), out.end());
    return out;
}

} // namespace

TEST_CASE("random recording times agree with a simple model") {
    std::mt19937 rng(20261228);
    for (int round = 0; round < 60; ++round) {
        const RandomStream r(rng, round % 2 == 1, 1 + round % 3);
        Stream f("lvdwave_gaps_random.lvw");
        const std::size_t defs = r.text.find("E\n") + 2;
        f.send(r.text.substr(0, defs));
        const auto space = std::make_shared<WaveSpace>();
        space->setCurrent(std::shared_ptr<const WaveStore>(&f.store, [](const WaveStore*) {}));
        const auto sig = [&](SignalId id) -> const Signal& { return f.store.signal(id); };
        SignalBits bits(sig(0));
        BusSignal bus(*space, {{"s0", -1}, {"s1", 2}, {"s2", 0}});
        auto sum = ExpressionSignal::create("s0 + s1", *space).value();
        auto less = ExpressionSignal::create("s2 < s3", *space).value();
        SignalCompare diff(sig(2), sig(3)), late(sig(2), sig(3), {.tolerance = 5});
        NumericIndex index = NumericIndex::build(sig(0));
        ListIndex list(f.store, {&sig(1)}, &sig(1), {.trigger = ListTrigger::Signal});
        // In pieces that end anywhere, with everything that is made from the signals following
        for (std::size_t pos = defs; pos < r.text.size();) {
            const std::size_t n = std::min<std::size_t>(r.text.size() - pos, 1 + rng() % 6000);
            const auto p = f.send(r.text.substr(pos, n));
            REQUIRE(p.badLines == 0);
            pos += n;
            for (DerivedSignals* d :
                 {static_cast<DerivedSignals*>(&bits), static_cast<DerivedSignals*>(&bus)}) {
                while (!d->update(rng() % 2 == 0 ? 7 : 100000)) {
                }
                REQUIRE(d->complete());
            }
            sum->update();
            less->update();
            diff.update(f.store.endTime());
            late.update(f.store.endTime());
            index.update(sig(0));
            list.update();
        }

        const auto& m = r.model;
        const auto combine = [&](std::size_t a, std::size_t b, auto&& f2) {
            std::vector<int> out(m[0].size(), -1);
            for (std::size_t t = 0; t < out.size(); ++t)
                if (m[a][t] >= 0 && m[b][t] >= 0)
                    out[t] = f2(m[a][t], m[b][t]);
            return out;
        };
        for (SignalId k = 0; k < RandomStream::kSignals; ++k) {
            REQUIRE(sig(k).recording() == r.on[k]);
            REQUIRE(holds(sig(k), m[k]));
        }
        for (std::uint32_t b = 0; b < 4; ++b)
            REQUIRE(holds(bits.bit(b), combine(0, 0, [&](int v, int) { return (v >> b) & 1; })));
        auto wantBus = combine(0, 1, [](int a, int b) { return a << 2 | ((b >> 2) & 1) << 1; });
        for (std::size_t t = 0; t < wantBus.size(); ++t)
            wantBus[t] = wantBus[t] < 0 || m[2][t] < 0 ? -1 : wantBus[t] | (m[2][t] & 1);
        REQUIRE(holds(bus.signal(), wantBus));
        REQUIRE(holds(sum->signal(), combine(0, 1, [](int a, int b) { return (a + b) & 15; })));
        REQUIRE(holds(less->signal(), combine(2, 3, [](int a, int b) { return a < b ? 1 : 0; })));

        // Differences: runs of unequal values between gaps
        const auto unequal = combine(2, 3, [](int a, int b) { return a != b ? 1 : 0; });
        REQUIRE(holds(diff.differences(), unequal));
        std::vector<Time> starts, lateStarts;
        for (std::size_t t = 0; t < unequal.size(); ++t)
            if (unequal[t] == 1 && (t == 0 || unequal[t - 1] != 1)) {
                starts.push_back(t);
                std::size_t end = t;
                while (end < unequal.size() && unequal[end] == 1)
                    ++end;
                const bool open = end == unequal.size();
                if ((open ? f.store.endTime() : end) - t > 5)
                    lateStarts.push_back(t);
            }
        for (const auto dir : {SearchDirection::Forward, SearchDirection::Backward}) {
            const auto differences = [&](const SignalCompare& c) {
                return walk(dir, [&](auto from, auto d) { return findDifference(c, from, d); });
            };
            REQUIRE(differences(diff) == starts);
            REQUIRE(differences(late) == lateStarts);
            REQUIRE(diff.count() == starts.size());

            // Searches: an edge needs a recorded value right before it, or is the first value at time zero
            std::vector<Time> edges, rising, fives, crossings;
            for (std::size_t t = 0; t < m[0].size(); ++t) {
                const int v = m[0][t], before = t == 0 ? -1 : m[0][t - 1];
                if (v < 0)
                    continue;
                if (t == 0 || (before >= 0 && before != v))
                    edges.push_back(t);
                if ((v & 1) != 0 && (t == 0 || (before >= 0 && (before & 1) == 0)))
                    rising.push_back(t);
                if (v == 1 && before != 1)
                    fives.push_back(t);
                if (before >= 0 && (before >= 2) != (v >= 2))
                    crossings.push_back(t);
            }
            const SearchTarget whole{&sig(0), -1}, bit0{&sig(0), 0}, bitRow{&bits.bit(0), -1};
            REQUIRE(walk(dir, [&](auto from, auto d) { return findEdge(whole, from, d); }) == edges);
            for (const SearchTarget& target : {bit0, bitRow})
                REQUIRE(walk(dir, [&](auto from, auto d) {
                            return findEdge(target, from, d, EdgeKind::Rising);
                        }) == rising);
            ValueQuery q;
            q.pattern = ValuePattern::parse("1", Radix::Hex, SignalKind::Logic, 4).value();
            REQUIRE(walk(dir, [&](auto from, auto d) { return findValue(whole, q, from, d); }) == fives);
            ValueQuery x;
            x.condition = SearchCondition::CrossEither;
            x.threshold = 2;
            for (const NumericIndex* idx :
                 {static_cast<const NumericIndex*>(nullptr), static_cast<const NumericIndex*>(&index)})
                REQUIRE(walk(dir, [&](auto from, auto d) { return findValue(whole, x, from, d, idx); }) ==
                        crossings);
        }

        // The rows of a list with a trigger: its events, not the beginnings of recorded parts
        std::vector<Time> rows, wantRows;
        for (std::size_t i = 0; i < list.rowCount(); ++i)
            rows.push_back(list.rowTime(i));
        for (std::size_t i = 0; i < sig(1).changeCount(); ++i) {
            const Time t = sig(1).time(i);
            if ((t == 0 || m[1][t - 1] >= 0) && (wantRows.empty() || wantRows.back() != t))
                wantRows.push_back(t);
        }
        REQUIRE(rows == wantRows);
    }
}

TEST_CASE("made signals follow a gap without a change of any input") {
    Stream f("lvdwave_gaps_tail.lvw");
    f.send(std::string(kDefs) + "#0\n1 L 0\n2 L 00000011\n");
    WaveSpace space;
    space.setCurrent(std::shared_ptr<const WaveStore>(&f.store, [](const WaveStore*) {}));
    SignalBits bits(f.signal("top.b"));
    BusSignal bus(space, {{"top.a", -1}, {"top.b", 1}});
    auto e = ExpressionSignal::create("a or b(0)", space).value();
    SignalCompare c(f.signal("top.a"), f.signal("top.a"));
    const auto update = [&] {
        bits.update();
        bus.update();
        e->update();
        c.update(f.store.endTime());
    };
    update();
    f.send("#10\nW 1 2 0\n#50\n");
    REQUIRE(bits.knownUntil() == 10);
    REQUIRE(bus.knownUntil() == 10);
    update();
    for (const Signal* s : {&bits.bit(0), &bits.bit(7), &bus.signal(), &e->signal(), &c.differences()}) {
        REQUIRE(s->recordedAt(10));
        REQUIRE_FALSE(s->recordedAt(11));
        REQUIRE(s->gaps().isOpen());
    }
    REQUIRE(bus.complete());

    // The poll ends between the records: the gap is closed, its value is still to come
    f.send("W 1 1 1\n");
    update();
    REQUIRE_FALSE(bus.signal().recording());
    f.send("W 2 1 1\n");
    update();
    REQUIRE(bus.complete());
    REQUIRE(bits.complete());
    f.send("1 L 0\n2 L 00000011\n#60\n");
    update();
    for (const Signal* s : {&bits.bit(0), &bits.bit(7), &bus.signal(), &e->signal(), &c.differences()}) {
        REQUIRE(s->gaps().size() == 1);
        REQUIRE(s->gaps()[0] == Gap{11, 50, 1});
        REQUIRE(s->changeCount() == 2);
        REQUIRE(s->holdIndex(55) == 1);
    }

    // Off and on again at one time is no gap
    f.send("W 1 2 0\n");
    update();
    REQUIRE_FALSE(bus.signal().recording());
    f.send("W 1 2 1\n1 L 0\n2 L 00000011\n");
    update();
    REQUIRE(bus.signal().gaps().size() == 1);
    REQUIRE(bus.signal().changeCount() == 2);
    REQUIRE(bits.bit(0).gaps().size() == 1);
    REQUIRE(e->signal().gaps().size() == 1);
    REQUIRE(c.differences().gaps().size() == 1);
}

TEST_CASE("a row made from a signal that is never recorded is never recorded") {
    Stream f("lvdwave_gaps_never.lvw");
    f.send(std::string(kDefs) + "W 1 4 0\nW 1 1 1\n#0\n1 L 0\n#10\n1 L 1\n");
    WaveSpace space;
    space.setCurrent(std::shared_ptr<const WaveStore>(&f.store, [](const WaveStore*) {}));
    SignalBits bits(f.signal("top.b"));
    BusSignal bus(space, {{"top.a", -1}, {"top.b", 1}});
    REQUIRE(bits.knownUntil() == 0);
    bits.update();
    bus.update();
    const auto e = ExpressionSignal::create("a and b(0)", space).value();
    SignalCompare c(f.signal("top.a"), f.signal("top.b"));
    c.update(10);
    for (const Signal* s : {&bits.bit(0), &bits.bit(7), &bus.signal(), &e->signal(), &c.differences()})
        REQUIRE(s->neverRecorded());
    REQUIRE(c.count() == 0);
}

TEST_CASE("a comparison of stores leaves out what was not recorded") {
    Stream f("lvdwave_gaps_cmp1.lvw"), g("lvdwave_gaps_cmp2.lvw");
    f.send(std::string(kDefs) + "#0\n1 L 0\n2 L 0\n3 R 1\n4 S x\n#30\n");
    g.send(std::string(kDefs) + "W 2 1 0\n#0\n1 L 0\n3 R 1\n4 S x\n#5\nW 1 1 0\n#20\nW 1 1 1\n1 L 1\n#30\n");
    const StoreDiff d = compareStores(f.store, g.store);
    REQUIRE(d.compared == 3);
    REQUIRE(d.notRecorded == std::vector<std::string>{"top.b"});
    REQUIRE(d.differing.size() == 1);
    REQUIRE(d.differing[0].path == "top.a");
    REQUIRE(d.differing[0].first == 20);
    REQUIRE(d.total == 1);
}

TEST_CASE("a difference that a gap cuts is one, and counts by the tolerance") {
    Signal a = bitSignal(), b = bitSignal();
    a.appendLogic(0, "0");
    b.appendLogic(0, "0");
    b.appendLogic(10, "1");
    b.stopRecording(16);
    SignalCompare c(a, b), late(a, b, {.tolerance = 6});
    c.update(40);
    late.update(40);
    using I = std::vector<DiffInterval>;
    REQUIRE(c.intervals() == I{{10, 16}});
    REQUIRE(late.count() == 0); // not longer than the tolerance as far as anyone knows
    b.startRecording(15);
    c.update(40);
    late.update(40);
    REQUIRE(c.intervals().empty());
    REQUIRE(c.openSince() == Time{10});
    REQUIRE(late.openSince() == Time{10});
    b.stopRecording(30);
    c.update(40);
    late.update(40);
    REQUIRE(c.intervals() == I{{10, 30}});
    REQUIRE(late.intervals() == I{{10, 30}});
}

TEST_CASE("a memory: the value after a gap is not a write") {
    Stream f("lvdwave_gaps_mem.lvw");
    f.send("LVW 1\nTS -15\nV 1 1 4 L m[0]\nV 2 1 4 L m[1]\nV 3 1 4 L m[2]\nE\nW 3 1 0\n"
           "#0\n1 L 0\n2 L 0\n#10\n1 L 1\nW 1 1 0\n#20\n2 L 10\n#30\nW 1 1 1\n1 L 11\n#40\n");
    MemoryImage mem(f.store, *findMemory(f.store, "m"));
    REQUIRE(mem.writes().size() == 2);
    REQUIRE(mem.format(0, 10, Radix::Hex) == "1");
    REQUIRE(mem.format(0, 20, Radix::Hex) == "-");
    REQUIRE(mem.format(0, 30, Radix::Hex) == "3");
    REQUIRE(mem.lastWrite(0, 10) == Time{10});
    REQUIRE_FALSE(mem.lastWrite(0, 20));
    REQUIRE_FALSE(mem.lastWrite(0, 35)); // there may have been a later one
    REQUIRE(mem.lastWrite(1, 35) == Time{20});
    REQUIRE_FALSE(mem.recordedAt(2, 30));
    REQUIRE(mem.notRecordedCount(20) == 2);
    const auto zero = ValuePattern::parse("0", Radix::Hex, SignalKind::Logic, 4).value();
    REQUIRE_FALSE(mem.findWord(zero, 20, std::nullopt, SearchDirection::Forward));
    const std::string text = mem.memoryFileText(20, Radix::Hex);
    REQUIRE(text.find("2 words were not recorded") != std::string::npos);
    REQUIRE(text.find("x 2 x") != std::string::npos);
}

TEST_CASE("a copy in another time unit keeps the gaps") {
    Stream f("lvdwave_gaps_retime.lvw");
    f.send(std::string(kDefs) + "W 2 3 0\n#0\n1 L 0\n#3000\nW 1 1 0\n#7000\nW 1 1 1\n1 L 0\n#7100\nW 1 1 0\n"
                                "#7200\nW 1 1 1\n1 L 1\n#9000\nW 1 1 0\n");
    const WaveStore coarse = retimeStore(f.store, -12).value();
    const Signal& c = coarse.signal(0);
    REQUIRE(c.gaps().size() == 2); // the one inside a picosecond is gone
    REQUIRE(c.gaps()[0] == Gap{4, 7, 1});
    REQUIRE(c.gaps()[1] == Gap{10, Gap::kOpen, 3});
    REQUIRE(coarse.signal(1).neverRecorded());
    const WaveStore fine = retimeStore(coarse, -15).value();
    REQUIRE(fine.signal(0).gaps()[0] == Gap{3001, 7000, 1});
}

TEST_CASE("the value of a bus of several signals is empty while one is not recorded") {
    Stream f("lvdwave_gaps_busvalue.lvw");
    f.send(std::string(kDefs) + "#0\n1 L 1\n2 L 11\n#5\nW 1 1 0\n#9\n");
    REQUIRE(busValueAt(f.store, {{"top.a", -1}, {"top.b", 0}}, 5) == "11");
    REQUIRE(busValueAt(f.store, {{"top.a", -1}, {"top.b", 0}}, 6).empty());
}
