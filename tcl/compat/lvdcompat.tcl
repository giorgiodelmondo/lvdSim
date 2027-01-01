# SPDX-License-Identifier: GPL-3.0-or-later
# Familiar simulator commands for the NVC interactive shell.
#
# Loaded by `vsim -c` before the user's script. It maps the common simulation control commands onto the
# native NVC shell commands and accepts (without effect) the ones that only matter in a GUI, so that
# existing .do scripts keep running. Written from the behaviour scripts rely on; see docs/command-compat.md
# for what is native, wrapped, accepted or unsupported.

namespace eval ::lvd {
    variable version 1
    # The GUI sets this to 1 before sourcing this file; commands that only make sense in a GUI then tell
    # it about themselves with a "@@lvd<key> ..." line on stdout, which the GUI removes from the transcript.
    if {![info exists gui]} { variable gui 0 }
    variable defaultRunFs 100000000   ;# 100 ns, the usual default run length

    # The interpreter of the shell does not look at the locale and starts with ISO 8859-1 on Linux: file names
    # with accented letters are not found and text is printed wrong. Take UTF-8 when the locale says so.
    proc useLocaleEncoding {} {
        if {$::tcl_platform(platform) ne "unix" || [encoding system] ne "iso8859-1"} { return }
        foreach name {LC_ALL LC_CTYPE LANG} {
            if {[info exists ::env($name)] && $::env($name) ne ""} {
                if {[regexp -nocase {utf-?8} $::env($name)]} {
                    encoding system utf-8
                    foreach channel {stdout stderr} { fconfigure $channel -encoding utf-8 }
                }
                return
            }
        }
    }
    useLocaleEncoding

    # What the program that started this process hands over in the environment, so that no other user sees it and
    # the design cannot ask for it: the key of the control lines it reads in the output, a key for the designs that
    # scripts load, and, for the simulator of such a design, where the script waits and the key it expects.
    variable hostKey {}
    variable linkSecret {}
    variable link {}
    foreach {name variables} {LVDSIM_KEY {hostKey linkSecret} LVDSIM_LINK link} {
        if {[info exists ::env($name)]} {
            if {[llength $variables] == 1} { set link $::env($name) } else { lassign $::env($name) {*}$variables }
            unset ::env($name)
        }
    }
    unset -nocomplain name variables

    proc warn {text} { puts stderr "** Warning: (lvdsim) $text" }

    proc notify {args} {
        variable gui
        if {$gui} {
            variable hostKey
            puts "@@lvd$hostKey [list {*}$args]"
            flush stdout
        }
    }

    proc unsupported {name hint} {
        return -code error "$name is not supported yet ($hint)"
    }

    # Commands that are accepted without effect say so once per session. An ordinary text line on stdout, so
    # that it also shows in the transcript of the GUI.
    variable noted {}
    proc note {command text} {
        variable noted
        if {[dict exists $noted $command]} { return }
        dict set noted $command 1
        puts "** Note: (lvdsim) $command has no effect: $text"
    }

    # "100 ns", "100ns", "1.5 us", "0.25ms" -> integer femtoseconds
    proc timeToFs {args} {
        set text [string trim [join $args " "]]
        if {![regexp -nocase {^([0-9]*\.?[0-9]+)\s*(fs|ps|ns|us|ms|sec|s)$} $text -> value unit]} {
            return -code error "invalid time \"$text\""
        }
        switch -- [string tolower $unit] {
            fs      { set mult 1 }
            ps      { set mult 1000 }
            ns      { set mult 1000000 }
            us      { set mult 1000000000 }
            ms      { set mult 1000000000000 }
            default { set mult 1000000000000000 }
        }
        set fs [expr {round($value * $mult)}]
        if {$fs > 0x7fffffffffffffff} { return -code error "the time \"$text\" is too large" }
        return $fs
    }

}

# --- now ---------------------------------------------------------------------------------------
# The kernel links ::now (read only, in fs) to the time of the last event, so after `run 12 ns` it still holds
# 10 ns when nothing happened later. The next run counts from 12 ns, and that is what $now has to say. The
# read trace below raises the value to the time the last run reached; the kernel's own value wins when it is
# later (after step, or while a process is stopped at a source line). A trace on a variable is off while its
# own handler runs, which is why the handler can write the read only variable.
namespace eval ::lvd {
    variable reached 0    ;# time up to which the simulation has been run, in fs
    variable restarts 0   ;# number of restarts, so that a run that ended in a restart can tell
    variable unfinished {} ;# where a run that a break ended was going: a time in fs, "all", or {}
    variable resumed 0    ;# run or step has let the process go on that is stopped at a source line
    variable remote {}    ;# channel to the simulator of a design loaded by a script (vsim), see below
    variable remoteTime {0 0}
    proc readNow {args} {
        variable reached
        variable remote
        variable remoteTime
        if {$remote ne {}} {
            set ::now [lindex $remoteTime 0]
        } elseif {![info exists ::now] || $::now < $reached} {
            set ::now $reached
        }
    }
    proc readDeltas {args} {
        variable remote
        variable remoteTime
        if {$remote ne {}} { set ::deltas [lindex $remoteTime 1] }
    }
}
trace add variable ::now read ::lvd::readNow
trace add variable ::deltas read ::lvd::readDeltas

rename restart ::lvd::nativeRestart
proc restart {args} {
    set opts {}
    foreach a $args {
        # Restart without asking, and window contents that are kept anyway: nothing to do.
        if {$a ni {-f -force -nolist -nolog -nowave}} { lappend opts $a }
    }
    set result [::lvd::nativeRestart {*}$opts]
    set ::lvd::reached 0
    set ::lvd::unfinished {}
    incr ::lvd::restarts
    return $result
}

# --- run ---------------------------------------------------------------------------------------
rename run ::lvd::nativeRun

# True while a process is stopped at a source line (the native stack command only works then).
proc ::lvd::stoppedInProcess {} {
    expr {[llength [info commands ::stack]] > 0 && ![catch {::stack}]}
}

# run [<time>|-all|-continue|@ <time>]. While a process is stopped at a source line, run without a time (and
# run -continue) resumes the suspended run; a time is refused by the kernel then, with its own message. After a
# run that a breakpoint, a condition or Ctrl-C ended, run -continue goes on to where that run was going.
proc run {args} {
    set all 0
    set rest {}
    set json {}
    foreach a $args {
        switch -- $a {
            -all      { set all 1 }
            -json     { set json {-json} }
            -continue {
                if {[::lvd::stoppedInProcess] || $::lvd::unfinished eq "all"} {
                    set all 1
                } elseif {$::lvd::unfinished ne {} && $::lvd::unfinished >= $::now} {
                    lappend rest "@ $::lvd::unfinished fs"
                }
            }
            -step - -next - -over - -out {
                return -code error "run $a is not supported: use step -into, step -over or step -out"
            }
            default   { lappend rest $a }
        }
    }
    set stopped [::lvd::stoppedInProcess]
    if {$stopped && ($all || [llength $rest] == 0)} {
        set result [::lvd::nativeRun {*}$json]
        set ::lvd::resumed 1
        return $result
    }

    set absolute [string match @* [lindex $rest 0]]
    if {$absolute} { set rest [string range [string trim [join $rest " "]] 1 end] }
    if {$all} {
        set duration {}
    } elseif {[llength $rest] == 0 && !$absolute} {
        set duration $::lvd::defaultRunFs
    } else {
        set duration [::lvd::timeToFs {*}$rest]
        if {$absolute && !$stopped} {
            set duration [expr {$duration - $::now}]
            if {$duration < 0} {
                return -code error "run @: the time [string trim [join $rest " "]] is before the current time ($::now fs)"
            }
            if {$duration == 0} {   ;# already there; the kernel refuses a run of no length
                if {$json eq {}} { return }
                return "{\"v\":1,\"now\":$::now,\"delta\":$::deltas,\"status\":\"paused\"}"
            }
        }
    }

    # At the global level: commands given while a process is stopped at a breakpoint run inside this call, and
    # must see the user's variables and $now, not the ones of this procedure.
    set restarts $::lvd::restarts
    if {$duration eq {}} {
        set target {}
        set result [uplevel #0 [list ::lvd::nativeRun {*}$json]]
    } else {
        set target [expr {$::now + $duration}]
        set result [uplevel #0 [list ::lvd::nativeRun {*}$json $duration fs]]
    }
    ::lvd::throwPending
    if {$::lvd::unloaded} {   ;# quit -sim while a process was stopped, or in the commands of a condition, ended this run
        if {$::lvd::refused ne {}} { return -code error $::lvd::refused }
        return
    }
    if {$restarts != $::lvd::restarts} { return $result }   ;# restarted while a process was stopped
    set wanted [expr {$target eq {} ? "all" : $target}]
    set broke 1
    if {[regexp {^breakpoint \d+ at (\d+) fs|"breakpoint":\{"id":\d+,"time":(\d+)} $result -> plain fromJson]} {
        set target $plain$fromJson
    } elseif {[regexp {^interrupted at|"status":"interrupted"} $result]} {
        set target {}   ;# ended at the last event: the kernel's own time
    } else {
        set broke 0
    }
    if {$target ne {}} { set ::lvd::reached $target }
    set ::lvd::unfinished [expr {$broke ? $wanted : {}}]
    if {$broke} { ::lvd::atBreak }
    return $result
}

# step: the native command. In a do script (batch) the script goes on while the process is stopped after a
# step to a source line; without this the kernel would read commands from standard input there.
rename step ::lvd::nativeStep
proc step {args} {
    set stopped [::lvd::stoppedInProcess]
    set at [lsearch -exact $args -command]
    if {$at >= 0 && $at + 1 < [llength $args]} {
        lset args $at+1 [::lvd::hostScript [lindex $args $at+1]]
    } elseif {!$::lvd::gui && ($stopped || [lsearch -regexp $args {^-(into|over|out)$}] >= 0)
              && "-delta" ni $args && "-time" ni $args && [::lvd::inScript]} {
        lappend args -command [::lvd::hostScript ::lvd::atStep]
    }
    set result [uplevel #0 [list ::lvd::nativeStep {*}$args]]
    if {$stopped} {
        set ::lvd::resumed 1
        return $result
    }
    ::lvd::throwPending
    if {[string match "breakpoint * fs*" $result]} { ::lvd::atBreak }
    return $result
}

# --- force / noforce / deposit -----------------------------------------------------------------
# The native commands want VHDL literals ('1', "0101") of exactly the right size. These wrappers take values the
# way scripts write them (1, z, 16#55, 0x55, 10#5, 0101) and turn them into what the signal needs, which they
# find out from its type name and its present value.
rename force ::lvd::nativeForce
rename noforce ::lvd::nativeNoforce
rename deposit ::lvd::nativeDeposit

namespace eval ::lvd {
    # The name as the kernel knows it: as written, else in lower case (VHDL names have no case). An unknown
    # name is returned as written, for the kernel's own message.
    proc signalName {name} {
        set lower [string tolower $name]
        if {$lower eq $name} { return $name }
        if {![catch {nativeExamine $name} message] || ![string match "*cannot find name*" $message]} { return $name }
        if {![catch {nativeExamine $lower} message] || ![string match "*cannot find name*" $message]} { return $lower }
        return $name
    }

    # Declared type of a signal, or of the array when name is an element such as /dut/mem(3).
    proc signalType {name} {
        set start [expr {[string last / $name] + 1}]
        if {[catch {dict get [::describe $name] type} type]
            && (![regexp -indices -start $start {[(\[]} $name at]
                || [catch {dict get [::describe [string range $name 0 [lindex $at 0]-1]] type} type])} {
            return UNKNOWN
        }
        return $type
    }

    # VHDL type names are in upper case (or extended identifiers), Verilog ones are keywords, perhaps none.
    proc isVerilogType {type} { regexp {^([a-z]|\[|$)} $type }

    # Digits of base 2, 8 or 16 as bits; a metavalue digit stands for a whole group.
    proc digitsToBits {digits base} {
        set width [dict get {2 1 8 3 16 4} $base]
        set bits {}
        foreach c [split [string toupper [string map {_ {}} $digits]] {}] {
            if {[string first $c "UXZWLH-"] >= 0} {
                append bits [string repeat $c $width]
            } elseif {[scan $c %x n] == 1 && $n < $base} {
                append bits [format %0${width}b $n]
            } else {
                return -code error "'$c' is not a digit of base $base"
            }
        }
        if {$bits eq {}} { return -code error "no digits" }
        return $bits
    }

    # A value for a vector of width bits as a string of exactly that many bits. Returns {} when the text is
    # not in one of the known forms; a value that is, but does not fit, is an error.
    proc vectorBits {value width} {
        set value [string trim $value]
        set base 2
        if {[regexp {^"([^"]*)"$} $value -> digits]
            || [regexp {^0[bB]([^#'"]+)$} $value -> digits]} {
        } elseif {[regexp -nocase {^([xbo])"([^"]*)"$} $value -> letter digits]
                  || [regexp -nocase {^\d*'s?([bodh])([^'"]+)$} $value -> letter digits]} {
            set base [dict get {b 2 o 8 d 10 h 16 x 16} [string tolower $letter]]
        } elseif {[regexp {^(\d+)#([^#]+)#?$} $value -> base digits]} {
            if {$base ni {2 8 10 16}} { return -code error "value '$value': number base $base is not supported" }
        } elseif {[regexp {^0[xX]([^#'"]+)$} $value -> digits]} {
            set base 16
        } elseif {[regexp {^0[oO]([^#'"]+)$} $value -> digits]} {
            set base 8
        } elseif {[regexp -nocase {^[01uxzwlh_-]+$} $value]
                  && !([regexp {^-\d+$} $value] && [string length $value] != $width)} {
            set digits $value
        } else {
            return {}
        }

        if {$base == 10} {
            set number [string map {_ {}} $digits]
            if {![regexp {^-?\d+$} $number]} { return -code error "value '$value' is not a decimal number" }
            scan $number %lld number
            if {$number >= (1 << $width) || $number < -(1 << ($width - 1))} {
                return -code error "value '$value' does not fit into $width bits"
            }
            if {$number < 0} { set number [expr {$number + (1 << $width)}] }
            return [format %0${width}llb $number]
        }

        if {[catch {digitsToBits $digits $base} bits]} { return -code error "value '$value': $bits" }
        set length [string length $bits]
        if {$length > $width} {
            if {[string trim [string range $bits 0 end-$width] 0] ne {}} {
                return -code error "value '$value' does not fit into $width bits"
            }
            return [string range $bits end-[expr {$width - 1}] end]
        }
        # Missing bits on the left are 0, or the metavalue the value starts with (z is all high impedance).
        set first [string index $bits 0]
        set fill [expr {[string first $first "UXZW-"] >= 0 ? $first : 0}]
        return [string repeat $fill [expr {$width - $length}]]$bits
    }

    # A based number (16#2A, 0x2A) as a decimal one, anything else unchanged: for integers and reals.
    proc plainNumber {value} {
        set prefix {2 0b 8 0o 10 {} 16 0x}
        if {[regexp {^(-?)(\d+)#(-?)([0-9a-fA-F_]+)#?$} $value -> minus base minus2 digits]
            && [dict exists $prefix $base]} {
            set digits [string map {_ {}} $digits]
            if {$base == 10} { set digits [string trimleft $digits 0]; if {$digits eq {}} { set digits 0 } }
            set number [dict get $prefix $base]$digits
            if {![string is entier -strict $number]} { return -code error "value '$value' is not a number" }
            if {"$minus$minus2" ne {}} { return [expr {-$number}] }
            return [expr {$number}]
        }
        if {[regexp -nocase {^0x[0-9a-f]+$} $value]} { return [expr {$value}] }
        return $value
    }

    # The spellings of value to offer to the kernel for this signal, the best one first.
    proc signalValues {name value} {
        set type [signalType $name]
        set known [expr {![catch {nativeExamine $name} current]}]

        if {[isVerilogType $type]} {
            set keyword [lindex [split $type " \["] 0]
            if {$keyword in {real shortreal realtime}} { return [list [plainNumber $value]] }
            if {!$known} { return [list $value] }
            set width [string length $current]
            if {[regexp {^'(.)'$} $value -> c]} { set value $c }
            if {$keyword in {integer int shortint longint byte time} && [regexp {^-?\d+$} $value]} {
                set value 10#$value
            }
            set bits [vectorBits $value $width]
            if {$bits eq {}} { return [list $value] }
            return [list [string map {U X W X - X L 0 H 1} $bits]]
        }

        if {!$known} { return [list [plainNumber $value]] }
        if {$current in {TRUE FALSE}} {
            return [list [expr {$value eq "1" ? "true" : $value eq "0" ? "false" : $value}]]
        }
        if {[regexp {^'.'$} $current]} {   ;# std_logic, bit, character and similar
            if {[string length $value] == 1} { return [list $value '$value' '[string toupper $value]'] }
            # As many as above, in the same order: assign takes the same position for all values of a list.
            if {[regexp {^'.'$} $value]} { return [list $value $value [string toupper $value]] }
            if {[regexp {^(\d+#|0[xXbBoO]|\d*'[sS]?[bodhBODH])} $value]} { return [list '[vectorBits $value 1]'] }
            return [list $value]
        }
        set bits [bitString $current]
        if {$bits ne {} && $type ne "STRING"} {
            set text [vectorBits $value [string length $bits]]
            if {$text ne {}} { return [list $text] }
            if {[regexp {^-?\d+$} $value]} {
                return -code error "value '$value' is not a bit string; write 10#$value for a decimal number"
            }
            return [list $value]
        }
        if {[string is double -strict $current]} { return [list [plainNumber $value]] }
        return [list $value]
    }

    # Runs `command name value ?time? ?value time ...?` (force or deposit) with the first spelling of the values
    # the kernel takes; pairs is a list of values and times, a time may be {}. A complaint about anything but a
    # value (an unknown name, times out of order) ends the search, so that it is the message the user gets.
    proc assign {command opts name pairs {tail {}}} {
        set lists {}
        set most 1
        foreach {value time} $pairs {
            if {[catch {signalValues $name $value} candidates]} {
                return -code error "[string tolower [string range $command 6 end]] $name: $candidates"
            }
            lappend lists $candidates $time
            set most [expr {max($most, [llength $candidates])}]
        }
        for {set i 0} {$i < $most} {incr i} {
            set words {}
            foreach {candidates time} $lists {
                lappend words [lindex $candidates [expr {min($i, [llength $candidates] - 1)}]]
                if {$time ne {}} { lappend words $time }
            }
            if {![catch {$command {*}$opts $name {*}$words {*}$tail} result options]} { return $result }
            if {![string match "value * is not valid for *" $result]} { break }
        }
        return -options $options $result
    }

    # Takes a time from the front of the list in wordsVar, as one word ({5 ns}, 5ns) or two (5 ns), and returns
    # it as the kernel wants it. As for run, a time needs a unit, except zero.
    proc takeTime {wordsVar} {
        upvar 1 $wordsVar words
        set words [lassign $words time]
        if {[regexp {^[\d.]+$} $time] && [regexp -nocase {^([fpnum]?s|sec)$} [lindex $words 0]]} {
            set words [lassign $words unit]
            append time " " $unit
        }
        if {[regexp {^\s*0*\.?0+\s*$} $time]} { return "0 fs" }
        if {[catch {timeToFs $time} fs]} {
            return -code error "force: $fs; a time is a number with a unit, such as {5 ns} or 5ns"
        }
        return "$fs fs"
    }

    # The values and times of a force as a flat list: `0 0, 1 {5 ns}, 0 7 ns`. Commas may stand anywhere
    # between the pairs (`0 0,1 5ns`), the whole list may be one word, and the commas may be missing. A comma
    # in a character, a string or parentheses belongs to the value.
    proc forcePairs {words} {
        set groups {}
        set group {}
        foreach w $words {
            set atoms [regexp -all -inline {'.'|"[^"]*"|\((?:[^()]|\([^()]*\))*\)|\{[^{}]*\}|.} $w]
            if {"," ni $atoms} { lappend group $w; continue }
            set word {}
            foreach a [concat $atoms [list " "]] {
                if {$a ne "," && ![string is space $a]} {
                    append word [expr {[string length $a] > 1 ? [string trim $a "{}"] : $a}]
                    continue
                }
                if {$word ne {}} { lappend group $word; set word {} }
                if {$a eq ","} { lappend groups $group; set group {} }
            }
        }
        lappend groups $group

        set pairs {}
        foreach group $groups {
            if {[llength $group] == 0} { return -code error "force: a value is missing before or after a comma" }
            while {[llength $group] > 0} {
                set group [lassign $group value]
                if {[llength $group] > 0} {
                    lappend pairs $value [takeTime group]
                } elseif {$pairs eq {}} {
                    lappend pairs $value "0 fs"   ;# the first value may come without a time: now
                } else {
                    return -code error "force: the value '$value' has no time"
                }
            }
        }
        return $pairs
    }
}

# force <signal> <value> [<time>][, <value> <time>]... [-repeat <time>] [-cancel <time>]: times count from now. The
# kernel plays the list; force without a signal lists what is forced and the values still to come.
proc force {args} {
    set usage "usage: force \[-freeze|-drive|-deposit\] <signal> <value> \[<time>\]\[, <value> <time>\]...\
        \[-repeat <time>\] \[-cancel <time>\]"
    set positional {}
    set opts {}
    set tail {}
    set deposit 0
    while {[llength $args] > 0} {
        set args [lassign $args a]
        switch -- $a {
            -freeze - -drive { continue }
            -deposit { set deposit 1; continue }
            -json { set opts -json; continue }
            -repeat - -r - -cancel - -c {
                if {[llength $args] == 0} { return -code error "force: $a needs a time; $usage" }
                lappend tail [expr {$a in {-repeat -r} ? "-repeat" : "-cancel"}] [::lvd::takeTime args]
                continue
            }
        }
        if {[llength $positional] == 0 && [string match -* $a]} {
            return -code error "force: unknown option $a; $usage"
        }
        lappend positional $a
    }
    if {[llength $positional] == 0 && $tail eq {} && !$deposit} { return [::lvd::nativeForce {*}$opts] }
    if {[llength $positional] < 2} { return -code error $usage }

    set pairs [::lvd::forcePairs [lassign $positional name]]
    set name [::lvd::signalName $name]
    if {$deposit} {
        if {$tail ne {} || [llength $pairs] != 2 || [lindex $pairs 1] ne "0 fs"} {
            return -code error "force -deposit $name: takes one value, which acts now; nothing was changed"
        }
        return [::lvd::assign nativeDeposit $opts $name [list [lindex $pairs 0] {}]]
    }
    return [::lvd::assign nativeForce $opts $name $pairs $tail]
}

proc noforce {args} {
    set names {}
    foreach n $args { lappend names [expr {$n eq "*" ? $n : [::lvd::signalName $n]}] }
    return [::lvd::nativeNoforce {*}$names]
}

proc deposit {args} {
    set opts {}
    while {[lindex $args 0] eq "-json"} { lappend opts -json; set args [lrange $args 1 end] }
    if {[llength $args] != 2} { return -code error "usage: deposit <signal> <value>" }
    lassign $args name value
    return [::lvd::assign nativeDeposit $opts [::lvd::signalName $name] [list $value {}]]
}

# --- examine -----------------------------------------------------------------------------------
# The native examine looks names up exactly as written, prints vectors of std_logic in binary whatever the
# radix, and prints unsigned and signed as an aggregate of characters. VHDL names are not
# case sensitive (`/dut/REG_DATA` is `/dut/reg_data`) and a radix is expected to apply to vectors too, so this
# wrapper retries a name that is not found in lower case, writes one-dimensional arrays of bits as bit strings
# and converts them to the radix asked for (hexadecimal, octal, unsigned, decimal/signed). -json is passed
# through unchanged: the GUI uses it with names it got from the kernel.
rename examine ::lvd::nativeExamine
catch {rename exa {}}

namespace eval ::lvd {
    variable defaultRadix {}           ;# set by the radix command, as examineRadix returns it
    variable defaultRadixName symbolic ;# ... and as the user wrote it

    # Radix names of the familiar flow -> hex, oct, unsigned, signed or {} (the native default).
    proc examineRadix {name} {
        variable radixes
        if {[dict exists $radixes [string trimleft $name -]]} { return user:[string trimleft $name -] }
        switch -- [string tolower [string trimleft $name -]] {
            h - hex - hexadecimal           { return hex }
            o - oct - octal                 { return oct }
            u - unsigned                    { return unsigned }
            d - dec - decimal - s - signed  { return signed }
            b - bin - binary - symbolic     { return {} }
            default { return -code error "unknown radix \"$name\": use binary, octal, hexadecimal, unsigned or decimal" }
        }
    }

    # One name; a name that is not found is tried again in lower case (VHDL). Extended identifiers
    # (\Name\) and Verilog names are case sensitive and found as written.
    proc examineName {opts name} {
        if {![catch {nativeExamine {*}$opts $name} value options]} { return $value }
        set lower [string tolower $name]
        if {$lower ne $name && [string first "\\" $name] < 0 && [string match "*cannot find name*" $value]
            && ![catch {examineName $opts $lower} lowered]} {
            return $lowered
        }
        if {![catch {examineSlice $name} slice]} { return $slice }
        if {![catch {examineRecord $opts [string trimright $name /]} record]} { return $record }
        return -options $options $value
    }

    # Names whose range came as words of their own, /q(3 downto 0) without braces, put together again.
    proc joinSlices {words} {
        set names {}
        set open {}
        foreach w $words {
            if {$open ne {}} {
                append open " " $w
            } elseif {[regexp {\([^)]*$} $w]} {
                set open $w
            } else {
                lappend names $w
                continue
            }
            if {[string match "*)" $w]} { lappend names $open; set open {} }
        }
        if {$open ne {}} { lappend names $open }
        return $names
    }

    # Part of a one-dimensional array of bits: /q(3 downto 0), /q[3:0]. Fails when it is not one.
    proc examineSlice {name} {
        if {![regexp {^(.*)[(\[]\s*(\d+)\s*(downto|to|:)\s*(\d+)\s*[)\]]$} $name -> array first way last]} {
            error "not a slice"
        }
        set array [signalName $array]
        set value [nativeExamine $array]
        set quote [expr {[string index $value 0] in {\" (} ? "\"" : ""}]
        set bits [bitString $value]
        if {$bits eq {}} { set bits $value }   ;# Verilog
        if {![regexp {^[01UXZWLHuxzwlh-]+$} $bits]
            || ![regexp {"ranges":\["(-?\d+)(?: (?:down)?to |:)(-?\d+)"\]} [nativeFind objects -json $array] -> left right]} {
            error "not an array of bits"
        }
        foreach i [list $first $last] {
            if {$i < min($left, $right) || $i > max($left, $right)} { error "index out of range" }
        }
        set from [expr {abs($first - $left)}]
        set to [expr {abs($last - $left)}]
        if {$from > $to || ($way eq "downto" && $left < $right) || ($way eq "to" && $left > $right)} {
            error "wrong direction"
        }
        return $quote[string range $bits $from $to]$quote
    }

    # A record signal, which the kernel knows by its elements only, as an aggregate: (a => '1', b => "01").
    proc examineRecord {opts path} {
        set names {}
        foreach element [nativeFind signals $path/*] {
            set field [lindex [split [string range $element [string length $path]+1 end] /] 0]
            if {$field ni $names} { lappend names $field }
        }
        if {$names eq {} || [dict exists [instances] "$path/"]} { error "not a record" }
        set out {}
        foreach field $names {
            if {[catch {nativeExamine {*}$opts $path/$field} value]} { set value [examineRecord $opts $path/$field] }
            lappend out "$field => $value"
        }
        return "([join $out {, }])"
    }

    # The bits of a value that is a vector of std_logic or bit: "0101" or ('0', '1', '0', '1'); else {}.
    proc bitString {value} {
        if {[regexp {^"([01UXZWLH-]+)"$} $value -> bits]} { return $bits }
        if {[regexp {^\('[01UXZWLH-]'(, '[01UXZWLH-]')*\)$} $value]} {
            return [string map {( {} ) {} ' {} , {} " " {}} $value]
        }
        return {}
    }

    # Every aggregate of bit characters in a value, also inside a larger one, as a bit string.
    proc joinBits {value} {
        set out {}
        while {[regexp -indices {\('[01UXZWLH-]'(, '[01UXZWLH-]')*\)} $value at]} {
            lassign $at first last
            append out [string range $value 0 $first-1] "\"[bitString [string range $value $first $last]]\""
            set value [string range $value $last+1 end]
        }
        return $out$value
    }

    # Digits of the bit string bits (most significant first) in groups of `width` bits. A group with
    # metavalues shows the metavalue when all its bits have it, else X.
    proc bitsToDigits {bits width} {
        set bits [string map {L 0 H 1 l 0 h 1} [string toupper $bits]]
        set pad [expr {(-[string length $bits]) % $width}]
        set bits [string repeat 0 $pad]$bits
        set out {}
        for {set i 0} {$i < [string length $bits]} {incr i $width} {
            set group [string range $bits $i [expr {$i + $width - 1}]]
            if {[regexp {^[01]+$} $group]} {
                append out [format %X [expr "0b$group"]]
            } elseif {[regexp {^(.)\1*$} $group -> c]} {
                append out $c
            } else {
                append out X
            }
        }
        return $out
    }

    # A bit string ("1010", without the quotes) in the given radix. Unsigned and signed need known bits;
    # with metavalues the bits are returned as they are.
    proc convertBits {bits radix} {
        if {[string match user:* $radix]} { return [radixLabel $bits [string range $radix 5 end]] }
        switch -- $radix {
            hex { return [bitsToDigits $bits 4] }
            oct { return [bitsToDigits $bits 3] }
        }
        set known [string map {L 0 H 1 l 0 h 1} $bits]
        if {![regexp {^[01]+$} $known]} { return "\"$bits\"" }
        set value [expr "0b$known"]
        if {$radix eq "signed" && [string index $known 0] eq "1"} {
            set value [expr {$value - (1 << [string length $known])}]
        }
        return $value
    }

    # Every bit string literal in a value ("1010", also inside an aggregate) converted to the radix.
    proc convertValue {value radix} {
        if {$radix eq {}} { return $value }
        set out {}
        set rest $value
        while {[regexp -indices {"([01UXZWLHuxzwlh-]+)"} $rest whole bits]} {
            append out [string range $rest 0 [expr {[lindex $whole 0] - 1}]]
            append out [convertBits [string range $rest {*}$bits] $radix]
            set rest [string range $rest [expr {[lindex $whole 1] + 1}] end]
        }
        return $out$rest
    }
}

# Radixes made with `radix define`: name -> {default {value label ...}}, a value as it was written.
namespace eval ::lvd {
    variable radixes {}

    # radix define <name> {<value> <label>[,] ... [-default <radix>]}. A value is a number in one of the forms force
    # takes, ? in it stands for any digit; colours are for windows and are skipped.
    proc defineRadix {name body} {
        variable radixes
        if {![regexp {^[A-Za-z]\w*$} $name]} { return -code error "radix define: '$name' is not a name" }
        if {![dict exists $radixes $name] && ![catch {examineRadix $name}]} {
            return -code error "radix define: $name is one of the standard radixes"
        }
        set default {}
        set pairs {}
        set words [regexp -all -inline {"[^"]*"|\{[^{}]*\}|[^\s,"]+(?:"[^"]*")?} $body]
        while {[llength $words] > 0} {
            set words [lassign $words value]
            if {[llength $words] == 0} { return -code error "radix define: '$value' has no label" }
            set words [lassign $words label]
            set label [string trim $label "\"{}"]
            switch -- $value {
                -default { set default [examineRadix $label] }
                -color - -defaultcolor {}
                default {
                    if {[string match -* $value]} { return -code error "radix define: unknown option $value" }
                    if {[catch {radixBits $value 4096} message]} { return -code error "radix define: $message" }
                    lappend pairs $value $label
                }
            }
        }
        if {$pairs eq {}} { return -code error "radix define: no values" }
        dict set radixes $name [list $default $pairs]
        return
    }

    # A value of a radix definition as a pattern for width bits; a plain number is decimal.
    proc radixBits {value width} {
        if {[regexp {^\d+$} $value]} { set value 10#$value }
        set wild [string map {? -} $value]
        # Not filled on the left with the ? it may start with.
        if {[regexp {^(\d*'[sS]?[bodhBODH]|\d+#|0[xXbBoO])(-.*)$} $wild -> base digits]} { set wild ${base}0$digits }
        set bits [vectorBits $wild $width]
        if {$bits eq {}} { return -code error "'$value' is not a number" }
        return [string map {- ?} $bits]
    }

    proc radixLabel {bits name} {
        variable radixes
        lassign [dict get $radixes $name] default pairs
        set known [string toupper $bits]
        foreach {value label} $pairs {
            if {![catch {radixBits $value [string length $bits]} pattern] && [string match $pattern $known]} {
                return $label
            }
        }
        if {$default eq {}} { return "\"$bits\"" }
        return [convertBits $bits $default]
    }

    # The label of an integer value, or the value.
    proc radixNumber {value name} {
        variable radixes
        set bits [format %064llb [expr {$value & 0xffffffffffffffff}]]
        foreach {pattern label} [lindex [dict get $radixes $name] 1] {
            if {![catch {radixBits $pattern 64} wanted] && [string match $wanted $bits]} { return $label }
        }
        return $value
    }
}

proc examine {args} {
    if {[lsearch -exact $args -json] >= 0} { return [::lvd::nativeExamine {*}$args] }
    set radix $::lvd::defaultRadix
    set names {}
    for {set i 0} {$i < [llength $args]} {incr i} {
        set a [lindex $args $i]
        if {[llength $names] == 0 && [string match -* $a]} {
            if {$a eq "-radix"} {
                incr i
                if {$i >= [llength $args]} { return -code error "examine: -radix needs a value" }
                set radix [::lvd::examineRadix [lindex $args $i]]
            } else {
                set radix [::lvd::examineRadix $a]
            }
            continue
        }
        lappend names $a
    }
    set names [::lvd::joinSlices $names]
    if {[llength $names] == 0} {
        return -code error "usage: examine \[-radix binary|octal|hexadecimal|unsigned|decimal\] <name> ..."
    }
    # Integers keep the native hexadecimal format (0x..); everything else is read in the native default.
    set opts [expr {$radix eq "hex" ? {-hex} : {}}]
    set values {}
    foreach n $names {
        set value [::lvd::joinBits [::lvd::examineName $opts $n]]
        # A Verilog value is a bit string without quotes; an integer of VHDL or a real may look the same.
        if {$radix ne {} && [regexp {^[01xz]+$} $value]
            && [::lvd::isVerilogType [set type [::lvd::signalType [::lvd::signalName $n]]]]
            && $type ni {real shortreal realtime}} {
            lappend values [::lvd::convertBits $value $radix]
        } elseif {[string match user:* $radix] && [string is entier -strict $value]} {
            lappend values [::lvd::radixNumber $value [string range $radix 5 end]]
        } else {
            lappend values [::lvd::convertValue $value $radix]
        }
    }
    if {[llength $values] == 1} { return [lindex $values 0] }
    return $values
}
interp alias {} exa {} examine

# --- leaving -----------------------------------------------------------------------------------
# quit -sim in batch mode: the process cannot give the design back, so the design counts as unloaded and the
# script goes on. Whatever needs a design is an error from then on, until vsim loads another one, so that
# nothing is skipped in silence; a script that only ends after it is a success. The waveform and coverage files
# of a design given on the command line are complete when vsim ends.
namespace eval ::lvd {
    variable unloaded 0
    variable refused {}      ;# error of a command given while the run that quit -sim ended was still stopped
    variable designCommands {
        run step restart examine exa force noforce deposit describe find breakpoint bp bd when nowhen stop stack
        locals processes readmem coverage add delete log nolog vcd
    }
    variable ownBodies {}    ;# command -> body, set at the end of this file

    proc commandBody {name} {
        if {[llength [info procs ::$name]] == 0} { return {} }
        return [info body ::$name]
    }

    # Every command that needs a design becomes `prefix <name>`. A procedure of the script with the same name
    # (log, for example) stays.
    proc bindDesignCommands {prefix} {
        variable designCommands
        variable ownBodies
        foreach name $designCommands {
            if {[commandBody $name] eq [dict get $ownBodies $name] || [interp alias {} ::$name] ne {}} {
                interp alias {} ::$name {} {*}$prefix $name
            }
        }
        foreach full [info commands ::vhpi::*] { interp alias {} $full {} {*}$prefix [string trimleft $full :] }
    }

    proc unloadDesign {} {
        variable unloaded
        variable remote
        variable refused {}
        variable resumed
        variable whenDepth
        if {$remote ne {}} {
            closeRemote
            set resumed 1   ;# a script that went on in a stopped process goes back to its run
        } elseif {!$unloaded} {
            set stopped [stoppedInProcess]
            if {!$stopped && $whenDepth > 0} { catch {nativeStop} }   ;# the run ends after these commands
            foreach full [info commands ::lvd::native*] {
                interp alias {} $full {} ::lvd::noDesign [string trimleft $full :]
            }
            set unloaded 1
            if {$stopped} { leaveStop }
        }
        bindDesignCommands ::lvd::noDesign
        return
    }

    # Ends the run of a stopped process. The kernel would read commands from standard input before it leaves
    # the process; at the end of the input it ends the run at once, and the script goes on after it.
    proc leaveStop {} {
        variable remote
        variable resumed 1
        if {$remote ne {}} {
            catch {close $remote write}
            return
        }
        catch {close stdin}
        catch {open [expr {$::tcl_platform(platform) eq "windows" ? "NUL" : "/dev/null"}] r}
    }

    proc noDesign {name args} {
        variable refused
        set refused "$name: no design is loaded; vsim <design unit> loads one"
        return -code error $refused
    }
}

proc quit {args} {
    set code 0
    set sim 0
    set codeGiven 0
    for {set i 0} {$i < [llength $args]} {incr i} {
        set a [lindex $args $i]
        if {$a eq "-code"} {
            incr i
            set code [lindex $args $i]
            set codeGiven 1
        } elseif {$a eq "-sim"} {
            set sim 1
        }
        ;# -f, -force and -noprompt are accepted and need no action
    }
    if {$sim} {
        if {$::lvd::gui} {
            # A script started in the GUI stops here and the session stays.
            return -code error "quit -sim: the design cannot be unloaded, this simulator process belongs to it.\
                Use quit to end the simulation, and a new vsim command for the next design"
        }
        if {$codeGiven} { ::lvd::warn "quit -sim: -code is ignored, give it to the quit that ends the script" }
        if {!$::lvd::unloaded || $::lvd::remote ne {}} {
            puts "** Note: (lvdsim) quit -sim: the design is not available from here on; the script goes on without it"
        }
        return [::lvd::unloadDesign]
    }
    if {$codeGiven} { exit -code $code }
    exit
}

# exit: ends the simulator of a design the script loaded first. Without a code the status tells whether a failure
# ended the simulation (the kernel knows it for its own design) or the commands of a condition failed, which ended
# only the run. In the GUI the user asked for the end, and that is never a failure.
rename exit ::lvd::leaveProcess
if {$::lvd::gui} {
    proc exit {args} {
        if {[llength $args] == 0} { set args {-code 0} }
        ::lvd::leaveProcess {*}$args
    }
} else {
    proc exit {args} {
        ::lvd::closeRemote
        if {[llength $args] == 0} {
            if {$::lvd::remoteStatus != 0} {
                set args [list -code $::lvd::remoteStatus]
            } elseif {$::lvd::whenFailed} {
                set args {-code 1}
            }
        }
        ::lvd::leaveProcess {*}$args
    }
}

# --- other tools and other designs in a script -------------------------------------------------
# vlib, vcom, vlog and the others run the program of that name (lvdsim-cli, named by the vsim that wrote the
# start script). Failure is an error, so it ends the script or goes to onerror.
#
# vsim in a batch script loads a design in a simulator process of its own, since one process belongs to one
# design. The commands that need a design are sent to it, everything else (variables, procedures, files) stays
# here. The protocol is one line per message, texts in base64, and strictly nested: a command is answered with
# a line "@@lvd<key>reply"; before that the other side may ask for a script to be run here (call, answered with RET),
# for the commands of a condition or a breakpoint, which see the variables of this process. The simulator writes
# its messages between its ordinary output, so that the order is kept. It reads commands from a local socket and
# not from standard input, because the kernel reads that itself when a process stops ($stop); Tcl and the
# kernel cannot take turns there on Windows. The key, new for each design, is what tells the messages from text the
# design prints, and the simulator from another program that connects to the socket.
namespace eval ::lvd {
    if {![info exists toolExe]} { variable toolExe {} }
    variable serving 0         ;# this process is the simulator of another one's script
    variable remoteBuffer {}   ;# text that has arrived and is not handled yet
    variable remoteReady 0     ;# written by the file event
    variable remoteSocket {}   ;# commands to the simulator
    variable remoteKey {}      ;# stands in the messages of the simulator
    variable remoteCount 0
    variable remoteKnocks {}   ;# connections that have not shown the key yet
    variable whenDepth 0       ;# commands of a condition are running
    variable whenFailed 0      ;# such commands have ended with an error
    variable remoteReported 0  ;# such a failure has been told at the end of a script
    variable remoteStatus 0    ;# exit status of a design the script loaded which a failure ended
    variable whenReported 0    ;# ... and a script has ended with it
    variable remoteStop 0      ;# the last line shown was the message of a stopped process

    proc pack {args} { binary encode base64 [encoding convertto utf-8 $args] }
    proc unpack {text} { encoding convertfrom utf-8 [binary decode base64 $text] }

    # The command line of lvdsim-cli for open. Tcl takes words such as <x or |x for a redirection or a pipe, so
    # with one of them all the words go in a coded form.
    proc toolCommand {words} {
        variable toolExe
        if {[lsearch -regexp $words {^(<|>|\||&|2>)}] < 0} { return [list $toolExe {*}$words] }
        set out [list $toolExe --hex-arguments]
        foreach w $words { lappend out x[binary encode hex [encoding convertto utf-8 $w]] }
        return $out
    }

    proc runTool {name args} {
        variable toolExe
        if {$toolExe eq {}} {
            return -code error "$name: the program lvdsim-cli was not found next to vsim; run $name before the simulation"
        }
        set null [expr {$::tcl_platform(platform) eq "windows" ? "NUL" : "/dev/null"}]
        set ch [open |[list {*}[toolCommand [list $name {*}$args]] <$null 2>@1] r]
        fconfigure $ch -translation auto
        while {[gets $ch line] >= 0} { puts $line }
        flush stdout
        if {[catch {close $ch} message options]} {
            set code [dict get $options -errorcode]
            set status [expr {[lindex $code 0] eq "CHILDSTATUS" ? "exit code [lindex $code 2]" : $message}]
            return -code error "$name failed ($status)"
        }
        return
    }
    foreach name {vlib vmap vdir vdel vcom vlog vopt} { interp alias {} ::$name {} ::lvd::runTool $name }
    unset name

    # ---- the simulator's side

    proc serve {} {
        variable link
        variable serving 1
        variable remoteKey
        lassign $link port remoteKey
        set link {}
        variable commands [socket 127.0.0.1 $port]
        fconfigure $commands -buffering line -translation lf -encoding utf-8
        puts $commands $remoteKey
        puts "@@lvd${remoteKey}ready"
        flush stdout
        serveLoop
        exit   ;# with the status of a failure, as quit without a code
    }

    # Answers commands until RET (returns its code and result) or the end of the input (returns {}).
    proc serveLoop {} {
        variable resumed
        variable broke
        variable commands
        variable remoteKey
        while {[gets $commands line] >= 0} {
            lassign [unpack $line] kind text
            if {$kind eq "RET"} { return $text }
            set resumed 0
            set broke 0
            set code [catch {uplevel #0 $text} result]
            puts "@@lvd${remoteKey}reply [pack $code $result $broke $resumed [list $::now $::deltas]]"
            flush stdout
        }
        return {}
    }

    # Runs a script on the side of the user's script.
    # When the script has let go of the design (quit, quit -sim, vsim), nothing is left to do here: the process
    # ends, and with it the run.
    proc callback {script} {
        variable remoteKey
        puts "@@lvd${remoteKey}call [pack $script [list $::now $::deltas]]"
        flush stdout
        set answer [serveLoop]
        if {$answer eq {}} { exit }
        lassign $answer code result
        if {$code == 1} { return -code error $result }
        return $result
    }

    # A script for the kernel to run at a stop or when a condition becomes true.
    proc hostScript {script} {
        variable serving
        if {$serving} { return [list ::lvd::callback $script] }
        return $script
    }

    # The commands of a condition; an error in them ends the run (the kernel prints it) and is kept for the exit
    # status.
    proc whenScript {script} {
        variable gui
        if {$gui} { return $script }
        return [hostScript [list ::lvd::inWhen $script]]
    }
    proc inWhen {script} {
        variable whenDepth
        variable whenFailed
        incr whenDepth
        set code [catch {uplevel #0 $script} result options]
        incr whenDepth -1
        if {$code != 1} { return }
        set whenFailed 1
        return -options $options $result
    }

    # ---- the script's side

    proc remoteCall {words} {
        variable remote
        variable remoteKey
        variable remoteTime
        variable resumed
        if {$remote eq {}} { return -code error "[lindex $words 0]: no design is loaded" }
        remoteSend CMD $words
        # The key is new for every design; the name of a closed channel can come back for the next one.
        set design $remoteKey
        while {1} {
            # quit -sim in a script called from here ends the wait, also when another design is loaded by now
            lassign [expr {$remote ne {} && $remoteKey eq $design ? [remoteEvent] : "closed"}] kind message
            switch -- $kind {
                call {
                    lassign $message script remoteTime
                    set code [catch {uplevel #0 $script} result]
                    if {$remote ne {} && $remoteKey eq $design} { remoteSend RET [list $code $result] }
                }
                stop { catch {puts $remote [list ::lvd::callback ::lvd::stopPrompt]} }
                reply {
                    lassign $message code result broke wentOn remoteTime
                    if {$wentOn} { set resumed 1 }
                    throwPending
                    if {$code == 1} { return -code error $result }
                    if {$broke} { atBreak }
                    return $result
                }
                closed { throwPending; return }
                end {
                    closeRemote
                    bindDesignCommands ::lvd::noDesign
                    return -code error "[lindex $words 0]: the simulator of the design ended unexpectedly"
                }
            }
        }
    }
    proc remoteCommand {name args} { remoteCall [list $name {*}$args] }

    proc remoteSend {kind text} {
        variable remoteSocket
        if {$remoteSocket ne {}} { catch {puts $remoteSocket [pack $kind $text]} }
    }
    # Somebody has connected: any program of this computer can. The simulator is the one that sends the key.
    proc remoteConnected {channel address port} {
        variable remoteKnocks
        fconfigure $channel -blocking 0 -translation binary
        lappend remoteKnocks $channel
        fileevent $channel readable [list ::lvd::remoteHello $channel]
    }
    proc remoteHello {channel} {
        variable remoteSocket
        variable remoteKnocks
        variable remoteKey
        variable remoteReady
        if {[catch {gets $channel line} length]} { set length -2 }
        if {$length < 0 && $length != -2 && ![eof $channel] && [chan pending input $channel] < 1000} { return }
        set remoteKnocks [lsearch -all -inline -not -exact $remoteKnocks $channel]
        if {$length < 0 || $line ne $remoteKey || $remoteSocket ne {}} { catch {close $channel}; return }
        fileevent $channel readable {}
        fconfigure $channel -blocking 1 -buffering line -translation lf -encoding utf-8
        set remoteSocket $channel
        set remoteReady 1
    }

    # A line without what the kernel echoes at its prompt: the line sent there, and \u00ff at the end of the input.
    proc withoutEcho {line} {
        regsub {^((% )*(\u00ff|::lvd::callback ::lvd::stopPrompt))+} $line {} line
        return $line
    }

    # The next message in the text that has arrived, {} without one; ordinary output before it is printed. A
    # message can follow text in the same line: a design may leave a line without its end.
    proc remoteMessage {} {
        variable remoteBuffer
        variable remoteStop
        variable remoteKey
        set mark "@@lvd$remoteKey"
        while {[set nl [string first "\n" $remoteBuffer]] >= 0} {
            set line [string range $remoteBuffer 0 $nl-1]
            set remoteBuffer [string range $remoteBuffer $nl+1 end]
            set message {}
            if {[set at [string first $mark $line]] >= 0} {
                set message [string range $line $at+[string length $mark] end]
                set line [string range $line 0 $at-1]
            }
            set shown [withoutEcho $line]
            if {$shown eq {} && $line ne {} && $at < 0} { continue }   ;# a line sent to the prompt
            set line $shown
            if {$remoteStop && [string match "% *" $line]} { set line [string range $line 2 end] }
            if {[regexp {^(ready|call|reply)(?: (.*))?$} $message -> kind text]} {
                # Only a prompt: the kernel has found the end of its input there.
                if {![regexp {^(% )*$} $line]} { puts -nonewline $line; flush stdout }
                set remoteStop 0
                return [list $kind [unpack $text]]
            }
            set remoteStop [regexp {\S( \d+)? in /.* at .*:\d+$|\{"v":1,.*"status":"stopped"} $line]
            puts $line
        }
        return {}
    }

    # Waits for the next message.
    proc remoteEvent {} {
        variable remote
        variable remoteBuffer
        variable remoteReady
        variable remoteStop
        while {1} {
            if {$remote eq {}} { return closed }
            if {[set message [remoteMessage]] ne {}} { return $message }
            if {$remoteStop && $remoteBuffer eq "% "} {
                set remoteBuffer {}
                return stop
            }
            if {[eof $remote]} {
                if {$remoteBuffer ne {}} { puts $remoteBuffer; set remoteBuffer {} }
                return end
            }
            vwait ::lvd::remoteReady
        }
    }
    proc remoteRead {channel} {
        variable remoteBuffer
        append remoteBuffer [read $channel]
        set remoteBuffer [string map {\1\2%\1\2\x20 "% "} $remoteBuffer]   ;# the prompt, as sent to a pipe
    }
    proc remoteArrived {channel} {
        variable remoteReady
        remoteRead $channel
        if {[eof $channel]} { fileevent $channel readable {} }
        set remoteReady 1
    }

    # Ends the simulator and waits until it has written its files. What it still prints is shown.
    proc closeRemote {} {
        variable remote
        variable remoteBuffer
        variable remoteSocket
        if {$remote eq {}} { return }
        set channel $remote
        set remote {}
        fileevent $channel readable {}
        catch {close $remoteSocket}
        set remoteSocket {}
        catch {close $channel write}
        fconfigure $channel -blocking 1
        catch {remoteRead $channel}
        while {[remoteMessage] ne {}} {}
        set rest [withoutEcho $remoteBuffer]
        if {$rest ni {{} "% "} && ![string match "@@lvd*" $rest]} { puts -nonewline $rest; flush stdout }
        set remoteBuffer {}
        # A failure that ended the simulation is the exit status of its process
        if {[catch {close $channel} message options]} {
            set code [dict get $options -errorcode]
            if {[lindex $code 0] eq "CHILDSTATUS"} {
                variable remoteStatus [lindex $code 2]
            }
        }
        return
    }

    proc loadDesign {args} {
        variable toolExe
        variable remote
        variable remoteBuffer
        variable remoteTime
        variable remoteStop
        variable remoteReady
        variable remoteSocket
        variable remoteKey
        variable remoteCount
        variable remoteKnocks
        variable linkSecret
        variable defaultRadix
        variable defaultRadixName
        variable radixes
        if {$remote ne {} ? [remoteCall ::lvd::stoppedInProcess] : [stoppedInProcess]} {
            return -code error "vsim: a process of the present design is stopped; use run or quit -sim first"
        }
        set words {}
        set script {}
        while {[llength $args] > 0} {
            set args [lassign $args a]
            switch -- $a {
                -c - -batch {}
                -gui { warn "vsim -gui in a batch script: the design is simulated without a window" }
                -do - -l {
                    if {[llength $args] == 0} { return -code error "vsim: option $a requires an argument" }
                    set args [lassign $args value]
                    if {$a eq "-do"} {
                        set script $value
                    } else {
                        warn "vsim -l in a script has no effect: give it to the vsim that runs the script"
                    }
                }
                default { lappend words $a }
            }
        }
        if {$toolExe eq {}} {
            return -code error "vsim: the program lvdsim-cli was not found next to vsim, so no other design can be loaded"
        }
        if {$linkSecret eq {}} {
            return -code error "vsim: only a script that vsim -c -do runs can load a design"
        }
        unloadDesign
        set remoteBuffer {}
        set remoteTime {0 0}
        set remoteStop 0
        set remoteKey ${linkSecret}n[incr remoteCount]
        set server [socket -server ::lvd::remoteConnected -myaddr 127.0.0.1 0]
        set port [lindex [fconfigure $server -sockname] 2]
        set ::env(LVDSIM_LINK) [list $port $remoteKey]
        try {
            set channel [open |[list {*}[toolCommand [list vsim -c {*}$words -do ::lvd::serve]] 2>@1] r+]
        } on error {message} {
            close $server
            return -code error "vsim: $message"
        } finally {
            unset ::env(LVDSIM_LINK)
        }
        fconfigure $channel -blocking 0 -buffering line -translation {auto lf} -encoding utf-8
        set remote $channel
        fileevent $channel readable [list ::lvd::remoteArrived $channel]
        set ready [expr {[lindex [remoteEvent] 0] eq "ready"}]
        # The simulator has sent the key before it said that it is ready.
        set timer [after 30000 {set ::lvd::remoteReady timeout}]
        while {$ready && $remoteSocket eq {} && $remoteReady ne "timeout"} { vwait ::lvd::remoteReady }
        after cancel $timer
        close $server
        foreach knock $remoteKnocks { catch {close $knock} }
        set remoteKnocks {}
        if {$remoteSocket eq {}} {
            closeRemote
            return -code error "vsim: the design could not be loaded"
        }
        bindDesignCommands ::lvd::remoteCommand
        remoteCall [list namespace eval ::lvd [list variable defaultRadix $defaultRadix \
            defaultRadixName $defaultRadixName radixes $radixes]]
        if {$script ne {}} {
            if {[file isfile $script]} { runScript $script } else { runScript {} $script }
        }
        return
    }
}

proc vsim {args} {
    if {$::lvd::gui} {
        return -code error "vsim: a script in the GUI cannot load another design; use Simulation > Start, or run\
            the script with vsim -c -do"
    }
    return [::lvd::loadDesign {*}$args]
}

# --- commands that need a GUI or are accepted without effect ----------------------------------
proc add {what args} {
    # In the GUI "add wave" fills the wave window, "add list" the List dock and "add mem" shows a memory in the
    # Memory dock; in batch mode waveforms come from -wlf or -lvdwave. What is shown has to be recorded, also when
    # the same script goes on with run: the simulator is told here, not when the GUI has read the command.
    if {$what eq "log"} { return [::lvd::logCommand log $args] }
    ::lvd::logShown $what $args
    ::lvd::notify add $what {*}$args
}
proc delete {what args} { ::lvd::notify delete $what {*}$args }
proc view {args} { ::lvd::notify view {*}$args }   ;# GUI: shows the named windows (view memory, view list)

# --- which signals are recorded ----------------------------------------------------------------
# The kernel has log and nolog; one without them records every signal. Its patterns begin below the top level and
# may leave out nothing else, so the name of the top level that scripts put in front is taken off here, as for the
# rows of the wave window (libwave, expandWavePattern: the same names have to be found).
#
# A waveform file or stream that starts with every signal (batch mode) holds the logged ones only as soon as a
# script uses log before the first run. add wave and the others do not make that choice: they only add to it.
namespace eval ::lvd {
    variable hasLog [expr {[llength [info commands ::log]] > 0}]
    namespace eval native {}   ;# they keep their names there: the kernel tells log and nolog apart by the name
    if {$hasLog} {
        rename ::log ::lvd::native::log
        rename ::nolog ::lvd::native::nolog
    }
    variable topName {}
    variable logChosen 0   ;# a script has used log or nolog

    proc topLevel {} {
        variable topName
        if {$topName eq {}} { catch {set topName [dict get [::describe -location /] name]} }
        return $topName
    }

    proc nativeLogging {command recursive patterns} {
        set opts [expr {$recursive ? {-r} : {}}]
        return [namespace eval native [list $command {*}$opts -- {*}$patterns]]
    }

    # The forms of a pattern that the kernel may know, as a list of alternatives. A pattern that starts with the
    # name of the top level can still mean an instance of that name: both count, as in the wave window.
    proc kernelPatterns {pattern} {
        # Without the range that the names of vectors have in waveforms (count[7:0])
        regsub {(?:\[[^\]:]*:[^\]:]*\]|\([^():]*:[^():]*\))$} $pattern {} pattern
        if {[string first "\\" $pattern] >= 0} {
            set rest [string trimleft $pattern /]
            set top "[topLevel]/"
            if {[string equal -nocase -length [string length $top] $top $rest]} {
                return [list $pattern /[string range $rest [string length $top] end]]
            }
            return [list $pattern]
        }
        set names [lsearch -all -inline -not -exact [split $pattern /] {}]
        if {[llength $names] == 0} { return [list $pattern] }
        set out [list /[join $names /]]
        set first [string map {\[ \\\[ \] \\\]} [lindex $names 0]]
        if {[string match -nocase $first [topLevel]]} {
            # /top alone is the instance: everything in it
            if {[llength $names] > 1} {
                lappend out /[join [lrange $names 1 end] /]
            } elseif {![regexp {[*?]} $first]} {
                lappend out /*
            }
        }
        return $out
    }

    # Starts (log) or stops (nolog) recording what the patterns name, and returns how many signals that are.
    proc logPatterns {command recursive patterns} {
        set count 0
        foreach pattern $patterns {
            if {[regexp {^[A-Za-z]\w*:} $pattern]} { continue }   ;# of a dataset, not of the simulation
            foreach form [kernelPatterns $pattern] { incr count [nativeLogging $command $recursive [list $form]] }
        }
        return $count
    }

    # The names of the signals with one of these modes, for the port filters.
    proc namesWithModes {filters recursive patterns} {
        set names {}
        set opts [expr {$recursive ? {-r} : {}}]
        foreach pattern $patterns {
            if {[regexp {^[A-Za-z]\w*:} $pattern]} { continue }
            foreach form [kernelPatterns $pattern] {
                foreach name [::find signals {*}$opts {*}$filters $form] { dict set names $name {} }
            }
        }
        return [dict keys $names]
    }

    # For the GUI: a log or nolog of the last session of the design, without a word about names that are gone.
    proc repeatLog {command args} {
        variable repeating 1
        try { logCommand $command $args } finally { set repeating 0 }
        return
    }
    variable repeating 0

    # log and nolog as scripts write them.
    proc logCommand {command words} {
        variable hasLog
        variable gui
        variable reached
        variable logChosen
        variable repeating
        set recursive 0
        set count 0
        set filters {}
        set patterns {}
        for {set i 0} {$i < [llength $words]} {incr i} {
            set a [lindex $words $i]
            switch -glob -- $a {
                -r - -rec - -recursive { set recursive 1 }
                -in - -out - -inout - -internal - -ports { lappend filters $a }
                -howmany { set count 1 }
                -optcells - -quiet - -nofilter {}
                -all { set recursive 1; lappend patterns /* }
                -status {
                    if {$command ne "log" || [llength $words] > 1} { return -code error "usage: log -status" }
                    return [expr {$hasLog ? [native::log -status] : "all"}]
                }
                -- {
                    lappend patterns {*}[lrange $words $i+1 end]
                    break
                }
                -* {
                    return -code error "$command: unknown option $a; usage: $command \[-r\] \[-in\] \[-out\] \[-inout\]\
                        \[-internal\] \[-ports\] \[-howmany\] <pattern>..."
                }
                default { lappend patterns $a }
            }
        }
        if {[llength $patterns] == 0} {
            if {$command eq "nolog" || [llength $words] > 0} {
                return -code error "usage: $command \[options\] <pattern>..."
            }
            return [expr {$hasLog ? [native::log] : [::find signals -r /*]}]
        }
        if {!$hasLog} {
            note $command "this nvc has no log command and records every signal"
            return
        }
        if {!$logChosen} {
            set logChosen 1
            if {$command eq "log" && !$gui && $reached == 0 && $::now == 0 && $::deltas == 0 && [native::log -status] eq "all"} {
                nativeLogging nolog 1 /*
            }
        }
        if {$filters ne {}} {
            set names [namesWithModes $filters $recursive $patterns]
            set found [expr {[llength $names] == 0 ? 0 : [nativeLogging $command 0 $names]}]
        } else {
            set found [logPatterns $command $recursive $patterns]
        }
        if {$repeating} { return }
        if {$found == 0 && !$count} {
            if {!$gui && [native::log -status] eq "none" && [nativeLogging nolog 1 /*] == 0} {
                note $command "no waveform is written; vsim -wlf or -lvdwave records one"
            } else {
                warn "$command: no signal in the waveform matches [join $patterns {, }]"
            }
        }
        notify $command {*}$words
        if {$count} { return $found }
        return
    }

    # The names in an expression (add wave -expr), as libwave reads them; a word too many does no harm.
    proc expressionNames {text} {
        foreach literal {
            {[bBoOxX]?"[^"]*"} {'[^']'} {\y[0-9]+#[0-9A-Fa-f_]+#?} {\y[0-9]*'[sS]?[bBoOdDhH][0-9A-Fa-f_xXzZ?]+}
            {\y0[xXbBoO][0-9A-Fa-f_]+} {/=}
        } {
            regsub -all $literal $text { } text
        }
        set names {}
        foreach name [regexp -all -inline {(?:[A-Za-z]\w*:)?[A-Za-z_/][\w/.]*} $text] {
            if {[string tolower $name] in {and or xor nand nor xnor not downto to signed unsigned true false}} { continue }
            set name [string trimright [string map {. /} $name] /]
            if {[regexp {\w} $name]} { dict set names $name {} }
        }
        return [dict keys $names]
    }

    # What add wave, add list and add mem show is recorded from here on. The options are those of the windows
    # (libwave, parseAddWave and parseAddMem). Mistakes are the business of the window that shows it.
    proc logShown {what words} {
        variable hasLog
        if {!$hasLog || $what ni {wave list mem memory} || [catch {native::log -status} status] || $status eq "all"} { return }
        set recursive 0
        set filters {}
        set patterns {}
        set names {}
        set bus 0
        for {set i 0} {$i < [llength $words]} {incr i} {
            set a [lindex $words $i]
            switch -regexp -- $a {
                {^-(r|recursive)$} { set recursive 1 }
                {^-(in|out|inout|internal|ports)$} { lappend filters $a }
                {^-(expr|expression)$} {
                    set names [expressionNames [lindex $words [incr i]]]
                    set patterns {}
                    break
                }
                {^-divider$} { return }
                {^-vbus$} { set bus 1; incr i }
                {^-(radix|color|label|name|group|format|min|max|height|tolerance|position|offset|scale|time)$} { incr i }
                {(?i)^-(addressradix|dataradix|wordsperline)$} { incr i }
                {^-[^0-9]} {}
                default { lappend patterns $a }
            }
        }
        if {$bus} { set patterns [lmap p $patterns {regsub {@[0-9]+$} $p {}}] }
        set failed [catch {
            if {$names ne {}} {
                logPatterns log 0 $names
            } elseif {$filters ne {}} {
                set signals [namesWithModes $filters $recursive $patterns]
                if {$signals ne {}} { nativeLogging log 0 $signals }
            } elseif {$patterns ne {}} {
                logPatterns log $recursive $patterns
                # A plain name is searched for below, too; the kernel does that for a pattern only. One of these
                # takes a name too many at worst.
                if {$recursive} {
                    foreach p $patterns {
                        if {![regexp {[*?\\]} $p] && [regsub {[^/]([^/]*)$} $p {?\1} p]} { logPatterns log 1 [list $p] }
                    }
                }
            }
        } message]
        if {$failed} { warn "add $what: not recorded: $message" }
        return
    }

    # For the GUI: exact names, as the kernel has them.
    proc logNames {command names {recursive 0}} {
        variable hasLog
        if {!$hasLog} { return -code error "this nvc has no log command and records every signal" }
        return [nativeLogging $command $recursive $names]
    }
}
proc log {args} { return [::lvd::logCommand log $args] }
proc nolog {args} { return [::lvd::logCommand nolog $args] }
# Zoom, cursors and columns of the wave window: the GUI reads them (libwave, view_commands.hpp). The last two are
# in wave formats that were saved by other tools.
foreach ::lvd::command {wave WaveRestoreZoom WaveRestoreCursors} {
    proc $::lvd::command {args} [string map [list %c $::lvd::command] {
        if {$::lvd::gui} { ::lvd::notify %c {*}$args; return }
        ::lvd::note %c "there is no wave window without the GUI"
    }]
}
proc configure {args} {
    if {$::lvd::gui && [lindex $args 0] eq "wave"} { ::lvd::notify configure {*}$args; return }
    ::lvd::note configure "configure wave sets the columns of the wave window in the GUI, there is nothing else to set"
}
proc onfinish {{mode {}}} {
    if {$mode ni {{} ask stop exit final}} { return -code error "usage: onfinish ?ask|stop|exit|final?" }
    if {$mode eq {}} { return stop }
    if {$mode ne "stop"} { ::lvd::note onfinish "when the design finishes the run ends and the script goes on" }
    return
}
proc onElabError {args} { ::lvd::note onElabError "vsim ends with an error status when the elaboration fails" }

# radix <name> sets the radix of examine without -radix; radix alone tells it.
# radix define makes one with labels for values, radix names lists those, radix list shows and radix delete
# removes one.
proc radix {args} {
    if {$::lvd::remote ne {}} { ::lvd::remoteCall [list radix {*}$args] }   ;# examine runs there
    if {[llength $args] == 0} { return $::lvd::defaultRadixName }
    set rest [lassign $args sub]
    switch -- $sub {
        define {
            if {[llength $rest] != 2} { return -code error "usage: radix define <name> {<value> <label>, ...}" }
            return [::lvd::defineRadix {*}$rest]
        }
        names { return [dict keys $::lvd::radixes] }
        list - delete {
            set name [lindex $rest 0]
            if {[llength $rest] != 1 || ![dict exists $::lvd::radixes $name]} {
                return -code error "radix $sub: needs the name of a radix made with radix define"
            }
            if {$sub eq "list"} { return [lindex [dict get $::lvd::radixes $name] 1] }
            dict unset ::lvd::radixes $name
            if {$::lvd::defaultRadix eq "user:$name"} {
                set ::lvd::defaultRadix {}
                set ::lvd::defaultRadixName symbolic
            }
            return
        }
    }
    set name [string trimleft [lindex $args 0] -]
    if {[llength $args] > 1 || [catch {::lvd::examineRadix $name} radix]} {
        ::lvd::note "this form of radix" "radix binary, octal, hexadecimal, unsigned, decimal or a name made with radix define sets the radix of examine"
        return
    }
    set ::lvd::defaultRadix $radix
    set ::lvd::defaultRadixName $name
    return
}
proc quietly {args} { uplevel 1 $args; return }   ;# runs the command without printing its result

# --- do ----------------------------------------------------------------------------------------
# A do script runs one command at a time, and a command's result is printed like a result typed at the
# prompt (`examine /tb/x` in a script shows the value, as in the familiar flow; `source` prints nothing).
# vsim -do and the GUI's -do run the user's script through `do` as well.
#
# The commands of the running scripts that are still to come are kept in variables, not on the Tcl stack. When
# a process stops at a source line, the kernel is inside a `run` of the script: the script goes on from there
# (after resume, or a step) by running the commands that follow, until one of them lets the process go on.
namespace eval ::lvd {
    variable frames {}      ;# ids of the running scripts, the innermost last
    variable frame          ;# (id,todo) commands {line text} to come, (id,file), (id,command) the running one,
    array set frame {}      ;# (id,onbreak) (id,onerror) commands
    variable current {}     ;# id of the script the running command belongs to
    variable lastFrame 0
    variable reaction       ;# onbreak and onerror given outside a script: for the scripts started later
    array set reaction {onbreak {} onerror {}}
    variable goOn 0         ;# set by resume
    variable broke 0        ;# a run ended early (for the simulator's side of a remote design)
    variable pendingError {} ;# error of a command run while a process was stopped: {message options}
    variable lostError {}    ;# the same, for a script that catches the error of its run
    variable reacted {}      ;# onerror commands that have run for the error on its way out
    variable echoCommands 0 ;# transcript on
    variable transcriptName {}
    if {![info exists hostWritesTranscript]} { variable hostWritesTranscript 0 }

    proc inScript {} { variable frames; expr {[llength $frames] > 0} }

    # The text of a script: UTF-8 when it is valid UTF-8, otherwise the encoding of the system.
    proc readScript {file} {
        set f [open $file rb]
        try { set bytes [read $f] } finally { close $f }
        if {[catch {encoding convertfrom utf-8 $bytes} text] || [encoding convertto utf-8 $text] ne $bytes} {
            set text [encoding convertfrom [encoding system] $bytes]
        }
        return [string map {\r\n \n \r \n} [string trimleft $text \ufeff]]
    }

    # The commands of a script as a list of {line text}. An incomplete command at the end has the line 0.
    proc splitScript {text} {
        set commands {}
        set cmd {}
        set line 0
        set first 1
        foreach l [split $text "\n"] {
            incr line
            set parts [split $l ";"]
            set last [expr {[llength $parts] - 1}]
            for {set i 0} {$i <= $last || $i == 0} {incr i} {
                if {[string trim $cmd] eq {}} { set first $line }
                append cmd [lindex $parts $i]
                # A semicolon ends a command only where the command is complete: not inside braces, quotes or
                # brackets, not escaped, and not in a comment (which runs to the end of the line).
                if {$i < $last && [string index [string trimleft $cmd] 0] eq "#"} { append cmd ";"; continue }
                if {$i >= $last} { append cmd "\n" }
                if {[scriptCommandEnds $cmd]} {
                    if {[string trim $cmd] ne {}} { lappend commands [list $first $cmd] }
                    set cmd {}
                } elseif {$i < $last} {
                    append cmd ";"
                }
            }
        }
        if {[string trim $cmd] ne {}} { lappend commands [list 0 $first] }
        return $commands
    }

    # True when text is one or more complete commands; info complete also takes a trailing backslash (an
    # escaped semicolon or newline) for the end, which continues the command instead.
    proc scriptCommandEnds {text} {
        set body [string trimright $text "\n"]
        if {[regexp {(\\+)$} $body -> bs] && [string length $bs] % 2} { return 0 }
        return [info complete $text]
    }

    # Runs a script: a file, or the text when no file is given.
    proc runScript {file {text {}}} {
        variable frames
        variable frame
        variable current
        variable lastFrame
        variable reaction
        variable gui
        variable whenFailed
        variable whenReported
        variable remoteStatus
        variable remoteReported
        if {$file ne {}} { set text [readScript $file] }
        set id [incr lastFrame]
        set outer $current
        set frame($id,file) $file
        set frame($id,command) {}
        set frame($id,todo) [splitScript $text]
        foreach what {onbreak onerror} {
            set frame($id,$what) [expr {$outer ne {} ? $frame($outer,$what) : $reaction($what)}]
        }
        lappend frames $id
        try {
            while {[llength $frame($id,todo)] > 0} { runNext $id }
        } trap {LVDSIM END} {} {
            # after a break, or abort: all scripts end
            if {$outer ne {}} { return -code error -errorcode {LVDSIM END} "the script ended" }
        } finally {
            set frames [lrange $frames 0 end-1]
            array unset frame $id,*
            set current $outer
            if {[llength $frames] == 0 && !$gui} { closeRemote }
        }
        if {[llength $frames] == 0 && $whenFailed && !$whenReported} {
            set whenReported 1
            return -code error "the commands of a condition ended with an error (see above)"
        }
        if {[llength $frames] == 0 && $remoteStatus != 0 && !$remoteReported} {
            set remoteReported 1
            return -code error "a failure ended the simulation of a design of the script (see above)"
        }
        return
    }

    # Runs the next command of a script at the global level and prints a non-empty result. An error names the
    # script and the line; return ends the script, break and continue outside a loop are errors (as with source).
    proc runNext {id} {
        variable frame
        variable current
        variable echoCommands
        variable goOn
        variable lostError
        variable reacted
        set frame($id,todo) [lassign $frame($id,todo) item]
        lassign $item line cmd
        set file $frame($id,file)
        if {$line == 0} {
            return -code error "missing close-brace or quote in the command at line $cmd of $file"
        }
        set where [expr {$file eq {} ? "(line $line)" : "(file \"$file\" line $line)"}]
        set frame($id,command) $cmd
        if {$echoCommands && [string index [string trim $cmd] 0] ne "#"} { puts "# [string trim $cmd]" }

        set outerCurrent $current
        set current $id
        set outerScript [info script]
        if {$file ne {}} { info script $file }
        set code [catch {uplevel #0 $cmd} result options]
        info script $outerScript
        set current $outerCurrent
        if {$lostError ne {}} {
            # The command has let a process stop, the script went on from there and failed: that counts, also
            # when the command was a catch around the run.
            lassign $lostError result options
            set lostError {}
            set code 1
        }
        if {$code != 1} { set reacted {} }
        switch -- $code {
            0 { if {$result ne {}} { puts $result } }
            1 {
                if {[dict get $options -errorcode] in {{LVDSIM END} {LVDSIM ABORT}}} {
                    return -options $options $result
                }
                # Once for each error, also when it passes through the scripts that took over the commands.
                set reaction [string trim $frame($id,onerror)]
                if {$reaction ne {} && $reaction ni $reacted} {
                    lappend reacted $reaction
                    puts "** Error: $result $where"
                    set current $id
                    set goOn 0
                    try {
                        uplevel #0 $reaction
                    } trap {LVDSIM END} {} {
                        return -code error -errorcode {LVDSIM ABORT} \
                            -errorinfo "[dict get $options -errorinfo]\n    $where" $result
                    } finally {
                        set current $outerCurrent
                    }
                    if {$goOn} { set reacted {}; return }
                }
                return -code error -errorcode [dict get $options -errorcode] \
                    -errorinfo "[dict get $options -errorinfo]\n    $where" $result
            }
            2 { set frame($id,todo) {} }
            3 { return -code error "invoked \"break\" outside of a loop $where" }
            4 { return -code error "invoked \"continue\" outside of a loop $where" }
            default { return -code $code $result }
        }
        return
    }

    # The onbreak commands of the running script, {} without.
    proc breakCommands {} {
        variable current
        variable frame
        if {$current eq {}} { return {} }
        return [string trim $frame($current,onbreak)]
    }

    # A run ended before its time: at a condition, a time breakpoint or by Ctrl-C. The onbreak commands decide
    # whether the script goes on; without any it does. Ends the calling procedure when it does not.
    proc atBreak {} {
        variable broke 1
        variable goOn 0
        set commands [breakCommands]
        if {$commands eq {}} { return }
        uplevel #0 $commands
        if {!$goOn} { return -level 2 -code error -errorcode {LVDSIM END} "the script ended" }
        return
    }

    # A process has stopped at a breakpoint of bp: its commands, then the onbreak commands of the script.
    proc atLine {commands} {
        variable resumed 0
        variable goOn 0
        if {[string trim $commands] ne {}} { uplevel #0 $commands }
        set commands [breakCommands]
        if {$resumed || $commands eq {}} { return }
        whereStopped
        if {[catch {uplevel #0 $commands} result options]} {
            leaveWithError $result $options
        } elseif {!$resumed} {
            if {$goOn} { continueScripts } else { leaveWithError "the script ended" {-errorcode {LVDSIM END}} }
        }
        return
    }

    # A step of a script has stopped: the script goes on.
    proc atStep {} {
        variable resumed 0
        continueScripts
    }

    proc whereStopped {} {
        if {![catch {uplevel #0 stack} levels]} {
            set f [lindex $levels 0]
            puts "stopped in [dict get [lindex $levels end] name] at [dict get $f file]:[dict get $f line]"
        }
    }

    # Runs the commands that follow in the running scripts until one lets the stopped process go on.
    proc continueScripts {} {
        variable frames
        variable frame
        variable resumed
        set id [lindex $frames end]
        if {$id ne {} && ![regexp {^\s*(run|step)\M} $frame($id,command)]} {
            warn "the process stopped inside another command than run or step; the script goes on with the next\
                command, and the rest of that one runs when the run has ended"
        }
        while {!$resumed} {
            set id {}
            foreach f $frames { if {[llength $frame($f,todo)] > 0} { set id $f } }
            if {$id eq {}} { leaveStop; return }   ;# the scripts are at their end
            if {[catch {runNext $id} result options]} { leaveWithError $result $options }
        }
        return
    }

    # Ends the stopped run; the error is raised by the command that started it.
    proc leaveWithError {result options} {
        if {![dict exists $options -errorinfo]} { dict set options -errorinfo $result }
        variable pendingError [list $result $options]
        variable lostError
        variable frames
        variable frame
        foreach f $frames { set frame($f,todo) {} }
        if {[llength $frames] > 0} { set lostError $pendingError }
        leaveStop
    }
    # Raises such an error in the calling procedure.
    proc throwPending {} {
        variable pendingError
        if {$pendingError eq {}} { return }
        lassign $pendingError result options
        set pendingError {}
        return -level 2 -code error -errorcode [dict get $options -errorcode] \
            -errorinfo [dict get $options -errorinfo] $result
    }

    # A process of a remote design has stopped where nobody gave commands: a breakpoint of the native command,
    # $stop, or a bp without onbreak. Commands come from standard input then, as they do for a local design.
    proc stopPrompt {} {
        variable resumed
        atLine {}
        while {!$resumed} {
            puts -nonewline "% "
            flush stdout
            if {[gets stdin line] < 0} { puts {}; leaveStop; return }
            if {[catch {uplevel #0 $line} result]} { puts "** Error: $result" } elseif {$result ne {}} { puts $result }
        }
        return
    }

    proc setReaction {what arguments} {
        variable current
        variable frame
        variable reaction
        if {[llength $arguments] > 1} { return -code error "usage: $what \[{<commands>}\]" }
        upvar 0 [expr {$current ne {} ? "::lvd::frame($current,$what)" : "::lvd::reaction($what)"}] commands
        if {[llength $arguments] == 1} { set commands [lindex $arguments 0]; return }
        return $commands
    }
}

# onbreak {<commands>}: when a run of this script ends early or a process stops at a bp. onerror {<commands>}: when
# a command of this script fails. The script goes on only when they call resume. Without an argument they tell the
# present commands, {} removes them. A script started with do takes over those of the script that starts it.
proc onbreak {args} { ::lvd::setReaction onbreak $args }
proc onerror {args} { ::lvd::setReaction onerror $args }
proc resume {} {
    if {![::lvd::inScript]} { return -code error "resume: belongs into the commands of onbreak or onerror" }
    set ::lvd::goOn 1
    return
}
# Ends the running scripts.
proc abort {args} { return -code error -errorcode {LVDSIM END} "abort: the script ended" }

# transcript on|off: scripts show their commands. transcript file [<name>]: what is printed from here on also goes
# to that file, {} ends it; the program that started the simulator writes it.
proc transcript {args} {
    set rest [lassign $args sub]
    switch -- $sub {
        {} { return [expr {$::lvd::echoCommands ? "on" : "off"}] }
        on { set ::lvd::echoCommands 1; return }
        off { set ::lvd::echoCommands 0; return }
        file {
            if {[llength $rest] == 0} { return $::lvd::transcriptName }
            if {$::lvd::gui} {
                ::lvd::note "transcript file" "the transcript of the GUI is saved from its window"
                return
            }
            if {!$::lvd::hostWritesTranscript} {
                return -code error "transcript file: vsim must know of it before it starts, from the script given to\
                    -do or one that it runs with do <file>; vsim -l <file> always works"
            }
            set name [lindex $rest 0]
            if {[string first "\n" $name] >= 0} { return -code error "transcript file: not a file name" }
            if {$name ne {}} { set name [file normalize $name] }
            set ::lvd::transcriptName $name
            puts "@@lvd$::lvd::hostKey transcript file $name"
            flush stdout
            return
        }
    }
    ::lvd::note "transcript $sub" "transcript on, off and file are available"
}

proc do {file args} {
    set ::argv $args
    ::lvd::runScript $file
}

# --- finding objects ---------------------------------------------------------------------------
# find signals|nets [-r] [-in] [-out] [-inout] [-internal] [-ports] <pattern>...: the native command looks in the
# whole design below the pattern; here that takes -r (-recursive), as in the familiar flow. find instances and
# find blocks are the native find regions without the record signals and without the / at the end of a name, so
# that a script can write $instance/*. find objects and -json replies are native.
rename find ::lvd::nativeFind

namespace eval ::lvd {
    variable instanceList {}

    # The regions of the design that are instances, blocks or generate iterations. For the kernel a record signal
    # is a region, too; it has no design unit. As a dictionary, which finds one of many at once.
    proc instances {} {
        variable instanceList
        if {$instanceList eq {}} {
            foreach region [nativeFind regions /*] {
                if {[catch {::describe -location $region} about] || [dict exists $about unit]} {
                    dict set instanceList $region {}
                }
            }
        }
        return $instanceList
    }

    # The pattern as native find wants it: it may come without the first slash or with the name of the top level
    # in front, as for log and add wave. What finds something as it is written stays.
    proc findPattern {what pattern} {
        if {[string trim $pattern /] in [list {} [topLevel]]} { return $pattern }
        set forms [list $pattern {*}[kernelPatterns $pattern]]
        # The kernel may find names for a pattern with the top level in front, but gives them without it: the
        # depth of the pattern counts, so the form without comes first unless an instance has the same name.
        set first [lindex [split [string trimleft $pattern /] /] 0]
        if {[string equal -nocase $first [topLevel]] && ![dict exists [instances] "/[string tolower $first]/"]} {
            set forms [lreverse $forms]
        }
        foreach form $forms {
            if {[llength [findNames $what $form]] > 0} { return $form }
        }
        return $pattern
    }

    # The names a native find gives for the pattern, in lower case when there are none as written (VHDL).
    proc findNames {what pattern} {
        set names [nativeFind $what $pattern]
        if {[llength $names] == 0 && [string first "\\" $pattern] < 0 && $pattern ne [string tolower $pattern]} {
            set names [nativeFind $what [string tolower $pattern]]
        }
        return $names
    }

    # Paths -> modes of the signals for the pattern, from the JSON form, which is the one that has them.
    proc signalModes {pattern} {
        if {[catch {nativeFind objects -json -kind signal $pattern} json]} {
            return -code error "find: this nvc cannot select signals by their mode"
        }
        set modes {}
        set entry {"path":"((?:[^"\\]|\\.)*)","kind":"signal"(?:,"mode":"(\w+)")?}
        foreach {- path mode} [regexp -all -inline $entry $json] {
            dict set modes [subst -nocommands -novariables $path] $mode
        }
        return $modes
    }
}

proc find {args} {
    set what [lindex $args 0]
    if {$what ni {signals nets instances blocks regions objects}} {
        return -code error "usage: find signals|nets|instances|blocks|regions|objects \[options\] <pattern>..."
    }
    set trim [expr {$what in {instances blocks}}]
    if {$trim} { set what regions }
    if {$what eq "nets"} { set what signals }
    if {$what ni {signals regions} || "-json" in $args} { return [::lvd::nativeFind {*}$args] }
    set recursive 0
    set modes {}
    set patterns {}
    foreach a [lrange $args 1 end] {
        switch -- $a {
            -r - -recursive { set recursive 1 }
            -nofilter {}
            -in - -inout - -internal { lappend modes [string range $a 1 end] }
            -out { lappend modes out buffer }
            -ports { lappend modes in out inout buffer linkage }
            default {
                if {[string match -* $a]} {
                    return -code error "find: unknown option $a; usage: find signals|instances \[-r\] \[-in\] \[-out\]\
                        \[-inout\] \[-internal\] \[-ports\] <pattern>..."
                }
                lappend patterns $a
            }
        }
    }
    if {$modes ne {} && $what eq "regions"} { return -code error "find: only signals have a mode" }
    if {[llength $patterns] == 0} { return -code error "usage: find signals|instances \[options\] <pattern>..." }
    set instances [::lvd::instances]
    set found {}
    foreach pattern $patterns {
        set pattern [::lvd::findPattern $what $pattern]
        if {$modes ne {}} {
            set modeOf [::lvd::signalModes $pattern]
            if {$modeOf eq {}} { set modeOf [::lvd::signalModes [string tolower $pattern]] }
        }
        set depth [regexp -all / [string trimright $pattern /]]
        foreach name [::lvd::findNames $what $pattern] {
            if {!$recursive} {
                # Below an instance that the last part of the pattern matched. An element of a record is not.
                set parts [split [string trimright $name /] /]
                if {[llength $parts] > $depth + 1 && [dict exists $instances "[join [lrange $parts 0 $depth] /]/"]} { continue }
            }
            if {$modes ne {} && (![dict exists $modeOf $name] || [dict get $modeOf $name] ni $modes)} { continue }
            if {$what eq "regions" && $name ne "/" && ![dict exists $instances $name]} { continue }
            if {$trim && $name ne "/"} { set name [string trimright $name /] }
            dict set found $name {}
        }
    }
    return [dict keys $found]
}

# --- conditions --------------------------------------------------------------------------------
# The kernel evaluates the conditions of `when` and of breakpoints. It finds names in any case, but wants values
# as examine prints them; `condition` writes the ones that force takes in that form.
namespace eval ::lvd {
    variable hasWhen [expr {[llength [info commands ::when]] > 0}]

    proc needWhen {what} {
        variable hasWhen
        if {!$hasWhen} { return -code error "$what: this nvc has no conditions; the nvc that comes with lvdsim does" }
    }

    # The text with the value after every comparison written as the kernel wants it for the object before it. A name
    # after a backslash ends at the next backslash (VHDL) or at a blank (Verilog, no backslash before the operator).
    proc condition {text} {
        set tokens {
            space {\A\s+}
            operator {\A(?:==|/=|!=|<=|>=|=|<|>)}
            value {\A(?:[A-Za-z]?"[^"]*"|\d*'[sS]?[bodhBODH][\w?]+|'[^']'|\d+#-?[^#\s()]+#?|0[xXbBoO]\w+|-?\d+\.\d+|-\d+)}
            name {\A(?:\\(?:(?!\s(?:==?|/=|!=|[<>]))[^\\])+\\|\\[^\\\s]+(?:\s|\Z)|[\w.$:#]|/(?!=))+}
            other {\A.}
        }
        set out {}
        set object {}     ;# the name in front of the operator
        set compared 0    ;# an operator came last
        while {$text ne {}} {
            foreach {kind pattern} $tokens { if {[regexp $pattern $text token]} { break } }
            set text [string range $text [string length $token] end]
            if {$kind eq "name" && [string tolower $token] ni {and or not}} {
                # (3), [3], .field, and what follows the index of a generate or of an array of instances
                while {[regexp {\A(?:\([^()]*\)|\[[^\[\]]*\])(?:\\[^\\]+\\|[\w.$:#]|/(?!=))*} $text index]} {
                    append token $index
                    set text [string range $text [string length $index] end]
                }
            }
            switch -- $kind {
                space { append out $token; continue }
                operator { set compared [expr {$object ne {}}] }
                name - value {
                    if {$compared} {
                        append out [conditionValue $object $token]
                        set object {}
                        set compared 0
                        continue
                    }
                    set object [expr {$kind eq "name" ? $token : {}}]
                }
                default { set object {}; set compared 0 }
            }
            append out $token
        }
        return $out
    }

    proc conditionValue {object value} {
        if {[string index $value 0] in {/ \\}} { return $value }   ;# another object
        set path [expr {[string index $object 0] in {/ \\} ? $object : "/$object"}]
        set path [signalName $path]
        if {[catch {nativeExamine $path} current]} {
            # Unknown here (a name in the process of a breakpoint): a based number as a decimal one is right for
            # integers and for vectors.
            if {[catch {plainNumber $value} number]} { return $value }
            return $number
        }
        set type [signalType $path]
        set verilog [isVerilogType $type]
        set never "'$value' can never be a value of $object"
        if {$current in {TRUE FALSE}} {
            if {$value in {0 1}} { return [lindex {false true} $value] }
            if {[string is double -strict $value]} { return -code error "$never, which is true or false" }
            return $value
        }
        if {[regexp {^'.'$} $current]} {
            if {[regexp {^"(.)"$} $value -> c]} { return '$c' }
            if {$type eq "CHARACTER" || ![regexp {^'[01UXZWLH-]'$} $current]} {
                if {[regexp {^\w$} $value] && ![isObject $value]} { return '$value' }
                return $value
            }
            # A letter of std_logic is that value, also when there is an object of the same name (/z is the object).
            if {[regexp {^[01uxzwlhUXZWLH]$} $value]} {
                if {$type eq "BIT" && $value ni {0 1}} { return -code error "$never, which is 0 or 1" }
                return '[string toupper $value]'
            }
            if {[string is double -strict $value]} { return -code error "$never, a single bit" }
            if {[regexp {^(\d+#|0[xXbBoO]|\d*'[sS]?[bodhBODH])} $value]} { return '[vectorBits $value 1]' }
            return $value
        }
        set bits [bitString $current]
        if {$bits eq {} && $verilog && [regexp {^[01xzXZ]+$} $current]} { set bits $current }
        if {$type in {STRING real shortreal realtime}} { set bits {} }
        set width [string length $bits]
        set metavalue [regexp {^[uxzwlhUXZWLH]+$} $value]
        if {!($metavalue && $width > 0 && [string length $value] in [list 1 $width]) && [isObject $value]} {
            return $value
        }
        if {$bits eq {}} {
            set number [plainNumber $value]
            if {$type in {INTEGER NATURAL POSITIVE}
                && ([string is double -strict $number] && ![string is entier -strict $number]
                    || $type ne "INTEGER" && [string is entier -strict $number] && $number < ($type eq "POSITIVE"))} {
                return -code error "$never, which is of type [string tolower $type]"
            }
            return $number
        }

        if {[string is double -strict $value] && ![string is entier -strict $value]} {
            return -code error "$never, a vector of $width bits"
        }
        if {[regexp {^-?\d+$} $value]} {
            # A plain number is decimal, or the bits when it has as many digits. 0010 could be meant either way.
            if {[string length $value] == $width && [regexp {^[01]+$} $value]} { return $value }
            if {[regexp {^0[01]+$} $value]} {
                return -code error "'$value' for $object has not $width digits; write 2#$value for bits or\
                    10#$value for a decimal number"
            }
            # Whether a type of the design has a sign is not known here.
            set least [expr {$type in {STD_LOGIC_VECTOR STD_ULOGIC_VECTOR BIT_VECTOR UNSIGNED U_UNSIGNED UNRESOLVED_UNSIGNED}
                ? 0 : -(1 << ($width - 1))}]
            set most [expr {(1 << ($type in {SIGNED U_SIGNED UNRESOLVED_SIGNED} ? $width - 1 : $width)) - 1}]
            scan $value %lld number
            if {$width == 1} { set least 0 }
            if {$number < $least || $number > $most} {
                return -code error "$never: it can hold $least to $most"
            }
            return $value
        }
        set new [vectorBits $value $width]
        if {$new eq {}} { return $value }
        if {$verilog} { return [string tolower [string map {U X W X - X} $new]] }
        return "\"$new\""
    }

    # True when the word in a condition is the name of a signal at the top.
    proc isObject {word} {
        expr {[regexp {^[A-Za-z_]\w*$} $word] && ![catch {nativeExamine [signalName /$word]}]}
    }
}

if {$::lvd::hasWhen} {
    rename when ::lvd::nativeWhen
    rename nowhen ::lvd::nativeNowhen
    rename stop ::lvd::nativeStop
}

# when [-label <name>] {<condition>} [{<commands>}]: the commands run when the condition becomes true; without
# commands the run ends there. when alone lists the conditions.
proc when {args} {
    ::lvd::needWhen when
    set usage "usage: when \[-label <name>\] {<condition>} \[{<commands>}\]"
    set opts {}
    while {[string match -* [lindex $args 0]]} {
        switch -- [lindex $args 0] {
            -json { lappend opts -json; set args [lrange $args 1 end] }
            -label {
                if {[llength $args] < 2} { return -code error "when: -label needs a name" }
                lappend opts {*}[lrange $args 0 1]
                set args [lrange $args 2 end]
            }
            default { return -code error "when: unknown option [lindex $args 0]; $usage" }
        }
    }
    if {[llength $args] == 0} { return [::lvd::nativeWhen {*}$opts] }
    if {[llength $args] > 2} { return -code error $usage }
    lassign $args condition commands
    if {[catch {::lvd::condition $condition} translated]} { return -code error "when: $translated" }
    if {[string trim $commands] eq {}} { return [::lvd::nativeWhen {*}$opts $translated] }
    return [::lvd::nativeWhen {*}$opts $translated [::lvd::whenScript $commands]]
}

proc nowhen {args} {
    ::lvd::needWhen nowhen
    return [::lvd::nativeNowhen {*}[expr {$args eq "*" ? "all" : $args}]]
}
proc stop {args} {
    ::lvd::needWhen stop
    return [::lvd::nativeStop {*}$args]
}

# --- breakpoints -------------------------------------------------------------------------------
# step and breakpoint are native commands of the fork (patch 0005); bp and bd are the familiar names.

namespace eval ::lvd { variable breakLines {} }   ;# breakpoint id -> line given to bp

# bp: the list. bp <file> <line> [{<commands>}] [-cond {<condition>}] [-hits <n>]: stop at a source line, if the
# condition is true there, from the n-th time on, and run the commands, if given.
proc bp {args} {
    set usage "usage: bp <file> <line> \[{<commands>}\] \[-cond {<condition>}\] \[-hits <n>\]"
    if {[llength $args] == 0} { return [::breakpoint list] }
    set opts {}
    set words {}
    while {[llength $args] > 0} {
        set args [lassign $args a]
        if {$a in {-cond -condition -hits}} {
            if {[llength $args] == 0} { return -code error "bp: $a needs a value; $usage" }
            ::lvd::needWhen "bp $a"
            set args [lassign $args value]
            if {$a ne "-hits"} {
                set a -condition
                if {[catch {::lvd::condition $value} value]} { return -code error "bp: $value" }
            }
            lappend opts $a $value
        } elseif {[regexp {^-[a-z]+$} $a]} {
            return -code error "bp: option $a is not supported; $usage"
        } else {
            lappend words $a
        }
    }
    if {[llength $words] ni {2 3} || ![string is digit -strict [lindex $words 1]]} { return -code error $usage }
    lassign $words file line commands
    if {!$::lvd::gui} {
        lappend opts -command [::lvd::hostScript [list ::lvd::atLine $commands]]
    } elseif {[string trim $commands] ne {}} {
        lappend opts -command $commands
    }
    set id [::breakpoint add {*}$opts ${file}:$line]
    dict set ::lvd::breakLines $id $line   ;# the kernel moves it to the next line with a statement
    return $id
}

# bd <id>, bd all, bd <file> <line>
proc bd {args} {
    if {[llength $args] == 1} {
        return [::breakpoint delete [string trimleft [lindex $args 0] -]]
    }
    if {[llength $args] != 2 || ![string is digit -strict [lindex $args 1]]} {
        return -code error "usage: bd <id>|all or bd <file> <line>"
    }
    lassign $args file line
    set found 0
    foreach b [::breakpoint list] {
        if {![dict exists $b file]} { continue }   ;# a time breakpoint or a condition
        set id [dict get $b id]
        if {($line == [dict get $b line]
             || ([dict exists $::lvd::breakLines $id] && $line == [dict get $::lvd::breakLines $id]))
            && [string map {\\ /} [dict get $b file]] eq [string map {\\ /} $file]} {
            ::breakpoint delete $id
            set found 1
        }
    }
    if {!$found} { return -code error "bd: no breakpoint at $file:$line; bp lists them" }
}

# --- not available yet -------------------------------------------------------------------------
proc vcd {args} { ::lvd::unsupported vcd "use vsim -wlf or -lvdwave to record a waveform" }

foreach name $::lvd::designCommands { dict set ::lvd::ownBodies $name [::lvd::commandBody $name] }
unset name

# Started without a design (vsim -c -do <script>): the script loads one with vsim.
if {[catch {::lvd::nativeFind regions /} message] && [string match "*no simulation loaded*" $message]} {
    set ::lvd::unloaded 1
    ::lvd::bindDesignCommands ::lvd::noDesign
}
unset -nocomplain message
