#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# One-shot StrongARM 128 MiB comparison, using the original menu supervisor.
# All profiles use the same verified temporary UniBoot copy.
set -eu
umask 077
dir=/media/fat/games/RiscPC
root=$dir/Compare81
disk=$dir/HD4-46.hdf
rom=$dir/RISCOS.ROM
ctl=/tmp/riscpc48-menu.fifo
live=/tmp/icebird-live.lock
# Serialize the handoff with older comparison scripts as well.
lock=/tmp/riscpc68-compare.lock
work=$root/Temporary
owner=$work/.session
copy=$work/Work.hdf
image=$root/cpu81
helper=$root/auto81
RISCPC_STREAM_STM=1
RISCPC_STREAM_LOAD=1
unset RISCPC_CADENCE RISCPC_STREAM RISCPC_CLOCK RISCPC_BOOT_POLL
RISCPC_RESERVE=1
RISCPC_REWATCH=1
# Auto-RMA on all runs. SVGA restores the original AKF60 mode file
# in the locked working copy. Keep the original Mode 28 for comparison.
unset RISCPC_MONITOR RISCPC_STRIDE RISCPC_AUDIO_GAIN
unset RISCPC_TEST80 RISCPC_TEST77 RISCPC_TEST78 RISCPC_TEST79
unset RISCPC_PROFILE78 RISCPC_PROFILE79 RISCPC_PROFILE80
unset RISCPC_TEST76 RISCPC_PIN77 RISCPC_BASE77 RISCPC_JIT77 RISCPC_IRQ77
unset RISCPC_TEST75 RISCPC_BASE74 RISCPC_LEGACY_FLYBACK RISCPC_RGB332 RISCPC_TEST74 RISCPC_PROFILE
export RISCPC_SVGA73=1 RISCPC_TEST81=1
case "$#:${1-}" in
    0:) release=RMA81; export RISCPC_MONITOR=1; set -- --svga ;;
    1:--profile) release=Profile81; export RISCPC_MONITOR=1 RISCPC_PROFILE78=1 RISCPC_PROFILE79=1 RISCPC_PROFILE80=1; set -- --svga ;;
    1:--control) release=Control81; image=$root/ctrl81; export RISCPC_MONITOR=1; set -- --svga ;;
    1:--vga) release=VGA81; set -- ;;
    *) exit 1 ;;
esac
export RISCPC_STREAM_STM RISCPC_STREAM_LOAD
export RISCPC_RESERVE RISCPC_REWATCH RISCPC_RMA_TRACE=1 RISCPC_TRACE_NAME=$release
fail() {
    echo "RiscPC $release: $*" >&2
    sleep 6
    exit 1
}
regular() { [ ! -L "$1" ] && [ -f "$1" ]; }
[ -r /tmp/CORENAME ] && [ "$(tr -d '\r\n' < /tmp/CORENAME | tr a-z A-Z)" = MENU ] ||
    fail "Erst ins MiSTer-Hauptmenue wechseln. Dann das Skript erneut starten."
command -v flock >/dev/null || fail "flock fehlt."
[ ! -L "$root" ] && [ -d "$root" ] || fail "Compare81 fehlt oder ist ein Link."
for f in "$image" "$disk" "$rom" "$root/RiscPC.rbf"; do
    regular "$f" && [ -s "$f" ] || fail "Fehlt oder ungueltig: $f"
done
for f in "$live" "$lock"; do
    [ ! -L "$f" ] && { [ ! -e "$f" ] || [ -f "$f" ]; } || fail "Sperrdatei ungueltig."
done
# FD 6 belongs to this comparison until the last supervisor/guest exits.
# Never retain a handle on the Stop FIFO in the background.
exec 6<> "$lock"
flock -n 6 || fail "Vergleich aktiv. Erst RiscPC_Stop."
[ ! -L "$ctl" ] || fail "Menue-FIFO ungueltig."
if [ -e "$ctl" ]; then
    [ -p "$ctl" ] || fail "Menue-FIFO ungueltig."
    exec 9<> "$ctl"
    flock -n 9 || fail "Erst RiscPC_Stop."
fi
exec 8<> "$live"
flock -n 8 || fail "HPS belegt. Erst RiscPC_Stop."
exec 7< "$disk"
flock -n 7 || fail "HD4-46.hdf belegt."

tmp=$(mktemp -d /tmp/rpc-compare81.XXXXXX) || fail "Kein Platz in /tmp."
bin=$tmp/riscpc
token=${tmp##*/}
remove_copy() {
    [ ! -L "$root" ] && [ ! -L "$work" ] && regular "$owner" && [ "$(cat "$owner")" = "$token" ] || return 0
    [ ! -e "$copy" ] || regular "$copy" || return 0
    rm -f "$copy" "$owner"
    rmdir "$work" 2>/dev/null || :
}
cleanup() {
    rm -f "$bin" "$tmp/auto81"
    rmdir "$tmp"
    if [ "$started" = 0 ]; then remove_copy; fi
}
started=0
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
cp "$image" "$bin" && chmod +x "$bin" || fail "CPU-Kopie fehlgeschlagen."
export RISCPC_CPU=SA110 RISCPC_RAM_MB=128
# Refuse an unrelated directory. Reuse only our marked scratch space
# after an interrupted test, and never write through an old disk link.
if [ -e "$work" ] || [ -L "$work" ]; then
    [ ! -L "$root" ] && [ ! -L "$work" ] && regular "$owner" || fail "Temporary nicht vom Vergleich angelegt."
    case "$(cat "$owner")" in rpc-compare81.??????) ;; *) fail "Unbekannte Sitzung." ;; esac
    [ ! -L "$copy" ] && { [ ! -e "$copy" ] || regular "$copy"; } || fail "Arbeitskopie ungueltig."
    rm -f "$copy" "$owner"
else
    mkdir "$work" || fail "Arbeitsverzeichnis fehlt."
fi
( set -C; echo "$token" > "$owner" )
echo "$release. StrongARM 128 MiB. CMOS-Reserve=$RISCPC_RESERVE. Rewatch=$RISCPC_REWATCH."
case "$release" in
    Profile81) echo "Desktop 1 min ohne Eingaben stehen lassen, dann ZERO G starten." ;;
    Control81) echo "Kontrolle mit dem JIT der 80er. Desktop 3 min ruhen lassen." ;;
    *) echo "Desktop 3 min ohne Eingaben stehen lassen, dann ZERO G starten." ;;
esac
echo "320x480/16 mit VIDC20-Farbtabellen bei kompatibler RBF."
echo "Auto-RMA 132 KiB. Stream-STM=$RISCPC_STREAM_STM. Stream-Load=$RISCPC_STREAM_LOAD."
echo "Alle Aenderungen der Testkopie gehen beim Beenden verloren."
regular "$helper" && cp "$helper" "$tmp/auto81" && chmod +x "$tmp/auto81" ||
    fail "Compare81/auto81 fehlt oder ist ungueltig."
"$tmp/auto81" "$copy" "$@" <&7 ||
    fail "Platz und UniBoot 0.26 auf HD4-46.hdf pruefen. Bei eigenem Grafikprofil RiscPC_VGA81 testen."
"$bin" --check-ide "$copy" || fail "Arbeitskopie ungueltig."
# The supervisor rotates RiscPC.log over RiscPC.prev.log. Keep both
# previous segments before starting, including a long preceding test.
saved=
for name in RiscPC.log RiscPC.prev.log; do
    [ ! -L "$dir/$name" ] || fail "Ungueltige Logdatei."
    [ -e "$dir/$name" ] || continue
    regular "$dir/$name" || fail "Ungueltige Logdatei."
    if [ -z "$saved" ]; then saved=$(mktemp -d "$root/Before.XXXXXX"); fi
    cp "$dir/$name" "$saved/$name" || fail "Logs nicht gesichert."
done
if [ -n "$saved" ]; then echo "Bisherige Logs: $saved"; fi
# Hand off both normal locks to the same C launcher as RiscPC_Start.
exec 7<&- 8>&- 9>&-
# A separate open file description waits for FD 6, including the detached
# menu and its guest. A later launch can reclaim our single scratch slot
# even if the script terminal failed before this cleaner ran.
(
    trap - EXIT INT TERM
    trap '' HUP
    exec 6>&-
    exec 6<> "$lock"
    flock 6
    remove_copy
) </dev/null >/dev/null 2>&1 &
started=1
"$bin" --menu-start --hd4 "$copy" "$rom" 2>&1 || fail "Start fehlgeschlagen."
