// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/lod.hpp>

#include <algorithm>
#include <cmath>

namespace lvd::wave {

void MinMax::add(double v) noexcept {
    if (std::isnan(v)) return;
    min = std::min(min, v);
    max = std::max(max, v);
}

void MinMax::merge(const MinMax& o) noexcept {
    min = std::min(min, o.min);
    max = std::max(max, o.max);
}

double numericValue(const Signal& s, std::size_t change, bool isSigned) noexcept {
    switch (s.kind()) {
        case SignalKind::Real:
            return s.real(change);
        case SignalKind::String:
            return std::nan("");
        case SignalKind::Logic:
            break;
    }
    const std::uint32_t w = s.width();
    if (w > 64) return std::nan("");
    std::uint64_t v = 0;
    if (!s.word(change, v)) return std::nan("");
    if (isSigned && w < 64 && (v >> (w - 1)) != 0) v |= ~std::uint64_t{0} << w;  // sign extend
    if (isSigned) return static_cast<double>(static_cast<std::int64_t>(v));
    return static_cast<double>(v);
}

double numericValueOfBits(std::string_view bits, bool isSigned) noexcept {
    const std::size_t w = bits.size();
    if (w == 0 || w > 64) return std::nan("");
    std::uint64_t v = 0;
    for (char c : bits) {
        v <<= 1;
        if (c == '1' || c == 'H' || c == 'h') v |= 1;
        else if (c != '0' && c != 'L' && c != 'l') return std::nan("");
    }
    if (isSigned && w < 64 && (v >> (w - 1)) != 0) v |= ~std::uint64_t{0} << w;  // sign extend
    if (isSigned) return static_cast<double>(static_cast<std::int64_t>(v));
    return static_cast<double>(v);
}

NumericIndex NumericIndex::fromValues(std::vector<double> values, bool isSigned) {
    NumericIndex idx;
    idx.signed_ = isSigned;
    idx.valid_ = true;
    idx.detached_ = true;
    idx.values_ = std::move(values);
    idx.count_ = idx.values_.size();
    if (idx.count_ != 0) idx.rebuildFrom(0);
    return idx;
}

NumericIndex NumericIndex::build(const Signal& signal, bool isSigned) {
    NumericIndex idx;
    idx.signed_ = isSigned;
    idx.valid_ = signal.kind() == SignalKind::Real || (signal.kind() == SignalKind::Logic && signal.width() <= 64);
    idx.generation_ = signal.generation();
    if (idx.valid_) idx.update(signal);
    return idx;
}

double NumericIndex::value(std::size_t i) const noexcept {
    if (detached_) return values_[i];
    // The signal may have been cleared since the last update
    return i < signal_->changeCount() ? numericValue(*signal_, i, signed_) : std::nan("");
}

void NumericIndex::update(const Signal& signal) {
    if (!valid_ || detached_) return;
    signal_ = &signal;
    if (signal.generation() != generation_) {
        // The signal was cleared (a restarted live run): its changes are all new
        count_ = 0;
        levels_.clear();
        generation_ = signal.generation();
    }
    // The last change covered may have been replaced or removed since (Signal::dropLast)
    const std::size_t old = std::min(count_, signal.changeCount());
    count_ = signal.changeCount();
    if (count_ == 0)
        levels_.clear();
    else
        rebuildFrom(old == 0 ? 0 : old - 1);
}

void NumericIndex::rebuildFrom(std::size_t firstChanged) {
    // Level 0 is built from raw values, each higher level from the one below.
    std::size_t changed = firstChanged;
    std::size_t srcCount = count_;
    for (std::size_t level = 0;; ++level) {
        const std::size_t blocks = (srcCount + kFanout - 1) / kFanout;
        if (level >= levels_.size()) levels_.emplace_back();
        std::vector<MinMax>& dst = levels_[level];
        dst.resize(blocks);

        for (std::size_t b = changed / kFanout; b < blocks; ++b) {
            MinMax m;
            const std::size_t lo = b * kFanout;
            const std::size_t hi = std::min(lo + kFanout, srcCount);
            if (level == 0) {
                for (std::size_t i = lo; i < hi; ++i) m.add(value(i));
            } else {
                const std::vector<MinMax>& src = levels_[level - 1];
                for (std::size_t i = lo; i < hi; ++i) m.merge(src[i]);
            }
            dst[b] = m;
        }

        if (blocks <= 1) {
            levels_.resize(level + 1);
            break;
        }
        changed = changed / kFanout;
        srcCount = blocks;
    }
}

MinMax NumericIndex::range(std::size_t first, std::size_t last) const noexcept {
    MinMax out;
    last = std::min(last, count_);
    if (first >= last) return out;

    std::size_t l = first, h = last;

    // Ragged edges at the raw level.
    while (l < h && l % kFanout != 0) out.add(value(l++));
    while (l < h && h % kFanout != 0) out.add(value(--h));
    if (l >= h) return out;
    l /= kFanout;
    h /= kFanout;

    for (std::size_t level = 0; level < levels_.size() && l < h; ++level) {
        const std::vector<MinMax>& v = levels_[level];
        while (l < h && l % kFanout != 0) out.merge(v[l++]);
        while (l < h && h % kFanout != 0) out.merge(v[--h]);
        l /= kFanout;
        h /= kFanout;
    }
    return out;
}

}  // namespace lvd::wave
