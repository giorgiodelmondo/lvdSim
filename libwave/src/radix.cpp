// SPDX-License-Identifier: GPL-3.0-or-later
#include <lvdwave/radix.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <vector>

namespace lvd::wave {

namespace {
constexpr int kSignedFixed = 64, kUnsignedFixed = 128;
} // namespace

Radix fixedRadix(bool isSigned, int bits) noexcept {
    return static_cast<Radix>((isSigned ? kSignedFixed : kUnsignedFixed) +
                              std::clamp(bits, 1, kMaxFractionBits));
}

int fractionBits(Radix r) noexcept {
    const int v = static_cast<int>(r);
    return v > kUnsignedFixed ? v - kUnsignedFixed : v > kSignedFixed ? v - kSignedFixed : 0;
}

Radix baseRadix(Radix r) noexcept {
    const int v = static_cast<int>(r);
    return v > kUnsignedFixed ? Radix::Unsigned : v > kSignedFixed ? Radix::Signed : r;
}

std::optional<std::string> fixedToInteger(std::string_view text, int bits) {
    std::string sign;
    if (!text.empty() && (text.front() == '-' || text.front() == '+')) {
        sign = text.front() == '-' ? "-" : "";
        text.remove_prefix(1);
    }
    // All digits as one integer, and how many of them are decimals.
    std::string digits;
    std::size_t decimals = 0;
    bool point = false;
    for (const char c : text) {
        if (c == '.' && !point)
            point = true;
        else if (c >= '0' && c <= '9') {
            digits += c;
            decimals += point ? 1 : 0;
        } else
            return std::nullopt;
    }
    if (digits.empty() || digits.size() > 400)
        return std::nullopt;
    const auto add = [&digits](std::size_t place, int value) { // value (0 to 9) times 10^place
        for (std::size_t i = place; value != 0; ++i) {
            if (i >= digits.size())
                digits.insert(digits.begin(), '0');
            char& d = digits[digits.size() - 1 - i];
            const int sum = d - '0' + value;
            d = static_cast<char>('0' + sum % 10);
            value = sum / 10;
        }
    };
    for (int k = 0; k < bits; ++k) { // times two
        int carry = 0;
        for (std::size_t i = digits.size(); i-- > 0;) {
            const int v = (digits[i] - '0') * 2 + carry;
            digits[i] = static_cast<char>('0' + v % 10);
            carry = v / 10;
        }
        if (carry != 0)
            digits.insert(digits.begin(), static_cast<char>('0' + carry));
    }
    if (decimals > 0) {
        add(decimals - 1, 5); // round to the nearest
        digits.resize(digits.size() > decimals ? digits.size() - decimals : 0);
    }
    const std::size_t first = digits.find_first_not_of('0');
    if (first == std::string::npos)
        return "0";
    return sign + digits.substr(first);
}

const char* radixName(Radix r) noexcept {
    if (const int bits = fractionBits(r); bits > 0) {
        static const auto kNames = [] {
            std::array<std::array<std::string, kMaxFractionBits + 1>, 2> names;
            for (std::size_t b = 0; b <= static_cast<std::size_t>(kMaxFractionBits); ++b) {
                names[0][b] = "ufixed" + std::to_string(b);
                names[1][b] = "sfixed" + std::to_string(b);
            }
            return names;
        }();
        return kNames[baseRadix(r) == Radix::Signed ? 1 : 0]
                     [static_cast<std::size_t>(std::min(bits, kMaxFractionBits))]
                         .c_str();
    }
    switch (r) {
        case Radix::Binary: return "binary";
        case Radix::Octal: return "octal";
        case Radix::Hex: return "hex";
        case Radix::Unsigned: return "unsigned";
        case Radix::Signed: return "signed";
        case Radix::Ascii: return "ascii";
        case Radix::Default: return "default";
    }
    return "default";
}

bool parseRadix(std::string_view name, Radix& out) noexcept {
    std::string n(name);
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return std::tolower(c); });
    struct Entry { const char* name; Radix r; };
    static constexpr Entry kEntries[] = {
        {"binary", Radix::Binary}, {"bin", Radix::Binary},     {"octal", Radix::Octal},
        {"oct", Radix::Octal},     {"hex", Radix::Hex},        {"hexadecimal", Radix::Hex},
        {"unsigned", Radix::Unsigned}, {"decimal", Radix::Unsigned}, {"signed", Radix::Signed},
        {"ascii", Radix::Ascii},   {"default", Radix::Default},
    };
    for (const Entry& e : kEntries) {
        if (n == e.name) {
            out = e.r;
            return true;
        }
    }
    if (n.size() > 6 && (n.rfind("sfixed", 0) == 0 || n.rfind("ufixed", 0) == 0)) {
        int bits = 0;
        const auto [end, ec] = std::from_chars(n.data() + 6, n.data() + n.size(), bits);
        if (ec == std::errc{} && end == n.data() + n.size() && bits >= 1 && bits <= kMaxFractionBits) {
            out = fixedRadix(n[0] == 's', bits);
            return true;
        }
    }
    return false;
}

namespace {

bool isOne(char c) { return c == '1' || c == 'H'; }
bool isZero(char c) { return c == '0' || c == 'L'; }
bool isDefinite(char c) { return isOne(c) || isZero(c); }

// Digit for a group of bits (MSB first) of up to 4 bits.
char groupDigit(std::string_view g) {
    bool allZ = true, allU = true, definite = true;
    for (char c : g) {
        allZ = allZ && c == 'Z';
        allU = allU && c == 'U';
        definite = definite && isDefinite(c);
    }
    if (!definite) return allZ ? 'Z' : (allU ? 'U' : 'X');
    unsigned v = 0;
    for (char c : g) v = (v << 1) | (isOne(c) ? 1u : 0u);
    return "0123456789ABCDEF"[v];
}

std::string groupedDigits(std::string_view bits, std::size_t groupSize) {
    std::string out;
    const std::size_t first = bits.size() % groupSize;  // size of the leading partial group
    std::size_t pos = 0;
    if (first != 0) {
        out += groupDigit(bits.substr(0, first));
        pos = first;
    }
    for (; pos < bits.size(); pos += groupSize) out += groupDigit(bits.substr(pos, groupSize));
    return out;
}

// Decimal string of an unsigned value given as bits MSB first (all definite). Schoolbook double-dabble.
std::string unsignedDecimal(std::string_view bits) {
    std::vector<std::uint8_t> digits{0};  // little-endian decimal digits
    for (char c : bits) {
        int carry = isOne(c) ? 1 : 0;
        for (auto& d : digits) {
            const int v = d * 2 + carry;
            d = static_cast<std::uint8_t>(v % 10);
            carry = v / 10;
        }
        if (carry != 0) digits.push_back(static_cast<std::uint8_t>(carry));
    }
    std::string out;
    out.reserve(digits.size());
    for (auto it = digits.rbegin(); it != digits.rend(); ++it) out += static_cast<char>('0' + *it);
    return out;
}

// Two's complement negation of a definite bit string, returned as an unsigned magnitude bit string.
std::string magnitudeOfNegative(std::string_view bits) {
    std::string inv(bits.size(), '0');
    for (std::size_t i = 0; i < bits.size(); ++i) inv[i] = isOne(bits[i]) ? '0' : '1';
    for (std::size_t i = inv.size(); i-- > 0;) {  // add one
        if (inv[i] == '0') {
            inv[i] = '1';
            break;
        }
        inv[i] = '0';
    }
    return inv;
}

// A definite magnitude (MSB first) whose low `frac` bits are the fraction.
std::string fixedDecimal(std::string_view mag, int frac) {
    const auto f = static_cast<std::size_t>(frac);
    std::string whole = mag.size() > f ? unsignedDecimal(mag.substr(0, mag.size() - f)) : "0";
    std::uint64_t rest = 0;
    for (const char c : mag.substr(mag.size() > f ? mag.size() - f : 0))
        rest = (rest << 1) | (isOne(c) ? 1u : 0u);
    const std::uint64_t mask = (std::uint64_t{1} << frac) - 1;
    const int places = static_cast<int>(std::ceil(frac * 0.30103)); // 10^-places < 2^-frac
    std::string decimals;
    for (int i = 0; i < places; ++i) { // rest * 10 fits: frac <= 60
        rest *= 10;
        decimals += static_cast<char>('0' + (rest >> frac));
        rest &= mask;
    }
    if (rest >= (std::uint64_t{1} << (frac - 1))) { // round up, into the whole part if need be
        std::size_t i = decimals.size();
        while (i > 0 && decimals[i - 1] == '9')
            decimals[--i] = '0';
        if (i > 0) {
            ++decimals[i - 1];
        } else {
            i = whole.size();
            while (i > 0 && whole[i - 1] == '9')
                whole[--i] = '0';
            if (i > 0)
                ++whole[i - 1];
            else
                whole.insert(whole.begin(), '1');
        }
    }
    return whole + "." + decimals;
}

std::string dominantUnknown(std::string_view bits) {
    bool allZ = true, allU = true;
    for (char c : bits) {
        allZ = allZ && c == 'Z';
        allU = allU && c == 'U';
    }
    return std::string(1, allZ ? 'Z' : (allU ? 'U' : 'X'));
}

}  // namespace

std::string formatBits(std::string_view bits, Radix radix) {
    if (bits.empty()) return {};
    if (radix == Radix::Default) radix = bits.size() == 1 ? Radix::Binary : Radix::Hex;

    if (const int frac = fractionBits(radix); frac > 0) {
        if (!std::all_of(bits.begin(), bits.end(), isDefinite))
            return dominantUnknown(bits);
        if (baseRadix(radix) == Radix::Signed && isOne(bits.front()))
            return "-" + fixedDecimal(magnitudeOfNegative(bits), frac);
        return fixedDecimal(bits, frac);
    }

    switch (radix) {
        case Radix::Binary:
            return std::string(bits);
        case Radix::Octal:
            return groupedDigits(bits, 3);
        case Radix::Hex:
            return groupedDigits(bits, 4);
        case Radix::Unsigned:
        case Radix::Signed: {
            if (!std::all_of(bits.begin(), bits.end(), isDefinite)) return dominantUnknown(bits);
            if (radix == Radix::Signed && isOne(bits.front()))
                return "-" + unsignedDecimal(magnitudeOfNegative(bits));
            return unsignedDecimal(bits);
        }
        case Radix::Ascii: {
            std::string out;
            const std::size_t first = bits.size() % 8;
            auto emit = [&](std::string_view g) {
                if (!std::all_of(g.begin(), g.end(), isDefinite)) {
                    out += '?';
                    return;
                }
                unsigned v = 0;
                for (char c : g) v = (v << 1) | (isOne(c) ? 1u : 0u);
                out += (v >= 32 && v < 127) ? static_cast<char>(v) : '.';
            };
            std::size_t pos = 0;
            if (first != 0) {
                emit(bits.substr(0, first));
                pos = first;
            }
            for (; pos < bits.size(); pos += 8) emit(bits.substr(pos, 8));
            return out;
        }
        case Radix::Default:
            break;
    }
    return std::string(bits);
}

std::string formatValue(const Signal& signal, std::size_t change, Radix radix) {
    switch (signal.kind()) {
        case SignalKind::Logic:
            return formatBits(signal.bits(change), radix);
        case SignalKind::Real: {
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.15g", signal.real(change));
            return buf;
        }
        case SignalKind::String:
            return std::string(signal.text(change));
    }
    return {};
}

}  // namespace lvd::wave
