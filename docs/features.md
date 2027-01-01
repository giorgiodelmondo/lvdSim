# Features and limitations

Everything lvdsim does, in detail, and what does not work yet. The short version is in the [README](../README.md).

## Features

- **Live waveform**: the GUI starts the simulator as a child process and reads the waveform from a live stream while the simulation runs.
  Signals appear and extend as simulation time advances; there is no separate "simulate, write a file, open the waveform" step. You can
  add rows at any time (a row is recorded from the time it is added; `log -r /*` or Simulation > Record all signals keeps
  everything), and run, step and time breakpoints act on the live session. FST is only
  for saving a trace. Live means the viewer follows the kernel; it does not pace the simulation to wall-clock time
  ([tutorial](tutorial.md#2-run-a-design-in-the-gui-live)).
- **Languages**: VHDL up to 2008 (what NVC supports), and with our fork Verilog and SystemVerilog **as far as vendor simulation models need them**,
  and mixed designs: VHDL testbenches that instantiate Verilog and SystemVerilog modules, compiled and elaborated together. `glbl`
  runs as a second top level (`vsim work.top work.glbl`). SystemVerilog classes are experimental; UVM and random constraints are not supported
  (see [Status and limitations](#status-and-limitations)).
- **Command line**: `vlib`, `vmap`, `vdir`, `vdel`, `vcom`, `vlog`, `vopt`, `vsim -c -do ...` accept the familiar option spellings and translate them to `nvc`;
  `lvdsim.ini` maps libraries. The Tcl package `tcl/compat/lvdcompat.tcl` provides `add wave`, `force`, `noforce`, `examine`, `log` and friends.
  See [docs/command-compat.md](command-compat.md).
- **GUI** (`lvdsim-gui`): Library, Sim (structure), Project, Objects (with in/out/inout/buffer/internal icons), Processes, Source,
  Breakpoints, Call Stack, Locals, List, Memory, Coverage, Transcript and Wave docks; run, run -all, stop; time breakpoints; step delta
  and step time; drag signals from Objects to the wave, List or Memory window.
- **Source debugger**: click in the Source margin (or F9) for a line breakpoint, then Continue (F5), Step Into (F11), Step Over (F10)
  and Step Out (Shift+F11); the current line is marked, Call Stack and Locals show the frames and variables of the stopped process
  (changed values highlighted). Verilog `$stop` stops the same way.
- **Restart in place**: `restart` resets the running simulation to time 0 in about 20 ms, keeping breakpoints, forces, Tcl state and
  the wave setup; after a recompile the GUI starts a new process instead.
- **Waveform viewer**: from-scratch, driven by a level-of-detail index so zoomed-out views do not iterate events. Digital rows,
  buses with radix (binary, hex, octal, signed, unsigned, ASCII, enum), analog (`real`) rows with auto or manual range, groups, dividers,
  virtual buses, multiple cursors with delta labels, scroll bars and Follow (stay at the end of the run), wave format save and load
  (`add wave` script). Rows move, group, ungroup and rename by keyboard (Ctrl+Up/Down, Ctrl+G, F2), menu or drag and drop, with undo.
  Nothing is drawn after the time the run reached.
- **Search and navigation**: next/previous edge (any, rising, falling; Tab/Shift+Tab), Find value (Ctrl+F, F3) with radix values,
  wildcards and analog threshold crossings, Go to time.
- **Expression signals**: rows computed from other signals (`a and not b`, `bus = 16#3F`, `cnt > 100`, slices, concatenation),
  updated live and usable in search and the List window ([docs/expressions.md](expressions.md)).
- **Datasets and compare**: open saved FST files next to the live run (`ref:/tb/x`), compare signals or whole scopes with a time
  tolerance, difference rows and next/previous difference.
- **List and Memory windows**: a time-by-signal table (1M rows, CSV export, `add list`); an address/data view of VHDL and Verilog
  memories at the cursor time or as they are now (also of millions of words, without recording them), with search and `$readmemh` export (`add mem`). The shell can `deposit` into array elements and
  load a memory with `readmem`.
- **Coverage**: Simulation > Collect coverage (or `vsim -coverage`) and a Coverage dock with per-instance statement, branch, toggle,
  expression and FSM figures, uncovered lines marked in Source, merge of databases and the HTML report.
- **Projects and regressions** ([docs/projects.md](projects.md)): a plain-text project file, import from a compile `.do` script,
  incremental recompile of changed files and their dependants, a Problems list, and a regression runner with parallel jobs, time-outs,
  rerun-failed, merged coverage and JUnit output (`lvdsim-cli regress`).
- **Console**: persistent history with Ctrl+R search, Tab completion of commands and design paths, multi-line commands, coloured
  messages and clickable `file:line` links, drop a `.do` file to run it.
- **Timing**: SDF back-annotation (`vsim -sdfmin/-sdftyp/-sdfmax`) for VITAL models and Verilog timing checks ([docs/sdf.md](sdf.md)), path delays of Verilog `specify` blocks;
  generic overrides `-g`/`-G`, also through generate labels.
- **Saved traces**: batch runs can save FST files (`-lvdwave`), read through our own Qt-free `libwave`.
- **Renderers**: the GPU renderer (QRhi, Direct3D 11 on Windows) is the default and falls back to the QPainter tile renderer by itself
  when the GPU cannot be used (remote desktop, virtual machine, offscreen). QPainter is always available and can be forced with
  View > Waveform renderer or `LVDSIM_RENDERER=cpu`. The status bar shows which one draws. Both are covered by pixel-comparison tests;
  at 4K the GPU renderer pans 3 to 5 times faster.
- **Reports**: every `report` and `assert` line in the transcript gets a clickable, severity-coloured time stamp, and a coloured arrow
  in the event band of the wave window ([docs/gui-reports.md](gui-reports.md)).
- **Vendor libraries**: scripts and a GUI dialog (Tools > Compile libraries...) that compile **your own** Xilinx Vivado (unisim, unimacro,
  Verilog unisim, XPM) and Altera Quartus (altera_mf, lpm, sgate, altera_primitives, optional atoms) simulation libraries
  ([docs/libraries.md](libraries.md)).
- **Packaging**: self-contained Windows folder, zip and Inno Setup installer; Linux self-extracting `.run` installer with a bundle that includes the GUI, Qt and nvc ([docs/packaging.md](packaging.md)).

## Status and limitations

lvdsim is at version 0.7.3. What does not work yet:

- **Platforms**: Windows and Linux; macOS on Apple silicon is a preview, tested on the machines of GitHub only ([docs/building-macos.md](building-macos.md)).
- **No sandbox**: a design or a `.do` script runs with your rights and can read and write files and start programs. Run only those you trust.
- **SystemVerilog** covers RTL code and simple testbenches: `logic`, `always_ff`, `always_comb`, enums, packed structs and arrays, packages, casts,
  `inside`, `foreach`, functions with output arguments, generate, tasks, the usual system tasks, unpacked arrays and structs, interfaces and modports,
  `string`, events and `fork`/`join`, dynamic and associative arrays, queues, variables in packages, C functions (`import "DPI-C"`) and the common
  concurrent assertions. Assertions with other operators (`throughout`, `within`, local variables) are skipped with a warning. Classes are
  **experimental**: they have constructors, methods, inheritance, virtual methods and `$cast`, but no parameters, `randomize` or interface classes; virtual interfaces, covergroups and `export "DPI-C"` do not work. Most of what is missing gives a clear error.
  Details: [docs/verilog-coverage.md](verilog-coverage.md). UVM is a non-goal, VHDL-2008 is the testbench language.
- **Xilinx models**: all 428 Verilog unisim files compile and 318 models run; about 110 are wrappers of encrypted secureip modules
  (transceivers, PCIe, hard IP) that cannot be simulated. `xpm_memory_*` and `xpm_fifo_*` with block memory work; MMCM/PLL output
  frequency is open ([docs/verilog-coverage.md](verilog-coverage.md)). Tested with Vivado 2022.2 only.
- **Altera models**: the VHDL libraries compile and the basic megafunctions behave; the Verilog `220model.v` (33 of 33 models) and `altera_mf.v`
  (113 of 113, including `altsyncram`) run; the `twentynm` and `cyclone10gx` atoms analyse (19 of 66 run, most others need encrypted modules).
  `altera_lnsim.sv` and `tennm_atoms.sv` do not analyse yet (whole unpacked arrays, strings). Tested with Quartus Pro 24.2 only ([docs/libraries.md](libraries.md)).
- **SDF**: Verilog module path delays (IOPATH, INTERCONNECT) and `$width`/`$period` are not annotated yet; INCREMENT, COND and bus
  bit selects are skipped with a warning ([docs/sdf.md](sdf.md)).
- **Debugger**: locals of functions and of procedures that cannot wait are not shown and cannot be used in the condition of a breakpoint;
  Verilog variables are read with `examine` rather than Locals.
- **OSVVM, UVVM and cocotb** were tried on Linux with the simulator inside (`nvc`), without changes to them: the 456 tests of OSVVM 2026.09 pass, all libraries of UVVM 2026.12.17 compile and
  its UART demo passes, and the examples and tests of cocotb 2.1 with a VHDL top give the same results as with NVC. Not tried yet: Windows, the use through `vcom` and `vsim`, cocotb with a Verilog top.
- **Kernel features still open**: runtime dump control; reloading a recompiled design without a new process;
  encrypted IP (IEEE 1735) is out of scope.
- **GPU renderer**: tested on Direct3D 11 only (on Linux it is untested and falls back to QPainter in WSL); on high-DPI screens it is
  slightly softer than the QPainter renderer.
- Big runs are slow: the 10 000 signal stress example takes about 90 s for 20 ms of simulated time at 50 MHz.
