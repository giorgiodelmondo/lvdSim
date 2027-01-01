# Command-set compatibility

lvdsim accepts the command names and option spellings of the common commercial simulators for the everyday flow, translates them to
`nvc`, and leaves the rest alone. Nothing here is copied from any vendor; the behaviour comes from what scripts
rely on. Status values: **native** (NVC does it as is), **wrapped** (translated), **accepted** (parsed, no
effect), **unsupported** (clear error or warning), **fork** (uses a change of our kernel fork), **fork-needed** (not possible
until the kernel is changed).

## Tools

One binary, `lvdsim-cli`, behaves as `vlib`, `vmap`, `vdir`, `vdel`, `vcom`, `vlog`, `vopt` or `vsim` depending on the name it is
started with. The build copies it under those names next to itself; `lvdsim-cli vcom ...` also works.
Unknown options produce a warning and are skipped. `-strict` (or `LVDSIM_STRICT=1`) makes them errors.

Options that are known but change nothing here are accepted; **one warning per run lists those that were given**
(`accepted without effect: -t -suppress`), also with `-strict`. Options that ask for what happens anyway (no banner, all signals
visible, no optimisation step) are silent. The tables below call the first kind "no effect" and the second "already so".

| Option of every tool | Status |
|--------|--------|
| `-version`, `--version` | the lvdsim version, then the version line of the nvc that would be used (or that none was found); exit 0. Also `lvdsim-cli --version` |
| `-help`, `--help` | usage and the options of the tool, made from the same tables that translate them; exit 0 |

### Environment

| Variable | Meaning |
|----------|---------|
| `LVDSIM_NVC` | nvc executable. Default: `nvc/bin/nvc[.exe]` inside the installation (next to the tool or one directory up), then next to the tool, then `PATH`. |
| `LVDSIM_NVC_LIBDIR` | extra library directory for nvc (`-L`); for a build tree use `<build>/lib`. Default for a packaged nvc: `nvc/lib` of the installation. |
| `LVDSIM_WAVE_MEMORY` | GUI: megabytes of waveform data kept in memory before the rest goes to temporary files (default 2048) |
| `LVDSIM_NVC_OPTS` | extra global nvc options, split at spaces, for example `-M 256m` when nvc stops with "memory exhausted while creating unit" (its hint names the nvc option `-M`, which is set here, not on `vcom`/`vsim`). Without `-M` here, lvdsim passes `-M 128m` (nvc's own default, 16 MB, is too small for Xilinx `unisim_VCOMP` and for elaborating medium designs). |
| `LVDSIM_NVC_DLLDIR` | directory with the DLLs nvc needs, put in front of `PATH` (MSYS2: `C:/msys64/mingw64/bin`). Default for a packaged nvc: `nvc/bin`. |
| `LVDSIM_TCL_DIR` | directory containing `lvdcompat.tcl`. Default: next to the tool, then the source tree. |
| `LVDSIM_STD` | default VHDL standard for `vcom`: `93`, `2000`, `2002`, `2008` or `2019` (also `1993`, `00`, `02`, `08`, `19`). Default `2008`. `87` is taken as `93` with a warning; any other value is an error of the commands that use it, a `vcom` with an edition option does not. `vsim` uses the standard the design was compiled with, unless this is set. |
| `LVDSIM_STRICT` | if set, unsupported options are errors. |
| `LVDSIM_INI` | lvdsim.ini to read and write. Default `./lvdsim.ini`. |

### Libraries

A library is a directory. A name resolves through the `[Library]` section of `lvdsim.ini`, otherwise to a
directory of that name in the current directory. `vlib` creates the directory and the marker file NVC expects.
`vmap name path` records a mapping, `vmap name` shows it, `vmap` lists all. `-work lib` selects the library to
compile into (default `work`). `vcom` and `vlog` create the library given with `-work` if it does not exist; a missing `work`
is an error that names the fix (`vlib work`). The libraries of `lvdsim.ini` and the directories in the current one are
visible to VHDL `library` clauses without an option. Verilog modules, and the default binding of components, use only the work library and those given with `-L lib`.

### vlib, vmap, vdir, vdel

| Option | Status |
|--------|--------|
| `<name>...` | wrapped: creates `<name>/` with the NVC marker |
| `-type directory`, `-unix`, `-dos`, `-short` | already so |
| vmap `-del <name>...` | wrapped: removes the mappings from `lvdsim.ini` (comments and other entries stay); a name that is not mapped gives a warning and exit 0 |
| vmap `-c`, `-inifile` | no effect (`LVDSIM_INI` chooses the file) |

| vdir `[-lib lib]`, `vdir lib` | wrapped (`nvc --list`): the units of a library with their kind, one per line. Single units cannot be chosen; `-l`, `-r` have no effect |
| vdel `[-lib lib] -all` | wrapped: deletes the library directory; the mapping in `lvdsim.ini` stays. Refused, with nothing deleted, unless the directory has nvc's marker file and holds only files nvc wrote |
| vdel `unit` | unsupported, error: nvc keeps an index of the library and calls it corrupt when the file of a unit is missing |

### vcom

| Option | Status |
|--------|--------|
| `-work lib`, `-work=lib`, `-L lib` | wrapped (`--work`, `--map`) |
| `-93`, `-2000`, `-2002`, `-2008`, `-2019`, also `-1993`, `-00`, `-02`, `-08`, `-19` | wrapped (`--std`); the last one wins |
| `-87`, `-1987` | wrapped as `-93` with a warning (none when a later option chooses another edition) |
| any other number (`-1995`) | warning that lists the editions, ignored (error with `-strict`) |
| `-f file` | wrapped: words of the file are inserted, `//` and `#` comments, quotes group, nests |
| `-explicit` | wrapped (`--relaxed`: ambiguous operators resolve to the explicit declaration, needed by older Xilinx unisim files) |
| `-check_synthesis` | wrapped (`--check-synthesis`): warnings about common synthesis mistakes such as an incomplete sensitivity list |
| `-lvdpsl` | extension (`--psl`): PSL directives in comments (`-- psl assert ...`) are read; VHDL-2008 PSL statements need no option |
| `-l file` | wrapped: everything that is printed also goes to the file |
| `+notimingchecks` | accepted with a note: timing checks are switched off with `vsim +notimingchecks` |
| `-quiet -novopt -nologo -noaccel x`, `+acc*` | already so |
| `-nocheck -lint -pedanticerrors -suppress n -nowarn n -stats -stats=* -vopt -O0..-O5`, `+nowarn*` | no effect |
| `+cover`, `+cover=<letters>` | accepted with a note: nvc selects coverage when the design is elaborated, so nothing is recorded at compile time and no per-library setting is kept; the note names the equivalent `vsim -coverage -lvdcover <letters>` |
| anything else | warning (error with `-strict`) |

The default standard is VHDL-2008 (other simulators default to 2002; use `-2002` or `LVDSIM_STD=02`). `vsim` takes the standard
from the first VHDL unit of the design. Units of 1993, 2000 and 2002 can use units compiled with the same or an older one of these three;
otherwise all VHDL units of a design must be compiled with the same standard, so compile an older library again with `-2008` to use it
from VHDL-2008.

### vlog

| Option | Status |
|--------|--------|
| `-work`, `-L`, `-f` | as vcom |
| `-sv` | wrapped (`--keywords=1800-2017`) |
| `+define+A=1+B` | wrapped (`-D A=1 -D B`) |
| `+incdir+d1+d2` | wrapped (`-I d1 -I d2`) |
| `-permissive` | wrapped (`--relaxed`): a port without a net type under `` `default_nettype none `` gives a warning and not an error |
| `-nosva` | wrapped (`nvc -a --no-assertions`): the concurrent assertions of the files are left out; needs the fork. Without it they are checked, and one warning per file gives the number of those that are not supported |
| `-mfcu` | wrapped (`--single-unit`): the files of one call are one compilation unit, macros and declarations outside modules of one file are known in the next |
| `-l file`, `+notimingchecks` | as vcom |
| `-quiet -novopt -nologo -sfcu`, `+acc*` | already so |
| `-incr -lint -pedanticerrors -timescale x -suppress n -nowarn n -stats -stats=* -vopt -v2k5 -O0..-O5`, `+nowarn*`, `+nospecify` | no effect |
| `+cover`, `+cover=<letters>` | as vcom |
| `-y dir`, `-v file` | unsupported |

How much Verilog and SystemVerilog is accepted is up to the NVC build (experimental upstream).

### vopt

There is no optimisation step. `vopt` exists so that scripts and Makefiles with one run unchanged.

| Option | Status |
|--------|--------|
| `vopt [lib.]top [[lib.]unit ...] -o name` | wrapped: `name` is recorded in the section `[Optimized]` of `lvdsim.ini`, with the design units and the options `-L`, `-g`, `-G`. `vsim name` then means `vsim <options> <design units>`. A name is looked up before a design unit of the same name, in any case; with a library in front (`other.name`, `-lib other`) only when the name was made for that library, which is `-work` or else the library of the first design unit |
| `vopt top` without `-o` | nothing to do, status 0 |
| `-work lib`, `-L lib`, `-g...`, `-G...`, `-l file` | wrapped, as for vsim |
| `+acc*`, `-quiet`, `-nologo`, `-debug` | already so |
| no design unit, a library that does not exist | error. That the unit itself exists is checked by `vsim` |

### vsim

With `-c` or `-batch` vsim runs in batch mode. Without it vsim opens the GUI (`lvdsim-gui`, which must be next to the tools or named by `LVDSIM_GUI`) and keeps the simulator as a child process; the same options apply.

| Option | Status |
|--------|--------|
| `[lib.]top` | wrapped: elaborate `top` from that library. `(arch)` is ignored with a warning. A name made with `vopt -o` stands for its design |
| no design unit | with `-c -do script` the script runs without a design and loads one with `vsim` (see "vsim in a script" below); otherwise an error |
| `[lib.]top [lib.]unit ...` | wrapped: several design units are elaborated together as top levels (`nvc -e top unit`), e.g. `vsim work.top work.glbl` for designs that use Xilinx Verilog models. All units must be in one library; the first one is the root of the signal paths (`/clk`); the shell cannot see the signals of the later units (`/glbl/GSR`), but the models that read them work. Needs the fork (patch 0006); see `docs/verilog-coverage.md` |
| `-c`, `-batch` | wrapped: batch mode |
| `-do "cmds"` or `-do file` | wrapped: a string is written to a temporary script; scripts run after `lvdcompat.tcl` |
| several `-do` | wrapped: all of them run, in the order given, in batch mode and in the GUI, as if one script ran them with `do`: they share variables, and `quit`, `abort` or an error in one ends the rest. An `onbreak` or `onerror` set in one does not hold for the next |
| no `-do` | wrapped: interactive `nvc -i` shell |
| `-view [name=]file` | wrapped: shows a finished waveform in the GUI, without a simulation. FST and VCD (told apart by their contents); repeatable, the files after the first are datasets, with `name` or one made of the file name; `-do` runs a script of `add wave` and similar commands on it. No library is needed. An error together with `-c` or a design unit |
| `-lib lib` (also `-work lib`), `-L lib` | wrapped |
| `-g<name>=<value>`, `-G<name>=<value>` (also `-g name=value`) | wrapped, also in the GUI (see "Generic overrides" below): a plain `-gNAME` becomes `nvc -e --generic-default=*.NAME=...` (every instance without a generic-map value, and the top level), a plain `-GNAME` becomes `-g*.NAME=...` (every instance), a name with a path becomes `-g<path>.NAME=...` (that instance); needs the fork (change set 10). For the same name `-G` wins over `-g`, otherwise the last one wins. Hierarchical names `/top/inst/NAME` or `inst/NAME` become `inst.NAME`, generate iterations included (`/tb/gen(1)/u/NAME` becomes `gen(1).u.NAME`). Values: integers, reals, enumeration literals, `x"A5"` as nvc reads them; `"text"` loses its outer quotes (`""` inside is one quote); based integers `16#FF#` are converted to decimal. A malformed override is an error, a value of the wrong type fails the elaboration |
| `-wlf file` | wrapped: waveform written as `file.fst` (`.wlf` is replaced); needs the fork |
| `-lvdwave file` | extension: waveform file written exactly as named; needs the fork |
| `-gui` or no `-c` | wrapped: opens the GUI; `-do` becomes a startup script, waveform file options are ignored (the GUI records a live stream) |
| `-lvdlive file` | extension: write the live waveform stream (`--format=live`) in batch mode; needs the fork |
| `-lvdarrays` | extension: put arrays of composite elements (memories, arrays of integers) into the waveform (`nvc --dump-arrays`), for the history in the Memory window; the GUI adds it when Simulation > Record memories is on, and then leaves out arrays of more than 65536 elements (see `-lvdarraylimit`). Warning without a waveform option in batch mode |
| `-lvdarraylimit <n>` | extension: with `-lvdarrays`, arrays of more than n elements stay out of the waveform (`nvc --dump-arrays=n`). Default: no limit in batch mode, 65536 in the GUI, where every word is a signal of its own |
| `-lvdlog all\|none` | extension: which signals are recorded when the simulation starts. `none`: nothing until `log`, `add log`, `add wave`, `add list` or `add mem` ask for it (`nvc --log=none`, needs a kernel with the `log` command; an older nvc ends with an error on the option). `all`: every signal, the default in batch mode. The GUI decides by Simulation > Record all signals unless this option is given; see "Which signals are recorded" below. Warning for `none` without a waveform option in batch mode |
| `-coverage` | wrapped: `nvc -e --cover=statement,branch,expression,toggle,fsm-state,functional --cover-file=<top>.ncdb ...`; the database is named after the first top level in lower case and written in the working directory. Also in the GUI: Simulation > Collect coverage adds `-coverage` and the GUI shares this translation. Read, merge and report databases with the GUI (File > Open coverage) or `nvc --cover-export`/`--cover-report`. The shell (`-do`, `-c`, the GUI) writes the run-time counts when it ends and on `coverage save`. The GUI gives nvc the absolute name, and uses its data folder when the working directory is not writable. nvc instruments VHDL only: Verilog modules have no coverage |
| `-lvdcover kinds` | extension: with `-coverage`, the kinds to collect: words `statement branch expression toggle fsm-state functional` (also `fsm`, `all`), comma separated, or letters `s b c`/`e f t` as in `sbt`. Unknown words are ignored; nothing known left gives a warning and every kind. Warning without `-coverage` |
| `-lvdcoverfile file` | extension: with `-coverage`, the database file instead of `<top>.ncdb` (`--cover-file`). Warning without `-coverage` |
| `-sdfmin [<instance>=]<file>`, `-sdftyp ...`, `-sdfmax ...` | wrapped: `nvc -e --sdf=min=[<instance>=]<file>` (`typ=`, `max=`), in the order given, several allowed; needs the fork (change set 38, `kernel/upstream/38-sdf-annotation`). The instance is a path such as `/tb/dut` or `dut` (the top-level name may be included); the cell instances of the file are relative to it. `.sdf` and `.sdo` files. VHDL: VITAL timing generics (`IOPATH`, `PORT`, `INTERCONNECT` and the timing checks); Verilog: timing check limits only, module path delays are not annotated yet (warning). See [sdf.md](sdf.md) |
| `-sv_lib file` | wrapped (`nvc --dpi-lib=file`): loads a shared library with the C functions that the design imports with `import "DPI-C"`; `.dll` or `.so` can be left out, several allowed. A file that is not found, or an imported function that no library has, ends the simulation before it starts; needs the fork (change set 325). See "C functions" below |
| `-sv_root dir` | wrapped: directory of the `-sv_lib` files that are given without a full path |
| `-pli -foreign` (and their argument) | unsupported, warning |
| `+notimingchecks` | wrapped (`nvc -e --no-timing-checks`): Verilog `specify` timing checks are off and the VITAL generic `TimingChecksOn` is false |
| `+nospecify` | wrapped (`nvc -e --no-specify`): the delays and the timing checks of Verilog `specify` blocks are off; includes `+notimingchecks` |
| `-lvdnounique` | extension (`nvc -e --no-unique-checks`): no reports about violations of `unique`, `unique0` and `priority`; needs the fork |
| `-nosva` | wrapped (`nvc -e --no-assertions`): the concurrent assertions of the design are not checked, and there is no warning about those that are not supported |
| `-l file` | wrapped in batch mode: everything that is printed (lvdsim's own messages, nvc, the script) also goes to the file; with it, standard error of nvc is merged into standard output. A file that cannot be written is an error. In the GUI a warning |
| `-quiet -novopt -vopt -voptargs=* -voptargs x -nolog -nowlf`, `+acc`, `+acc=*`, `+access`, `+access+*` | already so |
| `-t x -sv_seed n -msgmode x -title x -onfinish x -assertdebug -wlfdeleteonquit -displaymsgmode x -suppress n -stats -stats=*`, `+nowarn*` | no effect |
| `+cover`, `+cover=*`, `+delay_mode_path`, `+delay_mode_distributed`, `+delay_mode_unit`, `+delay_mode_zero`, `+mindelays`, `+typdelays`, `+maxdelays`, `+transport_int_delays`, `+transport_path_delays`, `+pulse_e/*`, `+pulse_r/*`, `+pulse_int_e/*`, `+pulse_int_r/*`, `+sdf_verbose`, `+sdf_nocheck_celltype`, `+nosdferror`, `+nosdfwarn`, `+no_notifier`, `+no_neg_tchk`, `+no_tchk_msg`, `+define+*`, `+incdir+*`, `+libext+*` | no effect; they are taken out and do not reach the design |
| every other `+NAME`, `+NAME=value` | wrapped (kernel fork): plus arguments for the design, read there with `$test$plusargs` and `$value$plusargs`; see "Plus arguments" below |

#### C functions

`import "DPI-C" function int f(input int a);` makes a C function callable from SystemVerilog. The header `svdpi.h` is in `nvc/include` of the
packages. Build the library for the platform of the simulator (64-bit) and load it with `-sv_lib`:

    gcc -shared -fPIC -I <lvdsim>/nvc/include -o my.so my.c                                  # Linux
    gcc -shared -I <lvdsim>/nvc/include -o my.dll my.c -L <lvdsim>/nvc/lib -lnvcimp          # Windows, MinGW-w64
    vsim -c -sv_lib my -do "run -all; quit -f" work.tb

`-lnvcimp` is only necessary when the code calls functions of the simulator (`sv...` or `vpi_...`). What is supported is in
[verilog-coverage.md](verilog-coverage.md).

#### Plus arguments

Plus arguments that are not in the tables above go to the design unchanged and in the order given, each as one argument, wherever they stand on
the command line: `vsim -c -do run.do +FAST "+NAME=two words" work.tb`. The first one that matches counts for `$value$plusargs`. It is the
same in batch mode, with `-gui` and for `lvdsim-gui`, and Restart in the GUI keeps them. `+acc` and `+notimingchecks` are options of vsim, but
`+accuracy=3` belongs to the design. The Start simulation dialog has a field for them, and so has a test of a project (`plusarg` in
[projects.md](projects.md)).

#### Generic overrides

nvc has `-gNAME=VALUE` and, in the fork (change set 10, `kernel/upstream/10-generic-override-paths`), `--generic-default=NAME=VALUE`
and patterns. How lvdsim maps the vsim options:

| vsim | nvc | Effect |
|------|-----|--------|
| `-gNAME=V` | `--generic-default=*.NAME=V` | the top-level generic and every instance generic NAME that has no value in a generic map (also `NAME => open`) |
| `-GNAME=V` | `-g*.NAME=V` | the top-level generic and every instance generic NAME, replacing generic-map values |
| `-g/top/a/b/NAME=V`, `-G/top/a/b/NAME=V`, `-ga/b/NAME=V` | `-ga.b.NAME=V` | that instance, replacing a generic-map value |
| `-g/top/NAME=V` | `-gNAME=V` | the top-level generic only |

What the kernel does with a name:

- The path is the dotted list of labels below the top level: instances, blocks and generate statements, a for-generate
  iteration with its index (`gen(2).u.W`). The implicit level of a component instantiation is not part of it (`c.sub.W` for
  `/top/c/sub`). A path with only the instance labels (`u.W` for `/top/gen(2)/u`) still works and applies to the instance in every
  generate iteration.
- Every override applies to every instance it matches (older kernels used each override once, so in a `for ... generate` only the
  first iteration got the value). `generic value for NAME not used` means it matched nothing.
- `*` in a name is a pattern over the whole path; `*.NAME` also matches the top-level generic NAME. A full name wins over a pattern,
  otherwise the override given last wins; a `-g` override wins over `--generic-default`.
- A plain name without a path given to nvc directly (`nvc -e -gW=8`) still sets only the top-level generic, as in upstream nvc.
- Shells of the MSYS family (Git Bash, `make` under MSYS2) rewrite an argument like `-g/tb/u/WIDTH=8` into a Windows
  path before vsim sees it. vsim recognises the result and stops with a hint: set `MSYS_NO_PATHCONV=1` or write the
  dotted form `-gu.WIDTH=8`. cmd.exe and PowerShell pass the argument unchanged.
- Parameters of Verilog modules follow the same rules; a `localparam` or a parameter in the body of a module with a parameter list cannot be changed ("generic value not used").

| Command | Options covered | Status | Notes |
|---------|-----------------|--------|-------|
| `vsim -g<name>=<value>` without a path | every instance without a generic-map value, and the top level | fork (10) | `--generic-default=*.NAME` |
| `vsim -G<name>=<value>` without a path | every instance and the top level | fork (10) | `-g*.NAME` |
| `vsim -g/-G` with a path through generate or block statements | that instance | fork (10) | generate (`gen(1)`) and block labels are part of the kernel path; one override serves every match |

The exit status of `vsim -c` tells whether the simulation failed. `quit -code N` and `exit -code N` always give N. Without `-code`:

| The simulation | `quit`, `quit -f`, `exit` | the script ends by itself |
|---|---|---|
| ended with `$finish`, or did not end | 0 | 0 |
| was ended by a failure: `$fatal`, VHDL `severity failure`, the limit of delta cycles, several drivers of a variable | 1 | 1 |
| reported VHDL `severity error` or a failed `assert (..);` without an `else`, and went on | 0 | 1 |
| reported `$error` and went on | 0 | 0 |
| ended with `finish(N)` of `std.env` | N | N |

The number in `$finish(N)` selects what is printed and is not a status. `restart` forgets a failure. A failure in a design that the script loaded with
`vsim` counts, too. In the GUI `quit` always gives 0. A script that ends without `quit` ends the session (other simulators stay at their prompt).
When the commands of a `when` failed, `quit` and `exit` without `-code`, and a script that ends by itself, give 1. **Before 0.3.0 `quit -f` gave 0
after a failure, too**: a script that relies on it needs `quit -code 0`.

When `vsim -c` is ended from outside (its process killed, the terminal closed), the simulators it started end with it, those of a `vsim` in a
script too. Ctrl-C ends the run of the design on the command line and the script goes on; while a design runs that the script loaded, it ends
the whole program.

### Project commands (lvdsim's own)

These have no counterpart in the classic command set; they work on a project file (`docs/projects.md`). Options are table driven
(`tools/src/project_cli.cpp`).

| Command | Options | Notes |
|---------|---------|-------|
| `lvdsim-cli compile <p.lvdproj> [FILE...]` | `--all`, `--dry-run` | analyses the out-of-date files and their dependents in dependency order (with FILEs: those and their dependents); exit 1 if a file failed |
| `lvdsim-cli regress <p.lvdproj>` | `-j N`/`--jobs N`, `--junit F`, `--test NAME` (repeatable, also `NAME@SEED`), `--rerun-failed`, `--no-compile`, `--timeout S`, `--wave`, `--coverage`, `--out DIR` | compiles what is out of date, runs the tests as parallel batch simulations, writes `results.txt`, the JUnit file and the merged coverage; exit 0 all passed, 1 some failed, 2 setup error |
| `lvdsim-cli project import <script.do>` | `-o F.lvdproj`, `--ini lvdsim.ini`, `--name N` | builds a project from `vlib`/`vmap`/`vcom`/`vlog`/`vsim` lines; never overwrites |
| `lvdsim-cli project status <p.lvdproj>` | | each file in analysis order with up to date, stale (reason), failed or missing |

## Simulator commands (`tcl/compat/lvdcompat.tcl`)

| Command | Status | Notes |
|---------|--------|-------|
| `run <n> <unit>`, `run <n><unit>`, `run 1.5 us` | wrapped | decimal values and units fs, ps, ns, us, ms, sec |
| `run` | wrapped | 100 ns, the usual default run length; while a process is stopped at a source line it resumes the run (a time is refused by the kernel then) |
| `run @ <time>`, `run @<time>` | wrapped | runs to an absolute time; a time in the past is an error, the present time does nothing |
| `run -all` | wrapped | until no events are left or the design finishes; resumes a stopped run. A clock made with `force -repeat` counts as work only while the design reacts to it: the run ends when nothing else is left and no process reacted for a whole period. A design with a process that is sensitive to the clock runs until it is stopped |
| `$now` | wrapped | the time the simulation has reached, in **femtoseconds**: 12000000 after `run 12 ns`, also when the last event was at 10 ns (the kernel's own variable stays at the last event until a `force`, `noforce` or `deposit` moves it to the time reached, and so does `"now"` in `-json` replies). After a time breakpoint its time, after Ctrl-C and while stopped at a source line the time of the last event. A design that ended itself during `run <time>` (`std.env.finish`, a failure) cannot be told from a quiet one: `$now` is then the requested time; after `run -all` it is right |
| `run -continue` | wrapped | goes on to the end of the run that a break ended: after `run 100 ns` stopped at 30 ns it runs the other 70 ns, after `run -all` it runs on without a limit. The break can be a condition (`when`, `stop`), a time breakpoint, Ctrl-C or a process stopped at a source line. When no run is unfinished it runs the default length |
| Ctrl-C, Ctrl-Break during `run` | native (kernel 41) | ends the run before its next time step (`vsim -c` in a terminal, Break in the GUI); the reply says `interrupted at <time> fs` and `run`, `run -all`, `run <time>` go on from there, as after a time breakpoint; ignored at the prompt of an interactive session |
| `run -step -next -over -out` | unsupported | clear error; use the native `step -into`, `step -over`, `step -out` |
| `force [-freeze\|-drive] sig value` | wrapped | see "Values of force and deposit" below. VHDL names in any case. Acts at the time the run reached (`run 12 ns; force ...` acts at 12 ns, also when the last event was at 10 ns). VHDL signals of all types above, Verilog variables, nets and reals. A Verilog variable keeps the forced value after `noforce` until the design assigns it again |
| `force -deposit sig value`, `deposit sig value` | wrapped | the native `deposit`: the value lasts until a driver changes it, and is not in the list of forces. Same values as `force`; one value that acts now, a later time, a list, `-repeat` or `-cancel` is an error |
| `force sig value time[, value time]... [-repeat time] [-cancel time]` (`-r`, `-c`) | wrapped (timed force of the kernel fork) | see "Lists of values and times" below |
| `force` without a signal | native | lists the forced signals and the values still to come (`force /clk '0', '1' at 8 ns, '0' at 13 ns, repeat 10 ns`); `force -json` gives the same as JSON. |
| `noforce sig...`, `noforce *` | wrapped | VHDL names in any case. Also cancels the values still to come |
| `examine [-radix r \| -hex ...] sig...`, `exa` | wrapped | radix `binary`, `octal`, `hexadecimal`, `unsigned`, `decimal` (also `-hex`, `-hexadecimal`, `-unsigned` ...) applies to vectors (`AD`, `173`, `-83`; a hexadecimal or octal digit with metavalues shows the metavalue, or `X` when they are mixed), Verilog ones included; `unsigned`, `signed` and other one-dimensional arrays of `std_logic` or `bit` are written as a bit string (`"00111100"`); a `real` signal is read through VHPI (`2.5`); integers in hexadecimal keep the native `0x..`; a VHDL name not found as written is looked up in lower case (`/dut/REG_DATA`); the name of the top level may come first (`/tb/dut/x` or `/dut/x`) and the first slash can be left out, here and in `force`, `noforce`, `deposit`, `describe` and `when`; `-json` is the native command unchanged |
| `examine /q(3 downto 0)`, `examine {/q[3:0]}`, `examine /rec` | wrapped | slices of vectors, also without braces around `/q(3 downto 0)`; the direction must be that of the signal, and the range inside it. A whole record prints as `(a => "0110", b => (x => '1', y => 7))`. Both take `-radix` |
| `radix <name>`, `radix` | wrapped | the radix of `examine` without `-radix` (`binary` or `symbolic` goes back to the default); without argument it tells the present one. It does not change the wave window. Other forms: a note, no effect |
| `radix define NAME {value label, ... -default r}`, `radix names`, `radix list NAME`, `radix delete NAME` | wrapped | a radix of `examine` that shows labels for values: `radix define st {0 IDLE, 8'h22 BUSY, 8'b0010???? "IN USE", -default hexadecimal}`. `?` matches any digit; the first match counts; a value without a label is shown in the default radix. Use it with `examine -radix st` or `radix st`. The wave window does not know these radixes |
| `find signals [-r\|-recursive] [-in] [-out] [-inout] [-internal] [-ports] pattern...`, `find nets ...` | wrapped | without `-r` only the level of the pattern (`/tb/*` does not show the signals inside `/tb/dut`); with `-r` everything below. The mode options add up; `-out` includes buffer ports, `-ports` every port. Several patterns; a VHDL pattern that finds nothing as written is tried in lower case. With or without the name of the top level in front. The modes need the kernel fork (`find objects`). `-nofilter` is ignored |
| `find instances [-r] pattern...`, `find blocks ...` | wrapped | instances, blocks and generate iterations, without a `/` at the end (`foreach i [find instances -r /*] {add wave $i/*}`). `find regions` is the native form with the `/`; both leave out record signals, which the kernel counts as regions |
| `find objects ...`, `-json` forms of `find`, `examine -all` | native (kernel fork) | see [nvc-tcl-commands.md](nvc-tcl-commands.md) |
| `describe`, `echo` | native | `describe -location` (fork, kernel PR 10) adds the source location of declarations, units and instantiations (protocol.md, "Source locations") |
| `quit [-f] [-force] [-code n]` | wrapped | `exit -code n`; without `-code` the status is 0, or 1 when the commands of a `when` have failed. In the commands of a condition it ends the run and the program |
| `quit -sim` | wrapped (batch) | in `vsim -c` the design counts as unloaded, one note is printed and the script goes on; `vsim <design unit>` can load another one. Until then the commands that need a design (`run`, `step`, `restart`, `examine`, `force`, `noforce`, `deposit`, `describe`, `find`, `when`, `bp`, `bd`, `add`, `delete`, `log`, `nolog`, `vhpi::*` and so on) are errors, `no design is loaded; vsim <design unit> loads one`, and the exit status is not 0; plain Tcl works. A script that only ends after it exits with 0 unless a failure ended a simulation, or with the code of `quit -code` / `exit -code`; `-code` given together with `-sim` is ignored with a warning. While a process is stopped at a breakpoint, and in the commands of a `when`, it also ends that run. Waveform and coverage files of the design from the command line are complete when `vsim` has ended, those of a design the script loaded at once. Typed in the GUI it ends the simulation like Stop and the window stays; in a script of the GUI it is an error, and the session stays |
| `vsim [options] design` in a script | wrapped (batch) | loads a design, or another one in place of the present; see "vsim in a script" below. In the GUI: error, use Simulation > Start |
| `vlib`, `vmap`, `vdir`, `vdel`, `vcom`, `vlog`, `vopt` in a script | wrapped | run the tools with the same options as on the command line and print their output. A failure is a Tcl error (`vcom failed (exit code 1)`), so it ends the script unless `catch` or `onerror` deals with it. Also in scripts of the GUI. They need `lvdsim-cli` next to `vsim`, as installed. Words that start with `<`, `>` or `\|` are arguments like any other |
| `do file` | wrapped | runs the script one command at a time (also commands separated by `;`) and prints each non-empty result like the prompt (`examine /x` shows the value); errors name the file and line; `argv` is set. `vsim -do` (batch and GUI) runs the user's script this way; a script is read as UTF-8 when it is valid UTF-8, otherwise in the encoding of the system |
| `quietly cmd` | wrapped | runs the command without printing its result |
| `add wave [-r] [-radix r] [-color c] [-label l] [-group g] [-divider t] [-format analog] [-min x] [-max y] pattern...` | wrapped | in the GUI it fills the wave window (patterns like `/dut/*`, `/tb/dut/clk`; a vector named `count[7:0]` matches `count`); in batch mode it only logs (see `log`); lvdsim extensions: `-group a/b` nests (one level per `/`), `-group g` alone declares an empty group, `-collapse`, `-bits`, `-vbus`, see display-format.md; `-min`/`-max` need both limits with min < max (else the range stays automatic), the same range is edited by the wave window's "Analog Settings..." dialog; `-height P` is the row height in pixels of any row kind (12 to 800; analog rows: a multiple of 22 is kept as lines), also set with the wave window's "Height..." entry, by dragging a row's bottom border or Alt+Up/Down; `-vbus NAME -format analog*` draws the virtual bus as an analog trace; `-radix sfixedN` and `ufixedN` (or `-radix signed -fraction=N`) show fixed point numbers with N fraction bits; `-expr {EXPR}` adds an expression row (`-label` names it; see expressions.md), patterns may name a dataset (`ref:/tb/*`), `-compare [-tolerance T] REF TEST` adds compare rows for the signal pairs |
| `delete wave [pattern...]` | wrapped | GUI: removes the matching signal rows, also inside groups, as one undo step (patterns as for `add wave`); `*` or no pattern removes every row, dividers and buses too; no match gives a message; batch: no effect |
| `add wave`, `add list` with `-ports`, `-in`, `-out`, `-inout`, `-internal` | wrapped | GUI: only the matching signals of that kind; the options add up; `-out` includes buffer ports, `-ports` linkage ports |
| `add list [-r] [-radix r] [-label l] pattern...` | wrapped | in the GUI it adds columns to the List dock (same patterns as `add wave`; rows on any change, on a trigger signal or at a strobe interval are chosen in the dock); in batch mode it only logs; lvdsim extensions: `-expr {EXPR}` adds an expression column, dataset patterns `ref:/tb/*` |
| `add wave -expr {EXPR} [-label l] [-radix r]` | lvdsim | GUI: an expression signal row computed from other signals (VHDL-style operators, slices, comparisons; see expressions.md); errors are reported with their column; no effect in batch mode |
| `add wave -compare [-label l] [-tolerance T] REF TEST` | lvdsim | GUI: compare rows (high where REF and TEST differ) for the signal pairs of the two patterns, which must match the same number of signals; `T` like `2 ns` ignores shorter differences |
| `delete list [pattern...]` | wrapped | GUI: removes the matching List columns, all with `*` or no pattern; batch: no effect |
| `add mem [-wordsperline n] [-addressradix r] [-dataradix r] path...` | wrapped | GUI: shows the memory in the Memory dock with these settings (radix names as for `add wave`); a memory that is not in the waveform is read from the simulator when it waits; the name of the top level may be left out; in batch mode it only logs |
| `view memory`, `view list`, `view objects` ... | wrapped | GUI: shows the named docks (memory, list, objects or signals, transcript, source, processes, breakpoints, structure, library); `view wave` is accepted; no effect in batch mode |
| `wave zoom full\|in [f]\|out [f]\|range T1 T2\|previous\|next\|cursors` | wrapped | GUI: the zoom of the wave window. `previous` and `next` (also `last`) go through the zooms before, `cursors` shows the span between the active cursor and its neighbour. Times like `100ns`, `{1.5 us}`; a number without a unit is in ns |
| `wave cursor add\|configure\|active\|see\|delete` | wrapped | GUI: cursors by number (from 1) or name: `add [-time T] [-name N] [-lock 0\|1]`, `configure [C]` with the same options, `active C`, `see [C]`, `delete [C]`, `delete -all`; at most 8 cursors |
| `configure wave -namecolwidth P -valuecolwidth P -signalnamewidth N` | wrapped | GUI: column widths in pixels; `N` path levels in the name column, 0 for the full path, for this session (the Wave menu stores the choice). Other options are passed over |
| `WaveRestoreZoom {T1} {T2}`, `WaveRestoreCursors {{name} {T} lock}...` | wrapped | GUI: as saved wave formats write them |
| `wave`, `WaveRestoreZoom`, `WaveRestoreCursors`, `configure` in batch mode; `configure` of anything but `wave` | accepted | no effect, with a note |
| `log [-r] pattern...`, `add log ...` | wrapped | records the signals from the present time on: for the waveform file or stream of `vsim -wlf`, `-lvdwave`, `-lvdlive` and for the GUI. Patterns as for `add wave` (with or without the top level, `*`, `?`, records with all their elements, `count[7:0]` or `count`); a name that differs only in case is found when no name matches exactly. `-r` (`-rec`, `-recursive`) goes through everything below. Port filters `-in`, `-out`, `-inout`, `-internal`, `-ports` add up. `-howmany` returns the number of signals, otherwise the result is empty. `-optcells`, `-quiet`, `-nofilter` are ignored, other options are an error. lvdsim extensions: `-all`, `log -status` (`all`, `some`, `none`); `log` alone lists what is recorded. No match gives a warning. See "Which signals are recorded" below |
| `nolog [-r] pattern...` | wrapped | stops recording, with the same patterns and options; what was recorded stays. A signal shown in the GUI stays in its window |
| `onfinish ask\|stop\|exit\|final` | accepted | no effect: when the design finishes the run ends and the script goes on, which is `stop`. The other three say so in one `** Note: (lvdsim) ...` line per session. `onfinish` alone gives `stop` |
| `onElabError` | accepted | no effect; it says so in one `** Note: (lvdsim) ...` line per session, however often it is called |
| `onbreak [{commands}]`, `onerror [{commands}]` | wrapped | what a script does after a break or an error, see "Breaks and errors in scripts" below. `{}` removes the commands; without an argument the present ones are returned |
| `resume`, `abort` | wrapped | in the commands of `onbreak` and `onerror`: the script goes on with the next command; all running scripts end |
| `transcript on`, `transcript off` | wrapped | the commands of a script are printed as `# command` before they run, or not (the default) |
| `transcript file name`, `transcript file {}` | wrapped (batch) | what is printed from here on also goes to the file, until another name or `{}`. vsim must see the command beforehand: it looks for the words `transcript file` in the `-do` script and in the scripts that one runs with `do name` or `source name`; when it did not (a name put together from variables, say), the command is an error that names `vsim -l file`. In the tests of a project it always works; the files are written when the run has ended. In the GUI a note, no effect |
| `restart [-nobreakpoint] [-noforce]` | fork (12) | back to time zero in the same process, Tcl state, breakpoints and forces kept (options drop them; a list of values and times starts again from time zero); a design analysed again after the start is not reloaded. `-f`, `-force`, `-nowave`, `-nolist`, `-nolog` are ignored. The GUI sends it for Restart and starts a new process when libraries changed |
| `coverage save [file]` | fork (13) | lvdsim's own: writes the coverage counts so far of a design elaborated with coverage; the GUI's Simulation > Refresh coverage |
| `step [-delta\|-time]`, `breakpoint add\|list\|delete`, `processes` | fork | native commands of the kernel branch (old patches 0004 and 0005, `kernel/PATCHES.md`); `-json` for the GUI |
| `bp file line [{commands}] [-cond {condition}] [-hits n]` | wrapped | `breakpoint add [-condition c] [-hits n] [-command {commands}] file:line`: stops when a process reaches the line, if the condition is true there, from the n-th time on; a line without a statement moves to the next one. Returns the id. The condition is written as for `when`; names without `/` are looked up in the process first (its variables included). Commands should end with `run` when the run is to go on; without them the script goes on if `onbreak` has a `resume`, otherwise `vsim -c` reads commands from standard input while it is stopped. `-condition` is the same as `-cond`; other options are errors. The GUI sets breakpoints by a click in the Source gutter |
| `bp`, `bd id`, `bd all`, `bd file line` | wrapped | list and delete breakpoints (`breakpoint list`, `breakpoint delete`), time breakpoints included; `bd` takes the line given to `bp` or the one it was moved to |
| `step -into\|-over\|-out`, `stack`, `locals [-frame n]` | fork | native statement stepping, call stack and variables; the GUI's Debug menu and the Call Stack and Locals docks use them. In a batch script the command after the `step` runs while the process is stopped, so `step; examine x; step` works |
| `when [-label name] {condition} [{commands}]` | wrapped (kernel fork) | runs the commands each time the condition becomes true; without commands the run ends there. Returns the id. See "Conditions" below. `when` alone lists the conditions |
| `nowhen id\|label\|all\|*` | wrapped (kernel fork) | removes conditions; an unknown one is an error |
| `stop` | native (kernel fork) | in the commands of `when`: ends the run at this time; the script goes on after its `run`, or as `onbreak` says |
| `vcd ...` | unsupported | use `-wlf` or `-lvdwave` |

### Which signals are recorded

A waveform costs time and space for every signal in it, whether anybody looks at it or not.

- **Batch** (`vsim -c` with `-wlf`, `-lvdwave` or `-lvdlive`): every signal is recorded, unless the script uses `log` (or `add log`) before
  the first `run`: then only what was logged. `log -r /*`, the usual line, records everything as before. `add wave`, `add list` and `add mem`
  do not make that choice, they only add what they show to it. A script that starts with `nolog` keeps everything else. With `-lvdlog none`
  nothing is recorded until one of these commands asks for it.
- In a **waveform file** (FST) the signals are fixed by the first `run`: a later `log` or `nolog` that would change something is an error. A
  live stream (`-lvdlive`, the GUI) can start and stop a signal at any time.
- **GUI**: with Simulation > Record all signals off (the default) nvc starts with `-lvdlog none`, and what the windows show is logged: rows of
  Wave (also groups, expressions, virtual buses and compare rows), columns of List, the memory shown in Memory, and what `log` names. Rows
  of the last session and those a startup script adds are recorded from time 0. A row added later starts at the present time; one added during a
  run starts when the run ends. Rows that are deleted stay recorded, until `nolog` or **Stop logging** in the context menu of Wave or
  Objects.
- `examine`, `when`, breakpoints, forces, the Watch, Locals and Objects docks and code coverage ask the simulator and need no recording.
- Memories need `-lvdarrays` as well: without it they are not in the waveform, and `log` does not find them.
- An nvc without the command records every signal: `log` says so once, and the GUI starts again without the selection.

### Conditions

    when {/tb/state = RUNNING and /tb/count > 10} {puts "at $now: [examine /tb/count]"}
    when -label full {/tb/fifo/level = 16#40} {stop}
    when {/tb/clk'event and /tb/clk = 1 and /tb/ack = 0} {incr missed}
    bp fifo.vhd 42 -cond {wr_ptr = 7 and full = 1} -hits 3

- A comparison is `name operator value` or `name operator name` with `=`, `==`, `/=`, `!=`, `<`, `<=`, `>`, `>=`; join them with `and`, `or`,
  `not` (`&&`, `||`, `!`) and parentheses. `name'event` is true in a delta cycle where the signal changed. VHDL names in any case.
- Names of objects in generate iterations and arrays of instances have the index in them: `/tb/g(0)/u/en = z`. An extended identifier works when
  there is no blank or bracket in it (the kernel's conditions end the name there).
- Values as `force` takes them: `1`, `'1'`, `"1"`, `z`; `true` or `1` for a boolean; `16#0A`, `0x0a`, `8'h0a`, `x"0a"`, `"00001010"` for vectors;
  enumeration literals; integers and reals.
- A plain number for a vector is decimal, except when it has as many digits as the vector has bits: then these are the bits. A number of only
  zeros and ones that starts with a zero and has another length (`0010` for 8 bits) could mean both and is an error: write `2#0010` or `10#10`.
- A letter of `std_logic` (`z`, `x` ...) is that value for a `std_logic` or a vector, also when a signal of the design has this name; `/z` is the signal.
- A value the object can never have is an error: 300 or -1 for 8 bits of `std_logic_vector`, 2 for `std_logic`, 7.5 for an integer.
- The condition is looked at after every delta cycle in which one of its signals changed. The commands run when it becomes true, not again
  while it stays true (with `'event` every time). `$now` is the time at which it became true.
- In the commands `examine`, `force`, `noforce`, `deposit`, `when`, `nowhen`, `bp` and `stop` work, `run` and `step` do not. An error in them is
  printed and ends the run as `stop` does; the script goes on, but the exit status is 1 unless `quit -code` gives another.
- `quit`, `quit -sim` and `vsim` in them end the run, too.
- `restart` keeps conditions; `restart -nobreakpoint` and `breakpoint delete all` remove them.
- Mistakes (an unknown name, a value that does not fit, a wrong operator) are errors of `when` or `bp`, and nothing is added.

### Breaks and errors in scripts

A break is a run that ends before its time: `stop` or a `when` without commands, a time breakpoint, Ctrl-C, or a process that stops at a source
line. A design that ends itself (`$finish`, `std.env.stop`, a failure) is not a break: the run is over and the script goes on.

| | the script |
|---|---|
| `onbreak {resume}`, `onbreak {examine /x; resume}` | runs the commands, then goes on with the command after the `run` |
| `onbreak {commands}` without `resume` | runs the commands, then ends, the scripts around it too |
| no `onbreak` | goes on after the `run`. At a source line without commands it reads commands from standard input first |
| `onerror {commands}` with `resume` | prints the error, runs the commands, goes on with the next command |
| `onerror {commands}` without `resume` | prints the error, runs the commands and ends with the error, exit status 1, also after `abort`. `quit -code n` in them gives the exit code; `quit -f` gives 0 unless a failure ended the simulation |
| no `onerror` | ends with the error, exit status 1 |

`onerror` is for errors of commands. A failure in the design (`$fatal`, an assertion with `severity failure`) ends the run but is not an error of the command: the commands of `onerror` do not run, the script goes on with the next command and the exit status is 1.

- A script started with `do` takes over the `onbreak` and `onerror` of the script that runs it and can set its own. Commands taken over run once for an error, not once in each script.
- When a process stops at a source line inside a loop or a procedure of the script, the script goes on with the command after the whole loop
  while the process is stopped; the rest of the loop runs when the run has ended. A warning says so. Conditions (`when`) do not have this limit.
  An error in the commands that follow ends the script, also when the interrupted command was `catch {run ...}`.
- In the GUI `onbreak` is asked after a condition, a time breakpoint or Break, not when a process stops at a source line (`bp`): the window shows the
  place then and waits for you, and the script goes on after its `run` when you let the process go on.

### vsim in a script

    vlib work
    vcom -2008 tb.vhd
    foreach n {1 2 3} {
        vsim work.tb -gSEED=$n +VERBOSE
        run -all
    }
    quit -f

- Run such a script with `vsim -c -do script.do`; a design on the command line is possible, not necessary.
- Each `vsim` starts a simulator process of its own, in place of the one before, and the commands of the script go there. `$now`, forces and
  breakpoints start fresh; `onbreak`, `onerror` and the default radix stay. The Tcl variables and procedures of the script stay in the script;
  commands of `when` and `bp` run there too and can use them.
- The options are those of the command line (`-g`, `-L`, `-wlf`, `-coverage`, plus arguments ...), without `-c`, `-gui` and `-do`. A design that cannot
  be loaded is an error.
- A Verilog `$stop` is a break for `onbreak` in such a design. In the design of the command line it reads commands from standard input
  instead (the kernel has no hook for it), and `onbreak` is not asked.
- Not possible: a second `vsim` while a process is stopped at a source line (`run` or `quit -sim` first).
- Commands are sent over a local connection (127.0.0.1). The simulator shows a one-time key, which it gets in its environment; other programs that connect are
  turned away. A command costs a little more than in the design of the command line.

### Values of force and deposit

The value is fitted to the signal; the kernel itself wants VHDL literals of the exact size.

| Signal | Values |
|--------|--------|
| `std_logic`, `bit` | `0 1 x z u w l h -` in any case, with or without `'...'`; `2#1` |
| `boolean` | `true`, `false`, `1`, `0` |
| vectors (`std_logic_vector`, `bit_vector`, `unsigned`, `signed`, array elements such as `/dut/mem(3)`) | bit strings `0101`, `zzzz0011`; based numbers `16#55`, `2#1010`, `8#17`, `10#5`, `10#-5`, `0x55`, `0b11`; literals `x"55"`, `8'h55`. `_` may separate digits, a metavalue digit in base 8 or 16 stands for all its bits |
| `integer` | decimal, `16#2A`, `0x2A` |
| `real` (also Verilog), `time`, enumerations, strings | `2.5`; `{5 ns}`; the literal; the text |
| Verilog variables and nets | as vectors; `u`, `w`, `-` become `x`. Plain decimal numbers for `integer`, `int` and similar types |

- Shorter values are filled on the left with `0`, or with the leading character when that is `u x z w -` (`force /bus z`).
- A value that needs more bits than the signal has is an error (`16#155` on 8 bits); leading zeros do not count.
- A plain number with other digits than 0 and 1 on a vector (`force /bus 7`) is an error: write `10#7`. `0x01` is hexadecimal; for a bit
  string with an X in that place write `2#0x01`.

### Lists of values and times

    force /clk 0 0, 1 {5 ns} -repeat {10 ns}
    force /rst 1 0, 0 100ns
    force /en 1 {20 ns} -cancel {1 us}

- Times count from the present time and must increase. They need a unit (`5ns`, `5 ns`, `{5 ns}`, `{2.5 us}`), except zero; there is no
  default unit. The first value may come without a time and acts now.
- A comma separates the pairs and may stand anywhere between them (`0 0, 1 5ns`, `0 0,1 5ns`, `0 0 , 1 5ns`); the list may be one word
  (`{0 0, 1 5ns}`), and the commas may be missing. Tcl itself refuses a comma right after a brace (`{5 ns}, 1`): write `5ns, 1`,
  `5 ns, 1` or `{5 ns} , 1`. A value that is a VHDL aggregate or string may contain commas.
- `-repeat` starts the list again after that time, which must be longer than the last time in the list. `-cancel` ends the force after that
  time as `noforce` does; a value due at that very time is not applied.
- Another `force` or a `noforce` of the signal cancels the values still to come. When the new list starts later, the present forced value
  stays until then.
- `restart` plays the lists again from time zero, `restart -noforce` drops them. A list that reached its cancel time is over.
- Any mistake in the list is an error and nothing is forced.

## Compatibility notes
- Vendor `.wlf` files are not produced. Waveforms are FST files for the lvdsim viewer or GTKWave.
- The seed options (`-sv_seed`) have no effect; the kernel has its own `--seed`, which projects use.

## GUI (lvdsim-gui)

Start it with `vsim [options] design` (no `-c`) or `lvdsim-gui [options] design`. It shows the wave window, an
objects browser, the transcript and run controls. Typed commands go to the simulator, except:
`restart` starts over from time zero and keeps the wave rows (the startup `-do` script is not run again; in the running simulator
unless a library was analysed again since the start, then in a new process),
`quit` or `exit` close the window, `quit -sim` ends the simulation, and `vlib`, `vmap`, `vdir`, `vdel`, `vcom`, `vlog` and `vopt` run the tools and print their output,
so edit, `vcom`, `restart` works. `--load-format`, `--dataset`, `--cursor`, `--send` and `--breakpoint` also work in a normal window. Headless options for scripts and tests: `--send "cmd"`, `--screenshot f.png`,
`--transcript f.txt`, `--export-wave f.pdf` (or `.png`: the wave window as a picture). **Break** (toolbar, Simulation > Break, Ctrl+Break) ends the run that is going (Ctrl-C of the kernel, see the table
above); **Stop** breaks a run first, then exits the simulator, and asks Wait or Kill when it has not exited after 3 s (also on closing
the window; never in headless runs).

`lvdsim-gui FILE.fst|FILE.vcd` (or `-view FILE`, or File > Open waveform file) shows a finished waveform without a simulation; `add`, `delete`,
`wave`, `configure wave`, `view`, `do`, `write format wave FILE` and `quit` work on it, other commands say that they need a simulation; a script
passes them over and names them at its end.

### Layout and the Library dock (GUI)

- Default layout: **Library** and **Sim** are tabs of the top left dock, **Objects** is below it, the waveform fills the middle,
  **Source** is on the right, **Transcript**, **Processes** | **Breakpoints** | **Call Stack** and **Locals** | **Watch** are at the bottom
  (**Forces**, a tab next to Processes, opens from the View menu). Library is in front until a design is
  loaded, then Sim. View > Reset layout restores this arrangement; the layout is otherwise saved in the session file.
- The **Library** dock lists libraries and design units. Double-click (or the arrow) only expands or collapses a row. To simulate a unit
  right-click it and choose **Simulate...** (the Start simulation dialog) or **Simulate now**, or type `vsim` as usual. Refresh rescans the libraries.
- The dialogs only fill in commands; the translation to nvc is the one of the tools. Start simulation gives `vsim` with `-L`, `-coverage`, `-lvdcover`,
  `-lvdcoverfile`, `-sdfmin/-sdftyp/-sdfmax`, `+notimingchecks`, `-lvdarrays`, `-g`, `-do` and the options typed; Compile files gives `vcom` and `vlog`
  with `-work`, `-L`, the standard, `-explicit`, `-check_synthesis`, `-lvdpsl`, `-sv`, `-mfcu`, `+define+` and `+incdir+`, one command for each run of
  files in the same language; the Library dock gives `vlib`, `vmap`, `vmap -del` and `vdel -all`. The commands are printed in the Transcript.
- A string value goes to `vsim` in double quotes inside `-g` (`-gTITLE="two words"`), a quote in it is doubled. An empty string cannot be given: nvc refuses it.

### Navigation, Find value and the List dock (GUI)

- Next / previous edge of the selected wave rows: Left / Right, Tab / Shift+Tab, toolbar buttons; the edge kind button chooses any,
  rising or falling (single-bit rows). Find value (Ctrl+F; F3 / Shift+F3 repeat): equals / not equals a value in the row's radix (`?` for
  any digit), or a threshold crossing on numeric rows; from the active cursor, wrap off by default. These are GUI actions, not Tcl
  commands.
- List dock: `add list`, View > List, or drag from Objects. Header menu: radix, move, remove, use as trigger; Ctrl+C copies rows,
  Export CSV... writes all rows. A selected row moves the wave cursor and the other way round.

### Expressions, datasets and compare (GUI)

- Wave context menu / Wave menu: **Add expression signal...**, **Edit expression...** (or double-click an expression row),
  **Add from dataset**, **Compare with dataset**, **Compare waveforms...**, **Next / Previous difference**. File menu: **Open dataset...**
  (a finished FST or VCD file; its signals are `name:/path`), **Close dataset**. Details in expressions.md.
- Headless: `--dataset NAME=FILE.fst`, and the `--wave-op` commands `expr NAME TEXT`, `compare-with DATASET ROW[,ROW] [TOLERANCE]`,
  `compare-datasets REF TEST [SCOPE] [TOLERANCE]` (`-` for the simulation) and `difference next|prev`.

### Processes, Source and breakpoints (GUI)

- **Processes** dock: name, path, state (`ready`, `delayed`, `waiting`) and `file:line` of every process, read with
  `processes -json` after every `run`, `step` or breakpoint stop, after the startup script and with the Refresh
  button. Selecting a row shows the file in the **Source** dock with an arrow on its line (green dots mark the lines
  of processes that are `ready`); double-click also raises the dock. Relative file names are looked up in the
  current directory, so analyse with absolute paths if the GUI starts elsewhere.
- **Source** dock: read-only text with line numbers, VHDL colours and a find bar (Ctrl+F, F3, Shift+F3).
- **Breakpoints** dock (tabbed with Processes and Call Stack): time breakpoints, then source line breakpoints (check box to
  enable or disable, stops, state; see "Source debugger" below). Time breakpoints are one shot, absolute time. Add takes a time and a unit
  (fs to ms; decimals such as 0.5 us are sent as 500 ns), Delete and Delete all remove them. A hit is shown in the
  status bar (`Breakpoint 1 at 50 ns`) and as a `# Breakpoint ...` line in the transcript. Typing
  `breakpoint add 50 ns` works too and the list follows.
- **Step delta** and **Step time** (toolbar and Simulation menu) send `step -delta` and `step -time`: one simulation
  cycle, or the rest of the time step. These are simulation cycles, not source lines.
- `run` and `step` typed in the transcript or sent by the GUI go to the kernel with `-json` inserted, so the GUI can
  read the stop reason; the transcript shows the command without it (`run 10 ns`) and a one-line summary instead of the reply.
  Other `-json` replies typed by the user are printed as they are. A reply that is not valid JSON or has an unknown
  `"v"` is shown in the transcript and otherwise ignored.
- The layout (which docks are visible and where) is saved in the session file. The layout format has a version;
  a layout saved before these docks existed is ignored once and the default layout is used.
- Headless: `lvdsim-gui ... --process NAME --screenshot f.png` selects that process and shows its source;
  `--settings f.ini` uses a separate session file.

### Objects, Watch, forces and conditions (GUI)

- Values, objects and forces are read with `find objects -json -value`, `examine -all -json`, `examine -json` and `force -json`, only for the instances
  on view and only when no run is going. These commands do not appear in the transcript ([protocol.md](protocol.md), "Quiet commands").
- Watch and the values shown over a name in the source read at most 4096 characters of a value and end a longer one with `...`: a large memory is not
  read as a whole. Its Watch row is marked as changed only for a change in that first part; watch an element (`/dut/mem(3)`, Verilog `/dut/mem[3]`) or use the Memory window for the rest.
- **Force...**, **Clock...** and **Release** (context menus of Objects and of wave rows) send `force -freeze`, `force -deposit`,
  `force ... -repeat` and `noforce` of the command layer, which also checks the value; an error stays in the dialog. The command is
  written to the transcript as `% force ...`, as if it had been typed. So are `add wave`, `add list` and `add mem` for signals added with the mouse (at most 100 names).
- Line breakpoints with properties are sent as `breakpoint add -condition c -hits n -command s file:line`, conditions as
  `when {condition} {script}`. They are kept per design under `debug/lineBreakpoints/<hash>` and `debug/conditions/<hash>`, the Watch list under
  `debug/watch/<hash>`, and sent before the startup script. `when` and `nowhen` typed in the transcript are merged into the list. What a
  script sets (`-do`, `do`, `source`) is listed but not stored, because the script sets it again at the next start; only Restart in a new process,
  which does not run the script again, sends it once more. The commands of a typed `bp file line {commands}` or `breakpoint add -command` are kept
  when they are in braces and the line holds nothing else to evaluate (`;`, `$`, `[`); otherwise the breakpoint is kept without its commands. A
  simulator without these commands refuses them: the entry says so in the Breakpoints dock and stays for later.
- **Run to cursor** sends `run @<time>`.

### Source debugger (GUI)

- A click in the Source gutter (or F9) sets or removes a line breakpoint: `breakpoint add -json <file>:<line>` with the file name (the
  kernel matches it against the path given at analysis; a path is used when two processes come from files of the same name). Line
  breakpoints are kept in the settings per design (working directory and top unit, key `debug/lineBreakpoints/<hash>`) and sent before
  the startup script at every start and restart. Disabled ones are deleted in the kernel and added again when enabled. Typed
  `breakpoint add|delete` is merged into the list after the command (`breakpoint list -json`). Breakpoints set in the GUI appear in the transcript as
  `% breakpoint add <file>:<line>`, those kept from an earlier session are sent without a line there.
- A `run` or `step` reply with status `stopped` (or, after a script, a quiet `stack -json` probe) puts the GUI in the stopped state:
  Source marker on the line, `Stopped at file:line in /process` in the status bar, `stack -json` into Call Stack and
  `locals -frame n -json` into Locals for the selected frame.
- Debug menu and toolbar: Continue (F5, `run -json`), Step Into (F11, `step -into -json`), Step Over (F10, `step -over -json`), Step Out
  (Shift+F11, `step -out -json`). While stopped, Run (with a time), Step delta and Step time are disabled; a refused typed command shows
  the kernel's error in the transcript and in the status bar (`Refused while stopped: ...`).
- Headless: `--breakpoint FILE:LINE` (as a gutter click; the bare name of a source of the design is enough; before the `--send` commands), `--frame N` (select a Call Stack frame after
  them), `--show-dock stack|locals`.
