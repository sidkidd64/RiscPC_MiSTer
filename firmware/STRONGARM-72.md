# RiscPC v0.0.72 auf dem MiSTer

## Zuerst nur RMA72

Dieser Versuch verwendet die vorhandene RiscPC.rbf und die OSD-Startdateien ab
v0.0.57. Er ist für den StrongARM mit 128 MiB RAM, 2 MiB VRAM, englischem
RISC OS 3.70 und der 128-MiB-Platte HD4-46.hdf mit UniBoot 0.26 vorgesehen.
RISCOS.ROM und HD4-46.hdf bleiben unter games/RiscPC. Für die Arbeitskopie
und Protokolle mindestens 150 MiB freihalten.

1. RISC OS herunterfahren, im OSD **Stop desktop** wählen und danach
   **RiscPC_Stop** ausführen. Bisherige Messprotokolle sichern.
2. Nur das RMA72-Paket nach /media/fat/ entpacken. Es enthält den Starter
   Scripts/RiscPC_RMA72.sh und games/RiscPC/Compare72 mit cpu72 und auto72.
   Im vollständigen GitHub-Archiv liegen diese Dateien unter SD/.
3. Im MiSTer-Menü über Scripts direkt **RiscPC_RMA72** starten.
   Der Starter lädt den Core selbst. Keine zweite Platte anschließen.
   Es wird eine geprüfte temporäre Kopie der Startplatte verwendet.
   **Alle Änderungen in der Arbeitskopie gehen beim Beenden verloren.**
4. Den sichtbaren Desktop bei 640 × 480 mit 256 Farben neun Minuten lang
   ohne Eingaben stehen lassen. Dann direkt ZERO G starten, ohne vorher
   Yelling Jam oder !RMAReady auszuführen. Bild und Musik beobachten.
   Die Demo möglichst zu Ende laufen lassen und die Rückkehr prüfen.
5. Wie in Schritt 1 beenden und games/RiscPC/Compare72/RMA72.log sichern.
   Fehlt der Start im Protokoll, auch games/RiscPC/RiscPC.prev.log sichern.
   Vor einer Wiederholung das vorige RMA72.log umbenennen.
   RiscPC_Start verwendet weiterhin die reguläre Installation.

Wie in RMA71 fordert der Gast einmal 132 KiB über AddToRMA an. Die
Rückmeldung „RMA auto result=ok“ bestätigt die Rückkehr ohne Fehler.
Sie misst nicht den größten freien Block. Der Starter bricht bei
unbekanntem UniBoot-Layout vor dem Laden des Cores ab.

## Vergleich bei Bedarf

Das kleine Zusatzpaket „Kontrolle“ benötigt das RMA72-Paket. Beide Starter
verwenden dieselbe CPU und eine frische temporäre Platte.

| Starter | Was wird verglichen? | Protokoll unter games/RiscPC/Compare72 |
|---|---|---|
| RiscPC_Control72 | Bei Rucklern nur die neuen Lesezugriffe im Stream abschalten. Der STM-Pfad aus RMA71 bleibt aktiv. | Control72.log |
| RiscPC_Clock72 | Bei Fragen zur Desktop-Leistung nur die frühere Abfolge der Uhrabfragen wählen. | Clock72.log |

Die Blockverkettung der 72er bleibt in beiden Varianten aktiv. Für einen
vollständigen Vergleich mit der 71er den unveränderten RMA71-Starter verwenden.
Die alten Ordner Compare70 und Compare71 werden weiter separat genutzt.

Speed72 ist ein eigenständiges, optionales Paket. Bei gestopptem Core nach
/media/fat/ entpacken und RiscPC_Speed72 starten. Der Lauf prüft zwölf
synthetische Aufgaben auf v64 bis v72 in beiden Reihenfolgen sowie drei
Zusatzkontrollen mit dem Desktop-Profil der 72er. Das Ergebnis liegt unter
games/RiscPC/Speed72.log. Die Zahlen gelten jeweils nur für die Testaufgabe.

## Technische Änderungen

* Auf dem stillen 20.833-Hz-Desktop kann eine PCM-Pause vorzeitig bis zum
  tatsächlich gelesenen Zeitpunkt abgerechnet werden. Dadurch entfallen
  wiederholte Uhrabfragen kurz vor der nächsten Prüfung. Das Zeitlimit von
  125 µs bleibt bestehen. Aktives Audio und das Stream-Profil benutzen
  weiterhin das bisherige Verfahren. „CPU cadence“ zählt solche vorgezogenen
  Prüfungen während des separaten CPU-Profils als early_pcm.
* Die A32-Verkettung prüft die verbleibende Befehlszahl mit weniger
  Instruktionen. Bei kurzen Restzeiten lädt sie jeden möglichen Einstieg
  nur einmal. Der Dispatcher verarbeitet reine Budgetenden direkt.
  Die Prüfungen für Zieladresse, Zugriffsrechte und Code bleiben bestehen.
* Scheitert der erste einzelne Lesezugriff eines Stream-Blocks am Cache,
  kann der JIT bei passender Berechtigung im Block fortfahren. Der Helfer
  prüft den aktuellen 1-KiB-Bereich und die Zugriffsart. Geräte, Lücken
  und verweigerte Zugriffe gehen an den bisherigen Pfad. „JIT load“ zählt
  diese erfolgreichen Fortsetzungen pro Intervall als rescued.
* Bei einem Dauertest müssen mindestens zehn volle 30-Sekunden-Fenster
  hintereinander auf dem ungestörten Desktop jeweils mindestens 20.000
  Gastbefehle pro Millisekunde erreichen. Es zählen die ungerundeten Werte.
  Ein Moduswechsel, der Beginn des Streams oder Eingaben beenden die Reihe.

Die Vergleichstests unter QEMU prüfen ARM-Code, Register, Speicher,
Zeitsteuerung und Datenflüsse. Über die Desktop-MIPS auf dem DE10-Nano
und die wahrgenommene Flüssigkeit der Demo entscheidet der Hardwarelauf.
