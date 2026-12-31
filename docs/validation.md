# Validation with public test collections

The unit and regression tests of this project were written together with the simulator.
The validation runs tests which other people wrote, from pinned commits of public repositories, and compares the outcome with a stored list.
It is run by hand before a release, not at each build.

```sh
cmake --build --preset mingw-debug --target validate        # short tests of every collection
cmake --build --preset mingw-debug --target validate-long   # with the long ones; can be stopped and started again
```

Both targets call `validation/validate.py`, which can also be used directly:

```sh
python validation/validate.py fetch                       # only download the collections
python validation/validate.py run ivtest                  # one collection
python validation/validate.py run rtlmeter --filter VeeR  # some tests of a collection
python validation/validate.py run --long --resume         # go on after an interruption
python validation/validate.py run ghdl --update           # store the results as the expected ones
```

It needs Python 3 with PyYAML, git, and the kernel built in `kernel/nvc/build` (or the command in `LVDSIM_VALIDATION_NVC`).

## Where things are

| Path | Content |
|---|---|
| `validation/collections.txt` | repository, commit and folders of each collection |
| `validation/patches/NAME/` | our changes to a collection, applied after the download |
| `validation/expected/NAME.txt` | tests which are known not to pass; every other test has to |
| `validation/run_NAME.py` | how the tests of a collection are run and judged |
| `build/validation/src/` | the downloaded sources, never stored in this repository |
| `build/validation/work/NAME/NAME.txt` | outcome of every test of the last run |

A download is refused when the folder holds another commit or other patches: move the folder aside first.

## Collections

| Name | Content | How a test is judged |
|---|---|---|
| `ivtest` | Verilog and SystemVerilog tests of Icarus Verilog | its message, its gold file, or that an error is reported |
| `ghdl` | VHDL tests of GHDL, with the VESTS suite | its script, with `ghdl` replaced by a small program that calls this simulator |
| `verilator` | SystemVerilog tests of Verilator which are plain simulations | its message or its expected output |
| `vhdl-compliance` | one test bench for each feature that VHDL-2008 and VHDL-2019 added, run with VUnit | the checks of the test bench |
| `logikbench` | 250 designs for synthesis, half of them with a testbench | the message of the testbench; the others are elaborated and started |
| `rtlmeter` | 17 processors, accelerators and systems on chip | the check of the test and the number of clock cycles |

Verilator simulates with two states, so its tests run with `--init-zero`, which gives the value zero to variables without an initial value.
Some of them expect an order of events that the language does not define, or a text format that differs between simulators: they are in the list
of tests which do not pass and are not defects.

## Outcomes

| Outcome | Meaning |
|---|---|
| PASS | as the collection expects |
| WRONG | another result: a defect, or a test that expects the behaviour of one simulator |
| CRASH | the simulator stopped with an internal error |
| TIMEOUT | stopped at the limit of time or memory |
| REFUSES | a valid source was not accepted: a gap in the language support |
| ACCEPTS | an error in the source was not reported |
| SKIP | not for this simulator, or a long test without `--long` |

The command fails when an outcome is not the stored one, also when it is better: run it again with `--update` and review the change of the list.

## Long tests

A test of `rtlmeter` with more than 25,000 clock cycles is a long one.
Each result is kept in a file, so `--resume` skips what was already run with the same simulator.
`--memory` gives the memory that all tests may use together (three quarters of the computer by default) and `--limit` the seconds for one test.
A test that needs more memory than this is skipped with a note.

## Comparison with other simulators

```sh
python validation/validate.py compare --filter VeeR   # after `run rtlmeter`
```

This runs the `rtlmeter` tests which passed here with Verilator and Icarus Verilog too, and writes the time to build, the time to run and the
memory of each one to `build/validation/work/rtlmeter/compare.txt`.
The simulators are taken from the path (on Windows from the path of the default WSL distribution) or from the folders in
`LVDSIM_VALIDATION_VERILATOR` and `LVDSIM_VALIDATION_ICARUS`; one that is missing is left out.

| Cell | Meaning |
|---|---|
| two times and the memory | the test passed; with Verilator the number of clock cycles is the same as here |
| not accepted | the source was refused; the reason is in `compare/NAME/TOOL.build.log` |
| other result | it ended after another number of clock cycles |
| failed, too long, build stopped | an error status, or the limit of `--limit` seconds |

The times of this simulator are those of the last run of the validation: *build* is the analysis of the sources and the elaboration, *run* contains the
translation to machine code. For a fair comparison run the validation again with `-j 1`
on a computer which does nothing else.
The published results are in [Benchmarks and comparison](benchmarks.md).
