// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "app/vhdl_highlighter.hpp"

namespace lvd::gui {

/// Splits one line of Verilog or SystemVerilog into coloured spans, as tokenizeVhdlLine does for VHDL.
/// `inBlock` carries the state of a block comment from one line to the next. Compiler directives and system
/// tasks (`timescale, $display) get the Attribute colour. Keywords are case sensitive.
std::vector<VhdlSpan> tokenizeVerilogLine(const QString& line, bool& inBlock);

} // namespace lvd::gui
