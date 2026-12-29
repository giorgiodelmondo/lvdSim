// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/live_reader.hpp>

#include "platform_file.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <new>

namespace lvd::wave {

namespace {

constexpr std::size_t kChunk = std::size_t{4} << 20;          // read at once
constexpr std::size_t kLimitedChunk = std::size_t{128} << 10; // under a millisecond
constexpr std::uint64_t kReleaseStep = std::uint64_t{64} << 20; // given back at once

// Splits off the next space separated word. Returns false if there is none.
bool nextWord(const std::string& s, std::size_t& pos, std::string& word) {
    while (pos < s.size() && s[pos] == ' ') ++pos;
    if (pos >= s.size()) return false;
    const std::size_t start = pos;
    while (pos < s.size() && s[pos] != ' ') ++pos;
    word = s.substr(start, pos - start);
    return true;
}

std::string restOfLine(const std::string& s, std::size_t pos) {
    while (pos < s.size() && s[pos] == ' ') ++pos;
    return s.substr(pos);
}

bool parseUnsigned(const std::string& w, std::uint64_t& v) {
    if (w.empty()) return false;
    char* end = nullptr;
    v = std::strtoull(w.c_str(), &end, 10);
    return end != nullptr && *end == '\0';
}

std::string unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            ++i;
            out += s[i] == 'n' ? '\n' : s[i] == 'r' ? '\r' : s[i];
        } else {
            out += s[i];
        }
    }
    return out;
}

PortDirection directionFromWord(const std::string& w) {
    if (w == "in") return PortDirection::In;
    if (w == "out") return PortDirection::Out;
    if (w == "inout") return PortDirection::InOut;
    if (w == "buffer") return PortDirection::Buffer;
    if (w == "linkage") return PortDirection::Linkage;
    if (w == "internal") return PortDirection::Internal;
    return PortDirection::Unknown;
}

}  // namespace

LiveReader::LiveReader(std::string path) : path_(std::move(path)), byHandle_(1, kNoSignal) {}

LiveReader::~LiveReader() = default;

Result<PollResult> LiveReader::poll(WaveStore& store, std::chrono::microseconds atMost) {
    using Clock = std::chrono::steady_clock;
    const bool limited = atMost.count() > 0;
    const auto end = Clock::now() + atMost;
    if (!file_) file_ = platform::StreamFile::open(path_);
    if (!file_) return Result<PollResult>::failure("cannot open live waveform stream: " + path_);
    const auto now = file_->size();
    if (!now) return Result<PollResult>::failure("cannot read live waveform stream: " + path_);

    const std::uint64_t size = *now;
    PollResult out;
    if (size < offset_) return Result<PollResult>::failure("live waveform stream was truncated: " + path_);
    if (size == offset_) return out;

    // In pieces, so that a simulator that is ahead of the reader costs time and not memory
    while (offset_ < size) {
        const std::size_t kept = partial_.size();
        const auto want = static_cast<std::size_t>(
            std::min<std::uint64_t>(limited ? kLimitedChunk : kChunk, size - offset_));
        partial_.resize(kept + want);
        const std::size_t got = file_->read(offset_, partial_.data() + kept, want);
        partial_.resize(kept + got);
        offset_ += got;
        if (got == 0) break;

        std::size_t start = 0;
        for (;;) {
            const std::size_t nl = partial_.find('\n', std::max(start, kept));
            if (nl == std::string::npos) break;
            std::string_view text(partial_.data() + start, nl - start);
            if (!text.empty() && text.back() == '\r') text.remove_suffix(1);
            start = nl + 1;

            if (!haveHeader_) {
                if (text != "LVW 1")
                    return Result<PollResult>::failure("not a live waveform stream (bad header): " + path_);
                haveHeader_ = true;
                continue;
            }
            if (!text.empty() && !line(text, store, out)) ++out.badLines;
        }
        partial_.erase(0, start);
        if (releaseRead_ && offset_ - released_ >= kReleaseStep) releaseRead();
        if (limited && offset_ < size && Clock::now() >= end) {
            out.left = size - offset_;
            break;
        }
    }
    return out;
}

void LiveReader::releaseRead() {
    const std::uint64_t to = offset_ / kReleaseStep * kReleaseStep;
    if (platform::punchHole(path_, released_, to))
        released_ = to;
    else
        releaseRead_ = false;
}

bool LiveReader::line(std::string_view text, WaveStore& store, PollResult& out) {
    if (text[0] == '#') {
        std::uint64_t t = 0;
        const char* end = text.data() + text.size();
        const auto r = std::from_chars(text.data() + 1, end, t);
        if (r.ec != std::errc() || r.ptr != end) return false;
        if (t > time_) out.timeAdvanced = true;
        time_ = t;
        haveTime_ = true;
        store.extendTimeRange(t);
        return true;
    }
    if (std::isdigit(static_cast<unsigned char>(text[0]))) return applyValue(text, store, out);
    return apply(std::string(text), store, out);
}

// Value record: <handle> <kind> <value>
bool LiveReader::applyValue(std::string_view text, WaveStore& store, PollResult& out) {
    std::uint64_t h = 0;
    const char* end = text.data() + text.size();
    const auto r = std::from_chars(text.data(), end, h);
    if (r.ec != std::errc() || r.ptr == end || *r.ptr != ' ' || h <= handleBase_) return false;
    h -= handleBase_;  // handles of a restarted run are offset by the base of the last R record
    text.remove_prefix(static_cast<std::size_t>(r.ptr - text.data()));
    text.remove_prefix(std::min(text.find_first_not_of(' '), text.size()));
    if (h >= byHandle_.size() || text.empty() || (text.size() > 1 && text[1] != ' ')) return false;
    if (byHandle_[h] == kNoSignal) return false;
    const char kind = text[0];
    text.remove_prefix(1);
    text.remove_prefix(std::min(text.find_first_not_of(' '), text.size()));

    Signal& s = store.mutableSignal(byHandle_[h]);
    if (stopped_) return true;
    // A time that goes backwards would break the store; treat it as a bad record.
    if (s.changeCount() > 0 && time_ < s.time(s.changeCount() - 1)) return false;
    // Not recorded: only a late value of the last recorded time is taken, anything else is a bad record.
    const bool late = !s.recording();
    if (late) {
        if (time_ >= s.gaps()[s.gaps().size() - 1].from) return false;
        s.startRecording(time_);
    }
    const auto stopAgain = [&] {
        if (late) s.stopRecording(time_ + 1);
        return false;
    };
    try {
        switch (kind) {
            case 'L':
                if (s.kind() != SignalKind::Logic) return stopAgain();
                s.appendLogic(time_, text);
                break;
            case 'R':
                if (s.kind() != SignalKind::Real) return stopAgain();
                s.appendReal(time_, std::strtod(std::string(text).c_str(), nullptr));
                break;
            case 'S':
                if (s.kind() != SignalKind::String) return stopAgain();
                s.appendText(time_, unescape(std::string(text)));
                break;
            default:
                return stopAgain();
        }
        stopAgain();
    } catch (const std::bad_alloc&) {
        stopped_ = true;
        out.outOfMemory = true;
        return true;
    }
    ++out.valueChanges;
    return true;
}

// Recording record: W <first handle> <number of handles> <0|1>
bool LiveReader::applyRecording(const std::string& line, std::size_t pos, WaveStore& store, PollResult& out) {
    std::string hs, cs, on;
    std::uint64_t h = 0, count = 0;
    if (!defsDone_ || !nextWord(line, pos, hs) || !nextWord(line, pos, cs) || !nextWord(line, pos, on) ||
        !parseUnsigned(hs, h) || !parseUnsigned(cs, count) || (on != "0" && on != "1") || h <= handleBase_)
        return false;
    h -= handleBase_;
    if (count == 0 || h >= byHandle_.size() || count > byHandle_.size() - h) return false;
    try {
        for (std::uint64_t i = h; i < h + count; ++i) {
            if (byHandle_[i] == kNoSignal) continue;
            Signal& s = store.mutableSignal(byHandle_[i]);
            if (s.recording() == (on == "1")) continue;
            // The values of the last time that was written count still. Before the first time it is from the start.
            if (on == "1")
                s.startRecording(time_);
            else
                s.stopRecording(haveTime_ ? time_ + 1 : 0);
            out.recordingChanged = true;
        }
    } catch (const std::bad_alloc&) {
        stopped_ = true;
        out.outOfMemory = true;
    }
    return true;
}

bool LiveReader::apply(const std::string& line, WaveStore& store, PollResult& out) {
    std::size_t pos = 0;
    std::string w;
    if (!nextWord(line, pos, w)) return false;

    if (w == "R") {
        // Restart: time goes back to zero and the values so far belong to the earlier run. The definitions stay;
        // the base grows by the number of handles at every restart, which is checked so that a stream this reader
        // does not understand cannot put values on the wrong signals.
        std::string bs;
        std::uint64_t base = 0;
        if (!defsDone_ || !nextWord(line, pos, bs) || !parseUnsigned(bs, base) ||
            base != handleBase_ + (byHandle_.size() - 1))
            return false;
        handleBase_ = base;
        store.clearValues();
        stopped_ = false;
        time_ = 0;
        haveTime_ = false;
        out.restarted = true;
        ++restarts_;
        return true;
    }
    if (w == "W")
        return applyRecording(line, pos, store, out);
    if (w == "E") {
        if (!defsDone_) out.definitionsCompleted = true;
        defsDone_ = true;
        return true;
    }
    if (w == "TS") {
        std::string e;
        if (!nextWord(line, pos, e)) return false;
        store.setTimescaleExponent(std::atoi(e.c_str()));
        return true;
    }
    if (w == "U") {
        if (scope_ != kRootScope) scope_ = store.scope(scope_).parent;
        return true;
    }
    if (w == "S") {
        std::string type;
        if (!nextWord(line, pos, type)) return false;
        scope_ = store.addScope(scope_, restOfLine(line, pos), std::atoi(type.c_str()));
        return true;
    }
    if (w == "V") {
        std::string hs, ts, ws, kind;
        std::uint64_t h = 0, width = 0;
        if (!nextWord(line, pos, hs) || !nextWord(line, pos, ts) || !nextWord(line, pos, ws) || !nextWord(line, pos, kind) ||
            !parseUnsigned(hs, h) || !parseUnsigned(ws, width) || kind.size() != 1 || h == 0)
            return false;
        std::string name = restOfLine(line, pos);
        if (defsDone_) return false;  // keeps references into the store stable

        if (h < byHandle_.size() && byHandle_[h] != kNoSignal) {
            lastEntry_ = store.addAlias(scope_, std::move(name), byHandle_[h]);
        } else {
            const SignalKind k = kind[0] == 'R' ? SignalKind::Real : kind[0] == 'S' ? SignalKind::String : SignalKind::Logic;
            const SignalId id = store.addSignal(scope_, std::move(name), k, static_cast<std::uint32_t>(width));
            if (h >= byHandle_.size()) byHandle_.resize(h + 1, kNoSignal);
            byHandle_[h] = id;
            lastEntry_ = id;
        }
        ++out.newSignals;
        return true;
    }
    if (w == "D") {
        // Port direction of the entry of the preceding V record. A word this reader does not know leaves it Unknown.
        std::string dir;
        if (lastEntry_ == kNoSignal || defsDone_ || !nextWord(line, pos, dir)) return false;
        store.setDirection(lastEntry_, directionFromWord(dir));
        lastEntry_ = kNoSignal;
        return true;
    }
    return false;
}

}  // namespace lvd::wave
