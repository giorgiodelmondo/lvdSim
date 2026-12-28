// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvdwave/store.hpp>

#include <cstddef>
#include <limits>
#include <string_view>
#include <vector>

namespace lvd::wave {

struct MinMax {
    double min = std::numeric_limits<double>::infinity();
    double max = -std::numeric_limits<double>::infinity();

    bool empty() const noexcept { return min > max; }
    void add(double v) noexcept;
    void merge(const MinMax& o) noexcept;
};

/// Numeric view of a signal with a min/max pyramid, so the minimum and maximum over any run of value
/// changes is found without touching the raw changes. Used for analog rendering and zoomed-out views.
///
/// Numeric value per change: Real signals use the double. Logic signals up to 64 bits use the integer
/// value (two's complement when signed) if every bit is 0/1/L/H, otherwise the change has no value
/// (NaN) and is ignored by queries. String signals have no numeric view.
///
/// Memory is about 1 byte per change for the pyramid; the values themselves are read from the signal, which must
/// outlive the index. An index built from values keeps them (8 bytes per change).
class NumericIndex {
public:
    /// Build for a signal. O(n).
    static NumericIndex build(const Signal& signal, bool isSigned = false);

    /// Build from numeric values computed elsewhere, one per change (NaN: no value), for rows that are not
    /// a single signal (virtual buses). `update` does nothing on such an index; build it again instead. O(n).
    static NumericIndex fromValues(std::vector<double> values, bool isSigned = false);

    /// Append the changes added to the signal since the last build or update. Amortised O(new changes).
    /// Starts again from the first change when the signal was cleared (Signal::generation()). The last change
    /// of the signal may have been dropped or replaced since then (Signal::dropLast).
    void update(const Signal& signal);

    bool valid() const noexcept { return valid_; }
    bool isSigned() const noexcept { return signed_; }
    std::size_t size() const noexcept { return count_; }
    /// Numeric value of change i; NaN if none.
    double value(std::size_t i) const noexcept;

    /// Min and max over changes [first, last). Empty result if the range has no numeric change.
    /// O(log n).
    MinMax range(std::size_t first, std::size_t last) const noexcept;

private:
    static constexpr std::size_t kFanout = 16;

    void rebuildFrom(std::size_t firstChanged);

    bool valid_ = false;
    bool signed_ = false;
    bool detached_ = false; ///< built from values: not tied to a signal
    std::uint32_t generation_ = 0;
    const Signal* signal_ = nullptr;
    std::size_t count_ = 0; ///< changes covered
    std::vector<double> values_; ///< only when built from values
    std::vector<std::vector<MinMax>> levels_;  // levels_[0] summarises kFanout raw values per entry
};

/// Numeric value of one change of a signal under the rules above (NaN if none).
double numericValue(const Signal& signal, std::size_t change, bool isSigned) noexcept;

/// Numeric value of a bit string written most significant bit first ('0' '1' 'L' 'H' known, anything else
/// unknown), under the same rules: NaN if a bit is unknown, the string is empty or longer than 64 bits.
double numericValueOfBits(std::string_view bits, bool isSigned) noexcept;

}  // namespace lvd::wave
