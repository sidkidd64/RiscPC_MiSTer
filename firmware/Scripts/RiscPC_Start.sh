#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# RiscPC v0.0.57. Choose the machine and discs in F12 after the card appears.
if ! sh /media/fat/RiscPC.sh --menu-osd 2>&1; then
    echo "RiscPC: Fehler. Bitte pruefen."
    sleep 6
    exit 1
fi
