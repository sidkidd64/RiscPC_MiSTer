# StrongARM v0.0.61 auf dem MiSTer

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
3. **Scripts → RiscPC_Start** ausführen. Für den Vergleich mit der 60er
   StrongARM, 128 MiB, HD4-46, keine zweite Platte und 640 × 480 mit 256
   Farben verwenden. Nach **Start desktop** den Desktop drei Minuten lang
   ohne Tastatur oder Maus stehen lassen. Die Uhr läuft ab aktiver Wimp-
   Ausgabe mit Bestätigungen vom FPGA.
4. Über RISC OS herunterfahren und im OSD **Stop desktop** wählen. Dann
   **Scripts → RiscPC_Result** aufrufen. Bei einem ruhigen Profil zeigt
   das Skript die beiden größten Zeitanteile. Das Protokoll liegt in
   `games/RiscPC/RiscPC.log`. Vor dem nächsten Start sichern.
5. Für die Rückkehr zur v0.0.60 den Starter beenden wie in Schritt 1 und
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
langen Blöcke beim Einstieg über C. Die Summen der verbleibenden Befehle
beschreiben Platz bis zur nächsten Grenze. Der Interpreter kann ihn nutzen.
`rearmed` zählt erneuerte Schreibüberwachungen im Profilzeitraum.

## Was sich am JIT ändert

Der Übersetzer kann mehrere Statusbefehle und die folgenden Operationen
in einem ARM-Block zusammenhalten. Dazu gehören Schreibzugriffe auf die
Flags und das SPSR sowie Vergleiche mit P-Bit. Im 26-Bit-Modus können auch
privilegierte Rücksprünge mit MOVS oder LDM mit gesetztem S-Bit direkt
weiterlaufen, wenn die Registerbank gleich bleibt. Vor einem Bankwechsel
oder einer kritischen Änderung bei anstehendem Interrupt geht die Kontrolle
zurück an RPCEmu. Bei LDM wird das Ziel vor dem ersten Registerzugriff
auf Änderungen der Bank geprüft.

Nach einem Schreibzugriff auf eine überwachte RAM-Seite darf ein linearer
Block die Überwachung einmal erneuern. Dafür müssen beim Einstieg über C
32 Vergleiche aller Befehle auf derselben physischen Seite gelingen.
Der nächste Schreibzugriff widerruft sie erneut. Sprungspuren sind ausgenommen.

## Synthetischer Vergleich

Bei gestopptem Starter das Speed61-ZIP nach `/media/fat/` entpacken und
**Scripts → RiscPC_Speed61** ausführen. Die acht Testprogramme enthalten
beide CPU-Versionen und benötigen weder ROM noch Festplatte. Das Skript
schreibt nach `games/RiscPC/Speed61.log`. Bei jedem Test gilt die Reihenfolge
60, 61, 61, 60 mit identischer Befehlszahl. Das Skript mittelt die Raten
harmonisch. Die vier Tests messen Sprünge, JIT-Wechsel, SWI-Rückkehr und
Statusbefehle. Die Desktop-Leistung wird getrennt auf dem MiSTer gemessen.
