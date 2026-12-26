#include <errno.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <memory>
#include <string>

#include "refbase.h"

extern "C" {
typedef struct {
    int32_t fd;
    int32_t width;
    int32_t stride;
    int32_t height;
    int32_t size;
    int32_t format;
    uint64_t usage;
    void *virAddr;
    uint64_t phyAddr;
    uint32_t reserveFds;
    uint32_t reserveInts;
    int32_t reserve[0];
} BufferHandle;

typedef struct NativeWindow OHNativeWindow;
typedef struct NativeWindowBuffer OHNativeWindowBuffer;

typedef struct Region {
    struct Rect {
        int32_t x;
        int32_t y;
        uint32_t w;
        uint32_t h;
    } *rects;
    int32_t rectNumber;
} Region;

enum NativeWindowOperation {
    SET_BUFFER_GEOMETRY = 0,
    GET_BUFFER_GEOMETRY = 1,
    GET_FORMAT = 2,
    SET_FORMAT = 3,
    GET_USAGE = 4,
    SET_USAGE = 5,
};

OHNativeWindow *CreateNativeWindowFromSurface(void *pSurface);
void DestoryNativeWindow(OHNativeWindow *window);
int32_t NativeWindowHandleOpt(OHNativeWindow *window, int code, ...);
int32_t NativeWindowRequestBuffer(OHNativeWindow *window, OHNativeWindowBuffer **buffer, int *fenceFd);
int32_t NativeWindowFlushBuffer(OHNativeWindow *window, OHNativeWindowBuffer *buffer, int fenceFd, Region region);
int32_t NativeWindowCancelBuffer(OHNativeWindow *window, OHNativeWindowBuffer *buffer);
BufferHandle *GetBufferHandleFromNative(OHNativeWindowBuffer *buffer);
}

namespace OHOS {
class Surface : public RefBase {};

namespace Rosen {

enum class RSSurfaceNodeType : uint8_t {
    DEFAULT = 0,
    APP_WINDOW_NODE = 1,
    STARTING_WINDOW_NODE = 2,
    SELF_DRAWING_WINDOW_NODE = 3,
    LEASH_WINDOW_NODE = 4,
    ABILITY_COMPONENT_NODE = 5,
    SELF_DRAWING_NODE = 6,
};

struct RSSurfaceNodeConfig {
    std::string SurfaceNodeName = "a15_viewer";
    void *additionalData = nullptr;
    bool isTextureExportNode = false;
    uint8_t pad1[7] = {0};
    uint64_t surfaceId = 0;
    bool isSync = false;
    bool isNotifyUIBufferAvailable = false;
    uint8_t pad2[14] = {0};
};

class RSNode {
public:
    void SetBounds(float positionX, float positionY, float width, float height);
    void SetFrame(float positionX, float positionY, float width, float height);
    void SetPositionZ(float positionZ);
    void SetAlpha(float alpha);
};

class RSSurfaceNode : public RSNode {
public:
    static std::shared_ptr<RSSurfaceNode> Create(const RSSurfaceNodeConfig &surfaceNodeConfig,
                                                 RSSurfaceNodeType type,
                                                 bool isWindow = true,
                                                 bool isSurfaceExport = false);
    void AttachToDisplay(uint64_t screenId);
    void DetachToDisplay(uint64_t screenId);
    sptr<Surface> GetSurface() const;
};

class RSTransaction {
public:
    static void FlushImplicitTransaction();
};

} // namespace Rosen
} // namespace OHOS

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static bool wait_fence(int fence_fd) {
    if (fence_fd < 0) return true;
    struct pollfd pfd;
    pfd.fd = fence_fd;
    pfd.events = POLLIN;
    pfd.revents = 0;
    int r = poll(&pfd, 1, 500);
    close(fence_fd);
    return r >= 0;
}

static void dmabuf_sync(int fd, uint64_t flags) {
    if (fd < 0) return;
    struct dma_buf_sync s;
    s.flags = flags;
    (void)ioctl(fd, DMA_BUF_IOCTL_SYNC, &s);
}

static bool present_rgba_frame(OHNativeWindow *win, const uint8_t *src,
                               uint32_t width, uint32_t height, uint32_t src_stride) {
    OHNativeWindowBuffer *buf = nullptr;
    int fence_fd = -1;
    int32_t ret = NativeWindowRequestBuffer(win, &buf, &fence_fd);
    if (ret != 0 || !buf) {
        fprintf(stderr, "a15_viewer: NativeWindowRequestBuffer failed: %d\n", ret);
        if (fence_fd >= 0) close(fence_fd);
        return false;
    }
    wait_fence(fence_fd);

    BufferHandle *bh = GetBufferHandleFromNative(buf);
    if (!bh) {
        fprintf(stderr, "a15_viewer: GetBufferHandleFromNative returned null\n");
        NativeWindowCancelBuffer(win, buf);
        return false;
    }

    uint8_t *dst = static_cast<uint8_t *>(bh->virAddr);
    bool did_mmap = false;
    size_t map_size = (bh->size > 0) ? static_cast<size_t>(bh->size)
                                     : static_cast<size_t>(bh->stride) * static_cast<size_t>(bh->height);
    if (!dst && bh->fd >= 0 && map_size > 0) {
        void *m = mmap(nullptr, map_size, PROT_READ | PROT_WRITE, MAP_SHARED, bh->fd, 0);
        if (m == MAP_FAILED) {
            fprintf(stderr, "a15_viewer: mmap fd=%d size=%zu failed: %s\n",
                    bh->fd, map_size, strerror(errno));
            NativeWindowCancelBuffer(win, buf);
            return false;
        }
        dst = static_cast<uint8_t *>(m);
        did_mmap = true;
    }

    if (!dst) {
        fprintf(stderr, "a15_viewer: no CPU pointer for buffer (fd=%d size=%d)\n", bh->fd, bh->size);
        NativeWindowCancelBuffer(win, buf);
        return false;
    }

    dmabuf_sync(bh->fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE);

    uint32_t copy_w = (static_cast<uint32_t>(bh->width) < width) ? static_cast<uint32_t>(bh->width) : width;
    uint32_t copy_h = (static_cast<uint32_t>(bh->height) < height) ? static_cast<uint32_t>(bh->height) : height;
    uint32_t row_bytes = copy_w * 4;
    uint32_t dst_stride = static_cast<uint32_t>(bh->stride);

    if (dst_stride == src_stride && row_bytes == src_stride) {
        memcpy(dst, src, static_cast<size_t>(row_bytes) * copy_h);
    } else {
        for (uint32_t y = 0; y < copy_h; y++) {
            memcpy(dst + static_cast<size_t>(y) * dst_stride,
                   src + static_cast<size_t>(y) * src_stride,
                   row_bytes);
        }
    }

    dmabuf_sync(bh->fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE);
    if (did_mmap) {
        munmap(dst, map_size);
    }

    Region::Rect rect = {0, 0, static_cast<uint32_t>(bh->width), static_cast<uint32_t>(bh->height)};
    Region region = {&rect, 1};
    ret = NativeWindowFlushBuffer(win, buf, -1, region);
    if (ret != 0) {
        fprintf(stderr, "a15_viewer: NativeWindowFlushBuffer failed: %d\n", ret);
        return false;
    }
    return true;
}

static bool read_exact(int fd, void *buf, size_t n) {
    uint8_t *p = static_cast<uint8_t *>(buf);
    size_t got = 0;
    while (got < n && !g_stop) {
        struct pollfd pfd = {fd, POLLIN, 0};
        int pr = poll(&pfd, 1, 250);
        if (pr == 0) continue;
        if (pr < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        ssize_t r = read(fd, p + got, n - got);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return false;
        }
        got += static_cast<size_t>(r);
    }
    return got == n;
}

struct FrameInitMsg {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
};

static bool recv_init_with_fd(int cfd, FrameInitMsg *msg, int *out_fd) {
    *out_fd = -1;
    struct iovec iov;
    iov.iov_base = msg;
    iov.iov_len = sizeof(*msg);

    alignas(struct cmsghdr) char cbuf[CMSG_SPACE(sizeof(int))];
    memset(cbuf, 0, sizeof(cbuf));

    struct msghdr mh;
    memset(&mh, 0, sizeof(mh));
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = cbuf;
    mh.msg_controllen = sizeof(cbuf);

    ssize_t r = recvmsg(cfd, &mh, 0);
    if (r != static_cast<ssize_t>(sizeof(*msg))) {
        return false;
    }
    struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
    if (cm != nullptr && cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS &&
        cm->cmsg_len >= CMSG_LEN(sizeof(int))) {
        memcpy(out_fd, CMSG_DATA(cm), sizeof(int));
    }
    return true;
}

static int run_raw_file(OHNativeWindow *win, const char *path, uint32_t width, uint32_t height, int hold_sec) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        fprintf(stderr, "a15_viewer: open(%s) failed: %s\n", path, strerror(errno));
        return 1;
    }
    struct stat st;
    if (fstat(fd, &st) < 0 || st.st_size <= 0) {
        fprintf(stderr, "a15_viewer: fstat(%s) failed\n", path);
        close(fd);
        return 1;
    }
    size_t expected = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    size_t offset = 0;
    if (static_cast<size_t>(st.st_size) == expected + 12) {
        offset = 12; // Android screencap v1 header (w, h, fmt)
    } else if (static_cast<size_t>(st.st_size) == expected + 16) {
        offset = 16; // Android screencap v2 header (w, h, fmt, colorspace)
    } else if (static_cast<size_t>(st.st_size) < expected) {
        fprintf(stderr, "a15_viewer: file %s too small (%lld < %zu)\n",
                path, static_cast<long long>(st.st_size), expected);
        close(fd);
        return 1;
    }

    uint8_t *pixels = static_cast<uint8_t *>(malloc(expected));
    if (!pixels) {
        close(fd);
        return 1;
    }
    if (offset > 0) lseek(fd, static_cast<off_t>(offset), SEEK_SET);
    size_t got = 0;
    while (got < expected) {
        ssize_t r = read(fd, pixels + got, expected - got);
        if (r <= 0) break;
        got += static_cast<size_t>(r);
    }
    close(fd);
    if (got != expected) {
        fprintf(stderr, "a15_viewer: short read %zu / %zu\n", got, expected);
        free(pixels);
        return 1;
    }

    bool ok = present_rgba_frame(win, pixels, width, height, width * 4);
    fprintf(stderr, "a15_viewer: presented raw frame (%ux%u, offset=%zu): %s\n",
            width, height, offset, ok ? "OK" : "FAIL");
    free(pixels);
    if (!ok) return 1;

    for (int i = 0; i < hold_sec * 10 && !g_stop; i++) {
        usleep(100000);
    }
    return 0;
}

static int run_socket_server(OHNativeWindow *win, const char *sock_name, uint32_t win_w, uint32_t win_h) {
    int sfd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (sfd < 0) {
        perror("a15_viewer: socket");
        return 1;
    }
    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    size_t nlen = strlen(sock_name);
    if (nlen > sizeof(addr.sun_path) - 2) nlen = sizeof(addr.sun_path) - 2;
    addr.sun_path[0] = '\0';
    memcpy(addr.sun_path + 1, sock_name, nlen);
    socklen_t alen = static_cast<socklen_t>(offsetof(struct sockaddr_un, sun_path) + 1 + nlen);

    if (bind(sfd, reinterpret_cast<struct sockaddr *>(&addr), alen) < 0) {
        perror("a15_viewer: bind");
        close(sfd);
        return 1;
    }
    if (listen(sfd, 4) < 0) {
        perror("a15_viewer: listen");
        close(sfd);
        return 1;
    }
    fprintf(stderr, "a15_viewer: listening on abstract socket @%s (%ux%u)\n", sock_name, win_w, win_h);

    while (!g_stop) {
        struct pollfd pfd = {sfd, POLLIN, 0};
        int pr = poll(&pfd, 1, 250);
        if (pr <= 0) continue;

        int cfd = accept(sfd, nullptr, nullptr);
        if (cfd < 0) continue;

        FrameInitMsg init;
        int shm_fd = -1;
        if (!recv_init_with_fd(cfd, &init, &shm_fd)) {
            fprintf(stderr, "a15_viewer: client disconnected before init\n");
            close(cfd);
            continue;
        }
        uint32_t fw = init.width ? init.width : win_w;
        uint32_t fh = init.height ? init.height : win_h;
        uint32_t fstride = init.stride ? init.stride : fw * 4;
        size_t fsize = static_cast<size_t>(fstride) * static_cast<size_t>(fh);
        fprintf(stderr, "a15_viewer: client connected %ux%u stride=%u fmt=%u shm_fd=%d\n",
                fw, fh, fstride, init.format, shm_fd);

        if (shm_fd >= 0) {
            void *shm_ptr = mmap(nullptr, fsize, PROT_READ, MAP_SHARED, shm_fd, 0);
            if (shm_ptr == MAP_FAILED) {
                fprintf(stderr, "a15_viewer: mmap shm_fd failed: %s\n", strerror(errno));
                close(shm_fd);
                close(cfd);
                continue;
            }
            uint64_t frames = 0;
            while (!g_stop) {
                uint32_t seq = 0;
                if (!read_exact(cfd, &seq, sizeof(seq))) break;
                if (present_rgba_frame(win, static_cast<const uint8_t *>(shm_ptr), fw, fh, fstride)) {
                    frames++;
                    if (frames == 1 || (frames % 60) == 0) {
                        fprintf(stderr, "a15_viewer: presented frame #%llu (seq=%u)\n",
                                static_cast<unsigned long long>(frames), seq);
                    }
                }
                ssize_t w = write(cfd, &seq, sizeof(seq));
                if (w != static_cast<ssize_t>(sizeof(seq))) break;
            }
            munmap(shm_ptr, fsize);
            close(shm_fd);
        } else {
            uint8_t *buf = static_cast<uint8_t *>(malloc(fsize));
            if (buf) {
                uint64_t frames = 0;
                while (!g_stop && read_exact(cfd, buf, fsize)) {
                    if (present_rgba_frame(win, buf, fw, fh, fstride)) {
                        frames++;
                        if (frames == 1 || (frames % 60) == 0) {
                            fprintf(stderr, "a15_viewer: presented stream frame #%llu\n",
                                    static_cast<unsigned long long>(frames));
                        }
                    }
                }
                free(buf);
            }
        }
        fprintf(stderr, "a15_viewer: client disconnected\n");
        close(cfd);
    }

    close(sfd);
    return 0;
}

int main(int argc, char **argv) {
    uint32_t width = 1080;
    uint32_t height = 2400;
    float pos_z = 100000.0f;
    const char *raw_path = nullptr;
    int hold_sec = 5;
    const char *sock_name = "a15_display";

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--raw") == 0 && i + 1 < argc) {
            raw_path = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                hold_sec = atoi(argv[++i]);
                if (hold_sec <= 0) hold_sec = 5;
            }
        } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
            width = static_cast<uint32_t>(atoi(argv[++i]));
        } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
            height = static_cast<uint32_t>(atoi(argv[++i]));
        } else if (strcmp(argv[i], "--z") == 0 && i + 1 < argc) {
            pos_z = static_cast<float>(atof(argv[++i]));
        } else if (strcmp(argv[i], "--sock") == 0 && i + 1 < argc) {
            sock_name = argv[++i];
        }
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    OHOS::Rosen::RSSurfaceNodeConfig cfg;
    cfg.SurfaceNodeName = "a15_viewer";
    auto node = OHOS::Rosen::RSSurfaceNode::Create(
        cfg, OHOS::Rosen::RSSurfaceNodeType::SELF_DRAWING_WINDOW_NODE, true, false);
    if (!node) {
        fprintf(stderr, "a15_viewer: RSSurfaceNode::Create failed\n");
        return 1;
    }

    node->SetBounds(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
    node->SetFrame(0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height));
    node->SetPositionZ(pos_z);
    node->SetAlpha(1.0f);
    node->AttachToDisplay(0);
    OHOS::Rosen::RSTransaction::FlushImplicitTransaction();

    OHOS::sptr<OHOS::Surface> surf = node->GetSurface();
    if (!surf) {
        fprintf(stderr, "a15_viewer: RSSurfaceNode::GetSurface returned null\n");
        node->DetachToDisplay(0);
        OHOS::Rosen::RSTransaction::FlushImplicitTransaction();
        return 1;
    }

    OHNativeWindow *win = CreateNativeWindowFromSurface(&surf);
    if (!win) {
        fprintf(stderr, "a15_viewer: CreateNativeWindowFromSurface failed\n");
        node->DetachToDisplay(0);
        OHOS::Rosen::RSTransaction::FlushImplicitTransaction();
        return 1;
    }

    constexpr int32_t kFormatRGBA8888 = 12;
    constexpr uint64_t kUsageCpuReadWriteDma = (1ULL << 0) | (1ULL << 1) | (1ULL << 3);
    NativeWindowHandleOpt(win, SET_BUFFER_GEOMETRY, static_cast<int32_t>(width), static_cast<int32_t>(height));
    NativeWindowHandleOpt(win, SET_FORMAT, kFormatRGBA8888);
    NativeWindowHandleOpt(win, SET_USAGE, kUsageCpuReadWriteDma);

    fprintf(stderr, "a15_viewer: surface ready (%ux%u, z=%.1f)\n", width, height, pos_z);

    int rc = 0;
    if (raw_path) {
        rc = run_raw_file(win, raw_path, width, height, hold_sec);
    } else {
        rc = run_socket_server(win, sock_name, width, height);
    }

    DestoryNativeWindow(win);
    node->DetachToDisplay(0);
    OHOS::Rosen::RSTransaction::FlushImplicitTransaction();
    fprintf(stderr, "a15_viewer: exited cleanly (rc=%d)\n", rc);
    return rc;
}
