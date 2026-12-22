#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# RiscPC v0.0.53. Read the current log without launching a core.
log=/media/fat/games/RiscPC/RiscPC.log
if [ -f "$log" ] && [ -r "$log" ]; then
    awk '
    /^Desktop window / {
        mips = native = fps = input = ms = steps = screen = ""
        for (i=3; i<=NF; i++) {
            split($i, pair, "=")
            if (pair[1]=="ms") ms=pair[2]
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
            # Use the actual counts. A sub-threshold rate can round to 10.000.
            verdict = (steps+0 >= 10000*ms ? "10 MIPS erreicht" : "Unter 10 MIPS")
            line = "CPU " mips " MIPS\n" verdict "\nNativ " native "\nHDMI ACK/s " fps "\nEingaben " input
            # The last window often includes the mouse gesture to shut down.
            # Keep the last two full samples without input in this log.
            if (input+0 == 0) {
                older = quiet
                quiet = mips " MIPS  " verdict
            }
        }
    }
    END {
        print "RiscPC 640x480 256 Farben"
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
