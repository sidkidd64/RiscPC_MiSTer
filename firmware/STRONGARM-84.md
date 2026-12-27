# ICEBIRD v0.0.84 für den MiSTer

## Installation über Directory Opus

Voraussetzung ist die eingerichtete 82er oder 83er. Das Startbild bleibt auf V0.0.82. Das FPGA-Design, das Skript RiscPC_82 und das OSD bleiben erhalten.

1. RISC OS herunterfahren, F12 → Stop desktop wählen und ins MiSTer-Hauptmenü wechseln.
2. Die bisherige Datei `/media/fat/games/RiscPC/Icebird/cpu82` und die Logs auf dem PC sichern.
3. Aus dem Testpaket nur den Inhalt von `MiSTer` nach `/media/fat/` übertragen. Im unverpackten GitHub-Build heißt dieser Ordner `SD`. Es wird genau die oben genannte Datei ersetzt.
4. Den MiSTer vollständig neu starten. Ohne Autostart einmal Scripts → RiscPC_82 → Enter aufrufen. Unter Computer → RiscPC das OSD mit F12 öffnen und Start desktop wählen.
5. Die Hauptversion meldet `RiscPC v0.0.84` und `JIT84 active=1 carry=1 tail=1 motion=1`. Die Datei heißt aus Kompatibilitätsgründen weiter cpu82.

Platte 4 verwendet dasselbe temporäre 8-MiB-Overlay wie bisher. Änderungen gehen beim Stoppen verloren. Platte 5 bleibt schreibgeschützt.

## Zwei Hauptläufe

StrongARM 128M · HD4-46 · Data Off · Source Auto · Sound On. Die Referenz ist RISC OS 3.70 auf dem Desktop mit 800 × 600 in 8 Bit. ZERO G direkt in 16 Bit starten.

| Diagnostics | Desktop ohne Eingabe | Danach | Datei |
|---|---|---|---|
| Off | 3 Minuten | ZERO G komplett | RMA84.log |
| Profile | 1 Minute | ZERO G komplett | Profile84.log |

Nach Rückkehr zum Desktop je zehn Sekunden warten, dann RISC OS herunterfahren und F12 → Stop desktop wählen. Die Dateien in `games/RiscPC/Icebird/` vor einem weiteren gleichartigen Lauf sichern. Anschließend Diagnostics auf Off stellen. Weitere Profile heißen Games84 bzw. OSD84.

Auf dem PC die Messung im Browser öffnen und die Logs hineinziehen. Die Auswertung läuft offline. Für die 25 MIPS zählt der gewichtete Mittelwert der vollständigen ruhigen 30-s-Fenster (polls=0, input=0) im RMA-Lauf. Die 83er erreichte 19,380 MIPS aus fünf Fenstern, 4,289 sichtbare Änderungen/s ab Tonbeginn, 6,418 s längste Pause und null PCM-Lücken. Für einen belastbaren Vergleich bei knappen Ergebnissen beide Versionen abwechselnd wiederholen.

## Kontrollläufe und Rückweg

Die Kontrolle unter `PC/Kontrolle83` nutzt die CPU-Pfade der 83er mit der neuen Bilddiagnose. Der Versionskopf bleibt auf 84, die JIT84-Schalter carry und tail stehen auf 0. Die Dateien heißen Control84.log und ControlP84.log. Unter `PC/OhneVRAM` bleibt die 84er CPU aktiv und nur die zusätzliche VRAM-Codeüberwachung der 83er ist aus. Hier heißen die Dateien NoWatch84.log und NoWatchP84.log.

Für jeden Wechsel erst wie oben stoppen, jeweils nur die gewählte cpu82 an die gleiche Stelle kopieren und den MiSTer komplett neu starten. Nach dem Vergleich die Hauptversion wieder einsetzen. Für den vollständigen Rückweg die gesicherte Datei der 83er oder die ursprüngliche cpu82 unter `PC/Zurueck83` verwenden. Der reine GitHub-Build enthält die beiden Kontrollen unter Control und NoWatch. Den Rückweg dort mit der eigenen Sicherung durchführen.

## Was die 84er erprobt

- **Register und Statusflags.** Bei geeigneten lokalen Aufrufen und bedingten Sprüngen bleiben Gastregister und NZCV im Cortex-A9. Beide Seiten müssen innerhalb derselben geprüften 1-KiB-Codezuordnung liegen. Die Optimierung endet an unsicheren Übergängen. Carry84 zählt Entscheidungen der ersten Übersetzungsphase. Die Zahlen sind keine dynamischen Ausführungshäufigkeiten. Ein späterer Schleifenoptimierer kann den Code ersetzen.
- **Restbudget.** Eine größere Kurzform bekommt bei Bedarf etwas mehr Platz auf derselben Code-Seite. Bleibt nach einer Kurzform Platz für mindestens vier Gastbefehle, kann der Dispatcher auf derselben geschützten Seite einen weiteren Block versuchen. Er prüft Berechtigung, Code, Länge und Zeitbudget neu. Bei einem Ereignis entfällt dieser Zusatzversuch. Tail84 zählt im Profil geeignete Kurzabschlüsse (eligible), tatsächlich begonnene validierte Ketten (fit), davon solche mit Fortschritt (continued) und deren Gastbefehle (words). Kettenrückgaben an C pro Million Gastbefehle ergeben sich aus Exit81.chains × 1.000.000 / Meter79.guest.
- **Bewegung.** Motion75 bleibt die Vergleichsgröße. Motion84 erfasst zusätzlich Änderungen der effektiven VIDINIT-Adresse zwischen bestätigten Bildaufnahmen (vidinit), Intervalle mit mehreren Wechseln (multi), die über den ersten hinausgehenden Wechsel (between) sowie Änderungen ohne Adresswechsel (same_addr). ack_max_ms und ack_gt25 beschreiben den längsten beobachteten Bestätigungsabstand und Abstände über 25 ms. vb_extra zählt zusätzliche FPGA-Bildtakte, vb_unknown unklare Zeitabschnitte. Mehrere Adressen können auf Zwischenstände hindeuten. Ob die Demo jeden davon fertig gezeichnet hat, zeigen die Zähler nicht. Für die Beurteilung der Unschärfe hilft eine ungefähre Zeitangabe ab Musikbeginn.

Die Tests mit QEMU prüfen CPU-Zustand und Abläufe. Nur der MiSTer liefert die Desktop-MIPS. Die 25 MIPS sind ein Messziel.
