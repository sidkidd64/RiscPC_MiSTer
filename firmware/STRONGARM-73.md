# RiscPC v0.0.73 · VGA, SVGA und True Color auf dem MiSTer

## Installation

Dieser Test für den DE10-Nano verwendet StrongARM, 128 MiB RAM und 2 MiB VRAM.
Vorausgesetzt sind die bisherige Installation mit RiscPC_Stop, die englische
RISCOS.ROM 3.70 und die 128-MiB-Platte HD4-46.hdf mit UniBoot 0.26 und
dem bekannten VGA-Profil. Beide Dateien bleiben unter games/RiscPC.
Vor dem Entpacken mindestens 160 MiB auf der SD-Karte freihalten.

1. Alte Protokolle sichern. RISC OS herunterfahren, im OSD **Stop desktop**
   und anschließend unter Scripts **RiscPC_Stop** wählen. Zum
   MiSTer-Hauptmenü zurückkehren.
2. Das fertige Testpaket nach /media/fat/ entpacken. Die neue RiscPC.rbf
   liegt in games/RiscPC/Compare73 neben cpu73 und auto73.
   Die reguläre Datei in _Computer und RMA72 bleiben erhalten.
   Die Quellcode-ZIP kann geschlossen bleiben.
3. Im MiSTer-Hauptmenü unter Scripts **RiscPC_RMA73** starten.
   Der Starter lädt die Test-RBF selbst. Source auf Auto lassen.
   Die 73er verlangt eine aktuelle Rückmeldung des Grafiksystems.
   Eine alte RBF kann den Test nicht übernehmen.
4. Zum Beenden wie in Schritt 1 vorgehen. Die neue CPU legt das Protokoll
   unter games/RiscPC/Compare73/RMA73.log ab. Bei einem geteilten Lauf
   auch games/RiscPC/RiscPC.prev.log sichern. Die vorherige Messung vor
   einem erneuten Lauf umbenennen. Bei einem Startfehler RiscPC.log sichern.

**Alle Änderungen in der Testkopie gehen nach dem Beenden verloren.**
Beim Start wird die Originalplatte nur gelesen. Wie in der 72er werden
über AddToRMA zusätzlich 132 KiB angefordert. Für RMA73 wird ausschließlich
in der Arbeitskopie das bekannte AKF60-Profil für 800 × 600 in 256 Farben
wiederhergestellt. Bei einer eigenen Bildschirmkonfiguration kann der
Starter den Versuch ablehnen. In diesem Fall **RiscPC_VGA73** verwenden.

## Test auf echter Hardware

* Den sichtbaren Desktop zunächst neun Minuten ohne Eingaben stehen lassen.
  Dann in der RISC-OS-Bildschirmauswahl die angebotenen Farbtiefen testen.
  Zwischen 800 × 600 und 640 × 480 wechseln. Auf Schrift, Farbverläufe,
  Mauszeiger und Fensterbewegungen achten. Die Anzeige des Monitors kann
  die vom MiSTer-Scaler gewählte HDMI-Auflösung melden.
* Nach Rückkehr zu 800 × 600 mit 256 Farben ZERO G direkt starten.
  Den Wechsel zur Demo, Musik, Animation und die Rückkehr zum Desktop prüfen.
  Bei einer Störung die letzte Auflösung und Farbtiefe notieren.
* Für den direkten 72er-Vergleich nach vollständigem Stopp aus dem
  MiSTer-Hauptmenü **RiscPC_VGA73** starten. Dieses Skript verwendet
  dieselbe 73er-RBF, lässt das Startprofil der Arbeitskopie unverändert
  und schreibt Compare73/VGA73.log. Den ruhigen 640 × 480 Desktop mit
  256 Farben ebenfalls neun Minuten messen. Zum Vergleich RMA72
  mit der bisherigen RBF aus dem Hauptmenü starten.
* **RiscPC_Result73** wertet die zuletzt vorhandene RiscPC.log aus.
  Für den Dauertest müssen mindestens zehn volle 30-Sekunden-Fenster
  hintereinander jeweils vor Rundung mindestens 20 MIPS erreichen.
  Eingaben, Streambeginn und Modusänderungen beenden die Reihe.

## Grafik und CPU

Die aktuelle RISC-OS-Auswahl steuert das Raster automatisch. Unterstützt
werden bei beiden Zielauflösungen 1, 2, 4 und 8 Bit mit Palette sowie
16 und 32 Bit über die VIDC20-Farbtabellen. True Color nutzt die 24
RGB-Bits eines 32-Bit-Pixels. Welche Modi RISC OS anbietet, hängt auch
von der geladenen Monitordatei und dem verfügbaren Videospeicher ab.
Andere Auflösungen nutzen weiterhin die bisherigen Kompakt- und
Skalierungswege. 1024 × 768 wird nicht nativ ausgegeben.

Im Log sollen HDMI profile SVGA=1 RGB=1 und in den Zielmodi
HDMI VIDC20 mit output=native erscheinen. HDMI RGB erfasst die Dauer
vollständiger Farbbildumwandlungen und ihrer Übergabe. Das ist bei
800 × 600 in True Color besonders wichtig. Ein vollständiges Bild
belegt 1.920.000 Bytes. Bei ruhigem Bild müssen unveränderte Bereiche
nicht erneut übertragen werden.

Der FPGA läuft mit 40 MHz. SVGA verwendet 1056 × 628 Takte pro Raster,
VGA einen mittleren Pixeltakt von 25,2 MHz über Clock Enable. Der
Audiotakt bleibt unabhängig bei 48 kHz. HDMI mit MiSTer-Scaler ist
der primäre Testweg. Bei analoger VGA-Ausgabe kann die ungleichmäßige
Verteilung der Pixelzeiten sichtbar werden.

Der native StrongARM-Pfad verkürzt den Eintritt in verkettete Blöcke
und gibt den letzten Block direkt zurück. Die 72er bleibt die Referenz.
Die automatisierten Tests verwenden synthetische Gastprogramme und
Bilddaten. Die tatsächliche Desktop-Leistung und die Wiedergabe von ZERO G
sind auf dem MiSTer zu prüfen.
