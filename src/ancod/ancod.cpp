#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <ohaudio/native_audiorenderer.h>
#include <ohaudio/native_audiostreambuilder.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr uint16_t kRpcPort = 28500;
constexpr uint16_t kFbPort = 28501;
constexpr const char *kAncoCtrlName = "anco_ctrl";
constexpr const char *kAncoEventsName = "anco_events";
constexpr const char *kDisplaySockName = "a15_display";
constexpr const char *kAudioSockName = "anco_audio";
constexpr const char *kA15Root = "/data/local/tmp/a15_full";

std::mutex g_event_mtx;
std::deque<std::string> g_events;
std::atomic<bool> g_booting{false};

// Shared framebuffer state received from @a15_display
struct FrameInitMsg {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
};

std::mutex g_fb_mtx;
uint32_t g_fb_w = 0;
uint32_t g_fb_h = 0;
std::vector<uint8_t> g_fb_buf;
uint32_t g_fb_seq = 0;
pthread_cond_t g_fb_cv = PTHREAD_COND_INITIALIZER;
pthread_mutex_t g_fb_cv_mtx = PTHREAD_MUTEX_INITIALIZER;

// Audio ring buffer (48kHz, stereo, S16LE -> 192000 bytes/sec)
constexpr size_t kAudioRingCap = 192000;
uint8_t g_audio_ring[kAudioRingCap];
std::atomic<size_t> g_audio_r{0};
std::atomic<size_t> g_audio_w{0};

int connect_abstract(const char *name, int timeout_ms) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (timeout_ms > 0) {
        struct timeval tv{};
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    size_t nlen = strlen(name);
    if (nlen + 1 > sizeof(addr.sun_path)) {
        close(fd);
        return -1;
    }
    addr.sun_path[0] = '\0';
    memcpy(addr.sun_path + 1, name, nlen);
    socklen_t alen = static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + 1 + nlen);
    if (connect(fd, reinterpret_cast<struct sockaddr *>(&addr), alen) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int listen_abstract(const char *name) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    size_t nlen = strlen(name);
    addr.sun_path[0] = '\0';
    memcpy(addr.sun_path + 1, name, nlen);
    socklen_t alen = static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + 1 + nlen);
    if (bind(fd, reinterpret_cast<struct sockaddr *>(&addr), alen) < 0 || listen(fd, 8) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int listen_tcp_loopback(uint16_t port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (bind(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) < 0 || listen(fd, 16) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

bool read_exact(int fd, void *buf, size_t len) {
    uint8_t *p = static_cast<uint8_t *>(buf);
    size_t off = 0;
    while (off < len) {
        ssize_t r = recv(fd, p + off, len - off, 0);
        if (r <= 0) return false;
        off += static_cast<size_t>(r);
    }
    return true;
}

bool write_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = static_cast<const uint8_t *>(buf);
    size_t off = 0;
    while (off < len) {
        ssize_t w = send(fd, p + off, len - off, MSG_NOSIGNAL);
        if (w <= 0) return false;
        off += static_cast<size_t>(w);
    }
    return true;
}

std::string json_escape(const std::string &s) {
    std::string out = "\"";
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            default: out.push_back(c); break;
        }
    }
    out.push_back('"');
    return out;
}

std::string extract_json_str(const std::string &json, const std::string &key) {
    std::string pat = "\"" + key + "\":";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return "";
    pos += pat.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) pos++;
    if (pos >= json.size()) return "";
    if (json[pos] == '"') {
        pos++;
        std::string res;
        while (pos < json.size()) {
            char c = json[pos++];
            if (c == '\\' && pos < json.size()) res.push_back(json[pos++]);
            else if (c == '"') break;
            else res.push_back(c);
        }
        return res;
    }
    size_t end = pos;
    while (end < json.size() && json[end] != ',' && json[end] != '}') end++;
    return json.substr(pos, end - pos);
}

std::string b64_encode(const uint8_t *data, size_t len) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back((i + 1 < len) ? tbl[(v >> 6) & 63] : '=');
        out.push_back((i + 2 < len) ? tbl[v & 63] : '=');
    }
    return out;
}

std::string query_anco_ctrl(const std::string &req_line) {
    int fd = connect_abstract(kAncoCtrlName, 10000);
    if (fd < 0) return "{\"ok\":false,\"error\":\"container_not_running\"}";
    std::string payload = req_line + "\n";
    if (!write_all(fd, payload.data(), payload.size())) {
        close(fd);
        return "{\"ok\":false,\"error\":\"ctrl_write_failed\"}";
    }
    std::string resp;
    char buf[4096];
    while (true) {
        ssize_t r = recv(fd, buf, sizeof(buf), 0);
        if (r <= 0) break;
        resp.append(buf, static_cast<size_t>(r));
        if (resp.find('\n') != std::string::npos) break;
    }
    close(fd);
    while (!resp.empty() && (resp.back() == '\n' || resp.back() == '\r')) resp.pop_back();
    if (resp.empty()) return "{\"ok\":false,\"error\":\"ctrl_empty_reply\"}";
    return resp;
}

bool is_container_running() {
    int fd = connect_abstract(kAncoCtrlName, 500);
    if (fd >= 0) {
        close(fd);
        return true;
    }
    return false;
}

void *container_boot_thread(void *arg) {
    std::string *startup = static_cast<std::string *>(arg);
    std::string pkg = startup ? *startup : "__NONE__";
    delete startup;
    if (pkg.empty()) pkg = "__NONE__";

    std::string cmd = "/data/local/tmp/stop_a15.sh >/dev/null 2>&1; "
                      "nohup /data/local/tmp/a15_launch /data/local/tmp/a15_full /run_a15_live.sh 0 " +
                      pkg + " >/data/local/tmp/a15_live_run.log 2>&1 &";
    int rc = system(cmd.c_str());
    (void)rc;
    for (int i = 0; i < 60; i++) {
        if (is_container_running()) break;
        sleep(1);
    }
    g_booting.store(false);
    return nullptr;
}

std::string read_prop_from_build_prop(const char *key) {
    FILE *fp = fopen("/data/local/tmp/a15_full/system/build.prop", "r");
    if (!fp) return "";
    char line[512];
    size_t klen = strlen(key);
    std::string val;
    while (fgets(line, sizeof(line), fp)) {
        if (strncmp(line, key, klen) == 0 && line[klen] == '=') {
            val = line + klen + 1;
            while (!val.empty() && (val.back() == '\n' || val.back() == '\r')) val.pop_back();
            break;
        }
    }
    fclose(fp);
    return val;
}

std::string handle_rpc_line(const std::string &line) {
    std::string cmd = extract_json_str(line, "cmd");
    if (cmd == "status") {
        const char *st = is_container_running() ? "running" : (g_booting.load() ? "booting" : "stopped");
        std::string ver = read_prop_from_build_prop("ro.build.version.release");
        std::string bld = read_prop_from_build_prop("ro.build.display.id");
        std::string sec = read_prop_from_build_prop("ro.build.version.security_patch");
        if (ver.empty()) ver = "15";
        if (bld.empty()) bld = "V1TCS35M.88-16-1";
        if (sec.empty()) sec = "2025-10-01";
        return std::string("{\"ok\":true,\"state\":\"") + st + "\",\"androidVersion\":" + json_escape(ver) +
               ",\"buildNumber\":" + json_escape(bld) + ",\"securityPatch\":" + json_escape(sec) + "}";
    }
    if (cmd == "start_container") {
        std::string startup = extract_json_str(line, "startup");
        if (is_container_running()) {
            if (!startup.empty() && startup != "__NONE__") {
                return query_anco_ctrl("{\"cmd\":\"launch\",\"package\":" + json_escape(startup) + "}");
            }
            return "{\"ok\":true,\"state\":\"running\"}";
        }
        if (!g_booting.exchange(true)) {
            pthread_t tid;
            pthread_create(&tid, nullptr, container_boot_thread, new std::string(startup));
            pthread_detach(tid);
        }
        return "{\"ok\":true,\"state\":\"booting\"}";
    }
    if (cmd == "stop_container") {
        g_booting.store(false);
        int rc = system("/data/local/tmp/stop_a15.sh >/dev/null 2>&1");
        return std::string("{\"ok\":") + (rc == 0 ? "true" : "false") + "}";
    }
    if (cmd == "poll_events") {
        std::lock_guard<std::mutex> lk(g_event_mtx);
        std::string out = "{\"ok\":true,\"events\":[";
        bool first = true;
        while (!g_events.empty()) {
            if (!first) out.push_back(',');
            first = false;
            out += g_events.front();
            g_events.pop_front();
        }
        out += "]}";
        return out;
    }
    if (cmd == "get_icon") {
        std::string rel = extract_json_str(line, "path");
        if (rel.empty() || rel.find("..") != std::string::npos) {
            return "{\"ok\":false,\"error\":\"invalid_path\"}";
        }
        std::string full = std::string(kA15Root) + rel;
        FILE *fp = fopen(full.c_str(), "rb");
        if (!fp) return "{\"ok\":false,\"error\":\"not_found\"}";
        std::vector<uint8_t> buf;
        uint8_t tmp[4096];
        size_t n;
        while ((n = fread(tmp, 1, sizeof(tmp), fp)) > 0) buf.insert(buf.end(), tmp, tmp + n);
        fclose(fp);
        return "{\"ok\":true,\"base64\":" + json_escape(b64_encode(buf.data(), buf.size())) + "}";
    }
    if (cmd == "backup_app") {
        std::string pkg = extract_json_str(line, "package");
        std::string apk_rel = extract_json_str(line, "apkPath");
        std::string data_rel = extract_json_str(line, "dataDir");
        bool inc_data = extract_json_str(line, "includeData") == "true";
        if (pkg.empty() || pkg.find('/') != std::string::npos || pkg.find("..") != std::string::npos) {
            return "{\"ok\":false,\"error\":\"invalid_pkg\"}";
        }
        mkdir("/data/local/tmp/anco_backups", 0755);
        std::string out_path = "/data/local/tmp/anco_backups/" + pkg + (inc_data ? "_full.tar.gz" : ".apk");
        std::string cmdline;
        if (inc_data && !data_rel.empty() && data_rel.find("..") == std::string::npos) {
            std::string full_apk = std::string(kA15Root) + apk_rel;
            std::string full_data = std::string(kA15Root) + data_rel;
            cmdline = "tar -czf '" + out_path + "' '" + full_apk + "' '" + full_data + "' 2>/dev/null";
        } else {
            std::string full_apk = std::string(kA15Root) + apk_rel;
            cmdline = "cp -f '" + full_apk + "' '" + out_path + "'";
        }
        int rc = system(cmdline.c_str());
        if (rc == 0) {
            return "{\"ok\":true,\"backupPath\":" + json_escape(out_path) + "}";
        }
        return "{\"ok\":false,\"error\":\"backup_failed\"}";
    }
    return query_anco_ctrl(line);
}

void *rpc_client_thread(void *arg) {
    int cfd = static_cast<int>(reinterpret_cast<intptr_t>(arg));
    std::string buf;
    char tmp[4096];
    while (true) {
        ssize_t r = recv(cfd, tmp, sizeof(tmp), 0);
        if (r <= 0) break;
        buf.append(tmp, static_cast<size_t>(r));
        size_t nl;
        while ((nl = buf.find('\n')) != std::string::npos) {
            std::string line = buf.substr(0, nl);
            buf.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            std::string resp = handle_rpc_line(line) + "\n";
            if (!write_all(cfd, resp.data(), resp.size())) {
                close(cfd);
                return nullptr;
            }
        }
    }
    close(cfd);
    return nullptr;
}

void *rpc_server_thread(void *) {
    int sfd = listen_tcp_loopback(kRpcPort);
    if (sfd < 0) {
        fprintf(stderr, "ancod: failed to bind TCP %u: %s\n", kRpcPort, strerror(errno));
        return nullptr;
    }
    printf("ancod: RPC listening on 127.0.0.1:%u\n", kRpcPort);
    fflush(stdout);
    while (true) {
        int cfd = accept(sfd, nullptr, nullptr);
        if (cfd < 0) continue;
        pthread_t tid;
        pthread_create(&tid, nullptr, rpc_client_thread, reinterpret_cast<void *>(static_cast<intptr_t>(cfd)));
        pthread_detach(tid);
    }
    return nullptr;
}

void *events_watcher_thread(void *) {
    while (true) {
        int fd = connect_abstract(kAncoEventsName, 0);
        if (fd < 0) {
            sleep(1);
            continue;
        }
        std::string buf;
        char tmp[1024];
        while (true) {
            ssize_t r = recv(fd, tmp, sizeof(tmp), 0);
            if (r <= 0) break;
            buf.append(tmp, static_cast<size_t>(r));
            size_t nl;
            while ((nl = buf.find('\n')) != std::string::npos) {
                std::string ev = buf.substr(0, nl);
                buf.erase(0, nl + 1);
                if (!ev.empty()) {
                    std::lock_guard<std::mutex> lk(g_event_mtx);
                    if (g_events.size() < 64) g_events.push_back(ev);
                }
            }
        }
        close(fd);
        sleep(1);
    }
    return nullptr;
}

void *display_receiver_thread(void *) {
    int sfd = listen_abstract(kDisplaySockName);
    if (sfd < 0) {
        fprintf(stderr, "ancod: failed to bind @%s: %s\n", kDisplaySockName, strerror(errno));
        return nullptr;
    }
    printf("ancod: display receiver listening on @%s\n", kDisplaySockName);
    fflush(stdout);
    while (true) {
        int cfd = accept(sfd, nullptr, nullptr);
        if (cfd < 0) continue;
        FrameInitMsg init{};
        int shm_fd = -1;
        struct iovec iov{&init, sizeof(init)};
        union {
            struct cmsghdr align;
            char buf[64];
        } ctrl{};
        struct msghdr mh{};
        mh.msg_iov = &iov;
        mh.msg_iovlen = 1;
        mh.msg_control = ctrl.buf;
        mh.msg_controllen = sizeof(ctrl.buf);
        ssize_t n = recvmsg(cfd, &mh, 0);
        if (n == static_cast<ssize_t>(sizeof(init))) {
            struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
            if (cm && cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS) {
                memcpy(&shm_fd, CMSG_DATA(cm), sizeof(int));
            }
        }
        if (shm_fd < 0 || init.width == 0 || init.height == 0) {
            if (shm_fd >= 0) close(shm_fd);
            close(cfd);
            continue;
        }
        size_t fsize = static_cast<size_t>(init.width) * static_cast<size_t>(init.height) * 4u;
        void *shm = mmap(nullptr, fsize, PROT_READ, MAP_SHARED, shm_fd, 0);
        close(shm_fd);
        if (!shm || shm == MAP_FAILED) {
            close(cfd);
            continue;
        }
        while (true) {
            uint32_t fnum = 0;
            if (!read_exact(cfd, &fnum, sizeof(fnum))) break;
            {
                std::lock_guard<std::mutex> lk(g_fb_mtx);
                g_fb_w = init.width;
                g_fb_h = init.height;
                if (g_fb_buf.size() != fsize) g_fb_buf.resize(fsize);
                memcpy(g_fb_buf.data(), shm, fsize);
                g_fb_seq++;
            }
            pthread_mutex_lock(&g_fb_cv_mtx);
            pthread_cond_broadcast(&g_fb_cv);
            pthread_mutex_unlock(&g_fb_cv_mtx);
            if (!write_all(cfd, &fnum, sizeof(fnum))) break;
        }
        munmap(shm, fsize);
        close(cfd);
    }
    return nullptr;
}

void *fb_tcp_client_thread(void *arg) {
    int cfd = static_cast<int>(reinterpret_cast<intptr_t>(arg));
    int one = 1;
    setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    uint32_t last_seq = 0;
    std::vector<uint8_t> local_buf;
    while (true) {
        pthread_mutex_lock(&g_fb_cv_mtx);
        while (g_fb_seq == last_seq) {
            struct timespec ts{};
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 100000000;
            if (ts.tv_nsec >= 1000000000) {
                ts.tv_sec += 1;
                ts.tv_nsec -= 1000000000;
            }
            int rc = pthread_cond_timedwait(&g_fb_cv, &g_fb_cv_mtx, &ts);
            if (rc == ETIMEDOUT) break;
        }
        pthread_mutex_unlock(&g_fb_cv_mtx);

        uint32_t hdr[3] = {0, 0, 0};
        {
            std::lock_guard<std::mutex> lk(g_fb_mtx);
            if (g_fb_seq == last_seq || g_fb_buf.empty()) continue;
            last_seq = g_fb_seq;
            hdr[0] = g_fb_w;
            hdr[1] = g_fb_h;
            hdr[2] = last_seq;
            local_buf = g_fb_buf;
        }
        if (!write_all(cfd, hdr, sizeof(hdr)) || !write_all(cfd, local_buf.data(), local_buf.size())) break;
        uint32_t ack = 0;
        if (!read_exact(cfd, &ack, sizeof(ack))) break;
    }
    close(cfd);
    return nullptr;
}

void *fb_tcp_server_thread(void *) {
    int sfd = listen_tcp_loopback(kFbPort);
    if (sfd < 0) return nullptr;
    printf("ancod: FB server listening on 127.0.0.1:%u\n", kFbPort);
    fflush(stdout);
    while (true) {
        int cfd = accept(sfd, nullptr, nullptr);
        if (cfd < 0) continue;
        pthread_t tid;
        pthread_create(&tid, nullptr, fb_tcp_client_thread, reinterpret_cast<void *>(static_cast<intptr_t>(cfd)));
        pthread_detach(tid);
    }
    return nullptr;
}

int32_t audio_write_cb(OH_AudioRenderer *renderer, void *userData, void *buffer, int32_t length) {
    (void)renderer;
    (void)userData;
    uint8_t *dst = static_cast<uint8_t *>(buffer);
    size_t want = static_cast<size_t>(length);
    size_t r = g_audio_r.load(std::memory_order_relaxed);
    size_t w = g_audio_w.load(std::memory_order_acquire);
    size_t avail = (w >= r) ? (w - r) : (kAudioRingCap - r + w);
    size_t take = (avail < want) ? avail : want;
    for (size_t i = 0; i < take; i++) {
        dst[i] = g_audio_ring[(r + i) % kAudioRingCap];
    }
    if (take < want) memset(dst + take, 0, want - take);
    g_audio_r.store((r + take) % kAudioRingCap, std::memory_order_release);
    return 0;
}

void *audio_server_thread(void *) {
    OH_AudioStreamBuilder *builder = nullptr;
    OH_AudioRenderer *renderer = nullptr;
    if (OH_AudioStreamBuilder_Create(&builder, AUDIOSTREAM_TYPE_RENDERER) == AUDIOSTREAM_SUCCESS) {
        OH_AudioStreamBuilder_SetSamplingRate(builder, 48000);
        OH_AudioStreamBuilder_SetChannelCount(builder, 2);
        OH_AudioStreamBuilder_SetSampleFormat(builder, AUDIOSTREAM_SAMPLE_S16LE);
        OH_AudioStreamBuilder_SetEncodingType(builder, AUDIOSTREAM_ENCODING_TYPE_RAW);
        OH_AudioStreamBuilder_SetRendererInfo(builder, AUDIOSTREAM_USAGE_MUSIC);
        OH_AudioRenderer_Callbacks cbs{};
        cbs.OH_AudioRenderer_OnWriteData = audio_write_cb;
        OH_AudioStreamBuilder_SetRendererCallback(builder, cbs, nullptr);
        if (OH_AudioStreamBuilder_GenerateRenderer(builder, &renderer) == AUDIOSTREAM_SUCCESS && renderer) {
            OH_AudioRenderer_Start(renderer);
        }
    }

    int sfd = listen_abstract(kAudioSockName);
    if (sfd < 0) return nullptr;
    uint8_t tmp[4096];
    while (true) {
        int cfd = accept(sfd, nullptr, nullptr);
        if (cfd < 0) continue;
        while (true) {
            ssize_t n = recv(cfd, tmp, sizeof(tmp), 0);
            if (n <= 0) break;
            size_t w = g_audio_w.load(std::memory_order_relaxed);
            size_t r = g_audio_r.load(std::memory_order_acquire);
            size_t free_sp = (r > w) ? (r - w - 1) : (kAudioRingCap - w + r - 1);
            size_t put = (static_cast<size_t>(n) < free_sp) ? static_cast<size_t>(n) : free_sp;
            for (size_t i = 0; i < put; i++) {
                g_audio_ring[(w + i) % kAudioRingCap] = tmp[i];
            }
            g_audio_w.store((w + put) % kAudioRingCap, std::memory_order_release);
        }
        close(cfd);
    }
    return nullptr;
}

}  // namespace

int main() {
    signal(SIGPIPE, SIG_IGN);
    pthread_t t_rpc, t_ev, t_disp, t_fb, t_aud;
    pthread_create(&t_rpc, nullptr, rpc_server_thread, nullptr);
    pthread_create(&t_ev, nullptr, events_watcher_thread, nullptr);
    pthread_create(&t_disp, nullptr, display_receiver_thread, nullptr);
    pthread_create(&t_fb, nullptr, fb_tcp_server_thread, nullptr);
    pthread_create(&t_aud, nullptr, audio_server_thread, nullptr);
    pthread_join(t_rpc, nullptr);
    return 0;
}
