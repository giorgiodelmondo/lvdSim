// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/store.hpp>

#include "change_block.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>

namespace lvd::wave {

std::size_t Gaps::find(Time t) const noexcept {
    const auto it =
        std::upper_bound(closed_.begin(), closed_.end(), t, [](Time v, const Gap& g) { return v < g.to; });
    return static_cast<std::size_t>(it - closed_.begin()); // the open gap comes after all others
}

std::optional<Gap> Gaps::at(Time t) const noexcept {
    if (const std::size_t i = find(t); i < size())
        if (const Gap g = (*this)[i]; g.from <= t)
            return g;
    return std::nullopt;
}

std::optional<Gap> Gaps::before(std::size_t index) const noexcept {
    if (isOpen() && next_ == index)
        return (*this)[closed_.size()];
    const auto it = std::lower_bound(closed_.begin(), closed_.end(), index,
                                     [](const Gap& g, std::size_t v) { return g.next < v; });
    if (it == closed_.end() || it->next != index)
        return std::nullopt;
    return *it;
}

std::size_t Gaps::findAfter(std::size_t index) const noexcept {
    const auto it = std::upper_bound(closed_.begin(), closed_.end(), index,
                                     [](std::size_t v, const Gap& g) { return v < g.next; });
    return static_cast<std::size_t>(it - closed_.begin()); // the open gap comes after all changes
}

std::optional<Gaps::Part> Gaps::partAt(Time t) const noexcept {
    Part p;
    const std::size_t i = find(t);
    if (i < size()) {
        p.to = (*this)[i].from;
        if (p.to <= t)
            return std::nullopt;
    }
    if (i > 0) {
        p.from = closed_[i - 1].to;
        p.first = closed_[i - 1].next;
    }
    return p;
}

Signal::Signal(std::string name, ScopeId scope, SignalKind kind, std::uint32_t width, SignalId aliasOf,
               std::shared_ptr<BlockArena> arena)
    : name_(std::move(name))
    , scope_(scope)
    , kind_(kind)
    , width_(kind == SignalKind::Logic ? std::max<std::uint32_t>(width, 1) : 1)
    , aliasOf_(aliasOf)
    , arena_(std::move(arena)) {
    // Fewer changes per block for wide signals, so that the plain part stays small
    while (blockShift_ > 6 && (std::uint64_t{width_} << blockShift_) > 65536)
        --blockShift_;
}

void Signal::seal() {
    // A buffer that is kept: sealing happens once per signal and block, for all signals
    thread_local std::vector<std::uint8_t> buffer;
    switch (kind_) {
    case SignalKind::Real:
        block::encodeReal(buffer, times_.data(), times_.size(), reals_.data());
        break;
    case SignalKind::String:
        block::encodeText(buffer, times_.data(), times_.size(), textIds_.data());
        break;
    case SignalKind::Logic:
        if (width_ == 1)
            block::encodeLogic(buffer, times_.data(), times_.size(), scalar_.data(), 1);
        else
            block::encodeLogic(buffer, times_.data(), times_.size(), packed_.data(), width_);
        break;
    }
    if (!arena_)
        arena_ = std::make_shared<BlockArena>();
    if (blocks_.size() == blocks_.capacity())
        blocks_.reserve(blocks_.size() + blocks_.size() / 2 + 4);
    blocks_.push_back({times_.front(), arena_->store(buffer)});
    sealed_ += times_.size();
    sealedBytes_ += buffer.size();
    times_.clear();
    scalar_.clear();
    packed_.clear();
    reals_.clear();
    textIds_.clear();
}

Time Signal::time(std::size_t change) const noexcept {
    if (change >= sealed_)
        return times_[change - sealed_];
    return block::time(blocks_[change >> blockShift_].data, change & (blockSize() - 1));
}

double Signal::real(std::size_t change) const noexcept {
    if (change >= sealed_)
        return reals_[change - sealed_];
    return block::real(blocks_[change >> blockShift_].data, change & (blockSize() - 1));
}

std::uint32_t Signal::textId(std::size_t change) const noexcept {
    if (change >= sealed_)
        return textIds_[change - sealed_];
    return block::text(blocks_[change >> blockShift_].data, change & (blockSize() - 1));
}

std::size_t Signal::countUntil(Time t) const noexcept {
    if (blocks_.empty() || (!times_.empty() && times_.front() <= t))
        return sealed_ + static_cast<std::size_t>(std::upper_bound(times_.begin(), times_.end(), t) - times_.begin());
    const auto it = std::upper_bound(blocks_.begin(), blocks_.end(), t,
                                     [](Time v, const Block& b) { return v < b.start; });
    if (it == blocks_.begin())
        return 0;
    const auto b = static_cast<std::size_t>(it - blocks_.begin()) - 1;
    return (b << blockShift_) + block::countUntil(blocks_[b].data, blockSize(), t);
}

std::size_t Signal::holdIndex(Time t) const noexcept {
    const std::size_t i = countUntil(t) - 1; // kNoIndex if there is none
    if (gaps_.empty() || i == kNoIndex)
        return i;
    const auto part = gaps_.partAt(t);
    return part && i >= part->first ? i : kNoIndex;
}

void Signal::stopRecording(Time from) {
    if (gaps_.isOpen())
        return;
    const std::size_t n = changeCount();
    if (!gaps_.closed_.empty() && gaps_.closed_.back().next == n) { // nothing came since: one gap
        gaps_.since_ = gaps_.closed_.back().from;
        gaps_.closed_.pop_back();
    } else {
        gaps_.since_ = from;
    }
    gaps_.next_ = n;
}

void Signal::startRecording(Time to) {
    if (!gaps_.isOpen())
        return;
    if (to > gaps_.since_)
        gaps_.closed_.push_back({gaps_.since_, to, gaps_.next_});
    gaps_.since_ = Gap::kOpen;
}

std::pair<std::size_t, std::size_t> Signal::changesIn(Time t0, Time t1) const noexcept {
    const std::size_t lo = t0 == 0 ? 0 : countUntil(t0 - 1);
    const std::size_t hi = t1 <= t0 ? lo : countUntil(t1 - 1);
    return {lo, hi};
}

Logic Signal::bit(std::size_t change, std::uint32_t bitIndex) const noexcept {
    if (change < sealed_)
        return block::bit(blocks_[change >> blockShift_].data, change & (blockSize() - 1), bitIndex);
    change -= sealed_;
    if (width_ == 1)
        return static_cast<Logic>(scalar_[change]);
    const std::size_t base = change * bytesPerChange();
    const std::uint8_t byte = packed_[base + bitIndex / 2];
    return static_cast<Logic>((bitIndex & 1u) ? (byte >> 4) : (byte & 0xFu));
}

bool Signal::word(std::size_t change, std::uint64_t& value) const noexcept {
    if (width_ > 64)
        return false;
    if (change < sealed_)
        return block::word(blocks_[change >> blockShift_].data, change & (blockSize() - 1), width_, value);
    std::uint64_t v = 0;
    for (std::uint32_t i = 0; i < width_; ++i) {
        const Logic b = bit(change, i);
        if (!isKnown(b))
            return false;
        v |= std::uint64_t{bitValue(b)} << i;
    }
    value = v;
    return true;
}

bool Signal::binaryWord(std::size_t change, std::uint64_t& value) const noexcept {
    if (kind_ != SignalKind::Logic || width_ > 64)
        return false;
    if (change < sealed_)
        return block::binaryWord(blocks_[change >> blockShift_].data, change & (blockSize() - 1), width_,
                                 value);
    change -= sealed_;
    if (width_ == 1) {
        value = scalar_[change];
        return value <= 1;
    }
    const std::size_t n = bytesPerChange();
    const std::uint8_t* p = &packed_[change * n];
    std::uint64_t v = 0;
    for (std::size_t k = 0; k < n; ++k) {
        if ((p[k] & 0xEEu) != 0) // the codes of 0 and 1 are 0 and 1
            return false;
        v |= std::uint64_t{(p[k] & 1u) | (p[k] >> 3)} << (2 * k);
    }
    value = v;
    return true;
}

std::string Signal::bits(std::size_t change) const {
    std::string s(width_, '0');
    for (std::uint32_t i = 0; i < width_; ++i)
        s[width_ - 1 - i] = toChar(bit(change, i));
    return s;
}

bool Signal::sameValue(std::size_t a, std::size_t b) const noexcept {
    switch (kind_) {
    case SignalKind::Real: {
        const double x = real(a), y = real(b);
        return x == y || (std::isnan(x) && std::isnan(y));
    }
    case SignalKind::String:
        return textId(a) == textId(b);
    case SignalKind::Logic:
        break;
    }
    if (a >= sealed_ && b >= sealed_) {
        a -= sealed_;
        b -= sealed_;
        if (width_ == 1)
            return scalar_[a] == scalar_[b];
        const std::size_t n = bytesPerChange();
        return std::memcmp(&packed_[a * n], &packed_[b * n], n) == 0;
    }
    if (a < sealed_ && b < sealed_ && (a >> blockShift_) == (b >> blockShift_))
        return block::sameLogic(blocks_[a >> blockShift_].data, a & (blockSize() - 1), b & (blockSize() - 1));
    for (std::uint32_t i = 0; i < width_; ++i)
        if (bit(a, i) != bit(b, i))
            return false;
    return true;
}

void Signal::setNibble(std::size_t byteBase, std::uint32_t bitIndex, Logic v) noexcept {
    std::uint8_t& byte = packed_[byteBase + bitIndex / 2];
    const auto code = static_cast<std::uint8_t>(v);
    byte = (bitIndex & 1u) ? static_cast<std::uint8_t>((byte & 0x0Fu) | (code << 4))
                           : static_cast<std::uint8_t>((byte & 0xF0u) | code);
}

void Signal::appendLogic(Time t, std::string_view msbFirst) {
    assert(kind_ == SignalKind::Logic);
    assert(times_.empty() || t >= times_.back());
    sealIfFull();

    if (width_ == 1) {
        scalar_.push_back(static_cast<std::uint8_t>(msbFirst.empty() ? Logic::X : fromChar(msbFirst.back())));
        times_.push_back(t);
        return;
    }

    const std::size_t base = packed_.size();
    packed_.resize(base + bytesPerChange(), 0);

    // Left extension: zero unless the leading character is x/z/u.
    Logic pad = Logic::L0;
    if (!msbFirst.empty()) {
        const Logic lead = fromChar(msbFirst.front());
        if (lead == Logic::X || lead == Logic::Z || lead == Logic::U)
            pad = lead;
    }

    const std::size_t n = msbFirst.size();
    for (std::uint32_t i = 0; i < width_; ++i) {
        // Bit i counted from the least significant end of the supplied string.
        const Logic v = i < n ? fromChar(msbFirst[n - 1 - i]) : pad;
        setNibble(base, i, v);
    }
    times_.push_back(t);
}

void Signal::appendReal(Time t, double v) {
    assert(kind_ == SignalKind::Real);
    assert(times_.empty() || t >= times_.back());
    sealIfFull();
    reals_.push_back(v);
    times_.push_back(t);
}

void Signal::appendText(Time t, std::string_view s) {
    assert(kind_ == SignalKind::String);
    assert(times_.empty() || t >= times_.back());
    sealIfFull();

    std::string key(s);
    auto it = tableIndex_.find(key);
    if (it == tableIndex_.end()) {
        it = tableIndex_.emplace(key, static_cast<std::uint32_t>(table_.size())).first;
        table_.push_back(std::move(key));
    }
    textIds_.push_back(it->second);
    times_.push_back(t);
}

std::vector<std::size_t> Signal::bitChanges(std::uint32_t bitIndex) const {
    std::vector<std::size_t> out;
    if (kind_ != SignalKind::Logic || bitIndex >= width_)
        return out;
    Logic prev = Logic::L0;
    for (std::size_t i = 0; i < changeCount(); ++i) {
        const Logic v = bit(i, bitIndex);
        if (i == 0 || v != prev || (!gaps_.empty() && gaps_.before(i)))
            out.push_back(i);
        prev = v;
    }
    return out;
}

std::size_t Signal::memoryBytes() const noexcept {
    return sealedBytes_ + gaps_.closed_.capacity() * sizeof(Gap) + blocks_.capacity() * sizeof(Block) +
           times_.capacity() * sizeof(Time) + scalar_.capacity() + packed_.capacity() +
           reals_.capacity() * sizeof(double) + textIds_.capacity() * sizeof(std::uint32_t);
}

// ---------------------------------------------------------------------------------------------

WaveStore::WaveStore() {
    scopes_.push_back(Scope{});
}

ScopeId WaveStore::addScope(ScopeId parent, std::string name, int type) {
    const auto id = static_cast<ScopeId>(scopes_.size());
    Scope s;
    s.name = std::move(name);
    s.parent = parent;
    s.type = type;
    scopes_.push_back(std::move(s));
    scopes_[parent].children.push_back(id);
    pathIndexValid_ = false;
    scopeIndexValid_ = false;
    return id;
}

SignalId WaveStore::addSignal(ScopeId scope, std::string name, SignalKind kind, std::uint32_t width) {
    const auto id = static_cast<SignalId>(signals_.size());
    signals_.emplace_back(std::move(name), scope, kind, width, kNoSignal, arena_);
    scopes_[scope].signalIds.push_back(id);
    pathIndexValid_ = false;
    return id;
}

SignalId WaveStore::addAlias(ScopeId scope, std::string name, SignalId target) {
    const SignalId real = resolve(target);
    const Signal& t = signals_[real];
    const auto id = static_cast<SignalId>(signals_.size());
    signals_.emplace_back(std::move(name), scope, t.kind(), t.width(), real);
    scopes_[scope].signalIds.push_back(id);
    pathIndexValid_ = false;
    return id;
}

SignalId WaveStore::resolve(SignalId id) const noexcept {
    const SignalId a = signals_[id].aliasOf();
    return a == kNoSignal ? id : a;
}

const Signal& WaveStore::signal(SignalId id) const {
    return signals_[resolve(id)];
}
Signal& WaveStore::mutableSignal(SignalId id) {
    return signals_[resolve(id)];
}

std::string WaveStore::scopePath(ScopeId id) const {
    std::vector<const std::string*> parts;
    for (ScopeId s = id; s != kRootScope; s = scopes_[s].parent)
        parts.push_back(&scopes_[s].name);
    std::string out;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it) {
        if (!out.empty())
            out += '.';
        out += **it;
    }
    return out;
}

std::string WaveStore::pathOf(SignalId id) const {
    std::string p = scopePath(signals_[id].scope());
    if (!p.empty())
        p += '.';
    p += signals_[id].name();
    return p;
}

SignalId WaveStore::findSignal(std::string_view path) const {
    if (!pathIndexValid_) {
        pathIndex_.clear();
        pathIndex_.reserve(signals_.size());
        for (SignalId i = 0; i < signals_.size(); ++i)
            pathIndex_.emplace(pathOf(i), i);
        pathIndexValid_ = true;
    }
    auto it = pathIndex_.find(std::string(path));
    return it == pathIndex_.end() ? kNoSignal : it->second;
}

ScopeId WaveStore::findScope(std::string_view path) const {
    if (!scopeIndexValid_) {
        scopeIndex_.clear();
        scopeIndex_.reserve(scopes_.size());
        for (ScopeId i = 0; i < scopes_.size(); ++i)
            scopeIndex_.emplace(scopePath(i), i);
        scopeIndexValid_ = true;
    }
    auto it = scopeIndex_.find(std::string(path));
    return it == scopeIndex_.end() ? kNoScope : it->second;
}

bool Signal::dropRepeatedLast() {
    const std::size_t n = changeCount();
    if (n < 2 || !sameValue(n - 1, n - 2) || gaps_.before(n - 1))
        return false;
    dropLast();
    return true;
}

void Signal::dropLast() {
    assert(!times_.empty());
    times_.pop_back();
    switch (kind_) {
    case SignalKind::Real:
        reals_.pop_back();
        break;
    case SignalKind::String:
        textIds_.pop_back();
        break;
    case SignalKind::Logic:
        if (width_ == 1)
            scalar_.pop_back();
        else
            packed_.resize(packed_.size() - bytesPerChange());
        break;
    }
}

void Signal::clearChanges() {
    blocks_ = {};
    if (arena_.use_count() == 1)
        arena_.reset(); // seal() makes a new one
    sealed_ = sealedBytes_ = 0;
    times_.clear();
    scalar_.clear();
    packed_.clear();
    reals_.clear();
    textIds_.clear();
    table_.clear();
    tableIndex_.clear();
    gaps_.closed_ = {};
    gaps_.next_ = 0;
    if (gaps_.isOpen())
        gaps_.since_ = 0;
    ++generation_;
}

void Signal::clearChanges(std::shared_ptr<BlockArena> arena) {
    clearChanges();
    arena_ = std::move(arena);
}

void WaveStore::clearValues() {
    auto arena = std::make_shared<BlockArena>(); // releases the blocks of the old run
    for (Signal& s : signals_)
        s.clearChanges(s.aliasOf() == kNoSignal ? arena : nullptr);
    arena_ = std::move(arena);
    start_ = end_ = 0;
    haveTime_ = false;
}

void WaveStore::extendTimeRange(Time t) noexcept {
    if (!haveTime_) {
        start_ = end_ = t;
        haveTime_ = true;
        return;
    }
    start_ = std::min(start_, t);
    end_ = std::max(end_, t);
}

std::uint64_t WaveStore::totalChanges() const noexcept {
    std::uint64_t n = 0;
    for (const Signal& s : signals_)
        if (s.aliasOf() == kNoSignal)
            n += s.changeCount();
    return n;
}

std::size_t WaveStore::memoryBytes() const noexcept {
    std::size_t n = 0;
    for (const Signal& s : signals_)
        n += s.memoryBytes();
    return n;
}

} // namespace lvd::wave
