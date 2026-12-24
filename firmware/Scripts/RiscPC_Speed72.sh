#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Compare equal guest workloads with both v72 policies for stream, stores and pixels.
set -eu
umask 077
export LC_ALL=C
dir=/media/fat/games/RiscPC
log=$dir/Speed72.log
ctl=/tmp/riscpc48-menu.fifo
live=/tmp/icebird-live.lock

fail() {
    echo "Speed72: $*"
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

tmp=$(mktemp -d /tmp/rpc-speed72.XXXXXX) || fail "Kein Platz in /tmp."
out=
jobs="dispatch transition handoff status tails poll frames hops conflict stream stores pixels"
programs="stream72d stores72d pixels72d"
for workload in $jobs; do
    for v in 64 65 66 67 68 69 70 71 72; do programs="$programs $workload$v"; done
done
cleanup() {
    for name in $programs; do rm -f "$tmp/$name"; done
    rm -f "$tmp/run" "$tmp/scores" "$tmp/summary"
    rmdir "$tmp"
    if [ -n "$out" ]; then rm -f "$out"; fi
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
[ ! -L "$dir/Speed72" ] && [ ! -L "$log" ] || fail "Ungueltiger Pfad."
[ ! -e "$log" ] || [ -f "$log" ] || fail "Speed72.log ist keine Datei."
for name in $programs; do
    file=$dir/Speed72/$name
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
        stream) label=Ton+Grafik ;;
        stores) label=Schreiben ;;
        pixels) label=Bildspeicher ;;
    esac
    order="64 65 66 67 68 69 70 71 72 72 71 70 69 68 67 66 65 64"
    if [ "$workload" = stream ] || [ "$workload" = stores ] || [ "$workload" = pixels ]; then
        order="64 65 66 67 68 69 70 71 72d 72 72 72d 71 70 69 68 67 66 65 64"
    fi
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
                if (workload=="stream" && $0!="PASS: 1600 paired stream windows, signed mix, aliased code page, VRAM and masked IRQ") bad=1
                if (workload=="stores" && $0!="PASS: 1024 paired store windows, STR and STRB, remaps, aliases and masked IRQ") bad=1
                if (workload=="pixels" && $0!="PASS: 1024 paired pixel windows, LDRSH, VRAM mirrors, dirty maps, pitch and masked IRQ") bad=1
                if (workload=="handoff" && $0!="PASS: 576 paired handoff windows, live SWI/ADD aliases, predication, USR26/32 and SVC returns") bad=1
            }
            /^Stream JIT / && workload=="stream" {
                if (++stats!=1 || NF!=6 || $3!~/^guards=[0-9]+$/ || $4!~/^empty=[0-9]+$/ ||
                    $5!~/^revoked=[0-9]+$/ || $6!="ring_stores=161000") bad=1
                info=$0
            }
            /^Stores JIT / && workload=="stores" {
                if (++stats!=1 || NF!=5 || $3!~/^guards=[0-9]+$/ || $4!~/^empty=[0-9]+$/ ||
                    $5!="writes=420000") bad=1
                info=$0
            }
            /^Pixels JIT / && workload=="pixels" {
                if (++stats!=1 || NF!=5 || $3!~/^guards=[0-9]+$/ || $4!~/^empty=[0-9]+$/ ||
                    $5!="writes=720000") bad=1
                info=$0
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
                if (workload=="stream" && (stats!=1 || NF!=6 || $5!="steps=4600000" || $6!="digest=4d2b147b")) bad=1
                if (workload=="stores" && (stats!=1 || NF!=6 || $5!="steps=4800000" || $6!="digest=3e6e4f61")) bad=1
                if (workload=="pixels" && (stats!=1 || NF!=6 || $5!="steps=4800000" || $6!="digest=7cc39b42")) bad=1
                rate=substr($3,6)+0
                native=substr($4,8)+0
                line=$0
            }
            END {
                if (bad || runs!=1 || rate<=0 || (native<=0 && workload!="poll") || native>100) exit 1
                if (info) print version, info
                print version, line
            }' "$tmp/run" >> "$tmp/scores" || fail "$name Messung ungueltig."
    done
done

# Equal guest instruction counts within each workload. Combine their
# elapsed times separately using the reciprocals of the reported rates.
awk '
    function row(key, label, a, b, c, d, e, f, g, h, k) {
        if (n[key,64]!=2 || n[key,65]!=2 || n[key,66]!=2 || n[key,67]!=2 || n[key,68]!=2 || n[key,69]!=2 || n[key,70]!=2 || n[key,71]!=2 || n[key,72]!=2) exit 1
        a=2/time[key,64]; b=2/time[key,65]; c=2/time[key,66]; d=2/time[key,67]; e=2/time[key,68]; f=2/time[key,69]; g=2/time[key,70]; h=2/time[key,71]; k=2/time[key,72]
        printf "%-11s %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f %6.2f %+7.2f%%\n",label,a,b,c,d,e,f,g,h,k,100*(k/h-1)
    }
    $2=="Synthetic" { time[$3,$1]+=1/(substr($4,6)+0); n[$3,$1]++ }
    END {
        print "MIPS           v64    v65    v66    v67    v68    v69    v70    v71    v72    vs 71"
        row("dispatch", "Spruenge")
        row("transition", "JIT-Wechsel")
        row("handoff", "SWI-Return")
        row("status", "Status")
        row("tails", "Teilbloecke")
        row("poll", "Boot-Timer")
        row("frames", "Register")
        row("hops", "Bankwechsel")
        row("conflict", "Lesecache")
        row("stream", "Ton+Grafik")
        row("stores", "Schreiben")
        row("pixels", "Bildspeicher")
        if (n["stream","72d"]!=2 || n["stores","72d"]!=2 || n["pixels","72d"]!=2) exit 1
        c=2/time["stream","72d"]
        printf "Ton+Grafik mit Desktop-Profil  %.2f MIPS\n",c
        printf "Stream-Profil gg. Desktop  %+.2f%%\n",100*(2/time["stream",72]/c-1)
        c=2/time["stores","72d"]
        printf "Schreiben mit Desktop-Profil  %.2f MIPS\n",c
        printf "Schreibtest Stream gg. Desktop  %+.2f%%\n",100*(2/time["stores",72]/c-1)
        c=2/time["pixels","72d"]
        printf "Bildspeicher mit Desktop-Profil  %.2f MIPS\n",c
        printf "Bildspeicher Stream gg. Desktop  %+.2f%%\n",100*(2/time["pixels",72]/c-1)
        print "Boot-Timer misst nur die Warteschleife."
        print "Desktop separat mit RiscPC_Result messen."
    }' "$tmp/scores" > "$tmp/summary" || fail "Auswertung fehlgeschlagen."
out=$(mktemp "$dir/.speed72.XXXXXX") || fail "Log nicht schreibbar."
cat "$tmp/summary" "$tmp/scores" > "$out" && mv -f "$out" "$log" || fail "Speichern fehlgeschlagen."
out=
exec 8>&-
cat "$tmp/summary"
echo "games/RiscPC/Speed72.log"
sleep 20
