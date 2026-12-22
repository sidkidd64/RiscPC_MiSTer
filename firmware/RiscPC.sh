#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Direct SSH mode remains in the foreground. Scripts/RiscPC_*.sh selects
# a detached desktop or a foreground benchmark on the MiSTer itself.
set -eu
dir=/media/fat/games/RiscPC
rom="$dir/RISCOS.ROM"
original="$dir/HD4.hdf"
upgrade="$dir/HD4-46.hdf"
hd4="$original"
if [ -f "$upgrade" ]; then hd4="$upgrade"; fi
hd5=
uk=
cpu=
noboot=
standalone=
menu=
editors=
model=
ram=
for opt do
    case "$opt" in
        --burst|--decoded|--reference)
            if [ -n "$cpu" ]; then echo "Select one CPU mode." >&2; exit 1; fi
            cpu=$opt ;;
        --model=600|--model=700|--model=StrongARM)
            if [ -n "$model" ]; then echo "Select one model." >&2; exit 1; fi
            model=${opt#*=} ;;
        --ram=128|--ram=256)
            if [ -n "$ram" ]; then echo "Select one RAM size." >&2; exit 1; fi
            ram=${opt#*=} ;;
        --uk) uk=--uk ;;
        --overscan) export RISCPC_MONITOR=1 RISCPC_STRIDE=auto ;;
        --gain=1|--gain=2|--gain=4) export RISCPC_AUDIO_GAIN="${opt#*=}" ;;
        --no-boot) noboot=--no-boot ;;
        --editors) editors=yes; hd4=$dir/Editors.hdf ;;
        --menu-start|--menu-wait|--menu-burst) menu=$opt ;;
        --ram-test|--menu-stop|--menu-benchmark|--menu-osd|--upgrade)
            if [ "$#" != 1 ]; then echo "Use $opt alone." >&2; exit 1; fi
            standalone=$opt ;;
        --benchmark|--rom-only|--sound-test|--selftest|--colours|--check-ide)
            if [ -n "$standalone" ]; then echo "Select one action." >&2; exit 1; fi
            standalone=$opt ;;
        -*) echo "Unknown option: $opt" >&2; exit 1 ;;
        *)  if [ -n "$hd5" ] || [ -z "$opt" ]; then echo "Use a single demo image" >&2; exit 1; fi
            case "$opt" in /*) hd5=$opt ;; *) hd5="$dir/$opt" ;; esac ;;
    esac
done
if [ -n "$menu" ] && [ -n "$cpu$uk$noboot$standalone" ]; then
    echo "Use menu mode with disks only." >&2; exit 1
fi
if [ -n "$hd5$editors" ] && [ -n "$standalone" ] && [ "$standalone" != --check-ide ]; then
    echo "This action does not use a drive." >&2; exit 1
fi
if [ -n "$editors" ] && { [ ! -f "$hd4" ] || [ -L "$hd4" ] ||
   [ "$(dd if="$hd4" bs=1 skip=3542 count=10 2>/dev/null)" != 'Editors   ' ]; }; then
    echo "Expected Editors.hdf in games/RiscPC." >&2; exit 1
fi
# Use an explicit profile on every launch. The child inherits it through execv.
export RISCPC_RAM_MB="${ram:-128}" RISCPC_CPU=SA110
trial=
case "${model:-StrongARM}" in
    600|700)
        case "$cpu$menu" in *--burst*|*--decoded*|*--menu-burst*)
            echo "ARMv3 requires the reference decoder." >&2; exit 1 ;;
        esac
        if [ "$model" = 600 ]; then RISCPC_CPU=ARM610; else RISCPC_CPU=ARM710; fi
        if [ -f "$dir/RISCOS$model.ROM" ]; then rom="$dir/RISCOS$model.ROM"; fi
        trial=yes ;;
esac
if [ "$RISCPC_RAM_MB" = 256 ]; then
    if [ "$RISCPC_CPU" != SA110 ]; then echo "256 MiB trial requires StrongARM." >&2; exit 1; fi
    rom="$dir/RISCOS256.ROM"
    trial=yes
fi
tmp=$(mktemp -d /tmp/riscpc51.XXXXXX)
bin="$tmp/riscpc51"
trap 'rm -f "$bin"; rmdir "$tmp"' EXIT
cp /media/fat/riscpc-desktop "$bin"
chmod +x "$bin"
if [ -n "$trial" ] && { [ -z "$standalone" ] || [ "$standalone" = --rom-only ]; }; then
    if [ ! -s "$rom" ]; then
        echo "Fehlt: $rom" >&2
        if [ "$RISCPC_RAM_MB" = 256 ]; then
            echo "256 MiB brauchen ein passendes ROM ab 4.39. RAMtest geht ohne ROM." >&2
        fi
        exit 1
    fi
    echo "Testprofil! Aenderungen an :4 gehen beim Beenden verloren."
    "$bin" --check-profile "$rom"
fi
case "$standalone" in
    --ram-test|--menu-stop|--menu-benchmark|--menu-osd|--benchmark|--selftest|--sound-test|--colours)
        "$bin" ${cpu:+"$cpu"} "$standalone"; exit ;;
    --upgrade) "$bin" --upgrade-ide "$original" "$upgrade"; exit ;;
    --rom-only) "$bin" ${cpu:+"$cpu"} ${uk:+"$uk"} "$rom"; exit ;;
esac
if [ ! -f "$hd4" ]; then
    echo "Missing $hd4. Run RiscPC-Setup.cmd on Windows or use --rom-only." >&2; exit 1
fi
if [ -n "$menu" ] && [ ! -s "$rom" ]; then echo "RISCOS.ROM fehlt." >&2; exit 1; fi
echo "Using :4 $hd4"
"$bin" --check-ide "$hd4" ${hd5:+"$hd5"}
if [ "$standalone" = --check-ide ]; then exit 0; fi
set -- --hd4 "$hd4"
if [ -n "$hd5" ]; then set -- "$@" --hd5 "$hd5"; fi
"$bin" ${menu:+"$menu"} ${cpu:+"$cpu"} "$@" ${uk:+"$uk"} ${noboot:+"$noboot"} "$rom"
