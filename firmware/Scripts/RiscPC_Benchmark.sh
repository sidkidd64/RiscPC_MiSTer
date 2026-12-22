#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# RiscPC v0.0.57. Keep this file in /media/fat/Scripts with Unix line endings.
if ! sh /media/fat/RiscPC.sh --menu-benchmark 2>&1; then
    echo "RiscPC: Fehler. Bitte pruefen."
    sleep 6
    exit 1
fi
awk '/^PASS: / {
    value = $NF
    sub(/^MIPS=/, "", value)
    if (++n == 1) { fast = value; print "v0.0.57    " value " MIPS" }
    else if (n == 2) {
        print "Burst 47   " value " MIPS"
        if (value > 0) printf "Faktor     %.2fx\n", fast / value
        print "CPU-Test ohne Desktop"
        print "Desktop mit RiscPC_Result"
    }
}' /media/fat/games/RiscPC/Benchmark.log
echo "games/RiscPC/Benchmark.log"
sleep 10
