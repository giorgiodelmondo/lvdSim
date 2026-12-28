// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvdwave/logic.hpp>
#include <lvdwave/store.hpp>

#include <cstddef>
#include <cstdint>
#include <vector>

/// The compact form of a run of value changes. Every change can be read on its own, without unpacking the
/// block.
///
/// Times: a constant step takes no space. Otherwise the distances between changes are kept as small codes,
/// either an index into a table of the distinct distances of the block (clocked signals have few) or the
/// distance itself in units of the greatest common divisor, with the full time once per 16 changes. Logic
/// values: a bit that does not change in the block, or that toggles at every change, is only described; other
/// bits take one bit per change if they are 0 or 1 throughout and four if not.
/// Texts are table indexes with as many bits as needed, reals are kept as they are unless constant.
namespace lvd::wave::block {

/// Encodes into `out` (replaced). `count` is the number of changes, at least 1.
void encodeLogic(std::vector<std::uint8_t>& out, const Time* times, std::size_t count,
                 const std::uint8_t* packed, std::uint32_t width);
void encodeReal(std::vector<std::uint8_t>& out, const Time* times, std::size_t count, const double* values);
void encodeText(std::vector<std::uint8_t>& out, const Time* times, std::size_t count,
                const std::uint32_t* ids);

Time time(const std::uint8_t* block, std::size_t i) noexcept;
/// Number of changes of the block (of `count`) with time <= t.
std::size_t countUntil(const std::uint8_t* block, std::size_t count, Time t) noexcept;

Logic bit(const std::uint8_t* block, std::size_t i, std::uint32_t bitIndex) noexcept;
/// The value as a number if the width is at most 64 and every bit is known (weak levels count). False if not.
bool word(const std::uint8_t* block, std::size_t i, std::uint32_t width, std::uint64_t& value) noexcept;
/// The same if every bit is 0 or 1, false also for weak levels.
bool binaryWord(const std::uint8_t* block, std::size_t i, std::uint32_t width, std::uint64_t& value) noexcept;
/// True if two changes of the block have the same logic value.
bool sameLogic(const std::uint8_t* block, std::size_t a, std::size_t b) noexcept;
double real(const std::uint8_t* block, std::size_t i) noexcept;
std::uint32_t text(const std::uint8_t* block, std::size_t i) noexcept;

} // namespace lvd::wave::block
