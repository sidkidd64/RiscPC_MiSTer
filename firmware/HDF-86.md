# ICEBIRD v0.0.86 HD für den MiSTer

## Update der 86er

1. RISC OS über Shutdown herunterfahren. Im OSD Stop desktop wählen und ins MiSTer-Menü zurückkehren. Die bisherige RiscPC.rbf und cpu82 auf dem PC sichern.
2. Beide Dateien des Updates ersetzen. Der Core gehört nach `/media/fat/_Computer/RiscPC.rbf`, der ARM-Helfer nach `/media/fat/games/RiscPC/Icebird/cpu82`. Die vorhandenen ROMs, Platten und das Skript RiscPC_82 bleiben erhalten.
3. Den MiSTer vollständig neu starten. Ohne Autostart einmal Scripts → RiscPC_82 → Enter aufrufen. Computer → RiscPC laden und F12 drücken. Das Testbild zeigt V0.0.86, das OSD v0.0.86 HD. Beide Plattenfelder vor dem ersten Start neu prüfen.

## JASDOOM als zweite Platte

Die entpackte eigene Image-Datei unter `/media/fat/games/RiscPC/RPC-JASDOOM.HDF` ablegen. F12 → Boot :4 → HD4-46 und Data :5 (RO) → RPC-JASDOOM einstellen. Mit Source Auto und Start desktop starten. Die zweite Platte erscheint in RISC OS als Laufwerk :5.

## Freie Auswahl

- Boot :4 → From SD blendet die Zeile Select :4 für ein eigenes bootfähiges Image ein.
- Data :5 (RO) → From SD blendet Select :5 ein. Hier lässt sich auch die JASDOOM-Platte mit einem anderen Dateinamen oder aus einem anderen Verzeichnis wählen.
- Die jeweilige Zeile öffnen und eine entpackte HDF auf der SD-Karte auswählen. Falls sich das Menü schließt, F12 erneut drücken. Die beiden Auswahlen sind unabhängig. Bei einer bestehenden Auswahl kann anstelle von Select der Dateiname stehen.
- Start desktop übernimmt beide Einstellungen. Data :5 (RO) → Off trennt die zweite Platte beim nächsten Start. Zum Wechsel RISC OS herunterfahren und im OSD Stop desktop wählen.
- Die Voreinstellungen HD4-46 und HD4-Plus auf einem StrongARM 128M behalten die temporären UniBoot-Anpassungen für die Messläufe. Bei einer frei ausgewählten Bootplatte wird die vorhandene Bootkonfiguration ohne solche Anpassungen verwendet.

Die Dateien auf der SD-Karte bleiben unverändert. Schreibzugriffe auf :4 landen in einem flüchtigen Speicher von 8 MiB und verfallen beim Stoppen. :5 bleibt schreibgeschützt. Für dauerhafte Spielstände ist diese Betriebsart ungeeignet.

Es gelten die bisherigen IDE-Anforderungen an rohe ADFS-Images mit gültigem FileCore-Bootblock, 512-Byte-Sektoren und 1 bis 16 Köpfen. Keine ZIP-Dateien oder Verknüpfungen verwenden. Ein Image darf jeweils nur ein Laufwerk belegen.

## Wenn der Start ausbleibt

Bei Check :4 boot image oder Check :5 data image die Datei prüfen oder im Browser erneut wählen. Fehlende Platten werden nicht ersetzt. Für die freie Auswahl muss MiSTer Main die gespeicherten SC0- und SC1-Pfade unterstützen und die Konfiguration auf der SD-Karte schreiben können. Der Helfer liest beim Start die MiSTer-Auswahl aus config/RiscPC.s0 und config/RiscPC.s1. Bei einem älteren Main stehen weiterhin die festen Einträge zur Verfügung.

Die Startmeldungen stehen in games/RiscPC/Icebird/Menu.log, weitere Fehler in games/RiscPC/RiscPC.log. Eigene Platten erzeugen SD86.log oder SDP86.log. Der feste Eintrag für RPC-JASDOOM verwendet JasDoom86.log oder JasDoomP86.log. Jeder neue Lauf desselben Typs ersetzt das zugehörige Protokoll.

Das neue FPGA-Protokoll RPCH erfordert den mitgelieferten Helfer. Er unterstützt auch die alte RPCR-Version der 82er. Für einen vollständigen Rückweg beide gesicherten Dateien wiederherstellen und neu starten.
