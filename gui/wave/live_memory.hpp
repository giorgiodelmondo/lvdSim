// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace lvd::gui {

/// A memory of the running simulation that is not in the waveform: the simulator knows its present contents,
/// and the words are read when they are needed.
struct LiveMemory {
    QString path;            ///< dotted, as the waveform would name it: "top.ram.mem"
    QString shellPath;       ///< as the simulator names it: "/ram/mem"; a word is "/ram/mem(3)"
    std::int64_t left = 0;   ///< index of the first word as declared
    std::int64_t right = 0;  ///< index of the last word as declared
    std::uint32_t width = 1; ///< bits per word
    std::int64_t low() const noexcept { return std::min(left, right); }
    std::int64_t high() const noexcept { return std::max(left, right); }
    std::size_t depth() const noexcept { return static_cast<std::size_t>(high() - low()) + 1; }
};

/// Words of a memory as bits, most significant first; an empty text for a word that cannot be read. Nothing
/// at all when the simulator did not answer.
using LiveWords = std::optional<std::vector<std::string>>;
/// Reads `count` words from word number `first` on (index low() + first) and calls `done` later. False, and
/// `done` is not called, when the simulator cannot be asked now (a run is going).
using LiveMemoryReader = std::function<bool(const LiveMemory& memory, std::size_t first, std::size_t count,
                                            std::function<void(const LiveWords&)> done)>;

} // namespace lvd::gui
