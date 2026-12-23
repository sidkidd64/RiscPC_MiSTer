# StrongARM v0.0.67 auf dem MiSTer

Die 67er ist ein CPU-Test für das bestehende OSD ab v0.0.57. Der Starter,
die RiscPC.rbf und die Audioausgabe bleiben unverändert.

## Test auf der SD-Karte

1. RISC OS herunterfahren, im OSD **Stop desktop** wählen und im
   MiSTer-Hauptmenü **Scripts → RiscPC_Stop** ausführen. Die bisherigen
   Logs sichern. Auch `riscpc-desktop`, `Scripts/RiscPC_Result.sh` und
   `Scripts/RiscPC_Benchmark.sh` für die Rückkehr zur 66er sichern.
2. Beide SD-ZIPs nach `/media/fat/` entpacken. Beim vollständigen
   GitHub-Artefakt den Inhalt von `SD/` verwenden. Bei gestopptem
   Starter zuerst **Scripts → RiscPC_Speed67** ausführen.
3. **Scripts → RiscPC_Start** starten. Im OSD StrongARM, 128 MiB,
   HD4-46 und bei Bedarf dieselbe Datenplatte wie beim letzten Test
   wählen. Desktop mit 640 × 480 Pixeln und 256 Farben starten.
   Ab dem sichtbaren Desktop sechs Minuten ohne Eingaben warten.
4. Dann die Demos in derselben Reihenfolge wie beim letzten Mal testen.
   ZERO G mindestens zwei Minuten ab Musikbeginn laufen lassen.
   Auf Tonhöhe, Unterbrechungen und Animationen achten. Zum Desktop
   zurückkehren und ein paar Sekunden warten.
5. Herunterfahren und **Stop desktop** wählen. Über **RiscPC_Result**
   die Messung ansehen. Vor dem nächsten Start `games/RiscPC/RiscPC.log`
   und `games/RiscPC/Speed67.log` sichern.
6. Zum Zurückwechseln wie in Schritt 1 stoppen und die drei gesicherten
   Dateien zurückkopieren. Die eigenständigen Speed67-Dateien dürfen bleiben.

## CPU und Sound

- Auf dem Desktop bleiben der zweite Leseeintrag und die Uhrsteuerung
  der 66er aktiv. Bei vielen Datenzugriffen neben ausführbarem Code
  zählt die 67er die ausstehenden Schreibzugriffe über Abschnittsgrenzen
  hinweg. Ein Zugriff pro 200 Befehle wird abgebaut. Beim achten
  ausstehenden Zugriff endet die Überwachung. Die betroffenen linearen
  Blöcke prüfen danach ihre Befehle wieder einzeln gegen den gespeicherten
  Stand. Überschneidungen und Seitentabellen bleiben sofort geschützt.
- Bei maskiertem IRQ dürfen 26-Bit-Blöcke verkettet bleiben. Das letzte
  KiB des 26-Bit-Adressraums bleibt wegen des möglichen Übertrags in
  die Interruptbits von R15 von der JIT-Übersetzung ausgenommen.
  Die Geräteprüfungen nach jeweils 100 Befehlen bleiben erhalten.
- Auf dem StrongARM startet das Stream-Profil bei drei frischen
  seriellen Sound-DMA-Bänken ab 32 kHz mit höchstens 100 ms Abstand.
  Es setzt eine zuvor aktive niedrigere Rate oder ein Nutzsignal voraus.
  Das gilt auch für andere Programme mit dieser Art der Tonwiedergabe.
  Eine Rückkehr zur niedrigen Rate mit Wimp-Aktivität beendet das Profil
  nach 250 ms, ein Ausbleiben der Bänke nach 1,5 s. Das gilt auch bei
  anhaltender Stille mit erneuter Wimp-Aktivität.
- Beim Wechsel werden zwischen zwei CPU-Abschnitten die Übersetzungen
  und Adressfreigaben verworfen. Ein kurzes Aufwärmen des JIT ist möglich.
  Im Stream-Profil gelten wie bei der 64er ein Leseeintrag, Rückkehr
  zur Befehlsprüfung schon beim ersten Schreiben auf eine Codeseite,
  konservative Statuswechsel sowie höchstens drei Abschnitte je Uhrabfrage.
  Bei laufender Wiedergabe bleiben die engeren Audiogrenzen gültig.
  Zum Gegenversuch kann man bei gestopptem Starter per SSH
  `RISCPC_STREAM=0 sh /media/fat/Scripts/RiscPC_Start.sh` nutzen.
  Dieser Lauf behält die beiden allgemeinen JIT-Verbesserungen.

## Messungen

Die initiale Desktop-Serie und der Dauertest entsprechen der 66er.
Für ein Ja müssen mindestens zehn zusammenhängende ruhige Fenster
von je 30 Sekunden einzeln 15 MIPS erreichen. Eine Stream-Phase beendet
die Serie auch bei unveränderter Auflösung. `CPU stream` markiert die
Übergänge. RiscPC_Result zeigt die Summe der PCM-Lücken zwischen vollständigen
Ein- und Austritten. `JIT stream` zeigt disjunkte Schreibzugriffe mit
beibehaltener oder aufgehobener Überwachung, direkte Ladeausstiege und
eine Stichprobe der Ausstiegsarten bei etwa jedem 1021. ungeplanten
Guard. Zur Beurteilung die Live- und SD0-Intervalle gemeinsam ansehen.

Speed67 vergleicht zehn synthetische Gastprogramme je zweimal in der
Reihenfolge 64, 65, 66, 67, 67, 66, 65, 64. Der Ton- und Grafiktest
fügt vor und nach der 67er das Desktop-Profil 67d ein. Die Ergebnisse
sind harmonische Mittel je Programm. Die 1.600 Kontrollfenster und
die 4.600.000 gemessenen Befehle verwenden eigene Testdaten mit
Mischoperationen, VRAM, überlappenden Adressabbildungen und IRQs.
Der Test enthält weder die Demo noch ein ROM. Nur der reale MiSTer-Lauf
kann Wiedergabe und Desktop-Geschwindigkeit bestätigen.
