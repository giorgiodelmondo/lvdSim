// SPDX-License-Identifier: GPL-3.0-or-later
// The part of a plan that is about files and not about nvc: library directories, the mappings of lvdsim.ini,
// deleting a library. The command line tools and the GUI both carry a plan out with it.
#pragma once

#include "translate.hpp"

#include <functional>
#include <string>

namespace lvd::tools {

/// Creates the plan's directories, writes its mappings into the ini file, deletes its library and writes the
/// files it keeps, in this order; `print` gets what there is to tell. Stops at the first problem and returns
/// it, else an empty string. Does nothing (and returns the error) for a plan that is not ok().
std::string applyPlanFiles(const Plan& plan, const std::string& iniPath,
                           const std::function<void(const std::string&)>& print);

} // namespace lvd::tools
