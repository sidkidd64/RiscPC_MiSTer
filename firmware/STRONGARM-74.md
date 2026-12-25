# RiscPC v0.0.74 · ZERO G und StrongARM

## Installation

Der Test verwendet StrongARM, 128 MiB RAM und 2 MiB VRAM. Benötigt werden die
bisherige Installation mit RiscPC_Stop, die englische RISCOS.ROM 3.70 und
HD4-46.hdf (128 MiB, UniBoot 0.26, bekanntes VGA-Profil) in games/RiscPC.
Bitte mindestens 160 MiB auf der SD-Karte freihalten.

1. Logs sichern, RISC OS herunterfahren, im OSD **Stop desktop** und
   unter Scripts **RiscPC_Stop** wählen. Zum MiSTer-Hauptmenü zurückkehren.
2. Das vollständige SD-Paket nach /media/fat/ entpacken. Die innere
   Quellcode-ZIP bleibt geschlossen. Das Verzeichnis Compare74 enthält
   cpu74, auto74 und eine eigene Kopie der unveränderten RiscPC.rbf
   aus v0.0.73. Die Versionsanzeige im FPGA-Startbild kann deshalb 73
   lauten. Im Log muss die CPU **v0.0.74** melden. _Computer und Compare73
   bleiben erhalten.
3. Unter Scripts **RiscPC_RMA74** wählen. Source auf Auto lassen.
   Die Originalplatte wird nur gelesen. Die Arbeitskopie fordert mit
   AddToRMA zusätzlich 132 KiB an. RMA74 und Clock74 stellen das bekannte
   AKF60-Profil in der Kopie wieder her. Eigene Profile können abgelehnt
   werden. Dann VGA74 nutzen. **Änderungen in der Arbeitskopie gehen
   beim Beenden verloren.**

## Vergleich auf dem MiSTer

| Skript | Desktop mit 256 Farben | Gast-Bildwechsel im erkannten 320 × 480 / 16-Modus |
| --- | --- | --- |
| RiscPC_RMA74 | 800 × 600 | 60 Hz |
| RiscPC_VGA74 | 640 × 480 | wie RMA74, in VGA73 lief ZERO G selbst in 640 × 480 / 8 |
| RiscPC_Clock74 | wie RMA74 | 50 Hz wie v0.0.73 |

1. Den sichtbaren Desktop neun Minuten ohne Eingaben stehen lassen.
   ZERO G direkt starten. Keine Auflösung oder Farbtiefe von Hand ändern.
   Die Demo wählt ihren Gastmodus. Möglichst die gleiche Passage mindestens
   drei Minuten laufen lassen und auf Musik, Bewegungen und die Rückkehr
   zum Desktop achten. Nach dem Beenden der Demo noch zehn Sekunden warten.
2. Wie oben herunterfahren und stoppen. **RiscPC_Result74** liest das
   aktuelle RiscPC.log. Für 20 MIPS im Dauertest müssen mindestens zehn
   vollständige, aufeinanderfolgende ruhige 30-s-Fenster der Anfangsserie
   jeweils mindestens 20.000 Schritte pro Millisekunde erreichen.
3. In games/RiscPC/Compare74 die Datei **RMA74.log** sichern. Anschließend
   mit **RiscPC_VGA74** vergleichen und **VGA74.log** sichern. Falls die
   16-Bit-Demo Probleme macht, den Versuch mit **RiscPC_Clock74** wiederholen.
   Dieser Kontrolllauf ändert ausschließlich die oben genannte
   Flyback-Regel. Clock74.log separat sichern. Für die automatische
   Übertragung dieses Laufs vor dem nächsten Start RiscPC.log verwenden.
   Bei geteilten Logs auch games/RiscPC/RiscPC.prev.log sichern.
   Ein erneuter Test mit gleichem Namen ersetzt die gleichnamige Logkopie.

## Auswertung

* Bei 320 × 480 mit 16 Bit im Gast verdoppelt der HPS die Pixel horizontal.
  Wie in der 73er überträgt dieser skalierte Sondermodus eine RGB332-Palette
  mit 256 Farben. Die nativen 16- und 32-Bit-Modi bleiben separat.
  Beide Ausgabepuffer erhalten die noch ausstehenden Änderungen.
* Scale74 meldet den letzten Gasttakt (hz), vollständige, teilweise und
  entfallene Umrechnungen (full, partial, skip), umgerechnete Gastpixel
  (pixels), mittlere und längste Ausgabezeit einschließlich DDR-Übertragung
  (avg_us, max_us) sowie zusätzliche PCM-Aufrufe (pcm_checks).
  Auch ohne Umrechnung kann die zweite Bank noch Daten benötigen.
* Bei aktivem SD0 mit 41.666 Hz prüft der HPS auch während langer Ausgaben
  die Audiofristen. SD0 interval zeigt gaps, tick_max_us und host_drop.
  440 Quellframes reichen rund 10,56 ms. Eine längere Pause ist ein Risiko,
  allein aber kein Beleg für einen hörbaren Aussetzer.
* Der ARM-JIT verkürzt häufige Übergänge und bestimmte PC-Schreibvorgänge.
  Die Vergleichstests unter QEMU prüfen unter anderem CPU-Zustand,
  Selbstmodifikation, IRQ, Bilddaten und Tonpuffer. Nur der reale MiSTer
  kann Desktop-MIPS und flüssige Wiedergabe bestätigen.

## Reproduzierbarkeit

Der ARM-Workflow vergleicht mit d244004a1df233a73ff128e2d651bf14e7bc058b
und simuliert die Video- und Audiologik. Das ARM-Artefakt allein enthält
keine RBF. Zur Installation gehört die unveränderte RiscPC.rbf aus genau
diesem 73er-Build mit SHA-256
626e5d60df847093d1651e18cc27474c748e4bc24b735aa5a343a86ca237348d.
