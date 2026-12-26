# RiscPC v0.0.79 · StrongARM und ZERO G

## Erster Durchlauf

Vorausgesetzt sind der DE10-Nano mit eingerichtetem RiscPC, das Skript
RiscPC_Stop, die englische RISCOS.ROM 3.70 und HD4-46.hdf (128 MiB,
UniBoot 0.26 und bekanntes VGA-Profil) in games/RiscPC. Bitte mindestens
160 MiB auf der SD-Karte freihalten.

1. Alte Logs sichern, RISC OS herunterfahren, im OSD **Stop desktop**
   wählen, **Scripts → RiscPC_Stop** ausführen und ins Hauptmenü wechseln.
2. **RiscPC-v0.0.79-RMA79.zip** nach /media/fat/ entpacken. Source79.zip
   bleibt geschlossen. Die mitgelieferte RiscPC.rbf ist bytegleich zur
   76er und bleibt in games/RiscPC/Compare79. Compare78 und _Computer
   bleiben unberührt.
3. **Scripts → RiscPC_RMA79** starten. Source auf Auto lassen.
   Die Skripte richten AddToRMA mit 132 KiB in einer gesperrten
   Arbeitskopie der Platte ein. **Änderungen an dieser Arbeitskopie
   verfallen beim Beenden.**
4. Den 800 × 600-Desktop **drei Minuten** ohne Eingaben stehen lassen.
   ZERO G direkt starten. Die Demo wählt selbst 320 × 480 mit 16 Bit.
   Den weißen Balken abwarten. Auf Farbverläufe, Bewegung, Ton und das
   Ende achten. Nach Rückkehr zum Desktop noch zehn Sekunden warten.
   Wie in Schritt 1 herunterfahren und stoppen.
5. **RiscPC_Result79** liest das aktuelle RiscPC.log. Vor dem nächsten
   Start games/RiscPC/Compare79/RMA79.log sichern. Bei geteilten Logs
   auch games/RiscPC/RiscPC.prev.log aufheben.

## Vergleich und Diagnose

| Skript | Desktop | Einsatz |
| --- | --- | --- |
| RiscPC_RMA79 | 800 × 600 | Hauptmessung mit cpu79 |
| RiscPC_Profile79 | 800 × 600 | Diagnose mit Instrumentierung |
| RiscPC_Control79 | 800 × 600 | JIT, Verkettung und Zeitsteuerung der 78er |
| RiscPC_VGA79 | 640 × 480 | cpu79 für den VGA-Vergleich |

Für **Profile79** eine Minute am Desktop warten. Dann ZERO G wie oben
durchlaufen lassen und Profile79.log sichern. Die Zusatzmessung kostet
Rechenzeit. Geschwindigkeiten nur mit RMA79 und gleicher Szene vergleichen.
Control79 dient bei Auffälligkeiten als Gegenprobe mit demselben Startskript.
Alle Profile erlauben beide Linux-Kerne.

## Was die Messwerte bedeuten

- Für den Desktop zählen vollständige ruhige 30-Sekunden-Fenster nach
  der Startphase. Die 40 MIPS sind ein Ziel für die echte Hardware.
- Paths79 zählt bei der Übersetzung erzeugte Pfade. Nur Profile79
  zählt mit Meter79 die tatsächlich in geschlossenen Schleifen ausgeführten
  Gastbefehle (words), Eintritte, Durchläufe und Rückfälle. Jeweils nur
  Zeilen mit valid=1 auswerten. Das kurze Fenster ab dem ersten Tonsignal
  liegt innerhalb der gesamten Stream-Messung.
- Die Messung Scene78 läuft 20 Sekunden ab dem ersten Tonsignal. Cadence79
  erfasst darin ausgelassene Uhrabfragen und zusätzliche Nachholvorgänge.
  Die Zahl der Aufrufe allein verrät noch keine eingesparte Rechenzeit.
- Bei ZERO G die Bildwechsel ab Tonsignal, die PCM-Lücken und den
  Höreindruck vergleichen. Die 60 Hz beschreiben die Videoausgabe.
