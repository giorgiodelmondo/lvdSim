// SPDX-License-Identifier: GPL-3.0-or-later
#include "transcript_filter.hpp"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace lvd::tools;

namespace {

struct Filtered {
    std::string shown, problems, file;
};

// Feeds the text in pieces of n characters; %F in it is the name of a scratch file.
Filtered filtered(std::string text, std::size_t n) {
    const std::filesystem::path path =
        std::filesystem::temp_directory_path() / ("lvdsim_filter_" + newSessionKeys().output);
    std::filesystem::remove(path);
    for (std::size_t at = text.find("%F"); at != std::string::npos; at = text.find("%F"))
        text.replace(at, 2, path.generic_string());
    Filtered r;
    {
        TranscriptFilter f(
            "KEY", [&r](const std::string& t) { r.shown += t; },
            [&r](const std::string& t) { r.problems += t; });
        for (std::size_t i = 0; i < text.size(); i += n)
            f.feed(text.substr(i, n));
        f.finish();
    }
    {
        std::ifstream in(path, std::ios::binary);
        r.file.assign(std::istreambuf_iterator<char>(in), {});
    }
    std::filesystem::remove(path);
    return r;
}

} // namespace

TEST_CASE("transcript filter: requests are acted on and not shown") {
    for (const std::size_t n : {1u, 7u, 1000u}) {
        CAPTURE(n);
        auto r =
            filtered("one\r\n@@lvdKEY transcript file %F\r\ntwo\r\n@@\n@@lvdKEY transcript file \nlast@", n);
        CHECK(r.shown == "one\r\ntwo\r\n@@\nlast@");
        CHECK(r.file == "two\n@@\n");
        CHECK(r.problems.empty());

        // the design has written a part of a line before the request
        r = filtered("part@@lvdKEY transcript file %F\nof a line\n", n);
        CHECK(r.shown == "partof a line\n");
        CHECK(r.file == "of a line\n");
    }
}

TEST_CASE("transcript filter: a request needs the key") {
    const std::string text = "@@lvd transcript file %F\n@@lvdOTHER transcript file %F\nx\n";
    const auto r = filtered(text, 5);
    CHECK(r.shown.find("@@lvd transcript file ") == 0);
    CHECK(r.shown.find("@@lvdOTHER transcript file ") != std::string::npos);
    CHECK(r.file.empty());
    CHECK(filtered("@@lvdKEY transcript file /no/such/dir/x\n", 100).problems.find("cannot write") !=
          std::string::npos);
}

TEST_CASE("session keys are long and new each time") {
    const SessionKeys a = newSessionKeys(), b = newSessionKeys();
    CHECK(a.output.size() == 32);
    CHECK(a.link.size() == 32);
    CHECK(a.output != a.link);
    CHECK(a.output != b.output);
    CHECK(a.link != b.link);
    CHECK(a.environment().first == "LVDSIM_KEY");
}
