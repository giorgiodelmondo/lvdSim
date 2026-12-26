// SPDX-License-Identifier: GPL-3.0-or-later
// Replies as the kernel prints them, for the readers in sim/parsers/object_replies.hpp. In a file of their
// own because moc does not get past raw strings used in macros.
#pragma once

namespace fixtures {

inline constexpr char kObjects[] =
    R"({"v":1,"region":"/dut","now":0,"delta":0,"objects":[{"name":"q","path":"/dut/q","kind":"signal",)"
    R"("mode":"out","type":"UNSIGNED","width":8,"ranges":["7 downto 0"],"value":"\"00000000\""},)"
    R"({"name":"total","path":"/dut/reg/total","kind":"variable","type":"INTEGER","process":"reg","value":"3"},)"
    R"({"name":"f","path":"/dut/f","kind":"variable","type":"TEXT","shared":true,"value":null}]})";

inline constexpr char kForces[] =
    R"({"v":1,"forces":[{"name":"/en","value":null,"pending":[{"time":42000000,"value":"'0'"}],"cancel":47000000}]})";

inline constexpr char kWhens[] =
    R"({"v":1,"breakpoints":[],"whens":[{"id":3,"condition":"/a","script":"puts x","hits":1}]})";

} // namespace fixtures
