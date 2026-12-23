# StrongARM v0.0.66 auf dem MiSTer

Die 66er ist ein CPU-Test für das bestehende OSD mit der RiscPC.rbf
ab v0.0.57. Der Starter bleibt erhalten. Die Pakete enthalten weder
Gast-ROM noch Festplattenabbilder.

## Den Desktop vergleichen

1. RISC OS herunterfahren und im OSD **Stop desktop** wählen. Ins
   MiSTer-Hauptmenü wechseln und **Scripts → RiscPC_Stop** ausführen.
   Vorhandene Logs sichern. Von der SD-Karte `riscpc-desktop`,
   `Scripts/RiscPC_Result.sh` und `Scripts/RiscPC_Benchmark.sh` sichern.
2. Desktop-ZIP und bei Bedarf das Speed66-ZIP direkt nach `/media/fat/`
   entpacken. Beim vollständigen CI-Archiv ist der Inhalt von `SD/` gemeint.
   Bei gestopptem Starter zuerst **Scripts → RiscPC_Speed66** ausführen.
3. **Scripts → RiscPC_Start** starten. Im OSD StrongARM, 128 MiB,
   HD4-46 und keine zweite Platte wählen. Desktop mit 640 × 480 Pixeln
   und 256 Farben starten. Ab dem sichtbaren Desktop sechs Minuten
   ohne Tastatur oder Maus warten. Erst danach Anwendungen oder Demos starten.
4. Über RISC OS herunterfahren und im OSD **Stop desktop** wählen. Mit
   **Scripts → RiscPC_Result** die Messung ansehen. Vor dem nächsten
   Start `games/RiscPC/RiscPC.log` und `games/RiscPC/Speed66.log` sichern.
5. Für die Rückkehr zur vorherigen Version wie in Schritt 1 stoppen
   und die drei gesicherten Dateien zurückkopieren. Die eigenständigen
   Speed66-Dateien können auf der Karte bleiben.

Nach 15 s Vorlauf und 20 s Profilierung beginnt die erste zusammenhängende
Messreihe. Eingabe, zusätzliche Wimp-Abfragen, ein Moduswechsel oder ein
Fenster ohne Bildbestätigung beenden sie. Eine Demo kann in derselben
Auflösung laufen. Deshalb den Desktop wirklich unangetastet lassen.

- **Desktop-Ziel** verwendet wie bisher die letzten drei gültigen Fenster.
  Es zählt die Summe der Befehle geteilt durch die Summe der Zeiten.
- **Gesamt** zeigt die ganze ununterbrochene Serie. Der Dauertest benötigt
  mindestens zehn volle Fenster von jeweils 30 Sekunden. Für ein Ja müssen
  alle Fenster einzeln mindestens 15.000 Gastbefehle pro Millisekunde
  erreichen. Das Skript entscheidet vor dem Runden.
- Das letzte 30-Sekunden-Fenster kann zu einer späteren Anwendung gehören.
  Die Messung erfasst keine Schwankungen innerhalb eines Fensters.

## Drei Änderungen und ihre Kontrolle

**Lese-Cache.** Pro Privileg und Tabellenindex bleiben zwei gelesene
1-KiB-Bereiche verfügbar. Die komplette Adresse und die Zugriffsrechte
müssen passen. Beim langsamen C-Zugriff rückt ein Treffer im zweiten
Eintrag zusammen mit seiner physischen Adresse nach vorn. Änderungen
an den Seitentabellen und TLB-Invalidierungen löschen beide Einträge.
Geräteregister belegen keinen Platz. Schreib- und Ausführungsrechte
bleiben separat.

**JIT.** Bei einem fehlenden ersten Eintrag kann der erzeugte ARM-Code
den zweiten direkt prüfen und vor der Prüfung der Zugriffsbreite fortfahren.
Der zweite Weg benutzt vier oder sieben ARM-Befehle. Fehlt im Block der
Platz dafür, bleibt der bisherige Rückweg aktiv. CPU-Zustand, PC und
Registerrückschreibung werden erst nach erfolgreicher Prüfung übernommen.

**Uhr.** Auf dem StrongARM fasst der Host nach der Desktop-Freigabe
bei geringer Last bis zu fünf Abschnitte mit je 200 Befehlen zusammen.
Bei laufender Audiowiedergabe, Gerätetätigkeit, Interrupts und nahen
Fristen schränkt er die Gruppierung ein. Die monotone Uhr und ihre
Auflösung von 500 ns bleiben gleich. Bei einem unerwartet langsamen
Abschnitt kann eine Abfrage später erfolgen. Die nächste Abfrage
verrechnet die vollständige Zeit. Bei gestopptem Starter kann man
über SSH mit `RISCPC_CADENCE=3 sh /media/fat/Scripts/RiscPC_Start.sh`
den bisherigen Zeitplan wählen. Der Wert 1 prüft nach jedem Abschnitt.
Ein neuer normaler Start nach RiscPC_Stop verwendet wieder die 66er-Regel.

## Protokolle

Die Felder aus STRONGARM-65.md bleiben erhalten. Im 20-s-Profil zählen
`CPU reuse` und `CPU read_way` nur die im gemeinsamen Speicherpfad
sichtbaren Nachfüllungen, Kollisionen des ersten Eintrags, Gerätezugriffe,
Treffer im zweiten Eintrag (`fallback_hits`) und Verdrängungen aus einem
vollen Paar (`evictions`). Direkte JIT-Treffer zählen dort nicht mit.
Für den Vergleich auch `CPU exits guard load`, `CPU bridge loads`,
`CPU share` und `CPU cadence` auswerten. `quad` und `quint` zählen Vierer-
und Fünfergruppen. `saved` beschreibt eingesparte regelmäßige Abfragen.

Speed66 vergleicht neun identische Gastprogramme je zweimal in der
Reihenfolge 64, 65, 66, 66, 65, 64. Das Skript berechnet harmonische
Mittel. Beim Lesecache-Test läuft zusätzlich je einmal vor und nach
der 66er die Variante 66c mit dem zweiten Eintrag im C-Code und dem
bisherigen JIT-Leseweg (`-DRPC_NO_BRIDGE66`). Beide Seiten wechseln sich
als häufiges Leseziel ab. Die Prüfung umfasst 1.216 Fenster und danach
4.560.000 gemessene Befehle. Dieser Test und die Boot-Warteschleife messen
keine Desktopzeit. Die Uhrsteuerung benötigt einen separaten Echtzeitlauf.
