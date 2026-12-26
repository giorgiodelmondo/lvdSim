// SPDX-License-Identifier: GPL-3.0-or-later
// The generics of a VHDL entity and the parameters of a Verilog module, read from the source text with their
// types and default values (the Start Simulation dialog lists them before anything is elaborated), and the
// words for vsim -g made from what a user typed for one of them. Like the unit scanner this is not a parser:
// comments and strings are respected, the rest is cut at the separators of the list.
#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace lvd::tools::scan {

/// How a value has to be written for nvc -g.
enum class ValueKind {
    Integer,
    Real,
    Time,
    String,
    Character, ///< also bit and std_logic: one character in single quotes
    Boolean,
    Vector, ///< an array of bit or std_logic: 0101, "0101" or x"3C"
    Other   ///< an enumeration or a type this scanner does not know: passed as typed
};

struct GenericDecl {
    std::string name;         ///< as written
    std::string type;         ///< as written, one line; empty for a Verilog parameter without a type
    std::string defaultValue; ///< as written; empty: a value must be given (or the unit cannot be a top)
    ValueKind kind = ValueKind::Other;
    int line = 0;
};

/// The generics of entity `unit` in VHDL text, in order (interface types, packages and subprograms are left
/// out). Empty when the entity is not in the text.
std::vector<GenericDecl> vhdlGenerics(std::string_view text, std::string_view unit);
/// The parameters (not localparams) of module `unit` in Verilog text, from the header or, without one, the
/// body.
std::vector<GenericDecl> verilogParameters(std::string_view text, std::string_view unit);

/// The kind of a VHDL type by its name: integer, natural, my_lib.pkg.t, std_logic_vector(7 downto 0) ...
ValueKind vhdlValueKind(std::string_view type);

/// What to write after `-gNAME=` for the text a user typed; `error` says why there is nothing to write.
struct GenericWord {
    std::string value;
    std::string error;
    bool ok() const noexcept { return error.empty(); }
};
/// Checks the text for the kind and quotes it so that vsim -g gives exactly that value to nvc. A string may
/// be typed plain (he said "hi") or as a VHDL literal ("he said ""hi"""); a time needs a unit.
GenericWord genericWord(const GenericDecl& decl, std::string_view typed);
/// The reverse, for showing a word that was given to vsim -g: strings without their quotes.
std::string genericText(ValueKind kind, std::string_view word);

} // namespace lvd::tools::scan
