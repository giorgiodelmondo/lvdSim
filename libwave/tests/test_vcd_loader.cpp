// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/radix.hpp>
#include <lvdwave/vcd_loader.hpp>
#include <lvdwave/wave_commands.hpp>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <random>

extern "C" {
#include <fstapi.h>
}

using namespace lvd::wave;

namespace {

struct TempFile {
    std::filesystem::path path;
    explicit TempFile(const char* name, const std::string& text = {})
        : path(std::filesystem::temp_directory_path() /
               (std::to_string(std::random_device{}()) + "-" + name)) {
        std::ofstream(path, std::ios::binary) << text;
    }
    ~TempFile() { std::filesystem::remove(path); }
    std::string name() const { return path.string(); }
};

const std::string kHeader = "$date today $end\n$version some tool 1.0 $end\n$timescale 1ps $end\n"
                            "$scope module tb $end\n"
                            "$var wire 1 ! clk $end\n"
                            "$scope module dut $end\n"
                            "$var reg 8 \" data [7:0] $end\n"
                            "$var real 64 # volt $end\n"
                            "$var string 1 $ state $end\n"
                            "$var wire 1 ! clk $end\n"
                            "$upscope $end\n$upscope $end\n"
                            "$enddefinitions $end\n";

lvd::Result<WaveStore> load(const std::string& text, LoadReport* report = nullptr) {
    TempFile f("lvdwave_vcd_test.vcd", text);
    return loadVcd(f.name(), report);
}

std::string errorOf(const std::string& text) {
    const auto r = load(text);
    return r.ok() ? std::string("(no error)") : r.error();
}

bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

} // namespace

TEST_CASE("loadVcd reads scopes, aliases and all value kinds") {
    LoadReport report;
    const auto r =
        load(kHeader + "#0\n$dumpvars\n0!\nbx \"\nr0.5 #\nsIDLE $\n$end\n"
                       "#100\n1!\nb1010x0Z1 \"\nr-2.5e3 #\nsRUNNING $\n#250\n0!\nb101 \"\nbz1 \"\n#300\n",
             &report);
    REQUIRE(r.ok());
    const WaveStore& st = r.value();
    CHECK(report.warnings.empty());
    CHECK(st.timescaleExponent() == -12);
    CHECK(st.startTime() == 0);
    CHECK(st.endTime() == 300);
    CHECK(st.scopeCount() == 3);

    const SignalId clk = st.findSignal("tb.clk");
    const SignalId copy = st.findSignal("tb.dut.clk");
    const SignalId data = st.findSignal("tb.dut.data[7:0]");
    const SignalId volt = st.findSignal("tb.dut.volt");
    const SignalId state = st.findSignal("tb.dut.state");
    REQUIRE(clk != kNoSignal);
    REQUIRE(copy != kNoSignal);
    REQUIRE(data != kNoSignal);
    REQUIRE(volt != kNoSignal);
    REQUIRE(state != kNoSignal);
    CHECK(st.entry(copy).aliasOf() == clk);
    CHECK(st.signal(copy).changeCount() == 3);

    const Signal& d = st.signal(data);
    REQUIRE(d.changeCount() == 4);
    CHECK(d.bits(0) == "XXXXXXXX"); // extended with the leading x
    CHECK(d.bits(1) == "1010X0Z1");
    CHECK(d.bits(2) == "00000101"); // extended with 0
    CHECK(d.bits(3) == "ZZZZZZZ1"); // extended with z
    CHECK(d.time(3) == 250);
    CHECK(st.signal(volt).real(1) == -2500.0);
    CHECK(st.signal(state).text(1) == "RUNNING");
    // The commands of the wave window find the names.
    CHECK(expandWavePattern(st, "/tb/dut/data", false).size() == 1);
    CHECK(expandWavePattern(st, "/*", true).size() == 5);
}

TEST_CASE("loadVcd reads every timescale") {
    const std::pair<const char*, int> cases[] = {{"1 s", 0},     {"100 ms", -1}, {"10us", -5}, {"1 ns", -9},
                                                 {"100ps", -10}, {"1fs", -15},   {"ns", -9}};
    for (const auto& [text, exp] : cases) {
        INFO(text);
        const auto r = load("$timescale\n  " + std::string(text) + "\n$end $enddefinitions $end #5\n");
        REQUIRE(r.ok());
        CHECK(r.value().timescaleExponent() == exp);
        CHECK(r.value().endTime() == 5);
    }
    CHECK(contains(errorOf("$timescale 2 ns $end $enddefinitions $end"), "unknown $timescale"));
    CHECK(contains(errorOf("$timescale 1 parsec $end $enddefinitions $end"), "unknown $timescale"));
}

TEST_CASE("loadVcd accepts what real writers do") {
    SECTION("a scope opened again continues") {
        const auto r =
            load("$scope module a $end $var wire 1 ! x $end $upscope $end\n"
                 "$scope module a $end $var wire 1 % y $end $upscope $end $enddefinitions $end\n#0 1! 0%\n");
        REQUIRE(r.ok());
        CHECK(r.value().scopeCount() == 2);
        CHECK(r.value().findSignal("a.y") != kNoSignal);
    }
    SECTION("Windows line ends, no line end at the end of the file, values before the first time") {
        const auto r = load("$scope module a $end\r\n$var wire 1 !! x $end\r\n$upscope $end\r\n"
                            "$enddefinitions $end\r\n0!!\r\n#7\r\n1!!");
        REQUIRE(r.ok());
        const Signal& x = r.value().signal(0);
        REQUIRE(x.changeCount() == 2);
        CHECK(x.time(0) == 0);
        CHECK(x.time(1) == 7);
        CHECK(r.value().startTime() == 0);
    }
    SECTION("long identifiers, nine-valued letters, comments and dump switches between the values") {
        const auto r = load("$scope module a $end $var wire 4 longident v [3:0] $end $upscope $end\n"
                            "$enddefinitions $end\n#0\nbUWLH longident\n$comment b1 longident $end\n"
                            "#4 $dumpoff\nbx longident\n$end #6 $dumpon b1- longident $end\n");
        REQUIRE(r.ok());
        const Signal& v = r.value().signal(0);
        REQUIRE(v.changeCount() == 3);
        CHECK(v.bits(0) == "UWLH");
        CHECK(v.bits(1) == "XXXX");
        CHECK(v.bits(2) == "001-");
    }
    SECTION("no scope at all, no values at all") {
        const auto r = load("$var wire 1 ! x $end $enddefinitions $end\n");
        REQUIRE(r.ok());
        CHECK(r.value().findSignal("x") != kNoSignal);
        CHECK(r.value().endTime() == 0);
    }
}

TEST_CASE("loadVcd notes what it skips") {
    LoadReport report;
    const auto r = load(kHeader + "#0\n0!\n1?\n1?\nr1.5 \"\n#5\n1!\n", &report);
    REQUIRE(r.ok());
    REQUIRE(report.warnings.size() == 2);
    const std::string all = report.warnings[0] + "\n" + report.warnings[1];
    CHECK(contains(all, "undeclared identifier, 2 times"));
    CHECK(contains(all, "does not fit the type"));
    CHECK(r.value().signal(0).changeCount() == 2);
}

TEST_CASE("loadVcd refuses broken files with the line and the reason") {
    CHECK(contains(errorOf(""), "empty"));
    CHECK(contains(errorOf("hello world\n"), "not a VCD file"));
    CHECK(contains(errorOf(std::string("\0\1\2\3", 4)), "not a VCD file"));
    CHECK(contains(errorOf("$scope module a $end\n$var wire 1 ! x $end\n"), "before $enddefinitions"));
    CHECK(contains(errorOf("$scope module a $end\n$var wire 1 ! x"), "ends inside $var"));
    CHECK(contains(errorOf("$scope module $end"), "$scope needs"));
    CHECK(contains(errorOf("$upscope $end"), "$upscope without"));
    CHECK(contains(errorOf("$var wire 1 $end"), "$var needs"));
    CHECK(contains(errorOf("$var wire x ! a $end"), "bad size"));
    CHECK(contains(errorOf("$var wire 0 ! a $end"), "bad size"));
    CHECK(contains(errorOf("$var wire 4294967295 ! a $end"), "bad size"));
    CHECK(contains(errorOf("$var wire 1 ! a $end $var wire 2 ! b $end"), "declared twice"));
    CHECK(contains(errorOf(kHeader + "#10\n1!\n#5\n0!\n"), "goes back from 10 to 5"));
    CHECK(contains(errorOf(kHeader + "#1x\n1!\n"), "bad time"));
    CHECK(contains(errorOf(kHeader + "#1\nb10q1 \"\n"), "bad vector value"));
    CHECK(contains(errorOf(kHeader + "#1\nr1,5 #\n"), "bad real value"));
    CHECK(contains(errorOf(kHeader + "#1\nquit\n"), "unexpected 'quit'"));
    CHECK(contains(errorOf("$dumpports $end"), "extended VCD"));
    CHECK(contains(errorOf("$var port 1 < p $end"), "extended VCD"));
    CHECK(!loadVcd("/no/such/file.vcd").ok());
    // The line of the error.
    CHECK(contains(errorOf("$timescale 1 ns $end\n\n$var wire x ! a $end\n"), "line 3: "));
}

TEST_CASE("loadVcd shows a cut file up to the cut") {
    LoadReport report;
    const auto r = load(kHeader + "#0\n0!\n#10\n1!\nb1010", &report);
    REQUIRE(r.ok());
    CHECK(r.value().signal(0).changeCount() == 2);
    REQUIRE(report.warnings.size() == 1);
    CHECK(contains(report.warnings[0], "ends inside a value change"));
}

TEST_CASE("loadVcd survives a file cut or damaged at any place") {
    const std::string whole =
        kHeader + "#0\n$dumpvars\n0!\nbx \"\nr0.5 #\nsIDLE $\n$end\n#100\n1!\nb1010 \"\n#250\n0!\n";
    for (std::size_t n = 0; n < whole.size(); ++n)
        (void)load(whole.substr(0, n));
    std::mt19937 rng(7);
    for (int i = 0; i < 400; ++i) {
        std::string s = whole;
        for (int k = 0; k < 3; ++k)
            s[rng() % s.size()] = static_cast<char>(rng());
        const auto r = load(s);
        if (r.ok())
            CHECK(r.value().endTime() >= r.value().startTime());
        else
            CHECK(contains(r.error(), "line "));
    }
}

TEST_CASE("loadVcd reads words across the read blocks") {
    // A vector wider than one block (1 MB), and enough changes that words fall on every block border.
    const std::size_t width = (std::size_t{1} << 20) + 77;
    std::string text = "$var wire " + std::to_string(width) +
                       " ! wide $end $var wire 8 ab n [7:0] $end\n"
                       "$enddefinitions $end\n#0\nb" +
                       std::string(width, '1') + " !\n";
    for (int i = 1; i <= 300000; ++i)
        text += "#" + std::to_string(i) + "\nb" + (i % 2 ? "10101010" : "01010101") + " ab\n";
    const auto r = load(text);
    REQUIRE(r.ok());
    CHECK(r.value().signal(0).bit(0, static_cast<std::uint32_t>(width) - 1) == Logic::L1);
    const Signal& n = r.value().signal(1);
    REQUIRE(n.changeCount() == 300000);
    bool good = true;
    for (std::size_t i = 0; i < n.changeCount(); ++i)
        good = good && n.time(i) == i + 1 && n.bit(i, 0) == (i % 2 ? Logic::L1 : Logic::L0);
    CHECK(good);
}

TEST_CASE("loadWaveFile goes by the contents, not by the name") {
    TempFile vcd("lvdwave_kind_test.fst", kHeader + "#0\n0!\n#9\n");
    CHECK(detectWaveFile(vcd.name()) == WaveFileFormat::Vcd);
    LoadReport report;
    const auto v = loadWaveFile(vcd.name(), &report);
    REQUIRE(v.ok());
    CHECK(v.value().endTime() == 9);
    CHECK(report.bytes == kHeader.size() + 9);

    TempFile fst("lvdwave_kind_test.vcd");
    {
        auto* w = fstWriterCreate(fst.name().c_str(), 1);
        REQUIRE(w != nullptr);
        const fstHandle a = fstWriterCreateVar(w, FST_VT_VCD_WIRE, FST_VD_IMPLICIT, 1, "a", 0);
        fstWriterEmitTimeChange(w, 0);
        fstWriterEmitValueChange(w, a, "1");
        fstWriterEmitTimeChange(w, 4);
        fstWriterClose(w);
    }
    CHECK(detectWaveFile(fst.name()) == WaveFileFormat::Fst);
    const auto f = loadWaveFile(fst.name());
    REQUIRE(f.ok());
    CHECK(f.value().findSignal("a") != kNoSignal);

    TempFile text("lvdwave_kind_test.txt", "library ieee;\n");
    CHECK(contains(loadWaveFile(text.name()).error(), "neither an FST nor a VCD"));
    TempFile empty("lvdwave_kind_empty.vcd");
    CHECK(contains(loadWaveFile(empty.name()).error(), "empty"));
    CHECK(contains(loadWaveFile("/no/such/file.vcd").error(), "cannot open"));
}
