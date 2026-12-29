// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sim/parsers/object_replies.hpp"
#include "wave/live_memory.hpp"

namespace lvd::gui {

/// Can this object be a memory (an array of words)? A quick look at its type, for menus: an array of one
/// dimension with a type of the user may still be a plain vector.
bool mayBeMemory(const SimObject& object);

/// The memories in the reply of memoryListQuery(), sorted by path. `tops` are the names of the
/// top levels in the waveform; the simulator leaves the first one out of its paths.
///
/// An array of arrays of words is one memory for every row of the outer arrays ("m(0)", "m(1)"), as in the
/// waveform; with more than 64 rows it is one memory whose words are the rows.
lvd::Result<QVector<LiveMemory>> parseMemoryList(const QString& json, const QStringList& tops);

/// The reply of memoryWordsQuery(): one text of bits per word, most significant first, empty for a word whose
/// value is not understood. Integers are given in two's complement with `width` bits.
lvd::Result<std::vector<std::string>> parseMemoryWords(const QString& json, std::uint32_t width);

} // namespace lvd::gui
