# RiscPC v0.0.78 · StrongARM und ZERO G

## Erster Durchlauf

Vorausgesetzt sind der DE10-Nano mit eingerichtetem RiscPC, das Skript
RiscPC_Stop, die englische RISCOS.ROM 3.70 und HD4-46.hdf (128 MiB,
UniBoot 0.26 und bekanntes VGA-Profil) in games/RiscPC. Bitte mindestens
160 MiB auf der SD-Karte freihalten.

1. Alte Logs sichern, RISC OS herunterfahren, im OSD **Stop desktop**
   wählen, **Scripts → RiscPC_Stop** ausführen und ins Hauptmenü wechseln.
2. **RiscPC-v0.0.78-RMA78.zip** nach /media/fat/ entpacken. Source78.zip
   bleibt geschlossen. Die mitgelieferte RiscPC.rbf ist bytegleich zur
   76er und bleibt in games/RiscPC/Compare78. Compare77 und _Computer
   bleiben unberührt.
3. **Scripts → RiscPC_RMA78** starten. Source auf Auto lassen.
   Die Skripte richten AddToRMA mit 132 KiB in einer gesperrten
   Arbeitskopie der Platte ein. **Änderungen an dieser Arbeitskopie
   verfallen beim Beenden.**
4. Den 800 × 600-Desktop neun Minuten ohne Eingaben stehen lassen.
   ZERO G direkt starten. Die Demo wählt selbst 320 × 480 mit 16 Bit.
   Den weißen Balken abwarten. Auf Farbverläufe, Bewegung, Ton und das
   Ende achten. Nach Rückkehr zum Desktop noch zehn Sekunden warten.
   Wie in Schritt 1 herunterfahren und stoppen.
5. **RiscPC_Result78** liest das aktuelle RiscPC.log. Vor dem nächsten
   Start games/RiscPC/Compare78/RMA78.log sichern. Bei geteilten Logs
   auch games/RiscPC/RiscPC.prev.log aufheben.

## Vergleich und Diagnose

| Skript | Desktop | Einsatz |
| --- | --- | --- |
| RiscPC_RMA78 | 800 × 600 | Hauptmessung mit cpu78 |
| RiscPC_Profile78 | 800 × 600 | cpu78 mit zusätzlicher Messung bei ZERO G |
| RiscPC_Control78 | 800 × 600 | ctrl78 mit 77er-JIT und 77er-VRAM-Zugriffen |
| RiscPC_VGA78 | 640 × 480 | cpu78 für den VGA-Vergleich |

Für **Profile78** direkt nach dem Booten ZERO G starten und die Demo
durchlaufen lassen. Ein eigener Abtaster misst ab dem ersten Tonsignal
20 Sekunden in der VIDC20-Ausgabe. Anschließend wie oben stoppen und
Profile78.log sowie das aktuelle RiscPC.log vor dem nächsten Start sichern.
Bei einer unterbrochenen Messung oder zu wenigen Stichproben bleibt
usable=0. Diagnosezeiten getrennt von der Hauptmessung auswerten.

**Control78** ist bei Rückschritten sinnvoll. Für einen direkten Vergleich
denselben Ablauf wie bei RMA78 verwenden. Der ursprüngliche RMA77-Test
bleibt separat startbar. Alle Profile erlauben Linux beide CPU-Kerne.
Affinity77 zeigt die tatsächlich erlaubte Maske und das gewählte Profil.

## Auswertung

- Das Ziel sind 40 Millionen emulierte Gastbefehle pro Sekunde auf dem
  ruhigen Desktop. Mehrere vollständige 30-Sekunden-Fenster auswerten.
  Spitzen während des Starts und QEMU-Zeiten separat behandeln.
- JIT78 tier=1 kennzeichnet den neuen Übersetzer. Die Zähler loops, loads
  und branches messen kumulativ erzeugte Schleifen, die Teilmenge mit
  Lesezugriff und bearbeitete Sprünge. Eine Schleife kann häufig laufen.
  Die Zähler allein geben daher keinen Geschwindigkeitsgewinn an.
- Bei ZERO G nur denselben Abschnitt ab Tonsignal vergleichen. Motion75
  erfasst geänderte und wiederholte Bilder. Die Ausgabefrequenz von 60 Hz
  lässt keinen direkten Schluss auf die Bewegung der Animation zu.
  PCM-Lücken und den Höreindruck getrennt festhalten.
- Scene78 weist die Stichproben für übersetzten Code, Speicherprüfungen,
  Blockwechsel, Interpreter und Host aus. Die Unterteilung der Hostzeit
  gehört zum selben Messfenster.
