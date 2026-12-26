# RiscPC v0.0.80 · StrongARM und ZERO G

## Erster Durchlauf

Vorausgesetzt sind der DE10-Nano mit eingerichtetem RiscPC, das Skript
RiscPC_Stop, die englische RISCOS.ROM 3.70 und HD4-46.hdf (128 MiB,
UniBoot 0.26 und bekanntes VGA-Profil) in games/RiscPC. Bitte mindestens
160 MiB auf der SD-Karte freihalten.

1. Alte Logs sichern, RISC OS herunterfahren, im OSD **Stop desktop**
   wählen, **Scripts → RiscPC_Stop** ausführen und ins Hauptmenü wechseln.
2. **RiscPC-v0.0.80-RMA80.zip** nach /media/fat/ entpacken. Source80.zip
   bleibt geschlossen. Die mitgelieferte RiscPC.rbf ist bytegleich zur
   76er und bleibt in games/RiscPC/Compare80. Compare79 und _Computer
   bleiben unberührt.
3. **Scripts → RiscPC_RMA80** starten. Source auf Auto lassen.
   Die Skripte richten AddToRMA mit 132 KiB in einer gesperrten
   Arbeitskopie der Platte ein. **Änderungen an dieser Arbeitskopie
   verfallen beim Beenden.**
4. Den 800 × 600-Desktop **drei Minuten** ohne Eingaben stehen lassen.
   ZERO G direkt starten. Die Demo wählt selbst 320 × 480 mit 16 Bit.
   Den weißen Balken abwarten. Auf Farbverläufe, Bewegung, Ton und das
   Ende achten. Nach Rückkehr zum Desktop noch zehn Sekunden warten.
   Wie in Schritt 1 herunterfahren und stoppen.
5. **RiscPC_Result80** liest das aktuelle RiscPC.log. Vor dem nächsten
   Start games/RiscPC/Compare80/RMA80.log sichern. Bei geteilten Logs
   auch games/RiscPC/RiscPC.prev.log aufheben.

## Vergleich und Diagnose

| Skript | Desktop | Einsatz |
| --- | --- | --- |
| RiscPC_RMA80 | 800 × 600 | Hauptmessung mit cpu80 |
| RiscPC_Profile80 | 800 × 600 | Diagnose mit Instrumentierung |
| RiscPC_Control80 | 800 × 600 | CPU-Pfade und VRAM-Schreibzugriffe der 79er |
| RiscPC_VGA80 | 640 × 480 | cpu80 für den VGA-Vergleich |

Für **Profile80** eine Minute am Desktop warten. Dann ZERO G wie oben
durchlaufen lassen und Profile80.log sichern. Die Zusatzmessung kostet
Rechenzeit. Geschwindigkeiten nur mit RMA80 und gleicher Szene vergleichen.
Control80 dient bei Auffälligkeiten als Gegenprobe mit demselben Startskript.
Alle Profile erlauben beide Linux-Kerne.

## Was die Messwerte bedeuten

- Für den Desktop zählen vollständige ruhige 30-Sekunden-Fenster nach
  der Startphase. Die 40 MIPS sind ein Ziel für die echte Hardware.
- Der Hot-Trace-JIT protokolliert stichprobenartig erfolgreiche
  Blockwechsel. Nach acht übereinstimmenden Stimmen kann er einen
  genommenen bedingten Sprung oder ein indirektes Ziel im gleichen
  1-KiB-Bereich in den übersetzten Code aufnehmen. Andere Ziele führen
  mit dem bereits ausgeführten Präfix zurück in die Verkettung.
  Das Zeitbudget bleibt auf höchstens 200 Gastbefehle begrenzt.
- Trace80 erfasst in samples die aufgezeichneten Ketten, in edges die
  beobachteten Übergänge und in candidates die geeigneten Fälle. cross,
  untrusted und full zählen Ausschlüsse. direct und indirect zählen die
  beim Übersetzen erzeugten Vorhersagen. Nur Profile80 zählt auch deren
  Ausführungen als hit und miss. Bei RMA80 bleiben beide Felder null.
- Meter79 zählt in Profile80 die in geschlossenen Schleifen ausgeführten
  Gastbefehle. Mit valid=1 markierte Fenster vergleichen. Die ersten
  20 Sekunden der Demo (scene) sind im vollständigen Tonlauf (stream)
  enthalten. Die beiden Werte daher getrennt betrachten.
- Bei ZERO G die Bildwechsel ab Tonsignal, die PCM-Lücken und den
  Höreindruck vergleichen. Die 60 Hz beschreiben die Videoausgabe.
