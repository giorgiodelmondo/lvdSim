<div align="center">

<img src="packaging/lvdsim-256.png" width="112" alt="lvdsim logo">

# lvdsim

**Watch your hardware run.**<br>
An open-source simulator for VHDL, Verilog and SystemVerilog, with a waveform that draws itself while the simulation advances.

[![CI](https://github.com/giorgiodelmondo/lvdSim/actions/workflows/ci.yml/badge.svg)](https://github.com/giorgiodelmondo/lvdSim/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/giorgiodelmondo/lvdSim)](https://github.com/giorgiodelmondo/lvdSim/releases/latest)
![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux-blue)
[![Test coverage](https://img.shields.io/badge/coverage-98%25%20lvdsim%20%7C%2095%25%20kernel-brightgreen)](docs/test-coverage.md)
[![Licence](https://img.shields.io/badge/licence-GPL--3.0--or--later-green)](#licence)

[**Download**](https://github.com/giorgiodelmondo/lvdSim/releases/latest) ·
[**Try it in two minutes**](#try-it-in-two-minutes) ·
[Tutorial](docs/tutorial.md) ·
[All features](docs/features.md) ·
[Changelog](CHANGELOG.md)

<img src="docs/images/live.gif" width="900" alt="The waveform grows while a mixed VHDL, Verilog and SystemVerilog design runs">

<sub>One design, three languages: an analog source and ADC in VHDL, a filter in Verilog, a monitor in SystemVerilog.</sub>

</div>

## No more "run, dump, open, repeat"

The usual open-source flow has two halves: a simulator writes a file, then a viewer opens it. Want to see what happens next? Start again.

lvdsim is one window on **one running simulation**. Add a signal, run another 100 ns, stop on a line of code, look at a local variable, force a
value, carry on. Changed the testbench? Recompile and restart: your rows are still there.

## What you get

- **A live waveform.** Buses, analog rows, enumerations, groups, cursors, search, expressions such as `cnt > 100`. Drawn on the GPU, with an automatic
  fallback where there is none.
- **Three languages in one design.** VHDL up to 2008 with Verilog and SystemVerilog modules, compiled and elaborated together.
- **A source debugger.** Breakpoints, step into, over and out, call stack and local variables, for HDL.
- **The commands you already know.** `vlib`, `vcom`, `vlog`, `vsim`, `add wave`, `force`, `examine`, `run`: your `.do` scripts are a good starting point.
- **Tools for the whole job.** Code coverage for VHDL, waveform comparison, memory view, projects, and regressions with parallel jobs and JUnit reports.
- **Your vendor's models.** Scripts that compile the Xilinx and Altera simulation libraries from your own installation.
- **Native speed.** Designs are compiled to machine code through LLVM.
- **Nothing else to install.** One package for Windows or Linux, no account, no licence server.

## A look inside

<table>
<tr>
<td width="50%"><a href="docs/images/source_debugger.png"><img src="docs/images/source_debugger.png" alt="Source debugger stopped at a breakpoint"></a><br>
<b>Stop on a line.</b> The call stack and the local variables of the stopped process, next to its waveform.</td>
<td width="50%"><a href="docs/images/coverage.png"><img src="docs/images/coverage.png" alt="Coverage figures and uncovered lines"></a><br>
<b>See what you did not test.</b> Statement, branch, expression, toggle and FSM coverage, marked in the source.</td>
</tr>
<tr>
<td><a href="docs/images/wave_compare.png"><img src="docs/images/wave_compare.png" alt="Comparison of a run with a saved waveform"></a><br>
<b>Find where two runs part.</b> Compare the live run with a saved one and jump to the first difference.</td>
<td><a href="docs/images/memory_window.png"><img src="docs/images/memory_window.png" alt="Memory window"></a><br>
<b>Look into memories.</b> The contents at the cursor or live, with search and export.</td>
</tr>
</table>

## Try it in two minutes

**1. Get it** from the [latest release](https://github.com/giorgiodelmondo/lvdSim/releases/latest).

| | |
|---|---|
| **Windows** | run the `-setup.exe`, or unzip the `-portable.zip` and add its folder to `PATH`. The files are not signed yet: if Windows shows a warning, choose *More info*, then *Run anyway* |
| **Linux** | `sh lvdsim-<version>-linux-x86_64.run` (installs into your home, no root; [options](docs/packaging.md#linux)) |
| **macOS** (preview) | Apple silicon, macOS 15 or newer: open the `-macos-arm64.dmg` and copy `lvdsim.app` to *Applications*. It is not signed by Apple: after the first attempt to start it, choose *Open Anyway* in *System Settings > Privacy & Security*. [Built and tested by a workflow](docs/building-macos.md), not yet used by hand on a Mac |

**2. Run the example** in the animation above. Copy the `examples` folder to a place where you can write, then:

```sh
cd examples/mixed_language
./run.sh            # Windows: run.bat
```

**3. Or start your own design:**

```sh
vlib work
vcom -2008 counter.vhd tb_counter.vhd
vlog -sv filter.sv
lvdsim-gui work.tb_counter
```

Then type `add wave /*` and `run 1 us` in the console, or use the mouse. For scripts and CI the same design runs without a window:

```sh
vsim -c -do "run -all; quit" work.tb_counter
```

The [tutorial](docs/tutorial.md) goes on from here, and there are more [examples](examples/README.md).

## Tested with other people's designs

Besides our own tests, we run public test collections and large open source designs, and compare the results with [Verilator](https://github.com/verilator/verilator) and
[Icarus Verilog](https://github.com/steveicarus/iverilog).

**Large designs.** All 17 processors, accelerators and systems on chip of [RTLMeter](https://github.com/verilator/rtlmeter) simulate correctly, with the expected number of clock cycles:
OpenTitan, XiangShan, BlackParrot, OpenPiton with up to 64 cores, NVDLA, Caliptra, VeeR, XuanTie and others. So far 115 of their test programs have passed, the longest with 122 million clock cycles.

**Language tests.**

| Collection | Pass | Do not pass |
|---|---:|---:|
| VHDL: GHDL and VESTS | 4586 | 192 |
| VHDL-2008 and VHDL-2019: Compliance-Tests | 143 | 11 |
| Verilog and SystemVerilog: Icarus Verilog | 3602 | 735 |
| SystemVerilog: Verilator, plain simulations | 1272 | 799, mostly language features that we do not support yet |
| Verilog: LogikBench | 229 | 1 |

**Our own tests**, run before every release:

| | Windows | Linux | macOS (preview) |
|---|---:|---:|---:|
| Simulation kernel | 2115 | 2297 | 2297 |
| lvdsim | 675 | 692 | 682 |

None fails; one test of lvdsim is skipped on each system, and the kernel tests left out on Windows need a Unix shell or are for Linux only. The tests run 98 % of the lines of lvdsim and 95 % of those of the kernel ([how it is measured](docs/test-coverage.md), [kernel results](docs/kernel-tests.md)).

### Speed

Seconds to build the model + seconds to simulate, one simulation at a time on the same computer (lvdsim on Windows, the other two in its Linux subsystem):

| Test | Clock cycles | lvdsim | Verilator | Icarus Verilog |
|---|---:|---:|---:|---:|
| NVDLA, `hello` | 2,400 | **9 + 6** | 686 + 3 | not accepted |
| XiangShan (small), `hello` | 4,804 | **6 + 47** | 404 + 2 | not accepted |
| XuanTie C910, `hello` | 4,469 | **4 + 16** | 197 + 3 | 16 + 173 |
| OpenTitan, CoreMark | 865,727 | 16 + 572 | **105 + 143** | not accepted |
| HummingbirdV2 E203, CoreMark | 1,052,628 | 2 + 136 | **19 + 14** | not accepted |
| VeeR EH1, CoreMark | 11,077,032 | under 1 + 2,032 | **11 + 54** | not accepted |
| Servant (SERV), Dhrystone | 115,529,887 | under 1 + 327 | **3 + 18** | under 1 + 1,197 |

Verilator is 4 to 37 times faster in long runs of synthesisable Verilog, and we recommend it for those. lvdsim is ready to simulate sooner, so short tests are often over first here; it takes VHDL and
mixed designs, and shows you what happens while it runs. *Not accepted* is about the versions we used (Verilator 5.032, Icarus Verilog 12.0) and the sources as RTLMeter has them.

All the figures, the conditions and what does not pass yet: [Benchmarks and comparison](docs/benchmarks.md). To repeat them: [Validation](docs/validation.md).

## Is it for you?

lvdsim is young (version 0.7) and we prefer to tell you now rather than after the download.

| Works well | Partly | Not yet |
|---|---|---|
| VHDL-93 to VHDL-2008 | SystemVerilog assertions: the common operators | Classes with parameters |
| Verilog and SystemVerilog RTL | SystemVerilog classes: experimental | UVM, covergroups, virtual interfaces |
| Mixed-language designs | Xilinx and Altera models, except encrypted ones | Constrained randomization |
| Queues, dynamic and associative arrays, C functions (DPI) | SDF timing: VITAL models yes, Verilog path delays no | Encrypted IP |
| | Coverage: VHDL only | |

What is missing usually gives a clear error. The complete list is in [Features and limitations](docs/features.md#status-and-limitations).
Something you need is not there, or does not work? [Open an issue](https://github.com/giorgiodelmondo/lvdSim/issues): a small example that shows it helps most.
Questions and ideas are welcome in the [discussions](https://github.com/giorgiodelmondo/lvdSim/discussions).

## The kernel: a fork of NVC

> lvdsim stands on **[NVC](https://github.com/nickg/nvc)**, the VHDL compiler and simulator by **Nick Gasson** and contributors. Without it this project would not exist.

The simulator inside is [our fork](https://github.com/giorgiodelmondo/nvc/tree/lvdsim), `lvdsim-kernel`, with more than 350 sets of changes on top of NVC 1.24-devel: the live waveform stream, the debugger, much wider Verilog and
SystemVerilog support, SDF and `specify` timing. **An unmodified NVC does not work in its place**; the packages contain the right one, and it always runs as a separate process.

Every change is described in [`kernel/PATCHES.md`](kernel/PATCHES.md), and fixes useful to all NVC users are prepared as
[pull requests for the mainline](docs/upstream-contribution.md). Please report problems you see in lvdsim here, not to the NVC project, unless they also happen with an unmodified NVC.

## Build it, change it

<details>
<summary><b>Windows</b>: Qt 6.11 (MinGW kit), CMake, Ninja, MSYS2 for the kernel</summary>

```sh
kernel/build/fetch-nvc.sh              # the fork, branch lvdsim
kernel/build/build-nvc-msys2.sh        # the kernel
cmake --preset mingw-debug
cmake --build --preset mingw-debug
ctest --preset mingw-debug
```

Programs are written to `build/mingw-debug/bin`; the [tutorial](docs/tutorial.md), section 1, tells how to point them at the kernel.

</details>

<details>
<summary><b>Linux</b>: tested on Debian 13</summary>

The packages to install and the kernel build are in [Building on Linux](docs/building-linux.md). Then:

```sh
cmake --preset linux-release -DLVDSIM_BUILD_GUI=ON
cmake --build --preset linux-release -j"$(nproc)"
```

</details>

The parts are kept apart on purpose: `libwave` (waveforms, plain C++20 without Qt), `gui` (Qt 6 Widgets), `tools` (the commands), `tcl` (the command layer) and `kernel`.

**Documentation:**
[Tutorial](docs/tutorial.md) ·
[Commands](docs/command-compat.md) ·
[Projects and regressions](docs/projects.md) ·
[Expressions](docs/expressions.md) ·
[Reports](docs/gui-reports.md) ·
[SDF](docs/sdf.md) ·
[Vendor libraries](docs/libraries.md) ·
[Verilog coverage](docs/verilog-coverage.md) ·
[Protocol](docs/protocol.md) ·
[Packaging](docs/packaging.md) ·
[Test coverage](docs/test-coverage.md) ·
[Benchmarks](docs/benchmarks.md)

## Licence

**GPL-3.0-or-later**. Third-party parts:

| Component | Licence | Use |
|-----------|---------|-----|
| NVC (our fork, branch `lvdsim`) | GPL-3.0-or-later | separate program, started as a child process |
| Qt 6 (Core, Gui, Widgets, Network, Svg) | LGPL-3.0 | dynamically linked, unmodified, replaceable |
| fstapi (libfst) | MIT | waveform files |
| Catch2 | BSL-1.0 | unit tests only |

Xilinx and Altera libraries are **never redistributed**: the scripts read your own installation and write only where you choose. Check the vendor's licence before you share the result.
All licence texts are in the `licenses` folder of the packages. Whoever distributes the modified NVC in binary form must also provide its source ([packaging](docs/packaging.md)).

Thanks to Nick Gasson and the NVC contributors, and to the authors of Qt, fstapi and Catch2.
