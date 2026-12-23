# StrongARM v0.0.59 für MiSTer

Dieses CPU-Update setzt die funktionierende OSD-Version mit der FPGA-Datei
und dem Starter von v0.0.57 voraus. Die 58er bleibt die Vergleichsversion.
Der Build enthält weder RISC OS noch Festplattenabbilder.

## Zuerst vergleichen

1. RISC OS herunterfahren, die Bestätigung abwarten, im OSD **Stop desktop**
   wählen und ins MiSTer-Hauptmenü wechseln. Einen noch wartenden Starter
   mit **Scripts → RiscPC_Stop** beenden.
2. Für den Vergleich nur `Scripts/RiscPC_Speed59.sh` und den Ordner
   `games/RiscPC/Speed59/` aus `SD/` nach `/media/fat/` kopieren. Das
   separate Vergleichspaket enthält genau diese Dateien.
3. Vor dem Core-Start **Scripts → RiscPC_Speed59** ausführen. Die Messung
   kann bei Bedarf vor und nach dem Update wiederholt werden. Beide
   CPU-Versionen sind enthalten. Das Ergebnis und die zwölf Einzelmessungen
   stehen in `games/RiscPC/Speed59.log`. Nach einem Fehler bleibt das
   letzte gültige Log erhalten.

Jede Testreihe läuft in der Reihenfolge 58, 59, 59, 58. Bei gleicher
Befehlszahl pro Lauf entspricht das harmonische Mittel der Gesamtzahl
der Gastbefehle geteilt durch die gesamte Messzeit. Die drei Ergebnisse
beschreiben unterschiedliche Programme und werden getrennt ausgewertet.

| Test | Gastbefehle je Lauf | Geprüfte Arbeit |
| --- | ---: | --- |
| Spruenge | 10.000.000 | Indirekte Aufrufe, Sprungtabelle, Speicher und Rücksprünge |
| JIT-Wechsel | 5.000.000 | Statusregister, Seitengrenzen, konkurrierende Speicherzugriffe und bedingte Systemaufrufe |
| SWI-Return | 3.600.000 | 400.000 Systemaufrufe mit echtem Gastvektor und Rückkehr über MOVS |

Die vorangestellten Vergleiche mit dem Interpreter prüfen auch Änderungen
am laufenden Code über eine zweite virtuelle Adresse. Für beide Versionen
werden dieselben Tests mit identischen Cortex-A9-Optionen gebaut.
Die Zeiten unter QEMU hängen vom Build-Rechner ab.

## Desktop messen und zurückwechseln

1. Für einen direkten Vergleich die installierte v0.0.58 einmal unter
   denselben Bedingungen messen und das Log auf dem PC sichern.
2. Nach dem Beenden wie oben `riscpc-desktop` sowie vorhandene
   `Scripts/RiscPC_Benchmark.sh` und `Scripts/RiscPC_Result.sh` sichern.
   Die drei neuen Dateien aus dem separaten Desktop-Paket mit den
   bestehenden Verzeichnissen unter `/media/fat/` zusammenführen.
3. Wie gewohnt **Scripts → RiscPC_Start** starten. Im OSD **StrongARM 128M**,
   **Auto**, **Off** und **Start desktop** wählen. Nach dem Booten den
   Desktop in 640 × 480 mit 256 Farben mindestens zwei Minuten ruhen lassen.
4. RISC OS herunterfahren, Bestätigung abwarten, **Stop desktop** wählen.
   Vor dem nächsten Start **Scripts → RiscPC_Result** aufrufen und
   `games/RiscPC/RiscPC.log` sichern. Maßgeblich ist das Mittel aus drei
   aufeinanderfolgenden vollen 30-Sekunden-Fenstern ohne Eingaben und Polls.
5. Für die Rückkehr zur vorherigen Version nach dem Beenden die gesicherten
   Dateien wiederherstellen. Der unabhängige Vergleich kann installiert bleiben.

## CPU und Diagnose

* Kennt der Übersetzer bereits das Ende eines ausführbaren Abschnitts,
  gibt er die Kontrolle direkt an den Decoder zurück. Er liest den nächsten
  Befehl aus der aktuell geprüften Speicherfreigabe. Unbedingte SWIs und
  passende Rücksprünge können direkt ihre normalen Handler aufrufen.
* MRS liest CPSR und SPSR im übersetzten Code. Die CPU prüft die aktive
  Registerbank zur Laufzeit. 26-Bit-Rücksprünge über MOVS und LDM mit
  Statuswiederherstellung prüfen vor Änderungen den Benutzermodus.
  Privilegierte Rücksprünge laufen weiterhin über den Decoder.
* Die Zeile `JIT handoff` zählt geplante Rückgaben pro Intervall.
  `SWI` und `return` sind Teilmengen von `planned`. In `JIT exits`
  erfasst `deferred` weiterhin zurückgestellte Ziele. Bei Vergleichen mit
  der 58er die Aufteilung berücksichtigen. Diese Zähler messen Häufigkeiten.
* Der Test verändert weder die Gastzeit noch die Anzahl der gezählten
  Gastbefehle pro Zeitscheibe. Für einen Vergleich mit einem echten Risc PC
  ist ein identisches RISC-OS-Programm mit denselben Daten erforderlich.
