# Benchmarks and comparison

What lvdsim does with tests and designs that other people wrote, and how it compares with two other open source simulators,
[Verilator](https://github.com/verilator/verilator) and [Icarus Verilog](https://github.com/steveicarus/iverilog).
All of it can be repeated: the sources are public, their commits are pinned, and one command runs them ([Validation](validation.md)).

Measured on 2027-01-01: the test collections with the development version after 0.7.2, the speed with the one before it, and the large designs with both.

## In short

- All 17 processors, accelerators and systems on chip of RTLMeter simulate correctly, up to 64 cores, with the number of clock cycles that
  the benchmark expects.
- 9800 tests of the collections of Icarus Verilog, Verilator, GHDL, VHDL Compliance-Tests and LogikBench pass. About 1700 do not; the table below says why.
- **Verilator runs a finished model far faster than lvdsim**, 4 to 37 times in our long tests. It needs longer to build it, so a short test is often over sooner here. For
  long runs of clocked, synthesisable Verilog, use Verilator.
- lvdsim covers other needs: VHDL and mixed designs, four-state values, delays and timing, a debugger and live waveforms.

## Correctness: public test collections

| Collection | Pass | Wrong result | Source not accepted | Error not reported | Stopped | Not run |
|---|---:|---:|---:|---:|---:|---:|
| Icarus Verilog (`ivtest`) | 3602 | 163 | 278 | 293 | 1 | 352 |
| Verilator (`test_regress`, plain simulations) | 1272 | 99 | 699 | | 1 | 2830 |
| GHDL, with the VESTS suite | 4586 | 18 | 91 | 83 | | 200 |
| VHDL Compliance-Tests (VHDL-2008 and 2019) | 143 | 5 | 6 | | | |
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
| BlackParrot | RISC-V multicore, 1 to 16 cores | 5 | 2,783,858 |
| Caliptra | root of trust | 5 | 299,402 |
| HammerBlade | manycore accelerator | 2 | 7,801,052 |
| HummingbirdV2 E203 | small RISC-V system | 6 | 23,034,498 |
| NVDLA | accelerator for neural networks | 6 | 157,951 |
| OpenPiton | manycore, 1 to 64 cores | 10 | 1,704,395 |
| OpenTitan | secure microcontroller | 5 | 865,727 |
| Servant (SERV, QERV) | bit-serial RISC-V | 8 | 122,144,087 |
| VeeR EH1, EH2, EL2 | RISC-V cores | 45 | 11,338,857 |
| Vortex | RISC-V GPU, two small configurations | 4 | 4,186,488 |
| XiangShan | out-of-order RISC-V core | 7 | 352,165 |
| XuanTie C906, C910, E902, E906 | RISC-V cores | 12 | 55,492,725 |

Not passed: `HammerBlade:16x8`, whose model has one memory of 2,147,483,648 bits, more than the largest object that lvdsim supports (805,306,368 bits). `OpenPiton:16x16:fib`, with 256 cores, was stopped by
our limit of 40 minutes. The largest configurations of some designs have not been run.

## Speed

One simulation at a time, in the night of 2027-01-01. The short tests ran twice with lvdsim and the table has the second pass. Most run times of the two passes differ by less than 10%, a few by up to 26%.
Some desktop programs were running too; with lvdsim, the load of the whole computer, averaged over ten minutes, stayed below 15%.

Seconds to build the model and to run the shortest test (`hello`) of each design. For lvdsim, *build* is the analysis of the sources and the elaboration, and the run contains the translation to machine
code, which happens while the simulation goes on.

| Design | Clock cycles | lvdsim build | run | Verilator build | run | Icarus build | run |
|---|---:|---:|---:|---:|---:|---:|---:|
| BlackParrot, 1 core | 5,481 | 13 | 7.8 | 31 | 0.2 | not accepted | |
| BlackParrot, 16 cores | 24,109 | 22 | 245 | 386 | 48 | not accepted | |
| Caliptra | 4,869 | 8.1 | 46 | 163 | 2.6 | not accepted | |
| HammerBlade 2x1 | 1,182 | 5.4 | 1.4 | 24 | 0.1 | not accepted | |
| HummingbirdV2 E203 | 5,080 | 1.7 | 0.9 | 19 | under 0.1 | not accepted | |
| NVDLA | 2,400 | 9.4 | 6.4 | 686 | 2.5 | not accepted | |
| OpenPiton, 1 core | 4,753 | 2.0 | 1.4 | not accepted |  | not accepted | |
| OpenPiton, 64 cores | 20,692 | 14 | 335 | not accepted |  | not accepted | |
| OpenTitan | 103,025 | 16 | 62 | 107 | 16 | not accepted | |
| Servant, SERV | 53,738 | 0.1 | 0.5 | 3.3 | under 0.1 | 0.2 | 0.6 |
| Servant, QERV | 16,560 | 0.1 | 0.3 | 3.3 | under 0.1 | 0.2 | 0.6 |
| VeeR EH1 | 1,044 | 0.4 | 1.5 | 10 | under 0.1 | not accepted | |
| VeeR EH2 | 2,325 | 2.0 | 15 | 32 | 0.1 | not accepted | |
| VeeR EL2 | 2,229 | 1.3 | 4.5 | 15 | 0.1 | not accepted | |
| Vortex, smallest configuration | 40,897 | 2.4 | 6.8 | not accepted |  | not accepted | |
| XiangShan, small configuration | 4,804 | 6.4 | 47 | 404 | 1.6 | not accepted | |
| XuanTie C906 | 3,325 | 2.1 | 1.7 | not accepted |  | 3.2 | 105 |
| XuanTie C910 | 4,469 | 4.4 | 16 | 197 | 2.5 | 16 | 173 |
| XuanTie E902 | 5,392 | 1.2 | 1.6 | 12 | under 0.1 | 1.0 | 2.1 |
| XuanTie E906 | 9,816 | 2.2 | 3.5 | 22 | 0.1 | 2.3 | 6.8 |

These tests are very short, which flatters lvdsim: in a longer one the time to build matters less and less, and Verilator wins clearly.

Long tests, without the time to build. Here Verilator is between 4 and 37 times faster:

| Test | Clock cycles | lvdsim, seconds | lvdsim, cycles per second | Verilator, seconds | Icarus, seconds |
|---|---:|---:|---:|---:|---:|
| `Servant:serv:dhry` | 115,529,887 | 327 | 354,000 | 18 | 1,197 |
| `OpenPiton:1x1:fib` | 1,704,395 | 198 | 8,600 | not accepted | not accepted |
| `HammerBlade:2x1:amoadd` | 7,801,052 | 953 | 8,180 | 80 | not accepted |
| `HummingbirdV2-E203:default:cmark` | 1,052,628 | 136 | 7,720 | 14 | not accepted |
| `VeeR-EH1:default:cmark` | 11,077,032 | 2,032 | 5,450 | 54 | not accepted |
| `BlackParrot:1x1:dhry` | 2,783,858 | 1,702 | 1,640 | 155 | not accepted |
| `OpenTitan:default:cmark` | 865,727 | 572 | 1,510 | 143 | not accepted |
| `Caliptra:default:mlkem` | 299,402 | 1,604 | 190 | 160 | not accepted |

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
