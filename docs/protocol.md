# GUI to kernel protocol

Status: JSON schema version 1 and the live waveform stream (format `LVW 1`) are implemented by the fork. Change sets 04 (port modes:
`describe -json` member `"mode"`, stream record `D`) and 05 (stream records the time each run reached, `run` counts from it) added to
both without a version change. Change set 06 (source line breakpoints, statement stepping, `stack`, `locals`) adds commands, members and
the run status `"stopped"`, also as schema version 1 (see "Source debugger"). Change sets 07 to 11 (2026-11-13, `kernel/PATCHES.md`)
keep schema version 1 and `LVW 1`: arrays in the stream carry only the elements that changed (07), Verilog memories are dumped word by
word with `--dump-arrays` (08), new commands `deposit` and `readmem` and array elements in signal names (09), the stream is flushed when a
process stops at a breakpoint and `breakpoint add` checks the line (11). Change set 12 (2026-11-14) brings back `restart` (reply status
`"restarted"`, also as the reply of a `run` or `step` interrupted by it) and adds the stream record `R`, still schema version 1 and `LVW 1`
(see "Restart"). Change sets 30 to 39 (2026-11-14) keep schema version 1 and `LVW 1`: 35 gives `describe` replies for Verilog signals
(`"type"` such as `"wire [3:0]"` or `"logic [7:0] [0:3]"`, the call aborted before), 36 adds the stop reason `"stop"` (Verilog `$stop`).
Change set 41 (2026-11-14) adds the run status `"interrupted"` (a run ended by a break request, see "Interrupting a run"), schema version 1.
Change set 42 (2026-11-14, pull request 10) adds `describe -location` (source locations of declarations, design units and instantiations, see
"Source locations"), schema version 1.

## Transport
- The GUI spawns `nvc -i <unit>` as a child process and keeps stdin/stdout.
- One Tcl command per request. The GUI appends a sentinel echo (`puts "<<lvd:<id>>>"`) after each
  command so replies can be framed without parsing the prompt.
- stderr is shown in the transcript and never parsed.

## Reply formats
- Native NVC commands: free text, parsed by `gui/sim/parsers/` with fixtures.
- Fork commands with `-json`: one JSON object on one line. Schema versioned by a `"v"` field.

## Waveforms
- Never requested over the pipe. The GUI starts nvc with `--format=live --wave=<temporary file>`; the kernel appends an
  append-only text stream (hierarchy first, then value changes; format described at the top of `src/rt/wave-live.h` in the fork)
  and flushes it when a `run` or `step` ends and whenever its buffer fills during a long run.
- `SimWindow` polls the file about every 60 ms (for some 8 ms at a time, then again after other events while there is more) with `LiveReader` (`libwave/include/lvdwave/live_reader.hpp`) and appends the new
  records to the in-memory store the wave pane draws from. A waveform therefore grows on screen while the simulation runs; there
  is no "simulate, write a file, load it" step.
- The stream has the names of all signals and the values of those that are recorded. Unless "Record all signals" is on, nvc is started with
  `--log=none` and the GUI logs what its windows show; see "What the GUI logs" below.
- Storage: `Signal` keeps the newest changes in plain arrays and seals every 1024 (fewer for wide signals) into a compact block that can
  be read at any position without unpacking (`libwave/src/change_block.hpp`). `BlockArena` keeps the blocks on the heap up to a limit
  (2 GB, `LVDSIM_WAVE_MEMORY` in MB) and then in mapped temporary files, which grow with the arena from 1 MB to 64 MB each.
- Rows made from other signals (expressions, compare rows, the bits of a vector, virtual buses) are signals in the same compact
  form, with only the changes of their own value. They remember how far they have read, so a poll costs its new changes. Bits and
  buses are in `libwave/include/lvdwave/derived_signals.hpp`: all bits of a vector come from one pass and share an arena; a bus has one
  change per time step in which its value differs, and when a poll ended inside a time step the next one replaces that change.
  `WaveWidget` builds them in pieces of 20 ms, so a row added late in a long run fills up from the left; nothing is drawn after the part
  that is known. Pictures and searches wait for the end. A row that goes away gives its memory back.
- The GUI is the only reader of the stream: `LiveReader::setReleaseRead` turns the parts already read into holes of the file (NTFS sparse
  file, `fallocate` on Linux), in steps of 64 MB. The size of the file does not change.
- FST is not read while it is being written (the file is complete only when it is closed). FST is used for saving a trace in
  batch runs (`-lvdwave`).

### Live stream records (format `LVW 1`)

The header stays `LVW 1`; records were only added, and a reader skips a record it does not know (`LiveReader` counts it in
`badLines` and goes on). One record per line:

| Record | Meaning |
|--------|---------|
| `TS <exp>` | time unit 10^exp seconds (NVC: -15) |
| `S <scope type> <name>`, `U` | enter, leave a scope |
| `V <handle> <var type> <width> <kind> <name>` | a signal (kind `L`, `R`, `S`); a handle seen again is an alias, for example a port collapsed into the signal it is connected to |
| `D <dir>` | **port mode** of the entry of the preceding `V` record: `in`, `out`, `inout`, `buffer`, `linkage` or `internal`. Written after every `V` record by kernels with change set 04 (`kernel/PATCHES.md`); an alias has its own. Elements of a record port have the mode of the port; Verilog ports (`input`, `output`, `inout`) map to `in`, `out`, `inout`. Absent in older streams: the reader leaves `lvd::wave::PortDirection::Unknown` |
| `E` | end of definitions |
| `#<time>` | the following values happen at this time |
| `<handle> L <bits>`, `<handle> R <double>`, `<handle> S <text>` | a value change |
| `R <base>` | **restart** (change set 12): time goes back to zero; the values so far belong to an earlier run. Definitions are not repeated; from here on a value record gives the handle `h` of a `V` record as `h + base`. `base` grows by the number of handles at every restart (`R 2`, `R 4` for two handles). |
| `W <handle> <count> <0\|1>` | the variables `handle` .. `handle + count - 1` (numbers as in the value records, with the base after a restart) are recorded (1) or not (0) from the time of the last time record on; see "Recording selected signals" |

**Recording selected signals** (`W`): with `--log=none`, `log` and `nolog` the kernel records a part of the signals only.
- `W` comes only after `E`. Without any `W` everything is recorded, so older streams mean what they always did. With `--log=none` a
  `W 1 <all> 0` follows `E`; before the first time record it holds from the start.
- `W ... 0` after a time record `#t`: the values of time `t` still count, from `t + 1` on nothing is known. `W ... 1`: the current value of
  each variable follows at the same time, as an ordinary value record. A `W` for a state that a variable already has changes nothing.
  `0` and `1` at one time leave no gap.
- The state survives `R`. The kernel writes `W` records after it for the variables that are not recorded; until then the old state holds.
- An older reader skips `W` (a bad line) and shows the last value held where nothing was recorded.

*In the store.* `Signal::gaps()` lists the times `[from, to)` in which a signal was not recorded, the last one possibly open;
`Signal::recording()` tells the state now, `recordedAt(t)` the state at a time, and `holdIndex(t)` gives no change in a gap. A gap is not X, not U
and not "no value yet". A signal that is never recorded costs no memory beyond its entry. `PollResult::recordingChanged` says that a
poll read a `W` that changed something.

*Rules for everything that reads signals.* A value is held up to the next change or the next gap. The first value after a gap is not a
change: nobody knows when it came. In detail:

| Reader | In a gap | First value after a gap |
|--------|----------|-------------------------|
| Wave window (QPainter and GPU, also analog) | faint grey band with a dashed line; a gap as wide as a pixel is always seen | starts without an edge; a linear trace is not drawn across |
| Value column | `-`, the tool tip says from when to when | the value |
| Edge jumps, rising, falling, threshold crossings, snapping of the cursor | never found | never found |
| Search for a value | never found | found if it matches: the first time from which on it is known |
| Bits, virtual buses, expressions | not recorded while one input is not | written even if it repeats the value before the gap |
| Comparison | not compared; a difference that lasts ends there (and has to be longer than the tolerance up to there) | a new difference if the values differ |
| `compareStores` | as above; a signal never recorded on one side is listed apart (`notRecorded`) | as above |
| List window and its CSV | `-` | a row for `AnyChange` (not bold), none for a trigger signal |
| Memory window | `-`, not found by a search; `last write` only if the word was recorded ever since | not a write |
| Memory file (`$readmemh`) | `x`, and a comment with the number of words | the value |
| Copy in another time unit | kept; one that rounding makes empty vanishes | kept |

*What the GUI logs* (`gui/app/sim_window_log.cpp`):

- `SimWindow` puts `-lvdlog none` or `all` in front of the `vsim` arguments, unless they have it. `none` is `--log=none`.
- The first commands of the session are `::lvd::logNames log {...}` for the rows and columns that are there or are stored for this design,
  then `log` and `nolog` of the user from the last session (`::lvd::repeatLog`), all quiet and before the startup script. With the same design the
  state of every signal of the run before is asked for instead, so `nolog` and rows that were deleted stay as they were.
- `add wave`, `add list` and `add mem` log what they show inside the simulator (`::lvd::logShown` in `lvdcompat.tcl`) before the
  next command of the script runs. Their notice (`@@lvd add ...`) comes later.
- When rows, columns or the memory shown change, the GUI compares the signals they need with those it knew and logs the new ones, quiet.
  During a run the command waits in the pipe, so the status bar says "recorded from the end of this run".
- `log` and `nolog` send a notice too (`@@lvd log ...`): typed ones are stored with the wave rows of the design (settings, `waveSetups/<key>/logged`).
- An nvc without `--log` ends at once with `unrecognised ... option --log=none`: the GUI says so and starts it again without the option.
- `log` flushes the stream. A `nolog` within a time step (also before the first run) is written when the time step ends, so the dot in
  Objects changes then.

*Files.* FST and VCD have no way to say "not recorded". The kernel writes only the selected signals into them and does not allow a change after
the first `run`, so they have no gaps. The GUI does not write waveform files. A program that saves a store with gaps must write `x`
at the start of a gap (for a real or a text the closest form of "unknown") and the value again at its end, and say so: a reader of the file cannot
tell this `x` from a real one.

**Arrays** (change set 07): an array dumped as one entry per element (`--dump-arrays`: memories, arrays of integers, of enumeration
values) writes at each time only the elements whose value changed; the first time record after the definitions has all of them. Older
kernels wrote every element at every change of any element (a 64K word RAM written every clock gave 5.4 GB for 20 us instead of 5.8 MB).
A reader keeps the last value of each entry, so nothing changes for it.

**Verilog memories** (change set 08): `reg [7:0] m [0:N]` is dumped with `--dump-arrays` as one entry per word, `m[0][7:0]` ... `m[N][7:0]`
(`m[0]` without a packed range, one index per unpacked dimension), the same names as VHDL memories. Without `--dump-arrays` it is not
dumped (older kernels wrote one entry `m[7:0]` holding word 0).

**Stopped at a breakpoint** (change set 11): when a process stops at a source line (or a step ends inside a time step) the kernel writes
a `#<now>` record (the time step in progress) and flushes the stream, so the wave window shows everything up to the stop. Values of that
time step that are still to come follow later under the same time record; the time is the one `model_stop_time()` gives, never later
than the time actually reached.

**End of a run:** each `run` and `step` ends with a `#<time>` record for the time the simulation has reached, also when no value changed
then (change set 05). After `run 100 ns` on a design whose last event is at 40 ns the stream ends with `#100000000`; older kernels wrote the
time of the last event (`#40000000`). The store's `endTime()` follows the last time record, so the end of data in the wave window (the cut
after which nothing is drawn, `validEnd`) and Follow use the time the run reached. A run without a time limit (`run`) ends at the last event.

**Restart** (change set 12): after `restart` the stream goes on in the same file with `R <base>`, then `#0`, the values at time zero
and the new run. The handles are shifted so that a reader that does not know `R` skips it and then skips every value of the new run
(the handles are not defined for it): it keeps showing the old run and only sees the time records, it never mixes the two runs.
`LiveReader` (lvdsim) checks that `base` is the previous base plus the number of handles (else the record is a bad line and nothing
changes), clears every value of the store with `WaveStore::clearValues()` (scopes, signals, aliases and their ids stay, so rows of the wave
window and references stay valid) and sets `PollResult::restarted`. Every `Signal` has a `generation()` that `clearChanges()` increments;
`NumericIndex`, `ExpressionSignal`, `SignalCompare`, `SignalBits`, `BusSignal`, `ListIndex` and `MemoryImage` start again from the first change when it changed (also
when the new run is already longer than the old one when they next update). Decision: one store, values cleared, rather than a new
segment per run: the GUI keeps its rows, cursors and expressions, and nothing in libwave needs to know about runs. A waveform written as
FST or VCD (`--wave` without `--format=live`) is closed and written again from time zero at a restart.

## JSON replies, schema version 1

The `lvdsim` kernel branch (change set `03-interactive-mode`, `kernel/PATCHES.md`) adds a `-json` option to `run`, `step`, `find`, `examine`, `describe`, `processes` and
`breakpoint`. The reply is the Tcl result of the command: one line, one JSON object, UTF-8, no trailing spaces.
The shell prints it after the prompt like any other result, so `OutputFilter` frames it the same way.

Rules for every reply:
- `"v"` is always the first member and holds the schema version, currently `1`. A change that renames or
  removes a member, or changes its meaning, increments it. New members may appear without a version change,
  so readers must ignore members they do not know.
- Errors are not JSON. A failing command still raises a Tcl error, which the shell prints on stderr as
  `** Error: text`. A GUI request has succeeded when stdout carries an object.
- Times are integers in femtoseconds (`now`, `time`). They fit a double exactly up to 2^53 fs (about 9000 s).
- Without `-json` every reply is unchanged.

| Command | Reply |
|---------|-------|
| `run [-json] [time unit]` | `{"v":1,"now":N,"delta":D,"status":S}` and, when S is `breakpoint`, `"breakpoint":{"id":I,"time":T}`; when S is `stopped` (06), `"stop":{...}` (see "Source debugger") |
| `step [-delta\|-time\|-into\|-over\|-out] [-command script] [-json]` | same as `run` |
| `find signals\|regions [-r] [-json] pattern` | `{"v":1,"kind":"signals","names":["/a","/b/c"]}` |
| `examine [-radix r] [-json] name...` | `{"v":1,"values":[{"name":"/a","value":"5"}]}`; the value is the text NVC prints |
| `describe [-json] name...` | `{"v":1,"objects":[{"name":"x","path":"/x","kind":"signal","type":"INTEGER","mode":"internal"}]}`; regions have `"kind":"region"` and no `type` or `mode` |
| `describe [-json] -location name...` (42) | the same objects with the location members of "Source locations"; also accepts generics, constants and variables (`"kind":"generic"`, `"constant"`, `"variable"`) |
| `processes [-json] [glob]` | `{"v":1,"processes":[{"name":"p","path":"/uut/p","state":"waiting","file":"a.vhd","line":9}]}` |
| `breakpoint add -json t unit` | `{"v":1,"id":I,"time":T}` |
| `breakpoint add [-command script] -json file:line` (06) | `{"v":1,"id":I,"file":"tb.vhd","line":L}`; `file` as given. Since 11 `line` is the line where the breakpoint is set: when the requested line has no statement it is the next line with one and `"requested":R` gives the line asked for. A file that is not a source of the design, or no statement at or after the line, is an error |
| `breakpoint list -json` | `{"v":1,"breakpoints":[{"id":I,"time":T}]}` ordered by time then id, then (06) the source line breakpoints in creation order: `{"id":I,"file":"tb.vhd","line":L,"hits":H}` |
| `breakpoint delete -json id\|all` | `{"v":1,"deleted":N}`; ids of both kinds |
| `stack -json` (06, only while stopped) | `{"v":1,"frames":[F,...]}`, innermost frame first; F as below |
| `force -json signal value` (09) | `{"v":1,"name":"/tb/mem(5)","width":8}`: the name as given and the number of scalar elements set. Without `-json` the reply is empty, as before |
| `force -json signal value time value time ... [-repeat time] [-cancel time]` (timed force) | the same with the values to come: `{"v":1,"name":"/clk","width":1,"pending":[{"time":8000000,"value":"'1'"},{"time":13000000,"value":"'0'"}],"repeat":10000000,"cancel":1003000000}`. Times in fs, absolute; `repeat` (the period) and `cancel` only when given; for a repeated list `pending` holds one period |
| `force -json` (timed force) | `{"v":1,"forces":[{"name":"/clk","value":"'0'","pending":[...],"repeat":10000000}]}`: every forced signal. `value` is `null` when the first value is still to come; `pending` is absent for a plain force and `[]` when a list has been played. Kernels before the timed force print the plain list |
| `deposit -json signal value` (09) | the same as `force` |
| `readmem -json [-binary] file signal [start [end]]` (09) | `{"v":1,"name":"/tb/mem","words":N}`; without `-json` the reply is N |
| `locals [-frame n] -json` (06, only while stopped) | `{"v":1,"frame":n,"variables":[{"name":"count","kind":"variable","type":"INTEGER","value":"3"}]}` |

Meaning of the fields:
- `describe` signal objects carry a `"mode"` member (**port mode**, change set 04): `"in"`, `"out"`, `"inout"`, `"buffer"` or
  `"linkage"` for a port (also a port collapsed into the signal it is connected to, and every element of a record port; Verilog
  `input`, `output`, `inout` give `in`, `out`, `inout`), `"internal"` for a signal declared in the region. It is absent for a VHDL-2019
  mode view port and with older kernels: a reader must treat an absent member as "not known" (`lvd::gui::PortMode::Unknown`, a neutral
  icon). Only the `-json` reply has it; the plain `describe` reply is unchanged. Schema version stays 1 (a new member).
- `now`, `delta`: time and delta cycle number of the last event after the command. `delta` is the Tcl variable `$deltas`. `now` is the
  kernel's own time and can be earlier than `$now` in scripts: the command layer (`tcl/compat`) makes `$now` the time the run reached,
  12000000 after `run 12 ns` with the last event at 10 ns, where the reply says `"now":10000000`. `force`, `noforce`, `deposit` and `readmem`
  act at the time the run reached and move the kernel's own time there (timed force; before, they acted at the last event).
- `run <time> <unit>` counts from the time the previous run reached (change set 05), not from `now`: after `run 100 ns` with the
  last event at 40 ns, a second `run 100 ns` runs to 200 ns. `now` itself still stays at the last event (see the breakpoint rule
  below); the live stream records the time reached.
- `status`: `paused` (stopped by the requested time or step, more to do), `finished` (no events left, or only values of repeated forces to
  which the design did not react for a whole period),
  `breakpoint` (a time breakpoint was reached and deleted), `stopped` (06: a process stopped at a source line, the run is
  still in progress; see "Source debugger"), `interrupted` (41: the run was ended by a break request before its next time step;
  see "Interrupting a run"). Readers written before 06 reject `stopped`, before 41 `interrupted`, as an unknown status.
- A time breakpoint is reached when every event up to its time has been processed. If nothing happens at that
  exact time, `now` stays at the last event before it and `breakpoint.time` gives the breakpoint time.
- `state` of a process: `ready` (queued to run in the current or next cycle), `delayed` (waiting for a
  timeout), `waiting` (waiting for a signal event or suspended for good). `file` and `line` are `null` when
  the location is unknown. `file` is the name as given to `nvc -a`.
- Signal names in `examine`, `force`, `noforce` and `deposit` (09) may name an array element: one index per level in parentheses,
  `/tb/mem(5)`, `/tb/mem(5)(3)`; `[5]` is accepted too but needs Tcl quoting. Indexes are values of the index range (`mem(10 downto 7)`
  takes `mem(9)`); out of range is an error. Verilog memories take one index per unpacked dimension (`/top/m(3)`). `examine` shows
  Verilog variables and words as binary strings of `0 1 z x` (older kernels stopped with a fatal error on Verilog variables).
- `deposit` writes the driving value in the next delta cycle of the next `run` (VHDL driving value deposit): `examine` shows it after the
  next `run`. It lasts until a driver of that element changes it; writes of a design to other elements do not undo it. `readmem` deposits
  the words of a `readmemh` (default) or `readmemb` (`-binary`) file. Both are refused while a process is stopped, like `force`.
- `step -delta` (default) runs one simulation cycle, which is a delta cycle or the first cycle of a time
  step. `step -time` finishes the current time step including its delta cycles, or the whole next time step
  if the current one has finished.

Events are not pushed. A breakpoint is reported in the reply to the `run` or `step` that reached it, so the
GUI learns about it from the reply to its own request. Without `-json`, the same event is the result text
`breakpoint N at T fs`. This also holds for source line stops (06): the stop is the reply of the `run` or `step` that
started or resumed the run.

## Source debugger (change set 06)

Commands (all native, in the fork's shell; `docs/nvc-tcl-commands.md` has the plain text forms):

| Command | What it does |
|---------|--------------|
| `breakpoint add [-command script] file:line` | stop every process that starts to execute the line (since 11: the file must be a source of the design and the line must have a statement or one must follow it; a line without one moves to the next statement, reported in the reply); `file` is the whole path known to the kernel (as given to `nvc -a`) or its last components (`tb.vhd`, `src/tb.vhd`); separators `/` and `\` are equal, case is ignored on Windows. The line number follows the last colon, so `C:/x/tb.vhd:12` works |
| `run [-json]` while stopped | resume; a time is refused while stopped |
| `step [-into] [-command script] [-json]` | run until a process starts a new source line, in any process, entering called subprograms. Default when stopped; also allowed when not stopped (then it runs until the first statement) |
| `step -over [...]` | run until the stopped process starts a new line in the current frame or a caller (calls are run through; after `wait` it stops when the process resumes) |
| `step -out [...]` | run until the stopped process is back in the caller of the current frame; in the process frame itself it is `-over` |
| `stack [-json]` | the call stack of the stopped process |
| `locals [-frame n] [-json]` | variables of frame `n` (0 = innermost) |

While a process is stopped: `force`/`noforce`/`deposit` with arguments, `readmem`, `run <time>`, `step -delta` and `step -time` are refused (error),
everything else works (`examine`, `describe`, `processes`, `breakpoint`, other Tcl). `exit` exits at once, as always.

Change set 40: a time breakpoint added or deleted while stopped moves the end of the suspended run (before, the run went on to the limit
it had when it started, for ever with `run -all` on a free-running clock, and reported the breakpoint afterwards). A `$stop` in a run
started without line breakpoints leaves compiled code without the debug hook, which cannot be installed in the middle of a run: there
the statement steps are refused (`cannot step from a $stop ...`, the prompt comes back) and `breakpoint add file:line` prints a note that
it applies from the next run.

**Stop reply** (the reply of the `run` or `step` that started or resumed the run; `-json` decides its form):

    {"v":1,"now":6000000,"delta":0,"status":"stopped","stop":{"reason":"breakpoint","id":1,"process":"/pulser",
     "frame":{"level":0,"kind":"procedure","name":"toggle","symbol":"WORK.TCLDBG1.TOGGLE(sJIIQS)","file":"/src/tcldbg1.vhd","line":30}}}

(one line). `reason` is `breakpoint` (with `id`), `step`, or `stop` (change set 36: the process called the Verilog `$stop`; the shell
waits at the prompt as for a breakpoint and `run` continues after the `$stop`). `process` is the path of the stopped process as `processes`
gives it. `frame` is frame 0 of `stack`. Without `-json` the reply is the text `breakpoint 1 in /pulser at /src/tcldbg1.vhd:30`,
`stopped in /pulser at ...` or `$stop in /initial#2#2 at tb.v:12`. The reason `stop` is a new value in schema version 1; a reader that
rejects unknown reasons must accept it (lvdsim's `parseStopReply` in `gui/sim/parsers/json_replies.cpp` reads it as `StopReason::Stop`
and also takes a `$stop` reply without a frame).

**Frame** `F`: `{"level":0,"kind":"procedure","name":"toggle","symbol":"WORK.TCLDBG1.TOGGLE(sJIIQS)","file":"...","line":30}`.
`kind` is `process` (always the outermost frame; `name` is the process path), `function`, `procedure` or `other` (for example a
Verilog task; `name` is then the kernel's unit name). `symbol` is the kernel's unit name, unique per overload. `file` and `line` are
`null` when unknown. A caller frame shows the line of the call.

**Variables** of `locals`: `name` (lower case), `kind` (`variable`, `constant` or `parameter`), `type` (as the kernel prints it), `value`
in VHDL literal syntax (`3`, `'1'`, `"0101"`, `"abc"`, `1.5`, `(a => 7, b => '1')`, `(3, 4, 5)`, `("01", "10")`) or `null` when the
shell cannot show the type (access, file and protected types and records or arrays containing them, multi-dimensional arrays; signal and
file parameters). Arrays the value printer has no form for are shown element by element, at most 256 elements followed by `...`.
What is listed:
- process frames: the process's variables;
- procedure frames of procedures that can wait (they keep their state): their variables and parameters;
- functions, and procedures that cannot wait: nothing (their variables live in machine registers in this version);
- Verilog: nothing (Verilog variables are signals: use `examine`).

**How the GUI learns about a stop.** The stop is printed as the reply of the command that let the simulation run, right after the
prompt that preceded that command, and the shell then prints a new prompt and reads commands while the run is suspended inside the
kernel. With `OutputFilter`'s rule (a reply belongs to the command sent after the prompt it follows) nothing changes:

    % run -json                        <- command 0
    {"v":1,...,"status":"stopped",...} <- reply of command 0: the run is suspended, the shell is ready
    % stack -json                      <- command 1
    {"v":1,"frames":[...]}             <- reply of command 1
    % run -json                        <- command 2: resumes
    {"v":1,...,"status":"finished"}    <- reply of command 2 (or "stopped" again)
    %

So `NvcSession::busy()` becomes false at a stop (a prompt was printed) and the GUI may send commands. A command evaluated by a
breakpoint's `-command` script does not change the form of the reply (the command typed at the prompt decides it). If standard input
ends while stopped, the shell finishes the current cycle and quits.

**Cost.** The kernel keeps a table of where each source line starts in the interpreter's code (one 16 byte entry per line and basic
block). Without line breakpoints and stepping nothing else changes: same intermediate code, same interpreter loop, same compiled code.
While a line breakpoint exists or a step is pending, the kernel runs all code in the interpreter (compiled functions are switched back to it
and tier-up is suspended; the compiled code is used again at the next `run` without line breakpoints) on copies of the code with a marker
at each line start, which calls the shell's hook (one line number comparison per breakpoint). Measured (`docs/kernel-tests.md`): no
difference without breakpoints; a loop-heavy design runs about 8 times slower with a line breakpoint set than with compiled code.

## Interrupting a run (change set 41)

A `run` (also `run` given while stopped at a source line, and `step -into`, which runs until a statement) can be ended from outside: the
front end sends SIGINT to nvc (Linux, macOS), or on Windows a console `CTRL_BREAK_EVENT`. The shell then ends the run before its next time
step, so the time reached is complete (all delta cycles of `now` are done; the live stream has it) and replies as usual:

    {"v":1,"now":3842735000000,"delta":1,"status":"interrupted"}      (plain: "interrupted at 3842735000000 fs")

- The run counts as ended at `now`: `run <time>` afterwards runs to `now` + time, `run` without a time goes on until no events are left, as
  after a time breakpoint. Time breakpoints after `now` stay. If the run reached a time breakpoint or the end of the events in the same
  step, that status wins.
- The commands the front end wrote while the run was going are read after the reply, in order.
- Not running (idle at the prompt, or a process stopped at a source line, where the shell reads commands): `nvc -i` ignores the request.
  A `--do` script outside a run ends nvc as Ctrl-C always did.
- A process that loops without `wait` never returns to the kernel, so the run cannot end. A second request before the run reached its next
  time step ends nvc at once (exit status 130; data written at exit, such as coverage counts, is lost). lvdsim never sends a second one: it
  asks the user whether to kill the process instead.
- Delivery on Windows: a console event reaches every process of a process group attached to one console. lvdsim starts nvc with
  `CREATE_NEW_PROCESS_GROUP` (its process id is then the group id) and either lets it share the GUI's console (when the GUI has one) and calls
  `GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pid)`, or gives it a console of its own (`CREATE_NO_WINDOW`, the usual case for a GUI) and
  wraps the call in `AttachConsole(pid)` / `FreeConsole()`. `CTRL_C_EVENT` cannot be sent to a process group. Code:
  `NvcSession::interrupt()` in `gui/sim/nvc_session.cpp`; the GUI reads the status as `RunStatus::Interrupted`.
- Kernels before 41 die on SIGINT and on a console break (the GUI then reports that the simulation ended).

## Restart (change set 12)

`restart [-nobreakpoint] [-noforce] [-json]` starts the elaborated design again at time zero in the running process.

    {"v":1,"now":0,"delta":0,"status":"restarted","breakpoints":2,"forces":1}

| Member | Meaning |
|--------|---------|
| `now`, `delta` | always 0 |
| `status` | `"restarted"` |
| `breakpoints` | time and source line breakpoints kept (time breakpoints already reached were deleted when reached; `-nobreakpoint` deletes all) |
| `forces` | forces applied again: the values given with `force` that were still in effect, one entry per contiguous range; a list of values and times starts again from time zero (`-noforce`: none) |

- Kept: Tcl procedures and variables, breakpoints (line breakpoint hit counts start again at 0), shell forces, the waveform selection
  (the stream goes on, see "Restart" under Waveforms). Not kept: deposits, values in VHPI handles held in Tcl variables.
- **While a process is stopped at a source line** the kernel cannot drop the model in the middle of the process: `restart` returns at
  once with an empty reply and resumes; the rest of the cycle runs without stopping, then the `run` or `step` that was interrupted
  restarts and its reply is the restart reply above (status `"restarted"` instead of a run status). This is the same pattern as `run`
  given while stopped. Readers: `isRestartReply` / `parseRestartReply` (`gui/sim/parsers/json_replies.hpp`); check `isRestartReply` before
  `parseRunReply`, which rejects that status. Command helper: `restartCommand(keepForces, keepBreakpoints)` in `gui/sim/debug_commands.hpp`.
- Errors: `restart command is not supported` when the shell was started with VHPI plugins (`--load`) or without a design; a syntax error
  for unknown options.
- Cost (Windows, a mixed design of 2400 instances, 10 003 signals, `docs/kernel-tests.md`): about 22 ms, against 160 to 190 ms for a new
  `nvc -i` process up to its prompt (before the GUI has re-added its rows).
- Sources recompiled since the start are not seen: the kernel keeps the elaborated unit and the generated code it loaded. The GUI starts a
  new process in that case.

## Coverage (change sets 13 and 14)

**From the shell** (13): a design elaborated with `--cover` (`nvc -e --cover=... --cover-file=F top`) and run with `nvc -i` or `--do` now
loads the database like `nvc -r` and writes the run-time counts to `F` (default `<top>.ncdb`) when the shell ends: end of input, end of the
scripts, or `exit`. Before, the shell never wrote them (every count 0).

`coverage save [-json] [file]` writes the counts so far during a session (to `F`, or to `file`):

    {"v":1,"file":"top.ncdb","now":15000000}

`now` is the time the simulation has reached (fs). Plain reply: the file name. Errors: `coverage was not enabled when the design was
elaborated`; `cannot write coverage database <file>: <reason>`. Every write is complete (the counts of the session so far, never counted
twice), so the GUI can save, export and show the database while the simulation goes on. **Restart** keeps the coverage data: the counts of
all runs of the session add up, like two `nvc -r` runs on one database. For the counts of one run only, start a new process (elaborate
again).

**Export** (14): `nvc --cover-export --format=json [--relative=DIR] [-o FILE] DB...` writes one JSON object on one line, schema version 1
(`"v"`; a member that changes meaning or goes away increases it, new members may be added):

| Member | Meaning |
|--------|---------|
| `mask` | nvc's coverage mask (`cover_mask_t` bits: 1 statement, 2 branch, 4 toggle, 8 expression, 16 FSM state, 32 functional, higher bits are options) |
| `kinds` | the kinds the mask enables: `statement`, `branch`, `expression`, `toggle`, `state`, `functional` |
| `files` | source file names (relative to `--relative` when given); other members refer to them by index, -1 unknown |
| `scopes` | the scope tree in depth-first order, the same scopes in the same order as the XML export: `name`, `parent` (index, -1 only for the first, the library), `block` (`ENTITY-ARCHITECTURE`, instances only), `file`, `line` (0 unknown) |
| `bins` | every bin, in the order of the XML export: `scope` (index), `kind`, `hier` (full name, e.g. `WORK.TOP.U1._P0._S0._B0.BIN_TRUE`), `file`, `line`, `column` (1-based, 0 unknown; the location of the item), `hits`, `threshold` (hits needed, the item's `atleast`), `flags` (nvc bin flags), `excluded`, `user_excluded`, `unreachable` (a toggle that cannot happen: `hits` is 0) |

Strings escape `"`, `\` and control characters; names are ISO-8859-1 and bytes above 0x7e are written as `\u00XX`, so extended identifiers
(`\odd\name\`, `\y"q\`) give valid JSON. lvdsim reads it with `lvd::tools::cov::parseExportJson` (or `parseExport`, which takes either
format); `exportArgs(dbs, file, ExportFormat::Json)` plans the call. A kernel without change set 14 answers `unknown format 'json'`: use
`ExportFormat::Xml` then.

## How the GUI reads replies
- `OutputFilter` cuts every line that starts with `{"v":` out of the transcript text and reports it with the number of the
  prompt that precedes it. `NvcSession::send` returns the command number, so a reply belongs to the command with index
  prompt - 1. A command that fails has no reply; its handler is dropped when the shell is idle again.
- `gui/sim/parsers/json_replies.{hpp,cpp}` read the objects with QJsonDocument and return an error text for invalid
  JSON, a non-object, a missing or unknown `"v"`, or a missing member. `SimWindow` shows such a reply in the transcript.
- The shell only takes whole numbers for times (`breakpoint add 2.5 ns` is an error); the GUI converts decimals first.
- The command compatibility layer (`tcl/compat/lvdcompat.tcl`) passes `-json` through `run`; `step`, `breakpoint` and `processes` are native.
- The prompt (number) a reply follows is counted without the prompts on its own line before it: output of Tcl `puts` (the stop
  probe) comes right after the prompt, before the shell's echo, and may arrive in the same read as that prompt.
- The GUI session sets `::auto_noexec`: in the interactive shell Tcl would run an unknown command word as a program with the shell's
  standard input (`pause`, `sort`, `more`), which then reads the GUI's commands and the shell never answers again.
- `LVDSIM_SHELL_TRACE=<file>` makes `NvcSession` append every chunk written to and read from the shell, with a time stamp in
  microseconds and control bytes escaped (`\x01\x02%\x01\x02 ` is the prompt); off when unset.

## Port mode
The Objects pane draws an icon for the kind of every signal (in, out, inout, buffer, internal; see the tutorial). Where the modes come from:
- the **live stream** (no request needed): the `D` record after each `V` record (see "Live stream records"). `LiveReader` stores it per
  entry (`lvd::wave::Signal::direction()`, aliases included) and `ObjectsPane` shows it. FST files carry the same information
  (`fstVarDir`) and `loadFst` reads it; FST "implicit" stays Unknown because every producer writes it when it has no direction.
- `describe -json` member `"mode"` (on demand, for other clients). The GUI does not send it; `ObjectsPane::setPortModes` still takes such
  modes and they win over the store.
- `linkage` has no icon of its own: the pane shows the neutral one.
- Not shown: ports that NVC does not dump. A pure Verilog submodule's ports are collapsed into the parent's nets and have no entry of
  their own (neither in the stream nor in the shell); an input record port collapsed into the parent's record has none either.

## Source locations
`describe -location` (change set 42, `kernel/upstream/10-shell-describe-locations`) tells where things are declared. The GUI uses it for View
Declaration (Objects, Wave, List, Locals), View Definition and View Instantiation (Sim); see the tutorial.

```
% describe -json -location /uut/clk /uut/
{"v":1,"objects":[{"name":"clk","path":"/uut/clk","kind":"signal","type":"BIT","mode":"in","file":"src/sub.vhd","line":"3","column":"12"},
 {"name":"uut","path":"/uut/","kind":"region","unit":"work.sub(rtl)","unit_file":"src/sub.vhd","unit_line":"8","inst_file":"top.vhd","inst_line":"53"}]}
```

- Objects (signals, ports, Verilog nets and variables, and the new kinds `generic`, `constant`, `variable`): `"file"`, `"line"`, `"column"` of the
  declaration (line and column 1 based; a tab counts as one column). A port collapsed into the signal of an outer region gives the port
  declaration of the region asked about (`/uut/clk`: the port of `sub`, not the `clk` of the top level it is merged with); through a component
  instance it is the component's port. An element of a record or array signal gives the declaration of the whole signal.
- Regions: `"unit"` is `"lib.entity(arch)"` for a VHDL instance (a component instance gives the bound unit), `"lib.module"` for a Verilog
  instance (lower case), the label for a block or a generate iteration; `"unit_file"`/`"unit_line"` the start of that architecture, module or
  statement; `"inst_file"`/`"inst_line"` the statement in the parent that instantiates it (a generate iteration: the generate statement). The top
  level has no `inst_*` members. A record or array signal that shows up as a region has `"file"`, `"line"`, `"column"` instead.
- Paths: signals and regions as for `describe`; generics, constants and shared variables of a region as `<region>/<name>` (`/uut/width`),
  constants and variables of a process as `<region>/<process>/<name>` (`/uut/reg/count`, `/p/v` for a process of the top level). Variables of
  subprograms and Verilog parameters are not found.
- File names are as nvc knows them: as given at analysis, often relative to the folder the analysis ran in.
- As every value of the `describe -json` reply, the location values are JSON strings (`"line":"3"`); `parseDescribeReply` takes strings and
  numbers. The plain reply (a Tcl dictionary) has them too: `dict get [describe -location /uut/clk] line`.
- Without `-location` nothing changes. A kernel without the option refuses it (`describe` usage error), an older lvdsim kernel without the
  members answers without them: `DescribedObject::hasLocation()` is false.

How the GUI uses it (`gui/app/declaration_locator.*`, `gui/app/sim_window_source.cpp`):
- At the first prompt of a session it sends `describe -json -location {/}` once: a reply with `"unit_file"` means the kernel reports locations;
  otherwise (no members, or the option refused) every View Declaration / View Definition / View Instantiation entry is disabled with a tool tip
  that says so. Without a running simulation they are disabled too ("Needs a running simulation").
- Each path is asked on demand (`describe -json -location {<path>}`, sent like the `stack` and `locals` queries) and kept for the session; a new
  session or a restart clears the cache.
- Store paths map to shell paths by dropping the top-level name (`t.uut.clk` -> `/uut/clk`, scope `t.uut.g(0)` -> `/uut/g(0)/`, `t` -> `/`) and
  a trailing index range (`t.mem[3]` -> `/mem`).
- An element of an array of records is the scope `ra[0]` in the waveform and `/ra(0)/` in the shell, which also takes `/ra[0]/`; arrays with two
  dimensions are not in the waveform. Verilog names have the spelling of the source there and lower case in the shell, unless two names differ
  only in case. To find the same object the GUI compares exactly first, then without case (`indexOfPath`, `comparablePath`); it sends paths as
  the shell printed them.
- Relative file names are looked up in the folder the simulation started in, the project folder, the library folders (`--work`/`--map` of the
  session, the libraries of the Library pane, the library folders setting) and their parents, the coverage folders and the current folder; a file
  found nowhere is reported in the transcript with the folders searched.

## Objects, conditions and paths (0.3)

`info commands when` gives `when` with kernels that have these commands. The schema version stays 1: there are only new commands, options and members.

### A. Objects of an instance

#### `find objects`

    find objects [-r] [-kind <kind>,...] [-value] [-radix <r>] [-limit <n>] [-json] <region or pattern>

- `<region>`: path of a region (`/uut/`, `/uut`, `/`): everything declared in that instance, block or generate iteration. That is its signals and
  ports (elements of record signals one by one, `/uut/r/a`, as in `find signals`), generics, constants, parameters, shared variables, **and the
  constants and variables of its processes**. Subregions only with `-r`.
- `<region>/<process>` (`/uut/reg`): only the constants and variables of that process. A path of one object gives that object.
- With `*` it is a pattern matched against whole paths of the whole design, as in `find signals` (`*` also matches `/` and stands for at least one
  character). There is no `?`.
- `-kind`: list of `signal`, `port` (a signal with a mode other than internal), `generic`, `constant`, `parameter`, `localparam`, `variable`.
- `-value`: add the value. `-limit`: characters of a value before it is cut (default 1024, 0 is no limit); a cut value ends with `...` and may be
  a little longer than the limit, because the last element is printed whole.
- Plain reply: list of paths; with `-value` a list `path value path value ...`.

```
% find objects -json -value /uut/
{"v":1,"now":15000000,"delta":1,"objects":[
 {"name":"clk","path":"/uut/clk","kind":"signal","mode":"in","type":"STD_LOGIC","width":1,"value":"'1'"},
 {"name":"count","path":"/uut/count","kind":"signal","mode":"out","type":"UNSIGNED","width":8,"ranges":["7 downto 0"],"value":"\"00000101\""},
 {"name":"mem","path":"/uut/mem","kind":"signal","mode":"internal","type":"RAM_T","width":32,"ranges":["0 to 3","7 downto 0"],"value":"(\"00000000\", ...)"},
 {"name":"width","path":"/uut/width","kind":"generic","type":"INTEGER","value":"8"},
 {"name":"depth","path":"/uut/depth","kind":"parameter","type":"integer","value":"16"},
 {"name":"total","path":"/uut/reg/total","kind":"variable","process":"reg","type":"INTEGER","value":"3"}]}
```

(one line in reality)

| Member | Meaning |
|--------|---------|
| `now`, `delta` | only with `-value`: when the values were read |
| `region` | the path the paths of the objects start with, when it is not the one that was asked for (see Paths) and for an instance of a component |
| `block` | instances of a component: the path of the block of the bound unit, `/filt/avg_filter/`. Its objects are in the list, after those of the instance; its ports and generics are not repeated |
| `child` | rare: the instance that has the path that was asked for in the waveform, when the answer is for the block of a component with the same path |
| `name`, `path` | as in `describe`; `path` works in `examine` and `describe` (and `force` for signals) |
| `kind` | `signal`, `generic`, `constant`, `parameter`, `localparam`, `variable`. A port is a `signal` with `mode` `in`, `out`, ... as in `describe -json` |
| `mode` | signals only (ports of Verilog instances too, since revision 2), as in `describe -json` (absent for a mode view port) |
| `type` | as in `describe` |
| `width` | signals only: number of scalar elements |
| `ranges` | arrays: one text per dimension, outermost first, `7 downto 0`, `0 to 3`, Verilog `7:0`; absent for scalars and when not known |
| `process` | objects of a process: its name as `processes` gives it |
| `shared` | `true` for a shared variable, absent otherwise |
| `value` | with `-value`: text as `examine` prints it, or `null` when it cannot be shown (access, file, protected types; ...) |

#### `examine -all`: refresh the values

    examine -all [-r] [-kind ...] [-radix <r>] [-limit <n>] [-json] <region or pattern>

    {"v":1,"now":15000000,"delta":1,"values":["'1'","\"00000101\"",null,"8","16","3"]}

The values only, **in the order of `find objects` with the same `-r`, `-kind` and pattern**. The order and number of objects do not change during a
session, also not after `restart`. Use `find objects -json -value` once per instance and `examine -all -json` after every run.

#### `examine`, `describe`

Take the paths of all these objects: `examine /uut/width /uut/reg/total`. Elements: `/uut/reg/arr(3)`, `/uut/reg/rec.a`, and one bit of a Verilog
vector or memory word: `/uut/q[3]`, `/uut/mem[2][0]`. Reply unchanged. Errors:
`cannot find name '/uut/foo'`, `cannot display type LINE`, `index 9 is out of range for '/uut/reg/arr'`.
VHDL values are VHDL literals (`3`, `"0101"`, `(a => 7, b => '1')`). Verilog parameters print as a decimal number when declared without a range
(`8`), as a binary string with one (`00001000`), as `"text"` for strings, `1.5` for reals. `describe` also finds Verilog parameters.

#### Paths

- **Element of an array of records:** `/ra(0)/x`, nested `/na(-1)/a(1)/x`, two dimensions `/m(0,1)/x`, array of arrays `/aa(0)(1)/x`. The element
  is also a region (`/ra(0)/`), below the region of the whole array (`/ra/`). An index of an enumeration type is printed as its position.
  Accepted everywhere a path is read, patterns included: `/ra(0).x`, `/ra[0].x`, `/ra[0]/x`, `/e(green).x`.
- **Verilog names that differ only in case** (`a` and `A` in one module, instances `u` and `U`): both keep their spelling in the paths. Every other path is in
  lower case as before. A path finds the object with exactly that spelling; only without one the case is ignored, and then the object
  declared first is taken. Pass paths on as the kernel printed them, never in lower case.
- **Instances of a component:** the shell has one more level than the waveform, the block of the bound unit. It has the name of the entity or the
  Verilog module: `/filt/avg_filter/d1` is `/filt/d1` in the waveform. Both are accepted (also `/filt/g[0]/x`, and with several such levels). A complete
  path of the shell comes first: with an instance `same` inside the module `same`, `/u/same/v` is the `v` of the module and `/u/same/same/v` that of the
  instance inside. A name with exactly the spelling comes before one that differs in case. Patterns (`*`) are matched against the complete
  paths. Replies give the complete path.
- **Extended identifiers (VHDL):** `/\v(1) x\(2)`, `/\r and s\.\f = 1\`: the name ends at the closing backslash.
- **Escaped identifiers (Verilog):** printed without backslash and space (`/a+b`, `/u.1/z!`). Every command also accepts the way they are written in
  the source (`/\a+b `, `/\x[1] [2]`, `/\u.1 /\z! `, with the space).
  In a **condition** a name with characters other than letters, digits, `_`, `$`, `.`, `/` must be written like that: `/\a+b == 1`, not
  `/a+b == 1`. A Verilog name that itself ends with a backslash can be used if no other escaped name comes before it in the condition.

| Waveform (live stream, FST) | Shell |
|---|---|
| scope `ra[0]`, `na[-1]` > `a[1]`, `aa[0][1]`, `e[1]` (position) | `/ra(0)/`, `/na(-1)/a(1)/`, `/aa(0)(1)/`, `/e(1)/` (`[0]` is accepted as input) |
| arrays of records with two dimensions: not in the waveform | `/m(0,1)/x` |
| Verilog signals: spelling of the source | lower case unless two differ only in case: compare exactly first, then without case |
| instances: lower case, spelling of the source for names that differ only in case (new) | the same |

#### Ctrl-C (Ctrl-Break on Windows)

During a run as before. While another command or script runs it raises the Tcl error `interrupted`, which `catch` catches; `nvc --do` prints it
and ends with exit code 1, `nvc -i` prints it and gives a new prompt. At the prompt it is ignored. A second one before the first took effect ends
nvc with exit code 130. A command that waits for a child process returns when the child has ended.

### B. Conditions

#### `when`

    when [-label <name>] [-json] <condition> [<script>]     add; without a script: stop
    when [-json]                                            list
    nowhen [-json] <id>|<label>|all
    stop                                                    in a script: end the run here

```
% when -json {/uut/state == ERROR and /uut/count > 5} {puts "at $now: [examine /uut/count]"; stop}
{"v":1,"id":3,"condition":"/uut/state == ERROR and /uut/count > 5","true":false}
% run -json 1 us
{"v":1,"now":245000000,"delta":2,"status":"breakpoint","breakpoint":{"id":3,"time":245000000,"when":"/uut/state == ERROR and /uut/count > 5"}}
% when -json
{"v":1,"whens":[{"id":3,"condition":"...","script":"puts ...","hits":1}]}
% nowhen -json 3
{"v":1,"deleted":1}
```

- Ids are shared with `breakpoint`: `breakpoint delete 3` works, `breakpoint delete all` and `restart -nobreakpoint` delete conditions as well.
- `"label"` is a member of the replies and list entries when given. `"true":true` in the reply: the condition holds already; the script runs when it
  becomes true the next time (the plain form prints a note).
- **Condition:** comparisons joined by `and`, `or`, `not` (`&&`, `||`, `!`) and parentheses. A comparison is `<object> <op> <object or value>` with
  `==` `=` `!=` `/=` `<` `<=` `>` `>=`. An object alone is true when it is `true`, `'1'` or a number other than 0. `<signal>'event` is true
  in a delta cycle where the signal changed.
- **Objects:** paths as in `examine`, elements included (`/uut/mem(5)`). Values of generics, constants and variables can be read too; a condition
  with a variable is evaluated in every delta cycle.
- **Values:** as `examine` prints them: `'1'`, `"0101"`, `5`, `1.5`, `5 ns`, `true`, `IDLE`, Verilog `0101`; also `X"A5"`, `8'hA5`, and a decimal number
  for a vector (`/uut/count == 10`). A word of 0 1 x z digits with as many digits as the vector has bits is a bit string.
  Vectors compare with `<` `>` as numbers (signed for `SIGNED` and signed Verilog); with X or Z in them `<` `>` are false.
- **When it fires:** the kernel evaluates at the end of every simulation cycle (delta cycle) in which one of the signals changed, after all processes
  of that cycle have run. The script runs when the condition is true and was not true before (with `'event`: each time). So a value held
  for only one delta cycle is seen; a Verilog variable that changes twice in one cycle shows its last value.
- **Script:** runs between two delta cycles, at the global level, conditions in order of their id. `force`, `noforce`, `deposit`, `examine`, `puts`,
  `breakpoint`, `when`, `nowhen` work; `examine` sees a forced value at once, the processes see it in the next delta cycle of the same time.
  `run` and `step` are refused.
  `restart` ends the run and restarts. A script that fails ends the run like `stop` and its error is printed.
- **`stop`:** the run ends after that delta cycle; the reply has the status `breakpoint` that exists since schema version 1, with the id of the condition and
  the new member `when`. `now` is the present time, possibly in the middle of a time step; the next `run` goes on from there.

#### Conditions and hit counts on source line breakpoints

    breakpoint add [-condition <condition>] [-hits <n>] [-command <script>] [-json] <file>:<line>

```
% breakpoint add -json -condition {total > 100 and en = '1'} -hits 3 tb.vhd:42
{"v":1,"id":4,"file":"tb.vhd","line":42,"condition":"total > 100 and en = '1'","stop_hits":3}
% breakpoint list -json
{"v":1,"breakpoints":[{"id":4,"file":"tb.vhd","line":42,"hits":2,"condition":"total > 100 and en = '1'","stop_hits":3}],
 "whens":[{"id":3,"condition":"...","script":"...","hits":1}]}
```

- `hits` counts how often the line was reached with the condition true. With `-hits n` the process stops from the n-th time on.
- Names without `/` are looked up in the stopped process: variables and constants of the subprogram and process (loop variables too), then
  signals, generics and constants of its region and of the regions around it. Names with `/` are absolute.
- Errors in the condition are reported by `breakpoint add`. If a name cannot be checked then (line in a subprogram) and turns out not to exist, the
  process stops and a warning with the error is printed. `'event` is allowed. The parameters and variables of a **function** (and of a procedure
  that keeps them in registers, the same that `locals` does not show) cannot be read: the process stops with `the value of 'x' is not known here`.
- Members `condition` and `stop_hits` only when given. `whens` in `breakpoint list -json` only when there are any; they are **not** in the array
  `breakpoints`, because GUIs up to 0.2 refuse entries without `time` or `file`.
- To change a condition: delete and add.

`restart` keeps conditions (hits back to 0) unless `-nobreakpoint`; its member `breakpoints` counts them too.

#### Run to an absolute time

No native option: `run @<time>` of the command layer (`tcl/compat`) does it for the console and for run-to-cursor.

## Quiet commands
Commands the GUI sends on its own account to fill the Objects, Watch and Forces docks, tool tips and dialogs must not appear in the
transcript, not even when they fail. They have this form (`gui/sim/shell_queries.cpp`):

    set ::lvdsim_quiet 1; if {[catch {<command>} ::lvdsim_quiet]} {<error as JSON>} ...

- `OutputFilter` drops the echo of a line that starts with `set ::lvdsim_quiet 1;` and the prompt after it.
- All questions of the GUI are sent this way (`SimWindow::ask`): processes, breakpoint list, stack, locals, source locations. The start lines, the
  question for the command names and `exit` only have the prefix (`unseenCommand`): their errors stay visible.
- Commands of the user that need `-json` (`run`, `step`, `restart`, `coverage save`, time breakpoints) keep their echo, but in the form without
  it: `NvcSession::send(command, shownAs)`, `OutputFilter::showCommandAs`. The filter knows the number of the command from the prompts, so
  that a typed `run -json` stays as it was typed.
- The line always answers with one JSON object: the reply of the command when it is JSON, `{"v":1,"ok":true}` when it succeeds with another
  result, `{"v":1,"error":"text"}` when it fails.
- At the first prompt the GUI tries `find objects` and `when -json` to learn what the simulator has. Without them the Objects dock shows what
  the waveform has, as in 0.2.
- Objects and values are asked for per instance: `find objects -json -value <region>` once, then `examine -all -json <region>`, whose values come in
  the same order; a different number of values makes the GUI ask for the objects again. Nothing is asked for while a run is going.
- Memory window: the arrays of the design are listed once per session (`find objects -r`, filtered in Tcl; one element of a VHDL array is read to
  see whether its elements are vectors or integers), when the dock is open or `add mem` asks for one that is not in the waveform. The words are read with
  `examine` in one Tcl loop per request: blocks of 256 words for the cells on view, 4096 words at a time for Find and Save.
- Vectors come in binary whatever the radix, so the GUI converts them and a change of the radix needs no command.

## Open items
- Native command list: see `docs/nvc-tcl-commands.md`.
- `restart` does not load a design recompiled after the start: the GUI starts a new process when sources changed.
- Source debugger (06) limits: no parameters or variables of functions (and of procedures that cannot wait), stops only in
  processes and what they call (not in resolution or conversion functions run outside a process), `run <time>` is refused while
  stopped.
