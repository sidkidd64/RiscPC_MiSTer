# StrongARM v0.0.69 auf dem MiSTer

CPU-Test für das OSD ab v0.0.57. Der normale Starter, die RiscPC.rbf,
die Audioausgabe und das IDE-Format bleiben unverändert. Die Tests
enthalten weder ein Gast-ROM noch eine Festplatte oder eine Demo.

## Installation

1. RISC OS herunterfahren, **Stop desktop** im OSD wählen und im
   MiSTer-Menü **Scripts → RiscPC_Stop** ausführen. Bisherige Logs sichern.
   Für den Rückweg die Dateien `riscpc-desktop`, `Scripts/RiscPC_Result.sh`
   und `Scripts/RiscPC_Benchmark.sh` sichern.
2. Desktop-ZIP und die gewünschten Test-ZIPs nach `/media/fat/` entpacken.
   Bei Verwendung des vollständigen GitHub-Artefakts den Inhalt des
   Verzeichnisses `SD/` übernehmen.
3. Optional vor dem Start **RiscPC_Speed69** ausführen. Zwölf synthetische
   Tests laufen mit den Versionen 64 bis 69 vorwärts und rückwärts.
   Für Grafik, Schreiben und Bildspeicher läuft zusätzlich das Desktop-Profil
   der 69er (69d). Die Zusammenfassung vergleicht gleiche Befehlszahlen
   und verwendet die Gesamtzeit beider Läufe pro Test. Die einzelnen
   Zähler und Prüfsummen stehen in `games/RiscPC/Speed69.log`.

## Kaltstart und Desktop

**RiscPC_Compare69** direkt aus dem Skriptmenü starten. Kein zusätzlicher
Aufruf von RiscPC_Start. Das Skript nutzt die installierte 69er, StrongARM,
128 MiB, `games/RiscPC/RISCOS.ROM` und eine frische temporäre Kopie
von `games/RiscPC/HD4-46.hdf` ohne zweite Platte. Genügend Platz für eine
vollständige Kopie und die Logs freihalten. **Änderungen an dieser
Testkopie gehen nach dem Beenden verloren.** Für den Alltag weiterhin
**RiscPC_Start** mit den regulären Platten verwenden.

1. Auf dem sichtbaren Desktop bei 640 × 480 mit 256 Farben sieben Minuten
   ohne Eingaben warten. Für das 16-MIPS-Ziel jedes vollständige ruhige
   30-Sekunden-Fenster prüfen. RiscPC_Result zählt die Fenster ab 15
   und ab 16 MIPS anhand der ungerundeten Messwerte.
2. ZERO G zuerst starten. Bei einem Fehler den Wortlaut und das Log sichern.
   Für den Grafikvergleich gegebenenfalls noch in derselben Sitzung erst
   Yelling Jam starten, zum Desktop zurückkehren und ZERO G erneut starten.
3. Ab Musikbeginn mindestens zwei Minuten laufen lassen. Mit Escape beenden.
   Festhalten, ob der Desktop wieder erscheint. Bei normaler Rückkehr
   RISC OS herunterfahren, **Stop desktop** und **RiscPC_Stop** verwenden.
4. `games/RiscPC/RiscPC.log` sichern, bei Rotation auch `RiscPC.prev.log`.
   Vorherige Logs werden beim nächsten Vergleich zusätzlich in
   `games/RiscPC/Compare69/Before.XXXXXX/` gesichert.

Optional kann **RiscPC_Classic69** auf einer frischen Kopie den Kaltstart
ohne neue Speicherreserven wiederholen. Die CPU bleibt dieselbe 69er.
Für diesen Vergleich genügt der direkte Demostart ohne lange Desktop-Messung.

## Was im Log zu sehen ist

* Das zur Laufzeit erzeugte ARM-Programm kann bei einzelnen STR und STRB
  direkt eine native Schreibroutine für VRAM aufrufen und im selben Block
  fortfahren. Das gilt nur für das automatische Stream-Profil und nach
  Prüfung der aktuellen Schreibrechte. Spiegel, Seitenwechsel, Code-Aliase
  und MMU-Tabellen werden berücksichtigt. `JIT pixels native_vram` zählt
  diese Zugriffe. `fast_vram` erfasst weiterhin den alten Weg nach einem
  JIT-Ausstieg. Bei der Auswertung beide Zähler auseinanderhalten.
* Für das erkannte englische ROM mit den passenden Desktop-Modulheadern,
  SA-110, 128 MiB und aktiver IDE-Bootplatte startet das leere emulierte
  CMOS versuchsweise mit FontSize 32 KiB, FontMax 256 KiB und 32 zusätzlichen
  RMA-Seiten. `RISCPC_RESERVE=0` schaltet den Versuch ab. Diese Einstellungen
  sind flüchtig. `CMOS reserve` meldet die Startwerte und den Stand beim
  Desktop sowie bei den Fehlern 0x101 und 0x201. Die tatsächlich verfügbare
  Speichermenge kann durch !Boot und Programme abweichen.
* Bei einem fehlgeschlagenen vorindizierten LDRH oder LDRSH ohne PC und
  ohne Basisänderung kann der SA-110 die Ausnahme an den Gastvektor 0x10
  übergeben. Es wird kein Ersatzwert in das Zielregister geschrieben.
  `Data abort vector` meldet die Operanden und die Übersetzung. Verschachtelte,
  unklare oder in kurzer Folge wiederholte identische Fehler bleiben begrenzt.
  Die Rückkehr zum Desktop hängt auch vom Fehlerhandler des Gastbetriebssystems ab.

Technische Referenz für die Einstellungen sind die Acorn-Handbuchkapitel
[CMOS RAM](https://riscos.com/support/developers/prm/cmos.html),
[Font Manager](https://www.riscos.com/support/developers/prm/fontmanager.html)
und [Memory Management](https://www.riscos.com/support/developers/prm/memoryman.html).
