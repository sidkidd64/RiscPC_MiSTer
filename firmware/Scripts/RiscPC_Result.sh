#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# RiscPC v0.0.56. Read the current log without launching a core.
log=/media/fat/games/RiscPC/RiscPC.log
if [ -f "$log" ] && [ -r "$log" ]; then
    awk '
    /^RiscPC v[0-9.]+[a-z]? .*RPCEmu / {
        model = $2 " " $5
        for (i=6; i<=NF; i++)
            if ($i=="RAM" && $(i-1)=="MiB") model=model " " $(i-2) " MiB"
        line = mean = quiet = older = ""
        found = total = elapsed = 0
        for (j=0; j<3; j++) instructions[j] = duration[j] = 0
    }
    /^Desktop window / {
        polls = mips = native = fps = input = ms = steps = screen = ""
        for (i=3; i<=NF; i++) {
            split($i, pair, "=")
            if (pair[1]=="ms") ms=pair[2]
            if (pair[1]=="polls") polls=pair[2]
            if (pair[1]=="steps") steps=pair[2]
            if (pair[1]=="screen") screen=pair[2]
            if (pair[1]=="MIPS") mips=pair[2]
            if (pair[1]=="native") native=pair[2]
            if (pair[1]=="ACK_fps") fps=pair[2]
            if (pair[1]=="input") input=pair[2]
        }
        if (ms ~ /^[0-9]+$/ && ms+0 >= 30000 && steps ~ /^[0-9]+$/ &&
            screen == "640x480/8" && mips ~ /^[0-9]+[.][0-9]+$/ &&
            native ~ /^[0-9]+[.][0-9]+%$/ && fps ~ /^[0-9]+[.][0-9]+$/ && input ~ /^[0-9]+$/) {
            # Use the actual counts. A sub-threshold rate can round to 15.000.
            verdict = (steps+0 >= 15000*ms ? "15 MIPS erreicht" : "Unter 15 MIPS")
            line = "CPU " mips " MIPS\n" verdict "\nNativ " native "\nHDMI ACK/s " fps "\nEingaben " input
            # The last window often includes the mouse gesture to shut down.
            # Keep the last two full samples without input in this log.
            # For a repeatable comparison exclude the busy startup sample.
            if (input+0 == 0 && polls == "0") {
                j = found % 3
                total += steps - instructions[j]
                elapsed += ms - duration[j]
                instructions[j] = steps
                duration[j] = ms
                found++
            } else {
                # Preserve the last completed group across shutdown input.
                found = total = elapsed = 0
                for (j=0; j<3; j++) instructions[j] = duration[j] = 0
            }
            if (found >= 3) {
                mean = sprintf("%.3f MIPS", total / elapsed / 1000)
                goal = (total >= 15000*elapsed ? "15 MIPS erreicht" : "Unter 15 MIPS")
            }
            if (input+0 == 0) {
                older = quiet
                quiet = mips " MIPS  " verdict
            }
        }
    }
    END {
        print "RiscPC 640x480 256 Farben"
        if (model) print model
        if (mean) {
            print "3 ruhige Fenster im Mittel " mean
            print "Desktop-Ziel  " goal
        } else print "Noch keine 3 ruhigen Fenster in Folge."
        if (line) {print "Letztes volles 30s-Fenster"; print line}
        else print "Noch keine 30s-Messung."
        if (quiet) {
            print "Ohne Eingaben (neueste zuerst)"
            print quiet
            if (older) print older
        }
    }' "$log"
else
    echo "RiscPC.log fehlt."
fi
sleep 10
