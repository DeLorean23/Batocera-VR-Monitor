# DeLorean VR Monitor – Batocera on the Meta Quest 2 and Quest 3

*Created by DeLorean23* · [Deutsch: LIESMICH.md](LIESMICH.md)

## What is this?

**DeLorean VR Monitor** shows the picture of your Batocera PC on a **huge screen in your Meta Quest 2 or Quest 3**. In the headset you see exactly what is on the TV: menus, games, everything – with sound.

It has two parts:

- **Batocera installer** (Ports): sets up a small server on the PC that waits in the background.
- **Quest app** (APK): connects to the PC by **USB cable** or **WLAN** and shows the picture as a screen in the room.

**Important:** This is *not* a real USB monitor where the headset registers as a display on the PC – the Quest does not allow that. Instead the picture is sent to the headset, similar to a Chromecast: either over the **USB cable** or over your **home network**.

## Download

The **[Releases](../../releases/latest)** page has two packages. Both contain the same thing, only the language differs (installer, display in the headset, log):

- **[VR-Monitor-English.zip](../../releases/latest/download/VR-Monitor-English.zip)** – everything in English
- **[VR-Monitor-Deutsch.zip](../../releases/latest/download/VR-Monitor-Deutsch.zip)** – everything in German

Each ZIP contains the Batocera installer, the server and the APK for Quest 2 and Quest 3. Use only one of the two packages.

## Requirements

- Batocera (x86_64 PC) with Python 3 (included in Batocera)
- For WLAN: Batocera PC on a **LAN cable** (recommended), Quest on **WLAN** on the same router
- For USB: a **USB-C data cable** between the Quest and the Batocera PC (a charge-only cable is not enough)
- Meta Quest 2 or Quest 3 (also works on Quest Pro and Quest 3S), developer mode to install the APK

## Installation

### 1. On Batocera

1. Extract the contents of the ZIP to `/userdata`. Everything ends up in `roms/ports` – you do not have to copy anything else. The easiest way is over the network: `\\BATOCERA\share`.
2. In Batocera update the game list and start **VR Monitor Installer** from **Ports**.
3. Choose **Install** in the menu (with an older version installed: **Update / Repair**). A progress bar shows the progress. If the PC has no suitable ffmpeg or ADB yet, they are downloaded automatically (internet needed).
4. Done. The installer puts everything in the right place. The server is running and starts automatically with Batocera from now on.

### 2. On the Quest

1. On your phone, switch on **developer mode** for the headset in the **Meta Horizon app** (once).
2. Install the file **APK for Quest 2 and Quest 3 - DeLorean VR Monitor.apk** (after extracting it is in `roms/ports/VR Monitor Files`, on the network `\\BATOCERA\share\roms\ports\VR Monitor Files`) on the headset, for example with **SideQuest** or the **Meta Quest Developer Hub**. An older version is simply overwritten.
3. In the headset, start the app **DeLorean VR Monitor** in the library under **Unknown Sources**.

### 3. With USB cable (optional)

1. Plug the Quest into the Batocera PC with a USB-C data cable.
2. Put on the headset. The first time, **Allow USB debugging** appears – confirm with **Always allow**.
3. Start the app. The app automatically uses the cable if present, otherwise WLAN. The info window shows which connection is running.

The Quest must not be used by another program via ADB at the same time (for example SideQuest on the PC).

## Controls in the headset

| Button | Function |
|---|---|
| **A** (right) | Switch screen size (5 steps) |
| **B** (right) | Switch curve (flat and 8 steps) |
| **X** (left) | Put the screen in front of you again |
| **Y** (left) | Show / hide the info window |
| **Right stick** | Move the screen |
| **Press stick** | Reset position |

The screen hangs fixed in the room like a real TV. The app remembers size, curve and position.

## Installer menu

The installer opens its own fullscreen window. Use the controller (D-pad = select, **A** = confirm, **B** = back) or the keyboard (arrow keys, Enter, Esc). A progress bar with percentage shows installation and uninstallation.

- **Install / Update**
- **Start / stop server**
- **Autostart on/off**
- **Picture quality** (720p to 1440p, 30 or 60 frames per second)
- **Capture method** (automatic, KMS only, X11 only)
- **USB cable on/off**
- **Audio on/off**
- **System check** – tests screen capture and the USB connection
- **Show address and help**
- **Uninstall** – removes everything

## If something does not work

- **The app only searches and does not find the PC:** Is Batocera on? Is the server running (installer menu shows "Server: running")? Headset and PC on the same network? Some routers separate WLAN and LAN (guest network, "client isolation"). Or plug in the cable and use USB.
- **USB is not detected:** Is it a data cable? Was "Allow USB debugging" confirmed in the headset? The installer's **System check** shows what the PC sees.
- **No picture despite a connection:** run **System check** in the installer. The logs are at `/userdata/system/vr-monitor/server.log` (PC) and `Download/DeLorean-VR-Monitor-Log.txt` (headset).
- **Picture stutters:** choose a lower **Picture quality** in the menu or use the cable.
- **Videos in the Retro TV player stay black:** This is a known limitation. The sound plays, but the picture of such video players is not transmitted.

## Uninstall

Choose **Uninstall** in the installer. It removes the server, settings, log, service, autostart and the programs downloaded by the installer. The app in the headset is uninstalled there via the library.

## Folders

| What | Where |
|---|---|
| Server, settings, log | `/userdata/system/vr-monitor/` |
| Installer | `/userdata/roms/ports/VR Monitor Installer.sh` |
| Files from the ZIP (server, APK) | `/userdata/roms/ports/VR Monitor Files/` |
