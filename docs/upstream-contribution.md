# Sending the lvdsim kernel patches to mainline NVC

This is a step by step guide for the person who will submit the patches to https://github.com/nickg/nvc. It assumes you
know a little git and nothing about how NVC takes contributions. Nothing has been pushed, no pull request has been opened
and nobody has been contacted: every step below is yours to do.

The ready made material is in `kernel/upstream/`: one folder per pull request (seventeen; **01, 02 and 03 have been sent** by the owner, PR numbers
not recorded yet; 04 to 09 were regrouped on 2026-11-14 from the former change sets 04 to 39, see `kernel/PATCHES.md`), each with a plain
`.patch` file and a `PR.md`
with the title and the text to paste, plus `README.md`, `series-order.txt` and `VERIFY.md` (the commands and results of the builds and tests).
There is no scratch repository with branches any more: you apply a patch to a fresh clone of NVC yourself (section 7).

## 1. State of upstream when this was prepared

The patches are made against upstream `master` `4e41ba45965e2bc203835ed6c7cc63575c9cac3d` ("Fix Verilog XOR/XNOR reduction for arguments > 64 bit",
2026-11-08). The base was not fetched from GitHub when the patches were rebuilt (the Windows git of this machine has no network); it is the
commit present in the local clone of the fork, which holds upstream master as of that day. An earlier read only check with
`git ls-remote https://github.com/nickg/nvc.git` (run in WSL, 2026-11-07) showed master moving from `386a23083` (the base of the lvdsim fork) through
`ad4242988` (VHPI), `3133c7ec4` (Verilog UDP `b` symbol) and `851dfd445` (user function call crash) to the current base; the latest release tag at that time was
`r1.23.1` (`fab54a9e96964b431050d837e163c22282a1df6c`). The four commits since `386a23083` touch code unrelated to the patches, and none of the changes
was fixed upstream in the meantime (each reproducer in the `PR.md` files was run on `4e41ba459` and fails there).

Since 2026-11-08 the lvdsim kernel is the branch `lvdsim` of the fork `giorgiodelmondo/nvc`, which is on this base and contains the three change sets as commits
(`kernel/PATCHES.md`); the single patch series `kernel/patches` is retired. Before you push, check again (section 10); if master has moved, rebase first.

**Update 2026-12-04: the base of the whole series is now upstream `master` `d12ca57dd04e0ba9662c9aaf55bbce2cdc212c85`** ("Add intrinsics for more
math functions"; `git ls-remote` in WSL on 2026-12-04 still showed it as master). The fork branch `lvdsim` merged it (`64bd9ebe0`) and is at
`9e4e99cc5` (the fix that is PR 11). 04 to 10 were rebased onto it (same code; 06 and 07 needed new context, see `kernel/upstream/README.md`),
11 was made against it, and 01 to 03 are unchanged: they apply to `d12ca57dd` alone without offsets. The text below that names `4e41ba459` or
`0b2837794` as the base describes the earlier state.

**Update 2026-12-25: the base is now upstream `master` `2e35844c90d3261b720031e616b53bd4820c36ba`** ("Fix data corruption in record conversion
function", 2026-12-13), merged into the fork as `6c7e96dd1`. 04 to 11 were regenerated on it (06, 08, 09 and 11 no longer applied), 01 to 03 are
unchanged and still apply. All 665280 allowed orders apply; all eleven pass `make check` on Linux (1187 unit checks, `run_regr` 1595 of 1595).

**Update 2026-12-25, second part: pull requests 12 to 17 are new and 05 is corrected.** The base stays `2e35844c9`. 12, 13 and 16 apply alone,
14 needs 12, 15 needs 12 and 14, 17 needs 03 and 07. 05 now converts the value of a hierarchical parameter to its declared type (test
`vhierparam1`); 01 to 04 and 06 to 11 are unchanged. All 26611200 orders of 01 to 16 with 01 to 11 completely before or after 12 to 16 give one
tree; 55 sets that mix 12 to 16 with chosen patches of 01 to 11 apply in every order; the full set of mixed orders was not checked. With 17, five
different orders of all seventeen were tried and give one tree. 14 corrects the expected value of the upstream test `rand2`, which relied on `int`
starting at -1.
`make check` on Linux: 17 on 03 and 07: 1561 regress tests, 1185 unit checks; all seventeen: 1614 regress tests, 1189 unit checks; 0 failed.

**Sent so far (checked on GitHub on 2026-12-25; all open; the first six had no comment or review):** 01 is #1747, 02 is #1748, 03 is #1749 (2026-11-08);
05 is #1759, 06 is #1760, 08 is #1761 (2026-11-14). 13 is #1806, 11 is #1807, 12 is #1808, 16 is #1809 (sent on 2026-12-25). On 2026-12-25 upstream master `2e35844c9`
was merged into the branches of #1759, #1760 and #1761, and #1759 got the correction of `vhierparam1`; each has the tree of its folder here. Where the text below says that only 01 to 03 have been sent, it is older.

## 2. What is in the folder

| Folder | What | retired lvdsim patches (mapped in `kernel/PATCHES.md`) | Tests |
|--------|------|------------------------------------|-------|
| `01-verilog-time-delay-timeformat` | `timescale` aware delays and `$time` (rounded to the nearest unit, ties up), new `$realtime`, `$timeformat` and `%t`, fix of the unit `s`; node layout change | 0007, 0015, 0016 | `vtimescale1`, `vtimescale2`, `vtimeformat1`; gold file `ivtest2` changes |
| `02-bug-fixes` | reheat of all top levels (`-e top glbl` then `-r`), `always @(*)` with procedural `assign` or real constant, hierarchical reference as `assign`/`force`/`release` target, non-blocking assignment after `deassign`, VHDL `string`/`open` generics for Verilog parameters, Verilog module lookup across libraries, shell `exit` waits for asynchronous work | 0006, 0008, 0009, 0010, 0011, 0012, 0013, 0014 | `vtops1`, `mixed_str1`, `mixed_open1`, `sens_assign1`, `href_lval1`, `nba_deassign1` |
| `03-interactive-mode` | shell waveform options, live waveform stream (two new source files), `-json` replies, `processes`, `step`, `breakpoint` | 0001 to 0005 | `json1`, `procs1`, `step1` |
| `04-verilog-timing` | `min:typ:max` timing check limits, part selects in specify, `$setuphold`/`$recrem`, edge events, limits in timescale units, rise/fall/turn-off delays on continuous assignments, `x`/`z` delays are zero; node layout change; **needs PR 1** | none (former change sets 15, 24, 25, 37) | `vspecmtm1`, `vsetuphold1`, `vassigndel1`, `vxdelay1` |
| `05-verilog-hierarchy` | hierarchical names through generate blocks, `defparam`, hierarchical task and function calls, single-item generate blocks; node layout change; independent | none (former 18, 19, 23, 27) | `vgenhref1`, `vdefparam1`, `vhiercall1`, `vgenitem1`, unit test `test_hiercall1` |
| `06-verilog-language` | twelve Verilog fixes and features found with FPGA vendor libraries (parser, gate arrays, specparams, `$realtobits`/`$bitstoreal`, `$isunknown`, `tri0`/`tri1`, time-zero net events, input ports, task outputs); node layout change; scheduling change at time zero; independent | none (former 16, 17, 20, 21, 22, 26, 28, 29, 31, 32, 33, 34) | twelve, `vemptyarg1` ... `vtaskout1` |
| `07-interactive-debugger` | shell: port modes, end of run, source debugger (JIT debug hook), changed array elements and Verilog memories in dumps, array elements/`deposit`/`readmem`, `restart`, coverage from the shell, `--cover-export --format=json`, `$stop`, `describe` of Verilog, time breakpoints set while stopped, Ctrl-C ending a run (also Windows Ctrl-Break); gold change `issue1362`, `issue1406`; **needs PR 3** | none (former 04 to 09, 11 to 14, 30, 35, 36, 40 and 41) | 25 regression tests, unit tests `test_debug1`, `test_debug2`, `test_force2` |
| `08-generic-overrides` | `-g` paths through generate statements and blocks, every match, `*` patterns, `--generic-default`; `-g` of a physical subtype; changed meaning of dotted `-g` paths; independent | none (former 10, 39) | `genpath1`, `genpath2`, `genphys1` |
| `09-sdf-annotation` | SDF back-annotation of VITAL generics and Verilog timing checks; **needs PR 1, 4, 5 and 8** | none (former 38) | `sdf1`, `vsdf1`, unit tests `test_values1`, `test_values2` |
| `10-shell-describe-locations` | shell `describe -location`: file, line and column of declarations, design unit and instantiation line of regions, a collapsed port reports its own port declaration; generics, constants and process variables by path; the block of a Verilog module instance gets the instance location; **needs PR 3 and 7** (applies and builds on 3 alone, its Verilog tests need the Verilog `describe` of 7) | none (change set 42, 2026-11-14) | `descloc1`, `descloc2`, `descloc3` |
| `11-verilog-short-circuit-store` | Verilog `\|\|`/`&&` of non-vector operands with the short-circuit temporary: cast the scalar result to `Vec4<1>` before the store (ill-typed MIR; since upstream `982b739f1` a crash in `irgen_get_slot()` with the Xilinx MMCM/PLL unisim models); a bug in upstream code, made against `d12ca57dd`; independent | none (change set 47, 2026-12-04) | `shortcircuit1` |
| `12-verilog-expressions` | shifts of values with x or z bits, signedness and width of expressions, only the selected arm of `?:` is evaluated; independent | none (change sets 50, 51, 54) | `vshiftx1`, `vsign1`, `vsign2`, `vcond1` |
| `13-verilog-edges-decrement` | `--` added one; `posedge` and `negedge` of a vector look at the least significant bit; independent | none (48, 49) | `vincdec1`, `vedge1` |
| `14-systemverilog-two-state` | two-state variables start from 0 and convert x and z to 0, members of packed structs, clear errors for unpacked structs and dynamic arrays; **needs PR 12** | none (52, 53, 55) | `vtwostate1`, `vstruct1`, `vstruct2`, `vunsup1`; `rand2` corrected |
| `15-systemverilog-ports` | `.name`, `.*`, default values of input ports, variables and `real` on output ports; **needs PR 12 and 14** | none (56, 57, 58) | `vport1`, `vport2`, `vreal2` |
| `16-verilog-always-comb` | sensitivity of `always_comb` and `always @*`, timing controls in `always_comb` rejected; independent | none (59, 61) | `vcomb1`, unit test `test_always1` |
| `17-shell-timed-force` | shell `force` with a list of times, `-repeat` and `-cancel`; changes between two runs act at the time the run reached; Verilog nets and real signals can be forced; can be split into its commits; **needs PR 3 and 7** | none (62 to 65) | `tclnow1`, `tclforce1`, `tclforce2`, `tclforce3`, unit test `test_force3` |

On 2026-11-14 the thirty-six change sets that were prepared as PRs 04 to 39 were merged into the six pull requests above, so that the
maintainer gets fewer, topic sized pull requests. Each `PR.md` keeps the motivation, changes, compatibility notes, tests and limitations of
the parts it contains, grouped by sub-topic, and says how it can be split again if the maintainer prefers smaller steps (07 lists its
thirteen parts in order). The former folders are in `D:/tmp/upstream-pre-regroup-20261114-120608/`; `kernel/PATCHES.md` maps old to new.
Their tests that are `shell` tests run on Linux only (`run_regr` skips them on Windows).

Compatibility points collected from the former texts and repeated in the new `PR.md` files: node layout changes (01, 04, 05, 06: `make
bootstrap`); changed gold files `issue1362`, `issue1406` (07); changed meaning of dotted `-g` paths (08); events at time zero on driven
Verilog nets (06); IEEE section numbers written from memory (04, 05, 06, 07, 09: check or drop them); and a suggestion to discuss the large
parts with the maintainer first (section 12).

**Which version of `02-bug-fixes.patch` was sent:** the folder holds the version of 2026-11-13, whose include hunk in `src/tcl/tcl-shell.c`
has two trailing context lines; the older version (`D:/tmp/lvdsim-s5/upstream-before/02-bug-fixes/02-bug-fixes.patch`) has three. Same
change otherwise. With the older version, 07 still applies after 02, but 02 does not apply after 07; if upstream merges 02 first nothing
has to be done, otherwise 02 needs a trivial rebase.

Patch 0017 of the rebased series (a MinGW only guard for `strndup` in `test/run_regr.c`) is a harness fix for the lvdsim Windows build and is not part of any pull request.

The three patches are independent: each applies to the base alone, and all three apply together in any of the six orders to the same tree (checked with
`git apply --check` and `git apply` one after the other; `series-order.txt`, `VERIFY.md`). To make that true:

* the test entries are inserted at three different places of `test/regress/testlist.txt` (after `timescale1`, after `deassign1`, after `cmdline23`, at least six
  unchanged lines apart), so the patches contain the `testlist.txt` change and no separate list is needed;
* `NEWS.md` is not touched by any patch (it is the file that conflicts most). If the maintainer asks for a NEWS line, add it yourself on top of "Unreleased changes";
* `src/tcl/tcl-shell.c` and `src/rt/model.c` are edited by both PR 2 and PR 3, in different functions (include list and `shell_cmd_exit()` against the new commands;
  `model_cycle()` against the new `model_step_cycle()`).

Moved between the pull requests compared with the task as first described: nothing needed to move (patch 0014, the shell `exit` fix, is in PR 2 because its hunks
do not overlap with PR 3). Dropped as already fixed upstream: nothing.

### Differences between the pull request patches and the retired `kernel/patches` series

The patches here were not byte for byte the retired lvdsim patches (the fork branch now contains the pull request versions, apart from the MinGW test harness note in `kernel/PATCHES.md`). The audit changed:

| Item | lvdsim patches | pull request patch | Why |
|------|----------------|--------------------|-----|
| NEWS.md | one entry per patch | none | see above |
| `testlist.txt` | entries appended at the end by every patch | entries at three places | no conflicts between the pull requests |
| `nba_deassign1` test (0012) | passed on the unfixed base (the check at 36 was itself the scheduled event that flushed the update) | records the time `q` rises with `always @(q)`, must be 35 | a regression test must fail before the fix; it does (`VERIFY.md`) |
| tests of 0009 | `mixed_str1` only | plus `mixed_open1` (an `open` generic, which the `mixed_str1` test does not cover) | every changed behaviour has a test that fails on the base |
| C comment in `format_time()` (0015) | cites section numbers of the IEEE 1800-2017 standard | no citation | the wording of the standard was not checked, so no section is cited |
| `src/rt/wave-live.[ch]` (0002) | `Copyright (C) 2026  lvdsim contributors` | `Copyright (C) 2026  Nick Gasson` and the same notice as the neighbouring files | see section 4: a decision for you |
| Long lines (0001, 0002) | five lines over 80 columns (`opt_set_int(OPT_DUMP_ARRAYS, ...)`, the `WV` macro comment, two `EmitVariableLengthValueChange` calls, one comment in `wave-live.h`) | wrapped | `contrib/STYLE.md` |
| Commit message | lvdsim log style, `Co-Authored-By` line | one suggested message per pull request in upstream style (wrapped at 72 columns), no `Co-Authored-By`/`Signed-off-by` | your decision on attribution (section 6) |

The fork branch and the pull request patches are the same changes (section 10 says how the branch follows upstream).
The fork and the pull request patches behave the same for `$time` (both round to the nearest unit of the module, ties up) and for `%t`.

### Style audit (contrib/STYLE.md)

The added lines of all C and header files of the three patches were checked with scripts (80 column limit, no tabs, no trailing whitespace, no `/* */` comments;
`git diff --check` is clean) and by reading the code (three space indent, braces, `snake_case`, helper macros such as `LOCAL` and `xmalloc`). The only line with
`/*` is a Tcl help string (`/uut/*`). No "lvdsim" wording and no Windows only assumption is in any patch; the word "Windows" appears only in the comment and the text
about the shell `exit` fix, where the bug is Windows specific. No change under `src/` adds a copyright line except the two new files of PR 3 (section 4).
The usage text of `nvc --help` and the manual were not updated for the shell options of PR 3 (`--format=live` and the use of `--wave`, `--gtkw`, ... with `-i`
and `--do`); do that if the maintainer wants the options documented.

## 3. Verification

`kernel/upstream/VERIFY.md` has the exact commands and the real results (WSL Debian, GCC, LLVM 19.1.7, out of tree build in a new directory per tree). In short:
each patch alone on the base, then the three together, with a full build, the unit tests and the whole regression suite (`make check`), the new tests by hand in
normal and reheat mode, the full `run_regr -r` for PR 2 and the combination, and each new test on the unpatched base with only the test files added.
Not run: the Windows (MSYS2) build of the pull request trees, the MSVC build, builds without `--enable-tcl`, `make check` with sanitizers, or any other LLVM version.

The next paragraphs use the former numbering (change sets 04 to 39, now merged into 04 to 09).

Patches 7 to 11 (2026-11-13): each built and tested on a fresh clone of `0b2837794` with only its prerequisites (`make check`, the new tests
with and without `-r`), all eleven together with `make check`, `run_regr` and `run_regr -r` (1541 of 1541), and 362 orders of the eleven patches
applied to one index, all giving the tree of the fork working tree (`VERIFY.md`, last section). The include hunk of `02-bug-fixes.patch` was
trimmed to two trailing context lines for this (same change).

Patch 12 (2026-11-14): all twelve together on a fresh clone of `0b2837794` (`make check`, `run_regr` and `run_regr -r` 1543 of 1543, unit tests
1179 checks), and 301 orders applied to one index, all giving the tree of the fork working tree (`VERIFY.md`, "2026-11-14, patch 12"). Not built:
the tree with only its prerequisites (it applies there).

Patches 15 to 22 (2026-11-14): each built and tested alone on a fresh clone of `0b2837794` (19 with 18): unit tests and the whole `run_regr`; all
twenty-two together with unit tests (1179 checks), `run_regr` and `run_regr -r` (1553 of 1553); 340 orders of the twenty-two applied to one index,
all giving the tree of the fork working tree (`VERIFY.md`, "2026-11-14, patches 15 to 22").

Patches 23 to 29 (2026-11-14, later): each built and tested alone on a fresh clone of `0b2837794` (24 with 01): unit tests and the whole
`run_regr`; all twenty-nine together with unit tests, `run_regr` and `run_regr -r`; 340 orders of the twenty-nine applied to one index, all
giving the tree of the fork working tree (`VERIFY.md`, "2026-11-14, patches 23 to 29"; the numbers are there).

Patches 30 to 39 (2026-11-14, night): each built and tested on a fresh clone of `0b2837794` with exactly its prerequisites: unit tests and the
whole `run_regr`; all thirty-nine together with unit tests (1182 checks), `run_regr` and `run_regr -r` (1571 of 1571); 340 orders of the
thirty-nine applied to one index, all giving the tree of the fork working tree (`VERIFY.md`, "2026-11-14, patches 30 to 39"). Building 36 on its
prerequisites showed that **12 needs 07 to compile** (it frees a member that 07 adds), so 13 and 36 need 07 as well.

Regrouped 04 to 09 (2026-11-14): each built and tested on a fresh clone of `0b2837794` with exactly its prerequisites (0 warnings, unit
tests and the whole `run_regr`, all passing: 1520, 1517, 1525, 1537, 1516, 1529 tests); all nine together with unit tests (1182 checks),
`run_regr` and `run_regr -r` (1571 of 1571); all 18144 dependency-respecting orders of the nine applied to one index, all giving the tree of
the fork working tree (`VERIFY.md`, "2026-11-14, regrouped patches 04 to 09").

Rebase onto `d12ca57dd` (2026-12-04): 04 to 10 regenerated as plain diffs from `d12ca57dd` plus exactly their prerequisites (11 was already
on it, 01 to 03 unchanged). Each applies there without offsets; all 665280 orders of the eleven that respect the dependencies apply and give
one tree, identical to the fork commit `9e4e99cc5` in 175 of the 180 files the patches touch (the other five hold only the fork-only change
sets 44 to 46); all eleven on a fresh clone of `d12ca57dd` (WSL Debian, GCC 14.2, LLVM 19.1.7): `make check` passes, unit tests 1184 checks,
`run_regr` 1588 of 1588 (`VERIFY.md`, "2026-12-04, rebase of 04 to 10 onto d12ca57dd").

PR 10 (2026-11-14): made from the fork working tree (change set 42) against `0b2837794` + 03; 01 to 09 unchanged. All 120960 orders of 01 to 10
that respect the dependencies applied to one index give one tree, identical to the fork working tree in all 179 files; fresh clones of
`0b2837794`: 03 + 07 + 10 builds with 0 warnings, unit tests (1179 checks) and the whole `run_regr` pass (1544 of 1544); 03 + 10 builds with 0
warnings and passes everything but the two Verilog tests (they need 07); all ten together: unit tests (1182 checks), `run_regr` and `run_regr -r`
1578 of 1578; Windows (MSYS2, `kernel/nvc/build`) `run_regr` 1492 ok, 86 skipped (`disabled on windows`), the two skipped new shell tests run by
hand and pass (`VERIFY.md`, "2026-11-14, pull request 10").

## 4. Copyright and licence

* NVC is GPL-3.0-or-later; everything here is yours to contribute under that licence. The lvdsim patches are GPL-3.0-or-later as well, so there is no licence conflict.
  Confirm that you are the author or have the right to submit each change.
* The maintainer writes in README.md ("Contributing"): "I will not accept patches that add new copyright owners under `src/`". Significant contributors are listed in
  `THANKS.md` instead. PRs 1 and 2 only edit existing files that already carry `Copyright (C) ... Nick Gasson`, so no header is touched or added. Do not add your name
  to a header in `src/`.
* If you want to be credited, add an entry to `THANKS.md` (an optional extra commit; ask first or let the maintainer decide).
* The commit author is the credit in git history; set your identity in the repository you commit from (section 7).
* New files: PR 3 adds `src/rt/wave-live.c` and `src/rt/wave-live.h`. In the lvdsim fork they start with `Copyright (C) 2026  lvdsim contributors`, which is
  exactly what the maintainer says he will not accept. In the PR 3 patch they carry the header of his neighbouring files (`//  Copyright (C) 2026  Nick Gasson`
  followed by the GPL-3-or-later notice) so that the patch does not name a new owner. **That is a decision between you, as the person who holds the rights to those
  files, and him**; it is not something this repository can decide or assume, and no assignment or licence text has been written. Ask in the issue (section 12) before
  sending PR 3, and change or drop the two files if he answers differently. The tests under `test/regress/` carry no header (existing Verilog tests have none).

## 5. Prerequisites

1. A GitHub account.
2. Fork `https://github.com/nickg/nvc` to your account (web: "Fork" button; CLI: `gh repo fork nickg/nvc --clone=false`).
3. Git installed, and your own identity configured **inside the repository you submit from**:
   `git config user.name "Your Real Name"` and `git config user.email you@your-real-address` (use the address tied to your GitHub
   account; GitHub can also give a noreply address).
4. Read, once: README.md section "Contributing", `contrib/STYLE.md`, `AGENTS.md` (also describes how the maintainer builds and tests).
5. A Linux or WSL build of NVC to rerun the tests (section 6). On Windows use MSYS2 as the lvdsim kernel build does.

## 6. What you must do yourself before submitting

1. **Read every diff.** You are responsible for what you send; the maintainer reviews it as yours.
2. **Run the tests yourself** on the final tree. In a Linux or WSL shell, in a clone of your fork with one patch applied (section 7):

   ```
   ./autogen.sh && mkdir build && cd build
   ../configure --enable-tcl && make -j"$(nproc)"
   make check QUICK=1                  # unit tests only
   bin/run_regr vtimescale1            # a single regression test
   bin/run_regr -r vtops1              # reheat mode (the vtops1 test of PR 2 is only exercised by -r)
   make check                          # everything, a few minutes
   ```

   `QUICK=1` makes `run_regr` return at once, so `make check QUICK=1` runs only the unit tests. After applying PR 1 a `make bootstrap` is needed (node layout change);
   when you switch between trees that differ in the node layout run `make clean-libs` first, otherwise tests fail with "serialised format digest".
   Note that `autogen.sh` uses `git rev-parse` and the build uses `.git/logs/HEAD`, so build inside a git clone, not in an unpacked archive.
3. **Decide about disclosure of AI assisted development.** State this plainly: these patches were developed with AI assistance (an AI coding assistant wrote and revised the code,
   tests and texts, directed by the lvdsim project; the code was built and tested on Linux and Windows). What was found about upstream policy: the words AI, LLM, Copilot,
   ChatGPT, other assistant names, "AI-assisted" and "machine generated" were searched for in `README.md`, `THANKS.md`, `AGENTS.md`, `contrib/`, `www/`, `.github/` and the other
   documents of the upstream tree at an earlier base (`851dfd445`; not repeated for `4e41ba459`). The only related file is `AGENTS.md` at the top of the repository: it
   contains instructions for AI coding agents working on NVC (how to build, test and keep edits minimal). It is not a contribution policy and says nothing about disclosure. The README
   states no AI policy. No commit message of the repository mentioned AI assistance. So there is no rule to follow and none to break; this is your decision. Options, none chosen for you:
   ask the maintainer in a short issue or email before the first pull request, or state it in the pull request text. Each `PR.md` contains the line `AI-DISCLOSURE: decide before submitting`:
   replace it with your statement or delete it. Whatever you decide, the human who submits takes responsibility for the contribution: its correctness, its licence and answering review.
4. Check that nobody else already fixed the same thing upstream (`git fetch upstream` and search the log, section 10).
5. Do not push the `lvdsim` branch of the fork to NVC upstream: only your own pull request branches.

## 7. Applying a patch and your identity

The patches carry no identity and no sign-off. For each pull request, in your clone of your fork:

```
git config user.name "Your Real Name"
git config user.email "you@your-real-address"
git checkout -b verilog-time 2e35844c9                  # or the current master of nickg/nvc, see section 10
git apply /path/to/lvdsim/kernel/upstream/01-verilog-time-delay-timeformat/01-verilog-time-delay-timeformat.patch
git add -A
git commit -s                                           # paste "Suggested commit message" of PR.md; -s adds Signed-off-by from your identity
```

Use `git apply --3way` or `patch -p1` if the base is newer. Do the same for `02-bug-fixes` (branch `bug-fixes`) and `03-interactive-mode` (branch `interactive-mode`), each started from the same
base: the patches do not depend on each other. Check the result with `git log --format='%h %an <%ae> %s' -1` and `git show --stat`. The disclosure line of `PR.md` is not in the commit message
unless you add it.

04 to 11 are made against `2e35844c9` plus their prerequisites: start the branch of 04 from master once PR 1 is merged (or from your PR 1 branch,
saying so in the description), 07 from master with PR 3, 10 from a branch holding 03 and 07, 09 from a branch holding 01, 04, 05 and 08. 05, 06,
08 and 11 start from master.

## 8. The order of the pull requests, and why

01 to 03 have been sent. Of the rest, 05, 06 and 08 are independent; 04 needs 01, 07 needs 03, 09 needs 01, 04, 05 and 08, 10 needs 03 and 07, 11 is independent. A suggested
order, by risk (rows 2, 1, 3 kept for the record):

| # | Folder | Lines (src/test) | Risk | Why here |
|---|--------|------------------|------|----------|
| 2 | `02-bug-fixes` | src +89 -23, test +222 | low to medium | small, separately explained fixes; item 4 touches the scheduler loop and item 6 is a design question |
| 1 | `01-verilog-time-delay-timeformat` | src +402 -9, test +183 -12 | medium | changes the output of existing designs (`$time`, `%t`, `ivtest2` gold file), node layout change, and carries the rounding question |
| 3 | `03-interactive-mode` | src +1163 -73, test +271 | highest | new features and two new source files; ask first (section 12) |
| 6 | `06-verilog-language` | src +572 -97, test +372 | low to medium | independent; twelve small parts, each with a test; the time-zero event change is the one to discuss (ask whether the maintainer prefers another model) |
| 5 | `05-verilog-hierarchy` | src +532 -53, test +248 | medium | independent; changes where hierarchical references are resolved, adds `defparam` and hierarchical calls (new use of `bind_external`); can be split |
| 8 | `08-generic-overrides` | src +184 -38, test +116 | low to medium | independent; changes which instances a dotted `-g` reaches; plain `-gNAME` unchanged |
| 4 | `04-verilog-timing` | src +195 -36, test +134 | low to medium (once PR 1 is in) | needs PR 1; `$setuphold`/`$recrem` now report violations, limits follow the timescale |
| 7 | `07-interactive-debugger` | src +3570 -212, test +1743 -15 | high (once PR 3 is in) | needs PR 3; large: JIT debug hook, `restart` (brings back a command upstream disabled), new commands; ask first, offer the listed series |
| 10 | `10-shell-describe-locations` | src +230 -4, test +268 | low (once PR 3 and 7 are in) | small; a new option of `describe`, replies without it unchanged; one elaboration line (location of a Verilog instance block) |
| 11 | `11-verilog-short-circuit-store` | src +3 -1, test +49 | low | a crash fix in upstream code, independent of all others; can be sent at any time, first if you like |
| 9 | `09-sdf-annotation` | src +1120 -101, test +379 | medium to high (once PR 1, 4, 5, 8 are in) | large; new option semantics for `--sdf`; ask first |

The maintainer has little review time: smaller, clearly correct changes first build trust. Open one pull request at a time or a few at a time. Because no patch touches `NEWS.md` and the test
lists are edited at different places, a merge of one does not make the next one conflict; after a merge you still do `git fetch upstream && git rebase upstream/master` on the others.
On `2e35844c9` the `testlist.txt` hunks of 07 (`tcl7`, `live2` after `issue1730`), 10 (after `issue590`) and 11 (at the end) are far enough
apart that every order applies; but new upstream tests appended after `issue1792` will conflict with 11 (and entries put after `issue1730`
with 07): rebase each branch onto master when its turn comes and keep both sides.

## 9. Submitting

### With GitHub (web and CLI)

```
# once: fork and add the fork as a remote
gh auth login
gh repo fork nickg/nvc --clone=false          # or press "Fork" on the web page
git remote add fork https://github.com/YOUR-USER/nvc.git

# per pull request (example: PR 1, branch verilog-time)
git push fork verilog-time
gh pr create --repo nickg/nvc --base master --head YOUR-USER:verilog-time \
    --title "Verilog: scale delays and \$time by the timescale, add \$realtime, \$timeformat and %t, fix the unit s" \
    --body-file pr-description.txt            # the text of the "Pull request description" section of PR.md
```

Without the CLI: push as above, open `https://github.com/YOUR-USER/nvc`, press "Compare and pull request" for the branch, check that the base is `nickg/nvc` `master`, paste the title and
the description from `PR.md`.

### By email (git send-email)

The README says patches may be sent as pull requests or with `git send-email` (https://git-send-email.io/ explains the one time setup of the SMTP server). The address the README gives for the
maintainer is `nick@nickg.me.uk` (the mailto link of "Reporting bugs" uses `nick+nvc@nickg.me.uk`; check README.md before you send).

```
git format-patch -1 -o /some/dir               # after the commit of section 7
git send-email --to=nick@nickg.me.uk --annotate /some/dir/0001-*.patch
```

Paste the motivation and the verification of `PR.md` into the cover text. Do not send the `.patch` files of `kernel/upstream/` directly: they have no author and no commit message.

## 10. Keeping the patches current while upstream moves

```
git fetch upstream                          # read only
git ls-remote upstream master               # compare with 2e35844c90d3261b720031e616b53bd4820c36ba (the base of the patches)
git checkout verilog-time
git rebase upstream/master                  # conflicts are most likely in test/regress/testlist.txt; keep both sides
# rebuild; after a node layout change in upstream or in PR 1: make clean-libs && make bootstrap
make check QUICK=1 && bin/run_regr <the new tests of this branch> && make check
git push --force-with-lease fork verilog-time    # only your own PR branch
```

How the lvdsim fork follows: the branch `lvdsim` is the source of truth for lvdsim builds (`kernel/PATCHES.md`). After upstream merges a change (or a release
contains it), rebase or merge the `lvdsim` branch of the fork on the new upstream commit; git drops the commit that is already upstream, and its row in
`kernel/PATCHES.md` gets the status `merged` and its folder in `kernel/upstream` is removed. If the maintainer asks for changes, the branch changes to the same code, so keep the fork behaviour and the
pull request in step, or document the difference as in the table of section 2.

### Rebuilding from the patches

Clone `https://github.com/nickg/nvc.git` (or your fork), check out `2e35844c9`, and apply `kernel/upstream/NN-*/*.patch` as in section 7. Each patch applies to the base plus exactly its prerequisites without offsets (`git apply -v`); on a newer commit
use `git apply --3way` and fix the context of `test/regress/testlist.txt` by hand if needed.

## 11. Likely reviewer questions and answers

| PR / item | Question | Answer |
|-----------|----------|--------|
| 1 | Why does `$time` round (ties up)? | `$time` is rounded to the nearest unit of the module's time unit and a tie rounds up: half a unit is added before the integer division, so 6.5 ns under a 1 ns unit gives 7 (`$realtime` keeps the fraction). The project owner decided this on 2026-11-07 on the evidence of a measurement: Vivado 2022.2 `xsim` gives, under `1ns/1ps`, 0.4 ns to 0, 0.5 to 1, 16.4 to 16, 16.5 to 17, 16.6 to 17, 17.5 to 18, and under `10ns/1ns` 1.5 units to 2, 1.6 to 2, 2.4 to 2, 4.1 to 4, 5.6 to 6 (the files and the command are in `kernel/upstream/01-verilog-time-delay-timeformat/PR.md`; NVC with the patch prints the same eleven lines). **The wording of the IEEE standard was not read, so do not say that the standard requires rounding and do not cite section numbers**; the claim is "matches the behaviour of the reference simulator xsim 2022.2 (measured), standard wording not checked". The PR keeps the question open. Truncating again is one line in `scale_time_function()` plus the expected values of `vtimescale1` and two lines of the `vtimeformat1` gold file. |
| 1 | Why divide in the parser and not in the VPI function? | The unit is a property of the `timescale` directive at the call site, known in the parser. `%t` and `vpi_get(vpiTimeUnit, call)` use the unit stored on the call node, which is why the node layout changes. |
| 1 | Why is the gold file `ivtest2` changed? | It printed `$time` in femtoseconds, which only matched the bug, and `%0t` of it in the raw count. |
| 1 | Why change the node layout? | `%t` needs the time unit of the module that contains the call and the precision of the design. They are stored in `I_IVAL` of `V_MODULE`, `V_INST_BODY` and `V_SYS_TCALL`. Libraries have to be rebuilt, which `make bootstrap` does. |
| 1 | Why a global `time_format` in `vpi-systf.c`? | `$timeformat` sets one global format for all later `%t` conversions (the wording of the standard was not checked). |
| 1 | Why 20 as the default minimum field width? | It is what the code implements for `%t` without a width and for `$timeformat` without arguments. That this matches the standard was not verified, so do not cite a section number; ask the maintainer to confirm the value. |
| 2.1 | Why a new testlist option and not a new test mode? | The CI already runs `run_regr -r` (reheat mode); `top=` only adds a second argument to `-e`. The test is only meaningful in reheat mode and passes in the normal mode with and without the fix. |
| 2.2 | Should a procedural `assign` be in the sensitivity list at all? | `always @(*)` is sensitive to everything read by the statement; the `assign` right hand side is read like in the other assignments. Real constants read nothing. |
| 2.3 | Why is a hierarchical reference not checked as a net? | `vlog_check_net_lvalue()` runs before elaboration, when the referenced object is unknown. If you want the check afterwards, `href_lval1` shows the cases that must pass. |
| 2.4 | Is `next_is_delta` the right place? Does this change VHDL? | Only when `nonblockq` was not empty (Verilog) and a heap still has entries after it ran. VHDL never fills that queue. The full regression suite passes. |
| 2.5 | Why only `integer` and `string`? | Only these map to Verilog parameters (an untyped parameter holding a packed string); other types still give the existing error. A non literal string expression is a fatal error: the value must be known at elaboration. |
| 2.6 | Why this lookup order? Why no test? | Library of the instantiating unit first, then the other loaded libraries, like a VHDL component without binding. `run_regr` has one work library, so there is no regression test; the reproducers are in `PR.md`. Tell me which order you prefer. |
| 2.7 | Why not fix the Windows exit handlers? | The deadlock is in the C runtime exit lock and not in NVC; draining the async queue first is what `fatal_exit()` already does. There is no test because it needs a compilation in flight. |
| 3 | Why JSON, and why not parse the text replies? | Parsing the human readable replies of a pipe is fragile. `-json` is opt-in and does not change the text replies. Tell me if you prefer other command names or a different reply format. |
| 7 (debugger) | Why not a hook in compiled code? | Compiled code has no per-line hook; adding one would cost in every simulation. With a line breakpoint the design runs in the interpreter; without one, compiled code is unchanged. |
| 7 (debugger) | Why copies of the IR with `J_DEBUG` markers, and not markers in the IR itself or a check in the interpreter loop? | Measured on a loop-heavy design, interpreter only, without any breakpoint: markers always in the IR made it 14 % slower, a per-instruction line test in the loop 17 %, a second instantiation of the loop 49 % (GCC no longer inlines the instruction helpers). The copies exist only while a hook is installed, so the normal IR and loop are unchanged (571 ms against 560 ms, about the spread of repeated runs). |
| 7 (debugger) | Why does the shell read commands inside the hook? | A stopped process cannot return to the scheduler without losing its frames. The hook keeps the C stack alive and the shell reads commands from it; `run` and `step` set a flag and return, so the frames are read in place (`stack`, `locals`). Tcl scripts use `-command` on the breakpoint or step. |
| 7 (debugger) | Why is `statereg` renumbered in `jit_do_dce`? | DCE renumbers registers; the debugger needs the register that holds a frame's context pointer after optimisation. |
| 3 | Why a new waveform format? | An FST file cannot be read before it is closed. The live stream is an append only text format. If you would rather make FST readable during the run (hierarchy written up front, `fstWriterFlushContext` after each `run`), drop item 2 of the patch (see section 12, draft B). |
| all | Does `make check` pass? | See `kernel/upstream/VERIFY.md` for the numbers per tree. |

## 12. Larger feature proposals: open an issue first

PR 3 is a set of new features, not bug fixes, and PR 2 contains one design choice (item 6, library lookup). The maintainer has limited time and may have other plans (for example his own scripting
interface); open an issue first and ask. Suggested texts follow; adapt and sign them yourself.

### Issue draft A: machine readable replies and run control in the interactive shell

> **Title:** Would you accept machine readable replies and `step`/`breakpoint`/`processes` commands in `nvc -i`?
>
> Hello, I am building a GUI front end for NVC (an open source waveform viewer and simulation control program). It never links NVC: it starts `nvc -i` as a child process and talks to the Tcl
> shell over stdin and stdout, and reads waveforms from files. To do this reliably I added a few things to the shell in a fork, and I would like to know whether you would accept them upstream.
>
> 1. A `-json` option on `run`, `find`, `examine` and `describe` that returns the result as one line JSON object with a version field, for example `run -json 10 ns` gives
>    `{"v":1,"now":10000000,"delta":0,"status":"paused"}`. Without the option nothing changes.
> 2. `processes [-json] [pattern]` which lists the processes with path, state (ready, delayed, waiting) and source file and line.
> 3. `step [-delta|-time]` which runs one delta cycle or one time step, and `breakpoint add|list|delete` for breakpoints on simulation time that `run` honours. This needs one new function in
>    `rt/model.c` (run one cycle).
> 4. `--wave[=file]`, `--format`, `--gtkw`, `--include`, `--exclude` for `nvc -i` and `nvc --do`, the same options as `nvc -r`, so that a waveform can be written from a shell session.
>
> There is a patch with regression tests (`tcl` tests in `test/regress`) against current master. Would you accept these, and if so in which form (one pull request or several, different command
> names, a different reply format)? If you prefer a different approach for any of them I would rather change my side than keep a fork. I can send the patch as a pull request or with `git send-email`.

### Issue draft B: a waveform stream that can be read while the simulation is running

> **Title:** Reading waveforms while a simulation is running (FST cannot be read before it is closed)
>
> Hello, my GUI needs to show waveforms while `nvc -i` is still running a session. An FST file written by `fstapi` cannot be read before it is closed because the hierarchy is written at the end,
> so I added a small append only text format (`--format=live`: header, hierarchy first, then `#time` and value lines, flushed after every `run`) and a reader in the GUI. I do not expect you to
> want my format in NVC. Questions: (1) is there an existing or planned way to read an FST file (or VCD) while it is written, for example a periodic flush of the hierarchy, (2) would you accept a
> change in `wave.c` that makes the FST output readable during the run (writing the hierarchy up front, calling `fstWriterFlushContext` after each `run`), which would remove the need for my
> format, and (3) if you do want an additional format, how should new source files and their copyright be handled given that you do not accept new copyright owners in `src/`? The code is in
> two new files `src/rt/wave-live.c` and `.h` (about 250 lines) plus a dispatch layer in `wave.c`.

(If the answer to the second question is yes, the useful upstream change is in `wave.c` only and the lvdsim reader changes to read FST incrementally; that is a design change of lvdsim, not a patch
to prepare today. In that case PR 3 is sent without the live stream: remove `src/rt/wave-live.[ch]`, the `Makemodule.am` line, and the `WV` dispatch from `wave.c`.)

### Issue draft C: module lookup across libraries (item 6 of PR 2)

> **Title:** Where should the elaborator look for Verilog modules instantiated from VHDL components and from other Verilog modules?
>
> A VHDL component bound to a Verilog module that lives in another library is reported as "ULIB.LEAF is not a VHDL design unit", and a Verilog module inside a library other than `work` looks for its
> children only in `work`. My patch looks in the library of the instantiating unit for the first, and in the other loaded libraries (`--map`) when the module is not found in the parent's library for
> the second. Is the lookup order acceptable, or should it follow the rules for VHDL (library clauses) or the SystemVerilog `uselib`/config rules? I can write the regression tests if you tell me how
> to get two libraries into `run_regr`.

## 13. After you send: answering review

* Reply on the pull request; push fixes to the same branch (`git commit --fixup` then `git rebase -i --autosquash upstream/master`, and `git push --force-with-lease fork <branch>`). The maintainer
  prefers a clean history of one topic per commit; if he asks for PR 1 or PR 2 to be split, the items are independent and the lvdsim patch numbers in section 2 show the natural split.
* If he asks for a different design, change the code in the branch and tell us in the lvdsim repository: the lvdsim patch should get the same change or be dropped when upstream merges.
* If he rejects a patch, mark the row in `kernel/PATCHES.md` as `rejected-keep-local` and keep the commit on the `lvdsim` branch.
* Be patient: he says himself that reviewing is a spare time activity.

## 14. One page checklist

- [ ] Account, fork of `nickg/nvc`, `gh auth login` done
- [ ] Read README "Contributing", `contrib/STYLE.md`, `AGENTS.md`
- [ ] `git ls-remote https://github.com/nickg/nvc.git master` compared with `2e35844c90d3261b720031e616b53bd4820c36ba` (the base of the patches); if different: fetch and rebase
- [ ] Decided about AI disclosure (ask the maintainer, or state it in the PR text); line `AI-DISCLOSURE: decide before submitting` replaced or removed in every `PR.md` text you paste
- [ ] Identity set in the repository you commit from; `git log --format='%an <%ae>' -1` shows your name
- [ ] Decided about the header of `src/rt/wave-live.[ch]` (section 4) before PR 3
- [ ] Fill in the PR numbers of 01, 02, 03 (`#TBD-01`, `#TBD-02`, `#TBD-03` in the `PR.md` texts and `kernel/PATCHES.md`); check which version of `02-bug-fixes.patch` was sent (section 2)
- [ ] PR 4 only after PR 1, PR 7 only after PR 3, PR 10 after PR 7, PR 9 last (after 1, 4, 5 and 8); replace the `#TBD-NN` placeholders with the real links
- [ ] Every diff read by you; Linux build and `make check` run by you on the final branch
- [ ] PR 1: `make bootstrap` after applying; rounding question of `$time` kept in the description
- [ ] Issues A, B, C posted before PR 3 and before item 6 of PR 2 (nothing opened as a PR until answered)
- [ ] After merge: mark rows `merged` in `kernel/PATCHES.md`, rebase the fork's `lvdsim` branch
