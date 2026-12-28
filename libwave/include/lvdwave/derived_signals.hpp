// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvdwave/display_model.hpp>
#include <lvdwave/store.hpp>
#include <lvdwave/wave_space.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace lvd::wave {

/// Signals made from the changes of other signals and kept in the compact form of the store: the bits of a
/// vector (SignalBits) and virtual buses (BusSignal). update() goes on where the last call stopped, so a live
/// run costs its new changes only, and a long first build can be cut into pieces. The outputs are ordinary
/// signals for the renderers, NumericIndex and the searches; an update may replace the last change of a bus.
///
/// The sources must outlive the object and may only grow between updates, or be cleared
/// (Signal::clearChanges, a restarted live run): the next update then starts again. The outputs keep their
/// addresses. An output is recorded where all of its sources are (Signal::gaps()).
class DerivedSignals {
public:
    static constexpr Time kEverything = std::numeric_limits<Time>::max();

    virtual ~DerivedSignals() = default;

    /// Reads about `maxChanges` more source changes. True if there are no more.
    virtual bool update(std::size_t maxChanges = std::numeric_limits<std::size_t>::max()) = 0;
    /// The outputs are right up to this time: the one before the first change that was not read, kEverything
    /// if there is none. O(sources).
    virtual Time knownUntil() const noexcept = 0;
    bool complete() const noexcept { return knownUntil() == kEverything; }
    /// Size of the outputs in bytes, on the heap or in mapped files.
    virtual std::size_t memoryBytes() const noexcept = 0;
};

/// Every bit of a Logic signal as a signal of its own, with only the changes of that bit (glitches inside a
/// time step included). One pass over the source serves all bits, and they share the memory for their blocks.
class SignalBits final : public DerivedSignals {
public:
    explicit SignalBits(const Signal& source);

    /// Bit 0 is the least significant.
    const Signal& bit(std::uint32_t index) const { return bits_[index]; }

    bool update(std::size_t maxChanges = std::numeric_limits<std::size_t>::max()) override;
    Time knownUntil() const noexcept override;
    std::size_t memoryBytes() const noexcept override;

private:
    void put(Time t, std::uint32_t index, Logic v);
    void followGap(std::size_t change);
    bool gapsFollowed() const noexcept;

    const Signal& source_;
    std::vector<Signal> bits_;
    std::vector<Logic> now_;
    std::size_t next_ = 0; ///< the next change to read
    std::uint32_t generation_;
    std::uint64_t word_ = 0; ///< the value before next_ if wordValid_
    bool wordValid_ = false;
};

/// A virtual bus: its members, first the most significant, put together into one vector. A member is a whole
/// signal or a single bit, of the current waveform or of a dataset. A missing member, a bit outside of its
/// signal and a member without a value yet read as U; Real and String members contribute nothing.
///
/// There is one change per time step in which the value of the bus becomes another one. When more delta
/// cycles of the last time step arrive with a later update, its change is replaced, so the result does not
/// depend on how the data was cut into updates. If the members are of several waveforms, the bus ends with
/// the shortest.
class BusSignal final : public DerivedSignals {
public:
    BusSignal(const WaveSpace& space, const std::vector<BusMember>& members);

    const Signal& signal() const noexcept { return out_; }
    /// Number of bits; 0 if no member contributes one (the signal then has no changes).
    std::uint32_t width() const noexcept { return static_cast<std::uint32_t>(now_.size()); }

    bool update(std::size_t maxChanges = std::numeric_limits<std::size_t>::max()) override;
    Time knownUntil() const noexcept override;
    std::size_t memoryBytes() const noexcept override { return out_.memoryBytes(); }

private:
    struct Slot {
        std::uint32_t bit;      ///< of the source
        std::uint32_t position; ///< in now_
    };
    struct Source {
        const Signal* signal;
        std::vector<Slot> places;
        std::size_t next = 0;   ///< the next change to read
        std::uint64_t word = 0; ///< the value before `next` if wordValid
        bool wordValid = false;
        bool pending = false; ///< update(): there is a change to read, at `time`
        Time time = 0;
    };
    std::uint64_t generations() const noexcept;
    Time end() const noexcept; ///< the last time all waveforms of the members have reached
    bool apply(Source& s);     ///< takes over the value before s.next; true if the bus changed
    static void peek(Source& s, Time until);
    auto gapMerge() const;

    std::vector<Source> sources_;
    std::vector<const WaveStore*> stores_; ///< of the members, each once
    std::string now_;                      ///< the value of the bus, as Signal::bits()
    Signal out_;
    Time step_ = 0;        ///< the last time step read
    bool started_ = false; ///< there is one
    bool emitted_ = false; ///< it gave a change
    std::uint64_t generation_ = 0;
};

} // namespace lvd::wave
