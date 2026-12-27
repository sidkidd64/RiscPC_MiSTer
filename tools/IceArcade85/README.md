# Ice Arcade 85

Drei eigene Spiele und ein kleines BASIC-Labor für den RiscPC. Das Projekt verwendet BBC BASIC V und den Bildschirmmodus 27. Alle Grafiken entstehen im Programm. Die Spiele benötigen weder eine Netzverbindung noch eine Installation.

## Spielen

Die Datenplatte HD5.hdf gehört zusammen mit der vorhandenen HD4-46 in den Ordner games/RiscPC auf der SD-Karte. Eine vorhandene HD5 vorher sichern. Im MiSTer-OSD HD4-46 zum Starten und HD5 als Datenplatte auswählen. Auf dem RISC OS Desktop Laufwerk 5 mit dem Namen IceArcade öffnen und !IceArcade doppelt anklicken. Als Alternative enthält HD4.hdf dieselbe Anwendung mit einem einfachen Desktop-Start. Dafür die bisherige HD4.hdf sichern, im OSD HD4 wählen und die Datenplatte ausschalten. Für beide Varianten ist eine eigene RISC OS ROM erforderlich.

| Taste | Funktion |
|---|---|
| 1 | Skyrun. Mit der Leertaste starten, A und D wechseln die Spur, P pausiert. |
| 2 | Puls. W A S D bewegt den Rahmen, die Leertaste schaltet die Felder. |
| 3 | Drift. Mit W A S D gleiten, drei Rauten sammeln und das Tor erreichen. |
| 4 | Labor. Laufzeiten für Integer-Arithmetik und Grafik in Hundertstelsekunden. |
| H / R | Hilfe oder Neustart des aktuellen Rätsels in Puls und Drift |
| Q | Spiel verlassen. Im Hauptmenü beendet Q die Anwendung. |
| Esc | Anwendung beenden |

Die Messung der Desktop-MIPS erfolgt weiterhin mit HD4-46 und Data Off. Die Laufzeiten im Labor dienen dem direkten Vergleich desselben BASIC-Programms. Das Spiel speichert keine Daten auf den Platten.

## Selbst bauen

Im Verzeichnis dieser Datei die folgenden Befehle mit Python 3 ausführen. Für die Standalone-Fassung muss adfs.py neben build85.py liegen. Die Tests unter Xvfb verwenden Brandy, xauth, xdotool und ImageMagick.

```sh
python3 -B build85.py images
python3 -B smoke85.py --static
SDL_AUDIODRIVER=dummy xvfb-run -a python3 -B smoke85.py
xvfb-run -a python3 -B keys85.py images/HD5.hdf screens
```

Der Generator legt beide Platten und ein SparkFS-Archiv an. Er liest die Dateien, Metadaten und Zuordnungstabellen nach dem Schreiben zurück. Der erste Laufzeittest spielt die Rätsel mit vorgegebenen Eingaben durch. Der Tastaturtest lädt das unveränderte !RunImage aus der Platte und prüft die Anzeige in Brandy. Den Start über den RISC OS Desktop und das Spieltempo auf dem MiSTer bitte am Gerät prüfen.
