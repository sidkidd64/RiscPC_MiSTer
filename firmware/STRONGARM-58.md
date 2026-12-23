# StrongARM v0.0.58 für einen RiscPC mit OSD v0.0.57

Die Testversion ersetzt den CPU-Code auf dem ARM-Prozessor des MiSTer.
Die Steckkarten, die Auswahl im OSD, die Laufwerke und die vorhandene
`RiscPC.rbf` bleiben auf dem Stand von v0.0.57.

## Installation und Rückkehr zu v0.0.57

1. RISC OS sauber herunterfahren und die Bestätigung abwarten. Im OSD
   **Stop desktop** wählen, ins MiSTer-Hauptmenü wechseln und bei Bedarf
   **Scripts → RiscPC_Stop** ausführen.
2. `/media/fat/riscpc-desktop` und die Skripte `RiscPC_Benchmark.sh` und
   `RiscPC_Result.sh` aus `/media/fat/Scripts` auf dem PC sichern.
3. Den Inhalt von `SD/` aus dem Build nach `/media/fat/` kopieren. Beim
   reinen SD-Update liegen die Dateien schon auf der obersten Ebene.
   Die Ordner `Scripts` und `games` mit den bestehenden Ordnern zusammenführen.
4. Zum Zurückwechseln den Core wie in Schritt 1 beenden und die drei
   gesicherten Dateien zurückkopieren. Die beiden Testprogramme unter
   `games/RiscPC/Speed58/` und `Scripts/RiscPC_Speed58.sh` sind optional.

## Zwei verschiedene Messungen

* **Scripts → RiscPC_Speed58** im MiSTer-Hauptmenü vor dem Start des Cores
  ausführen. Die Reihenfolge 57, 58, 58, 57 verteilt den ersten und letzten
  Durchlauf auf dieselbe Version. Jeder Durchlauf vergleicht zuerst 1024
  Befehlsfenster mit dem Interpreter und misst dann zehn Millionen
  Gastbefehle ohne ROM, Video und Festplatten. `games/RiscPC/Speed58.log`
  enthält die Einzelwerte, je Version das harmonische Mittel und die
  prozentuale Änderung. Bei einem Fehler bleibt das letzte gültige Log erhalten.
* **Scripts → RiscPC_Start** wie gewohnt ausführen. Unter F12 **StrongARM
  128M**, **Auto**, **Off** und **Start desktop** wählen. Nach dem Booten
  den Desktop in 640 × 480 mit 256 Farben mindestens zwei Minuten ohne
  Eingaben stehen lassen. RISC OS herunterfahren, **Stop desktop** wählen
  und vor dem nächsten Start **Scripts → RiscPC_Result** ausführen.
  Es zählt das Mittel aus drei aufeinanderfolgenden ruhigen 30-Sekunden-Fenstern.
  `games/RiscPC/RiscPC.log` vor dem nächsten Start sichern.
  Für einen direkten Vergleich dieselbe Platte, denselben Bildschirmmodus
  und dieselben Einstellungen unter v0.0.57 und v0.0.58 verwenden.

Die Messwerte des synthetischen Tests und des Desktops sind getrennt zu
bewerten. Die Geschwindigkeiten unter QEMU hängen vom Build-Rechner ab.
Für einen Vergleich mit der Originalhardware braucht man zusätzlich
das gleiche RISC-OS-Programm mit denselben Daten auf beiden Rechnern.

## Diagnose

Der native Übersetzer packt kleine ARM-Blöcke in 64-Byte-Einheiten und
vereinfacht die Aktualisierung von PC und Flags. Bei indirekten Aufrufen
kann er einen überflüssigen Zwischenschritt überspringen. Beim Rücksprung
kann er das letzte Register und die Rücksprungadresse zusammen laden.
Die Prüfungen der Zugriffsrechte, der Speichergrenzen und des Zielcodes
bleiben aktiv.

Die Zeile `JIT exits` zählt Ereignisse pro Intervall.

| Feld | Bedeutung |
| --- | --- |
| deferred | Noch unübersetztes Ziel direkt an den Decoder übergeben |
| budget | Der nächste geprüfte Block passt nicht in das restliche Zeitfenster |
| cold | Noch unübersetztes Ziel über den C-Pfad zurückgestellt |
| fetch | Fehlender passender Eintrag bei der Prüfung der Befehlsseite im C-Pfad |
| empty_guard | Abbruch einer nativen Kette vor dem ersten abgeschlossenen Gastbefehl |
