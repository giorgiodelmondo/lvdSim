// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/live_reader.hpp>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <map>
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

TEST_CASE("random recording times agree with a simple model") {
    std::mt19937 rng(20261228);
    const auto pick = [&](unsigned n) { return static_cast<unsigned>(rng() % n); };
    for (int round = 0; round < 40; ++round) {
        Stream f("lvdwave_gaps_random.lvw");
        constexpr int kSignals = 4, kEnd = 3000;
        std::string defs = "LVW 1\nTS -15\n";
        for (int i = 0; i < kSignals; ++i)
            defs += "V " + std::to_string(i + 1) + " 1 4 L s" + std::to_string(i) + "\n";
        std::string text = defs + "E\n";
        std::vector<bool> on(kSignals, true);
        std::vector<int> value(kSignals, 0);
        // model[signal][time]: the value held, -1 if not recorded
        std::vector<std::vector<int>> model(kSignals, std::vector<int>(kEnd, -1));
        const auto bits = [](int v) {
            std::string s;
            for (int b = 3; b >= 0; --b)
                s += ((v >> b) & 1) != 0 ? '1' : '0';
            return s;
        };
        const auto value_ = [&](int i) {
            return std::to_string(i + 1) + " L " + bits(value[static_cast<std::size_t>(i)]) + "\n";
        };
        if (round % 2 == 1) {
            text += "W 1 4 0\n";
            on.assign(kSignals, false);
        }
        for (int t = 0; t < kEnd; ++t) {
            std::string at;
            for (int i = 0; i < kSignals; ++i) {
                const auto k = static_cast<std::size_t>(i);
                if (t == 0 || pick(3) == 0) {
                    value[k] = static_cast<int>(pick(16));
                    if (on[k])
                        at += value_(i);
                }
            }
            std::vector<bool> seen = on; // recorded at some moment of this time
            for (unsigned n = pick(8) == 0 ? 1 + pick(3) : 0; n > 0; --n) {
                const int first = static_cast<int>(pick(kSignals));
                const int count = 1 + static_cast<int>(pick(static_cast<unsigned>(kSignals - first)));
                const bool to = pick(2) == 0;
                at += "W " + std::to_string(first + 1) + " " + std::to_string(count) + (to ? " 1\n" : " 0\n");
                for (int i = first; i < first + count; ++i) {
                    const auto k = static_cast<std::size_t>(i);
                    if (to)
                        at += value_(i);
                    on[k] = to;
                    seen[k] = seen[k] || to;
                }
            }
            if (!at.empty())
                text += "#" + std::to_string(t) + "\n" + at;
            for (std::size_t k = 0; k < kSignals; ++k)
                model[k][static_cast<std::size_t>(t)] = seen[k] ? value[k] : -1;
        }
        // In pieces that end anywhere
        for (std::size_t pos = 0; pos < text.size();) {
            const std::size_t n = std::min<std::size_t>(text.size() - pos, 1 + pick(20000));
            REQUIRE(f.send(text.substr(pos, n)).badLines == 0);
            pos += n;
        }
        for (std::size_t k = 0; k < kSignals; ++k) {
            const Signal& s = f.store.signal(static_cast<SignalId>(k));
            bool ok = s.recording() == on[k];
            for (Time t = 0; t < kEnd; ++t) {
                const std::size_t i = s.holdIndex(t);
                std::uint64_t v = 0;
                if (i != kNoIndex)
                    s.word(i, v);
                const int want = model[k][t];
                ok = ok && s.recordedAt(t) == (want >= 0) && (i != kNoIndex) == (want >= 0) &&
                     (want < 0 || v == static_cast<std::uint64_t>(want));
            }
            // A gap knows the changes around it
            for (std::size_t g = 0; g < s.gaps().size(); ++g) {
                const Gap gap = s.gaps()[g];
                ok = ok && s.gaps().before(gap.next) == gap;
                ok = ok && (gap.next == 0 || s.time(gap.next - 1) < gap.from);
                ok = ok && (gap.next == s.changeCount() || s.time(gap.next) == gap.to);
            }
            REQUIRE(ok);
        }
    }
}
