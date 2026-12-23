#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Paired dispatch, transition, SWI, status, short-slice, timer, frame and hop workloads, no ROM or guest disc.
set -eu
umask 077
export LC_ALL=C
dir=/media/fat/games/RiscPC
log=$dir/Speed65.log
ctl=/tmp/riscpc48-menu.fifo
live=/tmp/icebird-live.lock

fail() {
    echo "Speed65: $*"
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

tmp=$(mktemp -d /tmp/rpc-speed65.XXXXXX) || fail "Kein Platz in /tmp."
out=
cleanup() {
    rm -f "$tmp/dispatch64" "$tmp/dispatch65" "$tmp/transition64" "$tmp/transition65" \
          "$tmp/handoff64" "$tmp/handoff65" "$tmp/status64" "$tmp/status65" "$tmp/tails64" "$tmp/tails65" "$tmp/poll64" "$tmp/poll65" "$tmp/frames64" "$tmp/frames65" "$tmp/hops64" "$tmp/hops65" "$tmp/run" "$tmp/scores" "$tmp/summary"
    rmdir "$tmp"
    if [ -n "$out" ]; then rm -f "$out"; fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
[ ! -L "$dir/Speed65" ] && [ ! -L "$log" ] || fail "Ungueltiger Pfad."
[ ! -e "$log" ] || [ -f "$log" ] || fail "Speed65.log ist keine Datei."
for name in dispatch64 dispatch65 transition64 transition65 handoff64 handoff65 status64 status65 tails64 tails65 poll64 poll65 frames64 frames65 hops64 hops65; do
    file=$dir/Speed65/$name
    [ -f "$file" ] && [ ! -L "$file" ] && [ -s "$file" ] || fail "$name fehlt."
    cp "$file" "$tmp/$name" && chmod +x "$tmp/$name" || fail "Kopieren fehlgeschlagen."
done

echo "RiscPC - synthetischer CPU-Vergleich"
for workload in dispatch transition handoff status tails poll frames hops; do
    case "$workload" in
        dispatch) label=Spruenge ;;
        transition) label=JIT-Wechsel ;;
        handoff) label=SWI-Return ;;
        status) label=Status ;;
        tails) label=Teilbloecke ;;
        poll) label=Boot-Timer ;;
        frames) label=Register ;;
        hops) label=Bankwechsel ;;
    esac
    echo "$label - v64, v65, v65, v64 ..."
    for version in 64 65 65 64; do
        name=$workload$version
        "$tmp/$name" --bench > "$tmp/run" 2>&1 || fail "$name Selbsttest fehlgeschlagen."
        # Require the paired reference check and one valid timed run. The
        # binaries also check the guest register state and memory internally.
        awk -v version="$version" -v workload="$workload" '
            /^PASS:/ {
                if (++passes != 1) bad=1
                if (workload=="dispatch" && $0 !~ /^PASS: 1024 paired dispatch windows, calls=290 rings=9296 links=[1-9][0-9]*$/) bad=1
                if (workload=="transition" && $0!="PASS: 1024 paired transition windows") bad=1
                if (workload=="status" && $0!="PASS: 1710 paired PSR windows, 26/32, status masks, comparisons, SVC/IRQ and live stores") bad=1
                if (workload=="tails" && $0!="PASS: 24000 paired tail windows, 8/16/24 step endings, flags and live data") bad=1
                if (workload=="poll" && $0!="PASS: 6000 paired boot timer windows, latch, byte, flags and branch") bad=1
                if (workload=="frames" && $0!="PASS: 6435 paired frame windows, user banks, aliases, PC, writeback and grant edges") bad=1
                if (workload=="hops" && $0!="PASS: 600 paired hop windows, RAM links, aliases and banked returns") bad=1
                if (workload=="handoff" && $0!="PASS: 576 paired handoff windows, live SWI/ADD aliases, predication, USR26/32 and SVC returns") bad=1
            }
            /^Synthetic / {
                if (++runs != 1 || passes != 1 || $2!=workload ||
                    $3 !~ /^MIPS=[0-9]+[.][0-9][0-9]$/ || $4 !~ /^native=[0-9]+[.][0-9]%$/) bad=1
                if (workload=="dispatch" && (NF!=7 || $5 !~ /^links=[1-9][0-9]*$/ ||
                    $6!="pc=03802408" || $7!="r1=c9f69f6b")) bad=1
                if (workload=="transition" && (NF!=6 || $5!="steps=5000000" || $6!="digest=03358836")) bad=1
                if (workload=="handoff" && (NF!=6 || $5!="steps=3600000" || $6!="calls=400000")) bad=1
                if (workload=="status" && (NF!=6 || $5!="steps=3800000" || $6!="laps=200000")) bad=1
                if (workload=="tails" && (NF!=6 || $5!="steps=4800000" || $6!="digest=c2d828b8")) bad=1
                if (workload=="poll" && (NF!=7 || $5!="steps=1200000" || $6!="digest=37069b82" ||
                    $7!="repeated=1056008")) bad=1
                if (workload=="frames" && (NF!=6 || $5!="steps=5200000" || $6!="digest=5f7189ed")) bad=1
                if (workload=="hops" && (NF!=6 || $5!="steps=4500000" || $6!="digest=b30a7e81")) bad=1
                rate=substr($3,6)+0
                native=substr($4,8)+0
                line=$0
            }
            END {
                if (bad || runs!=1 || rate<=0 || (native<=0 && workload!="poll") || native>100) exit 1
                print version, line
            }' "$tmp/run" >> "$tmp/scores" || fail "$name Messung ungueltig."
    done
done

# Equal guest instruction counts within each workload. Combine their
# elapsed times separately using the reciprocals of the reported rates.
awk '
    function row(key, label, a, b) {
        if (n[key,64]!=2 || n[key,65]!=2) exit 1
        a=2/time[key,64]; b=2/time[key,65]
        printf "%-11s %7.2f %7.2f  %+.2f%%\n", label, a, b, 100*(b/a-1)
    }
    { time[$3,$1]+=1/(substr($4,6)+0); n[$3,$1]++ }
    END {
        print "MIPS         v0.0.64 v0.0.65  Aenderung"
        row("dispatch", "Spruenge")
        row("transition", "JIT-Wechsel")
        row("handoff", "SWI-Return")
        row("status", "Status")
        row("tails", "Teilbloecke")
        row("poll", "Boot-Timer")
        row("frames", "Register")
        row("hops", "Bankwechsel")
        print "Boot-Timer misst nur die Warteschleife."
        print "Desktop separat mit RiscPC_Result messen."
    }' "$tmp/scores" > "$tmp/summary" || fail "Auswertung fehlgeschlagen."
out=$(mktemp "$dir/.speed65.XXXXXX") || fail "Log nicht schreibbar."
cat "$tmp/summary" "$tmp/scores" > "$out" && mv -f "$out" "$log" || fail "Speichern fehlgeschlagen."
out=
exec 8>&-
cat "$tmp/summary"
echo "games/RiscPC/Speed65.log"
sleep 20
