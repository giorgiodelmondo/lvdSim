// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <lvdwave/radix.hpp>

#include <QString>

namespace lvd::gui {

/// A value as the simulator prints it ('1', "0101", 42, (a => 7, b => "01"), Verilog 0101) in a radix. The
/// kernel writes vectors in binary whatever is asked, so the docks convert the text themselves; changing the
/// radix then needs no command. Radix::Default leaves the text alone. Bit strings inside aggregates are
/// converted one by one; strings, enumeration values, reals and bits that are not known keep their form.
/// `type` is the type name of the kernel (empty when not known: a value of 0, 1, x and z digits is then taken
/// as a number).
QString valueInRadix(const QString& value, const QString& type, lvd::wave::Radix radix);

/// The value with its other readings for a tool tip: "0101" (hex 5, unsigned 5).
QString valueWithReadings(const QString& value);

/// The radix choices of the Objects and Watch docks, Default first ("As printed").
QString valueRadixText(lvd::wave::Radix radix);
inline constexpr lvd::wave::Radix kValueRadices[] = {lvd::wave::Radix::Default,  lvd::wave::Radix::Binary,
                                                     lvd::wave::Radix::Octal,    lvd::wave::Radix::Hex,
                                                     lvd::wave::Radix::Unsigned, lvd::wave::Radix::Signed};

} // namespace lvd::gui
