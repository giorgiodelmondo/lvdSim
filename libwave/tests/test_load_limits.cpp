// SPDX-License-Identifier: GPL-3.0-or-later
// Loading a waveform file with too little memory, and a load that is cancelled. The allocation functions of
// this test program are replaced so that a test can make them fail.
#include <lvdwave/fst_loader.hpp>
#include <lvdwave/vcd_loader.hpp>

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <new>
#include <random>

extern "C" {
#include <fstapi.h>
}

namespace {
thread_local std::size_t largestAllocation = static_cast<std::size_t>(-1);
}

void* operator new(std::size_t n) {
    if (n > largestAllocation)
        throw std::bad_alloc();
    if (void* p = std::malloc(n != 0 ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

using namespace lvd::wave;

namespace {

struct Files {
    std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("lvdwave_limits_" + std::to_string(std::random_device{}()));
    std::string vcd = (dir / "a.vcd").string(), fst = (dir / "a.fst").string();
    Files() {
        constexpr int kChanges = 400000; // the times of one signal: 3.2 MB in one piece
        std::filesystem::create_directory(dir);
        std::ofstream f(vcd, std::ios::binary);
        f << "$timescale 1ns $end $var wire 1 ! a $end $enddefinitions $end\n";
        auto* w = fstWriterCreate(fst.c_str(), 1);
        const fstHandle a = fstWriterCreateVar(w, FST_VT_VCD_WIRE, FST_VD_IMPLICIT, 1, "a", 0);
        for (int i = 0; i < kChanges; ++i) {
            f << '#' << i << '\n' << i % 2 << "!\n";
            fstWriterEmitTimeChange(w, static_cast<std::uint64_t>(i));
            fstWriterEmitValueChange(w, a, i % 2 ? "1" : "0");
        }
        fstWriterClose(w);
    }
    ~Files() { std::filesystem::remove_all(dir); }
};

} // namespace

TEST_CASE("a waveform that does not fit the memory is an error, not a crash") {
    const Files f;
    for (const std::string& path : {f.vcd, f.fst}) {
        INFO(path);
        largestAllocation = 1500000; // the read buffer fits, the changes do not
        const auto r = loadWaveFile(path);
        largestAllocation = static_cast<std::size_t>(-1);
        REQUIRE(!r.ok());
        CHECK(r.error().find("not enough memory") != std::string::npos);
        const auto again = loadWaveFile(path);
        REQUIRE(again.ok());
        CHECK(again.value().totalChanges() == 400000);
    }
}

TEST_CASE("a cancelled load ends with an error") {
    const Files f;
    const std::atomic<bool> stop = true, go = false;
    for (const std::string& path : {f.vcd, f.fst}) {
        INFO(path);
        const auto r = loadWaveFile(path, nullptr, &stop);
        REQUIRE(!r.ok());
        CHECK(r.error().find("cancelled") != std::string::npos);
        CHECK(loadWaveFile(path, nullptr, &go).ok());
    }
}
