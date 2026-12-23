# StrongARM v0.0.65 auf dem MiSTer

Die CPU-Testversion setzt die funktionierende v0.0.57 mit ihrem OSD, ihrem
Starter und ihrer RiscPC.rbf voraus. Die Profile, die Taktquelle und das
FPGA-Design bleiben gleich. ROMs und Festplatten sind nicht enthalten.

## Desktop messen

1. RISC OS herunterfahren, die Bestätigung abwarten, im OSD **Stop desktop**
   wählen und ins MiSTer-Hauptmenü wechseln. Einen wartenden Starter mit
   **Scripts → RiscPC_Stop** beenden. Die bisherige Datei
   `/media/fat/riscpc-desktop` und die beiden in Schritt 2 genannten Skripte sichern.
2. Das Desktop-ZIP direkt nach `/media/fat/` entpacken. Es enthält
   `riscpc-desktop`, `Scripts/RiscPC_Result.sh` und `Scripts/RiscPC_Benchmark.sh`.
   Beim vollständigen CI-Archiv ist `SD/` das Wurzelverzeichnis dieser Dateien.
3. **Scripts → RiscPC_Start** ausführen. Für den Vergleich mit der 64er
   StrongARM, 128 MiB, HD4-46, keine zweite Platte und 640 × 480 mit 256
   Farben verwenden. Nach **Start desktop** den Desktop drei Minuten lang
   ohne Tastatur oder Maus stehen lassen. Die Uhr läuft ab aktiver Wimp-
   Ausgabe mit Bestätigungen vom FPGA.
4. Über RISC OS herunterfahren und im OSD **Stop desktop** wählen. Dann
   **Scripts → RiscPC_Result** aufrufen. Bei einem ruhigen Profil zeigt
   das Skript die beiden größten Zeitanteile. Außerdem zeigt es die Zeit bis zur
   ersten Wimp-Abfrage und zur Freigabe der Eingabe an. Das Protokoll liegt in
   `games/RiscPC/RiscPC.log`. Vor dem nächsten Start sichern.
5. Für die Rückkehr zur v0.0.64 den Starter beenden wie in Schritt 1 und
   die drei gesicherten Dateien zurückkopieren.

Der Messlauf hat 15 s Vorlauf und 20 s Profilierung. Erst danach zählen
die 30-s-Fenster. Für das Ergebnis müssen drei vollständige Fenster
hintereinander ohne Eingaben und ohne zusätzliche Wimp-Polls vorliegen.
Die Summe der Gastbefehle geteilt durch die Summe der Zeiten bestimmt
die MIPS. Für 15 MIPS sind mindestens 15.000 Schritte pro Millisekunde nötig.
Ein aktives Programm im Vordergrund kann die Messung verändern.

Die 65er wertet nur die erste ununterbrochene Serie aus. Nach einer Eingabe
oder einem zusätzlichen Wimp-Poll in einem Messfenster, einem Wechsel aus dem
Messmodus oder einer Lücke bei den Bildbestätigungen bleibt das letzte
vollständige Ergebnis erhalten. Eine Demo kann in derselben Auflösung
laufen und eine andere Befehlsrate erreichen. Das Skript meldet das letzte
30-s-Fenster deshalb separat. Es erkennt keine Programmnamen. Für den
Vergleich bitte den Desktop bis zum Ende der drei Minuten unberührt lassen.

Die Zeile `Fenster ab 15 MIPS` zählt alle vollständigen Fenster der ersten
Serie, die einzeln die Grenze erreichen. `Desktop-Ziel` verwendet wie bisher
die Befehlszahl und Dauer der letzten drei gültigen Fenster. Ein Mittelwert
über der Grenze kann einzelne langsamere Fenster enthalten.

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

## Änderungen der 65er

### Blockwechsel und Codeprüfung

Der JIT behält die geprüfte Zuordnung der aktiven 1-KiB-Seite auch beim
Wechsel zwischen verschiedenen Blöcken. Er prüft für jedes Sprungziel
weiterhin die Adresse, den Modus, das Restbudget und das physische
Speicherziel. Für andere Seiten prüft er die vollständige Freigabe.
Ein Zugriff über eine andere virtuelle Adresse erhält dadurch keine
zusätzlichen Rechte.

Die Schreibüberwachung markiert 32-Byte-Bereiche mit ausführbarem Code im
physischen RAM. Verstreute Änderungen außerhalb dieser Bereiche dürfen die
Überwachung erhalten. Ein Treffer, ein Zugriff auf eine Übersetzungstabelle
oder eine Serie von acht Schreibzugriffen innerhalb eines CPU-Abschnitts
führt zur erneuten Prüfung. Für nicht überwachte Blöcke bleibt der Vergleich
der Befehlswörter erhalten.

### Status und Rückkehr

Der JIT kann MSR-Schreibzugriffe auf das Kontrollfeld des CPSR direkt im
Block ausführen, wenn die Registerbank und die Befehlsbreite gleich bleiben
und kein Ereignis aussteht. Für geschützte 26-Bit-Rücksprünge über MOVS und
LDM mit PSR-Wiederherstellung kann er den aktuellen Befehl direkt an die
bestehenden Handler geben. Diese prüfen die Register und den Speicher erneut.
Bei einem unmittelbaren, unbedingten Bankwechsel kann der Übersetzer direkt
diesen Weg wählen. Für Benutzerregister-Transfers ermittelt er zur Laufzeit
die Basis der Register R8 bis R12 und R13 bis R14 jeweils nur einmal.

Die Zeile `CPU reuse` enthält Zähler aus dem 20-Sekunden-Profil.

| Feld | Bedeutung |
| --- | --- |
| kept | Schreibzugriffe außerhalb des überwachten Codes, die die Überwachung erhalten |
| restore | Übergaben nach einer Rückkehrprüfung an die MOVS- oder LDM-Routine |
| read_fill | Neu belegte Zuordnungen für Datenlesezugriffe |
| read_conflict | Davon Zuordnungen, die einen anderen gültigen Eintrag ersetzen |
| read_io | Nicht durch normalen Speicher gedeckte Lesezugriffe im gemeinsamen Speicherpfad |

Die Zähler messen Ereignisse. Eine Übergabe kann bei fehlender Freigabe
noch an den Interpreter gehen. Die letzten drei Felder erfassen auch
Lesezugriffe außerhalb des JIT. Die Zeilen `CPU bridge`, `CPU partial`
und `Boot timing` bleiben zum Vergleich mit der 64er erhalten.

### Uhr auf dem StrongARM-Desktop

`Host clock` zeigt, ob die automatische Auswahl libc oder den direkten
ARM-Aufruf für CLOCK_MONOTONIC verwendet. Die Auflösung bleibt 500 ns.
Ab der ersten Freigabe der Eingabe darf der Host seine Uhr nach einem,
zwei oder drei Abschnitten zu je 200 Befehlen abfragen. Die
Geräteprüfungen innerhalb der Abschnitte bleiben bestehen. Bei Ereignissen,
Audioausgabe, langsameren Abschnitten oder nahen Fristen verkürzt die
65er die Abstände. Bei bestimmten Gerätezugriffen holt sie eine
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

Bei gestopptem Starter das Speed65-ZIP nach `/media/fat/` entpacken und
**Scripts → RiscPC_Speed65** ausführen. Die 16 Programme benötigen weder
ROM noch Festplatte. Das Skript schreibt `games/RiscPC/Speed65.log`.
Pro Test läuft die Reihenfolge 64, 65, 65, 64 mit identischer Befehlszahl.
Es mittelt die Raten harmonisch. Die ersten sieben Tests messen Sprünge,
JIT-Wechsel, SWI-Rückkehr, Statusbefehle, Teilblöcke, die Timer-Schleife
und Registertransfers. Der neue Test für Bankwechsel prüft 600 Abschnitte
gegen den Interpreter. Er misst danach 4,5 Millionen Befehle mit direkten
Sprüngen, Schreibzugriffen über eine zweite Adresse und Rückkehr zwischen
SVC26 und IRQ26. Die Desktop-Messung mit dem installierten ROM bleibt der
Maßstab für das Ziel von 15 MIPS.
