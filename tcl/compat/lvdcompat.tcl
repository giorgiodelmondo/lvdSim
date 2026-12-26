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
    # it about themselves with a "@@lvd ..." line on stdout, which the GUI removes from the transcript.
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

    proc warn {text} { puts stderr "** Warning: (lvdsim) $text" }

    proc notify {args} {
        variable gui
        if {$gui} {
            puts "@@lvd [list {*}$args]"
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
    proc readNow {args} {
        variable reached
        if {![info exists ::now] || $::now < $reached} { set ::now $reached }
    }
}
trace add variable ::now read ::lvd::readNow

rename restart ::lvd::nativeRestart
proc restart {args} {
    set opts {}
    foreach a $args {
        # Restart without asking, and window contents that are kept anyway: nothing to do.
        if {$a ni {-f -force -nolist -nolog -nowave}} { lappend opts $a }
    }
    set result [::lvd::nativeRestart {*}$opts]
    set ::lvd::reached 0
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
# run -continue) resumes the suspended run; a time is refused by the kernel then, with its own message.
proc run {args} {
    set all 0
    set rest {}
    set json {}
    foreach a $args {
        switch -- $a {
            -all      { set all 1 }
            -json     { set json {-json} }
            -continue { if {[::lvd::stoppedInProcess]} { set all 1 } }
            -step - -next - -over - -out {
                return -code error "run $a is not supported: use step -into, step -over or step -out"
            }
            default   { lappend rest $a }
        }
    }
    set stopped [::lvd::stoppedInProcess]
    if {$stopped && ($all || [llength $rest] == 0)} { return [::lvd::nativeRun {*}$json] }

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
    if {$::lvd::unloaded} {   ;# quit -sim while a process was stopped ended this run
        if {$::lvd::refused ne {}} { return -code error $::lvd::refused }
        return
    }
    if {$restarts != $::lvd::restarts} { return $result }   ;# restarted while a process was stopped
    if {[regexp {^breakpoint \d+ at (\d+) fs|"breakpoint":\{"id":\d+,"time":(\d+)} $result -> plain fromJson]} {
        set target $plain$fromJson
    } elseif {[regexp {^interrupted at|"status":"interrupted"} $result]} {
        set target {}   ;# ended at the last event: the kernel's own time
    }
    if {$target ne {}} { set ::lvd::reached $target }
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
        if {$lower eq $name || [string first "\\" $name] >= 0} { return $name }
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
        return -options $options $value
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
# script goes on. Whatever needs a design is an error from then on, so that nothing is skipped in silence; a
# script that only ends after it is a success. The waveform and coverage files are complete when vsim ends.
namespace eval ::lvd {
    variable unloaded 0
    variable refused {}      ;# error of a command given while the run that quit -sim ended was still stopped
    variable designCommands {
        run step restart examine exa force noforce deposit describe find breakpoint bp bd when stack locals
        processes readmem coverage add delete log vcd
    }
    variable ownBodies {}    ;# command -> body, set at the end of this file

    proc commandBody {name} {
        if {[llength [info procs ::$name]] == 0} { return {} }
        return [info body ::$name]
    }

    proc unloadDesign {} {
        variable unloaded
        variable designCommands
        variable ownBodies
        if {$unloaded} { return }
        set stopped [stoppedInProcess]
        set unloaded 1
        puts "** Note: (lvdsim) quit -sim: the design is not available from here on; the script goes on without it"
        foreach name $designCommands {
            # A procedure of the script with the same name (log, for example) stays.
            if {[commandBody $name] eq [dict get $ownBodies $name]} {
                interp alias {} ::$name {} ::lvd::noDesign $name
            }
        }
        foreach full [concat [info commands ::lvd::native*] [info commands ::vhpi::*]] {
            interp alias {} $full {} ::lvd::noDesign [string trimleft $full :]
        }
        if {$stopped} {
            # The kernel would now read commands from standard input before it leaves the stopped process. At
            # the end of the input it ends the run at once, and the script goes on after it.
            catch {close stdin}
            catch {open [expr {$::tcl_platform(platform) eq "windows" ? "NUL" : "/dev/null"}] r}
        }
        return
    }

    proc noDesign {name args} {
        variable refused
        set refused "$name: there is no design after quit -sim. This simulator process belongs to one design and\
            cannot load another; use a separate vsim command for the next design"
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
        return [::lvd::unloadDesign]
    }
    exit -code $code
}

# --- commands that need a GUI or are accepted without effect ----------------------------------
proc add {what args} {
    # In the GUI "add wave" fills the wave window, "add list" the List dock and "add mem" shows a memory in the
    # Memory dock; in batch mode waveforms come from -wlf or -lvdwave.
    ::lvd::notify add $what {*}$args
}
proc delete {what args} { ::lvd::notify delete $what {*}$args }
proc view {args} { ::lvd::notify view {*}$args }   ;# GUI: shows the named windows (view memory, view list)
proc log {args} { ::lvd::note log "vsim -wlf or -lvdwave records every signal, and so does the GUI" }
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
proc transcript {args} { ::lvd::note transcript "vsim -c -l <file> writes everything that is printed to a file" }
proc onerror {args} { ::lvd::note onerror "an error always ends the script" }
proc onbreak {args} { ::lvd::note onbreak "a script goes on after a run was interrupted" }
proc onElabError {args} { ::lvd::note onElabError "vsim ends with an error status when the elaboration fails" }

# radix <name> sets the radix of examine without -radix; radix alone tells it.
proc radix {args} {
    if {[llength $args] == 0} { return $::lvd::defaultRadixName }
    set name [string trimleft [lindex $args 0] -]
    if {[llength $args] > 1 || [catch {::lvd::examineRadix $name} radix]} {
        ::lvd::note "this form of radix" "radix binary, octal, hexadecimal, unsigned or decimal sets the radix of examine"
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
# The text of a script: UTF-8 when it is valid UTF-8, otherwise the encoding of the system.
proc ::lvd::readScript {file} {
    set f [open $file rb]
    try { set bytes [read $f] } finally { close $f }
    if {[catch {encoding convertfrom utf-8 $bytes} text] || [encoding convertto utf-8 $text] ne $bytes} {
        set text [encoding convertfrom [encoding system] $bytes]
    }
    return [string map {\r\n \n \r \n} [string trimleft $text \ufeff]]
}

proc ::lvd::runScript {file} {
    set text [::lvd::readScript $file]
    set outer [info script]
    info script $file
    set cmd {}
    set line 0
    set first 1
    try {
        foreach l [split $text "\n"] {
            incr line
            set parts [split $l ";"]
            set last [expr {[llength $parts] - 1}]
            for {set i 0} {$i <= $last} {incr i} {
                if {[string trim $cmd] eq {}} { set first $line }
                append cmd [lindex $parts $i]
                if {$i < $last} {
                    # A semicolon ends a command only where the command is complete: not inside braces,
                    # quotes or brackets, not escaped, and not in a comment (which runs to the end of the line).
                    if {[string index [string trimleft $cmd] 0] ne "#" && [::lvd::scriptCommandEnds $cmd]} {
                        ::lvd::runScriptCommand $file $first $cmd
                        set cmd {}
                    } else {
                        append cmd ";"
                    }
                    continue
                }
                append cmd "\n"
                if {[::lvd::scriptCommandEnds $cmd]} {
                    ::lvd::runScriptCommand $file $first $cmd
                    set cmd {}
                }
            }
        }
        if {[string trim $cmd] ne {}} {
            return -code error "missing close-brace or quote in the command at line $first of $file"
        }
    } on return {} {
        # `return` in the script ends it, as with source
    } finally {
        info script $outer
    }
}

# True when text is one or more complete commands; info complete also takes a trailing backslash (an
# escaped semicolon or newline) for the end, which continues the command instead.
proc ::lvd::scriptCommandEnds {text} {
    set body [string trimright $text "\n"]
    if {[regexp {(\\+)$} $body -> bs] && [string length $bs] % 2} { return 0 }
    return [info complete $text]
}

# Runs one command of a do script at the global level and prints a non-empty result. An error names the
# script and the line; return ends the script, break and continue outside a loop are errors (as with source).
proc ::lvd::runScriptCommand {file line cmd} {
    set code [catch {uplevel #0 $cmd} result options]
    switch -- $code {
        0 { if {$result ne {}} { puts $result } }
        1 {
            return -code error -errorcode [dict get $options -errorcode] \
                -errorinfo "[dict get $options -errorinfo]\n    (file \"$file\" line $line)" $result
        }
        2 { return -code return }
        3 { return -code error "invoked \"break\" outside of a loop (file \"$file\" line $line)" }
        4 { return -code error "invoked \"continue\" outside of a loop (file \"$file\" line $line)" }
        default { return -code $code $result }
    }
}

proc do {file args} {
    set ::argv $args
    ::lvd::runScript $file
}

# --- breakpoints -------------------------------------------------------------------------------
# step and breakpoint are native commands of the fork (patch 0005); bp and bd are the familiar names.

namespace eval ::lvd { variable breakLines {} }   ;# breakpoint id -> line given to bp

# bp: the list. bp <file> <line> [<commands>]: stop at a source line and run the commands there, if given.
proc bp {args} {
    set usage "usage: bp <file> <line> \[{<commands>}\]"
    if {[llength $args] == 0} { return [::breakpoint list] }
    if {[string match -* [lindex $args 0]]} {
        return -code error "bp: option [lindex $args 0] is not supported (conditions need kernel support); $usage"
    }
    if {[llength $args] ni {2 3} || ![string is digit -strict [lindex $args 1]]} { return -code error $usage }
    lassign $args file line commands
    set opts {}
    if {[string trim $commands] ne {}} { set opts [list -command $commands] }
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
        if {![dict exists $b file]} { continue }   ;# a time breakpoint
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
proc when {args} {
    return -code error "when is not supported: the simulator cannot stop on a signal condition. Stop at a\
        source line with bp <file> <line>, or stop in the design (std.env.stop, or an assertion with\
        severity failure)"
}
proc vcd {args} { ::lvd::unsupported vcd "use vsim -wlf or -lvdwave to record a waveform" }

# A second vsim in a batch script. The GUI has its own way to start a simulation.
if {!$::lvd::gui} {
    proc vsim {args} {
        return -code error "vsim: this simulator process belongs to one design and cannot load another; use a\
            separate vsim command for the next design"
    }
}

foreach name $::lvd::designCommands { dict set ::lvd::ownBodies $name [::lvd::commandBody $name] }
unset name
