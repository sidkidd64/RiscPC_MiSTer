#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Compare equal guest workloads with an additional cache-only control.
set -eu
umask 077
export LC_ALL=C
dir=/media/fat/games/RiscPC
log=$dir/Speed66.log
ctl=/tmp/riscpc48-menu.fifo
live=/tmp/icebird-live.lock

fail() {
    echo "Speed66: $*"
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

tmp=$(mktemp -d /tmp/rpc-speed66.XXXXXX) || fail "Kein Platz in /tmp."
out=
jobs="dispatch transition handoff status tails poll frames hops conflict"
programs=conflict66c
for workload in $jobs; do
    for v in 64 65 66; do programs="$programs $workload$v"; done
done
cleanup() {
    for name in $programs; do rm -f "$tmp/$name"; done
    rm -f "$tmp/run" "$tmp/scores" "$tmp/summary"
    rmdir "$tmp"
    if [ -n "$out" ]; then rm -f "$out"; fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
[ ! -L "$dir/Speed66" ] && [ ! -L "$log" ] || fail "Ungueltiger Pfad."
[ ! -e "$log" ] || [ -f "$log" ] || fail "Speed66.log ist keine Datei."
for name in $programs; do
    file=$dir/Speed66/$name
    [ -f "$file" ] && [ ! -L "$file" ] && [ -s "$file" ] || fail "$name fehlt."
    cp "$file" "$tmp/$name" && chmod +x "$tmp/$name" || fail "Kopieren fehlgeschlagen."
done

echo "RiscPC - synthetischer CPU-Vergleich"
for workload in $jobs; do
    case "$workload" in
        dispatch) label=Spruenge ;;
        transition) label=JIT-Wechsel ;;
        handoff) label=SWI-Return ;;
        status) label=Status ;;
        tails) label=Teilbloecke ;;
        poll) label=Boot-Timer ;;
        frames) label=Register ;;
        hops) label=Bankwechsel ;;
        conflict) label=Lesecache ;;
    esac
    order="64 65 66 66 65 64"
    if [ "$workload" = conflict ]; then order="64 65 66c 66 66 66c 65 64"; fi
    echo "$label - $order ..."
    for version in $order; do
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
                if (workload=="conflict" && $0!="PASS: 1216 paired conflict windows, MMU aliases, remaps, permissions and held IRQ") bad=1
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
                if (workload=="conflict" && (NF!=6 || $5!="steps=4560000" || $6!="digest=14760529")) bad=1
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
    function row(key, label, a, b, c) {
        if (n[key,64]!=2 || n[key,65]!=2 || n[key,66]!=2) exit 1
        a=2/time[key,64]; b=2/time[key,65]; c=2/time[key,66]
        printf "%-11s %7.2f %7.2f %7.2f  %+7.2f%% %+7.2f%%\n",label,a,b,c,100*(c/a-1),100*(c/b-1)
    }
    { time[$3,$1]+=1/(substr($4,6)+0); n[$3,$1]++ }
    END {
        print "MIPS            v64     v65     v66     vs 64    vs 65"
        row("dispatch", "Spruenge")
        row("transition", "JIT-Wechsel")
        row("handoff", "SWI-Return")
        row("status", "Status")
        row("tails", "Teilbloecke")
        row("poll", "Boot-Timer")
        row("frames", "Register")
        row("hops", "Bankwechsel")
        row("conflict", "Lesecache")
        if (n["conflict","66c"]!=2) exit 1
        c=2/time["conflict","66c"]
        printf "Lesecache ohne JIT-Zugriff auf Weg 2  %.2f MIPS\n",c
        printf "Cache gg. 65  %+.2f%%  JIT gg. Cache  %+.2f%%\n",100*(c*time["conflict",65]/2-1),100*(2/time["conflict",66]/c-1)
        print "Boot-Timer misst nur die Warteschleife."
        print "Desktop separat mit RiscPC_Result messen."
    }' "$tmp/scores" > "$tmp/summary" || fail "Auswertung fehlgeschlagen."
out=$(mktemp "$dir/.speed66.XXXXXX") || fail "Log nicht schreibbar."
cat "$tmp/summary" "$tmp/scores" > "$out" && mv -f "$out" "$log" || fail "Speichern fehlgeschlagen."
out=
exec 8>&-
cat "$tmp/summary"
echo "games/RiscPC/Speed66.log"
sleep 20
