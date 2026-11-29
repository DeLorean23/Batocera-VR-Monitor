// DeLorean VR Monitor - Quest-App
// Created by DeLorean23
//
// Empfaengt den Bildschirm-Stream (H.264) und den Ton von Batocera und zeigt ihn auf
// einer grossen Leinwand im Raum. Die Leinwand ist ein OpenXR-Compositor-Layer
// (flach oder gekruemmt); das Video wird direkt vom Hardware-Decoder dorthin geschrieben.

#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>

#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <media/NdkMediaCodec.h>
#include <media/NdkMediaFormat.h>
#include <aaudio/AAudio.h>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define TAG "DeLoreanVR"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

#define XR_OK_OR(call, onfail)                                                   \
    do {                                                                         \
        XrResult _r = (call);                                                    \
        if (XR_FAILED(_r)) {                                                     \
            LOGE("%s fehlgeschlagen: %d", #call, (int)_r);                       \
            onfail;                                                              \
        }                                                                        \
    } while (0)

// ------------------------------------------------------------------------------------
// Einstellungen: Leinwandgroesse und Kruemmung
// ------------------------------------------------------------------------------------
static const float kDistance = 3.0f;  // Abstand der Leinwand in Metern
static const float kWidths[5] = {2.0f, 3.0f, 4.5f, 6.5f, 9.0f};
static const char* kCurveNames[4] = {"Flach", "Leicht", "Mittel", "Stark"};
static const float kCurveRadiusFactor[4] = {0.0f, 2.6f, 1.6f, 1.0f};  // Radius = Faktor * Abstand

static int g_size_idx = 2;
static int g_curve_idx = 2;
static std::string g_settings_path;

static void load_settings() {
    FILE* f = fopen(g_settings_path.c_str(), "r");
    if (!f) return;
    int s = 2, c = 2;
    if (fscanf(f, "%d %d", &s, &c) == 2) {
        if (s >= 0 && s < 5) g_size_idx = s;
        if (c >= 0 && c < 4) g_curve_idx = c;
    }
    fclose(f);
}

static void save_settings() {
    FILE* f = fopen(g_settings_path.c_str(), "w");
    if (!f) return;
    fprintf(f, "%d %d\n", g_size_idx, g_curve_idx);
    fclose(f);
}

// ------------------------------------------------------------------------------------
// Gemeinsamer Zustand zwischen Hauptthread (OpenXR) und Netzwerk-/Decoder-Threads
// ------------------------------------------------------------------------------------
enum NetStatus { ST_IDLE = 0, ST_SEARCHING, ST_CONNECTING, ST_STREAMING, ST_LOST };

static std::atomic<bool> g_quit{false};
static std::atomic<bool> g_want_stream{false};   // true nur, wenn die Brille die App sieht
static std::atomic<int> g_status{ST_IDLE};
static std::mutex g_fail_mx;
static std::string g_fail_text;
static void set_fail(const std::string& t) {
    std::lock_guard<std::mutex> lk(g_fail_mx);
    g_fail_text = t;
    LOGE("Abbruch: %s", t.c_str());
}
static std::string get_fail() {
    std::lock_guard<std::mutex> lk(g_fail_mx);
    return g_fail_text;
}
static std::atomic<bool> g_decoder_active{false};
static std::atomic<bool> g_video_ready{false};   // erstes Bild wurde dekodiert
static std::atomic<bool> g_audio_on{false};
static std::atomic<int> g_vw{1920}, g_vh{1080}, g_vfps{60};

static std::mutex g_mx;
static std::condition_variable g_cv;
static std::string g_host;           // geschuetzt durch g_mx
static std::string g_override_host;  // aus Intent-Extra "host"
static int g_req_w = 0, g_req_h = 0; // Wunsch des Netzwerk-Threads (g_mx)
static int g_req_serial = 0;         // g_mx
static int g_done_serial = 0;        // g_mx
static ANativeWindow* g_window = nullptr;  // g_mx

static int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

static bool should_run() { return !g_quit.load() && g_want_stream.load(); }

// ------------------------------------------------------------------------------------
// Netzwerk-Hilfen
// ------------------------------------------------------------------------------------
static bool read_exact(int fd, uint8_t* buf, size_t n, int idle_timeout_ms) {
    size_t got = 0;
    int64_t last = now_ms();
    while (got < n) {
        if (!should_run()) return false;
        struct pollfd p = {fd, POLLIN, 0};
        int r = poll(&p, 1, 250);
        if (r < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (r == 0) {
            if (now_ms() - last > idle_timeout_ms) return false;
            continue;
        }
        ssize_t k = recv(fd, buf + got, n - got, 0);
        if (k <= 0) return false;
        got += (size_t)k;
        last = now_ms();
    }
    return true;
}

static int connect_tcp(const std::string& host, int port, int timeout_ms) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host.c_str(), &a.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    int fl = fcntl(fd, F_GETFL, 0);
    fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int r = connect(fd, (struct sockaddr*)&a, sizeof(a));
    if (r < 0 && errno != EINPROGRESS) {
        close(fd);
        return -1;
    }
    if (r < 0) {
        struct pollfd p = {fd, POLLOUT, 0};
        if (poll(&p, 1, timeout_ms) <= 0) {
            close(fd);
            return -1;
        }
        int err = 0;
        socklen_t el = sizeof(err);
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
        if (err != 0) {
            close(fd);
            return -1;
        }
    }
    fcntl(fd, F_SETFL, fl);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    int rcv = 1 << 20;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof(rcv));
    return fd;
}

// Sucht den Batocera-Server per UDP-Rundruf im lokalen Netzwerk.
static bool discover(std::string& host, int& vport, int& aport) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return false;
    int one = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, &one, sizeof(one));

    std::vector<uint32_t> targets;
    targets.push_back(htonl(INADDR_BROADCAST));
    struct ifaddrs* ifa = nullptr;
    if (getifaddrs(&ifa) == 0) {
        for (struct ifaddrs* i = ifa; i; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !i->ifa_netmask) continue;
            if (!(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK)) continue;
            uint32_t ip = ((struct sockaddr_in*)i->ifa_addr)->sin_addr.s_addr;
            uint32_t mask = ((struct sockaddr_in*)i->ifa_netmask)->sin_addr.s_addr;
            targets.push_back(ip | ~mask);
        }
        freeifaddrs(ifa);
    }

    static const char kReq[] = "DELOREAN-VR-MONITOR?";
    static const char kAns[] = "DELOREAN-VR-MONITOR!";
    bool ok = false;
    for (int attempt = 0; attempt < 3 && should_run() && !ok; attempt++) {
        for (uint32_t t : targets) {
            struct sockaddr_in to;
            memset(&to, 0, sizeof(to));
            to.sin_family = AF_INET;
            to.sin_port = htons(5598);
            to.sin_addr.s_addr = t;
            sendto(s, kReq, sizeof(kReq) - 1, 0, (struct sockaddr*)&to, sizeof(to));
        }
        int64_t until = now_ms() + 1000;
        while (now_ms() < until && should_run()) {
            struct pollfd p = {s, POLLIN, 0};
            if (poll(&p, 1, 200) <= 0) continue;
            char buf[512];
            struct sockaddr_in from;
            socklen_t fl = sizeof(from);
            ssize_t n = recvfrom(s, buf, sizeof(buf) - 1, 0, (struct sockaddr*)&from, &fl);
            if (n < (ssize_t)sizeof(kAns) - 1 || memcmp(buf, kAns, sizeof(kAns) - 1) != 0) continue;
            buf[n] = 0;
            char ipstr[64];
            inet_ntop(AF_INET, &from.sin_addr, ipstr, sizeof(ipstr));
            host = ipstr;
            vport = 5600;
            aport = 5601;
            const char* v = strstr(buf, "\"video\":");
            if (v) vport = atoi(v + 8);
            const char* a = strstr(buf, "\"audio\":");
            if (a) aport = atoi(a + 8);
            ok = true;
            break;
        }
    }
    close(s);
    return ok;
}

// ------------------------------------------------------------------------------------
// H.264-Hilfen
// ------------------------------------------------------------------------------------
// Sucht SPS (7) und PPS (8) in einem Bild und gibt sie samt Startcode zurueck.
static void extract_sps_pps(const std::vector<uint8_t>& au, std::vector<uint8_t>& sps,
                            std::vector<uint8_t>& pps) {
    size_t n = au.size();
    std::vector<size_t> starts;  // Position der Startcodes (3 Byte 00 00 01)
    for (size_t i = 0; i + 3 < n; i++) {
        if (au[i] == 0 && au[i + 1] == 0 && au[i + 2] == 1) {
            starts.push_back(i);
            i += 2;
        }
    }
    for (size_t k = 0; k < starts.size(); k++) {
        size_t s = starts[k];
        size_t e = (k + 1 < starts.size()) ? starts[k + 1] : n;
        // Fuehrende Null des naechsten 4-Byte-Startcodes abschneiden
        while (e > s + 3 && au[e - 1] == 0) e--;
        int type = au[s + 3] & 0x1F;
        if (type == 7 || type == 8) {
            std::vector<uint8_t> nal;
            nal.push_back(0);
            nal.insert(nal.end(), au.begin() + s, au.begin() + e);
            if (type == 7 && sps.empty()) sps = nal;
            if (type == 8 && pps.empty()) pps = nal;
        }
    }
}

// ------------------------------------------------------------------------------------
// Decoder
// ------------------------------------------------------------------------------------
struct Decoder {
    AMediaCodec* codec = nullptr;
    std::thread out_thread;
    std::atomic<bool> running{false};
    int64_t pts = 0;
    int fps = 60;

    bool start(ANativeWindow* win, int w, int h, int fps_, const std::vector<uint8_t>& sps,
               const std::vector<uint8_t>& pps) {
        fps = fps_ > 0 ? fps_ : 60;
        codec = AMediaCodec_createDecoderByType("video/avc");
        if (!codec) {
            set_fail("Kein H.264-Decoder auf der Brille");
            return false;
        }
        AMediaFormat* f = AMediaFormat_new();
        AMediaFormat_setString(f, AMEDIAFORMAT_KEY_MIME, "video/avc");
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_WIDTH, w);
        AMediaFormat_setInt32(f, AMEDIAFORMAT_KEY_HEIGHT, h);
        if (!sps.empty()) AMediaFormat_setBuffer(f, "csd-0", sps.data(), sps.size());
        if (!pps.empty()) AMediaFormat_setBuffer(f, "csd-1", pps.data(), pps.size());
        AMediaFormat_setInt32(f, "low-latency", 1);
        AMediaFormat_setInt32(f, "priority", 0);
        AMediaFormat_setInt32(f, "vendor.qti-ext-dec-low-latency.enable", 1);
        media_status_t st = AMediaCodec_configure(codec, f, win, nullptr, 0);
        AMediaFormat_delete(f);
        if (st != AMEDIA_OK) {
            set_fail("Decoder configure Fehler " + std::to_string((int)st) + (sps.empty() ? " (kein SPS)" : "") + (pps.empty() ? " (kein PPS)" : ""));
            AMediaCodec_delete(codec);
            codec = nullptr;
            return false;
        }
        st = AMediaCodec_start(codec);
        if (st != AMEDIA_OK) {
            set_fail("Decoder start Fehler " + std::to_string((int)st));
            AMediaCodec_delete(codec);
            codec = nullptr;
            return false;
        }
        running = true;
        g_decoder_active = true;
        out_thread = std::thread([this]() {
            while (running) {
                AMediaCodecBufferInfo info;
                ssize_t idx = AMediaCodec_dequeueOutputBuffer(codec, &info, 10000);
                if (idx >= 0) {
                    AMediaCodec_releaseOutputBuffer(codec, (size_t)idx, true);
                    g_video_ready = true;
                }
            }
        });
        return true;
    }

    void feed(const std::vector<uint8_t>& au) {
        if (!codec) return;
        ssize_t i = AMediaCodec_dequeueInputBuffer(codec, 20000);
        if (i < 0) return;  // Decoder hinkt hinterher: Bild auslassen
        size_t cap = 0;
        uint8_t* buf = AMediaCodec_getInputBuffer(codec, (size_t)i, &cap);
        if (!buf || au.size() > cap) {
            AMediaCodec_queueInputBuffer(codec, (size_t)i, 0, 0, (uint64_t)pts, 0);
            return;
        }
        memcpy(buf, au.data(), au.size());
        AMediaCodec_queueInputBuffer(codec, (size_t)i, 0, au.size(), (uint64_t)pts, 0);
        pts += 1000000LL / fps;
    }

    void stop() {
        running = false;
        if (out_thread.joinable()) out_thread.join();
        if (codec) {
            AMediaCodec_stop(codec);
            AMediaCodec_delete(codec);
            codec = nullptr;
        }
        g_decoder_active = false;
        g_video_ready = false;
    }
};

// ------------------------------------------------------------------------------------
// Audio
// ------------------------------------------------------------------------------------
static void audio_thread_fn(std::string host, int port) {
    while (should_run() && g_status.load() == ST_STREAMING) {
        int fd = connect_tcp(host, port, 2000);
        if (fd < 0) {
            for (int i = 0; i < 12 && should_run() && g_status.load() == ST_STREAMING; i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            continue;
        }
        uint8_t hdr[12];
        if (!read_exact(fd, hdr, sizeof(hdr), 4000) || memcmp(hdr, "DVRA", 4) != 0) {
            close(fd);
            for (int i = 0; i < 12 && should_run() && g_status.load() == ST_STREAMING; i++)
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            continue;
        }
        AAudioStreamBuilder* b = nullptr;
        AAudioStream* stream = nullptr;
        AAudio_createStreamBuilder(&b);
        AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setSampleRate(b, 48000);
        AAudioStreamBuilder_setChannelCount(b, 2);
        AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setUsage(b, AAUDIO_USAGE_MEDIA);
        aaudio_result_t ar = AAudioStreamBuilder_openStream(b, &stream);
        AAudioStreamBuilder_delete(b);
        if (ar != AAUDIO_OK) {
            LOGE("AAudio openStream: %d", (int)ar);
            close(fd);
            std::this_thread::sleep_for(std::chrono::seconds(3));
            continue;
        }
        AAudioStream_requestStart(stream);
        g_audio_on = true;
        LOGI("Ton verbunden");

        std::vector<uint8_t> buf(3840);
        const int bytes_per_frame = 4;
        while (should_run() && g_status.load() == ST_STREAMING) {
            // Zu viel angestaut (Netz-Stau)? Alles bis auf ~60 ms verwerfen, damit der Ton nicht nachhinkt.
            int avail = 0;
            if (ioctl(fd, FIONREAD, &avail) == 0 && avail > 48000 * bytes_per_frame / 4) {
                int drop = avail - 48000 * bytes_per_frame / 16;
                drop -= drop % bytes_per_frame;
                std::vector<uint8_t> trash((size_t)drop);
                if (!read_exact(fd, trash.data(), trash.size(), 2000)) break;
            }
            if (!read_exact(fd, buf.data(), buf.size(), 4000)) break;
            aaudio_result_t w = AAudioStream_write(stream, buf.data(), (int)(buf.size() / bytes_per_frame),
                                                   100 * 1000 * 1000LL);
            if (w < 0) break;
        }
        g_audio_on = false;
        AAudioStream_requestStop(stream);
        AAudioStream_close(stream);
        close(fd);
    }
    g_audio_on = false;
}

// ------------------------------------------------------------------------------------
// Netzwerk-Hauptschleife
// ------------------------------------------------------------------------------------
static bool read_au(int fd, std::vector<uint8_t>& au) {
    uint8_t lb[4];
    if (!read_exact(fd, lb, 4, 4000)) return false;
    uint32_t len = ((uint32_t)lb[0] << 24) | ((uint32_t)lb[1] << 16) | ((uint32_t)lb[2] << 8) | lb[3];
    if (len == 0 || len > 8u * 1024 * 1024) return false;
    au.resize(len);
    return read_exact(fd, au.data(), len, 4000);
}

static void run_stream(const std::string& host, int vport, int aport) {
    g_status = ST_CONNECTING;
    { std::lock_guard<std::mutex> lk(g_fail_mx); g_fail_text.clear(); }
    int fd = connect_tcp(host, vport, 3000);
    if (fd < 0) {
        set_fail("Server nicht erreichbar (Port " + std::to_string(vport) + ")");
        g_status = ST_LOST;
        return;
    }
    uint8_t hdr[20];
    if (!read_exact(fd, hdr, sizeof(hdr), 8000) || memcmp(hdr, "DVRM", 4) != 0) {
        set_fail("Kein Videokopf vom Server");
        close(fd);
        g_status = ST_LOST;
        return;
    }
    auto be32 = [&](int o) {
        return ((uint32_t)hdr[o] << 24) | ((uint32_t)hdr[o + 1] << 16) | ((uint32_t)hdr[o + 2] << 8) | hdr[o + 3];
    };
    int w = (int)be32(8), h = (int)be32(12), fps = (int)be32(16);
    if (w < 64 || h < 64 || w > 7680 || h > 4320) {
        close(fd);
        g_status = ST_LOST;
        return;
    }
    LOGI("Stream %dx%d @ %d fps", w, h, fps);

    // Erstes Bild abwarten (enthaelt SPS/PPS)
    std::vector<uint8_t> au;
    if (!read_au(fd, au)) {
        set_fail("Erstes Bild kam nicht an");
        close(fd);
        g_status = ST_LOST;
        return;
    }
    std::vector<uint8_t> sps, pps;
    extract_sps_pps(au, sps, pps);

    // Leinwand (Android-Surface) vom Hauptthread anfordern
    ANativeWindow* win = nullptr;
    {
        std::unique_lock<std::mutex> lk(g_mx);
        g_req_w = w;
        g_req_h = h;
        int serial = ++g_req_serial;
        g_cv.wait_for(lk, std::chrono::seconds(5), [&] { return g_done_serial == serial || !should_run(); });
        if (g_done_serial != serial) {
            lk.unlock();
            set_fail("Leinwand wurde nicht angelegt (Zeitueberschreitung)");
            close(fd);
            g_status = ST_LOST;
            return;
        }
        win = g_window;
    }
    if (!win) {
        if (get_fail().empty()) set_fail("Leinwand nicht verfuegbar");
        close(fd);
        g_status = ST_LOST;
        return;
    }

    Decoder dec;
    if (!dec.start(win, w, h, fps, sps, pps)) {
        close(fd);
        g_status = ST_LOST;
        return;
    }
    g_vw = w;
    g_vh = h;
    g_vfps = fps;
    g_status = ST_STREAMING;
    std::thread audio(audio_thread_fn, host, aport);

    dec.feed(au);
    while (should_run()) {
        if (!read_au(fd, au)) {
            set_fail("Videostrom abgebrochen");
            break;
        }
        dec.feed(au);
    }

    g_status = ST_LOST;
    if (audio.joinable()) audio.join();
    dec.stop();
    close(fd);
}

static void net_thread_fn() {
    while (!g_quit.load()) {
        if (!g_want_stream.load()) {
            g_status = ST_IDLE;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        std::string host;
        int vport = 5600, aport = 5601;
        std::string ov;
        {
            std::lock_guard<std::mutex> lk(g_mx);
            ov = g_override_host;
        }
        if (!ov.empty()) {
            host = ov;
        } else {
            g_status = ST_SEARCHING;
            if (!discover(host, vport, aport)) continue;
        }
        {
            std::lock_guard<std::mutex> lk(g_mx);
            g_host = host;
        }
        run_stream(host, vport, aport);
        for (int i = 0; i < 8 && should_run(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
}

// ------------------------------------------------------------------------------------
// OpenXR
// ------------------------------------------------------------------------------------
struct Xr {
    XrInstance instance = XR_NULL_HANDLE;
    XrSystemId system = XR_NULL_SYSTEM_ID;
    XrSession session = XR_NULL_HANDLE;
    XrSpace local = XR_NULL_HANDLE;
    XrSpace view = XR_NULL_HANDLE;
    XrSessionState state = XR_SESSION_STATE_UNKNOWN;
    bool running = false;
    bool exit_requested = false;

    // Video-Swapchain (Android-Surface)
    XrSwapchain video_sc = XR_NULL_HANDLE;
    int video_w = 0, video_h = 0;

    // Info-Tafel
    XrSwapchain panel_sc = XR_NULL_HANDLE;
    std::vector<XrSwapchainImageOpenGLESKHR> panel_images;
    bool panel_dirty = true;
    std::string panel_key;
    bool panel_manual = false;  // per Y-Taste eingeblendet

    // Eingabe
    XrActionSet action_set = XR_NULL_HANDLE;
    XrAction a_size = XR_NULL_HANDLE, a_curve = XR_NULL_HANDLE, a_recenter = XR_NULL_HANDLE, a_info = XR_NULL_HANDLE;

    // Leinwand-Anker (Position + Drehung um die senkrechte Achse)
    bool anchor_valid = false;
    XrVector3f anchor_pos{0, 0, -kDistance};
    float anchor_yaw = 0.0f;
    bool want_recenter = true;

    bool has_cylinder = false;
    bool has_surface_sc = false;
};

static Xr xr;
static bool g_activity_resumed = false;
static struct android_app* g_app = nullptr;
static JNIEnv* g_env = nullptr;

static EGLDisplay g_dpy = EGL_NO_DISPLAY;
static EGLContext g_ctx = EGL_NO_CONTEXT;
static EGLSurface g_pbuf = EGL_NO_SURFACE;
static EGLConfig g_cfg = nullptr;

static PFN_xrGetOpenGLESGraphicsRequirementsKHR pfnGetGLESReq = nullptr;
static PFN_xrCreateSwapchainAndroidSurfaceKHR pfnCreateSurfaceSwapchain = nullptr;

static bool init_egl() {
    g_dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g_dpy == EGL_NO_DISPLAY || !eglInitialize(g_dpy, nullptr, nullptr)) return false;
    const EGLint cfg_attr[] = {EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
                               EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                               EGL_NONE};
    EGLint n = 0;
    if (!eglChooseConfig(g_dpy, cfg_attr, &g_cfg, 1, &n) || n < 1) return false;
    const EGLint ctx_attr[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    g_ctx = eglCreateContext(g_dpy, g_cfg, EGL_NO_CONTEXT, ctx_attr);
    if (g_ctx == EGL_NO_CONTEXT) return false;
    const EGLint pb_attr[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    g_pbuf = eglCreatePbufferSurface(g_dpy, g_cfg, pb_attr);
    if (g_pbuf == EGL_NO_SURFACE) return false;
    return eglMakeCurrent(g_dpy, g_pbuf, g_pbuf, g_ctx) == EGL_TRUE;
}

static bool has_ext(const std::vector<XrExtensionProperties>& list, const char* name) {
    for (auto& e : list)
        if (strcmp(e.extensionName, name) == 0) return true;
    return false;
}

static std::string get_intent_string(const char* key) {
    JNIEnv* env = g_env;
    jobject act = g_app->activity->clazz;
    jclass cls = env->GetObjectClass(act);
    jmethodID gi = env->GetMethodID(cls, "getIntent", "()Landroid/content/Intent;");
    jobject intent = env->CallObjectMethod(act, gi);
    std::string out;
    if (intent && !env->ExceptionCheck()) {
        jclass ic = env->GetObjectClass(intent);
        jmethodID gs = env->GetMethodID(ic, "getStringExtra", "(Ljava/lang/String;)Ljava/lang/String;");
        jstring k = env->NewStringUTF(key);
        jstring v = (jstring)env->CallObjectMethod(intent, gs, k);
        if (v) {
            const char* c = env->GetStringUTFChars(v, nullptr);
            if (c) out = c;
            env->ReleaseStringUTFChars(v, c);
            env->DeleteLocalRef(v);
        }
        env->DeleteLocalRef(k);
        env->DeleteLocalRef(ic);
        env->DeleteLocalRef(intent);
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    return out;
}

static jclass g_panel_class = nullptr;
static jmethodID g_panel_upload = nullptr;

static bool init_panel_java() {
    JNIEnv* env = g_env;
    jobject act = g_app->activity->clazz;
    jclass actc = env->GetObjectClass(act);
    jmethodID gcl = env->GetMethodID(actc, "getClassLoader", "()Ljava/lang/ClassLoader;");
    jobject cl = env->CallObjectMethod(act, gcl);
    jclass clc = env->FindClass("java/lang/ClassLoader");
    jmethodID lc = env->GetMethodID(clc, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
    jstring name = env->NewStringUTF("de.delorean23.vrmonitor.Panel");
    jclass pc = (jclass)env->CallObjectMethod(cl, lc, name);
    if (env->ExceptionCheck() || !pc) {
        env->ExceptionClear();
        return false;
    }
    g_panel_class = (jclass)env->NewGlobalRef(pc);
    g_panel_upload = env->GetStaticMethodID(g_panel_class, "upload", "(III[Ljava/lang/String;)V");
    return g_panel_upload != nullptr;
}

static void panel_upload_texture(unsigned int tex, int w, int h, const std::vector<std::string>& lines) {
    JNIEnv* env = g_env;
    jclass sc = env->FindClass("java/lang/String");
    jobjectArray arr = env->NewObjectArray((jsize)lines.size(), sc, nullptr);
    for (size_t i = 0; i < lines.size(); i++) {
        jstring s = env->NewStringUTF(lines[i].c_str());
        env->SetObjectArrayElement(arr, (jsize)i, s);
        env->DeleteLocalRef(s);
    }
    env->CallStaticVoidMethod(g_panel_class, g_panel_upload, (jint)tex, (jint)w, (jint)h, arr);
    if (env->ExceptionCheck()) {
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
    env->DeleteLocalRef(arr);
    env->DeleteLocalRef(sc);
}

static const int kPanelW = 1024, kPanelH = 420;

static bool create_panel_swapchain() {
    uint32_t n = 0;
    xrEnumerateSwapchainFormats(xr.session, 0, &n, nullptr);
    std::vector<int64_t> fmts(n);
    xrEnumerateSwapchainFormats(xr.session, n, &n, fmts.data());
    int64_t fmt = 0;
    for (int64_t f : fmts)
        if (f == GL_RGBA8) fmt = f;
    if (!fmt)
        for (int64_t f : fmts)
            if (f == GL_SRGB8_ALPHA8) fmt = f;
    if (!fmt && !fmts.empty()) fmt = fmts[0];
    XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    ci.usageFlags = XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    ci.format = fmt;
    ci.sampleCount = 1;
    ci.width = kPanelW;
    ci.height = kPanelH;
    ci.faceCount = 1;
    ci.arraySize = 1;
    ci.mipCount = 1;
    XR_OK_OR(xrCreateSwapchain(xr.session, &ci, &xr.panel_sc), return false);
    uint32_t cnt = 0;
    xrEnumerateSwapchainImages(xr.panel_sc, 0, &cnt, nullptr);
    xr.panel_images.assign(cnt, XrSwapchainImageOpenGLESKHR{XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
    xrEnumerateSwapchainImages(xr.panel_sc, cnt, &cnt, (XrSwapchainImageBaseHeader*)xr.panel_images.data());
    return true;
}

static std::vector<std::string> build_panel_lines() {
    std::vector<std::string> l;
    l.push_back("DeLorean VR Monitor");
    int st = g_status.load();
    std::string host;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        host = g_host;
    }
    char buf[160];
    switch (st) {
        case ST_SEARCHING:
            l.push_back("Suche Batocera im Netzwerk ...");
            l.push_back("Batocera an? Server laeuft? Gleiches Netz?");
            break;
        case ST_CONNECTING:
            snprintf(buf, sizeof(buf), "Verbinde mit %s ...", host.c_str());
            l.push_back(buf);
            l.push_back("");
            break;
        case ST_STREAMING:
            snprintf(buf, sizeof(buf), "Verbunden mit %s", host.c_str());
            l.push_back(buf);
            snprintf(buf, sizeof(buf), "%dx%d, %d Bilder/s, Ton: %s", g_vw.load(), g_vh.load(), g_vfps.load(),
                     g_audio_on.load() ? "an" : "aus");
            l.push_back(buf);
            break;
        case ST_LOST:
            l.push_back("Verbindung verloren - neuer Versuch ...");
            l.push_back(get_fail());
            break;
        default:
            l.push_back("Warte ...");
            l.push_back("");
            break;
    }
    snprintf(buf, sizeof(buf), "Größe: %d von 5     Krümmung: %s", g_size_idx + 1, kCurveNames[g_curve_idx]);
    l.push_back(buf);
    l.push_back("A: Größe   B: Krümmung   X: neu zentrieren   Y: Info an/aus");
    return l;
}

static void update_panel_if_needed() {
    if (xr.panel_sc == XR_NULL_HANDLE) return;
    std::vector<std::string> lines = build_panel_lines();
    std::string key;
    for (auto& s : lines) key += s + "\n";
    if (key == xr.panel_key && !xr.panel_dirty) return;
    xr.panel_key = key;
    xr.panel_dirty = false;

    uint32_t idx = 0;
    XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    XR_OK_OR(xrAcquireSwapchainImage(xr.panel_sc, &ai, &idx), return);
    XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wi.timeout = XR_INFINITE_DURATION;
    XR_OK_OR(xrWaitSwapchainImage(xr.panel_sc, &wi), return);
    panel_upload_texture(xr.panel_images[idx].image, kPanelW, kPanelH, lines);
    glFlush();
    XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    xrReleaseSwapchainImage(xr.panel_sc, &ri);
}

// Erzeugt (oder ersetzt) die Video-Leinwand, wenn der Netzwerk-Thread sie anfordert.
static void service_video_request() {
    int w, h, serial;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        if (g_req_serial == g_done_serial) return;
        w = g_req_w;
        h = g_req_h;
        serial = g_req_serial;
    }
    // Alte Leinwand freigeben (der Decoder ist zu diesem Zeitpunkt schon beendet)
    {
        std::lock_guard<std::mutex> lk(g_mx);
        if (g_window) {
            ANativeWindow_release(g_window);
            g_window = nullptr;
        }
    }
    if (xr.video_sc != XR_NULL_HANDLE) {
        xrDestroySwapchain(xr.video_sc);
        xr.video_sc = XR_NULL_HANDLE;
    }
    ANativeWindow* win = nullptr;
    std::string detail;
    if (!xr.has_surface_sc) {
        detail = "Erweiterung android_surface_swapchain fehlt";
    } else if (!pfnCreateSurfaceSwapchain) {
        detail = "Funktion xrCreateSwapchainAndroidSurfaceKHR fehlt";
    } else {
        struct Variant { int64_t format; XrSwapchainUsageFlags usage; };
        const Variant variants[] = {
            {GL_RGBA8, XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT},
            {GL_RGBA8, XR_SWAPCHAIN_USAGE_SAMPLED_BIT},
            {GL_SRGB8_ALPHA8, XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT},
            {0, XR_SWAPCHAIN_USAGE_SAMPLED_BIT},
            {0, 0},
        };
        int n = 0;
        for (const Variant& v : variants) {
            n++;
            XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
            ci.usageFlags = v.usage;
            ci.format = v.format;
            ci.sampleCount = 1;
            ci.width = (uint32_t)w;
            ci.height = (uint32_t)h;
            ci.faceCount = 1;
            ci.arraySize = 1;
            ci.mipCount = 1;
            jobject surface = nullptr;
            XrSwapchain sc = XR_NULL_HANDLE;
            XrResult r = pfnCreateSurfaceSwapchain(xr.session, &ci, &sc, &surface);
            LOGI("Surface-Swapchain Variante %d: %d (surface=%p)", n, (int)r, (void*)surface);
            if (XR_SUCCEEDED(r) && surface) {
                xr.video_sc = sc;
                win = ANativeWindow_fromSurface(g_env, surface);
                g_env->DeleteLocalRef(surface);
                xr.video_w = w;
                xr.video_h = h;
                break;
            }
            if (!detail.empty()) detail += ", ";
            detail += std::to_string(n) + ":" + std::to_string((int)r) + (XR_SUCCEEDED(r) ? "(kein Surface)" : "");
            if (XR_SUCCEEDED(r) && sc != XR_NULL_HANDLE) xrDestroySwapchain(sc);
        }
        if (!win) detail = "Surface-Swapchain Fehler " + detail;
    }
    if (!win) set_fail(detail);
    {
        std::lock_guard<std::mutex> lk(g_mx);
        g_window = win;
        g_done_serial = serial;
    }
    g_cv.notify_all();
}

static XrQuaternionf yaw_quat(float yaw) {
    XrQuaternionf q;
    q.x = 0;
    q.y = std::sin(yaw * 0.5f);
    q.z = 0;
    q.w = std::cos(yaw * 0.5f);
    return q;
}

static void do_recenter(XrTime time) {
    XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
    if (XR_FAILED(xrLocateSpace(xr.view, xr.local, time, &loc))) return;
    const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if ((loc.locationFlags & need) != need) return;
    const XrQuaternionf& q = loc.pose.orientation;
    // Blickrichtung des Kopfes (-Z gedreht) in die Waagerechte projizieren
    float fx = -(2.0f * (q.x * q.z + q.w * q.y));
    float fz = -(1.0f - 2.0f * (q.x * q.x + q.y * q.y));
    if (std::fabs(fx) < 1e-4f && std::fabs(fz) < 1e-4f) return;
    float yaw = std::atan2(-fx, -fz);
    float len = std::sqrt(fx * fx + fz * fz);
    fx /= len;
    fz /= len;
    xr.anchor_yaw = yaw;
    xr.anchor_pos.x = loc.pose.position.x + fx * kDistance;
    xr.anchor_pos.y = loc.pose.position.y;
    xr.anchor_pos.z = loc.pose.position.z + fz * kDistance;
    xr.anchor_valid = true;
    xr.want_recenter = false;
}

static bool action_pressed(XrAction a) {
    XrActionStateGetInfo gi{XR_TYPE_ACTION_STATE_GET_INFO};
    gi.action = a;
    XrActionStateBoolean st{XR_TYPE_ACTION_STATE_BOOLEAN};
    if (XR_FAILED(xrGetActionStateBoolean(xr.session, &gi, &st))) return false;
    return st.isActive && st.changedSinceLastSync && st.currentState;
}

static void poll_input() {
    XrActiveActionSet as{xr.action_set, XR_NULL_PATH};
    XrActionsSyncInfo si{XR_TYPE_ACTIONS_SYNC_INFO};
    si.countActiveActionSets = 1;
    si.activeActionSets = &as;
    if (XR_FAILED(xrSyncActions(xr.session, &si))) return;
    if (action_pressed(xr.a_size)) {
        g_size_idx = (g_size_idx + 1) % 5;
        save_settings();
        LOGI("Groesse %d", g_size_idx);
    }
    if (action_pressed(xr.a_curve)) {
        g_curve_idx = (g_curve_idx + 1) % 4;
        save_settings();
        LOGI("Kruemmung %d", g_curve_idx);
    }
    if (action_pressed(xr.a_recenter)) xr.want_recenter = true;
    if (action_pressed(xr.a_info)) {
        xr.panel_manual = !xr.panel_manual;
    }
}

static XrPath path_of(const char* s) {
    XrPath p = XR_NULL_PATH;
    xrStringToPath(xr.instance, s, &p);
    return p;
}

static bool init_input() {
    XrActionSetCreateInfo asi{XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(asi.actionSetName, "main");
    strcpy(asi.localizedActionSetName, "Leinwand");
    XR_OK_OR(xrCreateActionSet(xr.instance, &asi, &xr.action_set), return false);
    auto mk = [&](XrAction& a, const char* name, const char* loc) {
        XrActionCreateInfo ai{XR_TYPE_ACTION_CREATE_INFO};
        ai.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
        strcpy(ai.actionName, name);
        strcpy(ai.localizedActionName, loc);
        return XR_SUCCEEDED(xrCreateAction(xr.action_set, &ai, &a));
    };
    if (!mk(xr.a_size, "next_size", "Groesse") || !mk(xr.a_curve, "next_curve", "Kruemmung") ||
        !mk(xr.a_recenter, "recenter", "Neu zentrieren") || !mk(xr.a_info, "info", "Info"))
        return false;

    XrActionSuggestedBinding b[4];
    b[0] = {xr.a_size, path_of("/user/hand/right/input/a/click")};
    b[1] = {xr.a_curve, path_of("/user/hand/right/input/b/click")};
    b[2] = {xr.a_recenter, path_of("/user/hand/left/input/x/click")};
    b[3] = {xr.a_info, path_of("/user/hand/left/input/y/click")};
    XrInteractionProfileSuggestedBinding sb{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    sb.interactionProfile = path_of("/interaction_profiles/oculus/touch_controller");
    sb.countSuggestedBindings = 4;
    sb.suggestedBindings = b;
    XR_OK_OR(xrSuggestInteractionProfileBindings(xr.instance, &sb), return false);

    XrSessionActionSetsAttachInfo ai{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    ai.countActionSets = 1;
    ai.actionSets = &xr.action_set;
    XR_OK_OR(xrAttachSessionActionSets(xr.session, &ai), return false);
    return true;
}

static bool init_openxr() {
    PFN_xrInitializeLoaderKHR initLoader = nullptr;
    xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction*)&initLoader);
    if (initLoader) {
        XrLoaderInitInfoAndroidKHR li{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
        li.applicationVM = g_app->activity->vm;
        li.applicationContext = g_app->activity->clazz;
        XR_OK_OR(initLoader((const XrLoaderInitInfoBaseHeaderKHR*)&li), return false);
    }

    uint32_t n = 0;
    xrEnumerateInstanceExtensionProperties(nullptr, 0, &n, nullptr);
    std::vector<XrExtensionProperties> exts(n, XrExtensionProperties{XR_TYPE_EXTENSION_PROPERTIES});
    xrEnumerateInstanceExtensionProperties(nullptr, n, &n, exts.data());

    std::vector<const char*> want;
    if (!has_ext(exts, XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME)) {
        LOGE("OpenGL ES wird nicht unterstuetzt");
        return false;
    }
    want.push_back(XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME);
    if (has_ext(exts, XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME)) want.push_back(XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME);
    xr.has_surface_sc = has_ext(exts, XR_KHR_ANDROID_SURFACE_SWAPCHAIN_EXTENSION_NAME);
    if (xr.has_surface_sc) want.push_back(XR_KHR_ANDROID_SURFACE_SWAPCHAIN_EXTENSION_NAME);
    xr.has_cylinder = has_ext(exts, XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME);
    if (xr.has_cylinder) want.push_back(XR_KHR_COMPOSITION_LAYER_CYLINDER_EXTENSION_NAME);
    LOGI("Surface-Swapchain: %d, Zylinder: %d", (int)xr.has_surface_sc, (int)xr.has_cylinder);

    XrInstanceCreateInfoAndroidKHR ia{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    ia.applicationVM = g_app->activity->vm;
    ia.applicationActivity = g_app->activity->clazz;

    XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
    ci.next = &ia;
    strcpy(ci.applicationInfo.applicationName, "DeLorean VR Monitor");
    ci.applicationInfo.applicationVersion = 1;
    strcpy(ci.applicationInfo.engineName, "DeLorean23");
    ci.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
    ci.enabledExtensionCount = (uint32_t)want.size();
    ci.enabledExtensionNames = want.data();
    XR_OK_OR(xrCreateInstance(&ci, &xr.instance), return false);

    XrSystemGetInfo gi{XR_TYPE_SYSTEM_GET_INFO};
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR_OK_OR(xrGetSystem(xr.instance, &gi, &xr.system), return false);

    xrGetInstanceProcAddr(xr.instance, "xrGetOpenGLESGraphicsRequirementsKHR", (PFN_xrVoidFunction*)&pfnGetGLESReq);
    xrGetInstanceProcAddr(xr.instance, "xrCreateSwapchainAndroidSurfaceKHR", (PFN_xrVoidFunction*)&pfnCreateSurfaceSwapchain);
    if (!pfnGetGLESReq) return false;
    XrGraphicsRequirementsOpenGLESKHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    XR_OK_OR(pfnGetGLESReq(xr.instance, xr.system, &req), return false);

    if (!init_egl()) {
        LOGE("EGL-Start fehlgeschlagen");
        return false;
    }

    XrGraphicsBindingOpenGLESAndroidKHR gb{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
    gb.display = g_dpy;
    gb.config = g_cfg;
    gb.context = g_ctx;
    XrSessionCreateInfo si{XR_TYPE_SESSION_CREATE_INFO};
    si.next = &gb;
    si.systemId = xr.system;
    XR_OK_OR(xrCreateSession(xr.instance, &si, &xr.session), return false);

    XrReferenceSpaceCreateInfo rs{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    rs.poseInReferenceSpace.orientation.w = 1.0f;
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    XR_OK_OR(xrCreateReferenceSpace(xr.session, &rs, &xr.local), return false);
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    XR_OK_OR(xrCreateReferenceSpace(xr.session, &rs, &xr.view), return false);

    if (!init_input()) LOGW("Controller-Eingabe konnte nicht eingerichtet werden");
    if (!init_panel_java()) LOGW("Info-Tafel (Java) nicht verfuegbar");
    else if (!create_panel_swapchain()) LOGW("Info-Tafel-Swapchain fehlgeschlagen");
    return true;
}

static void handle_session_state(XrSessionState s) {
    xr.state = s;
    LOGI("Sitzungsstatus: %d", (int)s);
    switch (s) {
        case XR_SESSION_STATE_READY: {
            XrSessionBeginInfo bi{XR_TYPE_SESSION_BEGIN_INFO};
            bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            if (XR_SUCCEEDED(xrBeginSession(xr.session, &bi))) xr.running = true;
            break;
        }
        case XR_SESSION_STATE_STOPPING: {
            g_want_stream = false;
            // Warten, bis der Decoder nichts mehr in die Leinwand schreibt
            for (int i = 0; i < 40 && g_decoder_active.load(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(50));
            xrEndSession(xr.session);
            xr.running = false;
            break;
        }
        case XR_SESSION_STATE_EXITING:
        case XR_SESSION_STATE_LOSS_PENDING:
            xr.exit_requested = true;
            break;
        default:
            break;
    }
    bool visible = (s == XR_SESSION_STATE_VISIBLE || s == XR_SESSION_STATE_FOCUSED) && xr.running && g_activity_resumed;
    g_want_stream = visible;
    g_cv.notify_all();
    if (s == XR_SESSION_STATE_FOCUSED) xr.want_recenter = xr.want_recenter || !xr.anchor_valid;
}

static void poll_xr_events() {
    for (;;) {
        XrEventDataBuffer ev{XR_TYPE_EVENT_DATA_BUFFER};
        if (xrPollEvent(xr.instance, &ev) != XR_SUCCESS) break;
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            handle_session_state(((XrEventDataSessionStateChanged*)&ev)->state);
        } else if (ev.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
            xr.exit_requested = true;
        }
    }
}

static void render_frame() {
    XrFrameWaitInfo wi{XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState fs{XR_TYPE_FRAME_STATE};
    if (XR_FAILED(xrWaitFrame(xr.session, &wi, &fs))) return;
    XrFrameBeginInfo bi{XR_TYPE_FRAME_BEGIN_INFO};
    if (XR_FAILED(xrBeginFrame(xr.session, &bi))) return;

    service_video_request();

    if (xr.state == XR_SESSION_STATE_FOCUSED) poll_input();
    if (xr.want_recenter || !xr.anchor_valid) do_recenter(fs.predictedDisplayTime);

    update_panel_if_needed();

    // Layer zusammenstellen
    static XrCompositionLayerQuad quad_video;
    static XrCompositionLayerCylinderKHR cyl_video;
    static XrCompositionLayerQuad quad_panel;
    const XrCompositionLayerBaseHeader* layers[2];
    uint32_t count = 0;

    if (xr.anchor_valid && fs.shouldRender) {
        const XrQuaternionf orient = yaw_quat(xr.anchor_yaw);
        const float sinY = std::sin(xr.anchor_yaw), cosY = std::cos(xr.anchor_yaw);
        // Richtung "vorwaerts" der Leinwand und "zurueck" zum Betrachter
        const float fx = -sinY, fz = -cosY;

        bool show_video = g_status.load() == ST_STREAMING && g_video_ready.load() && xr.video_sc != XR_NULL_HANDLE;
        if (show_video) {
            float aspect = (float)xr.video_w / (float)xr.video_h;
            float width = kWidths[g_size_idx];
            float height = width / aspect;
            XrSwapchainSubImage sub{};
            sub.swapchain = xr.video_sc;
            sub.imageRect.offset = {0, 0};
            sub.imageRect.extent = {xr.video_w, xr.video_h};
            sub.imageArrayIndex = 0;
            float factor = kCurveRadiusFactor[g_curve_idx];
            if (factor > 0.0f && xr.has_cylinder) {
                float R = factor * kDistance;
                float angle = width / R;
                if (angle > 6.0f) angle = 6.0f;
                cyl_video = {XR_TYPE_COMPOSITION_LAYER_CYLINDER_KHR};
                cyl_video.layerFlags = 0;
                cyl_video.space = xr.local;
                cyl_video.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                cyl_video.subImage = sub;
                cyl_video.pose.orientation = orient;
                // Mittelpunkt des Zylinders liegt R hinter der Leinwandmitte (auf der Betrachterseite)
                cyl_video.pose.position = {xr.anchor_pos.x - fx * R, xr.anchor_pos.y, xr.anchor_pos.z - fz * R};
                cyl_video.radius = R;
                cyl_video.centralAngle = angle;
                cyl_video.aspectRatio = (R * angle) / height;
                layers[count++] = (const XrCompositionLayerBaseHeader*)&cyl_video;
            } else {
                quad_video = {XR_TYPE_COMPOSITION_LAYER_QUAD};
                quad_video.layerFlags = 0;
                quad_video.space = xr.local;
                quad_video.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
                quad_video.subImage = sub;
                quad_video.pose.orientation = orient;
                quad_video.pose.position = {xr.anchor_pos.x, xr.anchor_pos.y, xr.anchor_pos.z};
                quad_video.size = {width, height};
                layers[count++] = (const XrCompositionLayerBaseHeader*)&quad_video;
            }
        }

        bool show_panel = xr.panel_sc != XR_NULL_HANDLE && (g_status.load() != ST_STREAMING || !show_video || xr.panel_manual);
        if (show_panel) {
            // Tafel ca. 1,6 m vor dem Betrachter, etwas tiefer
            float d = kDistance - 1.4f;
            quad_panel = {XR_TYPE_COMPOSITION_LAYER_QUAD};
            quad_panel.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
            quad_panel.space = xr.local;
            quad_panel.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            quad_panel.subImage.swapchain = xr.panel_sc;
            quad_panel.subImage.imageRect.offset = {0, 0};
            quad_panel.subImage.imageRect.extent = {kPanelW, kPanelH};
            quad_panel.subImage.imageArrayIndex = 0;
            quad_panel.pose.orientation = orient;
            quad_panel.pose.position = {xr.anchor_pos.x - fx * (kDistance - d), xr.anchor_pos.y - 0.35f,
                                        xr.anchor_pos.z - fz * (kDistance - d)};
            quad_panel.size = {1.3f, 1.3f * (float)kPanelH / (float)kPanelW};
            layers[count++] = (const XrCompositionLayerBaseHeader*)&quad_panel;
        }
    }

    XrFrameEndInfo ei{XR_TYPE_FRAME_END_INFO};
    ei.displayTime = fs.predictedDisplayTime;
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    ei.layerCount = count;
    ei.layers = count ? layers : nullptr;
    xrEndFrame(xr.session, &ei);
}

// ------------------------------------------------------------------------------------
// Android-Lebenszyklus
// ------------------------------------------------------------------------------------
static void on_app_cmd(struct android_app* app, int32_t cmd) {
    switch (cmd) {
        case APP_CMD_RESUME:
            g_activity_resumed = true;
            g_want_stream = xr.running && (xr.state == XR_SESSION_STATE_VISIBLE || xr.state == XR_SESSION_STATE_FOCUSED);
            g_cv.notify_all();
            break;
        case APP_CMD_PAUSE:
            g_activity_resumed = false;
            g_want_stream = false;  // Brille ab/Systemmenue: Aufnahme am PC sofort beenden
            break;
        case APP_CMD_DESTROY:
            g_quit = true;
            break;
        default:
            break;
    }
}

void android_main(struct android_app* app) {
    g_app = app;
    app->onAppCmd = on_app_cmd;
    app->activity->vm->AttachCurrentThread(&g_env, nullptr);

    g_settings_path = std::string(app->activity->internalDataPath ? app->activity->internalDataPath : "/data/local/tmp") + "/settings.txt";
    load_settings();
    g_override_host = get_intent_string("host");
    if (!g_override_host.empty()) LOGI("Feste Adresse: %s", g_override_host.c_str());

    bool ok = init_openxr();
    if (!ok) LOGE("OpenXR-Start fehlgeschlagen");
    std::thread net;
    if (ok) net = std::thread(net_thread_fn);

    while (!app->destroyRequested && !g_quit.load()) {
        int events;
        struct android_poll_source* source;
        int timeout = (ok && xr.running) ? 0 : 100;
        while (ALooper_pollAll(timeout, nullptr, &events, (void**)&source) >= 0) {
            if (source) source->process(app, source);
            timeout = 0;
            if (app->destroyRequested) break;
        }
        if (!ok) continue;
        poll_xr_events();
        if (xr.exit_requested) {
            ANativeActivity_finish(app->activity);
            xr.exit_requested = false;
        }
        if (xr.running) render_frame();
    }

    g_quit = true;
    g_want_stream = false;
    g_cv.notify_all();
    if (net.joinable()) net.join();
    if (ok) {
        if (xr.video_sc != XR_NULL_HANDLE) xrDestroySwapchain(xr.video_sc);
        if (xr.panel_sc != XR_NULL_HANDLE) xrDestroySwapchain(xr.panel_sc);
        if (xr.local != XR_NULL_HANDLE) xrDestroySpace(xr.local);
        if (xr.view != XR_NULL_HANDLE) xrDestroySpace(xr.view);
        if (xr.session != XR_NULL_HANDLE) xrDestroySession(xr.session);
        if (xr.instance != XR_NULL_HANDLE) xrDestroyInstance(xr.instance);
    }
    {
        std::lock_guard<std::mutex> lk(g_mx);
        if (g_window) {
            ANativeWindow_release(g_window);
            g_window = nullptr;
        }
    }
    app->activity->vm->DetachCurrentThread();
}
