#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# RiscPC v0.0.54. Keep this file in /media/fat/Scripts with Unix line endings.
if ! sh /media/fat/RiscPC.sh --menu-start --overscan --gain=2 2>&1; then
    echo "RiscPC: Fehler. Bitte pruefen."
    sleep 6
    exit 1
fi
