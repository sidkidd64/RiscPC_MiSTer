# RiscPC v0.0.75 · StrongARM und ZERO G

## Installation

Die 75er ist eine Testversion für den DE10-Nano mit StrongARM, 128 MiB
RAM und 2 MiB VRAM. Benötigt werden RiscPC_Stop aus der bisherigen
Installation, die englische RISCOS.ROM 3.70 und HD4-46.hdf (128 MiB,
UniBoot 0.26 und bekanntes VGA-Profil) in games/RiscPC. Bitte mindestens
160 MiB auf der SD-Karte freihalten.

1. Logs sichern, RISC OS herunterfahren, im OSD **Stop desktop** wählen
   und unter Scripts **RiscPC_Stop** ausführen. Zum Hauptmenü zurückkehren.
2. Das vollständige SD-Paket nach /media/fat/ entpacken. Source75.zip
   bleibt geschlossen. Die 75er hat eigene Skripte und ein eigenes
   Verzeichnis games/RiscPC/Compare75. Compare74 und _Computer bleiben
   unberührt. Die mitgelieferte FPGA-Datei ist identisch mit der 74er.
   Das Startbild kann 73 zeigen. Die CPU meldet v0.0.75 im Log.
3. Im MiSTer-Hauptmenü unter Scripts **RiscPC_RMA75** wählen. Source
   auf Auto lassen. Alle Starter lesen das Original und bearbeiten nur
   eine gesperrte Kopie. AddToRMA fordert zusätzlich 132 KiB an.
   **Beim Beenden gehen alle Änderungen auf der Testkopie verloren.**

## Welcher Start für welchen Vergleich?

| Skript | Desktop | Zeitabfragen |
| --- | --- | --- |
| RiscPC_RMA75 | 800 × 600, 256 Farben | neue Gruppierung |
| RiscPC_Clock75 | wie RMA75 | Gruppierung der 74er bei gleichem JIT der 75er |
| RiscPC_VGA75 | 640 × 480, 256 Farben | neue Gruppierung |

Clock75 behält den Gasttakt von 60 Hz für den bekannten 16-Bit-Modus.
Der Vergleich isoliert die Host-Abfragen. Für einen vollständigen Rückvergleich
mit dem alten JIT bleibt RiscPC_RMA74 verfügbar, wenn die 74er installiert ist.
Bei einer angepassten Monitor-Konfiguration kann die automatische Wahl von
AKF60 in der Kopie fehlschlagen. In diesem Fall VGA75 nehmen.

## Messablauf

1. RMA75 starten. Sobald der Desktop sichtbar ist, neun Minuten lang
   Maus und Tastatur ruhen lassen. Das ergibt Zeit für das CPU-Profil und
   mindestens zehn vollständige 30-s-Fenster. Für dauerhafte 20 MIPS
   muss jedes ruhige Fenster der Anfangsserie mindestens 20.000 Schritte
   pro Millisekunde liefern. Die Entscheidung erfolgt vor dem Runden.
2. ZERO G direkt starten. Den Modus wählt die Demo. Den weißen Balken
   abwarten, die Demo möglichst bis zum Ende laufen lassen. Auf Bewegung
   und Musik achten. Auf dem Desktop noch zehn Sekunden warten.
3. Herunterfahren und stoppen wie oben. **RiscPC_Result75** liest das
   aktuelle RiscPC.log. Vor dem nächsten gleichnamigen Start die
   Datei **games/RiscPC/Compare75/RMA75.log** sichern. Falls die
   Aufzeichnung geteilt wurde, auch games/RiscPC/RiscPC.prev.log sichern.
4. Optional Clock75 als zweiten Desktop-Lauf messen. Clock75.log
   separat sichern oder vor dem nächsten Start das aktuelle RiscPC.log
   übertragen. VGA75 ist der zusätzliche Vergleich mit Mode 28.

## Was wird gemessen?

* Der ARM-JIT verkürzt häufige Übergänge zwischen übersetzten Blöcken.
  Die CPU behält ihre 200-Befehls-Abschnitte bei. Auf einem ruhigen
  8-Bit-Desktop mit stillem Audiopuffer können mehrere Abschnitte
  gemeinsam die Host-Uhr abfragen. Die Wiedergabe mit 41.666 Hz und
  der skalierte 16-Bit-Modus behalten die Zeitabfragen der 74er.
* ACK_fps zählt Bestätigungen des FPGA. Motion75 vergleicht bei
  320 × 480 mit 16 Bit das sichtbare Ausgabebild mit dem zuletzt
  bestätigten Bild. Die horizontale Verdopplung und die Ausgabe über
  die feste RGB332-Palette bleiben erhalten. Nicht sichtbare Änderungen
  der Gastfarben zählen deshalb nicht. Mauszeiger und kleine Änderungen
  können mitgezählt werden.
* first erfasst den Beginn eines Modus ohne Vergleichsbild. changed und
  repeat zählen Änderungen und Wiederholungen. Pro Sekunde ergeben sich
  1000 × Summe(changed) / Summe(ms). peak_ms misst die längste beobachtete
  Haltezeit einschließlich vorheriger Intervalle. Die Messung endet am
  FPGA-Puffer und erfasst keine intern erzeugten, übersprungenen Bilder.
* Sound75 meldet die Zeit bis zur ersten beobachteten Ausgabe ungleich
  null, die Spanne vom ersten bis zum letzten Signal und den Nachlauf.
  Der HPS prüft das ungefähr jede Millisekunde. Motion75 unterscheidet
  lead vor dem ersten Signal, play bis zum Stream-Ende und outside.
  Die Zeitangaben enthalten die Erkennung des Streams. Sie messen weder
  die genaue Ladezeit noch die Laufzeit des Schalls zum Lautsprecher.
* Scale74 zeigt die Kosten des Bildaufbaus. SD0 interval und die Differenz
  der PCM-Zähler beim Stream-Wechsel zeigen mögliche Audioaussetzer.
  Für einen fairen Vergleich dieselbe Passage und dasselbe Profil testen.

## Quellstände

Der ARM-Workflow vergleicht mit c47f2c00fa478c1a354e27262691a9d417b5a8f5.
Im vollständigen Paket liegt die unveränderte RiscPC.rbf aus dem
FPGA-Stand d244004a1df233a73ff128e2d651bf14e7bc058b. Ihre SHA-256 lautet
626e5d60df847093d1651e18cc27474c748e4bc24b735aa5a343a86ca237348d.
