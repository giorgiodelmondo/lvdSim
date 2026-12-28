// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lvd::wave {

/// Memory for the sealed blocks of value changes (see Signal). Blocks are written once and released together
/// with the arena. The first blocks live on the heap; when all arenas of the process together hold
/// heapLimit() bytes there, new segments are temporary files mapped into memory: the system writes them to
/// disk and drops them from RAM when it needs to, so a long recording is limited by the disk and not by the
/// RAM. The files grow with the arena, from 1 MB to 64 MB each. They disappear with it, also when the program
/// is killed. If no file can be made (disk full), the heap is used again. Not thread safe; the returned
/// memory may be read from any thread.
class BlockArena {
public:
    BlockArena() = default;
    ~BlockArena();
    BlockArena(const BlockArena&) = delete;
    BlockArena& operator=(const BlockArena&) = delete;

    /// Copies a block and returns its address, which is 8-byte aligned and valid as long as the arena.
    /// Throws std::bad_alloc if there is neither memory nor disk space.
    const std::uint8_t* store(const std::vector<std::uint8_t>& block);

    /// Bytes reserved on the heap and in mapped files.
    std::size_t heapBytes() const noexcept { return heapBytes_; }
    std::size_t mappedBytes() const noexcept { return mappedBytes_; }

    /// Limit for the heap part of all arenas together: 2 GB, or LVDSIM_WAVE_MEMORY in MB.
    static std::size_t heapLimit() noexcept;
    static void setHeapLimit(std::size_t bytes) noexcept;
    /// Folder of the mapped files. Empty (the default): the system's folder for temporary files.
    static void setSpillFolder(std::string folder);

private:
    struct Segment {
        std::uint8_t* data = nullptr;
        std::size_t size = 0;
        void* file = nullptr; ///< platform handle of a mapped segment, else nullptr
    };
    void addSegment(std::size_t atLeast);

    std::vector<Segment> segments_;
    std::size_t used_ = 0; ///< bytes used in the last segment
    std::size_t heapBytes_ = 0;
    std::size_t mappedBytes_ = 0;
};

} // namespace lvd::wave
