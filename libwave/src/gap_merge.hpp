// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvdwave/store.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>

namespace lvd::wave {

/// The gaps of a signal that is made step by step from others (a bus, an expression, a comparison): it is
/// recorded where all of its inputs are. The reader calls step() before it takes over the changes of a time
/// and tail() when there are no more. A gap that is open gets longer by itself; a gap that turns out to be
/// empty (recording went off and on at one time) vanishes, so the result does not depend on how the data was
/// cut.
///
/// `Input` gives input i as a pair of the signal and the index of its next unread change.
template <class Input>
class GapMerge {
public:
    GapMerge(const Signal& out, std::size_t inputs, Input input)
        : out_(out)
        , inputs_(inputs)
        , input_(input) {
        active_ = !out.gaps().empty();
        for (std::size_t i = 0; !active_ && i < inputs; ++i)
            active_ = !input_(i).first->gaps().empty();
    }

    struct Step {
        std::optional<Time> stop; ///< the output is not recorded from here on
        bool recorded = true;     ///< and is recorded at the time of the step
    };
    /// The gaps up to time t, a time with a change of an input.
    Step step(Time t) const {
        Step s;
        if (!active_)
            return s;
        // More delta cycles of a step whose value is written: the gap that ended here is there already
        const bool again = out_.changeCount() != 0 && out_.time(out_.changeCount() - 1) >= t;
        for (std::size_t i = 0; i < inputs_; ++i) {
            const Signal* const signal = input_(i).first;
            const Gaps& gaps = signal->gaps();
            if (gaps.empty())
                continue;
            if (const auto g = gaps.at(t)) {
                s.recorded = false;
                take(s.stop, g->from);
            } else if (const auto ended = t == 0 ? std::nullopt : gaps.at(t - 1)) {
                if (ended->next >= signal->changeCount())
                    s.recorded = false; // its value has not come yet
                else if (again)
                    continue;
                take(s.stop, ended->from);
            }
        }
        return s;
    }

    struct Tail {
        std::optional<Time> stop; ///< an input is not recorded after the last change, from here on
        std::optional<Time>
            start; ///< all inputs are recorded again from here on, their values are still to come
        bool recorded() const noexcept { return !stop || start; }
    };
    /// After the last change up to `until`.
    Tail tail(Time until) const {
        Tail r;
        if (!active_)
            return r;
        bool blocked = false;
        for (std::size_t i = 0; i < inputs_; ++i) {
            const auto [signal, next] = input_(i);
            if (signal->gaps().empty())
                continue;
            const auto g = signal->gaps().before(next);
            if (!g || g->from > until)
                continue;
            take(r.stop, g->from);
            if (g->open() || g->to > until)
                blocked = true;
            else
                r.start = std::max(r.start.value_or(0), g->to);
        }
        if (blocked)
            r.start.reset();
        return r;
    }
    /// Is the output as recorded as tail() wants it?
    bool settled(Time until) const { return !active_ || tail(until).recorded() == out_.recording(); }
    /// If it is not: the output is right up to this time.
    Time knownUntil(Time until) const {
        const Gaps& gaps = out_.gaps();
        const Time from = out_.recording() ? tail(until).stop.value_or(0) : gaps[gaps.size() - 1].from;
        return from == 0 ? 0 : from - 1;
    }

    /// Applies a step to the output. True if the value at this time must be written even when it repeats the
    /// last one: it is the first one after a gap.
    static bool apply(Signal& out, const Step& s, Time t) {
        if (s.stop)
            out.stopRecording(*s.stop);
        if (!s.recorded)
            return false;
        out.startRecording(t);
        return !out.gaps().empty() && out.gaps().before(out.changeCount());
    }
    static void apply(Signal& out, const Tail& t) {
        if (t.stop)
            out.stopRecording(*t.stop);
        if (t.recorded())
            out.startRecording(t.start.value_or(0));
    }

private:
    static void take(std::optional<Time>& t, Time v) { t = t ? std::min(*t, v) : v; }

    const Signal& out_;
    std::size_t inputs_;
    Input input_;
    bool active_ = false;
};

} // namespace lvd::wave
