// SPDX-License-Identifier: GPL-3.0-or-later
// The compact storage of value changes: every read must give what a plain list of the changes gives.
#include <lvdwave/lod.hpp>
#include <lvdwave/store.hpp>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace lvd::wave;

namespace {

using Rng = std::mt19937_64;

struct Limit { // restores the limit of the process
    std::size_t old = BlockArena::heapLimit();
    explicit Limit(std::size_t n) { BlockArena::setHeapLimit(n); }
    ~Limit() { BlockArena::setHeapLimit(old); }
};

std::vector<std::pair<const char*, std::function<Time(Rng&, std::size_t)>>> steps() {
    return {
        {"clock", [](Rng&, std::size_t) { return Time{8333000}; }},
        {"same time", [](Rng&, std::size_t) { return Time{0}; }},
        {"clocked", [](Rng& r, std::size_t) { return Time{16666000} * (1 + r() % 5); }},
        {"deltas", [](Rng& r, std::size_t) { return r() % 3 ? Time{0} : Time{1000}; }},
        {"irregular", [](Rng& r, std::size_t) { return r() % 1000003; }},
        {"huge", [](Rng& r, std::size_t i) { return i % 700 == 3 ? Time{1} << 58 : r() % 2; }},
    };
}

std::string bitsOf(Rng& r, std::uint32_t width, int style, std::size_t i) {
    static const char kNine[] = "01XZUWLH-";
    std::string s(width, '0');
    for (std::uint32_t b = 0; b < width; ++b) {
        char& c = s[width - 1 - b];
        if (style == 0) // a counter: the low bit toggles, high bits stay
            c = b < 64 && ((i >> b) & 1) ? '1' : '0';
        else if (style == 1)
            c = r() & 1 ? '1' : '0';
        else if (style == 2) // some bits known, some not, some constant
            c = b % 3 == 0 ? kNine[r() % 9] : b % 3 == 1 ? 'Z' : (r() & 1 ? '1' : '0');
        else
            c = r() % 50 == 0 ? kNine[r() % 9] : '1';
    }
    return s;
}

void checkTimes(const Signal& s, const std::vector<Time>& t, Rng& r) {
    REQUIRE(s.changeCount() == t.size());
    bool same = true;
    for (std::size_t i = 0; i < t.size(); ++i)
        same = same && s.time(i) == t[i];
    REQUIRE(same);
    const auto lower = [&](Time v) {
        return static_cast<std::size_t>(std::lower_bound(t.begin(), t.end(), v) - t.begin());
    };
    const auto upper = [&](Time v) {
        return static_cast<std::size_t>(std::upper_bound(t.begin(), t.end(), v) - t.begin());
    };
    for (int k = 0; k < 3000; ++k) {
        // times of changes, just beside them, and anywhere
        const auto any = [&] {
            return r() % 4 == 0 ? r() % (t.back() + 2) : t[r() % t.size()] + r() % 3 - (r() % 3 ? 0 : 1);
        };
        const Time a = any(), b = any();
        const std::size_t hold = upper(a);
        same = same && s.holdIndex(a) == (hold == 0 ? kNoIndex : hold - 1);
        const auto range = s.changesIn(a, b);
        same = same && range.first == lower(a) && range.second == std::max(lower(a), lower(b));
    }
    REQUIRE(same);
}

} // namespace

TEST_CASE("sealed logic changes read as they were written") {
    Rng r(7);
    for (const auto& [name, step] : steps())
        for (const std::uint32_t width : {1u, 2u, 7u, 32u, 64u, 65u, 300u, 5000u})
            for (int style = 0; style < 4; ++style) {
                INFO(name << " width " << width << " style " << style);
                Signal s("s", kRootScope, SignalKind::Logic, width);
                const std::size_t n = s.blockSize() * 3 + r() % s.blockSize() + 1;
                std::vector<Time> t;
                std::vector<std::string> v;
                Time now = r() % 100 + 1;
                for (std::size_t i = 0; i < n; ++i) {
                    t.push_back(now);
                    v.push_back(bitsOf(r, width, style, i));
                    s.appendLogic(now, v.back());
                    now += step(r, i);
                }
                checkTimes(s, t, r);
                bool same = true;
                for (std::size_t i = 0; i < n; ++i) {
                    same = same && s.bits(i) == v[i];
                    std::uint64_t word = 0, want = 0;
                    const bool known = width <= 64 && v[i].find_first_not_of("01LH") == std::string::npos;
                    for (const char c : v[i])
                        want = want << 1 | (c == '1' || c == 'H');
                    same = same && s.word(i, word) == known && (!known || word == want);
                    const bool binary = width <= 64 && v[i].find_first_not_of("01") == std::string::npos;
                    same = same && s.binaryWord(i, word) == binary && (!binary || word == want);
                    const std::size_t j = r() % n;
                    same = same && s.sameValue(i, j) == (v[i] == v[j]) && s.sameValue(i, i);
                }
                REQUIRE(same);
                // every bit on its own
                const std::uint32_t b = static_cast<std::uint32_t>(r() % width);
                std::vector<std::size_t> want;
                for (std::size_t i = 0; i < n; ++i)
                    if (i == 0 || v[i][width - 1 - b] != v[i - 1][width - 1 - b])
                        want.push_back(i);
                REQUIRE(s.bitChanges(b) == want);
            }
}

TEST_CASE("sealed reals and texts read as they were written") {
    Rng r(8);
    for (const auto& [name, step] : steps())
        for (const bool constant : {false, true}) {
            INFO(name << (constant ? " constant" : ""));
            Signal x("x", kRootScope, SignalKind::Real, 64), e("e", kRootScope, SignalKind::String, 0);
            std::vector<Time> t;
            std::vector<double> v;
            std::vector<std::string> w;
            Time now = 0;
            for (std::size_t i = 0; i < 5000; ++i) {
                t.push_back(now);
                v.push_back(constant         ? 1.5
                            : r() % 100 == 0 ? std::nan("")
                                             : static_cast<double>(r() % 1000) / 7);
                w.push_back(constant ? "idle" : "state" + std::to_string(r() % 300));
                x.appendReal(now, v.back());
                e.appendText(now, w.back());
                now += step(r, i);
            }
            checkTimes(x, t, r);
            checkTimes(e, t, r);
            bool same = true;
            for (std::size_t i = 0; i < t.size(); ++i)
                same = same && (x.real(i) == v[i] || (std::isnan(v[i]) && std::isnan(x.real(i)))) &&
                       e.text(i) == w[i];
            REQUIRE(same);
        }
}

TEST_CASE("a repeated change can be dropped at every position of a block") {
    Signal s("s", kRootScope, SignalKind::Logic, 4);
    const std::size_t n = s.blockSize() * 2 + 3;
    for (std::size_t i = 0; i < n; ++i) {
        const char* v = i % 2 ? "0110" : "1001";
        s.appendLogic(i * 10, v);
        CHECK_FALSE(s.dropRepeatedLast());
        s.appendLogic(i * 10 + 5, v);
        CHECK(s.dropRepeatedLast());
        REQUIRE(s.changeCount() == i + 1);
    }
    CHECK(s.time(n - 1) == (n - 1) * 10);
    CHECK(s.bits(s.blockSize()) == "1001");
}

TEST_CASE("a clock takes almost no memory") {
    WaveStore st;
    Signal& clk = st.mutableSignal(st.addSignal(kRootScope, "clk", SignalKind::Logic, 1));
    Signal& count = st.mutableSignal(st.addSignal(kRootScope, "count", SignalKind::Logic, 32));
    for (Time i = 0; i < 1000000; ++i) {
        clk.appendLogic(i * 5000, i & 1 ? "1" : "0");
        if ((i & 1) != 0) {
            std::string v(32, '0');
            for (unsigned b = 0; b < 32; ++b)
                v[31 - b] = (i >> 1 >> b) & 1 ? '1' : '0';
            count.appendLogic(i * 5000, v);
        }
    }
    CHECK(clk.memoryBytes() < 200000);    // 9 MB as plain arrays
    CHECK(count.memoryBytes() < 1500000); // 12 MB as plain arrays
    CHECK(clk.time(999999) == Time{999999} * 5000);
    std::uint64_t word = 0;
    CHECK(count.word(1234, word));
    CHECK(word == 1234);
}

TEST_CASE("changes beyond the memory limit are kept in temporary files") {
    const Limit limit(0);
    WaveStore st;
    const SignalId id = st.addSignal(kRootScope, "v", SignalKind::Logic, 32);
    Signal& s = st.mutableSignal(id);
    Rng r(9);
    std::vector<std::string> v;
    for (std::size_t i = 0; i < 20000; ++i) {
        v.push_back(bitsOf(r, 32, 1, i));
        s.appendLogic(i, v.back());
    }
    CHECK(st.mappedBytes() > 0);
    bool same = true;
    for (std::size_t i = 0; i < v.size(); ++i)
        same = same && s.bits(i) == v[i];
    CHECK(same);
    const Signal copy = s; // shares the blocks
    st.clearValues();
    CHECK(st.mappedBytes() == 0);
    CHECK(s.changeCount() == 0);
    CHECK(copy.bits(77) == v[77]);
    s.appendLogic(0, v[0]);
    CHECK(s.bits(0) == v[0]);
}

TEST_CASE("the files of an arena grow with its data") {
    const Limit limit(0);
    BlockArena a;
    const std::vector<std::uint8_t> block(1000, 7);
    a.store(block);
    CHECK(a.mappedBytes() == std::size_t{1} << 20);
    std::size_t last = 0, files = 0;
    for (int i = 0; i < 100000; ++i) {
        a.store(block);
        files += a.mappedBytes() != last;
        last = a.mappedBytes();
    }
    CHECK(files < 10);
    CHECK(last == std::size_t{128} << 20);
}

TEST_CASE("clearing a signal releases an arena of its own, not a shared one") {
    const auto fill = [](Signal& s) {
        Rng r(11);
        for (std::size_t i = 0; i < 5000; ++i)
            s.appendLogic(i, bitsOf(r, 32, 1, i));
    };
    auto arena = std::make_shared<BlockArena>();
    const std::weak_ptr<BlockArena> watch = arena;
    {
        Signal own("own", kRootScope, SignalKind::Logic, 32, kNoSignal, std::move(arena));
        fill(own);
        const Signal copy = own;
        own.clearChanges();
        CHECK_FALSE(watch.expired()); // the copy still reads the blocks
        Rng r(11);
        CHECK(copy.bits(0) == bitsOf(r, 32, 1, 0));
    }
    CHECK(watch.expired());

    arena = std::make_shared<BlockArena>();
    const std::weak_ptr<BlockArena> second = arena;
    Signal own("own", kRootScope, SignalKind::Logic, 32, kNoSignal, std::move(arena));
    fill(own);
    CHECK_FALSE(second.expired());
    own.clearChanges();
    CHECK(second.expired());
    fill(own); // goes on with a new one
    Rng r(11);
    CHECK(own.bits(0) == bitsOf(r, 32, 1, 0));

    // Signals of a store share its arena: clearing one leaves the others alone
    WaveStore st;
    Signal& a = st.mutableSignal(st.addSignal(kRootScope, "a", SignalKind::Logic, 32));
    Signal& b = st.mutableSignal(st.addSignal(kRootScope, "b", SignalKind::Logic, 32));
    fill(a);
    fill(b);
    const std::string before = b.bits(100);
    a.clearChanges();
    fill(a);
    CHECK(b.bits(100) == before);
    CHECK(a.bits(100) == before);
}

TEST_CASE("without a place for temporary files the memory is used") {
    const Limit limit(0);
    BlockArena::setSpillFolder("/no/such/folder/anywhere");
    BlockArena a;
    const std::vector<std::uint8_t> block(100, 42);
    const std::uint8_t* p = a.store(block);
    BlockArena::setSpillFolder("");
    CHECK(a.mappedBytes() == 0);
    CHECK(a.heapBytes() > 0);
    CHECK(std::equal(block.begin(), block.end(), p));
}

TEST_CASE("the numeric index reads the values from the signal") {
    Signal s("s", kRootScope, SignalKind::Logic, 12);
    NumericIndex idx = NumericIndex::build(s, true);
    Rng r(10);
    std::vector<double> v;
    for (std::size_t i = 0; i < 5000; ++i) {
        const std::string b = bitsOf(r, 12, i % 10 == 0 ? 3 : 1, i);
        v.push_back(numericValueOfBits(b, true));
        s.appendLogic(i, b);
        if (i % 777 == 0)
            idx.update(s);
    }
    CHECK(idx.size() < s.changeCount()); // covers what it was updated with
    idx.update(s);
    REQUIRE(idx.size() == v.size());
    bool same = true;
    for (int k = 0; k < 2000; ++k) {
        std::size_t a = r() % v.size(), b = r() % (v.size() + 1);
        if (a > b)
            std::swap(a, b);
        MinMax want;
        for (std::size_t i = a; i < b; ++i)
            want.add(v[i]);
        const MinMax got = idx.range(a, b);
        same = same && got.min == want.min && got.max == want.max;
    }
    CHECK(same);
    s.clearChanges();
    CHECK(std::isnan(idx.value(3))); // not updated yet
}
