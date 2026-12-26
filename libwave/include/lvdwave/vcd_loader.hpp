// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvdwave/result.hpp>
#include <lvdwave/store.hpp>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace lvd::wave {

/// What a loader noticed in a file it could read.
struct LoadReport {
    /// Things that were skipped or cut, each once ("line 120: value of an undeclared identifier ..., 3
    /// times").
    std::vector<std::string> warnings;
    std::uint64_t bytes = 0; ///< size read
    std::uint64_t lines = 0; ///< VCD only
};

/// Loads a value change dump (VCD, IEEE 1364 clause "Value change dump files") into a WaveStore.
///
/// Read are the four-state scalars and vectors, the nine-valued letters some VHDL simulators write, reals
/// (`r`) and the common string extension (`s`). The file is read in blocks, so memory grows with the changes
/// and not with the text; time is linear in the file size. A vector gets its range in the name
/// ("count[7:0]"), as in FST files; two variables with one identifier share their data (alias).
///
/// A file cut in the middle of the value changes (a simulation that was killed, or that still writes) loads
/// up to the cut, with a warning; a last word without a line end or blank after it counts as cut. Values
/// repeated by $dumpall and its like are no changes. Loaded with a warning are also: no $timescale, scopes
/// without a name, an identifier declared with two types, string values with blanks, reals and times out of
/// range (nothing after such a time is read). An error is returned, with the line, for what cannot be
/// trusted: no or unfinished declarations, a declaration that cannot be read, times that go back, a port dump
/// (extended VCD), text that is no VCD.
///
/// `cancel`, if given, may be set by another thread: the load then ends early, with an error. A file that
/// needs more memory than there is gives an error too.
Result<WaveStore> loadVcd(const std::string& path, LoadReport* report = nullptr,
                          const std::atomic<bool>* cancel = nullptr);

enum class WaveFileFormat { Unknown, Fst, Vcd };

/// Tells the format from the first bytes, not from the name. Unknown: neither, or not readable.
WaveFileFormat detectWaveFile(const std::string& path);

/// Loads a finished waveform file of either format.
Result<WaveStore> loadWaveFile(const std::string& path, LoadReport* report = nullptr,
                               const std::atomic<bool>* cancel = nullptr);

} // namespace lvd::wave
