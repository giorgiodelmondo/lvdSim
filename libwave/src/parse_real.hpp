// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <charconv>
#include <version>

#ifndef __cpp_lib_to_chars
#include <cerrno>
#include <clocale>
#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>
#ifdef __APPLE__
#include <xlocale.h>
#endif
#endif

namespace lvd::wave {

/// std::from_chars for a decimal real number. The C++ library of Apple has it only for whole numbers; there
/// strtod with the "C" locale takes its place (a program may have set a locale with a decimal comma).
inline std::from_chars_result parseReal(const char* from, const char* to, double& value) {
#ifdef __cpp_lib_to_chars
    return std::from_chars(from, to, value);
#else
    // strtod takes more than from_chars: blanks and a plus sign in front, and hexadecimal numbers
    const std::string_view given(from, static_cast<std::size_t>(to - from));
    const std::string text(given.substr(0, given.find_first_of("xX")));
    const std::size_t first = text.starts_with('-') ? 1 : 0;
    if (first >= text.size() ||
        std::string_view("0123456789.iInN").find(text[first]) == std::string_view::npos)
        return {from, std::errc::invalid_argument};
    char* end = nullptr;
    errno = 0;
#ifdef _WIN32
    static const _locale_t plain = _create_locale(LC_ALL, "C");
    const double v = _strtod_l(text.c_str(), &end, plain);
#else
    static const locale_t plain = newlocale(LC_ALL_MASK, "C", nullptr);
    const double v = strtod_l(text.c_str(), &end, plain);
#endif
    const char* const stop = from + (end - text.c_str());
    if (stop == from)
        return {from, std::errc::invalid_argument};
    // Also set for the smallest numbers, which a double can hold with fewer digits
    if (errno == ERANGE && (v == 0.0 || std::isinf(v)))
        return {stop, std::errc::result_out_of_range};
    value = v;
    return {stop, std::errc{}};
#endif
}

} // namespace lvd::wave
