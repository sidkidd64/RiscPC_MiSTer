#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# RiscPC v0.0.81. Read the current log without launching a core.
log=/media/fat/games/RiscPC/RiscPC.log
if [ -f "$log" ] && [ -r "$log" ]; then
    awk '
    BEGIN {
        label["jit_grant"]="JIT-Speicherpruefungen"
        label["jit_body"]="Uebriger JIT-Code"
        label["chain"]="Blockverkettung"
        label["dispatch"]="JIT-Ein-/Ausstieg"
        label["decoded"]="Dekodierte Befehle"
        label["compile"]="Blockuebersetzung"
        label["cpu_other"]="Sonstige CPU-Arbeit"
        label["host"]="Ausserhalb der CPU"
    }
    # The supervisor writes this once just before exec of the guest.
    /^Affinity77 / {
        pending = ""
        if (NF==5 && $2~/^requested=(0|0,1)$/ && $3~/^effective=(0|1|0,1|unknown)$/ &&
            $4~/^fallback=[01]$/ && $5~/^profile=((Pin|RMA|VGA|Control)77|(Profile|RMA|VGA|Control)(7[89]|8[01]))$/) {
            pending=substr($5,9) "  CPU " substr($3,11) ($4=="fallback=1" ? " (Fallback)" : "")
            version="v0.0." substr($5,length($5)-1)
        }
    }
    /^RiscPC v[0-9.]+[a-z]? .*RPCEmu / {
        target20 = ($2=="v0.0.74" || $2=="v0.0.75" || $2=="v0.0.76" || $2=="v0.0.77")
        v79 = ($2=="v0.0.79")
        v80 = ($2=="v0.0.80")
        v81 = ($2=="v0.0.81")
        latest = (v79 || v80 || v81)
        target40 = ($2=="v0.0.78" || latest)
        affinity = $2==version ? pending : ""
        pending = ""
        ticks = tickets = peak = checks = 0
        model = $2 " " $5
        for (i=6; i<=NF; i++)
            if ($i=="RAM" && $(i-1)=="MiB") model=model " " $(i-2) " MiB"
        line = mean = quiet = older = raster = ""
        ended = reached = reached16 = reached19 = reached20 = reached40 = all_steps = all_ms = 0
        auto71 = ready = rma = rewatch = ""
        found = total = elapsed = 0
        motion_ms = changes = repeats = spans = lead = span = 0
        stream = sessions = gaps = before = invalid = 0
        for (j=0; j<3; j++) instructions[j] = duration[j] = 0
        profile = boot = transport = scene = engine = ""
        if (affinity ~ /^Profile(7[89]|8[01]) /) scene="Demo-Profil ausstehend oder nicht verfuegbar."
        samples = 0
    }
    /^JIT81 active=/ && v81 && affinity {
        engine = "JIT-Profil unklar."
        if (NF==2 && $2=="active=1" && affinity !~ /^Control81 /)
            engine = "JIT81 aktiv."
        if (NF==2 && $2=="active=0" && affinity ~ /^Control81 /)
            engine = "80er-Kontrolle aktiv."
    }
    /^JIT80 active=/ && v80 && affinity {
        engine = "JIT-Profil unklar."
        if (NF==2 && $2=="active=1" && affinity !~ /^Control80 /)
            engine = "JIT80 aktiv."
        if (NF==2 && $2=="active=0" && affinity ~ /^Control80 /)
            engine = "79er-Kontrolle aktiv."
    }
    /^JIT79 active=/ && v79 && affinity {
        engine = "JIT-Profil unklar."
        if (NF==2 && $2=="active=1" && affinity !~ /^Control79 /)
            engine = "JIT79 aktiv."
        if (NF==2 && $2=="active=0" && affinity ~ /^Control79 /)
            engine = "78er-Kontrolle aktiv."
    }
    /^Scene78 profile / && target40 {
        scene="Demo-Profil unvollstaendig."
        if (NF==7 && $3~/^ms=[0-9]+$/ && substr($3,4)+0>=20000 &&
            $4~/^samples=[0-9]+$/ && substr($4,9)+0>=100 && $5=="complete=1" &&
            $6=="usable=1" && $7~/^gaps=[0-9]+$/)
            scene=sprintf("Demo-Profil ab Tonstart  %.2f s  %d Stichproben",
                          substr($3,4)/1000,substr($4,9))
    }
    /^HDMI VIDC20 320x480 16bpp / || /^Live .* screen=320x480\/16 / {
        if ($0 ~ / output=vidc16(-640x480)?( |$)/) transport="VIDC20 im FPGA"
        if ($0 ~ / output=scaled(-640x480)?( |$)/) transport="RGB332"
    }
    /^Motion75 / && stream && NF==7 && $2~/^ms=[0-9]+$/ &&
        $3~/^first=[0-9]+$/ && $4~/^changed=[0-9]+$/ && $5~/^repeat=[0-9]+$/ &&
        $6~/^peak_ms=[0-9]+$/ && $7=="phase=play" {
        motion_ms+=substr($2,4)
        changes+=substr($4,9)
        repeats+=substr($5,8)
    }
    /^Sound75 signal=1 / && stream && NF==5 && $3~/^lead_ms=[0-9]+$/ &&
        $4~/^span_ms=[0-9]+$/ && $5~/^tail_ms=[0-9]+$/ {
        lead+=substr($3,9)
        span+=substr($4,9)
        spans++
    }
    /^Scale74 / && NF==9 && $2~/^hz=(50|60)$/ && $3~/^full=[0-9]+$/ &&
        $4~/^partial=[0-9]+$/ && $5~/^skip=[0-9]+$/ && $7~/^avg_us=[0-9]+[.][0-9]+$/ &&
        $8~/^max_us=[0-9]+$/ && $9~/^pcm_checks=[0-9]+$/ {
        hz = substr($2,4)+0
        n = substr($3,6)+substr($4,9)+substr($5,6)
        ticks += n*substr($7,8)
        tickets += n
        if (substr($8,8)+0>peak) peak=substr($8,8)+0
        checks += substr($9,12)
    }
    /^Boot timing / {
        if (NF==7 && $3~/^first_poll_ms=[0-9]+$/ && $4~/^ready_ms=[0-9]+$/ &&
            $5~/^steps=[0-9]+$/ && $6~/^timer_laps=[0-9]+$/ && $7~/^timer_steps=[0-9]+$/ &&
            substr($4,10)+0 >= substr($3,15)+0 && substr($7,13)+0 == 4*substr($6,12))
            boot=sprintf("Bis Wimp %.2f s  Eingabe ab %.2f s",substr($3,15)/1000,substr($4,10)/1000)
    }
    /^CPU profile ms=/ {
        samples = 0
        profile = "Kein ruhiges CPU-Profil."
        if (NF==8 && $3~/^ms=[0-9]+$/ && substr($3,4)+0>=20000 &&
            $4~/^samples=[0-9]+$/ && $5=="polls=0" && $6=="input=0" &&
            $7=="complete=1" && $8=="quiet=1") samples=substr($4,9)+0
    }
    /^CPU samples / && samples>=100 {
        sum = 0
        first = second = ""
        valid = (NF==10)
        for (k in label) hits[k] = -1
        for (i=3; i<=NF; i++) {
            if (split($i,pair,"=")!=2 || !(pair[1] in label) ||
                pair[2]!~/^[0-9]+$/ || hits[pair[1]]!=-1) { valid=0; break }
            k=pair[1]
            hits[k]=pair[2]+0
            sum+=hits[k]
            if (!first || hits[k]>hits[first]) { second=first; first=k }
            else if (!second || hits[k]>hits[second]) second=k
        }
        if (valid && sum==samples) {
            profile=sprintf("CPU-Profil (%d Stichproben)\n%s %.1f%%",
                            sum,label[first],100*hits[first]/sum)
            if (hits[second]) profile=profile sprintf("\n%s %.1f%%",label[second],100*hits[second]/sum)
        } else profile="CPU-Profil unvollstaendig."
        samples=0
    }
    /^CPU rewatch / && $7~/^matched=[0-9]+$/ && $8~/^armed=[0-9]+$/ {
        rewatch="Codebloecke erneut beobachtet  " substr($8,7)
    }
    /^Guest diagnostic / && $3~/^marker=(rma_text|rma_generate|font_text|font_generate|postmortem|set_mode)$/ {
        if ($3~/rma/) rma="Hinweis auf RMA-Fehler"
        else if ($3~/font/ && !rma) rma="Hinweis auf Font-Fehler"
    }
    /^RMA auto requested=135168 / { auto71="Auto-RMA angefordert, Rueckkehr offen" }
    /^RMA auto result=ok / { auto71="Auto-RMA  +132 KiB bestaetigt" }
    /^RMA auto result=(error|timeout) / { auto71="Auto-RMA  " substr($3,8) }
    /^RMA utility / && $3=="phase=after" && $4~/^largest=[0-9]+$/ && $5~/^free=[0-9]+$/ {
        ready=sprintf("RMA nach Test  frei %.1f KiB  groesster Block %.1f KiB",substr($5,6)/1024,substr($4,9)/1024)
    }
    /^CPU stream / {
        if (NF!=7 || $3!~/^active=[01]$/ || $4!~/^hz=[0-9]+$/ ||
            $5!~/^ms=[0-9]+$/ || $6!~/^gaps=[0-9]+$/ || $7!~/^steps=[0-9]+$/) {
            invalid=1
            next
        }
        active=substr($3,8)+0
        count=substr($6,6)+0
        if (active==stream) invalid=1
        if (active) {
            sessions++
            before=count
            ended=1
        } else {
            if (count<before) invalid=1
            gaps+=count-before
        }
        stream=active
    }
    /^Desktop series ended / { ended=1 }
    /^HDMI VIDC20 / && found && (($3 "/8")!=raster || $4!="8bpp") { ended=1 }
    /^Desktop window / {
        polls = mips = native = fps = input = ms = steps = screen = ""
        for (i=3; i<=NF; i++) {
            split($i, pair, "=")
            if (pair[1]=="ms") ms=pair[2]
            if (pair[1]=="polls") polls=pair[2]
            if (pair[1]=="steps") steps=pair[2]
            if (pair[1]=="screen") screen=pair[2]
            if (pair[1]=="MIPS") mips=pair[2]
            if (pair[1]=="native") native=pair[2]
            if (pair[1]=="ACK_fps") fps=pair[2]
            if (pair[1]=="input") input=pair[2]
        }
        if (ms ~ /^[0-9]+$/ && ms+0 >= 30000 && steps ~ /^[0-9]+$/ &&
            (screen == "640x480/8" || screen == "800x600/8") && mips ~ /^[0-9]+[.][0-9]+$/ &&
            native ~ /^[0-9]+[.][0-9]+%$/ && fps ~ /^[0-9]+[.][0-9]+$/ && input ~ /^[0-9]+$/) {
            if (raster && screen != raster) { ended=1; next }
            raster=screen
            # No single window can establish the desktop goal. Keep the
            # last complete result from the initial uninterrupted run.
            line = "CPU " mips " MIPS  Nativ " native "\nHDMI ACK/s " fps "  Eingaben " input
            if (input+0 == 0) {
                older = quiet
                quiet = mips " MIPS"
            }
            if (ended) next
            if (fps+0 <= 0 || input+0 != 0 || polls != "0") { ended=1; next }
            j = found % 3
            total += steps - instructions[j]
            elapsed += ms - duration[j]
            instructions[j] = steps
            duration[j] = ms
            found++
            all_steps += steps
            all_ms += ms
            if (steps+0 >= 15000*ms) reached++
            if (steps+0 >= 16000*ms) reached16++
            if (steps+0 >= 19000*ms) reached19++
            if (steps+0 >= 20000*ms) reached20++
            if (steps+0 >= 40000*ms) reached40++
            if (found >= 3) {
                mean = sprintf("%.3f MIPS", total / elapsed / 1000)
                if (target40) goal = (total >= 40000*elapsed ? "40 MIPS im Dreiermittel" : "Unter 40 MIPS im Dreiermittel")
                else if (target20) goal = (total >= 20000*elapsed ? "20 MIPS erreicht" : "Unter 20 MIPS")
                else goal = (total >= 15000*elapsed ? "15 MIPS erreicht" : "Unter 15 MIPS")
            }
        } else ended=1
    }
    END {
        if (latest && !raster) print "RiscPC  Desktop nicht gemessen"
        else print "RiscPC " (raster=="800x600/8" ? "800x600" : "640x480") " 256 Farben"
        if (model) print model
        if (affinity) print affinity
        if (engine) print engine
        if (transport) print "320x480/16  " transport
        if (boot) print boot
        if (mean) {
            print "3 ruhige Fenster im Mittel " mean
            print "Desktop-Ziel  " goal
            if (!target40) {
                print "Fenster ab 15 MIPS  " reached " von " found
                print "Fenster ab 16 MIPS  " reached16 " von " found
                print "Fenster ab 19 MIPS  " reached19 " von " found
            }
            print "Fenster ab 20 MIPS  " reached20 " von " found
            if (target40) print "Fenster ab 40 MIPS  " reached40 " von " found
            printf "Gesamt %.0f s  %.3f MIPS\n", all_ms/1000, all_steps/all_ms/1000
            if (found>=10) {
                if (!target40) {
                    print "15 MIPS in allen Fenstern  " (reached==found ? "Ja" : "Nein")
                    print "16 MIPS in allen Fenstern  " (reached16==found ? "Ja" : "Nein")
                }
                print "20 MIPS in allen Fenstern  " (reached20==found ? "Ja" : "Nein")
                if (target40) print "40 MIPS in allen Fenstern  " (reached40==found ? "Ja" : "Nein")
            } else print "Dauertest ab 10 Fenstern"
        } else print "Noch keine 3 ruhigen Fenster in Folge."
        if (ended && !mean && affinity !~ /^Profile(79|80|81) /) print "Zum Messen neu starten und 3 min warten."
        if (invalid || stream) print "Stream-Messung unvollstaendig."
        else if (sessions) print "Stream-Phasen  " sessions "   PCM-Luecken  " gaps
        if (sessions && !invalid && !stream && spans==sessions) {
            printf "Vorlauf %.2f s  Tonspanne %.2f s\n",lead/1000,span/1000
            if (motion_ms>0)
                printf "320x480/16 nach Tonstart  %.2f Bildaenderungen/s  %d Wiederholungen\n",1000*changes/motion_ms,repeats
        }
        if (tickets) {
            printf "320x480/16  %d Hz  Ausgabe %.2f ms  max %.2f ms\n",hz,ticks/tickets/1000,peak/1000
            print "PCM-Aufrufe bei Bildausgabe  " checks
        }
        if (rewatch) print rewatch
        if (auto71) print auto71
        if (ready) print ready
        if (rma) print rma
        if (profile) print profile
        if (scene) print scene
        if (line) {print "Letztes volles 30s-Fenster"; print line}
        else print "Noch keine 30s-Messung."
        if (quiet) {
            print "Einzelwerte ohne Eingaben (neueste zuerst)"
            print quiet
            if (older) print older
        }
    }' "$log"
else
    echo "RiscPC.log fehlt."
fi
sleep 10
