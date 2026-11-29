#!/usr/bin/env python3
# -*- coding: utf-8 -*-
# DeLorean VR Monitor - Server fuer Batocera
# Created by DeLorean23
#
# Wartet im Leerlauf (fast keine Last). Sobald sich die Quest-App verbindet,
# wird der Bildschirm (und der Ton) aufgenommen und an die Brille gesendet.
# Sobald die App sich trennt, wird die Aufnahme sofort wieder beendet.

import json
import os
import queue
import signal
import socket
import struct
import subprocess
import sys
import threading
import time

BASE = os.environ.get("VRM_HOME", "/userdata/system/vr-monitor")
CONF_FILE = os.path.join(BASE, "config.json")
LOG_FILE = os.path.join(BASE, "server.log")
CACHE_FILE = os.path.join(BASE, "pipeline.cache")
FFMPEG_LOCAL = os.path.join(BASE, "bin", "ffmpeg")

DEFAULTS = {
    "width": 1920,
    "height": 1080,
    "fps": 60,
    "bitrate_kbps": 20000,
    "audio": True,
    "video_port": 5600,
    "audio_port": 5601,
    "discovery_port": 5598,
    "display": ":0.0",
}

DISCOVER_MAGIC = b"DELOREAN-VR-MONITOR?"
ANSWER_MAGIC = b"DELOREAN-VR-MONITOR!"
MAX_QUEUE = 4          # mehr als so viele wartende Bilder -> aufholen ab dem naechsten Keyframe
STARTUP_TIMEOUT = 5.0  # so lange darf eine Aufnahme-Variante zum ersten Bild brauchen

stop_event = threading.Event()
log_lock = threading.Lock()


def log(msg):
    line = time.strftime("%Y-%m-%d %H:%M:%S ") + str(msg)
    with log_lock:
        try:
            with open(LOG_FILE, "a", encoding="utf-8") as f:
                f.write(line + "\n")
        except OSError:
            pass
        if sys.stdout.isatty() or os.environ.get("VRM_VERBOSE"):
            print(line, flush=True)


def load_config():
    cfg = dict(DEFAULTS)
    try:
        with open(CONF_FILE, "r", encoding="utf-8") as f:
            cfg.update(json.load(f))
    except (OSError, ValueError):
        pass
    for k in ("width", "height", "fps", "bitrate_kbps", "video_port", "audio_port", "discovery_port"):
        try:
            cfg[k] = int(cfg[k])
        except (TypeError, ValueError):
            cfg[k] = DEFAULTS[k]
    cfg["width"] -= cfg["width"] % 2
    cfg["height"] -= cfg["height"] % 2
    return cfg


def find_ffmpeg():
    if os.path.isfile(FFMPEG_LOCAL) and os.access(FFMPEG_LOCAL, os.X_OK):
        return FFMPEG_LOCAL
    for p in os.environ.get("PATH", "").split(os.pathsep) + ["/usr/bin", "/usr/local/bin"]:
        c = os.path.join(p, "ffmpeg")
        if os.path.isfile(c) and os.access(c, os.X_OK):
            return c
    return None


def drm_cards():
    try:
        return sorted("/dev/dri/" + n for n in os.listdir("/dev/dri") if n.startswith("card"))
    except OSError:
        return []


def render_nodes():
    try:
        return sorted("/dev/dri/" + n for n in os.listdir("/dev/dri") if n.startswith("renderD"))
    except OSError:
        return []


BSF = "dump_extra=freq=keyframe,h264_metadata=aud=insert"


def video_pipelines(cfg):
    """Liste aller Aufnahme-Varianten, in der Reihenfolge, in der sie probiert werden."""
    w, h, fps, br = cfg["width"], cfg["height"], cfg["fps"], cfg["bitrate_kbps"]
    gop = str(max(fps, 10))
    common_out = ["-bf", "0", "-g", gop, "-bsf:v", BSF, "-f", "h264", "pipe:1"]
    rate = ["-b:v", "%dk" % br, "-maxrate", "%dk" % br, "-bufsize", "%dk" % max(br // 4, 500)]
    pipes = []

    if os.environ.get("VRM_TEST_SOURCE"):
        # Nur fuer Tests ohne Grafikkarte: Testbild
        pipes.append(("test-x264", [
            "-f", "lavfi", "-i", "testsrc2=size=%dx%d:rate=%d" % (w, h, fps),
            "-vf", "format=yuv420p", "-c:v", "libx264", "-preset", "ultrafast", "-tune", "zerolatency",
        ] + rate + common_out))
        return pipes

    nodes = render_nodes()
    for card in drm_cards():
        node = nodes[0] if nodes else None
        # 1) Direktes Abgreifen der Grafikausgabe + Hardware-Encoder (am schnellsten)
        pipes.append(("kms-vaapi:" + card, [
            "-framerate", str(fps), "-device", card, "-f", "kmsgrab", "-i", "-",
            "-vf", "hwmap=derive_device=vaapi,scale_vaapi=w=%d:h=%d:format=nv12" % (w, h),
            "-c:v", "h264_vaapi", "-profile:v", "high",
        ] + rate + common_out))
    if nodes:
        # 2) X11-Bild + Hardware-Encoder
        pipes.append(("x11-vaapi", [
            "-vaapi_device", nodes[0],
            "-f", "x11grab", "-framerate", str(fps), "-i", cfg["display"],
            "-vf", "format=nv12,hwupload,scale_vaapi=w=%d:h=%d:format=nv12" % (w, h),
            "-c:v", "h264_vaapi", "-profile:v", "high",
        ] + rate + common_out))
    # 3) X11-Bild + Software-Encoder (Notloesung, belastet den Prozessor)
    pipes.append(("x11-x264", [
        "-f", "x11grab", "-framerate", str(fps), "-i", cfg["display"],
        "-vf", "scale=%d:%d,format=yuv420p" % (w, h),
        "-c:v", "libx264", "-preset", "ultrafast", "-tune", "zerolatency", "-profile:v", "high",
    ] + rate + common_out))
    return pipes


def ffmpeg_cmd(ffmpeg, args):
    return [ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin"] + args


ACTIVE_PROCS = set()
procs_lock = threading.Lock()


def spawn(cmd, **kw):
    p = subprocess.Popen(cmd, **kw)
    with procs_lock:
        ACTIVE_PROCS.add(p)
    return p


def kill_all():
    with procs_lock:
        procs = list(ACTIVE_PROCS)
    for p in procs:
        kill_proc(p)


def kill_proc(p):
    if p is None:
        return
    with procs_lock:
        ACTIVE_PROCS.discard(p)
    try:
        p.terminate()
        try:
            p.wait(timeout=1.5)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait(timeout=2)
    except Exception:
        pass


def read_cache():
    try:
        with open(CACHE_FILE, "r", encoding="utf-8") as f:
            return f.read().strip()
    except OSError:
        return ""


def write_cache(name):
    try:
        with open(CACHE_FILE, "w", encoding="utf-8") as f:
            f.write(name)
    except OSError:
        pass


def start_video(cfg):
    """Startet die erste Aufnahme-Variante, die ein Bild liefert. Gibt (proc, name, erste_daten) zurueck."""
    ffmpeg = find_ffmpeg()
    if not ffmpeg:
        log("FEHLER: ffmpeg nicht gefunden")
        return None, None, None
    env = dict(os.environ)
    env.setdefault("DISPLAY", cfg["display"])
    pipes = video_pipelines(cfg)
    cached = read_cache()
    pipes.sort(key=lambda p: 0 if p[0] == cached else 1)
    for name, args in pipes:
        cmd = ffmpeg_cmd(ffmpeg, args)
        log("Probiere Aufnahme: %s" % name)
        try:
            p = spawn(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
        except OSError as e:
            log("  Start nicht moeglich: %s" % e)
            continue
        result = {}

        def first_read():
            result["data"] = p.stdout.read1(65536)

        t = threading.Thread(target=first_read, daemon=True)
        t.start()
        t.join(STARTUP_TIMEOUT)
        data = result.get("data")
        if data:
            log("  laeuft: %s" % name)
            write_cache(name)
            return p, name, data
        err = b""
        kill_proc(p)
        try:
            err = p.stderr.read()[-600:]
        except Exception:
            pass
        log("  geht nicht: %s" % err.decode("utf-8", "replace").strip().replace("\n", " | "))
    return None, None, None


class AUSplitter:
    """Teilt einen H.264-Annex-B-Strom (mit AUD-Marken) in einzelne Bilder (Access Units)."""

    def __init__(self):
        self.buf = bytearray()
        self.scan = 0
        self.au_start = None

    def feed(self, data):
        self.buf += data
        out = []
        buf = self.buf
        while True:
            i = buf.find(b"\x00\x00\x01", self.scan)
            if i < 0:
                self.scan = max(len(buf) - 2, 0)
                break
            if i + 3 >= len(buf):
                self.scan = i
                break
            nal_type = buf[i + 3] & 0x1F
            start = i - 1 if (i > 0 and buf[i - 1] == 0) else i
            if nal_type == 9:
                if self.au_start is not None and start > self.au_start:
                    out.append(bytes(buf[self.au_start:start]))
                self.au_start = start
            self.scan = i + 3
        if self.au_start is not None and self.au_start > 0:
            del buf[:self.au_start]
            self.scan = max(self.scan - self.au_start, 0)
            self.au_start = 0
        elif self.au_start is None and len(buf) > 4 * 1024 * 1024:
            buf.clear()
            self.scan = 0
        return out


def is_keyframe(au):
    i = 0
    n = len(au)
    while True:
        i = au.find(b"\x00\x00\x01", i)
        if i < 0 or i + 3 >= n:
            return False
        if (au[i + 3] & 0x1F) == 5:
            return True
        i += 3


def tune_socket(s):
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_KEEPALIVE, 1)
    for opt, val in (("TCP_KEEPIDLE", 5), ("TCP_KEEPINTVL", 2), ("TCP_KEEPCNT", 3)):
        if hasattr(socket, opt):
            try:
                s.setsockopt(socket.IPPROTO_TCP, getattr(socket, opt), val)
            except OSError:
                pass
    s.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 512 * 1024)
    s.settimeout(5.0)


class Session:
    """Eine laufende Verbindung (Video oder Audio)."""

    def __init__(self):
        self.lock = threading.Lock()
        self.conn = None
        self.proc = None
        self.token = 0

    def replace(self, conn):
        with self.lock:
            old = self.conn
            self.conn = conn
            self.token += 1
            tok = self.token
        if old is not None:
            try:
                old.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            try:
                old.close()
            except OSError:
                pass
        return tok

    def is_current(self, tok):
        with self.lock:
            return tok == self.token


video_session = Session()
audio_session = Session()


def serve_video(conn, addr):
    cfg = load_config()
    tok = video_session.replace(conn)
    log("Video-Verbindung von %s" % addr[0])
    tune_socket(conn)
    proc, name, first = start_video(cfg)
    if proc is None:
        log("Keine Aufnahme moeglich - Verbindung wird beendet")
        try:
            conn.close()
        except OSError:
            pass
        return
    q = queue.Queue()
    alive = threading.Event()
    alive.set()
    state = {"need_idr": False}

    def reader():
        sp = AUSplitter()
        try:
            data = first
            while alive.is_set():
                for au in sp.feed(data):
                    if q.qsize() >= MAX_QUEUE:
                        # Empfaenger ist zu langsam: alles Alte verwerfen, ab naechstem Keyframe weitermachen
                        try:
                            while True:
                                q.get_nowait()
                        except queue.Empty:
                            pass
                        state["need_idr"] = True
                    q.put(au)
                data = proc.stdout.read1(65536)
                if not data:
                    break
        except Exception as e:
            log("Lesefehler: %s" % e)
        finally:
            alive.clear()
            q.put(None)

    rt = threading.Thread(target=reader, daemon=True)
    rt.start()
    try:
        conn.sendall(b"DVRM" + struct.pack(">HHIII", 1, 0, cfg["width"], cfg["height"], cfg["fps"]))
        sent = 0
        while alive.is_set() and video_session.is_current(tok) and not stop_event.is_set():
            try:
                au = q.get(timeout=1.0)
            except queue.Empty:
                continue
            if au is None:
                break
            if state["need_idr"]:
                if not is_keyframe(au):
                    continue
                state["need_idr"] = False
            conn.sendall(struct.pack(">I", len(au)) + au)
            sent += 1
        log("Video beendet (%d Bilder gesendet)" % sent)
    except (OSError, socket.timeout) as e:
        log("Video-Verbindung beendet: %s" % e)
    finally:
        alive.clear()
        kill_proc(proc)
        try:
            conn.close()
        except OSError:
            pass


def audio_source():
    for cmd in (["pactl", "get-default-sink"],):
        try:
            sink = subprocess.check_output(cmd, timeout=5, stderr=subprocess.DEVNULL).decode().strip()
            if sink:
                return sink + ".monitor"
        except Exception:
            pass
    try:
        out = subprocess.check_output(["pactl", "list", "short", "sources"], timeout=5,
                                      stderr=subprocess.DEVNULL).decode()
        for line in out.splitlines():
            parts = line.split("\t")
            if len(parts) > 1 and parts[1].endswith(".monitor"):
                return parts[1]
    except Exception:
        pass
    return None


def serve_audio(conn, addr):
    cfg = load_config()
    tok = audio_session.replace(conn)
    log("Audio-Verbindung von %s" % addr[0])
    tune_socket(conn)
    ffmpeg = find_ffmpeg()
    proc = None
    try:
        if os.environ.get("VRM_TEST_SOURCE"):
            args = ["-f", "lavfi", "-i", "sine=frequency=440:sample_rate=48000", "-ac", "2", "-ar", "48000",
                    "-f", "s16le", "pipe:1"]
        else:
            src = audio_source() if cfg.get("audio", True) else None
            if not ffmpeg or not src:
                log("Kein Ton moeglich (ffmpeg oder Audio-Quelle fehlt) - Audio-Verbindung wird beendet")
                return
            log("Audio-Quelle: %s" % src)
            args = ["-f", "pulse", "-fragment_size", "3840", "-i", src, "-ac", "2", "-ar", "48000",
                    "-f", "s16le", "pipe:1"]
        proc = spawn(ffmpeg_cmd(ffmpeg, args), stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        conn.sendall(b"DVRA" + struct.pack(">HHI", 1, 2, 48000))
        while audio_session.is_current(tok) and not stop_event.is_set():
            data = proc.stdout.read(3840)
            if not data:
                err = b""
                try:
                    err = proc.stderr.read()[-400:]
                except Exception:
                    pass
                log("Audio-Aufnahme endete: %s" % err.decode("utf-8", "replace").strip())
                break
            conn.sendall(data)
    except (OSError, socket.timeout) as e:
        log("Audio-Verbindung beendet: %s" % e)
    finally:
        kill_proc(proc)
        try:
            conn.close()
        except OSError:
            pass


def accept_loop(port, handler, label):
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("0.0.0.0", port))
    srv.listen(2)
    srv.settimeout(1.0)
    log("%s wartet auf Port %d" % (label, port))
    while not stop_event.is_set():
        try:
            conn, addr = srv.accept()
        except socket.timeout:
            continue
        except OSError:
            break
        threading.Thread(target=handler, args=(conn, addr), daemon=True).start()
    srv.close()


def discovery_loop(cfg):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(("0.0.0.0", cfg["discovery_port"]))
    s.settimeout(1.0)
    answer = ANSWER_MAGIC + json.dumps({
        "name": socket.gethostname(),
        "video": cfg["video_port"],
        "audio": cfg["audio_port"],
    }).encode()
    while not stop_event.is_set():
        try:
            data, addr = s.recvfrom(256)
        except socket.timeout:
            continue
        except OSError:
            break
        if data.startswith(DISCOVER_MAGIC):
            try:
                s.sendto(answer, addr)
            except OSError:
                pass
    s.close()


def selftest():
    """Systemprüfung: probiert alle Aufnahme-Varianten und meldet, welche funktioniert."""
    cfg = load_config()
    ffmpeg = find_ffmpeg()
    print("ffmpeg: %s" % (ffmpeg or "NICHT GEFUNDEN"))
    if not ffmpeg:
        return 1
    print("Grafikgeräte: %s" % (", ".join(drm_cards() + render_nodes()) or "keine gefunden"))
    print("Ton-Quelle: %s" % (audio_source() or "keine gefunden (Ton wird dann nicht übertragen)"))
    env = dict(os.environ)
    env.setdefault("DISPLAY", cfg["display"])
    good = []
    for name, args in video_pipelines(cfg):
        p = None
        try:
            p = spawn(ffmpeg_cmd(ffmpeg, args), stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env)
            result = {}

            def rd():
                total = 0
                t0 = time.time()
                while time.time() - t0 < 3.0:
                    d = p.stdout.read1(65536)
                    if not d:
                        break
                    total += len(d)
                result["n"] = total

            t = threading.Thread(target=rd, daemon=True)
            t.start()
            t.join(STARTUP_TIMEOUT + 3)
            n = result.get("n", 0)
            if n > 0:
                print("  OK      %s  (%d KB in 3 s)" % (name, n // 1024))
                good.append(name)
            else:
                kill_proc(p)
                err = p.stderr.read()[-300:].decode("utf-8", "replace").strip().replace("\n", " | ")
                print("  FEHLER  %s  %s" % (name, err))
        except OSError as e:
            print("  FEHLER  %s  %s" % (name, e))
        finally:
            kill_proc(p)
    if good:
        print("Ergebnis: %s wird verwendet." % good[0])
        return 0
    print("Ergebnis: keine Aufnahme-Variante funktioniert.")
    return 1


def main():
    if "--selftest" in sys.argv:
        sys.exit(selftest())
    if "--version" in sys.argv:
        print("DeLorean VR Monitor Server 1.0")
        return
    os.makedirs(BASE, exist_ok=True)
    try:
        if os.path.getsize(LOG_FILE) > 1024 * 1024:
            os.remove(LOG_FILE)
    except OSError:
        pass
    cfg = load_config()
    log("=== DeLorean VR Monitor Server startet (Created by DeLorean23) ===")
    log("ffmpeg: %s" % (find_ffmpeg() or "NICHT GEFUNDEN"))

    def bye(*_):
        stop_event.set()

    signal.signal(signal.SIGTERM, bye)
    signal.signal(signal.SIGINT, bye)

    threading.Thread(target=discovery_loop, args=(cfg,), daemon=True).start()
    threading.Thread(target=accept_loop, args=(cfg["audio_port"], serve_audio, "Audio"), daemon=True).start()
    accept_loop(cfg["video_port"], serve_video, "Video")
    kill_all()
    log("Server beendet")


if __name__ == "__main__":
    main()
