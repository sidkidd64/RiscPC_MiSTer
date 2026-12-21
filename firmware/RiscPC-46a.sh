#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run in a foreground SSH session on the MiSTer after loading RiscPC.
set -eu
dir=/media/fat/games/RiscPC
rom="$dir/RISCOS.ROM"
original="$dir/HD4.hdf"
upgrade="$dir/HD4-46.hdf"
hd4="$original"
if [ -f "$upgrade" ]; then hd4="$upgrade"; fi
hd5=
uk=
noboot=
standalone=
for opt do
    case "$opt" in
        --uk) uk=--uk ;;
        --rom-only|--sound-test|--selftest|--colours|--check-ide) standalone=$opt ;;
        -*) echo "Unknown option: $opt" >&2; exit 1 ;;
        *)  if [ -n "$hd5" ] || [ -z "$opt" ]; then echo "Use a single demo image" >&2; exit 1; fi
            case "$opt" in /*) hd5=$opt ;; *) hd5="$dir/$opt" ;; esac ;;
    esac
done
if [ -n "$hd5" ] && [ -n "$standalone" ] && [ "$standalone" != --check-ide ]; then
    echo "Demo images require the boot disc." >&2; exit 1
fi
tmp=$(mktemp -d /tmp/riscpc46a.XXXXXX)
bin="$tmp/riscpc46a"
trap 'rm -f "$bin"; rmdir "$tmp"' EXIT
cp /media/fat/riscpc-desktop-46a "$bin"
chmod +x "$bin"
case "$standalone" in
    --selftest|--sound-test|--colours) "$bin" "$standalone"; exit ;;
    --rom-only) "$bin" ${uk:+"$uk"} "$rom"; exit ;;
esac
if [ ! -f "$hd4" ]; then
    echo "Missing $hd4. Run RiscPC-Setup.cmd on Windows or use --rom-only." >&2
    exit 1
fi
echo "Using :4 $hd4"
"$bin" --check-ide "$hd4" ${hd5:+"$hd5"}
if [ "$standalone" = --check-ide ]; then exit 0; fi
set -- --hd4 "$hd4"
if [ -n "$hd5" ]; then set -- "$@" --hd5 "$hd5"; fi
"$bin" "$@" ${uk:+"$uk"} ${noboot:+"$noboot"} "$rom"
