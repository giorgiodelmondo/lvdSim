// SPDX-License-Identifier: GPL-3.0-or-later
// libwave benchmark: the bits of a vector and virtual buses, derived from the signals of the store.
// Usage: bench_derived [changes]   (default 10000000)
//
// A clock and a 32 bit vector change `changes` times. Reported: the first build, the memory per source
// change, the update after 20000 more changes (a busy poll of a live run) and an update with nothing new.
#include <lvdwave/derived_signals.hpp>
#include <lvdwave/lod.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

using namespace lvd::wave;
using Clock = std::chrono::steady_clock;

namespace {

double msSince(Clock::time_point t) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t).count();
}

struct Run {
    std::shared_ptr<WaveStore> store = std::make_shared<WaveStore>();
    WaveSpace space;
    SignalId clk, v;
    bool counter; ///< else random values
    std::mt19937_64 rng{1};
    std::uint64_t i = 0;

    explicit Run(bool count)
        : counter(count) {
        const ScopeId top = store->addScope(kRootScope, "top");
        clk = store->addSignal(top, "clk", SignalKind::Logic, 1);
        v = store->addSignal(top, "v", SignalKind::Logic, 32);
        space.setCurrent(store);
    }
    void grow(std::size_t n) {
        char bits[33] = {};
        for (std::size_t k = 0; k < n; ++k, ++i) {
            const std::uint64_t x = counter ? i : rng();
            for (int b = 0; b < 32; ++b)
                bits[31 - b] = (x >> b) & 1 ? '1' : '0';
            store->mutableSignal(v).appendLogic(i * 10000, bits);
            store->mutableSignal(clk).appendLogic(i * 10000, i & 1 ? "1" : "0");
        }
        store->extendTimeRange(0);
        store->extendTimeRange(i * 10000);
    }
};

} // namespace

int main(int argc, char** argv) {
    const std::size_t n = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 10000000ull;
    std::vector<BusMember> bits;
    for (int b = 31; b >= 0; --b)
        bits.emplace_back("top.v", b);
    const std::vector<BusMember> whole = {"top.clk", "top.v"};

    std::printf("%-30s %10s %14s %14s %10s\n", "", "build", "bytes/change", "+20000 changes", "idle");
    for (const bool counter : {true, false}) {
        Run run(counter);
        run.grow(n);
        std::printf("%s, %zu changes, %.2f bytes/change in the store\n",
                    counter ? "counter" : "random values", n,
                    static_cast<double>(run.store->memoryBytes()) / static_cast<double>(n));
        const auto measure = [&](const char* name,
                                 const std::function<std::unique_ptr<DerivedSignals>()>& make, bool analog) {
            auto t = Clock::now();
            const auto d = make();
            d->update();
            NumericIndex index;
            const Signal* out = analog ? &static_cast<BusSignal&>(*d).signal() : nullptr;
            if (analog)
                index = NumericIndex::build(*out);
            const double build = msSince(t);
            const double bytes = static_cast<double>(d->memoryBytes()) / static_cast<double>(n);
            run.grow(20000);
            const auto update = [&] {
                t = Clock::now();
                d->update();
                if (analog)
                    index.update(*out);
                return msSince(t);
            };
            const double more = update();
            std::printf("  %-28s %7.0f ms %14.2f %11.2f ms %7.3f ms\n", name, build, bytes, more, update());
        };
        const auto bus = [&](const std::vector<BusMember>& m) {
            return [&run, &m] { return std::make_unique<BusSignal>(run.space, m); };
        };
        measure(
            "32 bits", [&] { return std::make_unique<SignalBits>(run.store->signal(run.v)); }, false);
        measure("bus of the 32 bits", bus(bits), false);
        measure("bus of clock and vector", bus(whole), false);
        measure("the same with min/max index", bus(whole), true);
    }
    return 0;
}
