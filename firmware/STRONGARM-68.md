# StrongARM v0.0.68 auf dem MiSTer

CPU-Test für das OSD ab v0.0.57. Die RiscPC.rbf, der normale Starter und
die Audioausgabe bleiben unverändert. Für den Alltag wie bisher
**RiscPC_Start** verwenden. Die Vergleichsstarter sind optional.

## Installation

1. RISC OS herunterfahren, **Stop desktop** im OSD und dann
   **Scripts → RiscPC_Stop** im MiSTer-Menü wählen. Logs sichern.
   Für den Rückweg zur 67er die bisherige Datei `riscpc-desktop` sowie
   `Scripts/RiscPC_Result.sh` und `Scripts/RiscPC_Benchmark.sh` sichern.
2. Desktop-ZIP und die gewünschten Test-ZIPs direkt nach `/media/fat/`
   entpacken. Beim GitHub-Artefakt den Inhalt von `SD/` verwenden.
3. Optional vor dem Start **Scripts → RiscPC_Speed68** ausführen.
   Die elf synthetischen Tests messen die Versionen 64 bis 68 vorwärts und
   rückwärts. Für Ton+Grafik und Schreiben läuft zusätzlich die 68er
   mit Desktop-Profil (68d). Die Zusammenfassung verwendet je zwei Läufe
   mit gleicher Befehlszahl und addiert deren Laufzeiten. Die angezeigten
   Prozentwerte vergleichen die 68er mit der 64er und der 67er.

## ZERO G unter gleichen Bedingungen

Die beiden Vergleichsstarter verwenden StrongARM, 128 MiB, `RISCOS.ROM`
und jeweils eine frische Kopie von `games/RiscPC/HD4-46.hdf` ohne zweite
Platte. ZERO G muss bereits auf dieser Platte sein. Für die Kopie Platz
in Größe der Platte und zusätzlich Platz für die Logs freihalten.
**Alle Änderungen der Testkopie gehen nach dem Beenden verloren.**
Das Unterverzeichnis `games/RiscPC/Compare68/Temporary` freilassen.

1. **Scripts → RiscPC_Compare64** direkt starten. Im Vergleich übernimmt
   der Starter die Auswahl. Kein zusätzlicher Aufruf von RiscPC_Start.
2. Ab dem sichtbaren Desktop sechs Minuten ohne Eingaben warten.
   Bei gleicher Auflösung und Farbtiefe, bevorzugt 640 × 480 mit 256
   Farben, zuerst ZERO G starten und ab Musikbeginn mindestens zwei Minuten
   laufen lassen. Ton und Bewegung beurteilen. Zum Desktop zurückkehren,
   kurz warten, RISC OS herunterfahren und **RiscPC_Stop** ausführen.
3. `games/RiscPC/RiscPC.log` als Kopie für die 64er sichern.
   Dann **Scripts → RiscPC_Compare68** starten und Schritt 2 wiederholen.
   Dieses Skript nutzt die installierte `riscpc-desktop`. Die Versionszeile
   im Log muss v0.0.68 zeigen. Beide Skripte sichern beim Start vorhandene
   Logs zusätzlich unter `games/RiscPC/Compare68/Before.XXXXXX/`.
4. Beide RiscPC-Logs und `games/RiscPC/Speed68.log` vergleichen.
   Bei einer Logrotation auch die jeweilige `RiscPC.prev.log` sichern.
   Danach kann der normale Starter wieder benutzt werden.

## Auswertung

Für das Desktop-Ziel die vollständigen 30-Sekunden-Fenster ohne Eingaben
auswerten. Bei ZERO G die ersten 120 Sekunden ab hörbarer Ausgabe vergleichen.
Entscheidend sind Unterbrechungen am PCM-Puffer, die Geschwindigkeit des
Gastes und JIT-Ausstiege je 1.000 Gastbefehle. Der synthetische Schreibtest
erzwingt Kollisionen zweier RAM-Ziele. Er ersetzt keinen Demolauf.

Das Stream-Profil behält bei einem Konflikt eine zweite gültige
Schreibfreigabe. Die üblichen Invalidierungen gelten für beide Plätze.
Bei einzelnen STR und STRB nach einem übersetzten Blockanfang kann der
Dispatcher einen geprüften Zugriff auf VRAM oder die aktuelle Codeseite
direkt abschließen. Der Folgebefehl wird erneut validiert. Diese Übergänge
zählen weiterhin als Guards. Die normale Desktop-Strategie bleibt aktiv,
solange das automatische Stream-Profil der 67er inaktiv ist.

Die Zeile `JIT stores` nennt die erfolgreich in C abgeschlossenen Zugriffe
als `fast_vram` und `fast_alias`. Die übrigen Angaben beruhen auf Stichproben
der Store-Ausstiege. `conflict` bezeichnet einen anderweitig belegten Platz,
`ram_miss` eine fehlende Freigabe. `alias`, `vram`, `table` und `watch`
unterscheiden Codeseite, Bildspeicher, Seitentabelle und überwachte Seite.
Bei gruppierten Zugriffen ist das erste Ziel nur ein Hinweis.
`top_pc` und `top_class` zeigen das häufigste erfasste Paar. `overflow`
zählt Stichproben außerhalb der ersten 64 erfassten Paare eines Intervalls.
