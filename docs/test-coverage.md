# Test coverage

How much of the code is run by the automated tests. Measured with `gcc --coverage` on Debian 13, from clean counts: lvdsim on 2026-12-30 for version 0.7.1, the kernel on
2027-01-01 for version 0.7.2. The counts of the tests are those of version 0.7.2.

| Code | Lines run | Branches taken |
|---|---|---|
| `libwave` (waveforms) | 98.8 % (6705 of 6784) | 73.6 % |
| `tools` (commands, projects, regressions) | 98.5 % (6599 of 6697) | 63.9 % |
| `gui` | 97.8 % (25491 of 26055) | 57.6 % |
| **lvdsim, all of the above** | **98.1 %** (38795 of 39536) | 60.8 % |
| **Simulation kernel** (our fork of NVC) | **94.7 %** (127305 of 134409) | 81.1 % |

## The tests

| Suite | Tests | Result |
|---|---|---|
| lvdsim on Linux (`ctest`) | 692 | 691 passed, 1 skipped |
| lvdsim on Windows (`ctest`) | 675 | 674 passed, 1 skipped |
| kernel, regression tests on Linux | 2220 | all passed |
| kernel, regression tests on Windows | 2220 | 2048 passed, 172 that need a Unix shell or are for Linux only are skipped |
| kernel, unit tests on Linux | 1321 checks | all passed |

The skipped test of lvdsim needs a kernel without one of our additions. Details of the kernel: [Kernel tests](kernel-tests.md).

## What the figures mean

- A line counts when at least one test runs it. That does not prove that its result is checked, and the figures say nothing about code that is missing.
- All source files of lvdsim and of the kernel count, also the code for debugging the simulator and the generated scanner. Not counted: the tests themselves, the benchmarks, files made by
  Qt's tools, third-party libraries, the VHDL, Verilog and Tcl sources that come with the simulator, and code compiled only for Windows.
- The branches of C++ include the hidden ones for exceptions after nearly every call, which tests can seldom take. That is why the figure of `gui` and `tools` is much lower than the one of the
  kernel, which is written in C.
- What is not run is mostly the handling of failures of the operating system (memory, pipes, a full disk), checks for situations that should not occur, and rarely used forms of the languages.

## Measuring

lvdsim, on Linux with the packages of [Building on Linux](building-linux.md) and `xvfb` (the tests of the GPU renderer use a virtual screen):

```sh
cmake -S . -B build/coverage -G Ninja -DCMAKE_BUILD_TYPE=Debug -DLVDSIM_BUILD_TOOLS=ON -DLVDSIM_BUILD_GUI=ON -DLVDSIM_BUILD_TESTS=ON \
      -DCMAKE_CXX_FLAGS="--coverage -O0 -Dexecvp=__gcov_execvp" -DCMAKE_EXE_LINKER_FLAGS=--coverage
cmake --build build/coverage
export LVDSIM_NVC=/path/to/kernel/build/bin/nvc LVDSIM_NVC_LIBDIR=/path/to/kernel/build/lib
QT_QPA_PLATFORM=offscreen ctest --test-dir build/coverage -j8
scripts/coverage_summary.py lvdsim build/coverage --files
```

The kernel, in a new build folder:

```sh
/path/to/nvc/configure --enable-tcl --enable-debug --enable-gcov
make && make bootstrap && make check
/path/to/lvdsim/scripts/coverage_summary.py kernel . --files
```

`--files` lists the files with the most lines that no test runs. Delete the `.gcda` files before measuring again: the counts of several runs add up.
