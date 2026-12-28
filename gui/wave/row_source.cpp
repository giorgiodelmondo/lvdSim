// SPDX-License-Identifier: GPL-3.0-or-later
#include "wave/row_source.hpp"

#include <lvdwave/radix.hpp>

#include <algorithm>

namespace lvd::gui {

using namespace lvd::wave;

const Gaps& RowSource::gaps() const {
    static const Gaps kNone;
    return kNone;
}

double RowSource::heldUntil(std::size_t change, double end) const {
    const double t = change + 1 < count() ? static_cast<double>(time(change + 1)) : end;
    if (const Gaps& g = gaps(); !g.empty())
        if (const auto gap = g.before(change + 1))
            return std::min(t, static_cast<double>(gap->from));
    return t;
}

SignalSource::SignalSource(const Signal& signal, const NumericIndex* index, bool analog, bool bus)
    : s_(signal)
    , index_(index) {
    if (analog && index != nullptr && index->valid())
        class_ = WaveClass::Analog;
    else if (!bus && signal.kind() == SignalKind::Logic && signal.width() == 1)
        class_ = WaveClass::Scalar;
    else
        class_ = WaveClass::Bus;
}

bool SignalSource::isUnknown(std::size_t change) const {
    if (s_.kind() != SignalKind::Logic)
        return false;
    if (std::uint64_t v = 0; s_.word(change, v))
        return false;
    for (std::uint32_t i = 0; i < s_.width(); ++i)
        if (!isKnown(s_.bit(change, i)))
            return true;
    return false;
}

std::string SignalSource::text(std::size_t change, Radix radix) const {
    return formatValue(s_, change, radix);
}

} // namespace lvd::gui
