// SPDX-License-Identifier: GPL-3.0-or-later
// Writing an edited project back into the text it came from: comments, blank lines, the order of the keys,
// unknown keys and the spelling of every value that did not change stay as the user wrote them.
#pragma once

#include "project.hpp"

#include <string>
#include <string_view>

namespace lvd::tools::proj {

/// The text of `original` changed so that it describes `project`. A comment directly above a line belongs to
/// it: it moves with the line and goes when the line goes. A comment that a blank line sets apart stays. The
/// result is checked by reading it again; should it not give the same project (a text with errors, for
/// example), the canonical text of writeProject() is returned and *rewritten is true: comments are lost.
std::string updateProjectText(std::string_view original, const Project& project, bool* rewritten = nullptr);

} // namespace lvd::tools::proj
