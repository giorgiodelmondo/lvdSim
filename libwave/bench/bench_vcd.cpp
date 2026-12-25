// SPDX-License-Identifier: GPL-3.0-or-later
// libwave benchmark: loading a VCD file, and loading it again after it changed (what the GUI does when a
// simulation wrote its file anew).
// Usage: bench_vcd [signals] [value changes] [file.vcd]   (default 2000 signals, 10 million changes; with a
// file that one is read instead)
#include <lvdwave/vcd_loader.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>
#include <string>

using namespace lvd::wave;
using Clock = std::chrono::steady_clock;

namespace {

std::string idOf(std::size_t n) {
    std::string s;
    do {
        s += static_cast<char>(33 + n % 94);
        n /= 94;
    } while (n != 0);
    return s;
}

void writeVcd(const std::string& path, std::size_t signalCount, std::size_t changes) {
    std::FILE* f = std::fopen(path.c_str(), "wb");
    if (f == nullptr)
        std::exit(1);
    std::fputs("$timescale 1ps $end\n$scope module tb $end\n", f);
    for (std::size_t i = 0; i < signalCount; ++i) // a third of them vectors of 32 bits
        std::fprintf(f, "$var wire %d %s s%zu%s $end\n", i % 3 == 0 ? 32 : 1, idOf(i).c_str(), i,
                     i % 3 == 0 ? " [31:0]" : "");
    std::fputs("$upscope $end\n$enddefinitions $end\n#0\n", f);
    std::mt19937 rng(3);
    std::string bits(32, '0');
    for (std::size_t i = 0; i < changes; ++i) {
        if (i % 20 == 0)
            std::fprintf(f, "#%zu\n", i * 5);
        const std::size_t s = rng() % signalCount;
        if (s % 3 == 0) {
            const std::uint32_t v = rng();
            for (std::size_t b = 0; b < 32; ++b)
                bits[b] = static_cast<char>('0' + ((v >> b) & 1u));
            std::fprintf(f, "b%s %s\n", bits.c_str(), idOf(s).c_str());
        } else {
            std::fprintf(f, "%c%s\n", (rng() & 1u) != 0 ? '1' : '0', idOf(s).c_str());
        }
    }
    std::fclose(f);
}

} // namespace

int main(int argc, char** argv) {
    const std::size_t signalCount = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 2000;
    const std::size_t changes = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 10000000;
    const bool own = argc <= 3;
    const std::string path =
        own ? (std::filesystem::temp_directory_path() / "lvdwave_bench.vcd").string() : argv[3];
    if (own)
        writeVcd(path, signalCount, changes);
    for (const char* what : {"load", "load again"}) {
        LoadReport report;
        const auto t0 = Clock::now();
        const auto r = loadWaveFile(path, &report);
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
        if (!r.ok()) {
            std::fprintf(stderr, "%s\n", r.error().c_str());
            return 1;
        }
        const double mb = static_cast<double>(report.bytes) / 1e6;
        const double n = static_cast<double>(r.value().totalChanges());
        std::printf(
            "%-12s %8.1f MB  %6.2f M changes  %8.0f ms  %6.0f MB/s  %6.1f M changes/s  %7.1f MB memory\n",
            what, mb, n / 1e6, ms, mb / ms * 1e3, n / ms / 1e3,
            static_cast<double>(r.value().memoryBytes()) / 1e6);
    }
    if (own)
        std::filesystem::remove(path);
    return 0;
}
