#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Optional IceBench80 guest and helper. Only the CPU pair comes from Compare81.
# Run folders stay under Bench80 for the original RiscPC_IceResult reader.
set -eu
umask 077
dir=/media/fat/games/RiscPC
root=$dir/Bench80
base=$dir/Compare81
bench=$root/Bench80.hdf
disk=$dir/HD4-46.hdf
rom=$dir/RISCOS.ROM
ctl=/tmp/riscpc48-menu.fifo
live=/tmp/icebird-live.lock
# Serialize the handoff with older comparison scripts as well.
lock=/tmp/riscpc68-compare.lock
image=$base/cpu81
helper=$root/bench80
RISCPC_STREAM_STM=1
RISCPC_STREAM_LOAD=1
unset RISCPC_CADENCE RISCPC_STREAM RISCPC_CLOCK RISCPC_BOOT_POLL
RISCPC_RESERVE=1
RISCPC_REWATCH=1
# Match the normal RMA81 settings on both runs.
unset RISCPC_MONITOR RISCPC_STRIDE RISCPC_AUDIO_GAIN
unset RISCPC_TEST80 RISCPC_TEST77 RISCPC_TEST78 RISCPC_TEST79
unset RISCPC_PROFILE78 RISCPC_PROFILE79 RISCPC_PROFILE80
unset RISCPC_TEST76 RISCPC_PIN77 RISCPC_BASE77 RISCPC_JIT77 RISCPC_IRQ77
unset RISCPC_TEST75 RISCPC_BASE74 RISCPC_LEGACY_FLYBACK RISCPC_RGB332 RISCPC_TEST74 RISCPC_PROFILE
export RISCPC_SVGA73=1 RISCPC_TEST81=1
export RISCPC_MONITOR=1
case "$#:${1-}" in
    0:) release=IceBench81 ;;
    1:--control) release=IceControl80; image=$base/ctrl81 ;;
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
[ ! -L "$root" ] && [ -d "$root" ] || fail "Optionales IceBench80-Paket fehlt oder Bench80 ist ein Link."
[ ! -L "$base" ] && [ -d "$base" ] || fail "Compare81 fehlt oder ist ein Link."
for f in "$image" "$disk" "$rom" "$base/RiscPC.rbf" "$helper"; do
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
flock -n 7 || fail "Startplatte belegt."

regular "$bench" || fail "Bench80.hdf fehlt."
echo "Pruefe IceBench80-Paket ..."
actual=$(sha256sum "$bench") || fail "sha256sum oder HDF fehlt."
[ "${actual%% *}" = "b5546273eacd738f376d494af9706e477506c479491a7a9a96a37292bdafc0d5" ] ||
    fail "Andere Version von Bench80.hdf. Bitte IceBench80 erneut entpacken."
tmp=$(mktemp -d /tmp/rpc-ice81.XXXXXX) || fail "Kein Platz in /tmp."
bin=$tmp/riscpc
tool=$tmp/helper
work=$(mktemp -d "$root/Run.XXXXXX") || { rmdir "$tmp"; fail "Run-Ordner fehlt."; }
token=${tmp##*/}
owner=$work/.session
copy=$work/Work.hdf
mine() {
    [ ! -L "$root" ] && [ ! -L "$work" ] && regular "$owner" &&
    [ "$(cat "$owner")" = "$token" ]
}
release_tmp() {
    rm -f "$tool" "$bin"
    rmdir "$tmp" 2>/dev/null || :
}
cleanup() {
    if [ "$started" = 0 ]; then
        release_tmp
        if mine; then rm -f "$copy" "$owner"; fi
    fi
}
started=0
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
( set -C; echo "$token" > "$owner"; echo "$release" > "$work/Profile.txt" )
cp "$image" "$bin" && cp "$helper" "$tool" && chmod +x "$bin" "$tool" || fail "Kopieren nach /tmp fehlgeschlagen."
actual=$(sha256sum "$tool") || fail "Pruefsumme fuer bench80 fehlt."
[ "${actual%% *}" = "c8abfdf2d24c33f57146236d6a8033714191caef809ab5b9a84506279cf34ec5" ] ||
    fail "Andere Version von bench80. Bitte IceBench80 erneut entpacken."
export RISCPC_CPU=SA110 RISCPC_RAM_MB=128
echo "$release / StrongARM / 128 MiB / SVGA. Alle Aenderungen in der Testkopie sind temporaer."
echo "Protokoll in $work"
"$tool" "$copy" --svga <&7 > "$work/Boot.txt" ||
    fail "Platz, Hauptverzeichnis, UniBoot 0.26 und VRAM-Profil pruefen."
slot=$(awk '/^Slot IBResult[0-9][0-9]$/ {print $2}' "$work/Boot.txt")
case "$slot" in IBResult[0-9][0-9]) ;; *) fail "Kein freier Ergebnisname." ;; esac
"$bin" --check-ide "$copy" "$bench" || fail "IDE-Test fehlgeschlagen."
set -- --hd4 "$copy" --hd5 "$bench"
echo "Nach den 5 Tests und 'Report saved' RISC OS herunterfahren, dann RiscPC_Stop."
echo "Falls nach einer Minute weder Test noch Bericht da ist, auf Platte 5 einmal !IceBench starten."
mkdir "$work/Before"
for name in RiscPC.log RiscPC.prev.log RiscPC-Overscan.log RiscPC-Demos.log; do
    [ ! -L "$dir/$name" ] || fail "Ungueltige Logdatei."
    [ -e "$dir/$name" ] || continue
    regular "$dir/$name" && cp "$dir/$name" "$work/Before/$name" || fail "Logs nicht gesichert."
done
# Only a new, checked guest file in this session may release its working disk.
finish() {
    mine || return 1
    set -C
    if regular "$dir/RiscPC.log"; then
        cat "$dir/RiscPC.log" > "$work/RiscPC.log" || return 1
    fi
    regular "$copy" || return 1
    status=0
    "$tool" --extract "$slot" < "$copy" > "$work/Result.part" || status=$?
    case "$status" in
      0|2)
        # Second read and compare before allowing the 128 MiB copy to go.
        again=0
        "$tool" --extract "$slot" < "$copy" > "$tmp/check" || again=$?
        [ "$status" = "$again" ] && cmp -s "$tmp/check" "$work/Result.part" || return 1
        mv "$work/Result.part" "$work/Result.txt" || return 1
        if regular "$work/RiscPC.log"; then
            printf '\nICEBIRD profile=%s\n' "$release" >> "$work/RiscPC.log" || return 1
            cat "$work/Result.txt" >> "$work/RiscPC.log" || return 1
        fi
        sync || return 1
        [ "$status" = 0 ] || return 1 ;;
      *) echo "Kein vollstaendiges Ergebnis. Work.hdf bleibt erhalten." > "$work/Fehler.txt"; return 1 ;;
    esac
    mine && regular "$copy" && rm -f "$copy" "$owner"
}
exec 7<&- 8>&- 9>&-
(
    trap - EXIT INT TERM
    trap '' HUP
    exec 6>&-
    exec 6<> "$lock"
    flock 6 || exit 1
    finish || :
    rm -f "$tmp/check"
    release_tmp
) </dev/null >/dev/null 2>&1 &
started=1
"$bin" --menu-start "$@" "$rom" 2>&1 || fail "Start fehlgeschlagen."
