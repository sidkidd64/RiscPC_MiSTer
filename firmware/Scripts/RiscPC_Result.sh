#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# RiscPC v0.0.49. Read the current log without launching a core.
log=/media/fat/games/RiscPC/RiscPC.log
if [ -f "$log" ] && [ -r "$log" ]; then
    awk '
    /^Desktop window / {
        mips = native = fps = input = ""
        for (i=3; i<=NF; i++) {
            split($i, pair, "=")
            if (pair[1]=="MIPS") mips=pair[2]
            if (pair[1]=="native") native=pair[2]
            if (pair[1]=="ACK_fps") fps=pair[2]
            if (pair[1]=="input") input=pair[2]
        }
        if (mips ~ /^[0-9]+[.][0-9]+$/ && native ~ /^[0-9]+[.][0-9]+%$/ &&
            fps ~ /^[0-9]+[.][0-9]+$/ && input ~ /^[0-9]+$/)
            line = "CPU " mips " MIPS\nNativ " native "\nHDMI ACK/s " fps "\nEingaben " input
    }
    END {
        print "RiscPC 640x480 256 Farben"
        if (line) {print "Letztes volles 30s-Fenster"; print line}
        else print "Noch keine 30s-Messung."
    }' "$log"
else
    echo "RiscPC.log fehlt."
fi
sleep 10
