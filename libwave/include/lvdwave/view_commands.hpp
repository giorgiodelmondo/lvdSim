// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvdwave/result.hpp>

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace lvd::wave {

/// One step of what `wave zoom`, `wave cursor` and `configure wave` ask the wave window for. Times stay text
/// ("100 ns"), because only the window knows the time unit of its waveform.
struct ViewCommand {
    enum class Kind {
        ZoomFull,
        ZoomRange, ///< from, to
        ZoomIn,    ///< factor
        ZoomOut,   ///< factor
        ZoomPrevious,
        ZoomNext,
        ZoomCursors, ///< between the active cursor and its neighbour
        CursorAdd,   ///< time, name, lock (each may be missing)
        CursorActive,
        CursorConfigure, ///< time, name, lock of `cursor`
        CursorDelete,
        CursorDeleteAll,
        CursorSee, ///< scrolls to `cursor`
        Columns,   ///< nameWidth, valueWidth, nameLevels
    };
    Kind kind = Kind::ZoomFull;
    std::string from, to;
    double factor = 2.0;
    std::string cursor; ///< a number from 1, or a name; empty: the active cursor
    std::optional<std::string> time, name;
    std::optional<bool> lock;
    std::optional<int> nameWidth, valueWidth; ///< pixels
    std::optional<int> nameLevels;            ///< path levels in the name column, 0 for all
};

/// True for the words of a command parseViewCommand() is for (`wave ...`, `configure wave ...`,
/// `WaveRestoreZoom`, `WaveRestoreCursors`), whether or not its arguments are right.
bool isViewCommand(const std::vector<std::string>& words);

/// Parses such a command, given with its first word. A time may be one word or a number and its unit. One
/// command can ask for several steps. `configure wave` options lvdsim has no use for are skipped.
Result<std::vector<ViewCommand>> parseViewCommand(const std::vector<std::string>& words);

/// The part of the wave window a saved format keeps besides the rows.
struct ViewSetup {
    struct Cursor {
        double time = 0.0; ///< store units
        std::string name;  ///< empty: no name of its own
        bool locked = false;
    };
    std::vector<Cursor> cursors;
    int active = 0;                                 ///< index of the active cursor
    std::optional<std::pair<double, double>> range; ///< times shown, nothing: the whole run
    int nameWidth = 0, valueWidth = 0;              ///< pixels, 0: not known
};

/// The setup as commands, one per line; parseViewCommand() reads them back. Older versions of lvdsim skip
/// these lines when they load the file. `timescaleExponent` is the unit of the times (see WaveStore).
std::string exportViewScript(const ViewSetup& setup, int timescaleExponent);

/// A whole number of store units as text with a unit ("1500 ps"), exact.
std::string exactTime(double time, int timescaleExponent);

} // namespace lvd::wave
