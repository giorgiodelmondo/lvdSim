// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/parse_real.hpp"

#include <catch2/catch_test_macros.hpp>

#include <string_view>

using lvd::wave::parseReal;

namespace {

struct Parsed {
    double value = -1.0;
    std::size_t used = 0;
    std::errc error{};
};

Parsed parse(std::string_view s) {
    Parsed p;
    const auto r = parseReal(s.data(), s.data() + s.size(), p.value);
    p.used = static_cast<std::size_t>(r.ptr - s.data());
    p.error = r.ec;
    return p;
}

} // namespace

TEST_CASE("parseReal reads decimal numbers up to the first other character") {
    CHECK(parse("2.5").value == 2.5);
    CHECK(parse("-1e3").value == -1000.0);
    CHECK(parse(".5").value == 0.5);
    CHECK(parse("0.1").value == 0.1);
    CHECK(parse("4.9406564584124654e-324").error == std::errc{});
    const Parsed comma = parse("1,5");
    CHECK(comma.value == 1.0);
    CHECK(comma.used == 1);
    const Parsed hex = parse("0x10");
    CHECK(hex.value == 0.0);
    CHECK(hex.used == 1);
}

TEST_CASE("parseReal refuses what is not a number") {
    for (const char* s : {"", "-", "+1", " 1", "abc", "e5", "x"}) {
        const Parsed p = parse(s);
        CHECK(p.error == std::errc::invalid_argument);
        CHECK(p.used == 0);
        CHECK(p.value == -1.0);
    }
}

TEST_CASE("parseReal reports numbers outside the range of a double") {
    for (const char* s : {"1e400", "-1e400", "1e-400"}) {
        const Parsed p = parse(s);
        CHECK(p.error == std::errc::result_out_of_range);
        CHECK(p.used == std::string_view(s).size());
        CHECK(p.value == -1.0);
    }
}
