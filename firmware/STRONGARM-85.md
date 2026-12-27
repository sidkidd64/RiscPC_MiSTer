# ICEBIRD v0.0.85 für den MiSTer

## Installation über Directory Opus

Die 85er verwendet das FPGA, das OSD und das Skript der 82er weiter. Das Startbild zeigt deshalb V0.0.82. Zum Wechsel von der 84er genügt eine Datei.

1. RISC OS über Shutdown herunterfahren, F12 → Stop desktop wählen und ins MiSTer-Hauptmenü wechseln.
2. Die bisherige Datei `/media/fat/games/RiscPC/Icebird/cpu82` und die vorhandenen Logs auf dem PC sichern.
3. Den Inhalt von `MiSTer` nach `/media/fat/` übertragen. Im GitHub-Build heißt dieser Ordner `SD`.
4. Den MiSTer vollständig neu starten. Ohne Autostart einmal Scripts → RiscPC_82 → Enter aufrufen. Unter Computer → RiscPC das OSD mit F12 öffnen und Start desktop wählen.
5. Im neuen Log müssen `RiscPC v0.0.85` und `JIT85 active=1 cache=1 dispatch=1 carry=1` stehen.

Änderungen an Platte 4 liegen wie bisher nur in einem temporären 8-MiB-Overlay und gehen beim Stoppen verloren. Platte 5 bleibt schreibgeschützt.

## Vergleich mit der 84er

Für die Messung dieselbe englische RISC OS 3.70 ROM und dieselbe HD4-46 wie bisher verwenden. StrongARM 128M · Data Off · Source Auto · Sound On · Desktop 800 × 600 in 8 Bit. ZERO G anschließend in 16 Bit starten.

| Diagnostics | Desktop ohne Eingabe | Danach | Datei |
|---|---|---|---|
| Off | 3 Minuten | ZERO G komplett | RMA85.log |
| Profile | 2 Minuten | ZERO G komplett | Profile85.log |

Nach der Rückkehr zum Desktop je zehn Sekunden warten, dann RISC OS herunterfahren und F12 → Stop desktop wählen. Die Dateien in `games/RiscPC/Icebird/` vor dem nächsten gleichartigen Lauf sichern. Anschließend Diagnostics auf Off stellen. HD4-Plus schreibt Games85.log, andere Konfigurationen können OSD85.log erzeugen. Bei Data HD5 gibt es separate Dateien Arcade85.log und ArcadeP85.log. Damit bleiben RMA85.log und Profile85.log nach dem Spieleabend erhalten.

Für die 25 MIPS zählt der gewichtete Mittelwert der vollständigen ruhigen 30-s-Fenster mit `polls=0` und `input=0` im RMA-Lauf. Die Referenz der 84er beträgt 20,485 MIPS aus sieben Fenstern. ZERO G zeigte 654 Änderungen in 154,121 s ab Tonbeginn, 5,966 s längste Pause und null PCM-Lücken. Motion84 erfasst zusätzlich Adresswechsel zwischen Bestätigungen. Daraus lässt sich die Zahl der wirklich gerenderten Bilder nicht bestimmen. Bei knappen Ergebnissen beide Versionen abwechselnd wiederholen.

## Drei Änderungen am StrongARM

- **Code-Cache**. Bei einer Verdrängung erhalten kürzlich beobachtete Übersetzungen eine zweite Chance. Der RX-Pool bleibt 4 MiB groß. Beim Wechsel der Speicherseite werden höchstens drei Alternativen geprüft. Cache85 zählt übersprungene Plätze (set_skip), übersprungene Seiten (page_skip) und durch Seitenwechsel verworfene Übersetzungen (recycled). Ein begrenzter Verlauf liefert mit rebuilt eine Untergrenze erneut übersetzter Schlüssel seit der letzten Leerung. Dazu können auch geänderte Programme gehören.
- **Blockauswahl**. Eine Tabelle mit 1024 Plätzen merkt sich mögliche Ziele. Schlüssel, Modus, Zuordnung, Code und Restbudget werden weiterhin geprüft. Endet ein Sprung exakt an der Zeitscheibengrenze, kann die Suche nach dem Nachfolger entfallen. Dispatch85 misst im Profil die Anfragen und Schlüsseltreffer beim Einstieg aus C (probes, hits) sowie vollständig verbrauchte Zeitscheiben auf diesem kürzeren Rückweg (exact).
- **Register und Flags**. Übersprungene bedingte Unterprogrammaufrufe und Software-Interrupts sowie geeignete PC-relative Lesezugriffe behalten Register und NZCV länger im Cortex-A9. Ausgeführte Software-Interrupts nehmen weiterhin den geprüften Ausstieg. Carry85 zählt beim Übersetzen gewählte Pfade (paths) und die Teilmenge mit ausstehenden Statusflags (flags). Diese Zahlen messen die erzeugten Pfade, keine Ausführungshäufigkeit.

## Kontrolle und Rückweg

Die Kontrolle unter `PC/Kontrolle84` verwendet dieselben CPU-Pfade wie die 84er mit dem Versionskopf der 85er. JIT85 meldet alle Schalter auf 0. Die Logs heißen Control85.log und ControlP85.log. Unter `PC/OhneVRAM` bleibt die 85er aktiv und nur die zusätzliche VRAM-Codeüberwachung der 83er ist aus. Hier heißen die Logs NoWatch85.log und NoWatchP85.log.

Für jeden Wechsel erst wie oben stoppen, jeweils nur die gewählte cpu82 an die gleiche Stelle kopieren und den MiSTer komplett neu starten. Für den Rückweg die eigene Sicherung oder die ursprüngliche cpu82 unter `PC/Zurueck84` verwenden. Der reine GitHub-Build liefert die beiden Kontrollen unter Control und NoWatch. Den Rückweg dort mit der eigenen Sicherung durchführen.
