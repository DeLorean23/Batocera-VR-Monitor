#!/bin/bash
# DeLorean VR Monitor - Installer fuer Batocera (Ports)
# Created by DeLorean23

UD="${VRM_USERDATA:-/userdata}"
BASE="$UD/system/vr-monitor"
SERVER="$BASE/vr-monitor-server.py"
CONF="$BASE/config.json"
SERVICE_DIR="$UD/system/services"
SERVICE="$SERVICE_DIR/vr-monitor"
CUSTOM="$UD/system/custom.sh"
PORTS_DIR="$UD/roms/ports"
SRC="$PORTS_DIR/VR Monitor Dateien"
APK_NAME="APK fuer Quest 2 und Quest 3 - DeLorean VR Monitor.apk"
MARK_BEGIN="# >>> DeLorean VR Monitor (Autostart) >>>"
MARK_END="# <<< DeLorean VR Monitor (Autostart) <<<"
FFMPEG_URL="https://johnvansickle.com/ffmpeg/releases/ffmpeg-release-amd64-static.tar.xz"

SELF="$(readlink -f "$0")"
LOG_DIR="$UD/system/logs"
LOG="$LOG_DIR/vr-monitor-installer.log"

# Start aus Ports: Ports-Skripte laufen ohne Fenster, deshalb ein eigenes Vollbild-Fenster (xterm) oeffnen
if [ "${1:-}" = "" ]; then
    mkdir -p "$LOG_DIR"
    export DISPLAY="${DISPLAY:-:0.0}"
    if command -v xterm >/dev/null 2>&1; then
        exec xterm -fullscreen -fa "Monospace" -fs 11 -bg black -fg white \
            -T "VR Monitor Installer" -e /bin/bash "$SELF" --in-terminal
    fi
    echo "xterm nicht gefunden - es kann kein Fenster geoeffnet werden." >> "$LOG"
    exit 1
fi
if [ "$1" = "--in-terminal" ]; then
    mkdir -p "$LOG_DIR"
    exec > >(tee -a "$LOG") 2>&1
    echo "===== $(date) ====="
fi

C0=$'\033[0m'; CB=$'\033[1m'; CC=$'\033[96m'; CP=$'\033[95m'; CG=$'\033[92m'; CR=$'\033[91m'; CY=$'\033[93m'

# ----------------------------------------------------------------------------------
# Anzeige
# ----------------------------------------------------------------------------------
banner() {
    printf '\033[2J\033[H'
    printf '%s' "$CP"
    cat <<'EOF'
              ______________
         ____/  ___    ___   \____
       _/   __/ |   \__|   \__    \__
      |____/ O  \_____________/ O  \_|
           \____/             \____/
EOF
    printf '%s' "$C0"
    printf '%s  DeLorean VR Monitor%s  -  Batocera auf der Meta Quest 2\n' "$CB$CC" "$C0"
    printf '  Created by DeLorean23\n\n'
}

say()  { printf '%s\n' "$*"; }
ok()   { printf '  %s[OK]%s %s\n' "$CG" "$C0" "$*"; }
warn() { printf '  %s[!]%s  %s\n' "$CY" "$C0" "$*"; }
err()  { printf '  %s[FEHLER]%s %s\n' "$CR" "$C0" "$*"; }

# Gamepad-Helfer: wartet auf eine Taste am Controller und gibt sie aus:
# u / d = Steuerkreuz oder linker Stick hoch / runter, y = A, n = B
write_pad_helper() {
cat > "$1" <<'PY'
import sys, select
try:
    from evdev import InputDevice, list_devices, ecodes as e
except Exception:
    sys.exit(0)
devs = {}
for p in list_devices():
    try:
        d = InputDevice(p)
        keys = set(d.capabilities().get(e.EV_KEY, []))
        if e.BTN_SOUTH in keys and e.BTN_EAST in keys:
            devs[d.fd] = d
        else:
            d.close()
    except Exception:
        pass
if not devs:
    sys.exit(0)
stick = {}
def out(c):
    print(c, flush=True)
    sys.exit(0)
while devs:
    r, _, _ = select.select(list(devs), [], [], 1.0)
    for fd in r:
        try:
            for ev in devs[fd].read():
                if ev.type == e.EV_KEY and ev.value == 1:
                    if ev.code == e.BTN_SOUTH: out("y")
                    if ev.code == e.BTN_EAST: out("n")
                    if ev.code == e.BTN_DPAD_UP: out("u")
                    if ev.code == e.BTN_DPAD_DOWN: out("d")
                elif ev.type == e.EV_ABS and ev.code == e.ABS_HAT0Y and ev.value != 0:
                    out("u" if ev.value < 0 else "d")
                elif ev.type == e.EV_ABS and ev.code == e.ABS_Y:
                    info = devs[fd].absinfo(e.ABS_Y)
                    mid = (info.max + info.min) / 2.0
                    span = (info.max - info.min) / 2.0 or 1.0
                    v = (ev.value - mid) / span
                    was = stick.get(fd, 0)
                    now = -1 if v < -0.7 else (1 if v > 0.7 else (0 if abs(v) < 0.3 else was))
                    stick[fd] = now
                    if now != was and now != 0:
                        out("u" if now < 0 else "d")
        except OSError:
            devs.pop(fd, None)
PY
}

# Wartet auf eine Eingabe (Tastatur oder Controller). Ergebnis in ACT:
# u, d, y (Enter/A), n (Esc/B) oder eine Zahl 1-9
wait_input() {
    local helper out hp k rest
    helper="$(mktemp /tmp/vrm-pad-XXXXXX.py)"
    out="$(mktemp /tmp/vrm-pad-XXXXXX.txt)"
    write_pad_helper "$helper"
    : > "$out"
    python3 "$helper" > "$out" 2>/dev/null &
    hp=$!
    ACT=""
    while [ -z "$ACT" ]; do
        if IFS= read -rsn1 -t 0.1 k; then
            if [[ $k == $'\x1b' ]]; then
                read -rsn2 -t 0.05 rest
                k+=$rest
            fi
            case "$k" in
                $'\x1b[A') ACT=u ;;
                $'\x1b[B') ACT=d ;;
                $'\x1b') ACT=n ;;
                '') ACT=y ;;
                [yYjJ]) ACT=y ;;
                [nN]) ACT=n ;;
                [1-9]) ACT=$k ;;
            esac
        elif [ -s "$out" ]; then
            ACT=$(head -c1 "$out")
        fi
    done
    kill "$hp" 2>/dev/null; wait "$hp" 2>/dev/null
    rm -f "$helper" "$out"
}

pause() {
    [ -t 0 ] || return 0
    printf '\n  Weiter mit A / Enter ...'
    wait_input
    printf '\n'
}

# Ladebalken mit Prozentanzeige
progress() { # progress <0-100> <Text>
    local pct=$1 text=$2 width=34 filled i bar=""
    filled=$(( pct * width / 100 ))
    for ((i = 0; i < width; i++)); do
        if [ "$i" -lt "$filled" ]; then bar+="#"; else bar+="."; fi
    done
    printf '\r  [%s%s%s] %3d%%  %-44s' "$CC" "$bar" "$C0" "$pct" "$text"
    [ "$pct" -ge 100 ] && printf '\n'
}

# Menue: Steuerkreuz/Pfeiltasten waehlen, A/Enter bestaetigt, B/Esc = zurueck.
# Ergebnis in MENU_RESULT (0-basiert, -1 = zurueck/abbrechen).
menu() { # menu "Titel" "Eintrag 1" "Eintrag 2" ...
    local title=$1; shift
    local items=("$@") sel=0 n=$# i
    if [ ! -t 0 ]; then
        echo "Kein Terminal vorhanden - bitte den Installer aus Ports starten."
        exit 1
    fi
    while true; do
        banner
        printf '  %s%s%s\n\n' "$CB" "$title" "$C0"
        for ((i = 0; i < n; i++)); do
            if [ "$i" -eq "$sel" ]; then printf '   %s> %s%s\n' "$CC$CB" "${items[$i]}" "$C0"
            else printf '     %s\n' "${items[$i]}"; fi
        done
        printf '\n  Controller: Steuerkreuz = waehlen, A = bestaetigen, B = zurueck\n'
        printf '  Tastatur:   Pfeiltasten und Enter, Esc = zurueck\n'
        wait_input
        case "$ACT" in
            u) sel=$(( (sel - 1 + n) % n )) ;;
            d) sel=$(( (sel + 1) % n )) ;;
            y) MENU_RESULT=$sel; return ;;
            n) MENU_RESULT=-1; return ;;
            [1-9]) if [ "$ACT" -le "$n" ]; then MENU_RESULT=$(( ACT - 1 )); return; fi ;;
        esac
    done
}

# ----------------------------------------------------------------------------------
# Hilfsfunktionen
# ----------------------------------------------------------------------------------
my_ips() {
    local out
    out=$(hostname -I 2>/dev/null)
    [ -z "$out" ] && out=$(ip -4 -o addr show scope global 2>/dev/null | awk '{print $4}' | cut -d/ -f1 | tr '\n' ' ')
    printf '%s' "$out"
}

server_running() { pgrep -f "vr-monitor-server.py" >/dev/null 2>&1; }

ffmpeg_path() {
    if [ -x "$BASE/bin/ffmpeg" ]; then printf '%s' "$BASE/bin/ffmpeg"; return; fi
    command -v ffmpeg 2>/dev/null
}

# Hat dieses ffmpeg alles, was wir brauchen? (H.264-Encoder + Bildschirm-Aufnahme)
ffmpeg_usable() { # ffmpeg_usable <pfad>
    local f=$1 enc dev
    [ -x "$f" ] || return 1
    enc=$("$f" -hide_banner -encoders 2>/dev/null)
    dev=$("$f" -hide_banner -devices 2>/dev/null)
    echo "$enc" | grep -qE 'h264_vaapi|libx264' || return 1
    echo "$dev" | grep -qE 'kmsgrab|x11grab' || return 1
    return 0
}

config_set() { # config_set <schluessel> <wert-als-JSON>
    python3 - "$CONF" "$1" "$2" <<'PY'
import json, sys
path, key, val = sys.argv[1:4]
try:
    with open(path, "r", encoding="utf-8") as f:
        cfg = json.load(f)
except (OSError, ValueError):
    cfg = {}
cfg[key] = json.loads(val)
with open(path, "w", encoding="utf-8") as f:
    json.dump(cfg, f, indent=2)
    f.write("\n")
PY
}

config_get() { # config_get <schluessel> <standard>
    python3 - "$CONF" "$1" "$2" <<'PY'
import json, sys
path, key, default = sys.argv[1:4]
try:
    with open(path, "r", encoding="utf-8") as f:
        print(json.load(f).get(key, default))
except (OSError, ValueError):
    print(default)
PY
}

write_service() {
    mkdir -p "$SERVICE_DIR"
    cat > "$SERVICE" <<EOF
#!/bin/bash
# DeLorean VR Monitor - Dienst (Created by DeLorean23)
BASE="$BASE"
export VRM_HOME="\$BASE"
case "\$1" in
    start)
        pgrep -f vr-monitor-server.py >/dev/null 2>&1 && exit 0
        export DISPLAY=:0.0
        nohup python3 "\$BASE/vr-monitor-server.py" >/dev/null 2>&1 &
        ;;
    stop)
        pkill -f vr-monitor-server.py
        ;;
    status)
        pgrep -f vr-monitor-server.py >/dev/null 2>&1
        exit \$?
        ;;
    restart)
        "\$0" stop; sleep 1; "\$0" start
        ;;
esac
exit 0
EOF
    chmod +x "$SERVICE"
}

autostart_enabled() {
    [ -f "$CUSTOM" ] && grep -qF "$MARK_BEGIN" "$CUSTOM"
}

autostart_on() {
    write_service
    if command -v batocera-services >/dev/null 2>&1; then
        batocera-services enable vr-monitor >/dev/null 2>&1
    fi
    # Zusaetzlich ueber custom.sh, damit es auf jeder Batocera-Version startet
    if ! { [ -f "$CUSTOM" ] && grep -qF "$MARK_BEGIN" "$CUSTOM"; }; then
        [ -f "$CUSTOM" ] || printf '#!/bin/bash\n' > "$CUSTOM"
        {
            printf '\n%s\n' "$MARK_BEGIN"
            printf 'if [ "$1" = "start" ]; then\n    "%s" start\nfi\n' "$SERVICE"
            printf '%s\n' "$MARK_END"
        } >> "$CUSTOM"
        chmod +x "$CUSTOM"
    fi
}

autostart_off() {
    if command -v batocera-services >/dev/null 2>&1; then
        batocera-services disable vr-monitor >/dev/null 2>&1
    fi
    if [ -f "$CUSTOM" ] && grep -qF "$MARK_BEGIN" "$CUSTOM"; then
        awk -v b="$MARK_BEGIN" -v e="$MARK_END" '$0==b{skip=1} !skip{print} $0==e{skip=0}' "$CUSTOM" > "$CUSTOM.tmp" && mv "$CUSTOM.tmp" "$CUSTOM"
        # custom.sh nur loeschen, wenn nichts anderes drinsteht
        if ! grep -qvE '^[[:space:]]*(#.*)?$' "$CUSTOM"; then rm -f "$CUSTOM"; fi
    fi
}

server_start() {
    write_service
    "$SERVICE" start
    sleep 1
}

server_stop() {
    if [ -x "$SERVICE" ]; then "$SERVICE" stop; else pkill -f vr-monitor-server.py 2>/dev/null; fi
    sleep 1
}

# ----------------------------------------------------------------------------------
# Installieren / Aktualisieren
# ----------------------------------------------------------------------------------
do_install() {
    banner
    say "  Installation / Aktualisierung"
    say ""

    if [ ! -f "$SRC/vr-monitor-server.py" ] && [ ! -f "$SERVER" ]; then
        err "Die Server-Datei fehlt: $SRC/vr-monitor-server.py"
        say "      Bitte das ZIP komplett nach $UD entpacken (der Ordner 'VR Monitor Dateien'"
        say "      muss neben diesem Installer in roms/ports liegen)."
        return 1
    fi
    if ! command -v python3 >/dev/null 2>&1; then
        err "python3 wurde nicht gefunden (wird auf Batocera normalerweise mitgeliefert)."
        return 1
    fi

    progress 5 "Server an den richtigen Platz kopieren ..."
    mkdir -p "$BASE"
    if [ -f "$SRC/vr-monitor-server.py" ]; then
        cp -f "$SRC/vr-monitor-server.py" "$SERVER" || { printf '\n'; err "Kopieren fehlgeschlagen."; return 1; }
    fi
    chmod +x "$SERVER" 2>/dev/null

    progress 15 "Standard-Einstellungen anlegen ..."
    if [ ! -f "$CONF" ]; then
        cat > "$CONF" <<'EOF'
{
  "width": 1920,
  "height": 1080,
  "fps": 60,
  "bitrate_kbps": 20000,
  "audio": true
}
EOF
    fi

    progress 30 "ffmpeg pruefen ..."
    local ff
    ff=$(ffmpeg_path)
    local need_static=0
    if [ -z "$ff" ] || ! ffmpeg_usable "$ff"; then need_static=1; fi
    printf '\n'
    if [ "$need_static" -eq 1 ]; then
        warn "Das vorhandene ffmpeg reicht nicht aus (oder fehlt). Lade ein passendes herunter ..."
        mkdir -p "$BASE/bin" "$BASE/tmp"
        progress 40 "ffmpeg herunterladen (ca. 40 MB) ..."
        printf '\n'
        if command -v curl >/dev/null 2>&1; then
            curl -L --fail -# -o "$BASE/tmp/ffmpeg.tar.xz" "$FFMPEG_URL"
        else
            wget -O "$BASE/tmp/ffmpeg.tar.xz" "$FFMPEG_URL"
        fi
        if [ $? -ne 0 ] || [ ! -s "$BASE/tmp/ffmpeg.tar.xz" ]; then
            err "Download fehlgeschlagen. Internetverbindung pruefen und erneut starten."
            rm -rf "$BASE/tmp"
            return 1
        fi
        progress 70 "ffmpeg entpacken ..."
        printf '\n'
        ( cd "$BASE/tmp" && tar -xf ffmpeg.tar.xz ) || { err "Entpacken fehlgeschlagen."; rm -rf "$BASE/tmp"; return 1; }
        local found
        found=$(find "$BASE/tmp" -type f -name ffmpeg | head -n 1)
        if [ -z "$found" ]; then err "ffmpeg wurde im Download nicht gefunden."; rm -rf "$BASE/tmp"; return 1; fi
        cp "$found" "$BASE/bin/ffmpeg" && chmod +x "$BASE/bin/ffmpeg"
        rm -rf "$BASE/tmp"
        ff="$BASE/bin/ffmpeg"
        if ffmpeg_usable "$ff"; then ok "ffmpeg installiert."
        else warn "Dieses ffmpeg kann keinen Bildschirm aufnehmen oder kein H.264. Die Systempruefung zeigt Details."; fi
    else
        ok "ffmpeg ist vorhanden: $ff"
    fi

    progress 85 "Dienst einrichten ..."
    write_service
    progress 92 "Autostart einrichten ..."
    autostart_on
    progress 96 "Server starten ..."
    server_stop
    server_start
    progress 100 "Fertig"

    say ""
    ok "Installation abgeschlossen. Der Server wartet jetzt auf die Quest."
    say ""
    say "  Adresse dieses Batocera-PCs: $(my_ips)"
    say "  Die APK fuer die Brille (Quest 2 und Quest 3) liegt hier:"
    say "      $SRC/$APK_NAME"
    say "      (im Netzwerk: \\\\BATOCERA\\share\\roms\\ports\\VR Monitor Dateien)"
    say "  Die APK einmalig per SideQuest oder Meta Quest Developer Hub auf die Quest"
    say "  installieren, danach in der Bibliothek unter 'Unbekannte Quellen' starten."
    return 0
}

# ----------------------------------------------------------------------------------
# Systemprüfung
# ----------------------------------------------------------------------------------
do_check() {
    banner
    say "  Systempruefung"
    say ""
    if [ ! -f "$SERVER" ]; then err "Server nicht installiert."; return 1; fi
    local ff
    ff=$(ffmpeg_path)
    if [ -z "$ff" ]; then err "ffmpeg fehlt - bitte zuerst installieren."; return 1; fi
    say "  Server laeuft:  $(server_running && echo ja || echo nein)"
    say "  Autostart:      $(autostart_enabled && echo an || echo aus)"
    say "  Adresse:        $(my_ips)"
    say ""
    say "  Teste die Bildschirm-Aufnahme (ein paar Sekunden) ..."
    say ""
    local was=0
    if server_running; then was=1; server_stop; fi
    python3 "$SERVER" --selftest
    local rc=$?
    [ "$was" -eq 1 ] && server_start
    say ""
    [ "$rc" -eq 0 ] && ok "Aufnahme funktioniert." || err "Keine Aufnahme moeglich. Log: $BASE/server.log"
    return $rc
}

# ----------------------------------------------------------------------------------
# Qualität
# ----------------------------------------------------------------------------------
do_quality() {
    menu "Bildqualitaet fuer die Brille" \
        "1280x720,  60 Bilder/s,  10 Mbit/s  (schwaches WLAN)" \
        "1920x1080, 30 Bilder/s,  12 Mbit/s" \
        "1920x1080, 60 Bilder/s,  20 Mbit/s  (Standard)" \
        "2560x1440, 60 Bilder/s,  35 Mbit/s  (sehr gutes WLAN)" \
        "Zurueck"
    case "$MENU_RESULT" in
        0) config_set width 1280; config_set height 720;  config_set fps 60; config_set bitrate_kbps 10000 ;;
        1) config_set width 1920; config_set height 1080; config_set fps 30; config_set bitrate_kbps 12000 ;;
        2) config_set width 1920; config_set height 1080; config_set fps 60; config_set bitrate_kbps 20000 ;;
        3) config_set width 2560; config_set height 1440; config_set fps 60; config_set bitrate_kbps 35000 ;;
        *) return ;;
    esac
    banner
    ok "Gespeichert. Gilt ab der naechsten Verbindung der Brille."
    pause
}

do_audio() {
    local cur
    cur=$(config_get audio True)
    menu "Ton zur Brille uebertragen (aktuell: $cur)" "Ton an" "Ton aus" "Zurueck"
    case "$MENU_RESULT" in
        0) config_set audio true ;;
        1) config_set audio false ;;
        *) return ;;
    esac
    banner
    ok "Gespeichert. Gilt ab der naechsten Verbindung der Brille."
    pause
}

# ----------------------------------------------------------------------------------
# Deinstallieren (alles restlos)
# ----------------------------------------------------------------------------------
do_uninstall() { # do_uninstall [yes]
    banner
    say "  Deinstallieren"
    say ""
    say "  Entfernt: Server, Einstellungen, Log, ffmpeg (falls von hier heruntergeladen),"
    say "  Dienst und Autostart. Die Quest-App muss auf der Brille selbst deinstalliert werden."
    say "  Der Ordner 'VR Monitor Dateien' (mit der APK) bleibt, bis du den Installer entfernst."
    say ""
    if [ "$1" != "yes" ]; then
        menu "Wirklich alles entfernen?" "Abbrechen" "Ja, alles restlos entfernen"
        [ "$MENU_RESULT" -eq 1 ] || { say "  Abgebrochen."; return 0; }
    fi

    banner
    progress 10 "Server stoppen ..."
    server_stop
    progress 35 "Autostart entfernen ..."
    autostart_off
    progress 55 "Dienst entfernen ..."
    rm -f "$SERVICE"
    rmdir "$SERVICE_DIR" 2>/dev/null
    progress 75 "Dateien loeschen ..."
    rm -rf "$BASE"
    progress 100 "Fertig"
    say ""
    ok "Alles entfernt."

    [ "$1" = "yes" ] && return 0
    menu "Auch diesen Installer aus Ports entfernen?" "Nein, Installer behalten" "Ja, Installer auch entfernen"
    if [ "$MENU_RESULT" -eq 1 ]; then
        rm -rf "$SRC"
        rm -f "$PORTS_DIR/VR Monitor Installer.sh" "$PORTS_DIR/images/VR Monitor Installer-image.png"
        banner
        ok "Der Installer wurde entfernt. Zum Aktualisieren der Spieleliste ES neu laden."
        return 2
    fi
    return 0
}

# ----------------------------------------------------------------------------------
# Hauptmenue
# ----------------------------------------------------------------------------------
main_menu() {
    while true; do
        local run auto
        run=$(server_running && echo "laeuft" || echo "aus")
        auto=$(autostart_enabled && echo "an" || echo "aus")
        menu "Hauptmenue   (Server: $run, Autostart: $auto)" \
            "Installieren / Aktualisieren" \
            "Server starten" \
            "Server stoppen" \
            "Autostart an/aus" \
            "Bildqualitaet" \
            "Ton an/aus" \
            "Systempruefung" \
            "Adresse und Hilfe anzeigen" \
            "Deinstallieren (alles restlos)" \
            "Beenden"
        case "$MENU_RESULT" in
            0) do_install; pause ;;
            1) if [ -f "$SERVER" ]; then server_start; banner; ok "Server gestartet."; else banner; err "Zuerst installieren."; fi; pause ;;
            2) server_stop; banner; ok "Server gestoppt."; pause ;;
            3) banner
               if autostart_enabled; then autostart_off; ok "Autostart ist jetzt aus."
               elif [ -f "$SERVER" ]; then autostart_on; ok "Autostart ist jetzt an."
               else err "Zuerst installieren."; fi
               pause ;;
            4) do_quality ;;
            5) do_audio ;;
            6) do_check; pause ;;
            7) show_help; pause ;;
            8) do_uninstall; [ $? -eq 2 ] && { pause; return; }; pause ;;
            *) return ;;
        esac
    done
}

show_help() {
    banner
    say "  So geht es:"
    say "   1. Hier installieren (einmalig). Der Server wartet danach im Hintergrund."
    say "   2. Die APK auf die Quest installieren (Datei siehe unten)."
    say "   3. Brille aufsetzen, 'DeLorean VR Monitor' starten - das Bild erscheint."
    say ""
    say "  Controller in der Brille:"
    say "   A = Groesse   B = Kruemmung   X = neu zentrieren   Y = Info an/aus"
    say ""
    say "  Adresse dieses Batocera-PCs: $(my_ips)"
    say "  APK (Quest 2 und Quest 3): $SRC/$APK_NAME"
    say "  Log: $BASE/server.log"
}

# ----------------------------------------------------------------------------------
# Start
# ----------------------------------------------------------------------------------
case "$1" in
    --install)   do_install; exit $? ;;
    --uninstall) do_uninstall; exit $? ;;
    --uninstall-yes) do_uninstall yes; exit $? ;;
    --check)     do_check; exit $? ;;
    --start)     server_start; exit 0 ;;
    --stop)      server_stop; exit 0 ;;
    *)           main_menu ;;
esac
exit 0
