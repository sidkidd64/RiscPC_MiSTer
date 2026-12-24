# StrongARM v0.0.70 auf dem MiSTer

Dieser Test läuft mit der vorhandenen RiscPC.rbf und den Startdateien
der OSD-Version ab v0.0.57. Der Grafikpfad für das automatische Stream-Profil
entspricht dem der 69er. Ein echter Vergleich erfordert dasselbe ROM,
dieselbe Startplatte und dieselbe Reihenfolge der Programme.

## Parallel zur 69er testen

1. RISC OS herunterfahren, **Stop desktop** im OSD wählen und im
   MiSTer-Menü **RiscPC_Stop** ausführen. Bisherige Logs sichern.
2. Nur das Testpaket nach `/media/fat/` entpacken. Es enthält vier
   Testskripte, eine eigene CPU unter `games/RiscPC/Compare70/cpu70`
   und die schreibgeschützte Testplatte RMA70.hdf. Bei Verwendung
   des vollständigen CI-Artefakts für den Paralleltest nur das Verzeichnis
   `SD/games/RiscPC/Compare70` und die vier unten genannten Skripte
   aus `SD/Scripts` übernehmen.
3. Zusätzlich zu den 128 MiB für die Hilfsplatte Platz für eine vollständige
   Kopie von HD4-46.hdf und die Protokolle freihalten. Jeder Teststarter
   lädt den Core selbst. RiscPC_Start ist für die reguläre Installation.
   Die Teststarter verwenden StrongARM, 128 MiB, RISCOS.ROM und eine
   frische temporäre Kopie von HD4-46.hdf. **Änderungen an dieser
   Arbeitskopie gehen nach dem Beenden verloren.** Die Testprofile
   sind für den englischen RISC-OS-3.70-Desktop mit IDE-Boot vorgesehen.

| Skript | CMOS-Startwerte | Erneute Codeüberwachung | Platte :5 |
|---|---|---|---|
| RiscPC_Classic70 | Wie Classic69 | Ein | Keine |
| RiscPC_Baseline70 | Wie Classic69 | Aus | Keine |
| RiscPC_Compare70 | Wie Compare69 | Ein | Keine |
| RiscPC_RMA70 | Wie Compare69 | Ein | RMA70, nur lesbar |

### Erste beiden Läufe

* **RiscPC_Classic70** starten. Den sichtbaren Desktop bei 640 × 480
  mit 256 Farben acht Minuten in Ruhe lassen. So bleiben nach der
  Startphase und dem 20-Sekunden-Profil mindestens 14 volle Messfenster.
  Anschließend Yelling Jam und danach ZERO G starten. Wenn möglich
  mindestens vier Minuten ab Musikbeginn beobachten. Ergebnis nach
  Escape und eventuelle Tonunterbrechungen festhalten.
* RISC OS herunterfahren, Stop desktop und RiscPC_Stop verwenden.
  **RiscPC_RMA70** starten. Im RISC-OS-Desktop auf Platte :5 die
  Anwendung **!RMAReady** einmal öffnen. Meldung merken und den
  Ausgabedialog bei Bedarf mit der Leertaste schließen. ZERO G von :4
  ohne vorherigen Start von Yelling Jam probieren. Bei einer Fehlermeldung
  bitte den genauen Text sichern. Die 128 KiB sind ein Testziel.
  Eine erfolgreiche Prüfung garantiert keinen erfolgreichen Demostart.

Für die Vergleichsläufe **RiscPC_Baseline70** genau wie Classic70
testen. **RiscPC_Compare70** entspricht dem bisherigen Direktstart
ohne Hilfsplatte. Um den Effekt der Anwendung allein zu isolieren,
RiscPC_RMA70 erneut starten und !RMAReady diesmal auslassen.

### Logs und Rückkehr

Nach dem Beenden liegen die letzten Logsegmente unter
`games/RiscPC/Compare70/` als Classic70.log, RMA70.log, Baseline70.log
oder Compare70.log. Vor dem Wiederholen desselben Profils sichern.
Bei langen Läufen zusätzlich `games/RiscPC/RiscPC.prev.log` sichern.
Die Teststarter sichern bisherige RiscPC-Logs vor jedem weiteren Lauf
in einem separaten Unterverzeichnis Before.*. Beim Start mit
RiscPC_Start läuft wieder die installierte CPU.

### Optionaler Benchmark und reguläres Update

RiscPC_Speed70 vergleicht zwölf synthetische Arbeitslasten der
Versionen 64 bis 70 in beiden Reihenfolgen. Für drei Arbeitslasten
gibt es als Kontrolle zusätzlich das Desktop-Profil 70d. Die MIPS
gelten jeweils nur für die gewählte Arbeitslast. Die Messung des
ruhigen Desktops erfolgt unabhängig davon im realen Profil.

Das getrennte Desktop-Update ersetzt riscpc-desktop und unter Scripts
die Dateien RiscPC_Result.sh und RiscPC_Benchmark.sh. Nur bei gestopptem
Core installieren und diese drei Dateien vorher sichern. Der normale
Start verwendet wie die 69er die CMOS-Reserven für das erkannte Profil.
Die zusätzliche Speicherdiagnose und die Hilfsplatte bleiben dort aus.

## Messverfahren

* Die neue Desktop-Optimierung wertet höchstens 512 Stichproben
  aus wiederholten Codevergleichen aus. Bei mindestens vier Treffern
  prüft sie nach dem ruhigen Profil den aktuellen Eintrag, die
  Speicherabbildung und jedes Befehlswort erneut. Bis zu 16 passende
  lineare Blöcke können ihre Schreibüberwachung zurückerhalten.
  Änderungen an derselben physischen Seite über andere Adressen
  bleiben erfasst. CPU rewatch nennt die Zahl der geprüften und
  aktivierten Ziele. RISCPC_REWATCH=0 schaltet die Aktivierung ab.
* RISCPC_RMA_TRACE=1 aktiviert die gezielte Diagnose beim erkannten
  Desktopprofil. RMA sample meldet Größe, freie Bytes einschließlich
  Verwaltung, größte mögliche Einzelanforderung, freie Teilstücke
  und freien Platz am Ende des Heaps. Bei unbekanntem Aufbau oder
  fehlender Abbildung steht ein Status anstelle von geschätzten Werten.
  RMA resize_request und die letzte Anforderung bezeichnen Anfragen
  an das System. Der Erfolg ist getrennt zu prüfen. Guest diagnostic
  erkennt feste Textbausteine oder Fehlernummern in ausgewählten
  Systemaufrufen. Die Textsuche protokolliert nur die Markierungen.
  Direkte Bildschirmausgabe kann diese Beobachtung umgehen.
* !RMAReady läuft in RISC OS. Es liest mit OS_Module 5 den größten
  Block und den gesamten freien Platz. Ist der größte Block kleiner
  als 128 KiB, fordert es einmal 33 Seiten einschließlich Platz für
  die Blockverwaltung über OS_ChangeDynamicArea für Bereich 1 an.
  Danach misst es erneut. RMA utility protokolliert die vom Gast
  gelieferten Werte. Bei einem Fehler kann RISC OS auch nur einen
  Teil des angefragten Speichers bereitgestellt haben. Die Hilfsplatte
  enthält weder ROM noch Demos. Es werden keine CMOS-Werte auf
  der Originalplatte geändert.

Technische Grundlage sind die Acorn-Handbuchkapitel
[Modules](https://www.riscos.com/support/developers/prm/modules.html),
[Memory Management](https://www.riscos.com/support/developers/prm/memoryman.html),
[Memory map](https://www.riscos.com/support/developers/prm/memman.html)
und [Character output](https://www.riscos.com/support/developers/prm/charoutput.html).
