# RiscPC v0.0.76 · VIDC20 im FPGA

## Installation und erster Test

Für den DE10-Nano mit StrongARM, 128 MiB RAM und 2 MiB VRAM.
Benötigt werden RiscPC_Stop, die englische RISCOS.ROM 3.70 und
HD4-46.hdf (128 MiB mit UniBoot 0.26 und dem bekannten VGA-Profil)
in games/RiscPC. Mindestens 160 MiB auf der SD-Karte freihalten.

1. Logs sichern, RISC OS herunterfahren, im OSD **Stop desktop**
   wählen, unter Scripts **RiscPC_Stop** ausführen und ins
   MiSTer-Hauptmenü zurückkehren.
2. Das äußere ZIP nach /media/fat/ entpacken. Source76.zip bleibt
   geschlossen. Die neue RiscPC.rbf gehört ausschließlich nach
   games/RiscPC/Compare76. Bitte die RBF und das ARM-Programm als
   Paar verwenden. Die 75er und _Computer bleiben unberührt.
3. **Scripts → RiscPC_RMA76** starten. Source auf Auto lassen.
   Die Skripte richten AddToRMA mit 132 KiB in einer gesperrten
   Arbeitskopie ein. **Änderungen an dieser Kopie verfallen beim
   Beenden.**
4. Den 800 × 600-Desktop neun Minuten ohne Eingaben stehen lassen.
   Danach ZERO G direkt starten. Die Demo wählt selbst den passenden
   Modus. Den weißen Balken abwarten. Auf Farbverläufe, Bewegung,
   Cursor, Ton und das Ende achten. Nach Rückkehr zum Desktop noch
   zehn Sekunden warten. Wie in Schritt 1 herunterfahren und stoppen.
5. **RiscPC_Result76** liest das aktuelle RiscPC.log. Vor dem
   nächsten gleichnamigen Start games/RiscPC/Compare76/RMA76.log
   sichern. Bei geteilten Logs auch games/RiscPC/RiscPC.prev.log
   aufheben.

## Vergleich

| Skript | Desktop | 320 × 480 mit 16 Bit |
| --- | --- | --- |
| RiscPC_RMA76 | 800 × 600 | VIDC20-Pixeldaten, Farbauswahl und Cursor im FPGA |
| RiscPC_Palette76 | 800 × 600 | RGB332 wie in der 75er |
| RiscPC_VGA76 | 640 × 480 | wie RMA76 |

Palette76 nutzt dieselbe CPU und RBF wie RMA76. Es schaltet die
Bildaufbereitung für diesen Modus auf den bisherigen Weg zurück.
Für diesen optionalen Test Palette76.log separat sichern oder das
aktuelle RiscPC.log vor einem weiteren Start übertragen. VGA76 ist
für den Vergleich bei anderer Desktop-Auflösung gedacht.

Im Log zeigt VIDC16=1 die verfügbare und aktivierte Fähigkeit.
Erst output=vidc16-640x480 bei 320x480 16bpp oder output=vidc16 in
den Live-Zeilen belegt den tatsächlich benutzten Weg. Bei deaktivierter
Funktion erscheint dort scaled-640x480 bzw. scaled. Der 8-Bit-Desktop
und die bisherigen nativen RGB-Modi behalten ihre Ausgabewege.

## Technik

Das 75er CPU-Backend, die Uhren und die Audioregeln bleiben erhalten.
Der FPGA meldet die Fähigkeit im Profilbit 7 bei frischem Herzschlag.
Die Bits 0 bis 5 bleiben die OSD-Auswahl. Ein altes Profil ohne diese
Fähigkeit erhält keine Aufträge im neuen Format.

Befehl 0x56 nutzt die beiden VGA-Puffer. Auf 307.200 Byte originale
16-Bit-Pixel folgen 5.120 Byte Metadaten. Die ersten 1.024 Byte
enthalten die VIDC20-Tabelle als 256 Einträge 0x00BBGGRR. Dann folgen
256 Byte für die X-Position und drei Cursorfarben 0x00RRGGBB mit
Reserve sowie 480 Zeilen mit je 32 Cursorwerten zu zwei Bit.
Cursorwert null ist transparent. Das ARM-Programm begrenzt die Zeilen
auf den sichtbaren Bereich. Die Logik wählt die drei Kanäle aus den
überlappenden Indizes 7..0, 11..4 und 15..8 und verdoppelt die
Pixel horizontal. Palette und Cursor wechseln mit dem Bildpuffer.

Bei 60 Hz bleibt die reine Pixeldatenrate bei 18,432 MB/s. Zusätzlich
liest die Logik je neuem Auftrag 4.096 Byte mehr Metadaten als auf
dem RGB332-Weg. Das ergibt bei 60 Aufträgen/s rund 0,246 MB/s mehr.
Die tatsächliche Gesamtlast hängt auch von HPS-Schreibzugriffen ab.

Motion75 vergleicht bestätigte Ausgabebilder nach Berücksichtigung
von Farbtabellen und Cursor. Kleine Änderungen können jetzt sichtbar
sein, die im RGB332-Modus verschwanden. Änderungen pro Sekunde sind
deshalb kein direkter Vergleich der internen Animationsrate. Sound75
trennt Vorlauf, Signalspanne und Nachlauf. Für PCM-Lücken zählt die
Differenz zwischen den beiden CPU-stream-Zeilen eines vollständigen
Laufs. Für das Desktop-Ziel zählen mindestens zehn zusammenhängende
ruhige 30-Sekunden-Fenster, jedes bei mindestens 20 MIPS vor Rundung.
