# StrongARM v0.0.63 auf dem MiSTer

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
3. **Scripts → RiscPC_Start** ausführen. Für den Vergleich mit der 62er
   StrongARM, 128 MiB, HD4-46, keine zweite Platte und 640 × 480 mit 256
   Farben verwenden. Nach **Start desktop** den Desktop drei Minuten lang
   ohne Tastatur oder Maus stehen lassen. Die Uhr läuft ab aktiver Wimp-
   Ausgabe mit Bestätigungen vom FPGA.
4. Über RISC OS herunterfahren und im OSD **Stop desktop** wählen. Dann
   **Scripts → RiscPC_Result** aufrufen. Bei einem ruhigen Profil zeigt
   das Skript die beiden größten Zeitanteile. Außerdem zeigt es die Zeit bis zur
   ersten Wimp-Abfrage und zur Freigabe der Eingabe an. Das Protokoll liegt in
   `games/RiscPC/RiscPC.log`. Vor dem nächsten Start sichern.
5. Für die Rückkehr zur v0.0.62 den Starter beenden wie in Schritt 1 und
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

## Änderungen der 63er

* Beim Wechsel zu veränderlichem ARM-Code prüft der JIT den gespeicherten
  Code in Vierergruppen und den Rest wortgenau. Die Berechtigungsprüfung
  und der Vergleich aller Befehle bleiben aktiv.
* Bei bestimmten LDR- und LDRB-Ausstiegen übernimmt der Interpreter den
  Ladebefehl direkt. Bei geeigneten LDM-Rückkehrbefehlen mit PC und
  Statuswiederherstellung kann der JIT an die vorhandene LDM-Routine
  übergeben. Die Zeile `CPU bridge` zählt diese Übergaben unter `loads` und
  `ldm`. `deferred` zählt nachträglich erkannte Übergaben und kann sich mit
  anderen Zählern überschneiden. Bei einfachen MSR CPSR_c zwischen
  32-Bit-Ausnahmemodi mit gleichen Zugriffsrechten kann der Dispatcher
  direkt zum nächsten Block wechseln. `control` zählt diese Fälle.
  Die Werte sind Ereignisse im Profilfenster.
* Der StrongARM-Desktop vergleicht pro Start zwölf Paare von je 256
  Abfragen von CLOCK_MONOTONIC. Der direkte ARM-Linux-Aufruf muss in
  mindestens acht Paaren gewinnen und im Median mindestens fünf Prozent
  Zeit sparen. Bei Fehlern übernimmt libc. Die Zeile `Host clock` nennt den
  gewählten Weg und die Kosten in ns. Auflösung (500 ns) und Zeitabgleich
  (200 Gastbefehle) bleiben gleich. `RISCPC_CLOCK=libc` erzwingt libc.
* Beim StrongARM-Start erkennt die CPU eine wiederholte Timer-0-Abfrage.
  Nach echten IOMD-Zugriffen und Prüfung der vier Befehle fasst sie nur
  vollständige, unveränderte Durchläufe bis zur nächsten Gerätegrenze
  zusammen. Interrupts und geänderte Operanden beenden die Abkürzung.
  Mit dem Desktop endet die Erkennung. `RISCPC_BOOT_POLL=0` schaltet sie
  ab. Die beiden Umgebungsvariablen gelten für den direkten Linux-Start.

`Boot timing` misst ab Beginn des Gastlaufs. `first_poll_ms` bezeichnet den
ersten Wimp_Poll oder Wimp_PollIdle, `ready_ms` die Freigabe der Eingabe.
`steps` zählt Gastbefehle bis dahin. `timer_laps` und `timer_steps` zeigen,
wie viele identische Runden und Befehle zusammengefasst wurden. Null ist
möglich, wenn das verwendete ROM eine andere Schleife ausführt. Das Laden
des FPGA und die Zeit im OSD sind in beiden Zeitwerten ausgenommen.

## Synthetischer Vergleich

Bei gestopptem Starter das Speed63-ZIP nach `/media/fat/` entpacken und
**Scripts → RiscPC_Speed63** ausführen. Die zwölf Programme benötigen
weder ROM noch Festplatte. Das Skript schreibt `games/RiscPC/Speed63.log`.
Pro Test läuft die Reihenfolge 62, 63, 63, 62 mit identischer Befehlszahl.
Das Skript mittelt die Raten harmonisch. Die ersten fünf Tests messen
Sprünge, JIT-Wechsel, SWI-Rückkehr, Statusbefehle und Teilblöcke.
Der sechste Test prüft 6.000 Abschnitte einer isolierten Timer-Schleife
gegen den Interpreter. Er enthält weder Festplattenzugriffe noch einen
vollständigen Start. Nur der Desktop-Lauf misst die Startzeit mit dem
installierten ROM, die automatische Wahl der Uhr und das 15-MIPS-Ziel.
