// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvdwave/display_model.hpp>
#include <lvdwave/lod.hpp>
#include <lvdwave/store.hpp>

#include <string>
#include <utility>

namespace lvd::gui {

using lvd::wave::Logic;
using lvd::wave::Radix;
using lvd::wave::Time;

/// How a row is drawn.
enum class WaveClass {
    Scalar, ///< one bit: levels and edges
    Bus,    ///< vector, enumeration, real or virtual bus: value segments with text
    Analog, ///< numeric trace
};

/// Read-only view of the changes behind one wave row. The renderer depends on this interface only, so
/// it works for plain signals and for virtual buses alike.
class RowSource {
public:
    virtual ~RowSource() = default;

    virtual WaveClass waveClass() const = 0;
    virtual std::size_t count() const = 0;
    virtual Time time(std::size_t change) const = 0;
    /// Index of the change in effect at t, or lvd::wave::kNoIndex, also in a gap. O(log n).
    virtual std::size_t holdIndex(Time t) const = 0;
    /// Changes with t0 <= time < t1 as [first, last). O(log n).
    virtual std::pair<std::size_t, std::size_t> changesIn(Time t0, Time t1) const = 0;

    /// The times in which the row was not recorded. None unless a source says otherwise.
    virtual const lvd::wave::Gaps& gaps() const;
    /// Up to when a change is held: the next change, a gap, or `end` (the end of the data) for the last one.
    double heldUntil(std::size_t change, double end) const;

    /// Scalar rows: logic value of a change.
    virtual Logic scalar(std::size_t change) const = 0;
    /// Bus rows: true if the value of the change contains X, U, W, Z or don't care.
    virtual bool isUnknown(std::size_t change) const = 0;
    /// Text of a change's value in a radix.
    virtual std::string text(std::size_t change, Radix radix) const = 0;
    /// Analog rows (and anything with a numeric view): the min/max index, or nullptr.
    virtual const lvd::wave::NumericIndex* numeric() const = 0;
};

/// A signal of the store, or one made from others: an expression, a bit of a vector, a virtual bus
/// (lvd::wave::DerivedSignals). Does not own the signal or the index; both must outlive it. With `bus` set a
/// single bit is drawn as a bus too.
class SignalSource final : public RowSource {
public:
    SignalSource(const lvd::wave::Signal& signal, const lvd::wave::NumericIndex* index, bool analog,
                 bool bus = false);

    WaveClass waveClass() const override { return class_; }
    std::size_t count() const override { return s_.changeCount(); }
    Time time(std::size_t c) const override { return s_.time(c); }
    std::size_t holdIndex(Time t) const override { return s_.holdIndex(t); }
    std::pair<std::size_t, std::size_t> changesIn(Time a, Time b) const override {
        return s_.changesIn(a, b);
    }
    const lvd::wave::Gaps& gaps() const override { return s_.gaps(); }
    Logic scalar(std::size_t c) const override { return s_.bit(c, 0); }
    bool isUnknown(std::size_t change) const override;
    std::string text(std::size_t change, Radix radix) const override;
    const lvd::wave::NumericIndex* numeric() const override { return index_; }

private:
    const lvd::wave::Signal& s_;
    const lvd::wave::NumericIndex* index_;
    WaveClass class_;
};

} // namespace lvd::gui
