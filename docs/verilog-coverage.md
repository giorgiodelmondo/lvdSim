# Verilog and XPM coverage of the lvdsim kernel

Evaluation of the Xilinx Verilog simulation models and XPM with the lvdsim fork of NVC (1.24-devel, evaluated on the former base commit 386a23083; the kernel is now the `lvdsim` fork branch on 4e41ba459
plus the changes of `kernel/PATCHES.md`; numbers such as 0007 name the retired patches, mapped there under "Old patch numbers"). Run on Windows 11 with Vivado 2022.2 (`data/verilog/src/unisims`, `data/verilog/src/glbl.v`,
`data/ip/xpm`). Nothing from Xilinx is copied into this repository; every test compiled into a temporary directory.

## Method

Per model (428 files in `unisims/`, one module each):

1. **analyse**: `nvc -a FILE.v` into one library together with `glbl.v`.
2. **elaborate**: `nvc -e MODEL glbl`, the model as top level next to `glbl` (a second top level, as `vsim work.top work.glbl`).
3. **run**: `nvc -r MODEL --stop-time=1us` with every input left unconnected.

"ok" therefore means the model is accepted and does not stop the simulator; it says nothing about behaviour. Behaviour was checked by hand
only for the primitives in the second table and for the XPM blocks.

## Result for the 428 unisim models

Updated 2026-11-14 with the kernel change sets 23 to 29 (`kernel/PATCHES.md`): all 428 models analyse, 318 analyse, elaborate and run (section
"Change sets 23 to 29"). Updated earlier the same day with the change sets 15 to 22: 427 models analyse, 316 analyse, elaborate and run. The tables below
are the state before them; "Change sets 15 to 22" further down lists what changed.

| Result | Models | Reason |
|--------|-------:|--------|
| ok (analyse, elaborate, run 1 us) | 303 | LUT1 to LUT6 and LUT6_2, FDRE/FDCE/FDPE/FDSE, LDCE/LDPE, MUXF7/8/9, MUXCY/XORCY, CARRY4/8, all BUFG variants, IBUF/OBUF/IOBUF families, IDDR/ODDR, ISERDES(E1), OSERDES, IDELAY/ODELAY, SRL16E/SRLC16E/SRLC32E, RAM32/64/128/256/512 distributed RAMs, RAMB18/36 (E1, E2, E5), FIFO18/36 (E1, E2), URAM288, DSP48E2 and the DSP58/DSP_* family, MMCM and PLL (see below), XADC, STARTUPE2, ... |
| does not analyse | 10 | see next table |
| does not elaborate: needs `SIP_*` | 74 | The model is a wrapper around an IEEE 1735 encrypted `SIP_*` module (gigabit transceivers, PCIe, hard IP, clocking and I/O blocks of UltraScale+ and Versal). Those are in Vivado's secureip folder and encrypted; encrypted IP is out of scope |
| does not elaborate: needs `B_*` or `BM_*` | 35 | Same, secureip wrappers (ISERDESE2, OSERDESE2, GTHE2/GTPE2/GTXE2, PCIE_2_1/3_0, NoC blocks, DDRMC) |
| does not elaborate: `defparam` | 2 | BUFHCE, OSERDESE1: "this Verilog statement is not currently supported" (`defparam inst.PARAM = ...`) |
| does not elaborate: needs an unit that does not analyse | 2 | ICAPE2, ICAPE3 need SIM_CONFIGE2/3 |
| fails when run | 2 | DSPFP32: `$realtobits` is not registered; STARTUPE3: `V_HIER_REF in vlog_get_dim` (hierarchical reference as array dimension) |

Models that do not analyse:

| Model | Message |
|-------|---------|
| DCIRESET | `unexpected ;` while parsing a primary |
| DCM_ADV, DCM_SP | `min:typ:max` triple in a `$setuphold` timing check |
| DSP48E1, SIM_CONFIGE2, SIM_CONFIGE3 | an array of gate instances (`buf b[3:0] (...)`) |
| FRAME_ECCE3 | an array of pull gate instances |
| GTXE2_CHANNEL | a range in a specify terminal descriptor |
| SYSMONE1, SYSMONE4 | `unexpected )` while parsing an expression |

## Change sets 15 to 22 (2026-11-14)

Same method, Vivado 2022.2, kernel `kernel/nvc/build-k7` (fork working tree with change sets 04 to 22), scripts `D:/tmp/lvdsim-s7/scan_unisim.sh` and
`elab_unisim.sh`:

| Result | Before | After |
|--------|-------:|------:|
| analyse | 418 | 427 |
| ok (analyse, elaborate with `glbl`, run 1 us) | 303 | 316 |
| does not elaborate: needs an encrypted `SIP_*`, `B_*` or `BM_*` module | 109 | 110 (`GTXE2_CHANNEL` now analyses and needs `B_GTXE2_CHANNEL`) |
| does not analyse | 10 | 1: `DCIRESET` (`assign #(100000, 0) LOCKED = ...`: rise and fall delays on a continuous assignment) |
| fails when run | 2 | 1: `DCM_SP` (`illegal negative delay -1 fs`: `assign #(period_50)` with `period_50` still `x`; the standard treats an unknown delay as zero) |

Newly working: `DCM_ADV` (min:typ:max timing check limits, change set 15), `SYSMONE1`, `SYSMONE4` (empty last argument of `$display`, 16), `DSP48E1`,
`FRAME_ECCE3`, `SIM_CONFIGE2`, `SIM_CONFIGE3`, `ICAPE2`, `ICAPE3` (arrays of gate instances, 17), `STARTUPE3` (bit select of a hierarchical name, 18),
`BUFHCE`, `OSERDESE1` (`defparam`, 19), `DSPFP32` (`$realtobits`, 21). `DCM_SP` and `GTXE2_CHANNEL` now analyse (15).

XPM: `xpm_memory_sdpram` with `MEMORY_PRIMITIVE("block")` writes and reads back eight words, `xpm_fifo_sync` with `FIFO_MEMORY_TYPE("block")` passes
eight words in order (references into generate blocks, 18; `force`/`release` of `gen_rd_b.doutb_reg` also needs change set 02, which the fork has).
Both failed before with `cannot find 'gen_rd_b' in hierarchical identifier`.

## Change sets 23 to 29 (2026-11-14, later)

Same method, kernel `kernel/nvc/build-k8` (fork working tree with change sets 04 to 29), scripts `D:/tmp/lvdsim-s8/scan_unisim.sh` and
`elab_unisim.sh`, results in `D:/tmp/lvdsim-s8/scan-before` and `scan-final`:

| Result | Before | After |
|--------|-------:|------:|
| analyse | 427 | 428 |
| ok (analyse, elaborate with `glbl`, run 1 us) | 316 | 318 |
| does not elaborate: needs an encrypted `SIP_*`, `B_*` or `BM_*` module | 110 | 110 |
| does not analyse | 1 (`DCIRESET`) | 0 |
| fails when run | 1 (`DCM_SP`) | 0 |

`DCIRESET` (`assign #(100000, 0) LOCKED = RST ? 1'b0 : 1'b1;`) needs rise and fall delays on a continuous assignment (change set 24); `DCM_SP`
(`assign #(period_50) ...` while `period_50` is still `x`) needs an unknown delay to count as zero (25). Neither model's behaviour was checked
beyond the 1 us run with open inputs.

## The primitives asked for

Tested with `glbl` as second top level, once from a Verilog testbench (`examples/xpm_unisim/src/tb_unisim.v`, self checking) and once from
a VHDL design (`examples/xpm_unisim/src/xpm_demo.vhd` and scratch designs).

| Primitive | Verilog top | VHDL top | Notes |
|-----------|-------------|----------|-------|
| FDRE | works | works | Q follows D after one clock once `glbl.GSR` is released (100 ns); `INIT` is an integer generic in VHDL. Needed patches 0007 (GSR delay was 100 ps), 0012 (output half a clock late) |
| LUT6 | works | works with a wrapper | the 64 bit `INIT` cannot be an integer generic: `lut6_and.v` sets it. LUT1 to LUT5 take the generic directly |
| BUFG | works | works | |
| IBUF | works | works | |
| SRL16E | works | works | output delayed by the address (checked: four clocks for address 3) |
| RAMB18E1 | works | works | write on port B, read back on port A (`7SERIES`, 18 bit). A read of the address that is written on the other port prints the model's collision message |
| MMCME2_ADV / MMCME2_BASE | partial | not tried | analyses, elaborates, `LOCKED` rises after 1.3 us for a 100 MHz input, but the outputs are not right: with CLKFBOUT_MULT_F=8 and CLKOUT1_DIVIDE=16 (expected 20 ns period) CLKOUT1 gave 11 edges in 855 ns after lock with one spacing of 200 ns, and the model warns that the measured CLKIN1 period differs from the attribute. Needed `$realtime` (0007) and the sensitivity fix (0010). Not usable for timing yet; use the VHDL unisim MMCME2_ADV (`examples/vivado_unisim`) |

All other primitives of the first table were only smoke tested (no inputs driven).

## XPM

`xpm_cdc.sv`, `xpm_fifo.sv` and `xpm_memory.sv` compile with `vlog -sv`; `xpm_VCOMP.vhd` (component package) compiles with `vcom -2008`.
All instances below were run from a VHDL top with `glbl` as second top level.

| Block | Result |
|-------|--------|
| xpm_cdc_single | works (4 stage synchroniser, `SRC_INPUT_REG`) |
| xpm_cdc_gray | works |
| xpm_cdc_array_single | works |
| xpm_cdc_pulse | works |
| xpm_cdc_handshake | works (external handshake) |
| xpm_cdc_async_rst, xpm_cdc_sync_rst | work (elaborate and run, reset passes through) |
| xpm_fifo_sync, `FIFO_MEMORY_TYPE` "distributed", std and fwft read mode | works: eight words written and read back in order, empty and data_valid as expected |
| xpm_fifo_sync, "block" or "auto" | failed to elaborate before change set 18 (`cannot find 'gen_rd_b' in hierarchical identifier`); "block" works since (eight words in order) |
| xpm_memory_sdpram (block) | same; works since change set 18 (write and read back) |
| xpm_fifo_async, xpm_fifo_axis and other FIFOs, xpm_memory_tdpram/spram/sprom/dprom | compile; not run |

## What had to change in the fork

| Problem seen | Patch |
|--------------|-------|
| `cannot find 'glbl' in hierarchical identifier`: NVC already elaborates `nvc -e top glbl`, but running the result (`-r` after `-e`) crashed on the first reference to the second top level | 0006 |
| `#(ROC_WIDTH)` in glbl.v was taken as femtoseconds (GSR released after 100 ps instead of 100 ns); `$time` returned femtoseconds; `$realtime` missing | 0007 |
| VHDL component bound to a Verilog module in another library: `is not a VHDL design unit`; Verilog children looked up in the wrong library | 0008 |
| VHDL string generics (`FIFO_MEMORY_TYPE => "distributed"`) rejected; unmapped generics with a default crashed | 0009 |
| `always @(*)` with a procedural `assign` (xpm_memory) or a real constant (MMCM) stopped with a fatal error | 0010 |
| `assign glbl.PLL_LOCKG = ...` and `force gen_rd_b.x = ...`: "target cannot be driven by continuous assignment" | 0011 |
| every unisim flip-flop updated half a clock late (`assign Q_out = INIT` / `deassign Q_out` on GSR left a second source on the nexus and the non-blocking update waited for the next event) | 0012 |
| a Verilog module instantiating a unisim model from another library (`-L`) | 0013 |

lvdsim side: `vsim` accepts several design units (`tools/src/translate.cpp`, `docs/command-compat.md`).

## Change sets 30 to 39 (2026-11-14, night)

Kernel `kernel/nvc/build-k9` (fork working tree with change sets 04 to 39), scripts `D:/tmp/lvdsim-s9/scans.sh` (the scripts of
`D:/tmp/lvdsim-s8`), before = the build of the end of the previous session (copy `D:/tmp/lvdsim-s9/k-before`), results in
`D:/tmp/lvdsim-s9/scan-*`, `alt-*`, `smoke-*`. The unisim counts do not change (428 analyse, 318 run 1 us); `altera_mf.v` goes from 108 to
113 of 113 models (`$stop` of `altddio_bidir`, `altddio_in`, `altddio_out`, `altpll`, change set 30; `$isunknown` of
`altera_syncram_derived_forwarding_logic`, 31).

New Verilog in the kernel:

| Construct | Change set | Before |
|-----------|------------|--------|
| `$stop` (batch: ends the run; `nvc -i`: waits at the prompt, 36) | 30, 36 | fatal "system task $stop not registered" |
| `$isunknown` | 31 | fatal "system task $isunknown not registered" |
| `always @(net)` sees the value a continuous assignment, gate, port or `tri0`/`tri1` pull gives a net at time zero | 32 | never ran |
| input port with a driver inside the module (`assign (pull0, pull1) a = 1;`) connected to a variable | 33 | changed the variable; two instances: fatal `I_TYPE` |
| input port connected to a variable with a declaration initialiser: the port net changes at time zero | 33 | no event |
| task with `output`/`inout` arguments and a delay | 34 | access violation (Windows) |
| `$setuphold`, `$recrem` | 37 | parsed and ignored |
| `posedge`/`negedge` of timing check events | 37 | every change was an event |
| timing check limits in units of the `timescale` | 37 | taken as femtoseconds |
| SDF back-annotation of timing check limits (`docs/sdf.md`) | 38 | `--sdf` warned "not yet supported" |

The Verilog `altsyncram` of `altera_mf.v` (which goes to `altera_syncram_derived`) now writes and reads back: `D:/tmp/lvdsim-s9/smoke-src/tb_alt_mem.v`
passes (eight words, `lpm_ram_dp` and `altsyncram`). The causes were in the kernel: the model copies its inputs in `always @(clocken0)
clocken0_dly <= clocken0;` blocks, and the open `tri1 clocken0` got its value during initialisation without an event, so the clock enable stayed
`x` (32); the address input was collapsed onto the testbench's `reg [3:0] wa = 0`, which never changes at time zero, so word 0 was never
written (33).

## Change sets 48 to 61 (2026-12-25)

469 self-checking cases (192 Verilog, 260 SystemVerilog, 17 mixed with VHDL), run on plain upstream `2e35844c9`, on the fork before
(`6c7e96dd1`) and after (`112c2c71b`):

| | upstream | before | after |
|---|---:|---:|---:|
| works | 143 | 162 | 202 |
| clear rejection | 64 | 54 | 57 |
| misleading message | 181 | 175 | 161 |
| wrong result | 73 | 71 | 49 |
| crash | 8 | 7 | 0 |

No case became worse. New: `--`, edges of vectors, shifts with x/z, signed function results and hierarchical references, two-state types,
members of packed structs, `.name` and `.*`, defaults of input ports, variables on output ports, `always_comb` with enum literals, members,
loops and `return`.

Still not supported, with a clear message: unpacked unions. **Not reported: two drivers of one variable.** Most of
the 49 wrong results that remain are array copies, comparisons and patterns, gate delays and strengths (corrected later), `wand`/`wor` (corrected later, see "Wired nets"), forms of `$readmem` and
notifiers of timing checks (corrected in change set 279). x and z are not converted to 0 in two-state vectors above 64 bits.

The vendor models give the same result, model by model, as before. They mostly run with open inputs, so this shows that nothing broke, not
that the corrections matter inside the models.

## Limits found, not fixed

- A Verilog parameter is a VHDL integer (32 bit) or string generic. Parameters wider than 32 bits (`INIT` of LUT6, RAMB `INIT_xx`) cannot be
  set from VHDL; wrap the primitive in Verilog.
- Hierarchical references into generate blocks (`gen_rd_b.clkb_int`), `defparam`, arrays of gate instances, `min:typ:max` in timing checks and
  `$realtobits` were missing; change sets 15 to 21 add them (2026-11-14); rise/fall delays on continuous assignments and unknown delays
  treated as zero followed (24, 25). Delays on gate instances
  followed in change set 254; module path delays, notifiers, `$width` and `$period` in 279. Still missing: SDF `IOPATH` for Verilog cells, `$skew`,
  `$nochange`.
- An ANSI input port without a separate net declaration (`module m(input a); assign a = ...;`) cannot be driven inside the module
  ("'a' cannot be driven by continuous assignment"); declare it as `input a; wire a;`.
- `$time` is rounded to the nearest unit of the calling module, ties round up (6.5 ns under a 1 ns unit gives 7), both in the fork and in the upstream branch `pr/verilog-timescale`; `$realtime` keeps the fraction. Measured values (under `1ns/1ps` 0.4 ns gives 0, 0.5 gives 1, 16.4 gives 16, 16.5 gives 17, 16.6 gives 17, 17.5 gives 18; under `10ns/1ns` 1.5 units gives 2, 1.6 gives 2, 2.4 gives 2, 4.1 gives 4, 5.6 gives 6). The wording of the standard was not checked. Before 2026-11-07 the fork truncated.
- The shell cannot see the signals of the second top level (`/glbl/GSR`).
- The shell command `exit` (and so `quit`) does not return for some mixed designs: a VHDL signal vector connected to a Verilog `output [n:0]`
  net. Minimal case: `module m1(input a, output y, output [7:0] k); assign y = ~a; endmodule` instantiated from VHDL with `k` connected,
  then `nvc -e t --do exit`. It also happens with the build before patches 0006 to 0013 (checked with a build of the base plus 0001 to 0005), so
  it is an upstream problem. A script that ends without `exit` finishes normally, which is what `examples/xpm_unisim` does. The GUI should stop
  such a simulator process instead of waiting for `exit`.
- With several top levels only the first is the root of the shell's signal paths.

## SystemVerilog

State of version 0.3 (change sets 66 to 204); the numbers were measured at change set 170, with 469 small cases for Verilog and SystemVerilog, written from the IEEE 1364 and 1800 rules:

| Result | 0.2.1 | 0.3 |
|---|---|---|
| works | 202 | 290 |
| wrong result | 49 | 24 |
| refused with a clear message | 57 | 62 |
| refused with a message that does not name the reason | 161 | 93 |

Besides, expressions of random widths (1 to 200 bits), signs and unknown bits are compared with an independent model; there is no known difference.

What works: `logic`, `always_ff`, `always_comb`, `always_latch`, typedefs, enums with ranges, packed structs and arrays, packages with `import`, `p::x` and
`export`, `'0 '1 'x 'z`, casts, `inside`, `==?`, assignment patterns, `unique` and `priority`, `foreach`, `break`,
`continue`, `++`, void functions, output and named arguments, `automatic` and `static` variables, `$bits` of types,
`$countones`, `$countbits`, `$onehot`, `$onehot0`, `$size` and the other array query functions (the dimension must be a constant).

**Type parameters.** A module may have `parameter type` and `localparam type`, in the header or in the body, with values by name, by position or from the
default. `vlog` reports errors of syntax and undeclared names; what depends on the type (members, widths, patterns) is checked when the design is loaded,
once for each set of types, and the message names the instance. The value cannot be an unpacked array type, and methods of a type parameter are not
supported.

**Arrays of instances.** An instance may have one range, `u [3:0]` or `u [4]`. The width of a connection must be that of the port (every instance gets the
whole) or that width times the number of instances; the rightmost instance gets the least significant part. The names are `u[3]` to `u[0]`, also in paths and
`defparam`. More than one range is refused.

**Methods of enumerations.** `first`, `last`, `next`, `prev`, `num` and `name`, on variables, members, elements and parameters. The argument of `next` and `prev`
must be constant. A value that is not in the list gives an empty name, and `x` (0 for two-state types) for `next` and `prev`.

**Arrays as module parameters.** A `parameter` or `localparam` of a module, interface or package can have unpacked dimensions, or a type that is an unpacked array.
The value can be a pattern (by position, with index keys, `default:` or replication, nested), another array, or a call of a constant function that returns
an array. A wrong number of elements, a single value for an array and an array for a single value are errors. Not supported: `defparam` for an array parameter, and
a pattern with member names for a parameter in an instance (give it a type, `T'{a: 1}`). Array parameters of type `real` can only be read with constant indexes.

**Arguments by reference.** `ref` and `const ref` arguments of functions and tasks are aliases of the variable in the call: a variable, an element of an unpacked array
or a member of an unpacked structure, with the same type. A net, a bit of a vector or an expression is an error, and so are an assignment to a `const ref` argument,
a non-blocking assignment to a `ref` argument and its use in a process started with `join_any` or `join_none`. An element outside its array reads as the default value
and assignments to it are lost. A part of a local variable of a subroutine (an element of an array, a member of a structure) is copied in and out, not aliased;
there is no event for a local variable. That the subroutine must be automatic is not checked.

**Whole unpacked arrays.** They can be assigned (blocking, non-blocking, continuous, `force`), compared with `==`, `!=`, `===` and `!==`, sliced, passed through
ports, given to and returned from subroutines, used as arms of `?:` and initialised. The number of dimensions, the number of elements and the width of the elements
must agree; when a size depends on a parameter this is checked when the design is loaded. Assignment patterns take positions, index keys, `default:` and
replication (`'{4{v}}`), and need a type: that of the target or of the argument, or a type name in front. With an unknown condition `?:` merges the arrays bit
by bit.

**Unpacked structures.** Members may be vectors, enumerations, two-state types, `real`, structures and arrays of these; members of type `event` or class
are refused when the design is loaded. Two variables are compatible only when they have the same type. A structure is one object of the design, with
the first member at the left. The initial value of a member (`int a = 5;`) is used for variables of the type; it cannot be used in a packed structure, as in the standard.

**Named events.** `->` starts the waiting processes at once, `->>` in the region of the non-blocking assignments or after a delay. `e.triggered` is true until
the end of the time step. A port of type `event` is the same event as the one it is connected to; an open port is an event of its own. For `@(e[k])` the
element is selected again when `k` changes; it cannot be part of a list (`@(e[k] or f)`). Events as arguments of subroutines, assignments and
comparisons of events, and `->> @(...)` are refused. Events are not written to wave files.

**Expressions in event controls.** `@(a & b)`, `@(v[k])` and `@(posedge (a & b))` compare the value of the expression before and after a change of its operands.
An expression that changes and returns to its value within a time step, before the process runs, does not wake it up.

**Forks.** Each statement of a fork is a process. Local variables of the block or subroutine around it are shared with it and live as long as one of them
runs; an `automatic` variable declared in the fork gets its value when the fork starts. `disable` of a block outside of the fork works through forks that
end with `join`; through `join_any` and `join_none` it is refused. `disable fork` and `wait fork` act on the processes started by the calling one. At
most 50 local variables can be shared with a statement, and the result of a function cannot be assigned in its fork.

**Strings.** A `string` can be a variable, parameter, port, argument, result, element of an array or member of an unpacked structure. A value of another type needs a
cast (`string'(v)`), a literal does not; zero characters are dropped. `compare` and `icompare` return -1, 0 or 1. Methods with a result need a variable, parameter,
element, member or function call in front, not a hierarchical name. `s[i] = c` works in blocking assignments only. Every different string is kept until the simulation ends:
about 50 bytes each besides the text. Strings are not written to wave files.

**Interfaces.** An interface can have ports, parameters (also types), variables, nets, functions, tasks, procedures and modports. A port `bus.m b`, `bus b` or `interface b` is
connected to an instance, an element of an array of instances, a whole array, a modport of an instance (`b.m`) or another interface port. The size of a declaration may use the
parameters of an interface (`logic [b.W-1:0] v`), also when it is instantiated in the same module. Access is checked when the design is loaded: assigning an `input` of the modport and using a
name that is not in it are errors; some other simulators accept the first. Compile the interface before the modules that call methods of its objects (`b.str.len()`, `b.state.name()`).
Not supported, with a message: virtual interfaces, signals of clocking blocks, `export` and `clocking` in modports, generic ports outside of the list of ports, a slice of an array of instances (`a[1:2]`), a top level
with interface ports, `logic v = b.x` as an initial value when `b` is instantiated in the same module (use an `initial`).

**Casts.** The operand of `N'(...)`, `t'(...)` and `int'(...)` is evaluated as if it was assigned to a variable of that type: `9'(a + b)` has the carry of two
8 bit vectors, `16'(a * b)` the whole product. A cast to `real` leaves the width of the operand alone.

**`iff`.** `@(posedge clk iff en)` works in processes, waits and lists of events; the condition is evaluated when its event happens.

**Time units and literals.** `timeunit 1ns / 1ps;` and `timeprecision` are accepted in modules, interfaces, packages, programs and outside them, before any other item.
A `` `timescale`` directive has precedence over a declaration outside the design units. A time literal is converted to the unit of the design unit and rounded to its
precision, as in the standard: with 1 ns / 1 ns `2.5ns` is 3. Delays are rounded in the same way.

**Delays and events in assignments.** `a = #1 b;`, `a = @(posedge clk) b;` and `a = repeat (n) @(posedge clk) b;` read `b` first, then wait, then evaluate the target.
With `<=` and `->>` the process goes on and the indexes of the target are evaluated at once; a count of zero or less does not wait. The blocking forms are an
error in a function, and in `always_comb` only `<= #1` is accepted. The delay of a net that is not assigned in its declaration (`wire #2 w;`) is ignored with a warning.

**Programs.** A `program` can have ports, parameters, generate blocks, tasks, `initial` and `final` procedures; `always`, gates and instances in it are errors. Its
procedures run in the reactive region: they see the values after the non-blocking assignments of the design. The simulation ends when the `initial` procedures of all
programs have finished, also when modules are still active, and prints a note. `$exit` ends the program that calls it and has no effect in a module; it cannot be
called in a function. Programs can be declared inside a module.

**The `type` operator.** `type(expression)` and `type(data type)` can stand wherever a type is allowed (declarations, ports, `typedef`, parameters, casts, results of functions) and
in comparisons with another `type(...)`, `case (type(T))` and generate constructs. The expression is not evaluated. Types match as in the standard: `int` and
`bit signed [31:0]` match, two structures only when they come from the same declaration; other simulators may say that the first two are different.
An expression that is not an object has the type `logic` or `bit` with its size and sign.

**Deferred assertions.** `assert #0`, `assert final`, `assume` and `cover` with the same forms can stand in procedures and directly in a module. A report waits until the time step
has settled and is dropped when the procedure passes an event control or `wait` before that. The action must be one call of a subroutine; its arguments are
evaluated together with the assertion. In a function of a package the report is immediate. `disable` does not drop reports.

**Dynamic arrays and queues.** `T d[]`, `T q[$]` and `T q[$:N]` with elements of any type, also nested, as members of structures and classes, arguments (also
`ref`), results of functions and variables of packages. `new`, all queue methods, `$` as an index, slices, patterns, `{q, x}`, `foreach`, `==`, `s ? d : e`, copies to and from arrays of
fixed size, and the methods of section 7.12 of the standard with and without `with`, also for arrays of fixed size. A read outside the bounds gives the default value; such a write is
ignored with a warning. A copy costs nothing until one of the two is changed. `wait`, `@` and `always_comb` react to arrays declared in the module.

Limits, each with a message:
- Non-blocking assignment to an array or an element; streaming and casts between an array and its bits; comparison of structures that contain arrays; arrays in mailboxes.
- Waiting for a change of an array in a procedure, a package, a class or a structure, or of an array of queues of fixed size (`always_comb` and `@*` only warn).
- Of an array in another instance (`u1.q`) only elements, the whole array, `size` and `foreach` can be used, and nothing can wait for its changes.
- Ports, parameters and nets that are queues, dynamic or associative arrays; `$bits` of these.
- `insert` and `delete` while an element of the same array is passed by `ref` stop the simulation.
- Not with a message: a change through a `ref` argument of a task that waits is only seen by waiting processes when the task ends.
- `examine` shows a whole array, not one element, and no structures with arrays; members of other structures have their names. `%p` does not format class objects, and in a format that is not a literal only single values.

**Associative arrays.** `T a[int]`, `T a[string]`, enumerations, packed structures and vectors of any width as the index, and `T a[*]`; elements as for queues, also nested. `exists`,
`delete`, `first`, `last`, `next`, `prev`, `num` and `size`, `foreach` in the order of the indexes, patterns with `default`, `==`, the methods of section 7.12 and `%p`. A read of a missing
element gives the default value with a warning. A million entries need a larger heap (`LVDSIM_NVC_OPTS="-H 64m"`).

Limits, each with a message: `real`, class and unpacked structure indexes; `$left`, `$high` and similar; `first` and the like for an array of another instance; as the standard says, no
non-blocking assignment to an element.

**C functions (DPI-C).** `import "DPI-C"` of functions and tasks, also with `context`, `pure` and another name in C, in modules, packages and outside of them. Arguments: integer types,
`real`, `shortreal`, `string`, `chandle`, `bit` and `logic`, packed vectors, structures and enumerations of any width, unpacked arrays of one dimension and open arrays (`int a[]`) that
take arrays of fixed size, dynamic arrays and queues. `svdpi.h` has the functions for vectors, open arrays, scopes and user data; `vpi_printf` writes to the transcript. The libraries are
loaded with `vsim -sv_lib` (`nvc --dpi-lib`), see [command-compat.md](command-compat.md). A function that no library has is an error before the simulation starts.

Limits, each with a message unless noted:
- `export "DPI-C"`, unpacked structures, arrays with several unpacked dimensions, `a[i+:n]` as an open array, arrays of fixed size with elements of 8 or 16 bits, strings or `chandle`.
- `case` and `wait` with a `chandle` and `null`; `vpi_handle_by_name` returns an error.
- Not with a message: `pure` with output arguments is accepted; static data of the C code keeps its values at a restart; a library made with another C runtime must flush its own output.

**`unique`, `unique0` and `priority`.** A `case` or `if` without a branch that matches (`unique`, `priority`) or with several (`unique`, `unique0`) gives a warning with the time, the
place and the instance. The report waits until the time step has settled and is dropped when the procedure runs again before that, so changes in several delta cycles give no false
report; at time zero, values that are still `x` do give one, as in the standard. `vsim -lvdnounique` switches the reports off. Not reported: several matches of a `casez` or `casex` whose
items are different constants but whose value has `x` or `z`, and several true conditions of an `if` when one of them has side effects.

**`$cast` and `$typename`.** `$cast(target, value)` checks the value only when the target is an enumeration; other targets always get the converted value, as in an
assignment. When the value is not a member the function returns 0, and the task reports an error and the simulation goes on; the target keeps its value. For handles
it checks the class of the object. `$typename` gives the resolved type, for example `logic[7:0]`, `int$[0:1][0:2]` or `enum{A=2'd0,B=2'd2}e_t`; the text differs between
simulators, in particular for enumerations and structures. `reg` is printed as `logic` and `realtime` as `real`.

**`shortreal`.** Values are rounded to single precision when they are assigned, passed or cast; expressions are evaluated in double precision, so `s == 0.1` is
false. Some simulators keep double precision. Arrays of `shortreal` and members of unpacked structures are not supported, as for `real`.

**Classes (experimental).** New in 0.6: they pass our tests but have seen little real code, so check the results and report what goes wrong. They can be declared in modules, programs, interfaces, packages, generate blocks, outside of any unit and inside other classes. What works:
- Members of every type, with initial values, also `static` and `const`; arrays, queues and mailboxes of handles; handles of the class itself; types, enumerations and parameters
  (`localparam`) in the class.
- Constructors with arguments, `super.new(...)`, `new other` for a copy (handles in the copy point to the same objects).
- Functions and tasks as methods, `static` ones, `extern` ones with the body outside, default arguments, recursion, calls in a chain (`a.next().f()`), `this` and `super`.
- `extends`, `virtual` methods, `pure virtual` methods and `virtual class`; `local` and `protected` members are checked.
- A handle of a class can be assigned to a handle of a base class; `$cast` goes the other way and fails when the object is of another class.
- Waiting for an object: `wait (o.done)`, `wait (q.size() > 0)`, `@(o.count)`, `@(posedge o.clk)`, and named events as members, with `->`, `@` and `.triggered`.

Using a member or a method of a null handle stops the simulation with a message. Objects that nobody refers to are freed. These give an error: parameters of a class (`class c #(...)`),
`implements` and interface classes, `super.new(default)`, `randomize` and the other random methods of an object, covergroups, virtual interfaces, `->>` for an event of an object,
members of an object in another instance (`u1.obj.x`), a variable of a module as a `ref` argument of a virtual task, and a continuous assignment or a port connection that reads an object. `constraint` blocks are skipped without a message. An
`always_comb` or `@*` that reads an object does not run again when a member changes; a warning says so. An assignment to a `const` member outside the constructor is not reported. Objects
are not in the waveforms, and `examine` does not show them.

**Semaphores and mailboxes.** `semaphore`, `mailbox` and `mailbox #(type)` (also with `std::`) have all the methods of the standard: `new`, `get`, `try_get`, `put`, and for
mailboxes also `peek`, `try_peek`, `try_put` and `num`. Messages can be vectors, enumerations, structures, strings, reals, handles of classes and other semaphores or mailboxes; not arrays.
Processes that wait are served in the order of arrival, but a semaphore gives keys to a later process if there are not enough for the first one. A process that waits for space or
keys gets them at once, so `num()` after a `get` already includes its message. In a mailbox without a type, `try_get` returns -1 and `get` stops the simulation when the message has
a type different from that of the variable; two-state and four-state vectors of the same size and sign are the same type. Assignment patterns as argument of `put` need their
type (`item_t'{1, 2}`). `wait (m.num() > 0)` is an error: use `get` or `peek`. A null semaphore or mailbox stops the simulation with a message.

**Outputs of `always_comb` and `always_latch`.** The other processes see the values at the end of the procedure, not the ones assigned on the way: `x = 0; if (a) x = 1;` gives no event
when `x` was already 1. Two procedures that read the outputs of each other therefore settle. The assignments of other procedures, `always @*` included, are events one by one, so `p = 1; p = 0;` in an
`initial` triggers `@(posedge p)`.

**Time zero.** The first value of a net, of a variable with a continuous assignment and of the outputs of `always_comb` is an event for the procedures that wait for it,
so `always @(posedge clk)` runs at time zero when the net `clk` starts with 1. A net that stays `x` and a variable with a value in its declaration give no event. `always_comb`
runs once, after the `initial` and `always` procedures have started. An edge of a computed expression (`@(posedge (a & b))`) is not seen at time zero.

**`force` and procedural `assign`.** They follow their expression until `release`, `deassign` or another `force` of the same object. The value is taken only once
when the expression contains local variables or arguments of a task, or when the target has a variable index. After `release` of a variable that also has an active
procedural `assign`, the assigned value does not come back until its expression changes.

**Waveforms.** Vectors and integer types (`int`, `byte`, `time`...) are recorded as bits, `real` as a number, enumerations as the name of the value (or the bits when no
name has it). Packed arrays, structures and unions are one vector; their members are not separate signals. An unpacked structure is a group with one signal for each
member. Unpacked arrays need `--dump-arrays`. Strings, events, semaphores, mailboxes, `chandle`, dynamic arrays, queues and class objects are not recorded.

**Preprocessor.** Macros in the arguments of other macros are expanded. `` `line `` changes `` `__LINE__ `` and `` `__FILE__ `` but not the place given in messages.
`` `pragma `` is ignored. `` `include `` also searches the folder of the file that contains it.

**`edge`.** `@(edge clk)` waits for either edge of the lowest bit; a change between x and z is not an edge.

**Not supported yet** (reported by an error, not always a clear one): type parameters of a nested module.

**`bind`.** `bind target checker #(...) name (...);` works outside of modules and inside them, before or after the target and in another file. The target is a module or
interface (all its instances), a list (`bind dut : top.u1, top.u2 ...`), or the path of one instance (`bind top.g[1].u ...`); a path starts at the top module, or
in the module that contains the directive. The names in the parameters and ports are those of the target (also `.*`, types, functions and hierarchical names), then those
of the file of the directive outside of modules.
- Every directive in the libraries of the simulation is used, also if its file is not named again. One whose module is not in the design is ignored. Compile the file again
  after removing a directive from it; if the file itself is deleted, the directive stays in the library until the library is made again.
- Errors in the instantiation are reported during elaboration, not by `vlog`. Reported too: a module or instance that does not exist, a name already used in the target. A
  name that the target does not have creates an implicit net, with a warning.
- Not supported, with an error: `bind` inside a generate block, and in a module that is only instantiated in a generate block which is not used.

**Nested modules.** A module, program or interface can be declared inside a module, also at several levels. It is only known there and hides a library unit with the same
name. It can use the parameters, types, objects, functions and tasks of the enclosing module that are declared before it. One without ports that is never instantiated gets
one instance with its own name; one with ports that is not instantiated is ignored. Not supported, with an error: type parameters of a nested module, and a nested module
as the target of `bind`.

**Types as keys of assignment patterns.** In `'{int: 7, byte_t: 1, default: 0}` the value of a type is used for the members or elements with a matching type that have no
key of their own. The last key which matches is used, and `default` gives the rest. Like `default`, the keys also apply inside nested structures and arrays. A name that is
both a member and a type means the member. An enumeration does not match its base type. The key can also be `type(x)`.

**Assignments as expressions.** `(a = b)`, `(a += b)` and the other assignment operators can be used in an expression if they are in parentheses. The value is that of
the target after the assignment, with its type and size. Reported as errors: in a continuous assignment, a port connection or an event control, and with a whole array,
a streaming concatenation or a character of a string as target.

**`disable` of other processes.** `disable name` stops the named block (`begin` or `fork`) in every process of the instance that runs it, with the processes it started; the
process that contained the block goes on after it. The name can also be that of a block declared later, or inside a block without a name. Refused: `break`, `continue`
or `return` that leaves a block which another process disables, hierarchical names (`disable u.b`), a block of a function, and a task that is not the one which contains
the statement. Pending non-blocking assignments still happen.

**`trireg`.** The net keeps its last value while its drivers are z, and is x before the first one. The charge strength (`small`, `medium`, `large`) counts against `weak`
drivers. The charge does not decay: the third delay is ignored, with a warning. Arrays of `trireg` nets are an error.

**Names of blocks.** The name of a generate block, `begin` block or `fork` cannot be that of another object or block of the same scope. The branches of one conditional
generate construct may share a name. A block with the name of a function or task is not reported.

**System tasks which are not known.** `vlog` gives a warning, not an error, because a VPI plugin can provide them. The simulation stops when the call is reached.

**Null items.** A `;` alone is accepted in modules, interfaces, packages, programs, generate blocks and between the units of a file.

**Wired nets.** `wand`, `triand`, `wor` and `trior` combine the drivers of the greatest strength with the wired function. A `wire` connected to a port with such a type
takes the type of the port. Limit: this does not happen when the port is connected to a part of a vector (`wire [1:0] n; m u(n[1]);`); declare the vector as `wand` or `wor`.

**Delayed non-blocking assignments.** `q <= #t v` and `->> #t e` happen in the NBA region of their time: a process that runs at that time still reads the old value.

**Ports.** An `input` or `inout` port is a net unless it is declared with `var` (`input var logic a`), also when it has a type (`input logic a`): left open it is
`z`, a procedure cannot assign it, and after `release` it has the value of its driver again. A port with a type that a net cannot have (`int`, `bit`, `real`,
`string`) is a variable. An `output` port with a type is a variable. Compile modules again to get this for libraries made with an earlier build.

**Streaming.** `{<<n{...}}` and `{>>n{...}}` can be the source or target of an assignment and the operand of a cast, not of other operators. The source goes to
the left of a wider target; a narrower target is an error when the simulation starts. As a target, `<<` is the exact inverse of `<<` as a source, also when the width is not a
multiple of the slice, as in the standard; other simulators may differ there. `with [...]` is refused.

**Concurrent assertions.** `assert`, `assume` and `cover property` in modules, interfaces and modules added with `bind` are checked during the simulation. They can have one clock, also from
`default clocking`, and use `##n`, `##[m:n]`, `[*n]`, `[*m:n]` (also with `$`), `and`, `or`, `not`, `|->`, `|=>`, `disable iff`, `default disable iff`, named properties and sequences with
arguments, the sampled value functions and action blocks. A failure without an action block is an error with the time, the instance, the source line and the time when the attempt started;
the simulation goes on and the exit code is 1. The number of matches of each `cover property` is printed at the end.

Every other concurrent assertion is accepted and skipped: one warning per file and one at the start of the simulation give the number, and the reason for the first. These are assertions in
procedures, `cover sequence`, `expect`, local variables, `throughout`, `within`, `intersect`, `first_match`, `until`, `always`, `eventually`, `strong`, `weak`, `if`, `case`, `[=`, `[->`,
several clocks, signals of clocking blocks, expressions with strings, real numbers or class objects, functions that use more than their arguments, and action blocks that wait.
`restrict property` is never checked. Properties of a package are found only if the package is in the same `vlog` command. `vlog -nosva` and `vsim -nosva` switch all assertions off.

`$past`, `$rose`, `$fell`, `$stable`, `$changed` and `$sampled` also work in clocked `always` procedures. `$assertoff`, `$asserton`, `$assertkill` and similar act on concurrent assertions; they have
no effect on immediate ones and say so.

**Checks of parameters.** `$fatal`, `$error`, `$warning` and `$info` may stand in a module or in a generate block, outside of a procedure. They are
evaluated when the design is loaded, only in the branches that are chosen, and print the message with the instance; after `$error` or `$fatal` the
simulation does not start. The arguments must be constant; `$sformatf` is allowed. `%v`, `%u` and `%z` are not formatted there.

What does not work:
- An element of an array of `real` as a `ref` argument of a task, streaming with `with`, `foreach` over the characters of an element of an array of strings.
- Nets in packages; an initial value in a package that depends on itself.
- `let` with typed arguments, or used from a package; `randomize` with constraints, of arrays or of elements.
- Patterns as an argument of a function that is declared later in the file: put the type in front (`t'{1, 2}`).
- `const'` casts, `$dumpports`; a hierarchical name in the initial value of a variable of a module.
- Unpacked unions, classes with parameters, virtual interfaces, signals of clocking blocks (`cb.x`, `##n` as a statement), covergroups, checkers.
- `$past`, `$rose`, `$fell`, `$stable`, `$sampled` and similar outside concurrent assertions and clocked `always` procedures: a message says so.
- A constant function of a module that calls a function declared later in the module: a message says so.
- An integer is assigned to an enum without a cast and without a message.
- `$dumpvars` does not write memories.
- `extern`, `config` and the delay `1step`: a message says so.
- The operators `->` and `<->` in expressions, `$root`, `alias`, `uwire`, `wait_order` and ports with an expression in the list (`.b(c)`, `{d, e}`, an empty one): a syntax error.
- Variables of a named block through a hierarchical name (`block.x`): an error, not always a clear one.

**Module paths.** The delay of a path in a `specify` block is the delay of all the drivers of the output: assignments, gates, primitives, instances and, for an output variable, procedures.
Among the paths to a bit those with the latest change of the input count, and the shortest delay of these. A driver with its own delay (`assign #5 y = a;`) uses the longer
of the two. An output variable is read without the delay inside its module and with the delay through a hierarchical name. Limits: `PATHPULSE$`, `pulsestyle_*` and `showcancelled` have no effect
(a pulse shorter than the delay is removed), and SDF `IOPATH` does not change the delays of Verilog cells.

**Timing checks.** `$setup`, `$hold`, `$setuphold`, `$recovery`, `$removal`, `$recrem`, `$width` and `$period` report violations and toggle the notifier. `$skew`, `$timeskew`, `$fullskew` and
`$nochange` have no effect.

**Bidirectional switches.** Nets connected by closed switches are resolved together from their drivers, so a value does not hold itself in a loop of switches. A switch with an `x` or `z` control
gives `x` where the open and the closed switch give different values. A terminal must be a net or a part of one with a constant index, not a concatenation. Arrays of switches cannot have a delay.

**Variables in packages and outside of modules.** There is one copy for the whole design, set to the initial value before any module. A name outside of modules can be written `$unit::x`.
In the simulator a variable `cnt` of the package `p` is `/p/cnt`, one outside of modules `/<file>_unit/x`; the other modules at the top of the design are `/top2/...`. They can be examined, forced,
logged and shown in the Wave window.

**Real numbers in arrays and structures** are written, compared, passed to subroutines and shown like other elements. Limits: `examine` of a whole structure shows the bits of the number;
the comparison of whole arrays compares the bits, so `-0.0` and `0.0` differ there.

**`let`, `randcase`, `std::randomize`.** `let` with untyped arguments works in expressions. `randcase` chooses by the weights. `std::randomize(a, b)` sets variables of integral and enumeration types.

**Static variables.** Variables of static tasks and functions in modules keep their value between calls, also in packages. Limits: variables and ports of a task cannot be reached from other modules;
a local variable with an initial value and without `static` is initialised at each call (there is a warning).

**Several drivers of one variable.** An `always_comb`, `always_ff` or `always_latch` must be the only procedure that writes a bit, and a variable with an
`assign` must not be written by a procedure. A conflict that is certain is an error at elaboration. When it depends on an index (a RAM with byte
enables in a generate loop) or when an `initial` writes a register, there is one warning for the variable. Hierarchical references and `force` are not checked.

**Packages** are searched in the work library, then in the libraries given with `--map`. When a package is compiled again, the units that use it are
out of date and the simulator says so.

VHDL remains the testbench language of the project.

## Regression checks run

- `kernel/test/regress`: the new tests `vtops1`, `vtimescale1`, `mixed_str1`, `sens_assign1`, `href_lval1`, `nba_deassign1`, plus 248 of the existing
  `verilog` and `mixed` tests (four more need `--seed` or a `.sv` file and were run by hand) and 750 plain VHDL tests, run with a separate `-e` and `-r` (the reheat path); see `kernel/PATCHES.md`.
- `tools_tests` and `tools_integration_tests` (new: several top levels with `glbl`, VHDL component bound to a Verilog module in another library
  with string generics, Verilog design using `-L`).
