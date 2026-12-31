// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef __linux__
#ifndef _GNU_SOURCE
#define _GNU_SOURCE // fallocate
#endif
#endif
#include "platform_file.hpp"

#include <atomic>
#include <filesystem>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winioctl.h>
#else
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace lvd::wave::platform {

namespace fs = std::filesystem;

namespace {

fs::path spillFolder(const std::string& folder) {
    if (!folder.empty())
        return fs::path(folder);
#ifndef _WIN32
    // /tmp is often a RAM disk, which would defeat the purpose
    std::error_code e;
    if (std::getenv("TMPDIR") == nullptr && fs::is_directory("/var/tmp", e))
        return "/var/tmp";
#endif
    std::error_code ec;
    return fs::temp_directory_path(ec);
}

} // namespace

#ifdef _WIN32

Mapping mapTemporaryFile(const std::string& folder, std::size_t size) {
    static std::atomic<unsigned> counter{0};
    const fs::path path = spillFolder(folder) / ("lvdsim_wave_" + std::to_string(GetCurrentProcessId()) +
                                                 "_" + std::to_string(counter++) + ".tmp");
    const HANDLE f =
        CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                    CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return {};
    const auto size64 = static_cast<std::uint64_t>(size);
    // Extends the file, and fails if the disk is full
    const HANDLE m = CreateFileMappingW(f, nullptr, PAGE_READWRITE, static_cast<DWORD>(size64 >> 32),
                                        static_cast<DWORD>(size64 & 0xFFFFFFFFu), nullptr);
    void* p = m == nullptr ? nullptr : MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, size);
    if (m != nullptr)
        CloseHandle(m); // the view keeps it
    if (p == nullptr) {
        CloseHandle(f);
        return {};
    }
    return {static_cast<std::uint8_t*>(p), f};
}

void unmapTemporaryFile(const Mapping& m, std::size_t) noexcept {
    UnmapViewOfFile(m.data);
    CloseHandle(m.file);
}

void releasePages(const Mapping& m, std::size_t size) noexcept {
    // Unlocking pages that are not locked takes them out of the working set
    VirtualUnlock(m.data, size);
}

bool punchHole(const std::string& path, std::uint64_t from, std::uint64_t to) noexcept {
    try {
        const HANDLE f = CreateFileW(fs::path(path).c_str(), GENERIC_READ | GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                     OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE)
            return false;
        DWORD got = 0;
        FILE_ZERO_DATA_INFORMATION z{};
        z.FileOffset.QuadPart = static_cast<LONGLONG>(from);
        z.BeyondFinalZero.QuadPart = static_cast<LONGLONG>(to);
        const bool ok = DeviceIoControl(f, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &got, nullptr) != 0 &&
                        DeviceIoControl(f, FSCTL_SET_ZERO_DATA, &z, sizeof z, nullptr, 0, &got, nullptr) != 0;
        CloseHandle(f);
        return ok;
    } catch (...) {
        return false;
    }
}

std::unique_ptr<StreamFile> StreamFile::open(const std::string& path) {
    const HANDLE f = CreateFileW(fs::path(path).c_str(), GENERIC_READ,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return nullptr;
    return std::unique_ptr<StreamFile>(new StreamFile(reinterpret_cast<std::intptr_t>(f)));
}

StreamFile::~StreamFile() {
    CloseHandle(reinterpret_cast<HANDLE>(handle_));
}

std::optional<std::uint64_t> StreamFile::size() const noexcept {
    LARGE_INTEGER n;
    if (GetFileSizeEx(reinterpret_cast<HANDLE>(handle_), &n) == 0)
        return std::nullopt;
    return static_cast<std::uint64_t>(n.QuadPart);
}

std::size_t StreamFile::read(std::uint64_t offset, char* to, std::size_t count) const noexcept {
    OVERLAPPED at{};
    at.Offset = static_cast<DWORD>(offset & 0xFFFFFFFFu);
    at.OffsetHigh = static_cast<DWORD>(offset >> 32);
    DWORD got = 0;
    const auto want = static_cast<DWORD>(count < 0x40000000u ? count : 0x40000000u);
    return ReadFile(reinterpret_cast<HANDLE>(handle_), to, want, &got, &at) != 0 ? got : 0;
}

#else

namespace {

bool reserveSpace(int fd, std::size_t size) {
#ifdef __APPLE__
    fstore_t store{};
    store.fst_flags = F_ALLOCATEALL;
    store.fst_posmode = F_PEOFPOSMODE;
    store.fst_length = static_cast<off_t>(size);
    return fcntl(fd, F_PREALLOCATE, &store) == 0 && ftruncate(fd, static_cast<off_t>(size)) == 0;
#else
    return posix_fallocate(fd, 0, static_cast<off_t>(size)) == 0;
#endif
}

} // namespace

Mapping mapTemporaryFile(const std::string& folder, std::size_t size) {
    std::string name = (spillFolder(folder) / "lvdsim_wave_XXXXXX").string();
    const int fd = mkstemp(name.data());
    if (fd < 0)
        return {};
    unlink(name.c_str()); // the mapping keeps it
    void* p = MAP_FAILED;
    // Reserves the space: a write to a mapped page without disk space would end the program
    if (reserveSpace(fd, size))
        p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED)
        return {};
    return {static_cast<std::uint8_t*>(p), p};
}

void unmapTemporaryFile(const Mapping& m, std::size_t size) noexcept {
    munmap(m.data, size);
}

void releasePages(const Mapping& m, std::size_t size) noexcept {
    madvise(m.data, size, MADV_DONTNEED); // a shared mapping of a file keeps its contents
}

bool punchHole(const std::string& path, std::uint64_t from, std::uint64_t to) noexcept {
#if defined(__linux__) || defined(__APPLE__)
    const int fd = open(path.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0)
        return false;
#ifdef __linux__
    const bool ok = fallocate(fd, FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, static_cast<off_t>(from),
                              static_cast<off_t>(to - from)) == 0;
#else
    fpunchhole_t hole{}; // whole blocks of the file system only, else it fails
    hole.fp_offset = static_cast<off_t>(from);
    hole.fp_length = static_cast<off_t>(to - from);
    const bool ok = fcntl(fd, F_PUNCHHOLE, &hole) == 0;
#endif
    close(fd);
    return ok;
#else
    (void)path;
    (void)from;
    (void)to;
    return false;
#endif
}

std::unique_ptr<StreamFile> StreamFile::open(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    return fd < 0 ? nullptr : std::unique_ptr<StreamFile>(new StreamFile(fd));
}

StreamFile::~StreamFile() {
    ::close(static_cast<int>(handle_));
}

std::optional<std::uint64_t> StreamFile::size() const noexcept {
    struct stat st {};
    if (fstat(static_cast<int>(handle_), &st) != 0)
        return std::nullopt;
    return static_cast<std::uint64_t>(st.st_size);
}

std::size_t StreamFile::read(std::uint64_t offset, char* to, std::size_t count) const noexcept {
    ssize_t got = 0;
    do
        got = pread(static_cast<int>(handle_), to, count, static_cast<off_t>(offset));
    while (got < 0 && errno == EINTR);
    return got > 0 ? static_cast<std::size_t>(got) : 0;
}

#endif

} // namespace lvd::wave::platform
