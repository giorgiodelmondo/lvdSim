#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Tries a macOS package as a user would: unpacks it into a folder with a space in its name, simulates VHDL and SystemVerilog with
# the command line tools and saves pictures of the GUI. Nothing of the build machine may be needed (run it without Homebrew).
# Usage: scripts/test-macos-package.sh lvdsim-<ver>-macos-<arch>.tar.xz NEW_FOLDER
set -euo pipefail

package=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
[ ! -e "$2" ] || { echo "$2 exists" >&2; exit 1; }
mkdir -p "$2/my programs" "$2/run"
out=$(cd "$2" && pwd)
tar -xJf "$package" -C "$out/my programs"
app=$(ls -d "$out/my programs"/*/lvdsim.app)
codesign --verify --deep --strict "$app"
PATH=$app/Contents/MacOS:/usr/bin:/bin:/usr/sbin:/sbin
export PATH
unset QT_PLUGIN_PATH TCL_LIBRARY
cd "$out/run"

cat >count.vhd <<'EOF'
library ieee; use ieee.std_logic_1164.all; use ieee.numeric_std.all;
entity count is
    port (clk : in std_logic; q : out std_logic_vector(7 downto 0));
end;
architecture a of count is
    signal n : unsigned(7 downto 0) := (others => '0');
begin
    n <= n + 1 when rising_edge(clk);
    q <= std_logic_vector(n);
end;
EOF
cat >tb.sv <<'EOF'
`timescale 1ns/1ns
module tb;
  logic clk = 0;
  wire [7:0] q;
  real x = 0.0;
  count u (.clk(clk), .q(q));
  always #5 clk = ~clk;
  always @(posedge clk) x = $sin(q / 10.0);
  initial begin #1002; $display("q is %0d", q); end
endmodule
EOF
check() { grep -q "$1" "$2" || { echo "'$1' not found in $2:" >&2; cat "$2" >&2; exit 1; }; }
vlib work
vcom -2008 count.vhd
vlog -sv tb.sv
vsim -c work.tb -do 'run 2 us; puts [clock format 0 -format %Y -gmt 1]; quit -f' >batch.txt 2>&1 || { cat batch.txt; exit 1; }
check 'q is 100' batch.txt
check 1970 batch.txt # the Tcl library and its modules
picture() { # name, further options
    local name=$1
    shift
    lvdsim-gui --settings "$name.ini" "$@" work.tb --send 'add wave -r /*' --send 'run 2 us' \
        --screenshot "$name.png" --transcript "$name.txt"
    check 'q is 100' "$name.txt"
}
lvdsim-gui --version
QT_QPA_PLATFORM=offscreen picture offscreen
picture window # a real window, with Metal where the machine has it
ls -l ./*.png
echo "package test passed"
