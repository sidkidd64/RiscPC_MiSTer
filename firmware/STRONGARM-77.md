# RiscPC v0.0.77 · StrongARM und ZERO G

## Erster Durchlauf

Für den DE10-Nano mit StrongARM, 128 MiB RAM und 2 MiB VRAM.
Vorausgesetzt sind das vorhandene Skript RiscPC_Stop, die englische
RISCOS.ROM 3.70 und HD4-46.hdf (128 MiB mit UniBoot 0.26 und dem
bekannten VGA-Profil) in games/RiscPC. 160 MiB auf der SD-Karte freihalten.

1. Alte Logs sichern, RISC OS herunterfahren, im OSD **Stop desktop**
   wählen, **Scripts → RiscPC_Stop** ausführen und ins MiSTer-Hauptmenü
   zurückkehren.
2. Das äußere Paket RiscPC-v0.0.77-RMA77.zip nach /media/fat/ entpacken.
   Source77.zip bleibt geschlossen. Die mitgelieferte RiscPC.rbf ist
   bytegleich zur 76er und bleibt in games/RiscPC/Compare77. Die
   vorhandenen Verzeichnisse Compare76 und _Computer bleiben unberührt.
3. **Scripts → RiscPC_RMA77** starten. Source auf Auto lassen.
   Die Skripte richten AddToRMA mit 132 KiB in einer gesperrten
   Arbeitskopie der Platte ein. **Änderungen in der Arbeitskopie
   verfallen beim Beenden.**
4. Den 800 × 600-Desktop neun Minuten ohne Eingaben stehen lassen.
   ZERO G direkt starten. Die Demo wählt selbst 320 × 480 mit 16 Bit.
   Den weißen Balken abwarten. Auf Farbverläufe, Bewegung, Ton und das
   Ende achten. Nach Rückkehr zum Desktop noch zehn Sekunden warten.
   Wie in Schritt 1 herunterfahren und stoppen.
5. **RiscPC_Result77** liest das aktuelle RiscPC.log. Vor dem nächsten
   gleichnamigen Start games/RiscPC/Compare77/RMA77.log sichern. Bei
   geteilten Logs auch games/RiscPC/RiscPC.prev.log aufheben.

## Optionale Vergleiche

| Skript | Desktop | ARM-Programm | Linux-Zuordnung |
| --- | --- | --- | --- |
| RiscPC_RMA77 | 800 × 600 | cpu77 | CPU 0 oder 1 |
| RiscPC_Pin77 | 800 × 600 | cpu77 | CPU 0 angefordert |
| RiscPC_Control77 | 800 × 600 | ctrl77 mit 76er JIT und Timer-Verhalten | CPU 0 oder 1 |
| RiscPC_VGA77 | 640 × 480 | cpu77 | CPU 0 oder 1 |

Bei Pin77 denselben Ablauf wiederholen. Pin77 ändert ausschließlich
die Maske des Emulatorprozesses. Affinity77 protokolliert die tatsächlich
erlaubten CPUs. Nur effective=0 mit fallback=0 bei Pin77 belegt die
gewünschte Bindung. Die freie Maske bedeutet, dass Linux den Thread auf
beiden Kernen einplanen darf. Bei einem Fehler läuft der Test mit der
verfügbaren Maske weiter. Main, Bootkonfiguration und IRQ-Zuordnung
bleiben unverändert.

Control77 dient der Eingrenzung bei Rückschritten. Es nutzt die
77er-Startumgebung mit den alten Verkettungsregeln, deaktivierten
Sprungvorhersagen für MOV pc,Rm und der bisherigen Uhrensynchronisation.
Für den direkten Vergleich mit der Originalversion bleibt RMA76 verfügbar.
Alle vier Profile speichern unter ihrem jeweiligen Namen in Compare77.
Wenn ein Log-Werkzeug Pin77.log oder Control77.log nicht kennt, vor
dem nächsten Start das aktuelle RiscPC.log sichern oder senden.

## Auswertung

* Desktop-Fenster nach Zeit gewichten. Für dauerhaft 20 MIPS müssen
  mindestens zehn aufeinanderfolgende ruhige Fenster von je 30 Sekunden
  vor Rundung mindestens 20 MIPS liefern.
* JIT77 zeigt die aktiven Optimierungen. Für kurze indirekte Sprünge
  innerhalb einer 1-KiB-Freigabe prüft die CPU die echte Zieladresse
  jedes Mal. Neue Zielpfade bleiben auf ROM begrenzt. Bereits geprüfte
  lineare Schleifen dürfen sich im RAM wiederholen. Eine Abweichung
  führt zurück zur normalen Verkettung. Der schnelle Übergang prüft
  weiterhin Budget, Seitenfreigabe und Speicherzuordnung.
* Bei der 16-Bit-Ausgabe zieht die CPU die IOMD-Timer und den Bildtakt
  auf den bereits gemessenen Zeitpunkt am Ende der Bildübergabe nach.
  IRQ77 zählt Synchronisationen, Timer- und Bildereignisse und neu
  gesetzte IRQ-Signale. max_gap_us ist der größte Abstand seit dem
  vorigen Uhrenabgleich, keine Messung der Antwortzeit des Gastes.
* output=vidc16 bestätigt die Farbverarbeitung im FPGA. Motion75 zählt
  Änderungen bestätigter Bilder einschließlich Palette und Cursor.
  Diese Rate kann von internen Animations-FPS und der 60-Hz-Ausgabe
  abweichen. Den Vorlauf bis zum ersten Signal separat betrachten.
  Für PCM-Lücken die Differenz der Zähler im vollständigen Stream nehmen.

## Build

Der ARM-Workflow vergleicht mit 31aea5606eb6b5c00760f09151887f315cb5a2b0.
Für ctrl77 kommt beim Kompilieren -DRPC_CHAIN76 hinzu und der Launcher
setzt RISCPC_BASE77=1. Das GitHub-ARM-Artefakt enthält die ARM-Dateien.
Zum Komplettpaket gehört die RBF des unveränderten FPGA-Stands v0.0.76
mit SHA-256 0370855617e6d7c87630d5e0d164c2083c144ddeb72c8aeb8df9927f331e70f5.
Das Paket enthält Quelltexte und Lizenztexte, keine ROMs oder Platten.
