// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform_file.hpp"

#include <lvdwave/block_arena.hpp>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <new>

namespace lvd::wave {

namespace {

constexpr std::size_t kFirstSegment = std::size_t{4} << 10;
constexpr std::size_t kLargestHeapSegment = std::size_t{4} << 20;
constexpr std::size_t kSmallestMappedSegment = std::size_t{1} << 20;
constexpr std::size_t kLargestMappedSegment = std::size_t{64} << 20;

std::atomic<std::size_t> heapInUse{0}; // all arenas

std::size_t limitFromEnvironment() {
    if (const char* e = std::getenv("LVDSIM_WAVE_MEMORY"); e != nullptr && *e != '\0') {
        char* end = nullptr;
        const unsigned long long mb = std::strtoull(e, &end, 10);
        if (*end == '\0' && mb < (1ull << 40))
            return static_cast<std::size_t>(mb) << 20;
    }
    return std::size_t{2} << 30;
}

std::atomic<std::size_t>& limit() {
    static std::atomic<std::size_t> value{limitFromEnvironment()};
    return value;
}

std::string& folder() {
    static std::string value;
    return value;
}

} // namespace

std::size_t BlockArena::heapLimit() noexcept {
    return limit();
}
void BlockArena::setHeapLimit(std::size_t bytes) noexcept {
    limit() = bytes;
}
void BlockArena::setSpillFolder(std::string f) {
    folder() = std::move(f);
}

BlockArena::~BlockArena() {
    for (const Segment& s : segments_) {
        if (s.file != nullptr)
            platform::unmapTemporaryFile({s.data, s.file}, s.size);
        else
            ::operator delete(s.data);
    }
    heapInUse -= heapBytes_;
}

void BlockArena::addSegment(std::size_t atLeast) {
    segments_.reserve(segments_.size() + 1);
    const std::size_t next = std::clamp(heapBytes_, kFirstSegment, kLargestHeapSegment);
    const std::size_t heapSize = std::max(atLeast, next);
    if (heapInUse + heapSize > heapLimit()) {
        // As large as what the arena holds already: one with little data does not take a large file
        const std::size_t size =
            std::max(atLeast, std::bit_ceil(std::clamp(heapBytes_ + mappedBytes_, kSmallestMappedSegment,
                                                       kLargestMappedSegment)));
        const platform::Mapping m = platform::mapTemporaryFile(folder(), size);
        if (m.data != nullptr) {
            if (!segments_.empty() && segments_.back().file != nullptr)
                platform::releasePages({segments_.back().data, segments_.back().file}, segments_.back().size);
            segments_.push_back({m.data, size, m.file});
            mappedBytes_ += size;
            used_ = 0;
            return;
        }
    }
    segments_.push_back({static_cast<std::uint8_t*>(::operator new(heapSize)), heapSize, nullptr});
    heapBytes_ += heapSize;
    heapInUse += heapSize;
    used_ = 0;
}

const std::uint8_t* BlockArena::store(const std::vector<std::uint8_t>& block) {
    const std::size_t n = (block.size() + 7) & ~std::size_t{7};
    if (segments_.empty() || segments_.back().size - used_ < n)
        addSegment(n);
    std::uint8_t* p = segments_.back().data + used_;
    std::memcpy(p, block.data(), block.size());
    used_ += n;
    return p;
}

} // namespace lvd::wave
