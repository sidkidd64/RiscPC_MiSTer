#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
[ "$#" -eq 0 ] || exit 1
exec sh /media/fat/Scripts/RiscPC_RMA71.sh --compare
