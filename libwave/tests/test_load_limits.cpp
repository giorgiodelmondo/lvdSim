// SPDX-License-Identifier: GPL-3.0-or-later
// Loading a waveform file with too little memory, and a load that is cancelled. The allocation functions of
// this test program are replaced so that a test can make them fail.
#include <lvdwave/fst_loader.hpp>
#include <lvdwave/live_reader.hpp>
#include <lvdwave/vcd_loader.hpp>

#include <atomic>
#include <bitset>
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
        constexpr int kChanges = 300000; // of 64 random bits: 2.4 MB also in compact form
        std::mt19937_64 rng(1);
        std::filesystem::create_directory(dir);
        std::ofstream f(vcd, std::ios::binary);
        f << "$timescale 1ns $end $var wire 64 ! a $end $enddefinitions $end\n";
        auto* w = fstWriterCreate(fst.c_str(), 1);
        const fstHandle a = fstWriterCreateVar(w, FST_VT_VCD_WIRE, FST_VD_IMPLICIT, 64, "a", 0);
        for (int i = 0; i < kChanges; ++i) {
            const std::string v = std::bitset<64>(rng()).to_string();
            f << '#' << i << "\nb" << v << " !\n";
            fstWriterEmitTimeChange(w, static_cast<std::uint64_t>(i));
            fstWriterEmitValueChange(w, a, v.c_str());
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
        CHECK(again.value().totalChanges() == 300000);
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

TEST_CASE("a live run that does not fit the memory stops recording and goes on after a restart") {
    const Files f;
    const std::string path = (f.dir / "a.lvw").string();
    std::ofstream out(path, std::ios::binary);
    out << "LVW 1\nV 1 23 64 L a\nE\n";
    std::mt19937_64 rng(2);
    for (int i = 0; i < 300000; ++i)
        out << '#' << i << "\n1 L " << std::bitset<64>(rng()).to_string() << '\n';
    out.flush();
    WaveStore st;
    LiveReader r(path);
    REQUIRE(r.poll(st).ok());
    REQUIRE(!r.recordingStopped());
    const std::size_t before = st.totalChanges();
    CHECK(before == 300000);
    for (int i = 300000; i < 700000; ++i)
        out << '#' << i << "\n1 L " << std::bitset<64>(rng()).to_string() << '\n';
    out.flush();
    largestAllocation = 4100000; // the buffer has its size, a new 4 MB segment does not fit
    const auto res = r.poll(st);
    largestAllocation = static_cast<std::size_t>(-1);
    REQUIRE(res.ok());
    CHECK(res.value().outOfMemory);
    CHECK(r.recordingStopped());
    const Signal& s = st.signal(0);
    CHECK(s.changeCount() > before);
    CHECK(s.changeCount() < 700000);
    CHECK(s.time(s.changeCount() - 1) == s.changeCount() - 1);
    CHECK(s.bits(s.changeCount() - 1).size() == 64);
    out << "R 1\n#0\n2 L " << std::string(64, '1') << '\n';
    out.flush();
    REQUIRE(r.poll(st).ok());
    CHECK(!r.recordingStopped());
    CHECK(s.changeCount() == 1);
}
