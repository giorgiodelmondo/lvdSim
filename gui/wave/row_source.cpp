// SPDX-License-Identifier: GPL-3.0-or-later
#include "wave/row_source.hpp"

#include <lvdwave/radix.hpp>

namespace lvd::gui {

using namespace lvd::wave;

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
