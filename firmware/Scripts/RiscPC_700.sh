#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
echo "Experimentelles Profil. Die Festplatte bleibt unveraendert."
echo "Was du in RISC OS speicherst, geht beim Beenden verloren!"
sleep 3
if ! sh /media/fat/RiscPC.sh --menu-start --model=700 2>&1; then
    echo "Start fehlgeschlagen. Bitte SD-Update und ROM pruefen."
    sleep 6
    exit 1
fi
