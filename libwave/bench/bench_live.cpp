// SPDX-License-Identifier: GPL-3.0-or-later
// Live stream benchmark: reads a stream recorded with `vsim -lvdlive FILE` as the GUI does, then measures the
// memory of the store and random reads. Usage: bench_live FILE
//        bench_live selected FILE [signals] [logged] [switches]
// "selected" writes FILE as the kernel does when it records some of many signals, with many changes of the
// selection (W records), and reads it.
#include <lvdwave/live_reader.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string_view>

using namespace lvd::wave;
using Clock = std::chrono::steady_clock;

namespace {

bool writeSelected(const char* file, unsigned signals, unsigned logged, unsigned switches) {
    std::FILE* f = std::fopen(file, "wb");
    if (f == nullptr)
        return false;
    std::fputs("LVW 1\nTS -15\nS 12 top\n", f);
    for (unsigned i = 1; i <= signals; ++i)
        std::fprintf(f, "V %u 1 8 L s%u\nD internal\n", i, i);
    std::fprintf(f, "U\nE\nW 1 %u 0\nW 1 %u 1\n", signals, logged);
    const unsigned steps = std::max(switches, 100000u);
    for (unsigned t = 0; t < steps; ++t) {
        std::fprintf(f, "#%u\n", t * 1000);
        const unsigned h = 1 + t % logged;
        if (t < switches)
            std::fprintf(f, "W %u 1 %u\n", h, t / logged % 2);
        if (t >= switches || t / logged % 2 != 0)
            std::fprintf(f, "%u L %u%u%u%u0110\n", h, t & 1, t >> 1 & 1, t >> 2 & 1, t >> 3 & 1);
    }
    return std::fclose(f) == 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 2 && std::string_view(argv[1]) == "selected") {
        const auto number = [&](int i, unsigned otherwise) {
            return argc > i ? static_cast<unsigned>(std::strtoul(argv[i], nullptr, 10)) : otherwise;
        };
        if (!writeSelected(argv[2], number(3, 100000), std::max(number(4, 20), 1u), number(5, 1000000))) {
            std::printf("cannot write %s\n", argv[2]);
            return 1;
        }
        ++argv;
        --argc;
    }
    if (argc < 2) {
        std::printf("usage: bench_live FILE\n");
        return 2;
    }
    const auto t0 = Clock::now();
    WaveStore store;
    LiveReader reader(argv[1]);
    for (;;) {
        const auto r = reader.poll(store);
        if (!r.ok()) {
            std::printf("%s\n", r.error().c_str());
            return 1;
        }
        if (!r.value().changed())
            break;
    }
    const double load = std::chrono::duration<double>(Clock::now() - t0).count();
    const double n = static_cast<double>(store.totalChanges());
    const double bytes = static_cast<double>(store.memoryBytes());
    std::printf("read      %.1f MB in %.2f s, %.0f MB/s\n", static_cast<double>(reader.bytesRead()) / 1e6,
                load, static_cast<double>(reader.bytesRead()) / 1e6 / load);
    std::printf("changes   %.1f M in %zu signals\n", n / 1e6, store.signalCount());
    std::printf("store     %.1f MB, %.2f bytes per change\n", bytes / 1e6, bytes / std::max(n, 1.0));
    std::size_t gaps = 0;
    for (SignalId id = 0; id < store.signalCount(); ++id)
        gaps += store.entry(id).gaps().size();
    std::printf("gaps      %zu; an entry of the store has %zu bytes\n", gaps, sizeof(Signal));

    // The busiest signals, as a zoomed-in view reads them: a search by time and a value
    std::mt19937_64 rng(1);
    std::uint64_t sum = 0, reads = 0;
    const auto t1 = Clock::now();
    for (SignalId id = 0; id < store.signalCount(); ++id) {
        const Signal& s = store.entry(id);
        if (s.aliasOf() != kNoSignal || s.changeCount() < 1000)
            continue;
        for (int i = 0; i < 2000; ++i) {
            const std::size_t c = s.holdIndex(rng() % (store.endTime() + 1));
            if (c == kNoIndex)
                continue;
            sum += s.time(c) + (s.kind() == SignalKind::Logic ? static_cast<std::uint64_t>(s.bit(c, 0)) : 0);
            ++reads;
        }
    }
    const double look = std::chrono::duration<double>(Clock::now() - t1).count();
    std::printf("lookup    %.0f ns each (%llu reads, check %llu)\n",
                look * 1e9 / static_cast<double>(std::max<std::uint64_t>(reads, 1)),
                static_cast<unsigned long long>(reads), static_cast<unsigned long long>(sum));
    return 0;
}
