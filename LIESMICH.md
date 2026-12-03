# DeLorean VR Monitor – Batocera auf der Meta Quest 2 und Quest 3

*Created by DeLorean23* · [English: README.md](README.md)

## Was ist das?

**DeLorean VR Monitor** zeigt das Bild deines Batocera-PCs auf einer **riesigen Leinwand in der Meta Quest 2 oder Quest 3**. Du siehst in der Brille genau das, was auch auf dem Fernseher läuft: Menüs, Spiele, alles – dazu der Ton.

Es besteht aus zwei Teilen:

- **Batocera-Installer** (Ports): richtet auf dem PC einen kleinen Server ein, der im Hintergrund wartet.
- **Quest-App** (APK): verbindet sich per **USB-Kabel** oder **WLAN** mit dem PC und zeigt das Bild als Leinwand im Raum.

**Wichtig:** Das ist *kein* echter USB-Monitor, bei dem sich die Brille am PC als Bildschirm anmeldet – das lässt die Quest technisch nicht zu. Stattdessen wird das Bild zur Brille gesendet, ähnlich wie bei einem Chromecast: entweder über das **USB-Kabel** oder über dein **Heimnetzwerk**.

## Download

Auf der Seite **[Releases](../../releases/latest)** gibt es zwei Pakete. Beide enthalten dasselbe, nur die Sprache unterscheidet sich (Installer, Anzeige in der Brille, Log):

- **[VR-Monitor-Deutsch.zip](../../releases/latest/download/VR-Monitor-Deutsch.zip)** – alles auf Deutsch
- **[VR-Monitor-English.zip](../../releases/latest/download/VR-Monitor-English.zip)** – alles auf Englisch

In jedem ZIP stecken der Batocera-Installer, der Server und die APK für Quest 2 und Quest 3. Nimm nur eines der beiden Pakete.

## Voraussetzungen

- Batocera (x86_64-PC), mit Python 3 (ist in Batocera enthalten)
- Für WLAN: Batocera-PC im **LAN-Kabel** (empfohlen), Quest im **WLAN** am selben Router
- Für USB: ein **USB-C-Datenkabel** zwischen Quest und Batocera-PC (ein reines Ladekabel reicht nicht)
- Meta Quest 2 oder Quest 3 (läuft auch auf Quest Pro und Quest 3S), Entwicklermodus für das Installieren der APK

## Installation

### 1. Auf Batocera

1. Den Inhalt des ZIPs nach `/userdata` entpacken. Es landet alles in `roms/ports` – sonst musst du nichts kopieren. Über das Netzwerk geht das am einfachsten: `\\BATOCERA\share`.
2. In Batocera die Spieleliste aktualisieren und **VR Monitor Installer** aus **Ports** starten.
3. Im Menü **Installieren** (bei einer älteren Version **Aktualisieren / Reparieren**) wählen. Ein Ladebalken zeigt den Fortschritt. Falls auf dem PC noch kein passendes ffmpeg oder ADB vorhanden ist, werden sie dabei automatisch geladen (Internet nötig).
4. Fertig. Der Installer legt alles selbst an den richtigen Platz. Der Server läuft und startet ab jetzt mit Batocera automatisch.

### 2. Auf der Quest

1. Auf dem Handy in der **Meta Horizon App** den **Entwicklermodus** der Brille einschalten (einmalig).
2. Die Datei **APK fuer Quest 2 und Quest 3 - DeLorean VR Monitor.apk** (liegt nach dem Entpacken in `roms/ports/VR Monitor Dateien`, im Netzwerk `\\BATOCERA\share\roms\ports\VR Monitor Dateien`) auf die Brille installieren, zum Beispiel mit **SideQuest** oder dem **Meta Quest Developer Hub**. Eine ältere Version wird dabei einfach überschrieben.
3. In der Brille in der Bibliothek unter **Unbekannte Quellen** die App **DeLorean VR Monitor** starten.

### 3. Mit USB-Kabel (optional)

1. Quest per USB-C-Datenkabel an den Batocera-PC stecken.
2. Brille aufsetzen. Beim ersten Mal erscheint **USB-Debugging erlauben** – mit **Immer erlauben** bestätigen.
3. App starten. Die App nimmt automatisch das Kabel, wenn es da ist, sonst WLAN. Im Info-Fenster steht, welche Verbindung läuft.

Die Quest darf dabei nicht gleichzeitig von einem anderen Programm per ADB benutzt werden (zum Beispiel SideQuest am PC).

## Bedienung in der Brille

| Taste | Funktion |
|---|---|
| **A** (rechts) | Leinwandgröße umschalten (5 Stufen) |
| **B** (rechts) | Krümmung umschalten (flach und 8 Stufen) |
| **X** (links) | Leinwand neu vor dich setzen |
| **Y** (links) | Info-Fenster ein-/ausblenden |
| **Rechter Stick** | Leinwand verschieben |
| **Stick drücken** | Position zurücksetzen |

Die Leinwand hängt fest im Raum wie ein echter Fernseher. Größe, Krümmung und Position merkt sich die App.

## Menü im Installer

Der Installer öffnet ein eigenes Vollbild-Fenster. Bedienung mit dem Controller (Steuerkreuz = wählen, **A** = bestätigen, **B** = zurück) oder der Tastatur (Pfeiltasten, Enter, Esc). Ein Ladebalken mit Prozentanzeige zeigt Installation und Deinstallation.

- **Installieren / Aktualisieren**
- **Server starten / stoppen**
- **Autostart an/aus**
- **Bildqualität** (720p bis 1440p, 30 oder 60 Bilder pro Sekunde)
- **Aufnahme-Methode** (automatisch, nur KMS, nur X11)
- **USB-Kabel an/aus**
- **Ton an/aus**
- **Systemprüfung** – testet Bildschirm-Aufnahme und USB-Verbindung
- **Adresse und Hilfe anzeigen**
- **Deinstallieren** – entfernt alles restlos

## Wenn etwas nicht klappt

- **Die App sucht nur und findet den PC nicht:** Batocera an? Server läuft (Installer-Menü zeigt „Server: läuft")? Brille und PC im selben Netzwerk? Manche Router trennen WLAN und LAN voneinander (Gastnetz, „Client-Isolation"). Oder Kabel anstecken und USB nutzen.
- **USB wird nicht erkannt:** Ist es ein Datenkabel? Wurde in der Brille „USB-Debugging erlauben" bestätigt? Der Installer zeigt unter **Systemprüfung**, was der PC sieht.
- **Kein Bild trotz Verbindung:** im Installer **Systemprüfung** starten. Die Protokolle liegen unter `/userdata/system/vr-monitor/server.log` (PC) und `Download/DeLorean-VR-Monitor-Log.txt` (Brille).
- **Bild ruckelt:** im Menü eine niedrigere **Bildqualität** wählen oder das Kabel nutzen.
- **Videos im Retro-TV-Player bleiben schwarz:** Das ist eine bekannte Einschränkung. Der Ton läuft, das Bild solcher Video-Player wird nicht übertragen.

## Deinstallieren

Im Installer **Deinstallieren** wählen. Das entfernt Server, Einstellungen, Log, Dienst, Autostart und die vom Installer geladenen Programme. Die App in der Brille wird dort über die Bibliothek deinstalliert.

## Ordner

| Was | Wo |
|---|---|
| Server, Einstellungen, Log | `/userdata/system/vr-monitor/` |
| Installer | `/userdata/roms/ports/VR Monitor Installer.sh` |
| Dateien aus dem ZIP (Server, APK) | `/userdata/roms/ports/VR Monitor Dateien/` |
