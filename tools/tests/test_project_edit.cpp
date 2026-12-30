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

TEST_CASE("removing a section keeps the comments of its neighbours", "[project-edit]") {
    const auto edited = [](const std::string& text, auto change) {
        Project p = parsed(text);
        change(p);
        return updateProjectText(text, p);
    };
    CHECK(edited("[project]\nname = d\n\n[library work]\nfile = a.vhd\n# file = old.vhd  (switched off)\n\n"
                 "# the smoke test\n[test smoke]\ntop = tb\n\n[test two]\ntop = tb2\n",
                 [](Project& p) { p.tests.erase(p.tests.begin()); }) ==
          "[project]\nname = d\n\n[library work]\nfile = a.vhd\n# file = old.vhd  (switched off)\n\n"
          "[test two]\ntop = tb2\n");
    CHECK(edited("# Copyright header\n# of the project file\n\n[library work]\nfile = a.vhd\n\n[library "
                 "b]\nfile=b.vhd\n",
                 [](Project& p) { p.libraries.erase(p.libraries.begin()); }) ==
          "# Copyright header\n# of the project file\n\n[library b]\nfile=b.vhd\n");
    // a note between two sections, and the last section
    const std::string note =
        "[library a]\nfile = a.vhd\n# of a\n\n# --- tests from here ---\n\n# t\n[test t]\ntop = x\n";
    CHECK(edited(note, [](Project& p) { p.libraries.clear(); }) ==
          "# --- tests from here ---\n\n# t\n[test t]\ntop = x\n");
    CHECK(edited(note, [](Project& p) { p.tests.clear(); }) ==
          "[library a]\nfile = a.vhd\n# of a\n\n# --- tests from here ---\n");
    CHECK(edited(note, [](Project& p) {
              p.tests.clear();
              p.libraries.clear();
          }) == "# --- tests from here ---\n");
    // moved: blank lines stay between the sections
    CHECK(edited("[test a]\ntop = x\n\n[test b]\ntop = y\n", [](Project& p) {
              std::swap(p.tests[0], p.tests[1]);
          }) == "[test b]\ntop = y\n\n[test a]\ntop = x\n");
    // the last file goes; what is set apart stays
    CHECK(edited("[library work]\n# a list\n\n# about a\nfile = a.vhd\n",
                 [](Project& p) { p.libraries[0].files.clear(); }) == "[library work]\n# a list\n");
}

TEST_CASE("repeated keys and sections keep their comments", "[project-edit]") {
    const std::string seeds =
        "[project]\nname = d\n[test t]\ntop = x\n# first seed\nseed = 1\n# second seed\nseed = 2\n";
    Project p = parsed(seeds);
    CHECK(updateProjectText(seeds, p) == seeds);
    p.settings.name = "e"; // another change does not touch them
    CHECK(updateProjectText(seeds, p) == "[project]\nname = e\n" + seeds.substr(19));
    p = parsed(seeds);
    p.tests[0].seeds.push_back(3);
    CHECK(updateProjectText(seeds, p) ==
          "[project]\nname = d\n[test t]\ntop = x\n# first seed\n# second seed\nseeds = 1 2 3\n");

    const std::string twice = "[test t]\n# m\ntop = x\n# one\ntimeout = 5\n# two\ntimeout = 7\n";
    p = parsed(twice);
    CHECK(updateProjectText(twice, p) == twice);
    p.tests[0].timeoutSec = 5;
    CHECK(updateProjectText(twice, p) == "[test t]\n# m\ntop = x\n# one\n# two\ntimeout = 5\n");

    const std::string sections =
        "# top\n\n[project]\nname = d\n# c1\n[project]\n# c2\njobs = 2\n\n# apart\n\n[test t]\ntop = x\n";
    p = parsed(sections);
    CHECK(updateProjectText(sections, p) == sections);
    p.tests[0].top = "y";
    CHECK(updateProjectText(sections, p) == sections.substr(0, sections.size() - 2) + "y\n");
    p.settings.jobs = 3;
    const std::string t = updateProjectText(sections, p);
    for (const char* c : {"# top\n", "# c1\n", "# c2\njobs = 3\n", "\n# apart\n\n[test t]\ntop = y\n"})
        CHECK(has(t, c));
    CHECK(writeProject(parsed(t)) == writeProject(p));
}

TEST_CASE("a file without a project section gets one only when it is needed", "[project-edit]") {
    const std::string was = "# header\n\n[library work]\n# keep\nfile = a.vhd\n\n[test t]\ntop = x\n";
    Project p = parsed(was);
    p.tests[0].top = "y";
    CHECK(updateProjectText(was, p) == was.substr(0, was.size() - 2) + "y\n");
    p = parsed(was);
    p.settings.jobs = 3;
    CHECK(updateProjectText(was, p) == "# header\n\n[project]\njobs = 3\n\n" + was.substr(10));
}

TEST_CASE("a text that cannot be read is written anew", "[project-edit]") {
    const Project p = parsed();
    bool rewritten = true;
    CHECK(updateProjectText("", p, &rewritten) == writeProject(p));
    CHECK_FALSE(rewritten); // nothing was lost
    CHECK(updateProjectText("[nonsense\nx", p, &rewritten) == writeProject(p));
    CHECK(rewritten);
    updateProjectText(kText, p, &rewritten);
    CHECK_FALSE(rewritten);
}

TEST_CASE("sections and values that say little are still followed", "[project-edit]") {
    // a renamed library without files keeps its place and comment
    std::string was = "[project]\nname = d\n\n# later\n[library old]\n\n[library work]\nfile = a.vhd\n";
    Project p = parsed(was);
    p.libraries[0].name = "fresh";
    CHECK(updateProjectText(was, p) ==
          "[project]\nname = d\n\n# later\n[library fresh]\n\n[library work]\nfile = a.vhd\n");

    // a value that is the default anyway, and one that changes back to the default
    was = "[project]\n# where\nlibrary_root = lvdsim_libs\njobs = 4\n";
    p = parsed(was);
    p.settings.libraryRoot = "elsewhere";
    p.settings.jobs = 0;
    CHECK(updateProjectText(was, p) == "[project]\n# where\nlibrary_root = elsewhere\n");
}

TEST_CASE("changes in a file with CR LF keep its line ends", "[project-edit]") {
    const std::string was = "[project]\r\nname = d\r\n# n\r\njobs = 4\r\n";
    Project p = parsed(was);
    p.settings.jobs = 2;
    CHECK(updateProjectText(was, p) == "[project]\r\nname = d\r\n# n\r\njobs = 2\r\n");
}
