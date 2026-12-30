// SPDX-License-Identifier: GPL-3.0-or-later
// Generics and parameters read from the source, and the words for vsim -g.
#include "hdl_generics.hpp"

#include <catch2/catch_test_macros.hpp>
#include <translate.hpp>

using namespace lvd::tools;
using namespace lvd::tools::scan;

namespace {

const char* kVhdl = R"(-- entity tb is generic (WRONG : integer);
library ieee; use ieee.std_logic_1164.all;
entity other is generic (X : integer := 1); end entity;
entity TB is
  generic (
    WIDTH, Depth : integer range 0 to 31 := 8;  -- a comment; with := and )
    NAME  : string  := "a;b "") -- c";
    constant T : in time := 10 ns;
    C     : character := ';';
    S     : std_logic_vector(WIDTH - 1 downto 0) := (others => '0');
    MODE  : work.pkg.mode_t;
    /* block : comment */
    type elem_t;
    R     : real := -1.5e3
  );
  port (clk : in bit);
end entity TB;
architecture a of tb is begin end;
)";

const char* kVerilog = R"(// module m #(parameter WRONG = 1)
module other #(parameter X = 1) (input a); endmodule
module m import p::*; #(parameter WIDTH = 8, DEPTH = WIDTH * 2,
    parameter [7:0] KEY = 8'hA5, parameter NAME = "a, b", parameter real R = 1.5,
    localparam L = 3, parameter int unsigned N = 4) (input a);
  parameter NOT_IN_HEADER = 1;
endmodule
module old(a); input a;
  parameter A = 1, B = -2; // B
  parameter signed [3:0] S = 4'sd3;
  localparam P = A;
endmodule
)";

GenericDecl decl(ValueKind k, const char* type = "") {
    GenericDecl g;
    g.kind = k;
    g.type = type;
    return g;
}

std::string word(ValueKind k, const char* typed, const char* type = "") {
    const GenericWord w = genericWord(decl(k, type), typed);
    return w.ok() ? w.value : "error";
}

/// The value nvc gets for a typed text: the word goes through the vsim planner.
std::string atNvc(ValueKind k, const char* typed) {
    Context ctx;
    ctx.dirExists = [](const std::string&) { return true; };
    ctx.readFile = [](const std::string&) { return std::nullopt; };
    const Plan p = planVsim({"-c", "-g/tb/N=" + word(k, typed), "work.tb"}, ctx);
    for (const std::string& a : p.calls.at(0).args)
        if (a.rfind("-gN=", 0) == 0)
            return a.substr(4);
    return "missing";
}

} // namespace

TEST_CASE("generics of a VHDL entity with types and defaults", "[generics]") {
    const auto g = vhdlGenerics(kVhdl, "tb");
    REQUIRE(g.size() == 8);
    CHECK(g[0].name == "WIDTH");
    CHECK(g[0].type == "integer range 0 to 31");
    CHECK(g[0].defaultValue == "8");
    CHECK(g[0].kind == ValueKind::Integer);
    CHECK(g[0].line == 6);
    CHECK(g[1].name == "Depth");
    CHECK(g[1].defaultValue == "8");
    CHECK(g[2].defaultValue == R"("a;b "") -- c")");
    CHECK(g[2].kind == ValueKind::String);
    CHECK(g[3].name == "T");
    CHECK(g[3].type == "time");
    CHECK(g[3].defaultValue == "10 ns");
    CHECK(g[4].defaultValue == "';'");
    CHECK(g[5].type == "std_logic_vector(WIDTH - 1 downto 0)");
    CHECK(g[5].kind == ValueKind::Vector);
    CHECK(g[6].defaultValue.empty());
    CHECK(g[6].kind == ValueKind::Other);
    CHECK(g[7].defaultValue == "-1.5e3");

    CHECK(vhdlGenerics(kVhdl, "nothere").empty());
    CHECK(vhdlGenerics("entity e is port (a : in bit); end;", "e").empty());
    CHECK(vhdlGenerics("entity e is generic (A : integer", "e").size() == 1); // unfinished text
    CHECK(vhdlGenerics("", "e").empty());
}

TEST_CASE("parameters of a Verilog module", "[generics]") {
    const auto m = verilogParameters(kVerilog, "M");
    REQUIRE(m.size() == 6);
    CHECK(m[0].name == "WIDTH");
    CHECK(m[0].kind == ValueKind::Integer);
    CHECK(m[1].name == "DEPTH");
    CHECK(m[1].defaultValue == "WIDTH * 2");
    CHECK(m[2].type == "[7:0]");
    CHECK(m[2].defaultValue == "8'hA5");
    CHECK(m[3].defaultValue == "\"a, b\"");
    CHECK(m[3].kind == ValueKind::String);
    CHECK(m[4].type == "real");
    CHECK(m[5].name == "N");
    CHECK(m[5].type == "int unsigned");

    const auto old = verilogParameters(kVerilog, "old");
    REQUIRE(old.size() == 3);
    CHECK(old[1].name == "B");
    CHECK(old[1].defaultValue == "-2");
    CHECK(old[2].type == "signed [3:0]");
    CHECK(verilogParameters("module x; endmodule", "x").empty());
    CHECK(verilogParameters("module x", "x").empty());
}

TEST_CASE("typed values are checked and quoted for vsim -g", "[generics]") {
    using K = ValueKind;
    CHECK(word(K::Integer, " -12 ") == "-12");
    CHECK(word(K::Integer, "+7") == "7");
    CHECK(word(K::Integer, "16#FF#") == "16#FF#");
    CHECK(word(K::Integer, "2 ** 4") == "error");
    CHECK(word(K::Integer, "") == "error");
    CHECK(word(K::Integer, "-1", "natural") == "error");
    CHECK(word(K::Integer, "0", "natural") == "0");
    CHECK(word(K::Integer, "0", "positive") == "error");
    CHECK(word(K::Real, "2") == "2");
    CHECK(word(K::Real, "-2.5e-3") == "-2.5e-3");
    CHECK(word(K::Real, "1_000.5") == "1000.5");
    CHECK(word(K::Real, "x") == "error");
    CHECK(word(K::Time, "10 ns") == "10 ns");
    CHECK(word(K::Time, "-1.5us") == "-1.5us");
    CHECK(word(K::Time, "10") == "error");
    CHECK(word(K::Boolean, "TRUE") == "true");
    CHECK(word(K::Boolean, "1") == "error");
    CHECK(word(K::Character, "1") == "'1'");
    CHECK(word(K::Character, "'z'") == "'z'");
    CHECK(word(K::Character, "ab") == "error");
    CHECK(word(K::Vector, "0101") == "0101");
    CHECK(word(K::Vector, "x\"3C\"") == "x\"3C\"");
    CHECK(word(K::Vector, "(others => '0')") == "error");
    CHECK(word(K::Other, "fast") == "fast");
    CHECK(word(K::Other, "(1, 2)") == "error");
    CHECK(word(K::String, "") == "error");
    CHECK(word(K::String, "\"\"") == "error");
}

TEST_CASE("nvc gets the string the user means", "[generics]") {
    using K = ValueKind;
    CHECK(atNvc(K::String, "plain") == "plain");
    CHECK(atNvc(K::String, " he said \"hi\" ") == " he said \"hi\" ");
    CHECK(atNvc(K::String, R"("he said ""hi""")") == "he said \"hi\"");
    CHECK(atNvc(K::String, "\"a\" and \"b\"") == "\"a\" and \"b\"");
    CHECK(atNvc(K::String, "16#FF#") == "16#FF#"); // not turned into a number
    CHECK(atNvc(K::String, "C:\\dir\\") == "C:\\dir\\");
    CHECK(atNvc(K::Integer, "16#FF#") == "255");
    CHECK(atNvc(K::Vector, "\"0101\"") == "0101");
    CHECK(atNvc(K::Vector, "x\"3C\"") == "x\"3C\"");
    CHECK(atNvc(K::Time, "-3 ns") == "-3 ns");
    for (const char* s : {"plain", " a b ", "say \"x\"", "\"quoted\"", "\"\"\"\""}) {
        // What is shown for a word is what gives the word again.
        const std::string w = word(K::String, s);
        CHECK(genericWord(decl(K::String), genericText(K::String, w)).value == w);
    }
}

TEST_CASE("generics of units with extended and escaped names", "[generics]") {
    const char* vhdl = "entity \\Odd Name\\ is generic (\\My Gen\\ : integer := 1; B : bit := '0'); end;\n";
    for (const char* name : {"\\Odd Name\\", "Odd Name"}) { // the unit scanner gives it without backslashes
        const auto g = vhdlGenerics(vhdl, name);
        REQUIRE(g.size() == 2);
        CHECK(g[0].name == "\\My Gen\\");
        CHECK(g[0].kind == ValueKind::Integer);
    }
    CHECK(vhdlGenerics(vhdl, "odd name").empty()); // capitals count
    const auto m = verilogParameters("module \\odd+Name #(parameter P = 2) (input a); endmodule", "odd+Name");
    REQUIRE(m.size() == 1);
    CHECK(m[0].name == "P");
}

TEST_CASE("generic lists with missing pieces and quotes", "[generics]") {
    const auto g = vhdlGenerics("entity e is generic (constant\tA, : integer; package p is new q;\n"
                                "FLAG : boolean := f(1; 2); S : string := \"open);\nend;",
                                "e");
    REQUIRE(g.size() == 3);
    CHECK(g[0].name == "A");
    CHECK(g[1].name == "FLAG");
    CHECK(g[1].kind == ValueKind::Boolean);
    CHECK(g[1].defaultValue == "f(1; 2)");
    CHECK(g[2].name == "S");
}

TEST_CASE("parameter lists with missing pieces and quotes", "[generics]") {
    const auto m = verilogParameters("module automatic m #(parameter S = \"a\\\", b\", , parameter = 3,\n"
                                     "  localparam L = 1, M = 2, parameter real R) (); endmodule",
                                     "m");
    REQUIRE(m.size() == 2);
    CHECK(m[0].name == "S");
    CHECK(m[0].defaultValue == "\"a\\\", b\"");
    CHECK(m[1].name == "R");
    CHECK(m[1].kind == ValueKind::Real);
    CHECK(m[1].defaultValue.empty());
    // the parameters of the module after this one are not its own
    CHECK(verilogParameters("module a; endmodule module b; parameter X = 1; endmodule", "a").empty());
}

TEST_CASE("a word given to vsim is shown as the value it stands for", "[generics]") {
    CHECK(genericText(ValueKind::String, "\"he said \"\"hi\"\"\"") == "he said \"hi\"");
    CHECK(genericText(ValueKind::String, "16#FF#") == "255");
    CHECK(genericText(ValueKind::String, "plain") == "plain");
    CHECK(genericText(ValueKind::Integer, "16#FF#") == "16#FF#");
    CHECK(word(ValueKind::Other, "\"a\"b\"") == "error"); // a quote that is not doubled
}
