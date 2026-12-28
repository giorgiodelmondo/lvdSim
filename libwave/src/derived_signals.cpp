// SPDX-License-Identifier: GPL-3.0-or-later
#include "gap_merge.hpp"

#include <lvdwave/derived_signals.hpp>

#include <algorithm>
#include <bit>

namespace lvd::wave {

namespace {

/// The time before a change that was not read.
Time before(Time t) noexcept {
    return t == 0 ? 0 : t - 1;
}

} // namespace

// ---- SignalBits -------------------------------------------------------------------------------------------

SignalBits::SignalBits(const Signal& source)
    : source_(source)
    , now_(source.kind() == SignalKind::Logic ? source.width() : 0)
    , generation_(source.generation()) {
    const auto arena = std::make_shared<BlockArena>();
    bits_.reserve(now_.size());
    for (std::size_t b = 0; b < now_.size(); ++b)
        bits_.emplace_back(std::string(), kRootScope, SignalKind::Logic, 1, kNoSignal, arena);
}

void SignalBits::put(Time t, std::uint32_t index, Logic v) {
    Signal& s = bits_[index];
    if (now_[index] == v && s.changeCount() != 0 && (s.gaps().empty() || !s.gaps().before(s.changeCount())))
        return;
    now_[index] = v;
    const char c = toChar(v);
    s.appendLogic(t, {&c, 1});
}

/// Gives the bits the gap before a change of the source; `change` may be the one that is still to come.
void SignalBits::followGap(std::size_t change) {
    const auto gap = source_.gaps().before(change);
    for (Signal& s : bits_) {
        if (gap)
            s.stopRecording(gap->from);
        if (!gap || !gap->open())
            s.startRecording(gap ? gap->to : 0); // 0: the gap has vanished
    }
    if (gap)
        wordValid_ = false; // the first value after it counts for every bit
}

/// Do the bits know what comes after the last change that was read?
bool SignalBits::gapsFollowed() const noexcept {
    return bits_.empty() || source_.recording() == bits_.front().recording();
}

bool SignalBits::update(std::size_t maxChanges) {
    if (source_.generation() != generation_) {
        const auto arena = std::make_shared<BlockArena>();
        for (Signal& s : bits_)
            s.clearChanges(arena);
        for (Signal& s : bits_)
            s.startRecording(0);
        next_ = 0;
        wordValid_ = false;
        generation_ = source_.generation();
    }
    const auto width = static_cast<std::uint32_t>(bits_.size());
    if (width == 0)
        next_ = source_.changeCount();
    const std::size_t count = source_.changeCount();
    const std::size_t stop = count - next_ > maxChanges ? next_ + maxChanges : count;
    const bool gaps = width != 0 && (!source_.gaps().empty() || !bits_.front().gaps().empty());
    for (; next_ < stop; ++next_) {
        if (gaps && (source_.gaps().before(next_) || !bits_.front().recording()))
            followGap(next_);
        std::uint64_t word = 0;
        if (source_.binaryWord(next_, word)) {
            std::uint64_t differ = wordValid_ ? word ^ word_ : ~std::uint64_t{0} >> (64 - width);
            word_ = word;
            wordValid_ = true;
            if (differ == 0)
                continue;
            const Time t = source_.time(next_);
            for (; differ != 0; differ &= differ - 1) {
                const auto b = static_cast<std::uint32_t>(std::countr_zero(differ));
                put(t, b, (word >> b) & 1u ? Logic::L1 : Logic::L0);
            }
        } else {
            wordValid_ = false;
            const Time t = source_.time(next_);
            for (std::uint32_t b = 0; b < width; ++b)
                put(t, b, source_.bit(next_, b));
        }
    }
    if (gaps && next_ == count)
        followGap(next_);
    return next_ == count;
}

Time SignalBits::knownUntil() const noexcept {
    if (source_.generation() != generation_)
        return 0;
    if (next_ < source_.changeCount())
        return before(source_.time(next_));
    if (gapsFollowed())
        return kEverything;
    const Gaps& gaps = source_.recording() ? bits_.front().gaps() : source_.gaps();
    return before(gaps[gaps.size() - 1].from);
}

std::size_t SignalBits::memoryBytes() const noexcept {
    std::size_t n = 0;
    for (const Signal& s : bits_)
        n += s.memoryBytes();
    return n;
}

// ---- BusSignal --------------------------------------------------------------------------------------------

BusSignal::BusSignal(const WaveSpace& space, const std::vector<BusMember>& members)
    : out_(std::string(), kRootScope, SignalKind::Logic, 1) {
    std::uint32_t width = 0;
    for (const BusMember& m : members) {
        const Signal* s = space.findPath(m.path);
        if (s == nullptr) {
            ++width;
            continue;
        }
        const WaveStore* store = space.storeOf(m.path);
        if (std::find(stores_.begin(), stores_.end(), store) == stores_.end())
            stores_.push_back(store);
        if (s->kind() != SignalKind::Logic)
            continue;
        auto src =
            std::find_if(sources_.begin(), sources_.end(), [&](const Source& x) { return x.signal == s; });
        if (src == sources_.end())
            src = sources_.insert(sources_.end(), Source{s, {}});
        if (m.bit >= 0) {
            if (static_cast<std::uint32_t>(m.bit) < s->width())
                src->places.push_back({static_cast<std::uint32_t>(m.bit), width});
            ++width;
        } else {
            for (std::uint32_t b = s->width(); b-- > 0;)
                src->places.push_back({b, width++});
        }
    }
    // A signal of which no bit is used has nothing to say
    std::erase_if(sources_, [](const Source& s) { return s.places.empty(); });
    now_.assign(width, 'U');
    if (width > 1)
        out_ = Signal(std::string(), kRootScope, SignalKind::Logic, width);
    generation_ = generations();
}

std::uint64_t BusSignal::generations() const noexcept {
    std::uint64_t n = 0; // they only go up, so the sum tells if one of them did
    for (const Source& s : sources_)
        n += s.signal->generation();
    return n;
}

Time BusSignal::end() const noexcept {
    // A dataset is there from the start, the current run may still have to reach the times in it
    Time t = kEverything;
    if (stores_.size() > 1)
        for (const WaveStore* s : stores_)
            t = std::min(t, s->endTime());
    return t;
}

void BusSignal::peek(Source& s, Time until) {
    s.pending = s.next < s.signal->changeCount();
    if (s.pending) {
        s.time = s.signal->time(s.next);
        s.pending = s.time <= until;
    }
}

bool BusSignal::apply(Source& s) {
    const std::size_t change = s.next - 1;
    bool changed = false;
    const auto put = [&](const Slot& slot, char c) {
        changed |= now_[slot.position] != c;
        now_[slot.position] = c;
    };
    std::uint64_t word = 0;
    if (s.signal->binaryWord(change, word)) {
        const std::uint64_t differ = s.wordValid ? word ^ s.word : ~std::uint64_t{0};
        s.word = word;
        s.wordValid = true;
        if (differ != 0)
            for (const Slot& slot : s.places)
                if ((differ >> slot.bit) & 1u)
                    put(slot, (word >> slot.bit) & 1u ? '1' : '0');
    } else {
        s.wordValid = false;
        for (const Slot& slot : s.places)
            put(slot, toChar(s.signal->bit(change, slot.bit)));
    }
    return changed;
}

auto BusSignal::gapMerge() const {
    return GapMerge(out_, sources_.size(),
                    [this](std::size_t i) { return std::pair(sources_[i].signal, sources_[i].next); });
}

bool BusSignal::update(std::size_t maxChanges) {
    if (const std::uint64_t g = generations(); g != generation_) {
        out_.clearChanges();
        out_.startRecording(0);
        for (Source& s : sources_) {
            s.next = 0;
            s.wordValid = false;
        }
        now_.assign(now_.size(), 'U');
        started_ = emitted_ = false;
        generation_ = g;
    }
    const Time until = end();
    for (Source& s : sources_)
        peek(s, until);
    const auto gaps = gapMerge();
    using Merge = decltype(gaps);
    std::size_t read = 0;
    while (true) {
        bool any = false;
        Time t = 0;
        for (const Source& s : sources_)
            if (s.pending && (!any || s.time < t)) {
                t = s.time;
                any = true;
            }
        if (!any) {
            Merge::apply(out_, gaps.tail(until));
            return true;
        }
        if (read >= maxChanges)
            return false;

        const bool again = started_ && t == step_; // the rest of a time step that was cut
        const auto gap = gaps.step(t);
        if (again && emitted_) {
            out_.startRecording(t); // a gap after this time that was opened already
            out_.dropLast();
        }
        const bool first = Merge::apply(out_, gap, t);
        bool changed = false;
        for (Source& s : sources_) {
            if (!s.pending || s.time != t)
                continue;
            do {
                ++s.next;
                ++read;
                peek(s, until);
            } while (s.pending && s.time == t);
            changed |= apply(s);
        }
        const std::size_t count = out_.changeCount();
        if (!gap.recorded)
            changed = false;
        else if (count == 0 || first)
            changed = true;
        else if (again)
            changed = now_ != out_.bits(count - 1);
        if (changed)
            out_.appendLogic(t, now_);
        step_ = t;
        started_ = true;
        emitted_ = changed;
    }
}

Time BusSignal::knownUntil() const noexcept {
    if (generations() != generation_)
        return 0;
    const Time until = end();
    Time known = kEverything;
    for (const Source& s : sources_)
        if (s.next < s.signal->changeCount())
            if (const Time t = s.signal->time(s.next); t <= until)
                known = std::min(known, before(t));
    if (known == kEverything)
        if (const auto gaps = gapMerge(); !gaps.settled(until))
            return gaps.knownUntil(until);
    return known;
}

} // namespace lvd::wave
