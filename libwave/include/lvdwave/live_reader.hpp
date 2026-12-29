// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvdwave/result.hpp>
#include <lvdwave/store.hpp>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace lvd::wave {

namespace platform {
class StreamFile;
}

/// What one poll() found.
struct PollResult {
    std::size_t valueChanges = 0;        ///< value changes appended to signals
    std::size_t newSignals = 0;          ///< signals (and aliases) defined by this poll
    bool definitionsCompleted = false;   ///< the end-of-definitions marker was read by this poll
    bool timeAdvanced = false;           ///< simulation time moved forward
    bool recordingChanged =
        false; ///< a signal is recorded from now on, or not any more (Signal::recording())
    /// The simulator restarted at time zero (an R record): every value change of the store was removed before the
    /// values of the new run were added. Signals and scopes stay. Views must drop what they derived from the old
    /// values; incremental indexes notice it through Signal::generation().
    bool restarted = false;
    bool outOfMemory = false; ///< no room for more values: recording stopped in this poll (see recordingStopped())
    std::uint64_t left = 0; ///< bytes that were in the file and not read: the time given was over
    std::size_t badLines = 0;            ///< records that could not be understood and were skipped

    bool changed() const noexcept {
        return valueChanges != 0 || newSignals != 0 || timeAdvanced || restarted || recordingChanged;
    }
};

/// Reads the append-only waveform stream that the NVC fork writes with `--format=live` while the
/// simulation is running. Each poll() reads what was appended since the previous one and adds it to
/// the store: the first polls build the scope tree and the signals, later ones append value changes.
///
/// A trailing line that the writer has not finished yet is kept and completed by the next poll.
/// Signals are never added after definitionsComplete(), so references into the store stay valid.
/// A restart of the simulation (`restart` in the shell) clears the values and keeps the signals: see
/// PollResult::restarted.
/// A stream may say that some signals are not recorded for a time (W records): see Signal::gaps(). A restart
/// keeps what is recorded and what is not. The reader is not thread safe: poll() and any use of the store
/// must be on the same thread.
class LiveReader {
public:
    explicit LiveReader(std::string path);
    ~LiveReader();

    /// Read new data. Fails if the file cannot be opened (the simulator may not have created it yet)
    /// or the header is wrong. An empty result is not an error. The file stays open from the first success on.
    /// With a time the call returns soon after it, perhaps with a part of the new data (PollResult::left): a
    /// window that has to catch up stays usable.
    Result<PollResult> poll(WaveStore& store, std::chrono::microseconds atMost = {});

    const std::string& path() const noexcept { return path_; }
    bool definitionsComplete() const noexcept { return defsDone_; }
    /// Simulation time of the most recent time record.
    Time currentTime() const noexcept { return time_; }
    /// Bytes consumed so far.
    std::uint64_t bytesRead() const noexcept { return offset_; }
    /// Give the disk space of the parts already read back to the system (default: off). For a stream that nobody
    /// else reads: what was read becomes zeros. The file keeps its size; without support by the file system
    /// nothing happens.
    void setReleaseRead(bool on) noexcept { releaseRead_ = on; }
    /// True after memory and disk space ran out: later values are skipped, until a restart of the simulation.
    bool recordingStopped() const noexcept { return stopped_; }
    /// Number of restart records read so far.
    unsigned restartCount() const noexcept { return restarts_; }

private:
    bool line(std::string_view line, WaveStore& store, PollResult& out);
    bool applyValue(std::string_view line, WaveStore& store, PollResult& out);
    bool apply(const std::string& line, WaveStore& store, PollResult& out);
    bool applyRecording(const std::string& line, std::size_t pos, WaveStore& store, PollResult& out);
    void releaseRead();

    std::string path_;
    std::unique_ptr<platform::StreamFile> file_;
    std::uint64_t offset_ = 0;
    std::string partial_;  ///< incomplete last line of the previous poll
    bool haveHeader_ = false;
    bool defsDone_ = false;
    Time time_ = 0;
    bool haveTime_ = false; ///< a time record was read since the definitions or the last restart
    ScopeId scope_ = kRootScope;
    SignalId lastEntry_ = kNoSignal;  ///< entry of the last V record, which a following D record describes
    std::vector<SignalId> byHandle_;  ///< stream handle (1-based) to signal; index 0 unused
    std::uint64_t handleBase_ = 0;    ///< added to the handles of value records since the last R record
    unsigned restarts_ = 0;
    bool releaseRead_ = false;
    std::uint64_t released_ = 0; ///< bytes at the start of the file whose disk space was given back
    bool stopped_ = false;
};

}  // namespace lvd::wave
