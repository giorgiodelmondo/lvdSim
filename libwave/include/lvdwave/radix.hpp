// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvdwave/store.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace lvd::wave {

enum class Radix : std::uint8_t {
    Binary,
    Octal,
    Hex,
    Unsigned,
    Signed,
    Ascii,
    Default, ///< Binary for single bits, hexadecimal for vectors.
    // Values from 64 on are fixed point radices, see fixedRadix().
};

inline constexpr int kMaxFractionBits = 60;

/// Fixed point: the low `fractionBits` bits (1 to kMaxFractionBits, clamped) are the fraction of a signed
/// (two's complement) or unsigned number. Named "sfixed8", "ufixed12".
Radix fixedRadix(bool isSigned, int fractionBits) noexcept;
/// The number of fraction bits, 0 for a radix that is not fixed point.
int fractionBits(Radix r) noexcept;
/// Signed or Unsigned for a fixed point radix, any other radix as it is. Use it before a `switch`.
Radix baseRadix(Radix r) noexcept;
/// The integer (decimal, exact) that a fixed point number stands for: "-1.5" with 4 fraction bits is "-24". A
/// number between two steps goes to the nearest one. Nothing if the text is not a decimal number.
std::optional<std::string> fixedToInteger(std::string_view text, int fractionBits);

const char* radixName(Radix r) noexcept;
/// Parses names like "hex", "binary", "unsigned", "signed", "ascii", "default", "sfixed8" (case-insensitive).
/// Returns false for unknown names.
bool parseRadix(std::string_view name, Radix& out) noexcept;

/// Format a bit string (most significant bit first, characters as in toChar) in a radix.
///
/// Digit groups containing any unknown bit print X (or Z if every bit of the group is Z, or U if every
/// bit is U). Decimal output is X, Z or U when any bit is not 0/1/L/H, otherwise exact for any width.
/// Fixed point prints as many decimals as tell neighbouring values apart (3 for 8 fraction bits), rounded.
/// Weak L and H count as 0 and 1. Linear in the string length (decimal is quadratic in width).
std::string formatBits(std::string_view bitsMsbFirst, Radix radix);

/// Format one change of a signal. Real values print with up to 15 significant digits, String values
/// verbatim. The radix applies to Logic signals only.
std::string formatValue(const Signal& signal, std::size_t change, Radix radix);

}  // namespace lvd::wave
