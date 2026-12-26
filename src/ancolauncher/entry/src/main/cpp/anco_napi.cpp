#include <ace/xcomponent/native_interface_xcomponent.h>
#include <arpa/inet.h>
#include <hilog/log.h>
#include <linux/dma-buf.h>
#include <napi/native_api.h>
#include <native_buffer/native_buffer.h>
#include <native_window/external_window.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr uint16_t kRpcPort = 28500;
constexpr uint16_t kFbPort = 28501;

std::mutex g_win_mtx;
OHNativeWindow *g_window = nullptr;
uint64_t g_win_w = 1080;
uint64_t g_win_h = 2400;
std::atomic<bool> g_stream_active{false};
std::atomic<bool> g_thread_started{false};

int connect_loopback(uint16_t port, int timeout_ms) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (timeout_ms > 0) {
        struct timeval tv{};
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) < 0) {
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

std::string do_rpc(const std::string &req_json) {
    int fd = connect_loopback(kRpcPort, 15000);
    if (fd < 0) return "{\"ok\":false,\"error\":\"ancod_unreachable\"}";
    std::string payload = req_json + "\n";
    if (!write_all(fd, payload.data(), payload.size())) {
        close(fd);
        return "{\"ok\":false,\"error\":\"rpc_write_failed\"}";
    }
    std::string resp;
    char tmp[4096];
    while (true) {
        ssize_t r = recv(fd, tmp, sizeof(tmp), 0);
        if (r <= 0) break;
        resp.append(tmp, static_cast<size_t>(r));
        if (resp.find('\n') != std::string::npos) break;
    }
    close(fd);
    while (!resp.empty() && (resp.back() == '\n' || resp.back() == '\r')) resp.pop_back();
    if (resp.empty()) return "{\"ok\":false,\"error\":\"rpc_empty\"}";
    return resp;
}

void present_frame(uint32_t w, uint32_t h, const uint8_t *rgba) {
    std::lock_guard<std::mutex> lk(g_win_mtx);
    if (!g_window) return;
    OH_NativeWindow_NativeWindowHandleOpt(g_window, SET_BUFFER_GEOMETRY, static_cast<int>(w), static_cast<int>(h));
    OH_NativeWindow_NativeWindowHandleOpt(g_window, SET_FORMAT, NATIVEBUFFER_PIXEL_FMT_RGBA_8888);
    OH_NativeWindow_NativeWindowHandleOpt(g_window, SET_USAGE,
        static_cast<uint64_t>(NATIVEBUFFER_USAGE_CPU_READ | NATIVEBUFFER_USAGE_CPU_WRITE | NATIVEBUFFER_USAGE_MEM_DMA));
    OHNativeWindowBuffer *buf = nullptr;
    int fence_fd = -1;
    if (OH_NativeWindow_NativeWindowRequestBuffer(g_window, &buf, &fence_fd) != 0 || !buf) {
        if (fence_fd >= 0) close(fence_fd);
        return;
    }
    if (fence_fd >= 0) close(fence_fd);
    BufferHandle *bh = OH_NativeWindow_GetBufferHandleFromNative(buf);
    if (!bh) {
        OH_NativeWindow_NativeWindowAbortBuffer(g_window, buf);
        return;
    }
    uint8_t *dst = static_cast<uint8_t *>(bh->virAddr);
    bool did_mmap = false;
    size_t map_size = (bh->size > 0) ? static_cast<size_t>(bh->size)
                                     : static_cast<size_t>(bh->stride) * static_cast<size_t>(bh->height);
    if (!dst && bh->fd >= 0 && map_size > 0) {
        void *m = mmap(nullptr, map_size, PROT_READ | PROT_WRITE, MAP_SHARED, bh->fd, 0);
        if (m != MAP_FAILED) {
            dst = static_cast<uint8_t *>(m);
            did_mmap = true;
        }
    }
    if (!dst) {
        OH_NativeWindow_NativeWindowAbortBuffer(g_window, buf);
        return;
    }
    if (bh->fd >= 0) {
        struct dma_buf_sync sync_start{DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE};
        ioctl(bh->fd, DMA_BUF_IOCTL_SYNC, &sync_start);
    }
    uint32_t row_bytes = w * 4u;
    if (static_cast<uint32_t>(bh->stride) == row_bytes) {
        memcpy(dst, rgba, static_cast<size_t>(row_bytes) * h);
    } else {
        for (uint32_t y = 0; y < h; y++) {
            memcpy(dst + static_cast<size_t>(y) * bh->stride,
                   rgba + static_cast<size_t>(y) * row_bytes, row_bytes);
        }
    }
    if (bh->fd >= 0) {
        struct dma_buf_sync sync_end{DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE};
        ioctl(bh->fd, DMA_BUF_IOCTL_SYNC, &sync_end);
    }
    if (did_mmap) munmap(dst, map_size);
    struct Region rect_region{nullptr, 0};
    int32_t fl_rc = OH_NativeWindow_NativeWindowFlushBuffer(g_window, buf, -1, rect_region);
    static int fcnt = 0;
    if (++fcnt <= 3 || (fcnt % 60) == 0) {
        uint32_t mid = 0;
        memcpy(&mid, rgba + ((size_t)(h / 2) * w + (w / 2)) * 4u, 4u);
        OH_LOG_Print(LOG_APP, LOG_INFO, 0xD000, "ANCO_NAPI",
                     "present #%d %ux%u mid=0x%08x mmap=%d flush=%d", fcnt, w, h, mid, did_mmap ? 1 : 0, fl_rc);
    }
}

void *fb_receiver_thread(void *) {
    std::vector<uint8_t> frame_buf;
    while (true) {
        if (!g_stream_active.load()) {
            usleep(50000);
            continue;
        }
        int fd = connect_loopback(kFbPort, 5000);
        if (fd < 0) {
            usleep(100000);
            continue;
        }
        while (g_stream_active.load()) {
            uint32_t hdr[3] = {0, 0, 0};
            if (!read_exact(fd, hdr, sizeof(hdr))) break;
            uint32_t w = hdr[0], h = hdr[1], seq = hdr[2];
            if (w == 0 || h == 0 || w > 4096 || h > 4096) break;
            size_t fsize = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
            if (frame_buf.size() != fsize) frame_buf.resize(fsize);
            if (!read_exact(fd, frame_buf.data(), fsize)) break;
            present_frame(w, h, frame_buf.data());
            if (!write_all(fd, &seq, sizeof(seq))) break;
        }
        close(fd);
        usleep(50000);
    }
    return nullptr;
}

void on_surface_created(OH_NativeXComponent *comp, void *window) {
    OH_LOG_Print(LOG_APP, LOG_INFO, 0xD000, "ANCO_NAPI", "on_surface_created win=%p", window);
    std::lock_guard<std::mutex> lk(g_win_mtx);
    g_window = static_cast<OHNativeWindow *>(window);
    uint64_t w = 1080, h = 2400;
    if (OH_NativeXComponent_GetXComponentSize(comp, window, &w, &h) == OH_NATIVEXCOMPONENT_RESULT_SUCCESS && w > 0 && h > 0) {
        g_win_w = w;
        g_win_h = h;
    }
}

void on_surface_changed(OH_NativeXComponent *comp, void *window) {
    std::lock_guard<std::mutex> lk(g_win_mtx);
    uint64_t w = 1080, h = 2400;
    if (OH_NativeXComponent_GetXComponentSize(comp, window, &w, &h) == OH_NATIVEXCOMPONENT_RESULT_SUCCESS && w > 0 && h > 0) {
        g_win_w = w;
        g_win_h = h;
    }
}

void on_surface_destroyed(OH_NativeXComponent *comp, void *window) {
    (void)comp;
    (void)window;
    std::lock_guard<std::mutex> lk(g_win_mtx);
    g_window = nullptr;
}

void on_dispatch_touch(OH_NativeXComponent *comp, void *window) {
    OH_NativeXComponent_TouchEvent tev{};
    if (OH_NativeXComponent_GetTouchEvent(comp, window, &tev) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) return;
    int action = -1;
    if (tev.type == OH_NATIVEXCOMPONENT_DOWN) action = 0;
    else if (tev.type == OH_NATIVEXCOMPONENT_UP) action = 1;
    else if (tev.type == OH_NATIVEXCOMPONENT_MOVE) action = 2;
    else if (tev.type == OH_NATIVEXCOMPONENT_CANCEL) action = 3;
    if (action < 0) return;

    uint64_t ww = g_win_w ? g_win_w : 1080;
    uint64_t wh = g_win_h ? g_win_h : 2400;
    float ax = tev.x * (1080.0f / static_cast<float>(ww));
    float ay = tev.y * (2400.0f / static_cast<float>(wh));
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "{\"cmd\":\"touch\",\"action\":%d,\"x\":%.1f,\"y\":%.1f}", action, ax, ay);
    do_rpc(cmd);
}

OH_NativeXComponent_Callback g_xc_cb = {
    on_surface_created,
    on_surface_changed,
    on_surface_destroyed,
    on_dispatch_touch,
};

struct RpcWork {
    napi_async_work work;
    napi_deferred deferred;
    std::string req;
    std::string resp;
};

void rpc_execute(napi_env env, void *data) {
    (void)env;
    RpcWork *rw = static_cast<RpcWork *>(data);
    rw->resp = do_rpc(rw->req);
}

void rpc_complete(napi_env env, napi_status status, void *data) {
    (void)status;
    RpcWork *rw = static_cast<RpcWork *>(data);
    napi_value res = nullptr;
    napi_create_string_utf8(env, rw->resp.data(), rw->resp.size(), &res);
    napi_resolve_deferred(env, rw->deferred, res);
    napi_delete_async_work(env, rw->work);
    delete rw;
}

napi_value napi_rpc(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    size_t slen = 0;
    napi_get_value_string_utf8(env, args[0], nullptr, 0, &slen);
    std::string req(slen, '\0');
    napi_get_value_string_utf8(env, args[0], req.data(), slen + 1, &slen);

    RpcWork *rw = new RpcWork();
    rw->req = std::move(req);
    napi_value promise = nullptr;
    napi_create_promise(env, &rw->deferred, &promise);
    napi_value name = nullptr;
    napi_create_string_utf8(env, "anco_rpc", NAPI_AUTO_LENGTH, &name);
    napi_create_async_work(env, nullptr, name, rpc_execute, rpc_complete, rw, &rw->work);
    napi_queue_async_work(env, rw->work);
    return promise;
}

napi_value napi_set_stream_active(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    bool active = false;
    if (argc >= 1) napi_get_value_bool(env, args[0], &active);
    g_stream_active.store(active);
    if (!g_thread_started.exchange(true)) {
        pthread_t tid;
        pthread_create(&tid, nullptr, fb_receiver_thread, nullptr);
        pthread_detach(tid);
    }
    napi_value ret = nullptr;
    napi_get_undefined(env, &ret);
    return ret;
}

napi_value napi_set_surface_id(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1];
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    size_t slen = 0;
    if (argc >= 1) napi_get_value_string_utf8(env, args[0], nullptr, 0, &slen);
    std::string sid(slen, '\0');
    if (slen > 0) napi_get_value_string_utf8(env, args[0], sid.data(), slen + 1, &slen);

    std::lock_guard<std::mutex> lk(g_win_mtx);
    if (g_window) {
        OH_NativeWindow_DestroyNativeWindow(g_window);
        g_window = nullptr;
    }
    if (!sid.empty()) {
        uint64_t id_num = strtoull(sid.c_str(), nullptr, 10);
        int32_t rc = OH_NativeWindow_CreateNativeWindowFromSurfaceId(id_num, &g_window);
        OH_LOG_Print(LOG_APP, LOG_INFO, 0xD000, "ANCO_NAPI",
                     "CreateNativeWindowFromSurfaceId id=%llu rc=%d win=%p",
                     static_cast<unsigned long long>(id_num), rc, static_cast<void *>(g_window));
    }
    napi_value ret = nullptr;
    napi_get_undefined(env, &ret);
    return ret;
}

napi_value init_module(napi_env env, napi_value exports) {
    napi_value export_instance = nullptr;
    if (napi_get_named_property(env, exports, OH_NATIVE_XCOMPONENT_OBJ, &export_instance) == napi_ok &&
        export_instance) {
        OH_NativeXComponent *xc = nullptr;
        if (napi_unwrap(env, export_instance, reinterpret_cast<void **>(&xc)) == napi_ok && xc) {
            OH_NativeXComponent_RegisterCallback(xc, &g_xc_cb);
        }
    }
    napi_property_descriptor desc[] = {
        {"rpc", nullptr, napi_rpc, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"setStreamActive", nullptr, napi_set_stream_active, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"setSurfaceId", nullptr, napi_set_surface_id, nullptr, nullptr, nullptr, napi_default, nullptr},
    };
    napi_define_properties(env, exports, sizeof(desc) / sizeof(desc[0]), desc);
    return exports;
}

napi_module g_anco_module = {
    1,
    0,
    nullptr,
    init_module,
    "anco_napi",
    nullptr,
    {0},
};

}  // namespace

extern "C" __attribute__((constructor)) void RegisterAncoNapiModule(void) {
    napi_module_register(&g_anco_module);
}
