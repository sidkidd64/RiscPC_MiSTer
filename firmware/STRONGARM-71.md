# RiscPC v0.0.71 für MiSTer

## Zuerst nur RMA71 testen

Vorausgesetzt sind die bisherige RiscPC.rbf und die Startdateien ab OSD
v0.0.57. Das Testpaket ist für StrongARM mit 128 MiB, englischem RISC OS
3.70 und der 128-MiB-Startplatte HD4-46.hdf mit UniBoot 0.26 vorgesehen.
RISCOS.ROM und HD4-46.hdf bleiben in games/RiscPC. Für die Kopie der Platte
und Protokolle mindestens 150 MiB freihalten.

1. RISC OS herunterfahren, im OSD **Stop desktop** wählen, danach
   **RiscPC_Stop** ausführen. Bisherige Messprotokolle sichern.
2. Das RMA71-ZIP nach /media/fat/ entpacken. Es enthält Scripts/RiscPC_RMA71.sh
   und games/RiscPC/Compare71 mit cpu71 und auto71. Wer das vollständige
   CI-Archiv verwendet, übernimmt genau diese Dateien aus SD/.
3. Im MiSTer-Menü unter Scripts **RiscPC_RMA71** starten. Das Skript lädt
   den Core. RiscPC_Start, eine zweite Festplatte und !RMAReady entfallen
   für diesen Versuch. Die Testkopie ist temporär. **Alle Änderungen an
   der Kopie gehen nach dem Beenden verloren.**
4. Den sichtbaren Desktop acht Minuten bei 640 × 480 mit 256 Farben in
   Ruhe lassen. Dann direkt ZERO G starten, ohne vorher Yelling Jam zu
   laden. Die Demo nach Möglichkeit bis zum Ende spielen lassen. Bild
   und Musik beurteilen, die Rückkehr zum Desktop prüfen.
5. Wie in Schritt 1 beenden und games/RiscPC/Compare71/RMA71.log sichern.
   Bei rotierten Protokollen auch games/RiscPC/RiscPC.prev.log sichern.
   RiscPC_Start verwendet weiterhin die regulär installierte Version.

Ein zweiter Lauf mit direktem Demostart ohne Wartezeit reproduziert die
Startreihenfolge des RMA70-Tests besser. Vor dem Wiederholen das erste
RMA71.log umbenennen. Jeder Start verwendet eine neue Arbeitskopie.

## Bei Bedarf vergleichen

Die zusätzlichen Starter setzen das RMA71-Paket voraus.

| Skript | Wann sinnvoll | Änderung gegenüber RMA71 |
|---|---|---|
| RiscPC_Control71 | Bei Rucklern oder zum A/B-Test | Gleiche automatische Vorbereitung, bisheriger STM-Pfad |
| RiscPC_Manual71 | Bei abweichendem UniBoot oder fehlgeschlagener Vorbereitung | Unveränderte Arbeitskopie, auf Platte :5 einmal !RMAReady von Hand starten |
| RiscPC_Compare71 | Nur zur Eingrenzung des Speicherproblems | Kein zusätzlicher RMA-Aufruf und keine zweite Platte |

Die Logs tragen jeweils den Profilnamen im Verzeichnis Compare71.
Das HDF der manuellen Variante enthält die unveränderte Hilfsanwendung
der 70er und erscheint deshalb im Gast als RMA70. Es benötigt weitere
128 MiB auf der SD-Karte. Ohne unterstütztes Layout bricht der automatische
Starter vor dem Laden des Cores ab, statt eine fremde Desktop-Datei zu bearbeiten.

Das eigenständige Speed71-Paket ist optional. Bei gestopptem Core
**RiscPC_Speed71** ausführen. Ergebnis in games/RiscPC/Speed71.log.
Es vergleicht zwölf synthetische Arbeitslasten von v64 bis v71 in beiden
Reihenfolgen sowie drei Kontrollen mit dem Desktop-Profil 71d. Die
MIPS gelten nur für die jeweilige Arbeitslast. Die drei QEMU-Protokolle
im CI-Archiv dienen der Funktionskontrolle. Die Zielwerte müssen auf
dem MiSTer im Gast geprüft werden.

## Änderungen und Diagnose

* Die Kopierhilfe öffnet ausschließlich ein neues Ziel. Sie prüft FileCore,
  UniBoot-Dateien und die vorhandene AddToRMA-Schnittstelle, ersetzt eine
  Kommentarzeile am Ende des Desktop-Starts in der Kopie und vergleicht
  alle kopierten Daten. UniBoot fordert pro Start einmal 132 KiB an.
  Anders als !RMAReady führt es vorher keine Freispeicherprüfung aus.
  RMA auto requested=135168 bezeichnet den Aufruf. RMA auto result=ok
  bedeutet, dass der Gast ohne gesetztes V-Flag zurückgekehrt ist.
  error oder timeout erfordern eine Prüfung. Keiner dieser Einträge
  misst den größten freien Block.
* Im Stream-Profil können geeignete VRAM-Mehrfachspeicherungen innerhalb
  eines A32-Blocks fortgesetzt werden. Die bisherige VRAM-Buchführung
  bleibt erhalten. JIT STM meldet native_stm als Teilmenge von VRAM_STM.
  empty_samples_* klassifiziert Stichproben, während empty_guard die
  Abbrüche ohne ausgeführten Gastbefehl vollständig zählt.
* Nach einem ruhigen CPU-Profil prüft die JIT-Überwachung verdrängte
  Einträge mit der ursprünglichen Berechtigung und unverändertem
  physischem Speicher erneut. Höchstens 48 passende Blöcke werden nach
  Trefferzahl ausgewählt. CPU recheck unterscheidet fehlende Rechte,
  andere Abbildungen, Tabellen und VRAM. Die A32-Verkettung prüft
  kurze Befehlsfolgen mit weniger Speicherzugriffen. Im häufigen
  SWI-Pfad entfällt doppelte Buchführung.
* Für 20 MIPS im Dauertest müssen mindestens zehn volle, ungestörte
  30-Sekunden-Fenster jeweils 20.000 Gastbefehle je Millisekunde
  erreichen. Das erste Eingabeereignis, ein Wechsel des Videomodus
  oder der Beginn eines Streams beendet die Messreihe.
