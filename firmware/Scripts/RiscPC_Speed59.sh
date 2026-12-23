#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Paired dispatch, JIT transition and SWI return workloads, no ROM or guest disc.
set -eu
umask 077
export LC_ALL=C
dir=/media/fat/games/RiscPC
log=$dir/Speed59.log
ctl=/tmp/riscpc48-menu.fifo
live=/tmp/icebird-live.lock

fail() {
    echo "Speed59: $*"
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

tmp=$(mktemp -d /tmp/rpc-speed59.XXXXXX) || fail "Kein Platz in /tmp."
out=
cleanup() {
    rm -f "$tmp/dispatch58" "$tmp/dispatch59" "$tmp/transition58" "$tmp/transition59" \
          "$tmp/handoff58" "$tmp/handoff59" "$tmp/run" "$tmp/scores" "$tmp/summary"
    rmdir "$tmp"
    if [ -n "$out" ]; then rm -f "$out"; fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
[ ! -L "$dir/Speed59" ] && [ ! -L "$log" ] || fail "Ungueltiger Pfad."
[ ! -e "$log" ] || [ -f "$log" ] || fail "Speed59.log ist keine Datei."
for name in dispatch58 dispatch59 transition58 transition59 handoff58 handoff59; do
    file=$dir/Speed59/$name
    [ -f "$file" ] && [ ! -L "$file" ] && [ -s "$file" ] || fail "$name fehlt."
    cp "$file" "$tmp/$name" && chmod +x "$tmp/$name" || fail "Kopieren fehlgeschlagen."
done

echo "RiscPC - synthetischer CPU-Vergleich"
for workload in dispatch transition handoff; do
    case "$workload" in
        dispatch) label=Spruenge ;;
        transition) label=JIT-Wechsel ;;
        handoff) label=SWI-Return ;;
    esac
    echo "$label - v58, v59, v59, v58 ..."
    for version in 58 59 59 58; do
        name=$workload$version
        "$tmp/$name" --bench > "$tmp/run" 2>&1 || fail "$name Selbsttest fehlgeschlagen."
        # Require the paired reference check and one valid timed run. The
        # binaries also check the guest register state and memory internally.
        awk -v version="$version" -v workload="$workload" '
            /^PASS:/ {
                if (++passes != 1) bad=1
                if (workload=="dispatch" && $0 !~ /^PASS: 1024 paired dispatch windows, calls=290 rings=9296 links=[1-9][0-9]*$/) bad=1
                if (workload=="transition" && $0!="PASS: 1024 paired transition windows") bad=1
                if (workload=="handoff" && $0!="PASS: 576 paired handoff windows, live SWI/ADD aliases, predication, USR26/32 and SVC returns") bad=1
            }
            /^Synthetic / {
                if (++runs != 1 || passes != 1 || $2!=workload ||
                    $3 !~ /^MIPS=[0-9]+[.][0-9][0-9]$/ || $4 !~ /^native=[0-9]+[.][0-9]%$/) bad=1
                if (workload=="dispatch" && (NF!=7 || $5 !~ /^links=[1-9][0-9]*$/ ||
                    $6!="pc=03802408" || $7!="r1=c9f69f6b")) bad=1
                if (workload=="transition" && (NF!=6 || $5!="steps=5000000" || $6!="digest=03358836")) bad=1
                if (workload=="handoff" && (NF!=6 || $5!="steps=3600000" || $6!="calls=400000")) bad=1
                rate=substr($3,6)+0
                native=substr($4,8)+0
                line=$0
            }
            END {
                if (bad || runs!=1 || rate<=0 || native<=0 || native>100) exit 1
                print version, line
            }' "$tmp/run" >> "$tmp/scores" || fail "$name Messung ungueltig."
    done
done

# Equal guest instruction counts within each workload. Combine their
# elapsed times separately using the reciprocals of the reported rates.
awk '
    function row(key, label, a, b) {
        if (n[key,58]!=2 || n[key,59]!=2) exit 1
        a=2/time[key,58]; b=2/time[key,59]
        printf "%-11s %7.2f %7.2f  %+.2f%%\n", label, a, b, 100*(b/a-1)
    }
    { time[$3,$1]+=1/(substr($4,6)+0); n[$3,$1]++ }
    END {
        print "MIPS         v0.0.58 v0.0.59  Aenderung"
        row("dispatch", "Spruenge")
        row("transition", "JIT-Wechsel")
        row("handoff", "SWI-Return")
        print "Desktop separat mit RiscPC_Result messen."
    }' "$tmp/scores" > "$tmp/summary" || fail "Auswertung fehlgeschlagen."
out=$(mktemp "$dir/.speed59.XXXXXX") || fail "Log nicht schreibbar."
cat "$tmp/summary" "$tmp/scores" > "$out" && mv -f "$out" "$log" || fail "Speichern fehlgeschlagen."
out=
exec 8>&-
cat "$tmp/summary"
echo "games/RiscPC/Speed59.log"
sleep 20
