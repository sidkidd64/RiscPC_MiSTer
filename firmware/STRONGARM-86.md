# ICEBIRD v0.0.86 für den MiSTer

Für das Update mit freier Plattenwahl gelten die [Installationsschritte der 86 HD](HDF-86.md). Die folgende Anleitung beschreibt die ursprüngliche CPU-Fassung.

## Installation der CPU-Fassung

Die 86er verwendet das FPGA, das OSD und das Skript der 82er weiter. Das Startbild zeigt weiterhin V0.0.82. Zum Wechsel von der 84er oder 85er genügt eine Datei.

1. RISC OS über Shutdown herunterfahren, F12 → Stop desktop wählen und ins MiSTer-Hauptmenü wechseln.
2. Die bisherige Datei `/media/fat/games/RiscPC/Icebird/cpu82` und die vorhandenen Logs auf dem PC sichern.
3. In Directory Opus den Inhalt von `MiSTer` nach `/media/fat/` übertragen. Im GitHub-Build heißt dieser Ordner `SD`.
4. Den MiSTer vollständig neu starten. Ohne Autostart einmal Scripts → RiscPC_82 → Enter aufrufen. Unter Computer → RiscPC das OSD mit F12 öffnen und Start desktop wählen.
5. Die Hauptfassung meldet `RiscPC v0.0.86` und `JIT86 active=1 dispatch=1 length=1 motion=1`. Bei JIT85 steht dispatch auf 0, da der neue Dispatcher den alten ersetzt.

Änderungen an Platte 4 liegen wie bisher nur in einem temporären 8-MiB-Overlay und gehen beim Stoppen verloren. Platte 5 bleibt schreibgeschützt. Die 86er benötigt kein neues HDF.

## Zwei vergleichbare Läufe

Dieselbe englische RISC OS 3.70 ROM und HD4-46 wie zuvor verwenden. StrongARM 128M · Data Off · Source Auto · Sound On · Desktop 800 × 600 in 8 Bit. ZERO G anschließend in 16 Bit starten.

| Diagnostics | Desktop ohne Eingabe | Danach | Datei |
|---|---|---|---|
| Off | 3 Minuten | ZERO G komplett | RMA86.log |
| Profile | 2 Minuten | ZERO G komplett | Profile86.log |

Die Maus bereits beim Erscheinen des Desktops ruhig liegen lassen. Nach der Demo zum Desktop zurückkehren, zehn Sekunden warten, dann RISC OS herunterfahren und F12 → Stop desktop wählen. Die Dateien in `games/RiscPC/Icebird/` vor dem nächsten gleichartigen Lauf sichern. Anschließend Diagnostics auf Off stellen. Bei HD4-Plus und ausgeschalteter Diagnose entsteht Games86.log. Data HD5 erzeugt Arcade86.log oder ArcadeP86.log.

Die Auswertung in PC/Messung.html läuft offline. Neben den neuen Logs lässt sich zum Vergleich auch ein älterer Lauf hineinziehen. Die 84er erreichte 20,485 MIPS in sieben ruhigen Fenstern, die 85er 19,573 MIPS in sechs. Für das Ziel von 25 MIPS zählt die Summe der Gastbefehle in vollständigen ruhigen 30-Sekunden-Fenstern geteilt durch die gesamte Dauer in Sekunden und eine Million. Nur Läufe mit abgeschalteter Diagnose für dieses Ziel werten.

## Was sich geändert hat

- **Blockauswahl**. Die 86er nimmt den direkten Weg zum Vierer-Satz und spart den zusätzlichen Vorhersagespeicher der 85er ein. Der häufige direkte Sprung prüft die exakte Restzeit erst bei einer abweichenden Adresse oder einer nicht passenden Blocklänge. Die bisherigen Prüfungen für Modus, Schlüssel, Code, Speicherzuordnung und Länge bleiben bestehen. Dispatch86 meldet Stichproben validierter Kettenstarts (sampled), davon im ersten Platz des Satzes (first_way), und die Anzahl exakter Budgetausstiege (exact). Die 85er zählte mit hits und probes einen anderen Vorgang.
- **Native Kurzformen**. Geeignete Blöcke können sich den Anfang ihres ARM-Codes teilen. So passen zusätzliche Enden für fünf bis sieben oder neun bis elf Gastbefehle in dieselbe Code-Seite. Register, Statusflags und Restzeit bleiben auch beim kürzeren Weg gültig. Length86 erfasst beim Erzeugen kompakte Gruppen (compact) und ergänzte Längen (extra). cuts5to7 und cuts9to11 zählen tatsächlich abgeschlossene Kurzformen. Der Codepool bleibt 4 MiB groß. Mehr Varianten können den Austauschdruck erhöhen. Dafür Cache85 und die Zahl der Kettenrückgaben pro Million Gastbefehle im Profil vergleichen.
- **16-Bit-Ausgabe**. Bei einem Adresswechsel werden die Quelldaten erneut geprüft. Im durchgehenden Rohbildmodus müssen identische Seiten nicht noch einmal kopiert werden. Noch ausstehende Aktualisierungen für die zweite DDR-Bank bleiben erhalten. Die Zusatzprüfung kann bei stark veränderten Bildern selbst Zeit kosten. An Musik, Bildtakt und FPGA wurde nichts geändert.

## Bewegungsdiagnose

Motion86 trennt bei bestätigten Bildern vier Fälle. flip_change und flip_same zählen Wechsel der Bildadresse mit und ohne sichtbare Änderung. steady_change und steady_same zählen beide Fälle bei unveränderter Adresse. roundtrip zählt Rückkehr zur vorherigen Adresse nach mindestens einem Zwischenwechsel. peak_ms ist der längste beobachtete Bildstillstand im Abschnitt. start_ms und end_ms geben seine Lage relativ zum erkannten Tonbeginn an. Ein Stillstand kann im vorherigen Abschnitt begonnen haben.

Um Sekunde 38 wechselte die 85er im normalen Lauf in zwei Sekunden 59-mal die Adresse, während alle 120 bestätigten Ausgaben gleich aussahen. Die neuen Zähler helfen, das auf dem Gerät einzugrenzen. Sie belegen weder eine bestimmte Zahl ausgelassener fertiger Bilder noch deren Ursache. Das Warten auf dem Schlussbild nach dem Ton zählt nicht zur Wiedergabephase.

## Vergleich und Rückweg

Für jeden Wechsel zuerst wie oben stoppen, eine einzige cpu82 an dieselbe Stelle kopieren und den MiSTer vollständig neu starten.

| Ordner im PC-Paket | Zweck | Logs |
|---|---|---|
| PC/AlterDispatcher | 86er mit Blockauswahl der 85er. JIT86 dispatch=0, length=1, motion=1 | Alt86.log und AltP86.log |
| PC/Kontrolle85 | CPU- und Bildpfade der 85er mit 86er Lognamen | Control86.log und ControlP86.log |
| PC/OhneVRAM | 86er ohne die zusätzliche VRAM-Codeüberwachung der 83er | NoWatch86.log und NoWatchP86.log |
| PC/Zurueck85 | Originaldatei aus dem 85er Build | RMA85.log und Profile85.log |
| PC/Zurueck84 | Originaldatei aus dem 84er Build | RMA84.log und Profile84.log |

Für einen kurzen Vergleich der Blockauswahl reicht ein weiterer dreiminütiger ruhiger Desktop-Lauf mit PC/AlterDispatcher und Diagnostics Off. Danach die Hauptversion wieder einsetzen. Bei knappen Ergebnissen die Versionen abwechselnd messen. In den reinen GitHub-Artefakten heißen die Kontrollordner Alt, Control und NoWatch. Für den Rückweg bei diesen Artefakten die eigene Sicherung verwenden.
