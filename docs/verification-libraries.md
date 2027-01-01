# OSVVM, UVVM, VUnit and cocotb

The verification libraries run with lvdsim without changes to them. They are not part of the packages: download them from their projects, each
has its own licence.

What was tried on 2027-01-01, with the kernel of the coming version (0.7.3 and the corrections listed under "Unreleased" in the [change log](../CHANGELOG.md)):

| | Windows | Linux |
|---|---|---|
| OSVVM 2026.09, its own tests | 456 of 456 | 456 of 456 |
| UVVM 2026.12.17, libraries | all compile | all compile |
| UVVM, demos of the UART and of the interrupt controller | pass | UART passes |
| UVVM, its own tests (HDLRegression 1.8.2), 26 components | 21 pass, 1 in part, 4 need other files | 20 pass, 2 in part, 4 need other files |
| VUnit (revision 5d6ff35), its own acceptance tests | 47 pass, 6 skipped, 1 expected failure | 47 pass, 6 skipped, 1 expected failure |
| cocotb 2.1.0, its own tests, VHDL top | 561 pass, 10 fail on purpose, 40 skipped | 562 pass, 10 fail on purpose, 40 skipped |

On Linux the results are the same as with an unmodified NVC. On Windows one test of cocotb less starts, because its makefile replaces the variable
`PYTHONPATH` that the Python of a virtual environment needed there. Not tried: cocotb with a Verilog top, macOS.

About the tests of UVVM: `avalon_mm`, `ethernet`, `i2c` and `spi` use cores of other projects that UVVM does not include. `uvvm_util` compares its log with a stored one and finds the lines
of processes that run at the same time in another order, which the VHDL standard leaves open. One test of `spec_cov` fails on Linux, with an unmodified NVC too. The tests that VUnit skips
are for Verilog and for another simulator.

## The simulator inside

OSVVM and cocotb know NVC, and lvdsim brings its version of it along: the folder `nvc` of the package. Put its `bin` on `PATH` and name its library folder.
For the portable package on Windows, in Git Bash or MSYS2:

```sh
L=/c/tools/lvdsim-<version>-win64-portable         # your folder
export PATH=$L/nvc/bin:$PATH
export NVC_LIBPATH=$(cygpath -m $L/nvc/lib)
nvc --version
```

In a Windows command prompt:

```bat
set L=C:\tools\lvdsim-<version>-win64-portable
set PATH=%L%\nvc\bin;%PATH%
set NVC_LIBPATH=%L%\nvc\lib
```

On Linux it is the same without `cygpath`. Waveforms that are written this way (`.fst`) open with `lvdsim-gui FILE.fst`.

`TMP` has to name a folder that can be written, as it normally does.

## OSVVM

Its scripts need `tclsh` and the package tcllib. On Linux both come with the distribution (`tcl`, `tcllib`), on Windows with MSYS2
(`mingw-w64-x86_64-tcl`); tcllib can be unpacked anywhere and named with `TCLLIBPATH`. In an empty folder:

```sh
git clone --recursive https://github.com/OSVVM/OsvvmLibraries
tclsh
```

```tcl
source OsvvmLibraries/Scripts/StartNVC.tcl
build OsvvmLibraries/OsvvmLibraries.pro      ;# compiles the libraries, seconds
build OsvvmLibraries/RunAllTests.pro         ;# its tests, about two minutes
```

The reports are HTML files in the folder the build started in.

## UVVM

UVVM has shell scripts that work with `nvc` and with the commands `vcom` and `vsim`. With lvdsim on `PATH` the second form needs nothing else, also on Windows in
Git Bash:

```sh
git clone https://github.com/UVVM/UVVM
bash UVVM/script/compile_all.sh vsim uvvm_libs                                 # all libraries, into uvvm_libs/vsim
bash UVVM/bitvis_uart/script/compile_all_and_simulate.sh vsim uvvm_libs        # and a demo
```

The window Tools > Compile libraries and `scripts/libs/compile_libs` compile them as well ([how](libraries.md#uvvm-and-osvvm)); simulations started from the GUI then find them without
further settings.

The note that `-suppress` and other options have no effect is harmless. To use the libraries in a project, map those that you need; a `library` clause then finds them without `-L`:

```sh
vmap uvvm_util            /path/to/uvvm_libs/vsim/uvvm_util
vmap uvvm_vvc_framework   /path/to/uvvm_libs/vsim/uvvm_vvc_framework
vcom -2008 my_tb.vhd
vsim -c -do "run -all; quit" my_tb
```

## VUnit

VUnit knows NVC and finds it on `PATH`. Name it, so that VUnit does not choose another simulator of the computer:

```sh
pip install vunit_hdl
export VUNIT_SIMULATOR=nvc       # set VUNIT_SIMULATOR=nvc in a Windows command prompt
python run.py
```

Only VHDL: VUnit does not use NVC for Verilog.

## cocotb

cocotb 2 has ready-made packages for Windows and Linux (`pip install cocotb`). The top level has to be VHDL. [`examples/cocotb`](../examples/README.md) has a small counter with two
tests and runs them without `make`:

```sh
examples/cocotb/run.sh        # or examples\cocotb\run.bat
```

In your own projects choose the simulator `nvc`: `get_runner("nvc")` in Python, or `make SIM=nvc TOPLEVEL_LANG=vhdl` with the makefiles. On Windows the makefiles need the shell of MSYS2
and, in a virtual environment, `PYTHONPATH` with its `site-packages`; the runner needs neither.

`vsim` does not start cocotb tests, and the GUI does not either.
