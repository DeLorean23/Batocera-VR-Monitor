# DeLorean VR Monitor – Batocera auf der Meta Quest 2

*Created by DeLorean23* · [English: README.md](README.md)

## Was ist das?

**DeLorean VR Monitor** zeigt das Bild deines Batocera-PCs auf einer **riesigen Leinwand in der Meta Quest 2**. Du siehst in der Brille genau das, was auch auf dem Fernseher läuft: Menüs, Spiele, alles – dazu der Ton.

Es besteht aus zwei Teilen:

- **Batocera-Installer** (Ports): richtet auf dem PC einen kleinen Server ein, der im Hintergrund wartet.
- **Quest-App** (APK): findet den PC selbst im Netzwerk und zeigt das Bild als Leinwand im Raum.

**Wichtig:** Das ist *kein* echter USB-Monitor. Die Brille meldet sich nicht als Bildschirm am PC an – das lässt die Quest technisch nicht zu. Stattdessen wird das Bild über dein **Heimnetzwerk** (LAN/WLAN) zur Brille gesendet, ähnlich wie bei einem Chromecast.

## Wie funktioniert das?

1. Der Server auf Batocera **wartet**, bis sich die Brille meldet. Solange keine Brille verbunden ist, kostet er praktisch keine Leistung.
2. Du startest die App in der Brille. Sie sucht den PC im Netzwerk und verbindet sich.
3. Jetzt nimmt der PC seinen Bildschirm (und den Ton) auf und schickt ihn an die Brille.
4. Nimmst du die Brille ab oder beendest die App, hört der PC sofort wieder auf zu senden.

Der Fernseher bleibt dabei ganz normal in Betrieb.

## Download

Die Dateien findest du im Ordner **[release](release/)**. Direkt herunterladen:

- **[VR-Monitor.zip](https://github.com/DeLorean23/Batocera-VR-Monitor/raw/main/release/VR-Monitor.zip)** – das Paket für Batocera (Installer, Server und die APK für Quest 2 und Quest 3)
- **[DeLorean-VR-Monitor-Quest2-Quest3.apk](https://github.com/DeLorean23/Batocera-VR-Monitor/raw/main/release/DeLorean-VR-Monitor-Quest2-Quest3.apk)** – die App für die Brille (steckt auch im ZIP)

## Voraussetzungen

- Batocera (x86_64-PC), mit Python 3 (ist in Batocera enthalten)
- Batocera-PC im **LAN-Kabel** (empfohlen), Quest im **WLAN** am selben Router
- Meta Quest 2 (läuft auch auf Quest Pro, Quest 3 und Quest 3S), Entwicklermodus für das Installieren der APK

## Installation

### 1. Auf Batocera

1. Den Inhalt von **VR-Monitor.zip** nach `/userdata` entpacken. Es landet alles in `roms/ports` – sonst musst du nichts kopieren. Über das Netzwerk geht das am einfachsten: `\\BATOCERA\share`.
2. In Batocera die Spieleliste aktualisieren und **VR Monitor Installer** aus **Ports** starten.
3. Im Menü **Installieren / Aktualisieren** wählen. Ein Ladebalken zeigt den Fortschritt.
   Falls auf dem PC kein passendes ffmpeg vorhanden ist, wird es dabei automatisch heruntergeladen (Internet nötig).
4. Fertig. Der Installer legt alles selbst an den richtigen Platz. Der Server läuft und startet ab jetzt mit Batocera automatisch.

### 2. Auf der Quest

1. Auf dem Handy in der **Meta Horizon App** den **Entwicklermodus** der Brille einschalten (einmalig).
2. Die Datei **APK fuer Quest 2 und Quest 3 - DeLorean VR Monitor.apk** (liegt nach dem Entpacken in `roms/ports/VR Monitor Dateien`, im Netzwerk `\\BATOCERA\share\roms\ports\VR Monitor Dateien`) auf die Brille installieren, zum Beispiel mit **SideQuest** oder dem **Meta Quest Developer Hub** (Brille per USB an den Windows-PC, Datei hineinziehen).
3. In der Brille in der Bibliothek unter **Unbekannte Quellen** die App **DeLorean VR Monitor** starten.

## Bedienung in der Brille

| Taste | Funktion |
|---|---|
| **A** (rechts) | Leinwandgröße umschalten (5 Stufen) |
| **B** (rechts) | Krümmung umschalten (Flach, Leicht, Mittel, Stark) |
| **X** (links) | Leinwand neu vor dich setzen |
| **Y** (links) | Info-Tafel ein-/ausblenden |

Die Leinwand hängt fest im Raum wie ein echter Fernseher. Größe und Krümmung merkt sich die App.

## Menü im Installer

Der Installer öffnet ein eigenes Vollbild-Fenster. Bedienung mit dem Controller (Steuerkreuz = wählen, **A** = bestätigen, **B** = zurück) oder der Tastatur (Pfeiltasten, Enter, Esc). **Beenden** schließt das Fenster. Ein Ladebalken mit Prozentanzeige zeigt Installation und Deinstallation. Log: `/userdata/system/logs/vr-monitor-installer.log`.

- **Installieren / Aktualisieren**
- **Server starten / stoppen**
- **Autostart an/aus**
- **Bildqualität** (720p bis 1440p, 30 oder 60 Bilder pro Sekunde)
- **Ton an/aus**
- **Systemprüfung** – testet, ob die Bildschirm-Aufnahme auf deinem PC funktioniert
- **Adresse und Hilfe anzeigen**
- **Deinstallieren** – entfernt alles restlos

## Wenn etwas nicht klappt

- **Die App sucht nur und findet den PC nicht:** Batocera an? Server läuft (Installer-Menü zeigt „Server: läuft")? Brille und PC im selben Netzwerk? Manche Router trennen WLAN und LAN voneinander (Gastnetz, „Client-Isolation").
- **Kein Bild trotz Verbindung:** im Installer **Systemprüfung** starten. Sie zeigt, welche Aufnahme-Variante funktioniert, und das Log liegt unter `/userdata/system/vr-monitor/server.log`.
- **Bild ruckelt:** im Menü eine niedrigere **Bildqualität** wählen oder die Brille näher am Router betreiben.
- **Feste Adresse statt Suche:** `adb shell am start -n de.delorean23.vrmonitor/android.app.NativeActivity --es host 192.168.x.x`

## Deinstallieren

Im Installer **Deinstallieren (alles restlos)** wählen. Das entfernt Server, Einstellungen, Log, Dienst und Autostart. Die App in der Brille wird dort über die Bibliothek deinstalliert.

## Ordner

| Was | Wo |
|---|---|
| Server, Einstellungen, Log | `/userdata/system/vr-monitor/` |
| Installer | `/userdata/roms/ports/VR Monitor Installer.sh` |
| Dateien aus dem ZIP (Server, APK) | `/userdata/roms/ports/VR Monitor Dateien/` |

## Selbst bauen

Der Quelltext der App liegt im Ordner `quest-app`, der von Server und Installer in `batocera`. Die App baust du mit Android Studio oder `gradle assembleRelease`.
