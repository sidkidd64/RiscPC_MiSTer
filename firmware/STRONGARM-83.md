# RiscPC v0.0.83 · Cortex-A9 mit dem OSD der 82er

Dieses Update setzt die eingerichtete 82er voraus. Der Core, das Startskript, die Plattenprofile, der Videopfad und die Tonsteuerung bleiben erhalten. Auf dem MiSTer wird genau eine Datei ersetzt. Die Versionsanzeige der Startkarte bleibt V0.0.82. Das Protokoll des laufenden Linux-Programms zeigt v0.0.83.

## Installation über Directory Opus

1. Bisherige Logs sichern. Falls der Desktop läuft, RISC OS herunterfahren, **F12 → Stop desktop** wählen und ins MiSTer-Hauptmenü wechseln. Das Startskript und den Autostart liegen lassen.
2. Die bisherige Datei `games/RiscPC/Icebird/cpu82` auf dem PC sichern. Nur den Inhalt des Ordners **MiSTer** nach `/media/fat/` übertragen. Die Datei heißt weiterhin `cpu82`, weil der bestehende Helfer diesen Namen erwartet. Datei binär übertragen und vollständig ersetzen. Die übrigen Ordner bleiben auf dem PC.
3. Den MiSTer vollständig neu starten. Der Helfer läuft aus einer temporären Kopie. Ein bloßer Core-Wechsel aktualisiert diese Kopie nicht. Wer bisher den Autostart mit **A** aktiviert hatte, kann direkt zu **Computer → RiscPC** gehen. Sonst im Hauptmenü **Scripts → RiscPC_82 → Enter** verwenden.
4. Über **F12 → Start desktop** starten. Im Protokoll steht `RiscPC v0.0.83` und für die Hauptversion `JIT83 active=1 video_watch=1`. Das zweite Feld kennzeichnet die verfügbare Optimierung. Ob sie aktiv wurde, meldet Watch83.

Wie in der 82er wird Platte 4 nur lesend geöffnet. Geänderte Sektoren bleiben bis zum Stopp im RAM. Die Grenze von 8 MiB schließt zwei vorbereitete Startsektoren ein. Dauerhafte Spielstände oder Installationen auf dieser Ansicht gehen verloren. Platte 5 bleibt schreibgeschützt.

## Testablauf

- StrongARM 128M, HD4-46, Data Off, Source Auto, Sound On. Die optionale Spieleplatte für diesen Vergleich weglassen.
- **Diagnostics Off** für die Hauptmessung. Desktop bei 800 × 600 drei Minuten ohne Eingabe laufen lassen. ZERO G direkt in 16 Bit starten. Nach der Rückkehr zehn Sekunden warten, RISC OS herunterfahren und **F12 → Stop desktop** wählen. Das Ergebnis steht in `games/RiscPC/Icebird/RMA83.log`.
- **Diagnostics Profile** für den zweiten Lauf. Eine Minute ruhender Desktop genügt. ZERO G wiederholen und genauso beenden. `Profile83.log` sichern. Danach Diagnostics wieder auf Off setzen.
- Für den getrennten Versuch mit der bisherigen Codeüberwachung nur die gleichnamige Datei aus **PC/OhneVRAM** an denselben Ort kopieren und den MiSTer neu starten. Diese Kontrollversion behält die CPU-Änderungen. Sie meldet `video_watch=0`. Bei **Diagnostics Off** wie im Hauptlauf messen. Die Datei heißt `NoWatch83.log`. Die optionale Diagnose heißt `NoWatchP83.log`. Anschließend die Hauptdatei zurückkopieren und neu starten.
- Vor einem weiteren Lauf desselben Typs die Protokolle sichern. Für andere Profile bleiben die festen Namen `Games83.log` und `OSD83.log`. Zum Rückweg auf 82 die gesicherte Originaldatei wiederherstellen und neu starten. Bei Problemen auch `Icebird/Menu.log` und `games/RiscPC/RiscPC.log` aufbewahren.

## Was wird verglichen?

Bei kurzen Restbudgets versucht der JIT auf dem Desktop, weitere sichere Stellen nach fünf, sechs oder sieben Gastbefehlen zu nutzen. Die längeren Varianten behalten beim Platzbedarf Vorrang. Beim Abschluss einer Kurzform entfällt die allgemeine Behandlung von Abbrüchen. Budget83 zählt die verbleibenden Befehle. Hot83 zeigt eine Stichprobe für eine häufig beobachtete Folgeadresse. Dabei kann ein Teil der Stichprobe durch Kollisionen entfallen.

Der native Dispatcher kann auf dem Desktop über geeignete SWI-Vektoren, Rücksprünge aus Ausnahmen und einfache Statuswechsel hinweg weiterlaufen. Gastcode und Registerbanken bleiben maßgeblich. Jeder Wechsel verwirft den bisherigen Ausführungskontext des Dispatchers und prüft Modus, Berechtigungen und Ziel erneut. Bridge83 zählt Vektorladevorgänge, Rücksprünge und Statuswechsel in diesem Pfad. Die realen Kettenrückgaben an C stehen weiterhin in Exit81. Vergleiche ihre Zahl pro Million Gastbefehle mit dem Zähler guest aus Meter79.

Die VRAM-Optimierung prüft eine Hypothese. Bei wiederholten linearen Blöcken im Videobereich kann nach Prüfung des gesamten Codes und der aktuellen Zuordnung ein 1-KiB-Bereich überwacht werden. Die erste CPU-Schreiboperation über eine der Abbildungen hebt den Schutz auf. Watch83 trennt Kandidaten und Aktivierungen im VRAM, Schreibzugriffe und Ablehnungsgründe. Wenn vram und armed im Stream null bleiben, greift dieser Pfad bei dieser Demo nicht. Die 82er allein konnte diese Fälle nicht aufschlüsseln.

Die Referenzwerte der 82er sind 19,172 Desktop-MIPS, 3,893 sichtbare Änderungen pro Sekunde ab Tonbeginn und keine protokollierte PCM-Lücke. Die synthetischen QEMU-Läufe prüfen Funktion und ausgewählte Ausführungskosten. Das Ziel von 40 MIPS erfordert gegenüber der 82er rund 52 Prozent weniger Zeit pro Gastbefehl. Die tatsächliche Geschwindigkeit ist auf dem MiSTer zu messen.
