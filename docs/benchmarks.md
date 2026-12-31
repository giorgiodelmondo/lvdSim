# Benchmarks and comparison

What lvdsim does with tests and designs that other people wrote, and how it compares with two other open source simulators,
[Verilator](https://github.com/verilator/verilator) and [Icarus Verilog](https://github.com/steveicarus/iverilog).
All of it can be repeated: the sources are public, their commits are pinned, and one command runs them ([Validation](validation.md)).

Measured on 2026-12-31 with the development version after 0.7.1.

## In short

- All 17 processors, accelerators and systems on chip of RTLMeter simulate correctly, up to 64 cores, with the number of clock cycles that
  the benchmark expects.
- 9500 tests of the collections of Icarus Verilog, Verilator, GHDL, VHDL Compliance-Tests and LogikBench pass. About 2000 do not; the table below says why.
- **Verilator runs a finished model far faster than lvdsim**, from about ten to more than a hundred times on most of these designs. It needs longer to build it, so a short test is often over sooner here. For
  long runs of clocked, synthesisable Verilog, use Verilator.
- lvdsim covers other needs: VHDL and mixed designs, four-state values, delays and timing, a debugger and live waveforms.

## Correctness: public test collections

| Collection | Pass | Wrong result | Source not accepted | Error not reported | Stopped | Not run |
|---|---:|---:|---:|---:|---:|---:|
| Icarus Verilog (`ivtest`) | 3442 | 195 | 357 | 342 | 1 | 352 |
| Verilator (`test_regress`, plain simulations) | 1211 | 137 | 722 | | 1 | 2830 |
| GHDL, with the VESTS suite | 4525 | 21 | 129 | 108 | | 195 |
| VHDL Compliance-Tests (VHDL-2008 and 2019) | 141 | 5 | 8 | | | |
| LogikBench | 229 | | 1 | | | 20 |

- *Wrong result* also counts tests that expect the behaviour of one simulator: an order of events that the language leaves open, a text format, two-state values.
  We looked at them for real defects and corrected most of those we found; a few rare ones are still open.
- *Source not accepted* is a gap in our language support, mostly SystemVerilog for verification: see [Features and limitations](features.md#status-and-limitations).
- *Error not reported*: a source with an error, which lvdsim accepts.
- *Not run*: tests of options, file formats or messages of the other tool, and disabled ones.

The complete lists of the tests that do not pass are in [`validation/expected`](../validation/expected).

## Correctness: large designs

[RTLMeter](https://github.com/verilator/rtlmeter) is the benchmark collection of the Verilator project. A test passes when its own check passes and the number of clock cycles is
the expected one. *Longest test* is the longest one that we ran to its end.

| Design | What it is | Tests passed | Longest test, clock cycles |
|---|---|---:|---:|
| BlackParrot | RISC-V multicore, 1 to 16 cores | 4 | 2,783,858 |
| Caliptra | root of trust | 4 | 299,402 |
| HammerBlade | manycore accelerator | 2 | 7,801,052 |
| HummingbirdV2 E203 | small RISC-V system | 5 | 23,034,498 |
| NVDLA | accelerator for neural networks | 1 | 2,400 |
| OpenPiton | manycore, 1 to 64 cores | 7 | 1,704,395 |
| OpenTitan | secure microcontroller | 3 | 865,727 |
| Servant (SERV, QERV) | bit-serial RISC-V | 6 | 115,529,887 |
| VeeR EH1, EH2, EL2 | RISC-V cores | 10 | 11,077,032 |
| Vortex | RISC-V GPU, smallest configuration | 1 | 40,897 |
| XiangShan | out-of-order RISC-V core | 3 | 10,389 |
| XuanTie C906, C910, E902, E906 | RISC-V cores | 4 | 9,816 |

Two more tests were stopped by our limits, not by an error: `VeeR-EH1:hiperf:cmark` after three hours and `XiangShan:mini-chisel3:hello` at 14.5 GB of memory. The remaining long tests of the collection, and the
largest configurations (for example OpenPiton with 256 cores), have not been run.

## Speed

> **Preliminary.** The times of lvdsim were taken while up to ten other simulations ran on the same computer, and *build* does not contain its analysis of the
> sources. They will be replaced by a measurement on an idle computer. Use them for the order of magnitude only.

Seconds to build the model and to run the shortest test (`hello`) of each design. For lvdsim, *build* is the elaboration, and the run contains the translation to machine
code, which happens while the simulation goes on.

| Design | Clock cycles | lvdsim build | run | Verilator build | run | Icarus build | run |
|---|---:|---:|---:|---:|---:|---:|---:|
| BlackParrot, 1 core | 5,481 | 26 | 17 | 74 | 0.2 | not accepted | |
| BlackParrot, 16 cores | 24,109 | 34 | 530 | 529 | 82 | not accepted | |
| Caliptra | 4,869 | 15 | 77 | 233 | 3.2 | not accepted | |
| HammerBlade 2x1 | 1,182 | 16 | 3.6 | 37 | 0.1 | not accepted | |
| HummingbirdV2 E203 | 5,080 | 2.2 | 1.5 | 29 | 0.1 | not accepted | |
| NVDLA | 2,400 | 57 | 34 | 874 | 2.5 | not accepted | |
| OpenPiton, 1 core | 4,753 | 5.9 | 3.7 | not accepted | | not accepted | |
| OpenPiton, 64 cores | 20,692 | 21 | 687 | not accepted | | not accepted | |
| Servant, QERV | 16,560 | 0.03 | 0.5 | 3.2 | under 0.1 | 0.1 | 0.6 |
| VeeR EH1 | 1,044 | 0.7 | 3.0 | 11 | under 0.1 | not accepted | |
| VeeR EH2 | 2,325 | 3.5 | 30 | 36 | 0.1 | not accepted | |
| VeeR EL2 | 2,229 | 2.9 | 9.6 | 15 | 0.1 | not accepted | |
| XiangShan, small configuration | 4,804 | 2.5 | 89 | 484 | 3.2 | not accepted | |
| XuanTie C906 | 3,325 | 4.4 | 3.6 | not accepted | | 4.8 | 149 |
| XuanTie C910 | 4,469 | 5.5 | 63 | 325 | 2.8 | 18 | 299 |
| XuanTie E902 | 5,392 | 1.5 | 2.5 | 20 | 0.1 | 1.5 | 3.5 |
| XuanTie E906 | 9,816 | 5.2 | 8.1 | 36 | 0.1 | 2.9 | 12 |

These tests are very short, which flatters lvdsim: in a longer one the time to build matters less and less, and Verilator wins clearly.

Speed of lvdsim in long tests, where building and translating no longer count:

| Test | Clock cycles | Seconds | Cycles per second |
|---|---:|---:|---:|
| `Servant:serv:dhry` | 115,529,887 | 510 | 227,000 |
| `HummingbirdV2-E203:default:cmark` | 1,052,628 | 220 | 4,800 |
| `HammerBlade:2x1:amoadd` | 7,801,052 | 1,761 | 4,400 |
| `OpenPiton:1x1:fib` | 1,704,395 | 433 | 3,900 |
| `VeeR-EH1:default:cmark` | 11,077,032 | 5,114 | 2,200 |
| `BlackParrot:1x1:dhry` | 2,783,858 | 6,273 | 440 |
| `OpenTitan:default:cmark` | 865,727 | 2,983 | 290 |
| `Caliptra:default:mlkem` | 299,402 | 4,270 | 70 |

## How to read the comparison

- **Not accepted** is about the versions used here, which are those of Debian 13 and not the newest ones, and about the sources as RTLMeter has them. It says nothing about the quality of the other
  simulator. The designs of RTLMeter were prepared for Verilator.
- Verilator simulates two-state values and arranges the evaluation of the design in advance; lvdsim and Icarus Verilog simulate four states and event by event. They do not do the same work.
- Verilator can use several threads for one simulation. Here it used one. lvdsim simulates with one thread too, and translates to machine code in others.
- lvdsim ran on Windows, the other two in the Linux subsystem (WSL 2) of the same computer, with their files on the Linux file system.

| | |
|---|---|
| Computer | AMD Ryzen Threadripper PRO 9965WX, 24 cores, Windows 11 |
| lvdsim | development version of 2026-12-31, kernel with LLVM 23 |
| Verilator | 5.032, `--timing -O3`, C++ compiled with `-O2` |
| Icarus Verilog | 12.0, `-g2012 -gno-assertions` |

## Repeat it

```sh
python validation/validate.py run                                 # every collection, short tests
python validation/validate.py run rtlmeter --long --resume        # the long tests: days
python validation/validate.py run rtlmeter -j 1                   # times on an idle computer ...
python validation/validate.py compare                             # ... and the other simulators
```

Found a result that looks wrong or unfair? [Open an issue](https://github.com/giorgiodelmondo/lvdSim/issues).
