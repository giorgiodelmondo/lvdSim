// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace lvd::wave::platform {

struct Mapping {
    std::uint8_t* data = nullptr; ///< nullptr: failed
    void* file = nullptr;
};

/// Maps a new temporary file of this size, whose disk space is reserved. The file goes away when it is
/// unmapped or the process ends.
Mapping mapTemporaryFile(const std::string& folder, std::size_t size);
void unmapTemporaryFile(const Mapping& m, std::size_t size) noexcept;
/// The pages need not stay in RAM; the contents are kept.
void releasePages(const Mapping& m, std::size_t size) noexcept;

/// Gives the disk space of a range of a file back; the range reads as zeros and the size stays. The file may
/// be open for writing in another process. False if the file system cannot do it.
bool punchHole(const std::string& path, std::uint64_t from, std::uint64_t to) noexcept;

} // namespace lvd::wave::platform
