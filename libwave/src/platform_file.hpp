// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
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

/// A file that another process appends to, kept open for reading: opening it takes milliseconds on Windows,
/// where a virus scanner looks at it each time. It can be deleted meanwhile.
class StreamFile {
public:
    /// nullptr if the file cannot be opened.
    static std::unique_ptr<StreamFile> open(const std::string& path);
    ~StreamFile();
    StreamFile(const StreamFile&) = delete;
    StreamFile& operator=(const StreamFile&) = delete;

    /// The present size; nothing if it cannot be told.
    std::optional<std::uint64_t> size() const noexcept;
    /// Bytes read, 0 at the end or on an error.
    std::size_t read(std::uint64_t offset, char* to, std::size_t count) const noexcept;

private:
    explicit StreamFile(std::intptr_t handle) noexcept : handle_(handle) {}
    std::intptr_t handle_;
};

} // namespace lvd::wave::platform
