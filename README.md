# DeLorean VR Monitor – Batocera on the Meta Quest 2

*Created by DeLorean23* · [Deutsche Anleitung: LIESMICH.md](LIESMICH.md)

## What is this?

**DeLorean VR Monitor** shows the picture of your Batocera PC on a **huge screen inside your Meta Quest 2**. You see exactly what your TV shows: menus, games, everything – plus the sound.

It has two parts:

- **Batocera installer** (Ports): sets up a small server on the PC that waits in the background.
- **Quest app** (APK): finds the PC on your network by itself and shows the picture as a screen in the room.

**Important:** this is *not* a real USB monitor. The headset does not register as a display on the PC – the Quest does not allow that. Instead the picture is sent to the headset over your **home network** (LAN/Wi-Fi), a bit like a Chromecast.

## How does it work?

1. The server on Batocera **waits** until the headset connects. While no headset is connected it uses practically no resources.
2. You start the app in the headset. It looks for the PC on the network and connects.
3. Now the PC records its screen (and sound) and sends it to the headset.
4. When you take the headset off or close the app, the PC stops sending right away.

Your TV keeps working as usual.

## Download

The files are in the **[release](release/)** folder. Direct download:

- **[VR-Monitor.zip](https://github.com/DeLorean23/Batocera-VR-Monitor/raw/main/release/VR-Monitor.zip)** – the package for Batocera (installer, server and the APK for Quest 2 and Quest 3)
- **[DeLorean-VR-Monitor-Quest2-Quest3.apk](https://github.com/DeLorean23/Batocera-VR-Monitor/raw/main/release/DeLorean-VR-Monitor-Quest2-Quest3.apk)** – the app for the headset (also inside the ZIP)

## Requirements

- Batocera (x86_64 PC) with Python 3 (included in Batocera)
- Batocera PC on a **LAN cable** (recommended), Quest on **Wi-Fi** on the same router
- Meta Quest 2 (also runs on Quest Pro, Quest 3 and Quest 3S), developer mode to install the APK

## Installation

### 1. On Batocera

1. Extract the contents of **VR-Monitor.zip** to `/userdata`. Everything ends up in `roms/ports` – you do not have to copy anything else. Easiest over the network: `\\BATOCERA\share`.
2. In Batocera refresh the game list and start **VR Monitor Installer** from **Ports**.
3. In the menu choose **Install / Update**. A progress bar shows the progress.
   If the PC has no suitable ffmpeg, it is downloaded automatically (internet needed).
4. Done. The installer puts everything in the right place by itself. The server is running and from now on starts with Batocera automatically.

### 2. On the Quest

1. On your phone, in the **Meta Horizon app**, turn on **developer mode** for the headset (once).
2. Install **APK fuer Quest 2 und Quest 3 - DeLorean VR Monitor.apk** (after extracting it is in `roms/ports/VR Monitor Dateien`, over the network `\\BATOCERA\share\roms\ports\VR Monitor Dateien`) on the headset, for example with **SideQuest** or the **Meta Quest Developer Hub** (headset via USB to the Windows PC, drag the file in).
3. In the headset, open your library, go to **Unknown Sources** and start **DeLorean VR Monitor**.

## Controls in the headset

| Button | Function |
|---|---|
| **A** (right) | Switch screen size (5 steps) |
| **B** (right) | Switch curve (Flat, Light, Medium, Strong) |
| **X** (left) | Put the screen in front of you again |
| **Y** (left) | Show / hide the info panel |

The screen hangs fixed in the room like a real TV. The app remembers size and curve.

## Installer menu

The installer opens its own full-screen window. Operate it with the controller (D-pad = choose, **A** = confirm, **B** = back) or the keyboard (arrow keys, Enter, Esc). **Exit** closes the window. A progress bar with percentage shows installation and uninstall. Log: `/userdata/system/logs/vr-monitor-installer.log`.

- **Install / Update**
- **Start / stop server**
- **Autostart on/off**
- **Picture quality** (720p to 1440p, 30 or 60 frames per second)
- **Sound on/off**
- **System check** – tests whether screen capture works on your PC
- **Show address and help**
- **Uninstall** – removes everything completely

## Troubleshooting

- **The app keeps searching and does not find the PC:** is Batocera on? Is the server running (the installer menu shows "Server: running")? Are headset and PC on the same network? Some routers separate Wi-Fi and LAN (guest network, "client isolation").
- **No picture although connected:** run **System check** in the installer. It shows which capture method works, and the log is at `/userdata/system/vr-monitor/server.log`.
- **Picture stutters:** choose a lower **picture quality** in the menu or move closer to the router.
- **Fixed address instead of search:** `adb shell am start -n de.delorean23.vrmonitor/android.app.NativeActivity --es host 192.168.x.x`

## Uninstall

Choose **Uninstall (remove everything)** in the installer. It removes the server, settings, log, service and autostart. The app in the headset is uninstalled from the library as usual.

## Folders

| What | Where |
|---|---|
| Server, settings, log | `/userdata/system/vr-monitor/` |
| Installer | `/userdata/roms/ports/VR Monitor Installer.sh` |
| Files from the ZIP (server, APK) | `/userdata/roms/ports/VR Monitor Dateien/` |

## Build it yourself

The app source is in the folder `quest-app`, the server and installer are in `batocera`. Build the app with Android Studio or `gradle assembleRelease`.
