# RiscPC v0.0.81 · StrongARM, Schleifen und ZERO G

## Erster Durchlauf

Vorausgesetzt sind der DE10-Nano mit eingerichtetem RiscPC, das Skript
RiscPC_Stop, die englische RISCOS.ROM 3.70 und HD4-46.hdf (128 MiB,
UniBoot 0.26 und bekanntes VGA-Profil) in games/RiscPC. Bitte mindestens
160 MiB auf der SD-Karte freihalten.

1. Alte Logs sichern, RISC OS herunterfahren, im OSD **Stop desktop**
   wählen, **Scripts → RiscPC_Stop** ausführen und ins Hauptmenü wechseln.
2. **RiscPC-v0.0.81-RMA81.zip** nach /media/fat/ entpacken. Source81.zip
   bleibt geschlossen. Die mitgelieferte RiscPC.rbf ist bytegleich zur
   76er und bleibt in games/RiscPC/Compare81. Compare79, Compare80 und _Computer
   bleiben unberührt.
3. **Scripts → RiscPC_RMA81** starten. Source auf Auto lassen.
   Die Skripte richten AddToRMA mit 132 KiB in einer gesperrten
   Arbeitskopie der Platte ein. **Änderungen an dieser Arbeitskopie
   verfallen beim Beenden.**
4. Den 800 × 600-Desktop **drei Minuten** ohne Eingaben stehen lassen.
   ZERO G direkt starten. Die Demo wählt selbst 320 × 480 mit 16 Bit.
   Den weißen Balken abwarten. Auf Farbverläufe, Bewegung, Ton und das
   Ende achten. Nach Rückkehr zum Desktop noch zehn Sekunden warten.
   Wie in Schritt 1 herunterfahren und stoppen.
5. **RiscPC_Result81** liest das aktuelle RiscPC.log. Vor dem nächsten
   Start games/RiscPC/Compare81/RMA81.log sichern. Bei geteilten Logs
   auch games/RiscPC/RiscPC.prev.log aufheben.

## Vergleich und Diagnose

| Skript | Desktop | Einsatz |
| --- | --- | --- |
| RiscPC_RMA81 | 800 × 600 | Hauptmessung mit cpu81 |
| RiscPC_Profile81 | 800 × 600 | Diagnose mit Instrumentierung |
| RiscPC_Control81 | 800 × 600 | CPU-Pfade der 80er |
| RiscPC_VGA81 | 640 × 480 | cpu81 für den VGA-Vergleich |

Für **Profile81** eine Minute am Desktop warten. Dann ZERO G wie oben
durchlaufen lassen und Profile81.log sichern. Die Zusatzmessung kostet
Rechenzeit. Geschwindigkeiten nur mit RMA81 und gleicher Szene vergleichen.
Control81 dient bei Auffälligkeiten als Gegenprobe mit demselben Startskript.
Alle Profile erlauben beide Linux-Kerne.

Die beiden optionalen Skripte **RiscPC_IceBench81** und
**RiscPC_IceControl81** verwenden das bereits installierte IceBench80
mit seiner eigenen zweiten Platte. Ohne dieses Zusatzpaket die beiden
Skripte auslassen. Die Resultate bleiben unter games/RiscPC/Bench80.

## Was die 81er erprobt

1. Vorwärts lesende LDR- und LDRB-Schleifen können mehrere Durchläufe
   mit einer geprüften Speicherfreigabe ausführen. An jeder 1-KiB-Grenze
   muss der JIT den nächsten Abschnitt erneut prüfen.
2. Während der Wiedergabe bleiben überwachte Befehle bei vereinzelten
   Schreibzugriffen auf andere 32-Byte-Bereiche derselben Speicherseite
   gültig. Ein dritter Zugriff im selben kurzen Schub löst die Überwachung.
   Änderungen an Code oder Seitentabellen wirken weiterhin sofort.
3. Der Übersetzer vergleicht bei längeren Rechenfolgen den Speicheraufwand
   für vier und fünf Arbeitsregister. Er leiht sich r12 nur bei Ersparnis.
4. Eine Stichprobe verfolgt bis zu 16 verschachtelte Aufrufe. Nach zwei
   erfolglosen direkten Hinweisen kann ein früheres Rücksprungziel die
   Suche abkürzen. Alle Prüfungen des Zielblocks bleiben erhalten.
5. Profile81 erfasst die Gründe für die Rückkehr aus einer nativen Kette
   zur C-Steuerung. Die kann direkt weiterarbeiten oder in den Interpreter
   wechseln. Die Zähler helfen dabei, die nächsten Engpässe einzukreisen.

## Wie die Messwerte zu lesen sind

- Desktop-MIPS aus vollständigen ruhigen 30-Sekunden-Fenstern von RMA81
  vergleichen. 40 MIPS sind ein Ziel für die echte Hardware. Bei ZERO G
  zählen Bildänderungen ab Tonstart, PCM-Lücken und der Höreindruck.
  Die Bildfrequenz des MiSTer-Ausgangs sagt wenig über die Animation aus.
- `scope=desktop`, `scene` und `stream` getrennt betrachten. Die ersten
  20 Sekunden der Demo sind im gesamten Tonlauf enthalten. Nur vollständig
  erfasste Fenster mit `valid=1` verwenden.
- `JIT81` zählt erzeugte Abschnitte und die Überwachung von Code.
  `kept` und `busy` betreffen getrennte Datenzugriffe. `revoked` enthält
  auch echte Codeänderungen. `bad_length` und `unwatched` teilen die
  ausgeschlossenen Trainingsfälle aus `Trace80 untrusted` auf.
- `Return81` erfasst Stichproben verknüpfter Übergänge. `matched` zeigt
  erkannte Aufrufpaare. `key_hits/probes` bezieht sich auf die Suche nach
  zwei Fehlversuchen und kann weitere Sprungarten enthalten.
- `Region81 indexed_laps` zählt ausgeführte Durchläufe. `boundary` zählt
  die Rücksprünge an einer Datengrenze, auch bei gleichzeitigem Budgetende.
  `budget` enthält die verbleibenden Budgetstopps. Die ältere Zeile
  `Meter79` fasst weiterhin beide Ursachen zusammen.
- `Exit81 chains` zählt echte Rückgaben zur C-Steuerung nach Gründen.
  `le4` und `empty` sind Teilmengen. Der nächste Gast-PC wird ungefähr
  einmal pro 128 Rückgaben erfasst. Kollisionen machen `min_hits` zu
  einer Untergrenze innerhalb dieser Stichprobe. `Trace80` beschreibt
  separat das Training und die Treffer der eingebauten Vorhersagen.
