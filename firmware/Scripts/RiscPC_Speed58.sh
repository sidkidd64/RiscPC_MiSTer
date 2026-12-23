#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Same synthetic 10M-instruction dispatch workload on both SA-110 engines.
set -eu
umask 077
export LC_ALL=C
dir=/media/fat/games/RiscPC
log=$dir/Speed58.log
ctl=/tmp/riscpc48-menu.fifo
live=/tmp/icebird-live.lock

fail() {
    echo "Speed58: $*"
    echo "Kein neues Ergebnis."
    sleep 6
    exit 1
}

# Check the launcher's FIFO first, including its handoff to a guest. Keep
# the shared hardware lock for the test but never become a Stop listener.
command -v flock >/dev/null || fail "flock fehlt."
[ ! -L "$ctl" ] && [ ! -L "$live" ] || fail "Ungueltige Sperrdatei."
if [ -e "$ctl" ]; then
    [ -p "$ctl" ] || fail "Ungueltiges Menue-FIFO."
    exec 9<> "$ctl"
    flock -n 9 || fail "RiscPC_Start aktiv. Zuerst RiscPC_Stop."
fi
[ ! -e "$live" ] || [ -f "$live" ] || fail "Ungueltige HPS-Sperre."
exec 8<> "$live"
flock -n 8 || fail "HPS belegt. Zuerst RiscPC beenden."
exec 9>&-

tmp=$(mktemp -d /tmp/rpc-speed58.XXXXXX) || fail "Kein Platz in /tmp."
out=
trap 'rm -f "$tmp/dispatch57" "$tmp/dispatch58" "$tmp/run" "$tmp/scores" "$tmp/summary"; rmdir "$tmp"; if [ -n "$out" ]; then rm -f "$out"; fi' EXIT
trap 'exit 1' HUP INT TERM
[ ! -L "$dir/Speed58" ] && [ ! -L "$log" ] || fail "Ungueltiger Pfad."
[ ! -e "$log" ] || [ -f "$log" ] || fail "Speed58.log ist keine Datei."
for version in 57 58; do
    file=$dir/Speed58/dispatch$version
    [ -f "$file" ] && [ ! -L "$file" ] && [ -s "$file" ] || fail "dispatch$version fehlt."
    cp "$file" "$tmp/dispatch$version" && chmod +x "$tmp/dispatch$version" || fail "Kopieren fehlgeschlagen."
done

echo "RiscPC - synthetischer CPU-Test"
for version in 57 58 58 57; do
    echo "Teste v0.0.$version ..."
    "$tmp/dispatch$version" --bench > "$tmp/run" 2>&1 || fail "Selbsttest v0.0.$version fehlgeschlagen."
    # The binary checks its RAM digest internally. Require the exact final
    # register state, passing reference comparison and active native links.
    awk -v version="$version" '
        /^PASS:/ {
            if (++passes != 1 || $0 !~ /^PASS: 1024 paired dispatch windows, calls=290 rings=9296 links=[1-9][0-9]*$/) bad=1
        }
        /^Synthetic dispatch/ {
            if (passes != 1 || ++runs != 1 ||
                $0 !~ /^Synthetic dispatch MIPS=[0-9]+[.][0-9][0-9] native=[0-9]+[.][0-9]% links=[1-9][0-9]* pc=03802408 r1=c9f69f6b$/) bad=1
            rate=substr($3,6)+0
            native=substr($4,8)+0
            line=$0
        }
        END {
            if (bad || runs!=1 || rate<=0 || native<=0 || native>100) exit 1
            print version, line
        }' "$tmp/run" >> "$tmp/scores" || fail "Messung v0.0.$version ungueltig."
done

# Equal instruction counts: combine the times implied by the printed rates.
awk '
    { time[$1]+=1/(substr($4,6)+0); n[$1]++ }
    END {
        if (n[57]!=2 || n[58]!=2) exit 1
        a=2/time[57]; b=2/time[58]
        printf "v0.0.57  %.2f MIPS\nv0.0.58  %.2f MIPS\n", a, b
        printf "v58 gegen v57  %+.2f%%\n", 100*(b/a-1)
        print "Synthetische CPU-Leistung"
        print "Desktop separat mit RiscPC_Result messen."
    }' "$tmp/scores" > "$tmp/summary" || fail "Auswertung fehlgeschlagen."
out=$(mktemp "$dir/.speed58.XXXXXX") || fail "Log nicht schreibbar."
cat "$tmp/summary" "$tmp/scores" > "$out" && mv -f "$out" "$log" || fail "Speichern fehlgeschlagen."
out=
exec 8>&-
cat "$tmp/summary"
echo "games/RiscPC/Speed58.log"
sleep 20
