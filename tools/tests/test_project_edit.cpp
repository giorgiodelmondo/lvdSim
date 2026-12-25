// SPDX-License-Identifier: GPL-3.0-or-later
// Saving an edited project into the text it came from.
#include "project_edit.hpp"

#include <catch2/catch_test_macros.hpp>

using namespace lvd::tools::proj;

namespace {

const char* kText = R"(# My project
# second line

[project]
vhdl  = 2008
name = demo
; how many at a time
jobs=4
future_key = keep me
wave = off

# --- utilities ---
[library util]
# the package first
file = src/pkg.vhd
file = "src/other.vhd"   vhdl=1993 relaxed

# set apart

# goes with c
file = src/c.vhd
owner = me

[library work]
file = tb/tb.vhd

# smoke test
[test smoke]
top = work.tb
# the width
generic = WIDTH=8
generic = NAME=x
expect = PASSED # not a comment

# end of file
)";

Project parsed(const std::string& text = kText) {
    const ParseResult r = parseProject(text);
    REQUIRE(r.ok());
    return r.project;
}

bool has(const std::string& text, const std::string& part) {
    return text.find(part) != std::string::npos;
}

/// kText with one replacement.
std::string changed(const std::string& from, const std::string& to) {
    std::string t = kText;
    const std::size_t at = t.find(from);
    REQUIRE(at != std::string::npos);
    return t.replace(at, from.size(), to);
}

} // namespace

TEST_CASE("a project without changes gives the same text", "[project-edit]") {
    CHECK(updateProjectText(kText, parsed()) == kText);
    std::string crlf;
    for (const char c : std::string(kText))
        crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
    CHECK(updateProjectText(crlf, parsed()) == crlf);
    CHECK(updateProjectText("\xEF\xBB\xBF" + crlf, parsed()) == "\xEF\xBB\xBF" + crlf);
}

TEST_CASE("only the lines that changed are written", "[project-edit]") {
    Project p = parsed();
    p.settings.jobs = 8;
    CHECK(updateProjectText(kText, p) == changed("jobs=4", "jobs = 8"));

    p = parsed();
    p.libraries[0].files[1].relaxed = false;
    CHECK(updateProjectText(kText, p) ==
          changed("file = \"src/other.vhd\"   vhdl=1993 relaxed", "file = src/other.vhd vhdl=93"));

    p = parsed();
    p.tests[0].generics[0] = "WIDTH=16";
    CHECK(updateProjectText(kText, p) == changed("generic = WIDTH=8", "generic = WIDTH=16"));

    p = parsed();
    p.libraries[0].files.push_back({});
    p.libraries[0].files.back().path = "src/new.vhd";
    CHECK(updateProjectText(kText, p) ==
          changed("file = src/c.vhd\n", "file = src/c.vhd\nfile = src/new.vhd\n"));

    p = parsed();
    p.settings.timeoutSec = 5; // a key that was not there
    CHECK(has(updateProjectText(kText, p), "wave = off\ntimeout = 5\n\n# --- utilities ---"));
}

TEST_CASE("comments move and go with their line", "[project-edit]") {
    Project p = parsed();
    std::swap(p.libraries[0].files[0], p.libraries[0].files[1]);
    std::string t = updateProjectText(kText, p);
    CHECK(has(t, "[library util]\nfile = \"src/other.vhd\"   vhdl=1993 relaxed\n# the package first\nfile = "
                 "src/pkg.vhd\n"));

    p = parsed();
    p.libraries[0].files.erase(p.libraries[0].files.begin() + 2);
    t = updateProjectText(kText, p);
    CHECK_FALSE(has(t, "goes with c"));
    CHECK(has(t, "# set apart"));
    CHECK(has(t, "owner = me"));
    CHECK(parseProject(t).project.libraries[0].files.size() == 2);
}

TEST_CASE("a file seen from another folder keeps its comment", "[project-edit]") {
    const std::string was =
        "[project]\nname = d\n\n[library work]\n# first\nfile = src/a.vhd\n# second\nfile = b.vhd sv\n";
    ParseResult r = parseProject(was);
    REQUIRE(r.ok());
    for (SourceFile& f : r.project.libraries[0].files)
        f.path = "../" + f.path;
    CHECK(updateProjectText(was, r.project) == "[project]\nname = d\n\n[library work]\n# first\nfile = "
                                               "../src/a.vhd\n# second\nfile = ../b.vhd sv\n");
}

TEST_CASE("sections are added, removed, renamed and moved", "[project-edit]") {
    Project p = parsed();
    p.libraries[1].name = "bench";
    p.tests[0].top = "bench.tb";
    std::string t = updateProjectText(kText, p);
    CHECK(has(t, "[library bench]\nfile = tb/tb.vhd"));
    CHECK(has(t, "# smoke test\n[test smoke]\ntop = bench.tb\n# the width\n"));

    p = parsed();
    std::swap(p.libraries[0], p.libraries[1]);
    t = updateProjectText(kText, p);
    CHECK(t.find("[library work]") < t.find("# --- utilities ---\n[library util]"));
    CHECK(t.find("[library util]") < t.find("[test smoke]"));

    p = parsed();
    p.libraries.erase(p.libraries.begin());
    p.tests.push_back(p.tests[0]);
    p.tests.back().name = "second";
    t = updateProjectText(kText, p);
    CHECK_FALSE(has(t, "util"));
    CHECK(has(t, "[test smoke]"));
    CHECK(has(t, "[test second]"));
    CHECK(has(t, "# end of file"));

    p = parsed(); // one goes and an unrelated one comes: not a new name for the old one
    p.libraries.erase(p.libraries.begin());
    p.libraries.push_back({});
    p.libraries.back().name = "more";
    t = updateProjectText(kText, p);
    CHECK(has(t, "[library more]"));
    CHECK_FALSE(has(t, "utilities"));
    CHECK(writeProject(parsed(t)) == writeProject(p));
}

TEST_CASE("a text that cannot be read is written anew", "[project-edit]") {
    const Project p = parsed();
    CHECK(updateProjectText("", p) == writeProject(p));
    CHECK(updateProjectText("[nonsense\nx", p) == writeProject(p));
}
