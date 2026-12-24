#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run the same 69 desktop with the pre-69 CMOS memory settings.
[ "$#" -eq 0 ] || exit 1
exec sh /media/fat/Scripts/RiscPC_Compare69.sh --classic
