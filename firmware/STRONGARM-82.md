# RiscPC v0.0.82 · Start im Computer-Menü

Die 82er kombiniert eine neue FPGA-Datei mit einem passenden Linux-Helfer für den Cortex-A9. Er erkennt die 82er am laufenden FPGA-Signal. Er lädt keinen Core nach. Die 81er bleibt als Rückweg installiert. Die beiden Generationen haben unterschiedliche OSD-Kennungen.

## Einrichten

1. Bisherige Logs sichern, RISC OS herunterfahren, **Stop desktop** im OSD und das bisherige **RiscPC_Stop** aufrufen. Ins MiSTer-Hauptmenü wechseln.
2. Den **Inhalt des Ordners MiSTer** nach `/media/fat/` übertragen. Ordner zusammenführen. Bestehende Ordner und andere Cores behalten. Wenn `_Computer/RiscPC_20261226.rbf` schon existiert, die dortige Version zuvor separat sichern. Doku und Quelltexte bleiben auf dem PC.
3. **Scripts → RiscPC_82** einmal öffnen. **Enter** aktiviert den Helfer bis zum Neustart. **A** aktiviert ihn auch für künftige MiSTer-Starts. Bei einem vorhandenen `linux/user-startup.sh` sichert A vor dem Einfügen des markierten Eintrags eine Kopie unter `linux/user-startup.before-icebird82`. Die Startdatei braucht die Unterstützung durch S99user. Der Helfer im Hintergrund nutzt das unveränderte Skript für den Systemstart. Die Datei in Scripts deshalb liegen lassen.
4. **Computer → RiscPC** öffnen. Bei mehreren Versionen die Datei `RiscPC_20261226.rbf` wählen. Auf dem Startbild muss **V0.0.82** stehen. **F12 → Start desktop** wählen. Die vertraute Hauptmessung verwendet **StrongARM 128M**, **HD4-46**, **Data Off**, **Diagnostics Off** und **Source Auto**.
5. RISC OS vor dem Beenden herunterfahren. Dann **F12 → Stop desktop**. Auf dem Startbild ist eine neue Auswahl möglich. Für den nächsten Core ganz normal ins MiSTer-Menü zurückkehren. Bei diesem Startweg entfällt der zusätzliche Stopp per Skript.

Der automatische Start aktiviert den Helfer. Der Rechner selbst bleibt bis zur Auswahl in Computer und F12 aus. **E** im selben Skript beendet den Helfer im Hauptmenü und entfernt den eigenen unveränderten Autostart-Eintrag. Ein bearbeiteter Eintrag wird zum Schutz anderer Einstellungen nicht überschrieben. Bei einer erneuten Installation einer geänderten ARM-Version den Helfer zuvor mit E beenden oder den MiSTer neu starten.

## Platten und Profile

Basis ist das eingerichtete `games/RiscPC/` mit eigener englischer `RISCOS.ROM` 3.70 und der 128-MiB-Icebird-Platte. Die 82er bringt keine ROMs oder Platten mit.

| Boot :4 | Datei relativ zu games/RiscPC | Für StrongARM 128M |
| --- | --- | --- |
| HD4-46 | HD4-46.hdf | UniBoot 0.26, 132 KiB AddToRMA und 800 × 600 |
| HD4-Plus | Bench81/HD4-Plus.hdf | Aus dem optionalen HD4-Plus-Update, gleiche Einstellungen |
| HD4 | HD4.hdf | Eigene Platteneinstellungen |
| Editors | Editors.hdf | Prüft zusätzlich den Namen der Editor-Platte |

Eine fehlende Platte wird nicht ersetzt. Auf Platte 5 sind Off, Demos.hdf, Pouet.hdf oder HD5.hdf möglich. Der zweite Datenträger ist schreibgeschützt. ARM610 und ARM710 verwenden wie bisher eigene ROMs, falls vorhanden. StrongARM 256M benötigt ein kompatibles RISCOS256.ROM. Diese drei Profile übernehmen die Startdateien der Platte ohne SVGA-Eingriff.

**Alle Starts über das 82er-OSD sind temporär.** Platte 4 wird nur lesend geöffnet. Geänderte Sektoren bleiben bis zum Ende der Sitzung im RAM. Die Obergrenze von 8 MiB umfasst die beiden ggf. vorbereiteten Startsektoren. Bei Erschöpfung meldet das Laufwerk einen Schreibfehler. Keine größeren Installationen oder dauerhaften Spielstände einplanen. Es entsteht keine 128-MiB-Arbeitsdatei und kein Laufordner pro Start. Der automatische IceBench-Export braucht weiterhin seinen eigenen 81er-Startweg mit Arbeitskopie.

## Vergleich mit der 81er

1. HD4-46 wie oben starten, 800 × 600 drei Minuten ohne Eingabe laufen lassen. ZERO G unmittelbar in 16 Bit starten, durchlaufen lassen, nach Rückkehr zehn Sekunden warten und herunterfahren. **Stop desktop**. Auf das Startbild und wieder verfügbares Start desktop warten.
2. Für den Diagnoselauf **Diagnostics → Profile** einstellen. Eine Minute am ruhenden Desktop genügt. ZERO G wiederholen und danach für normale Starts wieder **Off** wählen.
3. Im Ordner `games/RiscPC/Icebird/` liegen die letzten abgeschlossenen Protokolle. `RMA82.log` enthält den normalen Hauptlauf, `Profile82.log` den letzten Diagnoselauf. Für HD4-Plus mit StrongARM 128M und ausgeschalteter Diagnose gilt `Games82.log`, für andere Maschinen `OSD82.log`. Pro Typ wird die bisherige Kopie beim nächsten Abschluss ersetzt. Vor einem weiteren Lauf derselben Art via Directory Opus sichern. Bei einem langen Lauf können zusätzlich die rotierenden Dateien `games/RiscPC/RiscPC.log` und `RiscPC.prev.log` nötig sein. Der bisherige FTP-Transfer kennt den neuen Unterordner eventuell noch nicht.
4. Das Menüprotokoll `Icebird/Menu.log` hilft bei Startproblemen. Bei einem sehr schnellen Wechsel kann der Helfer die Rückkehr übersehen. Eine Sekunde im Hauptmenü warten und dann neu auswählen. Keine alten Startskripte parallel ausführen.

## Was wir prüfen

- Der JIT kann bei passenden Blöcken 12 bis 19 Restbefehle in größeren Teilstücken abarbeiten. Die Prüfung des Restbudgets bleibt bestehen. Short82 zeigt die neuen Einsätze und häufige geplante Rückgaben im Profil.
- Bei laufendem Audio können häufig wiederkehrende lineare Codeblöcke nach einem Schreibschub einen neuen Überwachungsversuch erhalten. Die aktuelle Speicherzuordnung und alle Befehle werden geprüft. Watch82 zeigt Versuche und erfolgreiche Reaktivierungen.
- Die Referenz aus RMA81 beträgt 19,375 Desktop-MIPS, 3,951 sichtbare Änderungen pro Sekunde ab Tonstart und null erfasste PCM-Lücken. Für einen fairen Vergleich dieselbe Platte und denselben Ablauf verwenden. Synthetische Messungen unter QEMU erlauben keine direkte Prognose der MiSTer-Geschwindigkeit.

Der MiSTer-Startmechanismus ist in der [MiSTer-Dokumentation](https://mister-devel.github.io/MkDocs_MiSTer/advanced/network/) beschrieben. Die Linux-Systemdateien und MiSTer.ini bleiben unverändert.
