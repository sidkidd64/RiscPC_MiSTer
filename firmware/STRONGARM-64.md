# StrongARM v0.0.64 auf dem MiSTer

Die CPU-Testversion setzt die funktionierende v0.0.57 mit ihrem OSD, ihrem
Starter und ihrer RiscPC.rbf voraus. Die Profile, die Taktquelle und das
FPGA-Design bleiben gleich. ROMs und Festplatten sind nicht enthalten.

## Desktop messen

1. RISC OS herunterfahren, die Bestätigung abwarten, im OSD **Stop desktop**
   wählen und ins MiSTer-Hauptmenü wechseln. Einen wartenden Starter mit
   **Scripts → RiscPC_Stop** beenden. Die bisherige Datei
   `/media/fat/riscpc-desktop` und die gleichnamigen Skripte sichern.
2. Das Desktop-ZIP direkt nach `/media/fat/` entpacken. Es enthält
   `riscpc-desktop`, `Scripts/RiscPC_Result.sh` und `Scripts/RiscPC_Benchmark.sh`.
   Beim vollständigen CI-Archiv ist `SD/` das Wurzelverzeichnis dieser Dateien.
3. **Scripts → RiscPC_Start** ausführen. Für den Vergleich mit der 63er
   StrongARM, 128 MiB, HD4-46, keine zweite Platte und 640 × 480 mit 256
   Farben verwenden. Nach **Start desktop** den Desktop drei Minuten lang
   ohne Tastatur oder Maus stehen lassen. Die Uhr läuft ab aktiver Wimp-
   Ausgabe mit Bestätigungen vom FPGA.
4. Über RISC OS herunterfahren und im OSD **Stop desktop** wählen. Dann
   **Scripts → RiscPC_Result** aufrufen. Bei einem ruhigen Profil zeigt
   das Skript die beiden größten Zeitanteile. Außerdem zeigt es die Zeit bis zur
   ersten Wimp-Abfrage und zur Freigabe der Eingabe an. Das Protokoll liegt in
   `games/RiscPC/RiscPC.log`. Vor dem nächsten Start sichern.
5. Für die Rückkehr zur v0.0.63 den Starter beenden wie in Schritt 1 und
   die drei gesicherten Dateien zurückkopieren.

Der Messlauf hat 15 s Vorlauf und 20 s Profilierung. Erst danach zählen
die 30-s-Fenster. Für das Ergebnis müssen drei vollständige Fenster
hintereinander ohne Eingaben und ohne zusätzliche Wimp-Polls vorliegen.
Die Summe der Gastbefehle geteilt durch die Summe der Zeiten bestimmt
die MIPS. Für 15 MIPS sind mindestens 15.000 Schritte pro Millisekunde nötig.
Ein aktives Programm im Vordergrund kann die Messung verändern.

## Zeitprofil verstehen

Linux liefert über ITIMER_PROF Stichproben der laufenden CPU-Zeit an den
Desktop-Prozess. Der Signalhandler wertet die unterbrochene Host-Adresse aus.
Die Häufigkeiten schätzen Zeitanteile. Sie enthalten Messaufwand und können
durch Timerauflösung, Kernelarbeit und regelmäßige Last verzerrt sein.
`quiet=1` bezeichnet einen vollständigen Durchlauf mit mindestens 100
Stichproben ohne Eingaben und zusätzliche Wimp-Polls. Eine Unterbrechung
durch Moduswechsel oder Stopp markiert das Profil als unvollständig.
Bei fehlendem Timer läuft der Desktop weiter. `RISCPC_PROFILE=0` schaltet
das Profil beim direkten Start des Linux-Programms ab.

| Log-Feld in CPU share | Bedeutung |
| --- | --- |
| jit_grant | Erzeugter Code für Adressindex, Berechtigungsprüfung und Vergleich mit der aktuellen Code-Seite |
| jit_body | Übriger erzeugter Code einschließlich Datenzugriffen, Grenzen und Sprüngen |
| chain | Verkettung und Validierung des Folgeblocks |
| dispatch | Aufruf und Rückgabe der nativen Blöcke in rpc_native |
| decoded | Dekodierte Ausführung in rpc_burst |
| compile | Übersetzung innerhalb von j_compile |
| cpu_other | Sonstige Arbeit in arm_exec einschließlich Interpreter und ausgelagerter Hilfsfunktionen |
| host | Außerhalb von arm_exec einschließlich Audio, Synchronisation, Eingabe, Bild und Log |

Die Zeilen `CPU exits` zählen während der Profilierung den jeweils nächsten
Befehl nach bestimmten JIT-Ausstiegen. `unknown` bedeutet fehlende gültige
Zuordnung zum Lesen des Befehls. Die Zähler geben keine Zeit an. Die Felder
SWI, return und PSR von `JIT handoff` sind Teilmengen von planned.

Die Zeilen `CPU detail` schlüsseln die Bereiche chain, cpu_other und host
weiter auf. Darunter stehen die Anteile an der **gesamten** gemessenen CPU-Zeit.
Sie sind in den Summen von `CPU share` bereits enthalten. `snapshot` steht
für die Prüfung veränderlicher Codeblöcke. `rest` erfasst die übrigen
Adressen der jeweiligen Gruppe. Bei Inline-Code zählt die umgebende Funktion.

`CPU budget` unterscheidet beim direkten Blockwechsel ein leeres Restbudget,
einen Restbefehl und größere Reste. `dispatch_short` zählt separat die zu
langen Blöcke ohne passende Kurzform beim Einstieg über C. Die Summen der verbleibenden Befehle
beschreiben Platz bis zur nächsten Grenze. Der Interpreter kann ihn nutzen.
`rearmed` zählt erneuerte Schreibüberwachungen im Profilzeitraum.

## Änderungen der 64er

Die 64er behält den schnelleren Start aus der 63er bei. `Boot timing` misst
ab Beginn des Gastlaufs. `first_poll_ms` bezeichnet die erste Wimp-Abfrage,
`ready_ms` die Freigabe der Eingabe. `timer_laps` und `timer_steps` zeigen,
wie viele identische Timer-Runden und Gastbefehle zusammengefasst wurden.

### Direkte Blockwechsel

Springt ein nativer ARM-Block über ein Register oder einen geladenen PC
zu sich selbst zurück, kann der JIT den schon geprüften Block direkt
erneut ausführen. Dafür müssen Ziel, Modus und Eintrag übereinstimmen und
das Restbudget muss für den ganzen Block ausreichen. Schreibzugriffe auf
dieselbe physische Code-Seite verlassen diesen Pfad auch bei anderer
virtueller Adresse. Andere Ziele und Teilblöcke durchlaufen weiter die
Prüfung der Berechtigungen und des Codes.

### Register und Betriebssystemaufrufe

Der JIT kann jetzt weitere LDM- und STM-Formen für die Benutzerregister
und das Speichern von R15 verarbeiten. Er liest die jeweils aktiven
Registerzuordnungen und prüft vor dem ersten Zugriff den ganzen
Speicherbereich. Bei einer fehlenden Freigabe oder einem Übergang in
einen anderen 1-KiB-Bereich übernimmt die bisherige Ausführung.

Häufige SWI-Aufrufe und Rückkehrbefehle haben kürzere Wege beim Wechsel
der Registerbänke. Aus dem User- und Supervisor-Modus kann die CPU direkt
im Dispatcher in die 32-Bit-Routine des Gastbetriebssystems wechseln.
Der Gast führt alle SWIs weiterhin selbst aus. Auch MSR-Wechsel zwischen
IRQ, SVC, Abort und Undefined im 32-Bit-Modus nutzen die vorhandene
Zuordnung der Benutzerregister. Der Vektor und die Rücksprungadresse werden
bei jedem Aufruf geprüft. Ein bedingter SWI mit erfüllter Bedingung kann
direkt an den vorhandenen Handler gehen. Die Zeile `CPU bridge` zählt
diese Übergaben als `conditional_swi`. Die bisherigen Zähler erfassen
Lesezugriffe (`loads`), Rückkehr per LDM (`ldm`), nachträglich erkannte
Übergaben (`deferred`) und direkte Änderungen des Kontrollregisters
(`control`). Die Zähler können sich überschneiden.

### Uhr auf dem StrongARM-Desktop

`Host clock` zeigt, ob die automatische Auswahl libc oder den direkten
ARM-Aufruf für CLOCK_MONOTONIC verwendet. Die Auflösung bleibt 500 ns.
Ab der ersten Freigabe der Eingabe darf der Host seine Uhr nach einem,
zwei oder drei Abschnitten zu je 200 Befehlen abfragen. Die
Geräteprüfungen innerhalb der Abschnitte bleiben bestehen. Bei Ereignissen,
Audioausgabe, langsameren Abschnitten oder nahen Fristen verkürzt die
64er die Abstände. Bei bestimmten Gerätezugriffen holt sie eine
ausgelassene Abfrage sofort nach. Sie verrechnet die gemessene Zeit.
Eine Unterbrechung durch Linux kann die tatsächliche Latenz erhöhen.

Im 20-s-Profil meldet `CPU cadence` die Zahl der einfachen, doppelten und
dreifachen Abschnitte. `catchups` zählt zusätzliche Abfragen und `saved`
die daraus berechnete Nettoersparnis bei den regelmäßigen Uhrabfragen.
Das ist kein Prozentwert der CPU-Zeit. `slow` zählt Gruppen über 28 µs
je Abschnitt. `max_us` und `grouped_max_us` geben die längsten gemessenen
Abstände insgesamt und innerhalb der zusammengefassten Gruppen an.

Für einen direkten Linux-Start erzwingt `RISCPC_CADENCE=1` die bisherige
Abfrage nach jeweils 200 Befehlen. `RISCPC_CLOCK=libc` wählt libc und
`RISCPC_BOOT_POLL=0` schaltet die Boot-Abkürzung aus. Bei Problemen mit
Ton, Uhr oder Eingabe bitte das Log vor einem Neustart sichern.

## Synthetischer Vergleich

Bei gestopptem Starter das Speed64-ZIP nach `/media/fat/` entpacken und
**Scripts → RiscPC_Speed64** ausführen. Die 14 Programme benötigen
weder ROM noch Festplatte. Das Skript schreibt `games/RiscPC/Speed64.log`.
Pro Test läuft die Reihenfolge 63, 64, 64, 63 mit identischer Befehlszahl.
Das Skript mittelt die Raten harmonisch. Die ersten fünf Tests messen
Sprünge, JIT-Wechsel, SWI-Rückkehr, Statusbefehle und Teilblöcke.
Der sechste Test misst die isolierte Timer-Schleife. Der neue Registertest
prüft 6.435 Abschnitte gegen den Interpreter und misst anschließend
5,2 Millionen Gastbefehle. Nur der Desktop-Lauf misst die Startzeit mit
dem installierten ROM, die adaptive Uhrabfrage und das 15-MIPS-Ziel.
