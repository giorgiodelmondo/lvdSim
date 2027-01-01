# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/) (while the major version is 0, minor versions may change behaviour).

## [Unreleased]

### Added
- [Guide for OSVVM, UVVM, VUnit and cocotb](docs/verification-libraries.md) and the example `cocotb`.
- Tools > Compile libraries and `scripts/libs/compile_libs` compile UVVM.

### Fixed
- Windows: a run that records a waveform could stop for ever at its start when the temporary folder (`TMP`) cannot be written.
- VHDL: a text file whose last line has no line feed stopped the simulation with "read past the end of file" (since 0.7.0).
- VHDL: with a generic on the command line (`-g`, `-G`) or an SDF file, the bindings of a configuration were ignored and the architecture analysed last was used.

### Changed
- `vcom`, `vlog` and `vsim`: a VHDL `library` clause finds the libraries recorded with `vmap` and those in the current directory without `-L`, and `vcom -work name` and `vlog -work name` create
  the library if it does not exist. The scripts of UVVM rely on both.
- `vsim -work name` is the same as `-lib name`; `onfinish`, `-stats` and `vcom -vopt` are accepted.

## [0.7.3] - 2027-01-01

### Added
- VHDL: an architecture can be analysed after the unit which names it.
- Verilog: `uwire` is a keyword of Verilog-2005, and a net of this type with two drivers for a bit is an error.
- Verilog: modules, packages and primitives whose names differ only in case (`m` and `M`) can be in one library.
- Verilog: port expressions in the list of ports (`.p(a)`, `{a, b}`, `a[3:2]`), hierarchical names of static variables in blocks and subroutines, a label before a statement as the name of its block, events
  declared in tasks, `defparam` of a parameter of the same module, `randomize()` of a class without random members, `fork` in functions of a package, `$unit` subroutines declared after the module.

### Changed
- The version line of the simulator inside begins with the version of NVC it is based on, `nvc 1.24-devel (lvdsim-kernel 0.7.3)`, so that OSVVM, cocotb and VUnit accept it without changes.
- Verilog: code which breaks a rule of the language and gave a wrong result is now an error: two values for one key of an assignment pattern, enumeration values which do not fit in the type, a variable
  with the name of its function, constants connected to output ports, an `extern` method with another signature, `always_ff` without an event control.
- Verilog: code which breaks a rule but works as intended gets a warning: named port connections after ordered ones, replication counts of zero or less, integers assigned to an enumeration without a cast,
  other timing controls in `always_ff`.
- Verilog: a first port without a direction (`module m(wire a)`) is `inout`, as the standard says. When it is connected to a variable or an expression it is still an input, with a warning.
- Verilog: `generate begin : name` is a scope, so the hierarchical names of what it contains start with `name`. A labelled statement is a scope too and appears in `%m`.
- Verilog: `$writememh` and `$writememb` of an associative array write an address after a gap in place of unknown values; `%E` and `%G` print upper case; `` `resetall `` resets the time scale.

### Fixed
- VHDL, wrong results without a message: lengths of nested elements, parts of a signal connected directly between ports, association of single elements of a port, index ranges of signals.
- VHDL: intermediate results outside the range of an integer or real type are valid (`7 + 7 - 7` with `range 0 to 10`).
- VHDL: valid code that was refused: calls chosen by the name that follows them, `'element` and `'base` of a subtype, component names and use clauses in configurations, operator symbols as prefix, relative
  external names in a subprogram.
- Verilog, wrong results: a `force` over a procedural `assign`, `disable` of a block executed by several processes, delayed signals of `$setuphold` and `$recrem`, values of an enumeration and large counts of
  `next` and `prev`, `unique if` with more than one true condition, repeat counts with many bits, module paths of an `inout` port, `final` procedures after `$finish`, a port which is twice in the list of ports.
- Verilog, wrong results: the conditions of `$setuphold` and `$recrem` were ignored, arrays of gates which drive the same net, `$printtimescale` of another module, `%t` of values above 64 bits, `%t` in
  `$sscanf`, partial words in `$fread`, deferred assertions stopped by `disable`, keys of assignment patterns, static variables in constant functions.
- Verilog: an escaped instance name such as `\a.b ` is no longer taken for instance `b` inside `a`, and macro names joined with an argument work after `` `ifdef ``, `` `define `` and `` `undef ``.
- Verilog: a normal message in place of an internal error for vectors which are too large, a package and a module with the same name, and a package used as an instance.

## [0.7.2] - 2027-01-01

### Added
- **macOS on Apple silicon, as a preview**: the simulator, the commands and the window, as a disk image and as an archive. The programs are not signed by Apple; see
  [Building on macOS](docs/building-macos.md).
- **A validation command** ([docs/validation.md](docs/validation.md)): it downloads public test collections (RTLMeter, LogikBench, and the suites of Icarus Verilog, Verilator, GHDL and
  VHDL Compliance-Tests) at fixed commits, runs them and compares with the expected results. What passes, and the speed next to Verilator and Icarus Verilog, is in [docs/benchmarks.md](docs/benchmarks.md).
- `--init-zero` at elaboration: Verilog variables without an initial value start at zero, for designs written for a simulator with two states.
- SystemVerilog: the `process` class (`self`, `status`, `kill`, `await`), slices of arrays of interfaces, constant `$sformatf`, `$root` at the start of a name, macro names made of several parts.
- SystemVerilog: assignment patterns assigned to part of a packed array (`a[7:4] = '{default: b}`), and the formal arguments of a `` `define `` on several lines without `\`.
- SystemVerilog: methods of an enumeration on a type parameter (`t.first()`, `t.num()`), assignment patterns for objects of other instances, an underscore after the base of a
  number (`8'h_a5`) and a macro as its size (`` `W'h12 ``).
- Verilog: `$system`; `$readmemh`, `$readmemb` and `$writememh` of dynamic arrays and of local variables; nets and variables used before their declaration, with a warning.
- VHDL: PSL declarations in an entity, `assume` and `restrict` without a comment, `process (all)` with an allocator, protected methods through external names, more forms of aggregates with
  `others`, user attributes of subprograms, use clauses in a block configuration, `disconnect all` and `disconnect others`.
- `vlog` finds the language of a file with another extension (`.vlib`, `.lib`) from its text.

### Changed
- Verilog: events for the same time run in the order in which they were scheduled, and combinational `always` procedures start before the `initial` ones. A design that depends on an order which the
  language leaves open can give another result than before.
- Verilog: the default sequence of `$random` is the one of the standard. `--seed` changes it.
- Verilog: writing to an invalid file descriptor is a warning.

### Fixed
- **Verilog, wrong results** found with public test suites, among them: integers beside a real operand, `repeat` with an unknown or very large count, `?:` with strings, delays to X, part selects of
  single-bit vectors, strengths of three-state gates, delayed nets of `$setuphold` and `$recrem`, `inout` ports with another width, `$sscanf` and `$readmem` of more than 64 bits in a loop,
  `!=` with NaN, unsized literals of more than 32 bits, supply vectors, ports signed only in their net declaration, and large negative numbers printed with `%f`.
- **Verilog, wrong results**: a procedure with more than 65,535 intermediate values, as some generators write them, was computed wrongly.
- **VHDL, wrong results** found with public test suites, among them: aggregates as targets that overlap their value, `'value` and `read` of numbers, formats of `to_string`, unary operators as
  conversions in port maps, `'active` and `'transaction` through ports, defaults such as `now`, generics of nested packages and the initial value of `'delayed`.
- **Crashes**: too many nested calls in VHDL are an error with a message; signals of more than 700 MB; `vcom`, `vlog` and `vsim` stopped with an internal error on many more valid and wrong sources of
  the public suites.
- `$readmemh` and `$readmemb`: a finish address outside the memory is a warning and the words that fit are loaded; nothing was loaded before.
- SystemVerilog: wrong errors for a member that a structure does not have in a generate block that is not used, for elements and members in hierarchical names
  (`u.regs[2].data.value`), for `.*` when all the ports are connected and for a variable in its own initial value.
- SystemVerilog: two `always_comb` procedures that assign a default value first and read the outputs of each other ran forever ("limit of 10000 delta cycles reached"). The other
  processes now see only the values at the end of an `always_comb` or `always_latch` procedure.
- SystemVerilog: a member of a structure parameter in the index of a driven variable (`assign o[i + Cfg.N] = ...`) was taken for a value that can change, with the wrong error
  that the variable has several sources.
- `vsim`, `vcom` and `vlog`: a library given by its full path (`-lib C:/work/mylib`, also `-L`) stopped with "mkdir: The filename, directory name, or volume label syntax is incorrect".
- The message about a wave window with too many rows named a plus argument in place of the design.
- GUI: a source file reached through a link is the same file as the original, for breakpoints and projects.

### Performance
- Designs with large packed structures (thousands of bits) are simulated much faster: intermediate values no longer go through the garbage collector, and one member is replaced
  without a copy of the whole structure.
- Generate blocks share their code between the instances of a module: a 16-core OpenPiton needs 2.1 GB in place of 9.7 GB, and half of the time.
- Very large procedures need much less memory to translate: 1.3 GB in place of 61 GB for a procedure of 100,000 lines.
- Windows: several simulations of a large design at the same time take much less memory from the system (1.6 GB in place of 9.7 GB for four copies of a CVA6 system).

## [0.7.1] - 2026-12-30

### Changed
- **The simulator inside now calls itself `lvdsim-kernel 0.7.1 (based on NVC 1.24-devel)`** (`nvc 2.0-lvdsim` before, which could be taken for a later version of NVC). It has the
  version number of lvdsim. The program is still called `nvc`; `TOOL_VERSION` in VHDL is `1.24-lvdsim-0.7.1`.
- **SystemVerilog: a variable with a constant initial value in a static task, function or block is initialised only once**, as the standard says (`int n = 0;` inside a loop or a
  task keeps its value). It was initialised each time before. `vlog` warns about these variables; write `automatic` or `static` to say which one is meant.
- Libraries compiled with an older version must be compiled again.
- `export "DPI-C"` is a warning in place of an error, so designs that export functions to C can be simulated (C code cannot call them).

### Added
- SystemVerilog: assignment patterns as port connections (`.cfg('{default: 0})`), the operators `->` and `<->` in expressions and assertions, parameters declared in a block,
  selects of a concatenation (`{a, b}[7:4]`), `macromodule`.
- Mixed designs: the generics of a component for a Verilog module can be `boolean`, `real`, `bit`, `std_logic` or a vector, and can depend on a generate parameter. Only
  `integer` and `string` with fixed values were accepted.
- SystemVerilog: a warning when an integer is assigned to a variable of an enumerated type without a cast, and errors for unknown values in two-state enumerations and for real
  values used as an index or with `posedge`/`negedge`.
- Verilog: `disable` of a task and of a block inside another (`disable a.b`), the `$skew` timing check (`$timeskew`, `$fullskew` and `$nochange` are accepted with a warning and not checked),
  a delay after the name of a type in a net declaration (`wire byte_t #2 w`), and `let` declarations imported from a package.
- `examine`, `force`, `noforce`, `deposit`, `describe`, `when` and `find` take names with the top level in front (`examine /tb/dut/x`), as `add wave` and `log` do and as the
  window shows them, and names without the first slash. They accepted only `/dut/x`.

### Fixed
- **Verilog, wrong results**: a static task with an `inout` argument that waits (`#`, `@`, `wait`) or calls another task did not receive the value of the argument. It worked in 0.3.
- **Verilog, wrong results**: ones in place of zeros came in from the left when a 64-bit constant with the top bit set was shifted to the right by a constant (`'1 >> 48`,
  `64'hF000_0000_0000_0000 >> 60`).
- Linux: `vsim` and the window did not start on a system without Tcl 8.6 installed ("Can't find a usable init.tcl"). The package now uses its own Tcl library.
- **Verilog, wrong results**: a relative hierarchical name (`block[3].v`) in a task or function called from another instance could read or write the object with the same name in the
  instance of the caller.
- **Verilog, wrong results**: a port declared again as a net with a value (`output o; wire o = a & b;`) was not driven and stayed Z.
- GUI: after 9 s of simulated time every `run` or pause ended with "Unreadable reply from the simulator" and the window did not show that the simulation had stopped.
- VHDL: a parameter or the result of a function kept the bounds of the value it was given instead of those of its subtype, which stopped correct designs with an index error.
- Verilog macros: arguments whose name starts with an underscore were not replaced after an operator (`!__rst_n`); strings with escaped quotes or on several lines as arguments.
- Verilog: two `assign` or `always` in one macro were reported as several sources of a variable.
- `vlog` can compile a set of files again after a change in a package when a module is used before the file that contains it; it stopped with "needs to be reanalysed".
- `vcom` and `vlog` report an error for many damaged or incomplete sources that made them crash or run for ever, for example parameters or macros that depend on themselves.
- VHDL: an alias of a package inside another package and an overloaded function without arguments named with its package (`work.pack.f`) crashed `vcom`.
- VHDL-2019: `'value` of records and arrays with quoted strings, and arrays of arrays; values that are too long or out of range are an error.
- VHDL-2019 `std.env`: time records after 2038 and before 1970, and subtracting seconds from a record, gave wrong dates or microseconds. On Windows `gmtime` of a record could be wrong by an hour.
- SystemVerilog: arrays can be operands of a concatenation for an array of fixed size (`fixed = {a, b, 4}`), `q = {q, {}}` no longer adds an element, and `'{real: 2.5}` gives the right value.
- SDF files with a `WAVEFORM` entry are accepted.
- SDF: `WIDTH`, `PERIOD` and `SKEW` limits are applied to `$width`, `$period` and `$skew` in Verilog modules, and `SKEW` to VHDL cells.
- Wildcards: `x*` did not find a signal called just `x` (`find`, the signals chosen for a waveform file, coverage exclusion files).
- `force` and `deposit`: a number too large for the type of the signal is an error, it was silently changed to another value.
- `--cover=threshold-N` and `ignore-arrays-from-N` can be followed by other options.
- SystemVerilog: `disable` of a named `fork` stops all its processes. After `join_any` the others continued, so the usual time limit `fork : t ... join_any disable t;` did not work.
- Verilog: an index wider than 64 bits gave `x` for a valid element, and a part select written in the opposite direction to the declaration (`r[0:3]` for `reg [3:0] r`) read and wrote the wrong
  bits. It now selects nothing and gives a warning.
- VHDL: an attribute with a dimension that a constant array does not have (`v'length(2)`) crashed the compiler, and a `/*` comment without an end silently hid the rest of the file. Both are errors.
- Verilog: a parameter name that the module does not have (`m #(.wrong(1)) u (...)`) was ignored without a message and is an error. So are integer operators such as `<<=` with real operands, delays in
  `final` procedures, packed unions with members of different sizes and a time precision larger than the time unit. A generate loop over a variable that is not a `genvar` and `$clog2` without arguments crashed. A generate loop that never advances is an error, it used all
  the memory.
- `nvc --syntax` crashed for Verilog files; `nvc --dump` stopped with an error for some designs, and printed source that was not valid or not complete for others.
- Windows, projects: a source saved within the same second as before and with the same length was not analysed again, so the old design was simulated.
- Expressions in the wave window: numbers that are too large in an unusual base (`12#...#`) are an error, they gave a wrong value.
- `lvdsim-gui --screenshot` with `--transcript` writes the transcript also when a step fails, so the reason can be read.
- Vectors whose width is an unsigned parameter with the value zero no longer give wrong errors about variables with several drivers.
- **VHDL: wrong values in assignments to aggregates.** With choices given by name (`(2 => a, 1 => b) := v`, `(y => a, x => b) <= r`) the elements were assigned in the order in which
  they were written, and nested aggregates (`((a, b), (c, d)) := matrix`) all received the first row. The same for `out` parameters associated element by element.
- **VHDL: `case` choices given by a constant or an aggregate written with a range (`constant c : string := (1 to 3 => 'x')`) selected the wrong branch without a message**, and a
  constant with a qualified expression stopped the compiler. `subtype range a to b` can be the choice of an aggregate.
- Verilog: `$sscanf` and `$fscanf` read signs and real numbers (`-1.5e3`) as the standard says; gates and assignments with a `highz0` or `highz1` strength drive `z`; a parameter without a type and
  with a string as value is a string; a modport can import a function that is declared after it. A variable or net in the bounds of a generate loop and an assignment to `this` are errors.
- VHDL: a parameter associated in slices (`p(v(1 to 2) => x, v(3) => y)`) stopped the elaboration; `subtype'base'left` gave the bound of the subtype; `'succ`, `'pred`, `'leftof` and
  `'rightof` of a value that has no neighbour are an error.
- VHPI: `vhpi_get_value` of an architecture or a block crashed, `--vhpi-trace` had no effect when one command analysed, elaborated and ran. VPI: `vpi_iterate` with a null object crashed,
  and `vpiOpType` was not reported for most operators.
- VHPI: `vhpi_handle_by_index` could return an object of another kind (a signal for the first constant), and an error reported while tracing could crash the simulator.
- `nvc -f`: a line of the file list that ends with an environment variable was read past its end.
- GUI: dropping a row of the wave window where it already is, or signals that cannot be dropped there, could crash the window. Without a usable graphics driver an empty area could stay in front
  of the waveforms.
- GUI: a project that is closed no longer leaves its regression results to the next one, the runs that Stop did not start are shown as such, and the window says why an analysis or a
  regression does not start.
- GUI: the trigger list of the List window shows expressions with their full name and the dataset of a signal.
- Expressions: `8'h5-1` and `0x5-1` are subtractions; the minus was read as a digit.
- Projects: units and instances with extended identifiers, and Verilog instances right after `` `ifdef `` or `` `endif ``, are found; two runs of a regression never share a folder; continuation lines are
  understood when a script with Windows line ends is imported.

## [0.7.0] - 2026-12-30

Libraries compiled with an older version must be compiled again.

### Added
- VHDL: ranges as choices of `case ... generate`.
- **PSL assertions** (`vcom -lvdpsl`): named properties and sequences, `next_event`, `and` of two properties, and the sequence operators `|`, `&` and `within`.

### Changed
- **VHDL binary files of vectors and strings (`file of bit_vector`) now store the length of each value**, so `read` gives back what `write` wrote. Files of this kind written by an
  older version cannot be read; text files (`std.textio`) are not affected.
- `vcom` takes the VHDL editions in more spellings: `-1987`, `-1993`, `-00`, `-02`, `-08` and `-19`, and the edition 2000 with `-2000`. The last one still wins.
  `LVDSIM_STD` takes the same names without the dash.

### Fixed
- **VHDL: wrong results without a message** in these cases: `process(all)` did not see signals read inside functions and procedures; `for g(1)` in a configuration applied to every
  instance of the `generate`; `sla` and `sra` with a negative count; `read` of a file of arrays, and any `read` past the end of the file; reflection of arrays with several dimensions;
  `'image` of names such as `\Bb\`.
- **VHDL: `force` on an input port of an instance also changed the signal outside and all other instances connected to it.**
- **PSL: `until`, `before`, `next_e`, `next_a`, `eventually!` and repetitions gave wrong results.** The strong operators (with `!`) now fail when they are still open at the end of the
  simulation. What is not supported gives an error with its position.
- VHDL: packages with a body inside a package, an architecture or a block did not work or crashed.
- VHDL: crashes with an alias of a method of a protected object and with attributes of groups; `case ... generate` reports duplicate choices and a value that no choice covers; libraries compiled with
  different editions give a message that says which file to compile again.
- `vcom` with a number that is not a VHDL edition (`-1995`) stopped with an unclear message. It now ignores the option with a warning that lists the editions; with `-strict` it is an error.
- `LVDSIM_STD=87` works like `vcom -87`: a warning, and the files are compiled as VHDL-93. A value that is not an edition gives a message that names the variable, in `vcom` and `vsim`.

## [0.6.0] - 2026-12-29

Libraries compiled with an older version must be compiled again.

### Added
- **SystemVerilog classes, experimental**: constructors with arguments, functions and tasks as methods, inheritance with `super`, virtual and pure virtual methods, static members, `extern` bodies,
  `local` and `protected`, `$cast`, copies with `new other`, classes in packages, and queues, arrays and mailboxes of objects. Processes can wait for a member of an object, and
  events can be members. Classes with parameters, `randomize`, covergroups and virtual interfaces give a clear error. This is new and has seen little real code: please report
  what goes wrong.
- **The Memory window shows every memory of the design, also those that are not recorded.** When the simulation waits, the words on view are read from the simulator, so memories of
  millions of words open at once; words that changed since the pause before are marked. Go to address, Find value and Save work too: a large memory is searched and written piece by
  piece while the window stays usable. The history of a memory (*at wave cursor*, previous and next write) still needs Simulation > Record memories.
- `add mem` and **Add to Memory** take memories that are not in the waveform, and paths without the name of the top level (`/ram/mem`).
- **What you do with the mouse appears in the transcript as the command that does the same**: `add wave`, `add list` and `add mem` join `force`, `noforce`, `when` and the breakpoints,
  which stood there as notes. They look like typed commands, and "Copy without prompts" gives lines for a script.
- `vsim -lvdarraylimit <n>`: with `-lvdarrays`, arrays of more than n elements are not recorded.

### Changed
- **The simulator inside has its own version number, `nvc 2.0-lvdsim`** (1.24-devel before), so that it is not taken for the original NVC. The program is still called `nvc`, and its
  messages ask to report problems to lvdsim.
- In the window, Simulation > Record memories leaves out memories of more than 65536 words (`-lvdarraylimit` changes that). Each word is a signal of its own, and a memory of 8 MB
  blocked the window for minutes.
- **Faster simulation of designs with little work in each clock cycle**: a VHDL test with small state machines takes 25 % less time in `vsim`. The simulator ran six empty callbacks in
  every delta cycle.
- **Faster simulation of Verilog**: about 8 % less time for two processor cores with wide vectors and 2 % for a small RISC-V system. Vectors of 32 bits or more use AVX2 where the
  processor has it, and assignments that do not change a variable are skipped in the generated code.
- **Short simulations end sooner**: the simulator no longer waits at the end for code that is still being compiled (0.38 s instead of 0.62 s for 1000 cycles of a processor core).
- **The window answers faster while a simulation runs.** Waveform data is read in short parts, so that the mouse and the keyboard have their turn in between, and the file stays open:
  opening it again for every look took most of the time on Windows. On a RISC-V system the window is typically held up for 2 ms at a time instead of 7, and with all signals recorded for 8 ms
  instead of 32.

### Fixed
- **Verilog: a negated integer assigned to a `real` gave 0** (`r = -1;`, `r = -i;`, also with `~`). Integers of more than 64 bits gave a meaningless `real`, unsigned integers of 64 bits with the
  highest bit set became negative, and a `real` above 9.2e18 did not fit in a wider vector.
- `$clog2` and `$itor` looked only at the lowest 32 bits: `$clog2(64'h1_0000_0000)` was 0 instead of 32.
- Verilog: `generate if` and `case` could take the wrong branch, without a message, when the condition uses a `localparam` that calls a function declared further down.
- `pulsestyle_onevent`, `pulsestyle_ondetect`, `showcancelled` and `noshowcancelled` in a `specify` block were a syntax error; they are accepted and have no effect.
- Several crashes of the compiler with errors in the source code now give the error message.
- **VHDL: wrong results without a message** in these cases: `'left`, `'right` and `'ascending` of `x'reverse_range`; `s'delayed(t)` before the time `t` (it gave the default value of the type
  instead of the initial value of `s`); procedures without parameters inside a subprogram of an instantiated package (every call ran the first one); the result of a function passed to a
  procedure that changes the object the function returned; an entity that instantiates itself with expressions of its own ports.
- **VHDL: a vector passed to a procedure that waits changed during the wait** when the actual was a signal (`write_bus(addr, data)`): the procedure now keeps the value of the call.
- VHDL: a `return` value outside the range of the result subtype is reported.
- VHDL: `(others => (others => '0'))` works for records whose elements have different lengths, and a conversion such as `t8(x)` for a port without bounds; both could crash.
- **VHDL: two errors that were not reported**: different logical operators without parentheses (`a or b and c`), and record inputs where only some elements are connected and there is no
  default. With `vcom -explicit` both are warnings.
- The window stopped for many seconds when a large memory was chosen while the Memory dock was not on view.
- The message for a memory that is not recorded sent the user to Record memories even when that did not help.

## [0.5.1] - 2026-12-29

### Fixed
- **The window froze when a large memory was in Watch**: all of its contents were read at every pause (67 MB of text for a memory of 8 MB). Watch and the values shown over a name in the
  source now read the first 4096 characters and end a longer value with `...`. Use the Memory window, or an element such as `/dut/mem(3)` or `/dut/mem[3]`, for the rest.

## [0.5.0] - 2026-12-29

### Added
- **Choose which signals are recorded.** `log`, `nolog` and `add log` take the usual options (`log -r /*`), also in the middle of a run; `vsim -lvdlog all|none` sets what is recorded
  from the start. **Log** and **Stop logging** are in the context menus of Wave and Objects, where a red dot marks the recorded signals.
- **SystemVerilog concurrent assertions are checked** (`assert`, `assume` and `cover property`), for the common operators: delays, repetitions, `|->`, `|=>`, `and`, `or`, `not`,
  `disable iff`, named properties and sequences. A failure is an error with the time, the instance and the source line, and the number of matches of `cover property` is printed at the
  end. Assertions with other operators are skipped, and a warning gives their number and the reason. `vlog -nosva` and `vsim -nosva` switch the checks off.
- `$past`, `$rose`, `$fell`, `$stable`, `$changed` and `$sampled` in clocked `always` procedures; `$assertoff`, `$asserton` and `$assertkill` for concurrent assertions.
- Violations of `unique`, `unique0` and `priority` give a warning with the instance. `vsim -lvdnounique` switches it off.
- Classes: static members, members that are arrays, handles as local variables, members and results of functions.
- Variables in packages and outside of modules, with paths such as `/p/cnt` in all commands and in the Wave window. Other modules at the top of the design have a path too (`/top2/...`).
- Real numbers in arrays and structures; `let`, `randcase` and `std::randomize` without constraints; `%v` of a single bit, `%u` and `%z`.
- Breakpoints in functions and tasks of Verilog designs.
- **Queues, and dynamic arrays wherever a variable can be used**: elements of any type except class objects, members of structures and classes, arguments, results of functions,
  variables of packages. All queue methods, `$` as an index, slices, patterns, `{q, x}` and `foreach`.
- Array methods (`sum`, `min`, `max`, `find`, `sort`, `unique`...) with `with`, also for arrays of fixed size; arrays and real numbers in `inside`; the `%p` format.
- `wait`, `@` and `always_comb` react to a change of a queue or a dynamic array of the module; the Objects window and `examine` show them.
- **Associative arrays** with integer, enumeration, string and `[*]` indexes, all their methods and `foreach`; the Objects window and `examine` show them.
- Methods and indexes after a call (`f(4).size()`, `q.max()[0]`), and arrays of other instances (`u1.q.size()`).
- **SystemVerilog can call C functions** (`import "DPI-C"`), with `svdpi.h` and the type `chandle`. `vsim -sv_lib` loads the library, `-sv_root` names its directory.
- Signals that are not recorded, or only for part of the time, show a grey band with a dashed line there instead of a value. Edge search, comparisons, expressions,
  buses and the List and Memory windows take these times into account.

### Changed
- **Verilog and SystemVerilog libraries made with an earlier version must be compiled again.**
- **The window records only the signals you look at**: the rows of Wave and List, the memory shown, and what `log` names. A RISC-V system takes about a third less time and less than half
  the memory of the window. A signal added later has a history from that moment on. Simulation > Record all signals brings the old behaviour back.
- Batch mode: a script that uses `log` before the first `run` gets a waveform with only those signals. Until now `log` had no effect.
- **A simulation with waveforms takes about 40 % less time** (a RISC-V system: 8.3 s instead of 14.6 s for 10 ms). Without waveforms it is about 8 % faster.
- **Clocked processes whose inputs did not change are skipped**, with the same results. A design with many registers that keep their value gains most: a RISC-V system with caches runs
  about 1.3 times faster, others up to 1.1 times or the same. `nvc -r --no-idle-skip` switches it off.
- Verilog designs with vectors of more than 64 bits run up to 8 % faster.
- **Rows of single bits and virtual buses follow a long run without blocking the window** and take a fraction of the memory. A row added late in a run fills up while you work.
- A virtual bus has no change where its value stays the same, and a bus of signals from several waveforms ends with the shortest.

### Fixed
- **A VHDL port connected to a slice or an element of a vector showed the value of the whole vector** in the Wave window and in waveform files. The simulation itself was right.
- Verilog ports connected to a part of a vector were missing in the Wave window, in waveform files, in `examine` and in `log`.
- **`vsim` could not load a design compiled with `vcom -93`, `-2002` or `-2019`.** It now uses the standard of the design; `LVDSIM_STD` still sets another one. Verilog units can be
  used with every VHDL standard.
- `vlog` ended with a crash on a class whose constructor has a virtual interface as an argument. It is an error now. `virtual class` is accepted in a module.
- Waveform files contained only the first element of arrays of real numbers and of times.
- **A constant function that calls another one could give a wrong value without a message** when the other one uses a parameter of the module (`localparam Z = h(0)`, widths of vectors).
- Constant functions with the same name in several generate blocks, or in instances with different type parameters, gave the value of the first or ended the simulator.
- The name of a function without parentheses (`x = f`) ended the simulator, or gave 0 without a message for a function of another instance (`x = u.f`). It is an error now, and so is
  the name of a task used as a value.
- Initial values of the members of a structure were ignored.
- A dynamic array was empty after an assignment, and arrays of different sizes were equal.
- Functions called from the initial value of a variable that change or read other variables did not work.
- A module defined twice in one `vlog` command could leave a library that cannot be loaded.
- Using a null handle or `int d[][]` ended the simulator; several uses of classes gave an internal error.
- `wait` on a member of a class never went on, without a message. It is an error now; so is `wait` on an array inside a class, a package or a procedure.
- `examine` and the Objects window showed structures in queues and dynamic arrays as one number. They show the members now.
- An assignment to a concatenation of local variables and signals ended the simulator.
- Expressions and List rows that mix a running simulation with a longer dataset showed wrong values or rows out of order.
- Expression and compare rows kept the memory of the old run at a restart.
- A full disk during the recording of waveforms is reported.
- Windows: simulations with FST waveforms that run at the same time could damage each other's files or crash.

## [0.4.1] - 2026-12-28

### Changed
- **Waveforms of a running simulation need about ten times less memory** (a RISC-V system: 1.7 bytes per value change instead of 18). At most 2 GB of them stay in memory, the rest goes
  to temporary files that the system keeps in memory only as long as there is room. `LVDSIM_WAVE_MEMORY` sets another limit, in MB.
- The temporary file between the simulator and the window gives its disk space back while it is read. It took 74 GB per simulated second in the same system.
- Analog rows need about 1 byte per value change instead of 9 and appear faster.

### Fixed
- The window ended without a message when the memory was full. The recording now stops with a warning and the simulation goes on.

## [0.4.0] - 2026-12-28

### Added
- Delays of module paths in `specify` blocks: `=>` and `*>`, `posedge` and `negedge`, `if` and `ifnone`, one, two, three, six or twelve delays. Pulses shorter than the delay do not
  reach the output. `vsim +nospecify` ignores these delays and the timing checks.
- Notifiers of timing checks: the variable changes at a violation, so the flip-flops of cell libraries become `x`. `$width` and `$period` are checked too.
- Switches: `nmos`, `pmos`, `cmos`, `tran`, `tranif0`, `tranif1` and the resistive forms, with strengths and delays.
- `vsim -gNAME=value` and `-GNAME=value` for parameters of Verilog modules.
- Assignment patterns as the target of an assignment, and for arrays in an interface with parameters.
- Names of modules, tasks and functions in the enclosing instances (searched upwards).
- Directives in the text of a macro.

### Changed
- **Verilog simulations are two to five times faster**: a RISC-V system runs one million cycles in 8.0 s instead of 21.6 s, two processor cores took 2.2 and 5 times less time per cycle.
- Designs with cell libraries now have the delays of the libraries: the times of the outputs change. Use `vsim +nospecify` for the results of the earlier versions.
- With `` `default_nettype none `` a port must have a net type or a data type (`input wire a`), as in the standard;
  `vlog -permissive` gives a warning and compiles the file. Other default types (`tri1`, `wand`...) are used for ports and
  undeclared nets; they were ignored.
- `wire real` is an error, as in the standard.
- An instance with many open ports gives one warning.

### Fixed
- `wait (x)` went on at once when `x` was unknown (X or Z); it now waits until the condition is true.
- Variables of static tasks and functions lost their value between two calls.
- The type of a port declared after the list of ports (`input tri1 a;`) was ignored.
- Generate blocks without a label have the names of the standard also when they would clash with other names.
- Windows: a rare crash during a garbage collection while another thread compiled.

## [0.3.1] - 2026-12-28

### Added
- Comments and new lines in the arguments of a macro, a comment that ends with a backslash in the text of a macro, and `` `include `NAME ``.
- Any constant expression as index in a hierarchical name: `g[i-1].x` for a generate block, `u[N-1].y` for an instance in an array.
- `foreach (m[i, ])` and assignment patterns for packed arrays with more than one dimension (`logic [1:0][3:0][7:0]`), also for one element of them.

### Changed
- The first value of a net, of a variable with a continuous assignment and of the outputs of `always_comb` is an event at time zero: `always @(posedge clk)` runs when `clk`
  is a net that starts with 1. Variables with a value in their declaration give no event, as before. An `always_comb` runs once at time zero, after the `initial` and `always` procedures.
- After `release`, a variable with a continuous assignment has the value of the assignment again and does not keep the forced value until the next change.
- `nmos`, `pmos`, `cmos`, `tranif0`, `tranif1`, `extern`, `config` and `#1step` give a clear message that they are not supported.

### Fixed
- `parameter signed P = 0` lost its sign when it was set to an unsigned value.
- `bufif0`, `bufif1`, `notif0` and `notif1` gave `z` instead of `x` when the control is `x` or `z`, and passed on `z` from the data input.
- `!r` with a `real` was not a one-bit value in concatenations and comparisons.
- Names in the expression of a modport port (`input .lo(d[3:0])`) were refused as not in the modport.
- A file where an interface is declared after a module that uses it could be compiled only once ("depends on an obsolete version"); the same for files given in that order.
- `` `__LINE__ `` in a macro was wrong when an argument contained another macro.

## [0.3.0] - 2026-12-27

### Added
- SystemVerilog: packages (`import`, `p::x`, `export`, across files and libraries), `'0 '1 'x 'z`, `unique`, `unique0` and `priority`, `inside`, `==?`, `!=?`,
  casts of type, sign and size, `$bits` of types, packed arrays, `[N]` dimensions, typed and nested assignment patterns, `foreach`, `break`,
  `continue`, `++` and `--` in expressions, `const`, `static` and `automatic` variables, void functions, output and named function arguments.
- `$countones`, `$countbits`, `$onehot`, `$onehot0` and the array query functions `$size`, `$left`, `$right`, `$low`, `$high`, `$increment`, `$dimensions` and
  `$unpacked_dimensions`, also in constant expressions. Assignment patterns as operands of `?:` (`y = s ? '{pg: 9, ty: 6} : b`).
- `parameter type` and `localparam type` in modules: ports, variables, structures, functions, `$bits` and assignment patterns may depend on the type, and
  the type can be passed on to instances. A module compiled with these is checked in full when the design is loaded, with the types of each instance.
  Libraries compiled with an earlier build of 0.3.0 must be compiled again; the simulator says so.
- Arrays of instances of modules and primitives: `inv u [3:0] (.a(a), .y(y))`. Each instance takes its part of a vector, a concatenation or an unpacked
  array, or the whole signal when the width is that of the port. The instances are called `u[3]` to `u[0]`.
- The methods `first`, `last`, `next`, `prev`, `num` and `name` of enumerations; `$display("%s", state.name())` writes the name of the state.
- Array parameters (`localparam logic [7:0] ROM [4] = '{...}`) can be read with a variable index and may have several dimensions.
- Whole unpacked arrays: assignment, `==` and `!=`, slices (`a[0:1] = b[2:3]`), initial values, ports, arguments and results of functions and tasks,
  `?:`. Assignment patterns for them take `default:`, index keys and replication (`'{4{8'h7}}`). Arrays with different sizes are an error.
- Unpacked structures (`typedef struct { ... } s_t`) as variables, elements of arrays, ports, arguments and function results, with nested structures and
  arrays as members. Libraries must be compiled again.
- Named events: `->`, `->>`, `->> #5`, `@e`, `wait (e.triggered)`, arrays of events, events connected to ports and events of other instances.
- `fork` with `join`, `join_any` and `join_none`, also nested, in tasks and (`join_none`) in functions; `wait fork`, `disable fork`, and `disable` of a
  block or a task from inside its fork. Libraries must be compiled again.
- `string`: variables, parameters, ports, arguments and results, arrays and members of structures; comparison, concatenation, `s[i]`, all methods (`len`,
  `substr`, `toupper`, `atoi`, `itoa`...), `string'(v)`, `foreach`, `case` and `inside`. `$sformatf` gives a string and is no longer cut at 512 characters.
  `examine` shows the text and `force` takes it.
- Arguments passed by reference: `ref` and `const ref` in functions and tasks. The argument is the variable of the caller itself, so a task can wait for events
  on it (`@(posedge clk)`, `wait (done)`), and what it writes is visible at once.
- Module parameters can be unpacked arrays: `parameter int COEF [4] = '{1, 2, 3, 4}`, with another value for each instance. The value of an array parameter can be
  a pattern with keys, `default` or replication, another array parameter, or the result of a function that returns an array (tables computed at elaboration).
  Libraries must be compiled again.
- Waveforms of SystemVerilog types: `int`, `byte`, `time`... as vectors, `real` as a number, enumerations with the names of their values, packed structures and
  arrays as one vector, and unpacked structures as a group with one signal for each member. `add wave` with the name of a structure adds its members.
- `$asin`, `$acos`, `$atan`, `$atan2`, `$hypot`, `$sinh`, `$cosh`, `$tanh`, `$asinh`, `$acosh` and `$atanh`; `@(edge clk)`.
- `` `line `` and `` `pragma ``; `` `include `` also searches the folder of the file that contains it.
- `force` and procedural `assign` follow their expression: after `force a = b + 1;` a change of `b` changes `a`. They kept the first value.
  Verilog libraries must be compiled again.
- `disable` stops a block that runs in another process: a time limit in a `fork`, or a block of another `initial`.
- `trireg` nets keep their value when nothing drives them, with their charge strength. They were simulated like `wire`.
- Functions and tasks declared in a generate block can be called from outside: `g[1].f(5)`.
- The size of an array parameter can be another parameter: `parameter int N = 4, parameter int D [N] = '{1, 2, 3, 4}`.
- Assignment patterns for objects of an interface whose type is a parameter, also as arguments of its tasks. Verilog libraries must be compiled again.
- `bind` adds instances, for example of checkers, to all instances of a module or interface, to some of them, or to one given by its path. The directive can be in
  another file. Verilog libraries must be compiled again.
- Assignments used as expressions, in parentheses: `if ((a = b) == 3)`, `while ((c -= 1) > 0)`, `x = (y = 5) + 1`.
- Data types as keys of assignment patterns, `'{int: 7, default: 0}`, for structures, arrays, parameters and nested members; names of constants as index in `'{IDX: 5, default: 0}`.
- Modules, programs and interfaces declared inside a module. They can use the names of the enclosing module, and one without ports is instantiated on its own. Verilog
  libraries must be compiled again.
- `semaphore` and `mailbox`, with or without the type of the messages, with all their methods. Processes are served in the order of arrival.
- `$cast` as function and as task, and `$typename` for objects, expressions and types, also in constants.
- `shortreal` with single precision, `$shortrealtobits` and `$bitstoshortreal`.
- `d.size()` and `d.delete()` of dynamic arrays; the other methods are reported as not supported.
- Simple classes (members and `new` without arguments) can be declared in modules too. Constructors, and classes declared outside of the module, are reported by
  `vlog` with a clear message.
- **Changed:** the name of a generate block, `begin` block or `fork` that is already used in the same scope is an error of `vlog`.
- **Changed:** `vlog` warns about system tasks and functions that are not known; the simulation stopped at the call before without a warning.
- Programs with ports, parameters and generate blocks, connected like modules. Their procedures run after the design has settled in each time step, and the
  simulation ends when all of them have finished or have called `$exit`. **Changed:** a program without ports also ends the simulation now.
- The `type()` operator: `type(a) b;`, `type(a + b)`, `type(x)'(y)`, `localparam type T = type(p)`, comparisons (`type(T) == type(int)`) and
  `case (type(T))`, also in generate constructs.
- Deferred assertions `assert #0`, `assert final`, with `assume` and `cover` as well, in procedures and directly in a module: no reports of glitches, one report
  with the values of the last evaluation. Libraries must be compiled again.
- `$size`, `$left`, `$right`, `$low`, `$high`, `$increment` and `$bits` of a dynamic array give its present size; they crashed the simulator before.
- `timeunit` and `timeprecision` in modules, interfaces, packages, programs and files, and time literals such as `5ns` or `2.5us` in every expression.
- Event controls inside an assignment: `q = @(posedge clk) d;`, `q <= repeat (3) @(posedge clk) d;`, `->> @(posedge clk) done;`.
- Delays are rounded to the time precision: `#1.26` with `` `timescale 1ns/100ps`` waits 1.3 ns, not 1.26 ns.
- `a = #1 b;` reads `b` before the delay. It took the value `b` had after the delay.
- `wire #2 w = a;` uses its delay, and its drive strength when one is given. Both were ignored. The delay of a net that is not assigned in its declaration is still
  ignored, with a warning.
- A delay or an event control in a function is an error. The simulation repeated the function without end.
- `iff` in event controls: `always_ff @(posedge clk iff en or negedge rst_n)`, `@(negedge clk iff n == 2);`. Libraries must be compiled again.
- Null items: a `;` alone in a module, package or generate block, `if (W > 8) ; else $error("W");`, `endfunction;`.
- Streaming operators: `y = {<<8{a}}`, `{>>{a, b}} = c`, also with arrays, in `assign`, in constants and in casts. Libraries must be compiled again.
- `interface` and `modport`: ports of modules with or without a modport, arrays of interfaces, generic ports (`interface b`), parameters and type parameters,
  functions and tasks called through the port, `import` and expressions in modports. The interface can be compiled before or after the modules. Writing to an
  `input` of the modport, or using a name that is not in it, is an error. Libraries must be compiled again.
- `$fatal`, `$error`, `$warning` and `$info` in a module or a generate block, outside of a procedure: checks of the parameters when the design is
  loaded. After `$error` or `$fatal` the simulation does not start.
- Verilog system tasks: `$strobe`, `$monitor`, `$fmonitor`, `$sformat`, `$sformatf`, `$swrite`, `$writememh`, `$writememb`, `$test$plusargs`,
  `$value$plusargs`, `$urandom`, `$urandom_range`, `$dist_*`, `$dumpfile` and `$dumpvars` (a VCD file), `$printtimescale` and the missing file functions.
  `$readmemh` and `$readmemb` take addresses, ranges and comments; the formats of `$display` follow the standard, `%m` included.
- An error when two procedures, or a procedure and an `assign`, drive the same bit of a variable; a warning when they may.
- `find objects` and `examine -all` list the signals, generics, constants, parameters and variables of an instance with their values; `examine` and
  `describe` take them and their elements.
- GUI: Objects shows generics, constants, parameters, localparams, shared and process variables besides the signals, and a Value column
  that follows every run, step, force and restart; changed values are marked. Radix, filter by kind, sorting and the choice of columns
  are kept. (Needs the simulator of this version; with an older one the pane shows the signals as before.)
- GUI: **Force...**, **Clock...** and **Release** in the context menus of Objects and of the wave rows. The dialogs check the entries before
  they are sent and show the command, which also goes to the transcript for use in a script. The **Forces** dock lists what is forced.
- GUI: **Watch** dock for signals, variables and elements with values and a radix of their own, kept per design. Add from Objects, Wave,
  Locals, Source or by typing a path.
- GUI: breakpoint properties (condition, hit count, commands) from the Source gutter and the Breakpoints dock; `when` conditions in the
  same list, with add, edit, enable and delete. Both are kept per design. A run ended by a condition says which one and when.
- GUI: **Run to cursor** (Ctrl+F10, toolbar, Simulation and Wave menus, wave context menu).
- GUI: the value of a name as a tool tip in the Source dock.
- GUI: waveform files without a simulation, FST and VCD: File > Open waveform file, `lvdsim-gui run.vcd`, `vsim -view run.fst`, or a file
  dropped on the window. The file is read again when it changes; rows, cursors and zoom stay. Datasets can be VCD files too.
- GUI: Ctrl+drag zooms to a range, `C` between two cursors, Backspace and Shift+Backspace go back and forth through the zooms.
- GUI: cursors have names and can be locked; the distance between two cursors is also shown as a frequency.
- GUI: row names with the full path, the name alone or the last levels (Wave > Row names).
- GUI: select all, copy, paste and find rows.
- GUI: the wave window of each design and waveform file (rows, cursors, zoom, column widths, datasets) comes back at the next start;
  File > Restore the wave window of each design switches it off.
- GUI: fixed point radix, signed and unsigned (`-radix sfixed8`).
- GUI: File > Export waveform image writes the wave window as a PDF (shapes and text) or PNG, with light colours for paper.
- `wave zoom`, `wave cursor`, `configure wave`, `WaveRestoreZoom` and `WaveRestoreCursors` control the wave window.
- GUI: **Start simulation** dialog: top units with their kinds (configurations and several tops too), generics with types and defaults, SDF files,
  coverage, libraries, startup script and other options. It shows the `vsim` command and remembers the choices of each design. Library >
  Simulate... opens it, Simulate now starts at once.
- GUI: **Compile files** dialog (Tools menu) for VHDL, Verilog and SystemVerilog: order, library, standard, defines, include folders, options.
  It shows the `vcom` and `vlog` commands, errors go to the Problems dock, and the last compilations can be repeated.
- GUI: the Library dock creates, maps, unmaps and deletes libraries and compiles a unit again.
- GUI: projects are edited in the window: libraries, order, options of files, tests with generics, seeds and time limit, and settings.
- Plus arguments for the design: `vsim +FAST "+NAME=two words" work.tb` hands them to `$test$plusargs` and `$value$plusargs`, in batch mode, in
  the GUI (kept by Restart, a field in Start simulation) and in the tests of a project. Options of vsim such as `+acc` are taken out first.
- `when {condition} {commands}`, `nowhen` and `stop`; `bp file line -cond {condition} -hits n`. Names and values are written as in `force`.
- `onbreak`, `onerror`, `resume` and `abort` decide what a script does after a break or an error. `run -continue` goes on to the end of the
  run that a break ended, and a script can use `step` and look at values while a process is stopped.
- `vsim -c -do script.do` without a design: the script can call `vlib`, `vmap`, `vcom`, `vlog` and `vopt`, load a design with `vsim`, and
  load another one after it.
- `vopt top -o name`: there is no optimisation step, but `vsim name` finds the design with its options.
- `find signals` takes `-in`, `-out`, `-inout`, `-internal`, `-ports` and several patterns; `find instances`, `find blocks` and `find nets` are new.
- `examine` prints slices (`/q(3 downto 0)`) and whole records. `radix define` gives values names.
- `transcript on` and `off` show or hide the commands of a script; `transcript file` writes a log in batch mode.
- GUI: the console completes the new commands and their options.

### Changed
- **Libraries compiled with an earlier version must be compiled again.** The simulator says so when it finds an old one.
- **`vsim -c` gives exit status 1 when a failure ended the simulation** (`$fatal`, VHDL `severity failure`, the limit of delta cycles), also with `quit -f`;
  before, it was 0. `quit -code N` still gives N. The number in `$finish(N)` is not a status any more.
- SystemVerilog designs with many `always_comb` blocks and wide vectors run faster, 3.6 times on a processor core with a pipeline.
- A Verilog port connected to a variable follows it in the next delta cycle: after a `force` while the simulation is stopped, it shows the value
  after the next `run`.
- Unpacked arrays used as a whole where this is not allowed are errors; before, some operations used only the first element.
- Ctrl-C while a script waits or computes raises the Tcl error `interrupted` instead of ending the simulator.
- GUI: the transcript shows only the commands of the user and of the buttons, in the form a script would use (`run 100 ns`, not `run -json 100 ns`).
  The questions of the GUI itself and its start lines no longer appear.
- GUI: line breakpoints set by a script are no longer stored with the design, the script sets them again.
- GUI: Objects shows every element of an array of records in the row of the waveform, and one row for a Verilog name with capitals; names that differ
  only in case are told apart. Conditions take Verilog names with special characters (`when {/\a+b == 1}`).
- GUI: a saved window layout of an earlier version is replaced by the default layout once, because of the new docks.
- A saved wave format also keeps the column widths, the cursors and the zoom. Version 0.2 still loads the rows of such a file.
- `find signals /tb/*` without `-r` no longer lists the signals of the instances inside `/tb`; with `-r` it does.
- `vsim` options such as `+nospecify`, `+delay_mode_path` and `+maxdelays` are known: they give the usual warning and do not reach the design.
- GUI: Simulate in the Library dock is now Simulate now; it uses the options chosen for the design the last time.
- Scripts with `onerror` or `onbreak` can end with another exit status than in 0.2.1, which ignored both: `onerror {quit -f}` ends with 0 (use
  `quit -code 1`), `onerror {resume}` goes on after an error, `onbreak {...}` without `resume` ends the script at a break, with 0.
- The scripts of project tests run as with `vsim -c -do`: `onbreak`, `onerror`, `vcom`, `vsim` and `transcript file` in them work, results of commands are
  in the log.
- GUI: opening a project in another folder reads the library mappings of `lvdsim.ini` in that folder, as the tools do there; the mappings
  of the folder the program was started in no longer apply.

### Fixed
- The simulator crashed on Windows when its output was redirected to `NUL`.
- Verilog, wrong results without a message, all of them also in 0.2.1:
  - A `real` of another instance (`u.r`) was read as an integer in expressions.
  - `always @*` and `always_comb` did not react to signals that are used only in the items of a `case` (`case (1'b1) r[0]: ...`), in the initial
    value of a local variable or in a nested index.
  - The operands of `&&` and `||` had the width of the larger one: `~a && 1` was true for `a = 8'hff`.
  - `(^a) << 3` and other reductions inside a wider expression, items of different widths in a `case`, elements of signed arrays, widths of array
    elements, `{8'sb10000000}`, powers with a negative exponent, unsigned division of 64 bit vectors, division by zero of two-state values.
  - Vectors wider than 64 bits: `>>>`, writing a part of a local variable, unknown bits in `|w`, `&w`, `!w` and in conditions, two-state variables.
  - Variables of a named block lost their value between two activations.
  - An index that is an expression of genvars or parameters (`assign y[8*c +: 8] = ...` in a generate loop, `y[W-1]`) drove the whole variable:
    the other bits were `x`, or the simulation stopped with "multiple sources".
  - A range with the name of an enum as a bound (`y[7:SECOND]`) lost bits.
  - An output port that is a variable was `z` instead of `x` until it was written, and two of them on one net overwrote each other.
  - `final` procedures did not run after `$finish`, with a stop time or at the end of a script.
- Verilog code that was refused: functions of packages with an assignment pattern with member names (`'{valid: 1'b1, data: v}`), the same functions
  in constant expressions, members of constant structures as constants (`logic [K.width:0]`), `case` generate without the word `generate`, and
  generate branches that are not chosen but are not valid with the parameters of the instance.
- `@(a & b)` and `@(v[k])` with a variable index continued at every change of an operand, also when the value of the expression stayed the same.
  `@(posedge (a & b))` stopped with an internal error, and `@(posedge v[k])` used the first value of `k` for the whole simulation.
- An input port connected to a variable saw values that an `always_comb` assigns on the way to the final one: extra events, and an endless loop
  of delta cycles between two modules that answer each other.
- An `input logic` port was a variable and not a net: it was `x` and not `z` when left open, `always @*` did not run behind a port connected to a
  constant, and `release` kept the forced value. `input var logic` declares a variable. Two modules that answer each other through ports that are
  unpacked arrays no longer reach the limit of delta cycles. A procedure that assigns an `input` or `inout` net is an error.
- With `NVC_MAX_THREADS` above 10 the simulator stopped with an internal error and did not end. After an internal error the program now always ends.
- Functions and tasks of a module that were called from a generate block could read and write wrong variables, or stop the simulator.
- A macro in the argument of another macro (`` `ADD(1, `ADD(2, 3)) ``) was not expanded.
- `default:` in an assignment pattern for an array of structures gives the value to the elements when it has their type.
- The index of a signal of one bit is an error of `vlog`, and a module that contains itself is reported at a depth of 500 instances. Both stopped the simulator.
- `$size` and the other array queries of an array parameter in a constant gave 0 when the size depended on a parameter.
- A function called in the target of `+=`, `++` and similar, as in `a[f()] += 1`, was called twice. Now `a[i++] += 1` is accepted too.
- `'{default: 5}` for an array parameter of structures stopped the simulator. The value is now given to each member.
- A `localparam` with a width that depends on a parameter was 0, without a message, when its value was an expression such as `{4'h3, 4'h4}`, and all names of an
  enumeration with such a width were 0. A part of such a constant in another one stopped `vlog`. Compile Verilog libraries again to correct the constants in them.
- Flip-flops written as primitives without delays passed data through two stages on one clock edge, and one with its inverted output as input never stopped.
- Delays on gates (`and #2 g (...)`), which were ignored without a message, and on instances of primitives (`or_udp #(3, 5) u (...)`). The drive strength of gates was
  ignored too, and `buf` and `not` with several outputs drove only the first one. A net with a delay is `x` until the first delay has expired.
- A delayed assignment to a part of a signal, in VHDL and Verilog, could arrive too late when a neighbouring part changed in the meantime.
- `vlog -mfcu`: declarations outside modules, `` `timescale `` and `` `default_nettype `` are known in the files that follow. Without it, two files with such declarations
  replaced each other in the library ("depends on an obsolete version").
- An instance of a module where a port or signal has the same name as the module; `specparam` outside `specify` blocks and as limit of a timing check with a `` `timescale ``;
  `$width` without a threshold.
- `always_comb` and `always @*` in a generate loop listened to the whole array when they used only their own element, as in `w[i]` or `v[8*i+:8]`: two of them could
  wake each other until the limit of delta cycles. The same for an index that is a parameter.
- `{2048{1'b0}}` and other wide replications took a time that grew with the square of the width.
- `wand`, `wor`, `triand` and `trior` nets gave x for two different drivers, like a `wire`.
- `q <= #t v` changed `q` before the processes that run at that time, which read the new value: a register with a clock to output delay of half a
  period or of a whole period was sampled one edge too early. The same holds for `->> #t e`.
- `force` on a variable with a pending non-blocking assignment gave 0 instead of the forced value.
- The operand of a cast is evaluated with the width of the result: `9'(a + b)` lost the carry and `16'(a * b)` the upper half, without a message.
- Verilog system tasks in a second instance of a module printed the values of the first.
- Output of the design and of a script comes in the order it was produced, also in a file or a pipe.
- Breakpoints and steps stop at `if rising_edge(clk) then` when it is the only statement of a process, and at assignments of one signal to another. A
  breakpoint at an `if` or `case` counts once per execution.
- Elements of arrays of records have paths of their own (`/ra(0)/x`, also written `/ra(0).x`), and Verilog names that differ only in case are told apart.
- A port connected to a part of a signal shows and forces only that part. `UNSIGNED` and `SIGNED` values print as `"0101"` in VHDL-2008 designs. Values
  of integer types without negative values are no longer printed as negative numbers. `describe -json` gives the direction of Verilog ports.
- Verilog modules and VHDL entities instantiated as a component: `examine`, `force`, `describe`, `when` and breakpoints find what is inside by the path
  of the wave window (`/filt/d1`; `/filt/avg_filter/d1` still works), and Objects shows the values. The ports of such modules print as bits, not as numbers.
- Ending `vsim -c` from outside no longer leaves its simulator running.
- The wave window drew a short vertical line at time 0 for a signal that starts high, with the GPU renderer only.
- At some zoom positions the traces had a gap of one pixel column every 256 pixels, also buses that change about once per pixel.
- `vsim` runs every `-do` it is given, in that order, also in the GUI; before, it ran the first and ignored the others.
- GUI: saving a project keeps the comments, the unknown keys and the order of the file, and asks first when the file changed on disk.
- A project's `generic` values mean the same in a regression as in the GUI: quotes around a string are not part of it, `16#FF#` is 255.
- File and folder names with accented letters work on Windows in the tools and in the GUI; before, `vcom` and `vlib` could not find them.
- `do` and `-do` accept scripts with accented letters in their names and contents (UTF-8 or the encoding of the system).
- GUI: error lines are links also when the file name has spaces. The Library dock sees mappings that `vmap` changed without a restart.
- GUI: `--breakpoint file.vhd:36` finds a source of the design by its file name, as `breakpoint add` does.
- Rows of signals with escaped names (`\a.b`, `\x/y`) were lost when a saved wave format was loaded.
- GUI: the window could stay busy for good when a coverage refresh was asked for while the one at the end of the simulation was still
  being read (`--coverage-refresh` after `run -all` failed now and then).
- GUI: the hint of the command line no longer wraps into a second, half visible line.
- GUI: `--breakpoint` shows its command in the transcript without `-json`; in commands the window notes only the file name is a link.
- GUI: File > Exit shows Ctrl+Q instead of a key named "Exit".

## [0.2.1] - 2026-12-25

### Added
- `force` and `deposit` take values as scripts write them: `1`, `0`, `z`; for vectors based numbers and bit strings (`16#55`, `10#-5`, `x"55"`,
  `8'h55`, `zzzz0011`). Short values are filled, values that do not fit are errors. `force -deposit` works.
- `force` plays lists of values and times: `force /clk 0 0, 1 5ns -repeat 10ns` makes a clock, `force /rst 1 0, 0 100ns` a reset pulse, `-cancel`
  ends the force after a time. Times count from the present time and need a unit, except zero. `force` without a signal also lists the
  values still to come; `restart` plays the lists again.
- `force` works on Verilog nets and `real` variables.
- `bp file line [{commands}]` and `bd` set, list and delete breakpoints on source lines. `run @ <time>` runs to an absolute time.
- New tools `vdir` (list a library) and `vdel -all` (delete a library). `-version` and `-help` for every tool; `lvdsim-gui --version`
  and `--help`. `-l file` writes a log for `vcom`, `vlog` and `vsim -c`.
- `vsim +notimingchecks`, `vcom -check_synthesis` and `vlog -mfcu` take effect; `vcom -lvdpsl` reads PSL in comments.
- GUI: Help menu with the tutorial, the command reference and an About box with the versions in use.
- GUI: `delete wave` and `delete list` accept patterns; `add wave` and `add list` accept `-ports`, `-in`, `-out`, `-inout`, `-internal`.
- GUI: `--load-format`, `--dataset`, `--cursor`, `--send` and `--breakpoint` work in a normal window, not only with `--screenshot`.
- GUI: the program asks before changed wave rows are lost (File > Ask to save changed wave rows); Verilog and SystemVerilog sources
  have their own colours.
- SystemVerilog: port connections `.name` and `.*`, default values of input ports, and `logic`, `reg` and `real` variables connected to
  instance outputs.
- The packages contain the examples and the documents.

### Changed
- `examine` shows `unsigned`, `signed` and similar signals as bit strings, with `-radix` too, and reads `real` signals. `radix hex`
  sets the default radix of `examine`.
- `$now` is the time the simulation has reached, also when nothing happened at the end of the run.
- `force`, `noforce` and `deposit` between two runs act at the time the run reached; before, they acted at the time of the last event.
- `run -all` ends when only repeated forces are left and the design no longer reacts to them.
- `force /bus 7` on a vector is an error (write `10#7`); for Verilog `integer` variables `10` means ten.
- `quit -sim` in a `vsim -c` script unloads the design and the script goes on, so scripts that end with it return status 0; commands
  that need the design are errors after it. Typed in the GUI it ends the simulation and keeps the window.
- Commands without effect in lvdsim say so once per session; options without effect are listed in one warning.
- Kernel: merged upstream NVC up to `2e35844c9` (2026-12-13): elaboration option `--no-timing-checks`, basic checks of VITAL models, fixes for record
  conversions and aggregates, `'ACTIVE` in delta cycles and enumeration subtypes with `downto`. **Libraries compiled with an earlier kernel must be
  compiled again** (vendor libraries too).
- SystemVerilog: delays, event controls and `wait` inside `always_comb` and `always_latch` are errors; unpacked structs and unions and
  dynamic arrays give a clear "not supported" message instead of a crash.

### Fixed
- Wrong results in Verilog and SystemVerilog, silent until now: `i--` added one; `posedge` and `negedge` of a vector did not look at bit 0;
  shifts lost `x` and `z` bits; signed function results, hierarchical references and narrow signed port connections lost their sign; `int`,
  `bit` and similar types did not start at 0 and kept `x`; writes to members of local packed structs were wrong; a hierarchical read of an
  overridden parameter ignored its declared range. **Compile and elaborate Verilog designs again** to get the corrected behaviour.
- Verilog: recursive functions with `?:` no longer crash. `always_comb` and `always @*` work with enum literals, struct members, loops,
  `return` and assertions; `always_comb` always runs once at time zero.
- `vmap -del` removes the mapping. `delete wave <signal>` no longer empties the wave window.
- GUI: closing the window while a compile command was running could crash the program.
- GUI: clear messages when a file cannot be saved or loaded, when the simulator is not found (once, not twice) and when it ends
  unexpectedly. Typed `bp` and `bd` update the breakpoint list and the source margin.

## [0.2.0] - 2026-12-04

### Added
- Wave window: **cursor magnet**. A cursor placed or dragged with the mouse snaps to the nearest transition of the selected row(s) within
  8 pixels (a click selects its row first, so clicking next to an edge lands on it). Cursors moved by commands,
  edge and value searches are not snapped.
- GUI: **View Declaration / View Definition / View Instantiation / View Source** - double-click a signal in Objects to open the Source dock
  at its declaration (the name selected, the line flashing); a port merged with the signal it connects to shows its own port declaration.
  Sim: double-click (or View Definition) shows the architecture, module, block or generate statement of an instance, View Instantiation the
  statement in the parent. Processes (View Source), the Wave name column and List column headers (View Declaration), Locals (variables of
  the stopped process) and Library (double-click a unit: the open project's file, else the file nvc names; never a simulation; context menu
  View Source and Simulate) do the same. **Back / Forward** in the Source dock (toolbar arrows, Alt+Left, Alt+Right) walk the jumps.
  The Objects context menu is View Declaration, Add to Wave, Add to List, Add to Memory, Copy Path. Without a simulation or with a kernel
  that does not report locations the entries are greyed out with the reason as tool tip; missing source files are reported in the transcript.
  Kernel change set 42 (new pull request 10, needs 03 and 07): `describe -location` gives `file`, `line`, `column` of declarations and, for
  regions, `unit`, `unit_file`, `unit_line`, `inst_file`, `inst_line` (`docs/protocol.md`, "Source locations"); `describe` also accepts
  generics, constants and process variables by path; the block of a Verilog module instance has the location of the instance statement.
  New regress tests `descloc1`, `descloc2`, `descloc3`; GUI tests `test_source_navigation`, `test_view_declaration`;
  `lvdsim-gui --view-declaration PATH` for headless screenshots.
- GUI: **Break** (toolbar, Simulation > Break, Ctrl+Break) ends the run that is going at the simulation time it has reached; the status bar
  says `Interrupted at <time>`, Run goes on from there, commands typed meanwhile run after it. Pressed again while a process loops without a
  `wait` (the run cannot end), it offers to kill the simulator. Kernel change set 41 (in PR 07): Ctrl-C (SIGINT; Windows console Ctrl-C and
  Ctrl-Break) ends a run of the shell before its next time step instead of ending nvc, with the new run status `interrupted`
  (`docs/protocol.md`, "Interrupting a run"); `nvc -i` ignores it at the prompt. The GUI starts nvc in its own process group on Windows and
  sends it a console Ctrl-Break, on Linux SIGINT. New regress tests `tclbreak1`, `shellbreak1`; GUI test `test_break_run`.
- GUI: **the simulator has not exited yet** - when Stop, closing the window or a new start asks the simulator to exit and it has not after 3 s,
  a dialog offers Wait (another 3 s) or Kill, and says that killing loses the coverage counts when the simulation collects coverage. Headless
  runs and tests keep the automatic kill (`NvcSession::setWaitPolicy`).
- GUI: **row heights in pixels** for every wave row (bits, buses, analog traces, virtual buses, expressions, compare rows, dividers):
  **Height...** dialog (context menu and Wave menu, 12 to 800 px, Default button) for all selected rows, dragging a row's bottom border
  in the name or value column (live, Esc cancels), Alt+Up / Alt+Down (2 px steps). Analog traces scale to the height, bit and bus rows
  centre trace and text and use a smaller font when the row is lower than the font. One undo step per change; saved in layouts
  (`heightpx=`) and `.do` files (`add wave -height P` now sets the pixel height of any row; analog multiples of 22 stay lines);
  `lvdsim-wave-demo --height NAME PX`. GPU renderer: the first atlas of a row height is 16 MB instead of 64 MB, and atlases of heights
  no longer drawn are freed when all atlases would exceed 384 MB (they were kept until the device was released).

### Changed
- Wave window: **Add cursor** (`|+`) puts the new cursor exactly on the active cursor instead of the middle of the view (the middle only
  when there is no cursor yet); pressing on cursors that share a spot drags the active one.
- GUI: **double-click in Objects shows the declaration** instead of adding the signal to the wave window. Adding is Return, Add to Wave in
  the context menu, a drag, or `add wave`. Double-click on a Library unit opens its source (it only expanded the row before).

### Fixed
- **nvc gets a 128 MB unit heap by default** (`-M 128m`; nvc's own default is 16 MB), so elaborating a medium design no longer stops
  with "memory exhausted while creating unit" (nvc's hint names `-M`, which is not a `vsim` option). `-M` in `LVDSIM_NVC_OPTS` still
  takes precedence; the space is only reserved, unused parts are released.
- Shell scripts (`examples/*/*.sh`, `scripts/**/*.sh`) are executable in git, so `./run.sh` and `scripts/libs/compile_libs.sh` run as the
  docs show.
- nvc fork: a port map formal such as `x(0) =>` is no longer read as a type conversion when a type `x` is also visible; a component
  inside a library other than `work` (e.g. lvdlib) binds by default to an entity compiled into `work` (the
  elaboration stopped with "no suitable architecture for LVDLIB.<entity>").
- nvc fork: Verilog `begin ... end` directly inside a generate block or region (1364-2001 syntax) is accepted, so Xilinx's Block Memory
  Generator behavioral model (`blk_mem_gen_v8_4.v`) compiles and simulates.
- nvc fork: a Verilog port connected to a whole net (`.rx_valid(rx_valid)`) is visible inside its instance again: `examine`, `find`,
  `add wave /dut/u_rx/rx_valid` and the waveform dump found only the net in the parent.
- Wave window: **a bus value held for a long time lost its outline** (only its label and the fill of an unknown value were left)
  once the segment was more than 100000 pixels long: after a long run (`run -all`, many Run clicks) or deep zoom. Both renderers.
- Wave window: **zooming keeps the active cursor in place** while it is in view: Zoom in / Zoom out (toolbar, View menu, +/-,
  `wave zoom`) and Ctrl+wheel, which zoomed around the middle and the pointer whatever the cursor; zooming in on a cursor at 0 fs now
  stays at the start. Without a visible cursor the buttons zoom around the middle and the wheel around the pointer, as before.
- `examine`: a VHDL name written in upper case (`/dut/REG_DATA`) is found; `-radix hexadecimal` (and `octal`, `unsigned`, `decimal`;
  `-hex`, `-hexadecimal`, ...) applies to vectors, which were always printed in binary (`-hexadecimal` and `-radix unsigned` were
  syntax errors). Done in the command compatibility layer; `-json` is unchanged.
- `do` scripts (and `vsim -do`, batch and GUI) print the result of each command like the prompt, so `examine /x` in a script shows
  the value; commands separated by `;` count one by one, errors name the script file and line. `quietly` now hides the result.
- GUI: **placeholder text is readable on dark desktop themes**. Some themes (XFCE with the GTK platform theme) hand Qt a dark palette
  with black placeholder text once the window is shown, so the hints of Go to, the Objects filter, Find and the console were invisible;
  the application palette is repaired (Qt's default: text half way to the background) whenever the theme changes it. The Source line
  numbers and the Coverage dock use that colour instead of `Mid`, which such themes make equal to the background.
- Wave window: **dividers stand out**: a band across the name, value and wave columns with a line on top and bold text (was a thin
  line through the wave area), with both renderers.
- docs/building-linux.md: the kernel clone works without `kernel/nvc` (URL of the fork), and the native Debian 13 run is recorded.
- Kernel (change set 47, upstream bug, new pull request 11): Verilog `a || b` / `a && b` of two real comparisons stored a plain bool into
  a 4-state temporary. Since the upstream optimiser change merged for this release this crashed the compiler on the Xilinx `MMCME2/3/4`
  and `PLLE3/4` models; before, it gave random values (false duty-cycle warnings on `PLLE2`, false `SIM_CCLK_FREQ` error on `STARTUPE2/3`).
  New regress test `shortcircuit1`.
- GUI: **Stop during a run** ended the simulator only by killing it after 3 s (the shell read `exit` only when the run ended, which on a
  free-running clock is never; coverage counts and the end of the waveform were lost). Stop now breaks the run first, so the simulator exits
  normally.
- **Console commands no longer seem to hang after a stop**: a time breakpoint added (or deleted) while a process is stopped at a line or at
  a `$stop` now ends the resumed run there (kernel change set 40; the run went on to its old limit, for ever on a free-running clock,
  and every command typed afterwards waited behind it); after a `$stop` in a run started without line breakpoints Step Into / Over / Out
  are refused with a message instead of resuming a run that never stops again, and a line breakpoint set then says it applies from the
  next run. A command word that names a program (`pause`, `sort`, `more`, `cmd`) is an unknown command in the GUI instead of a program
  that read the shell's input and swallowed every later command. A command typed while a run is still going gets a one-line note that it
  waits for the run. Protocol: a JSON reply printed right after the prompt in the same read (the stop probe's `puts`) was given to the
  previous command, and half a prompt behind a held-back line was dropped (the session then stayed busy). `LVDSIM_SHELL_TRACE=<file>`
  logs every byte to and from the shell.
- GUI: **analog view of a virtual bus** - Format > Analog trace, Analog Settings, `add wave -vbus ... -format analog*` and a layout with
  `bus ... analog=` left a virtual bus drawn as a hex bus (the bus row had no numeric index). A bus now builds a min/max index from its
  composed value and draws exactly like a vector of the same bits (same values, auto range, manual range, zoom levels, live growth, restart,
  QPainter and GPU); X/U bits give no value, buses wider than 64 bits stay bus rows. `add wave -vbus` now accepts `-format analog*`, `-min`,
  `-max`, `-height` and the `.do` export writes them. Analog traces of signals and buses read the bits as two's complement when the radix is
  signed (before: only with the layout's `signed` flag).
- GUI coverage: the **Coverage dock fills when the simulation reaches its end** (`run -all`, `$finish`, `std.env.finish`), not only on
  Refresh coverage or when the session ends; a refresh keeps the selected instance. At the end of a session the counts the shell writes
  are always loaded (a stale time-stamp check could skip them and printed that "this nvc saves coverage only for batch runs").
- GUI coverage: **a new elaboration no longer overwrites the database the dock shows**: a restart in a new process or a new start waits
  for a running export and gives Save merged coverage and the HTML report a copy of the previous counts (before: they silently used the
  new, empty database, and the export could race the elaboration).
- GUI coverage: the database name given to nvc is **absolute** (`--cover-file`), so Refresh coverage still finds it after a project
  changed the working directory; when the working directory is **not writable** (a program folder) the database goes to the data folder
  instead of nvc stopping with "failed to open coverage database".
- GUI coverage: **sources of a database opened from another folder** (a batch run's relative names such as `src/top.vhd`) are found next
  to the database, so selecting an instance shows and annotates the source again.
- Coverage numbers: **excluded bins count as covered** as in nvc's report (exclude flag, and unreachable toggles/expression terms with
  `--cover=...,exclude-unreachable`); **record fields** in the toggle details read `r.a` (were `ra`); design units with an extended
  name containing `-` are shown correctly. An empty database (Verilog top: nvc collects VHDL coverage only) says so in the dock.
- Kernel: `coverage save -json` reports the time the simulation reached in `now` (it gave the end time of the last `run` command).
- `lvdsim-gui --coverage-refresh` (headless): Simulation > Refresh coverage after the `--send` commands.

## [0.1.5] - 2026-11-14

### Added
- **Projects and regressions** (docs/projects.md): a plain-text project file (`.lvdproj`: libraries, source files in compile order with
  per-file VHDL standard, Verilog defines and include directories, tests with generics, plus arguments, do scripts or inline
  commands, seeds, time-outs, expected output, waveform and coverage options). `lvdsim-cli compile` analyses only changed files and the
  files that depend on them, in dependency order (unit scanner for VHDL and Verilog, compile state with time stamps and content hashes in
  the library root); `lvdsim-cli regress` runs the tests as parallel batch simulations (`-j`, time-outs, pass/fail from the exit code,
  error/failure messages and an optional regular expression, per-run logs, `--rerun-failed`, `--junit` XML, merged coverage);
  `lvdsim-cli project import` builds a project from a compile `.do` script and `lvdsim.ini`; `project status`. Qt-free code in `tools/src`
  (`project`, `hdl_scanner`, `compile_plan`, `compile_runner`, `diagnostics`, `do_import`, `regression`, `project_cli`); a non-blocking
  `ChildProcess` with output to a file and kill of the whole process tree (job object / process group) in `process.hpp`.
- GUI: **Project** menu (new, open, recent, save, import compile script, compile out-of-date F7 / all, run regression, rerun failed);
  **Project** dock (libraries, files with status icons and the reason they are out of date, tests; compile all / out-of-date /
  selected, add, remove, reorder, simulate a test, regress), **Problems** dock (analysis messages, double-click opens the source line),
  **Regression** dock (results table, run all / selected / failed, stop, jobs, open log, open waveform as a dataset, merged coverage).
  Opening a project makes its directory the working directory and its libraries visible to simulations. Layout version 8.
- GUI: **Restart in the running simulator** (`restart -json`) when no library was analysed again since the start, else (or when the
  kernel refuses) a new process; an open project's changed files are analysed first. The wave window shows the new run from time zero,
  the event band and line breakpoint hit counts start again. **Simulation > Refresh coverage** (`coverage save -json`) shows the counts of
  the running simulation; databases are read through the JSON export, with the XML export as fallback for older kernels.
- Kernel (fork change sets 30 to 39, `kernel/upstream/30-*` to `39-*`): **SDF back-annotation and Verilog fixes** - `nvc -e --sdf=[min=|typ=|max=][INSTANCE=]FILE`
  annotates the VITAL timing generics of VHDL instances (`IOPATH`, `PORT`, `INTERCONNECT`, setup/hold/recovery/removal, width, period) and the
  timing check limits of Verilog instances; `vsim -sdfmin/-sdftyp/-sdfmax [inst=]file` now map to it (were unsupported); see docs/sdf.md.
  Verilog module path delays are not supported yet. Verilog `$setuphold`/`$recrem` are checked, timing check events honour `posedge`/`negedge`
  and limits follow the `timescale`. `$stop` ends a batch run (and waits at the prompt in `nvc -i`, stop reason `stop`), `$isunknown` works.
  The Verilog `altsyncram` of `altera_mf.v` now writes and reads back (nets driven during initialisation get an event at time zero; input
  ports driven inside the module or connected to an initialised `reg` keep their own net); all 113 `altera_mf.v` models run. Fixed crashes:
  a task with an output argument and a delay, two instances with an internal driver on an input connected to one `reg`, `describe` of a
  Verilog signal, `-g` of a `delay_length` generic.
- GUI: **Verilog `$stop` in the debugger** - the stop reason `stop` (change set 36) is read (`StopReason` in `StopReply`, was rejected as
  an unknown reason): the status bar says `Stopped by $stop at file:line`, Source marks the line, Call Stack and Locals are filled and
  Continue goes on after the `$stop`. In batch runs and regressions a `$stop` ends the run like VHDL `stop` and does not fail the test.
- Kernel (fork change sets 23 to 29, `kernel/upstream/23-*` to `29-*`): **more Verilog for the vendor libraries** - hierarchical task and
  function calls (`eva.GET_PARAMETER_VALUE(...)`, `ram_core0.initialize_mem_contents();`), rise/fall/turn-off delays on continuous
  assignments, `x`/`z` delays count as zero, unpacked array `localparam` with constant selects, a module instance as a generate block without
  `begin`/`end`, port ranges that depend on parameters, and `tri0`/`tri1` nets that pull when undriven. Verilog unisim: all 428 models compile,
  318 run (DCIRESET, DCM_SP). Altera `lpm_ver` (`220model.v`) and `altera_mf_ver` (`altera_mf.v`) compile; 33 of 33 and 108 of 113 of their
  models elaborate and run; `lpm_ram_dp` works, the Verilog `altsyncram` does not yet; `twentynm_atoms.v` and `cyclone10gx_atoms.v` analyse
  (19 of 66 models each run, the rest need encrypted modules). `altera_lnsim.sv` and `tennm_atoms.sv` still fail (docs/libraries.md). Change
  sets 23, 24 and 26 change the kernel library format: recompile the vendor libraries after updating nvc.
- Kernel (fork change sets 15 to 22, `kernel/upstream/15-*` to `22-*`): **Verilog gaps of the vendor simulation libraries** - `defparam`
  through instances and generate blocks (and parameters read through hierarchical names), hierarchical names into and between generate
  blocks (`g.u.x`, `gen[2].u.x`; XPM block RAM memories and FIFOs now elaborate and work), arrays of gate instances, `min:typ:max` timing
  check limits and part selects in specify paths, an empty last `$display` argument, specparams in timing checks,
  `$realtobits`/`$bitstoreal`, `function time` and `const` variables. Verilog unisim (Vivado 2022.2): 427 of 428 models compile (was 418),
  316 analyse, elaborate and run (was 303); see docs/libraries.md and docs/verilog-coverage.md. Change set 17 changes the kernel library
  format: recompile the vendor libraries with scripts/libs/compile_libs after updating nvc.
- Kernel (fork change sets 13 and 14): **coverage from the Tcl shell** - `nvc -i`/`--do` on a design elaborated with `--cover` load the
  database and write the run-time counts when the shell ends (so Simulation > Collect coverage gets real counts; the
  `coverage_integration_tests` shell case now runs instead of skipping); new shell command `coverage save [-json] [file]` for a snapshot
  during a session (writes never count twice; counts of runs separated by `restart` add up); `nvc --cover-export --format=json`, a
  versioned export with every bin's kind, location (file, line, column), hits, threshold and exclusion flags (`docs/protocol.md`).
- tools: `cov::parseExportJson` and `cov::parseExport` (either format), `exportArgs(..., ExportFormat::Json)`; `Bin` has `column`,
  `threshold` (`hit()` honours it), `excluded`, `userExcluded`; `Database::mask`.
- Kernel (fork change set 12, `kernel/upstream/12-shell-restart`): **`restart` in the Tcl shell** without a new process:
  `restart [-nobreakpoint] [-noforce] [-json]` starts the elaborated design again at time zero (about 22 ms against about 170 ms for a new
  `nvc -i` on a 10 000 signal design). Tcl procedures and variables, time breakpoints not reached yet, source line breakpoints and the
  values given with `force` are kept; FST/VCD dumps are written again; the live stream carries a new `R` record. Given while stopped at a
  source line it finishes the cycle and the interrupted `run`/`step` replies. A recompiled design is not reloaded (start a new process).
- libwave: `LiveReader` understands the restart record (`PollResult::restarted`, `restartCount()`): the store's values are cleared
  (`WaveStore::clearValues`, signals and ids stay); `Signal::generation()` makes `NumericIndex`, `ExpressionSignal`, `SignalCompare`,
  `ListIndex` and `MemoryImage` start again after a clear. `gui/sim`: `parseRestartReply`, `isRestartReply`, `restartCommand()`.
- **Coverage dock** (View > Coverage, Simulation > Show coverage): instance hierarchy with statement, branch, expression, toggle, FSM
  state and functional coverage as colour bars (rows include the instances below), filter, Uncovered only, and details of the selected
  instance (lines not covered, toggles per signal bit, FSM states). Selecting an instance or item shows its source with a count column
  and tinted lines in the Source gutter, next to the breakpoint marks. File > Open coverage (several `.ncdb` are merged), Save merged
  coverage (`nvc --cover-merge`), Coverage HTML report (`nvc --cover-report`, opened in the browser); Simulation > Collect coverage
  (setting `simulation/coverage`) elaborates with `--cover=... --cover-file=<top>.ncdb`. Databases are read through
  `nvc --cover-export --format=xml` by the Qt-free `lvd::tools::cov` (`tools/src/coverage.{hpp,cpp}`, also plans the nvc calls);
  `lvdsim-gui --coverage F --coverage-select PATH --coverage-uncovered --coverage-filter TEXT` for headless screenshots
  (docs/tutorial.md "Code coverage"). The simulator writes the run-time counts when its shell ends, and Simulation > Refresh coverage
  (`coverage save -json`) shows them during a session.
- `vsim -coverage` collects coverage (was accepted and ignored): `nvc -e --cover=<all kinds> --cover-file=<top>.ncdb`; new
  `-lvdcover KINDS` (words or letters `s b c/e f t`) and `-lvdcoverfile F`. `vcom`/`vlog` accept `+cover` and `+cover=<letters>`
  with a note that nvc selects coverage at elaboration. Simulation > Collect coverage now passes `-coverage` through the same
  translation (`planVsim`) instead of inserting nvc options itself.
- Kernel (fork change set 09, `kernel/upstream/09-shell-array-elements`): **writing memories from the shell**. `examine`, `force` and
  `noforce` take array elements (`/tb/mem(5)`, Verilog `/top/m(3)`); new `deposit [-json] signal value` (driving value deposit at the next
  delta cycle) and `readmem [-json] [-binary] file signal [start [end]]` (readmemh/readmemb file format, all words checked before any is
  written); `force -json`; `examine` prints Verilog variables (binary). Refused while stopped at a breakpoint. Fixes in the model: the force
  list of signals forced in part, deposits and released forces coming back after a nexus split, VHDL-93 `std_logic_vector` values.
- Kernel (fork change set 10, `kernel/upstream/10-generic-override-paths`): generic override paths through generate and block statements
  (`gen(1).u.W`), every override applies to all matching instances, `*` patterns, new `nvc -e --generic-default=NAME=VALUE`. `vsim -gNAME`
  now sets every instance without a generic-map value (and the top level), `-GNAME` every instance, `-g/tb/gen(1)/u/NAME` one generate
  iteration (was an error); docs/command-compat.md "Generic overrides".
- Kernel (fork change set 11, `kernel/upstream/11-shell-debugger-followup`): the live waveform stream is flushed when a process stops at a
  breakpoint, so the wave window shows data up to the stop; `breakpoint add file:line` rejects unknown files and lines after the last
  statement and moves a line without a statement to the next one (`-json` member `"requested"`).
- **Memory window** (View > Memory, `add mem`, Objects > Open in Memory window): the memories of the design (arrays of vectors or
  integers) in a list and one as an address/data grid with words per line, address and data radix, go to address, find value,
  the last written words marked, the contents at the wave cursor (time travel) or at the end of the run (live), previous / next
  write, and Save as a `$readmemh` / `$readmemb` file. libwave `lvd::wave::MemoryImage` (`lvdwave/memory.hpp`) indexes the
  element signals once (repeated values are no writes) and answers word-at-time, writes-at-time and find in O(log n);
  `bench_memory`: 64K words with 2 M writes, index 91 ms, a screen of 1024 words 0.55 ms, update per live poll 0.8 ms. The Objects
  pane groups the words of a memory under one item. Memories are recorded only on request: Simulation > Record memories
  (setting `simulation/recordArrays`) or `vsim -lvdarrays` (`--dump-arrays`). `view memory|list|...` shows docks from scripts.
- Kernel (fork change set 06, `kernel/upstream/06-shell-source-debugger`): **source line breakpoints and statement stepping** in the
  shell. `breakpoint add [-command script] file:line` stops a process when it starts the line (VHDL and Verilog); the shell then reads
  commands while the run is suspended; `run` resumes, `step [-into|-over|-out]` steps by statement; `stack` gives the call stack and
  `locals [-frame n]` the variables of process frames and of procedures that can wait (with parameters). All with `-json` (schema 1,
  new status `"stopped"`; docs/protocol.md "Source debugger"). No cost without line breakpoints (same intermediate code and interpreter loop); with a line breakpoint set the design runs
  in the interpreter. Fixes a double free in the shell's value printer when a subtype and its base type are both printed.
- GUI protocol readers for the source debugger (`gui/sim/parsers/json_replies.hpp`: `isStopReply`, `parseStopReply`, `parseStackReply`,
  `parseLocalsReply`, `parseLineBreakpointAdded`, `parseLineBreakpointList`; `parseBreakpointList` skips line breakpoints) and the
  command builders `gui/sim/debug_commands.hpp`.
- **Source debugger in the GUI** (uses change set 06): click in the Source gutter (or F9) to set or remove a line breakpoint (red dot;
  red ring when disabled; grey when the shell refused it or the line has no statement). Line breakpoints are kept per design in the
  settings and set again before the startup script at every start and restart; ones typed in the transcript join the list. When a
  process stops, the Source dock opens the file with a yellow arrow on the line and the status bar says `Stopped at tb.vhd:28 in
  /accumulate`. Debug menu and toolbar: Continue (F5), Step Into (F11), Step Over (F10), Step Out (Shift+F11), enabled only when they
  apply; Run with a time and the cycle steps are disabled while stopped, and a command the shell refuses then shows its error in the
  status bar. New docks **Call Stack** (select a frame: green arrow on the call, its variables in Locals) and **Locals** (name, type,
  value; aggregates expand into fields or elements; values changed since the last stop in red). The Breakpoints dock lists line
  breakpoints after the time breakpoints, with enable check box, hit count and state. A stop inside a `-do` script is noticed too.
  Headless options `--breakpoint FILE:LINE` and `--frame N`. `run` without a time and `run -continue` of the command layer resume a
  stopped run. Tests: `test_source_debugger` (headless) and `test_debug_session` (real kernel).
- **Expression signals** in the wave window: rows computed from other signals (`valid and ready`, `bus = 16#3F`, `cnt > 100`,
  `data(15 downto 8) & valid`, `signed(x) < 0`; VHDL-style operators with C spellings, slices, concatenation, nine-valued logic,
  reals and enumeration text). libwave `lvd::wave::Expression` / `ExpressionSignal` (`lvdwave/expression.hpp`): parser, type
  checker and incremental evaluator whose result is an ordinary `Signal`, so renderers, LOD, the searches, analog display and the
  List window use it unchanged; live runs are followed incrementally. GUI: **Add expression signal...** dialog with validation
  (error and column while typing), edit by double-click, undo; saved in the layout (`expr`) and the wave format; `add wave -expr {...}`
  and `add list -expr {...}` from the console. `bench_expression`: 18-103 ns per evaluated time step over 1 M changes per input.
- **Datasets**: File > Open dataset... opens finished FST files next to the simulation (`lvd::wave::WaveSpace`, names `ref:/tb/x`;
  other time units converted with `retimeStore`; a file the simulation is writing is refused). Dataset rows from `add wave ref:/...`,
  the context menu (**Add from dataset**) and expressions; each row ends where its own waveform ends.
- **Waveform compare**: compare rows (red, high while two signals differ) from **Compare with dataset**, **Compare waveforms...**
  (whole waveforms or one scope, with a summary) and `add wave -compare [-tolerance T] REF TEST`; **Next / Previous difference**.
  libwave `SignalCompare` (incremental, time tolerance, L/H equal 0/1), `compareStores`, `findDifference`, `parseDuration`.
- Headless options `--dataset NAME=FILE` (lvdsim-gui and lvdsim-wave-demo), `--wave-op` commands `expr`, `compare-with`,
  `compare-datasets`, `difference`; docs/expressions.md.
- Wave window **edge navigation**: next / previous edge of the selected rows with Left/Right, **Tab / Shift+Tab** and the toolbar; an
  edge kind button (any, rising, falling; rising and falling on single-bit rows and bit rows). Repeated values and glitches inside one
  time step are not edges. Status bar message when there is none (`WaveWidget::jumpToEdge(dir, kind)`, `navigationMessage`).
- **Find Value** dialog (toolbar, Ctrl+F; F3 / Shift+F3 repeat): equals / not equals a value in the row's radix (hex, octal, binary,
  decimal, ascii; X, Z, U and `?` for any digit), or a threshold crossing (rising, falling, either) on numeric rows; forward or backward
  from the active cursor, optional wrap (off by default). Works on signals, bit rows and virtual buses.
- libwave **search** (`lvdwave/search.hpp`): `findEdge`, `findValue`, `ValuePattern`, `BitsSequence`; binary search for the start,
  crossings skip blocks with the `NumericIndex` min/max pyramid. Catch2 tests against brute force; `bench_search` (1 M changes: next edge
  0.4 us, full value scan 4.8 ms, crossing with index 1.8 us).
- **List** dock (View > List, `add list`, drag from Objects): time plus one column per signal, rows on any change, on a trigger signal
  or at a strobe interval, values in each column's radix, changed values bold; header menu for radix, move, remove, trigger; Ctrl+C,
  **Export CSV...** (UTF-8, time unit in the header); cursor sync with the wave window both ways; live growth. Rows are not built:
  `lvd::wave::ListIndex` merges the change lists with a checkpoint every 1024 rows (1 M rows indexed in 4 ms release, 55 ms debug).
- `add list` and `delete list *` now act in the GUI (they were accepted without effect).
- `--wave-op` commands `edge next|prev [any|rising|falling]` and `find next|prev VALUE [condition]` for headless screenshots.
- Objects pane: **drag signals to the wave window** (one, many, or a scope for all its signals). Custom mime type
  `application/x-lvdsim-signal-paths` (JSON list of `add wave` paths) plus `text/plain`; drag picture with names and count. The wave
  window accepts the drop on the name column, the value column and the wave area with the row drag's blue line and "into group"
  highlight, appends below the last row, scrolls near the edges, shows "not allowed" elsewhere. The drop runs the `add wave` machinery
  (`lvd::wave::applyAddWave`), selects the new rows and is one undo step (`WaveWidget::dropSignals`, `signalDropTargetAt`).
- Objects pane: **port direction icons** (input, output, inout, buffer, internal, unknown) drawn as vectors (`gui/app/port_icons.*`), with
  tooltips; `lvd::gui::PortMode`, `ObjectsPane::setPortModes`, optional `"mode"` member of `describe -json` (`parseDescribeReply`,
  docs/protocol.md "Port mode"). The kernel reports them now (see below).
- Kernel change set 04 (working tree of `kernel/nvc`, PR folder `kernel/upstream/04-shell-port-mode`): port modes in `describe -json`
  (`"mode"`) and in the live stream (`D` record after each `V`); `LiveReader` and `loadFst` store them per entry
  (`lvd::wave::PortDirection`, `Signal::direction()`), and the Objects pane shows them without any request.
- Kernel change set 05 (`kernel/upstream/05-live-stream-run-end`): the live stream ends each run with the time the run reached, so the
  end of data and Follow use the run end (`run 100 ns` with the last event at 40 ns ends at 100 ns), and `run <time>` counts from it.
- Wave window: a horizontal scroll bar for time (range = the run known to the store, grows while live; thumb = visible window) and a
  dark-themed vertical bar for rows (name, value and wave columns scroll together; 10 000 rows tested). Hit testing of rows is now a
  binary search.
- Wave toolbar: a checkable **Follow simulation (stay at end)** button (also View > Follow simulation, Ctrl+Shift+F, saved as `wave/follow`).
  It keeps the right edge of the view at the end of the live data with the current zoom width. Manual panning, Home/End, Go to and
  Zoom full turn it off; zooming keeps it on with the end pinned.
- **Analog Settings...** dialog (context menu of analog rows, Wave menu): auto range or manual Min/Max with validation, one undo step,
  saved in layouts and `.do` files. Values outside a manual range are clipped to the row edges (QPainter and GPU).
- `lvd::wave::resolveAnalogRange`, `analogFraction`, `analogRangeError`; `add wave -min/-max` now ignores invalid pairs.
- `--wave-op` commands `follow`, `zoom`, `scroll-time` and `analog-range` for headless screenshots.
- **Console comfort** in the Transcript dock: persistent command history per user (settings `console/history`, last 1000, no
  duplicates), Up/Down, **Ctrl+R** history search, Transcript > Command history... dialog (filter, insert, run, clear); **Tab
  completion** of command names (built-in list plus the shell's `info commands`, asked once on the first command-name Tab and again
  after `proc`/`do`/`source`), sub-commands, options and `-radix` values of the common commands, design paths from the waveform
  hierarchy as the shell names them (`/u_sub/a`), and file names for `do`/`source`/`vcom`/`vlog`, with a popup when ambiguous;
  **multi-line input** (Shift+Enter; Enter on an unfinished command continues on a `>` line, decided in the GUI like `info
  complete`; pasted lines are sent one by one, a command spanning lines goes to the shell as one `eval "..."` line); transcript
  lines coloured by `** Error` / `** Warning` / `** Note`, `file:line` and Tcl `(file "x.do" line N)` references as links that open the
  Source window, Ctrl+F find bar (F3, Shift+F3, wraps), Save transcript, Clear, Copy without prompts, line cap setting
  `console/maxLines` (20000); `.do`/`.tcl` files dropped on the console run with `do`, Transcript > Run do file... and Recent do
  files (10). New Transcript menu. Classes `ConsoleInput`, `ConsoleCompleter`, `ConsoleHistory`, `ConsoleHistoryDialog`,
  `gui/app/console_text.hpp`. The appender inserts each output chunk at once instead of line by line: `bench_transcript`, 1M lines
  in 4 KB chunks with the 20000-line cap, 10.9 s (92k lines/s, slowest append 4.6 ms) against 75 s (slowest 245 ms) before.
  Headless options `--complete TEXT`, `--crop-dock NAME`, `--dock-height NAME H` of `lvdsim-gui`. Tests: `test_console_text`,
  `test_console`, `test_console_session` (real kernel). The shell protocol is unchanged.

### Fixed
- `vsim -g<name>=<value>` and `-G<name>=<value>` (value joined to the option) no longer warn "option not supported"; they reach the
  elaboration (`nvc -e -gNAME=VALUE`) in batch mode and in the GUI. Hierarchical names (`/tb/u/WIDTH`), quoted strings and based
  integers (`16#FF#`) are translated; limits of the kernel's override (top-level only for plain names, no generate paths) are in
  docs/command-compat.md.

### Changed
- Kernel (fork change set 07, `kernel/upstream/07-wave-changed-elements`): arrays in the waveform (`--dump-arrays`, Record memories) are
  written element by element only when an element changes: a 64K word RAM written every clock, 20 us, live stream 5.35 GB / 21.5 s before,
  5.8 MB / 0.35 s after; FST 1.59 s before, 0.39 s after (same content).
- Kernel (fork change set 08, `kernel/upstream/08-verilog-memory-dump`): Verilog memories are recorded word by word (`m[3][7:0]`) with
  `--dump-arrays` and left out otherwise (they appeared as one vector holding word 0).
- The saved window layout version is 4 (List dock): a layout saved by an older build is ignored once.
- Edge navigation skips changes that repeat the previous value (it used to stop at every recorded change).
- The wave area is shorter by the height of the horizontal bar (`WaveWidget::rowsBottom()`); the first live `dataChanged` no longer
  treats a freshly attached store as "showing the end".

