typedef int int32_t;
typedef long long int64_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;
typedef unsigned long size_t;
typedef long ssize_t;
typedef long off_t;
typedef unsigned short sa_family_t;
typedef unsigned int socklen_t;

typedef struct AIBinder AIBinder;
typedef struct AIBinder_Class AIBinder_Class;
typedef struct AParcel AParcel;
typedef int32_t binder_status_t;
typedef uint32_t transaction_code_t;
typedef uint32_t binder_flags_t;

struct sockaddr_un {
    sa_family_t sun_family;
    char sun_path[108];
};

struct iovec {
    void *iov_base;
    size_t iov_len;
};

struct msghdr {
    void *msg_name;
    socklen_t msg_namelen;
    struct iovec *msg_iov;
    size_t msg_iovlen;
    void *msg_control;
    size_t msg_controllen;
    int msg_flags;
};

struct cmsghdr {
    size_t cmsg_len;
    int cmsg_level;
    int cmsg_type;
};

struct timespec_raw {
    long tv_sec;
    long tv_nsec;
};

struct pollfd_raw {
    int fd;
    short events;
    short revents;
};

struct dma_buf_sync_raw {
    uint64_t flags;
};

extern AIBinder *AServiceManager_waitForService(const char *instance);
extern AIBinder_Class *AIBinder_Class_define(const char *interfaceDescriptor,
    void *(*onCreate)(void *), void (*onDestroy)(void *),
    binder_status_t (*onTransact)(AIBinder *, transaction_code_t, const AParcel *, AParcel *));
extern AIBinder *AIBinder_new(const AIBinder_Class *clazz, void *args);
extern unsigned char AIBinder_associateClass(AIBinder *binder, const AIBinder_Class *clazz);
extern binder_status_t AIBinder_prepareTransaction(AIBinder *binder, AParcel **in);
extern binder_status_t AIBinder_transact(AIBinder *binder, transaction_code_t code, AParcel **in, AParcel **out, binder_flags_t flags);
extern void AParcel_delete(AParcel *parcel);
extern binder_status_t AParcel_writeInt32(AParcel *parcel, int32_t value);
extern binder_status_t AParcel_writeInt64(AParcel *parcel, int64_t value);
extern binder_status_t AParcel_writeFloat(AParcel *parcel, float value);
extern binder_status_t AParcel_writeBool(AParcel *parcel, unsigned char value);
extern binder_status_t AParcel_writeStrongBinder(AParcel *parcel, AIBinder *binder);
extern binder_status_t AParcel_readInt32(const AParcel *parcel, int32_t *value);
extern binder_status_t AParcel_readInt64(const AParcel *parcel, int64_t *value);
extern binder_status_t AParcel_readBool(const AParcel *parcel, unsigned char *value);
extern int _ZNK7android6Parcel18readFileDescriptorEv(const void *parcel);
extern int dup(int oldfd);
extern int32_t AParcel_getDataPosition(const AParcel *parcel);
extern binder_status_t AParcel_setDataPosition(const AParcel *parcel, int32_t position);
extern void ABinderProcess_startThreadPool(void);

extern int socket(int domain, int type, int protocol);
extern int connect(int sockfd, const void *addr, socklen_t addrlen);
extern ssize_t sendmsg(int sockfd, const struct msghdr *msg, int flags);
extern ssize_t read(int fd, void *buf, size_t count);
extern ssize_t write(int fd, const void *buf, size_t count);
extern int close(int fd);
extern int pipe(int pipefd[2]);
extern int open(const char *path, int flags, ...);
extern int ftruncate(int fd, off_t length);
extern void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
extern int munmap(void *addr, size_t len);
extern int ioctl(int fd, int request, ...);
extern int poll(struct pollfd_raw *fds, unsigned long nfds, int timeout);
extern void _exit(int status);
extern int usleep(unsigned int usec);
extern long syscall(long number, ...);
extern int dprintf(int fd, const char *fmt, ...);
extern void *memset(void *s, int c, size_t n);
extern void *memcpy(void *d, const void *s, size_t n);
extern size_t strlen(const char *s);
extern int clock_gettime(int clk_id, struct timespec_raw *tp);

#define AF_UNIX 1
#define SOCK_STREAM 1
#define SOL_SOCKET 1
#define SCM_RIGHTS 1
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#define O_RDONLY 0
#define POLLIN 1
#define SYS_memfd_create 279
#define DMA_BUF_IOCTL_SYNC 0x40086200
#define DMA_BUF_SYNC_READ  (1ULL << 0)
#define DMA_BUF_SYNC_START (0ULL << 2)
#define DMA_BUF_SYNC_END   (1ULL << 2)

struct FrameInitMsg {
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint32_t format;
};

static unsigned char *g_shm = (void *)0;
static size_t g_shm_size = 0;
static uint32_t g_exp_w = 1080;
static uint32_t g_exp_h = 2400;
static int g_done_pipe[2] = {-1, -1};
static int g_logged_first = 0;

static void *stub_create(void *args) { return args; }
static void stub_destroy(void *userData) { (void)userData; }
static binder_status_t stub_transact(AIBinder *b, transaction_code_t c, const AParcel *i, AParcel *o) {
    (void)b; (void)c; (void)i; (void)o;
    return 0;
}

static void dmabuf_sync(int fd, uint64_t flags) {
    struct dma_buf_sync_raw s;
    s.flags = flags;
    (void)ioctl(fd, DMA_BUF_IOCTL_SYNC, &s);
}

static binder_status_t on_capture_completed(AIBinder *binder, transaction_code_t code,
                                            const AParcel *in, AParcel *out) {
    (void)binder; (void)out;
    unsigned char ok = 0;
    if (code == 1 /* onScreenCaptureCompleted */) {
        int32_t non_null = 0;
        unsigned char has_buf = 0;
        AParcel_readInt32(in, &non_null);
        if (non_null && AParcel_readBool(in, &has_buf) == 0 && has_buf) {
            int32_t flat_size = 0, fd_count = 0;
            AParcel_readInt32(in, &flat_size);
            AParcel_readInt32(in, &fd_count);
            int32_t hdr[16];
            memset(hdr, 0, sizeof(hdr));
            int32_t n_ints = flat_size / 4;
            int32_t pos_after_hdr = AParcel_getDataPosition(in) + flat_size;
            int32_t read_n = (n_ints < 16) ? n_ints : 16;
            for (int32_t i = 0; i < read_n; i++) {
                AParcel_readInt32(in, &hdr[i]);
            }
            if (flat_size > 0) AParcel_setDataPosition(in, pos_after_hdr);

            void *cpp_parcel = *(void *const *)((const char *)in + 8);
            int ion_fd = -1;
            for (int32_t i = 0; i < fd_count; i++) {
                int fd = cpp_parcel ? _ZNK7android6Parcel18readFileDescriptorEv(cpp_parcel) : -1;
                if (fd >= 0 && i == 0) {
                    ion_fd = dup(fd);
                }
            }

            uint32_t magic = (uint32_t)hdr[0];
            uint32_t w = (uint32_t)hdr[1];
            uint32_t h = (uint32_t)hdr[2];
            uint32_t stride_px = (uint32_t)hdr[3];
            uint32_t fmt = (uint32_t)hdr[4];

            if (!g_logged_first) {
                g_logged_first = 1;
                dprintf(2, "a15_fb_stream: first GraphicBuffer magic=0x%08x %ux%u stride=%u fmt=%u fds=%d ion_fd=%d\n",
                        magic, w, h, stride_px, fmt, fd_count, ion_fd);
            }

            if (ion_fd >= 0 && w == g_exp_w && h == g_exp_h && stride_px >= w && g_shm) {
                size_t src_row = (size_t)stride_px * 4u;
                size_t map_len = src_row * (size_t)h;
                unsigned char *src = (unsigned char *)mmap((void *)0, map_len, PROT_READ, MAP_SHARED, ion_fd, 0);
                if (src && src != (unsigned char *)-1) {
                    dmabuf_sync(ion_fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ);
                    size_t dst_row = (size_t)w * 4u;
                    if (src_row == dst_row && map_len <= g_shm_size) {
                        memcpy(g_shm, src, map_len);
                    } else {
                        for (uint32_t y = 0; y < h; y++) {
                            memcpy(g_shm + (size_t)y * dst_row, src + (size_t)y * src_row, dst_row);
                        }
                    }
                    dmabuf_sync(ion_fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ);
                    munmap(src, map_len);
                    ok = 1;
                }
            }
            if (ion_fd >= 0) close(ion_fd);
        }
    }
    if (g_done_pipe[1] >= 0) {
        (void)write(g_done_pipe[1], &ok, 1);
    }
    return 0;
}

static int read_exact(int fd, void *buf, size_t n) {
    unsigned char *p = (unsigned char *)buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, p + got, n - got);
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

static int connect_viewer(const char *sock_name) {
    for (int tries = 0; tries < 100; tries++) {
        int fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) return -1;
        struct sockaddr_un addr;
        memset(&addr, 0, sizeof(addr));
        addr.sun_family = AF_UNIX;
        size_t nlen = strlen(sock_name);
        if (nlen > sizeof(addr.sun_path) - 2) nlen = sizeof(addr.sun_path) - 2;
        addr.sun_path[0] = '\0';
        memcpy(addr.sun_path + 1, sock_name, nlen);
        socklen_t alen = (socklen_t)(2 + 1 + nlen);
        if (connect(fd, &addr, alen) == 0) return fd;
        close(fd);
        usleep(200000);
    }
    return -1;
}

static int send_init_fd(int sfd, const struct FrameInitMsg *msg, int shm_fd) {
    struct iovec iov;
    iov.iov_base = (void *)msg;
    iov.iov_len = sizeof(*msg);

    union {
        struct cmsghdr align;
        char buf[32];
    } ctrl;
    memset(&ctrl, 0, sizeof(ctrl));
    struct cmsghdr *cm = &ctrl.align;
    cm->cmsg_level = SOL_SOCKET;
    cm->cmsg_type = SCM_RIGHTS;
    cm->cmsg_len = sizeof(struct cmsghdr) + sizeof(int);
    memcpy((char *)cm + sizeof(struct cmsghdr), &shm_fd, sizeof(int));

    struct msghdr mh;
    memset(&mh, 0, sizeof(mh));
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = ctrl.buf;
    mh.msg_controllen = (sizeof(struct cmsghdr) + sizeof(int) + 7u) & ~7u;

    ssize_t w = sendmsg(sfd, &mh, 0);
    return (w == (ssize_t)sizeof(*msg)) ? 0 : -1;
}

static long now_ms(void) {
    struct timespec_raw ts = {0, 0};
    clock_gettime(1 /* CLOCK_MONOTONIC */, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static int64_t get_primary_display_id(AIBinder *sf) {
    AParcel *in = (void *)0, *out = (void *)0;
    int64_t disp_id = 0;
    binder_status_t pst = AIBinder_prepareTransaction(sf, &in);
    if (pst == 0) {
        binder_status_t tst = AIBinder_transact(sf, 6 /* getPhysicalDisplayIds */, &in, &out, 0);
        if (tst == 0 && out) {
            int32_t status = -1, count = 0;
            AParcel_readInt32(out, &status);
            if (status == 0 && AParcel_readInt32(out, &count) == 0 && count > 0) {
                AParcel_readInt64(out, &disp_id);
            }
            dprintf(2, "a15_fb_stream: getPhysicalDisplayIds status=%d count=%d id=%lld\n",
                    status, count, disp_id);
            AParcel_delete(out);
        } else {
            dprintf(2, "a15_fb_stream: getPhysicalDisplayIds transact err=%d\n", tst);
        }
    } else {
        dprintf(2, "a15_fb_stream: prepareTransaction err=%d\n", pst);
    }
    return disp_id;
}

static int capture_frame_binder(AIBinder *sf, int64_t disp_id, AIBinder *listener) {
    AParcel *in = (void *)0, *out = (void *)0;
    if (AIBinder_prepareTransaction(sf, &in) != 0) return -1;
    AParcel_writeInt64(in, disp_id);
    AParcel_writeInt32(in, 1);        // non-null CaptureArgs
    AParcel_writeInt32(in, 1);        // pixelFormat = RGBA_8888
    AParcel_writeInt32(in, 0);        // sourceCrop.left
    AParcel_writeInt32(in, 0);        // sourceCrop.top
    AParcel_writeInt32(in, 0);        // sourceCrop.right
    AParcel_writeInt32(in, 0);        // sourceCrop.bottom
    AParcel_writeFloat(in, 1.0f);     // frameScaleX
    AParcel_writeFloat(in, 1.0f);     // frameScaleY
    AParcel_writeBool(in, 0);         // captureSecureLayers
    AParcel_writeInt32(in, -1);       // uid
    AParcel_writeInt32(in, 0);        // dataspace
    AParcel_writeBool(in, 0);         // allowProtected
    AParcel_writeBool(in, 0);         // grayscale
    AParcel_writeInt32(in, 0);        // excludeHandles count = 0
    AParcel_writeBool(in, 0);         // hintForSeamlessTransition
    AParcel_writeStrongBinder(in, listener);

    binder_status_t st = AIBinder_transact(sf, 26 /* captureDisplayById */, &in, &out, 1 /* FLAG_ONEWAY */);
    if (out) AParcel_delete(out);
    if (st != 0) return -1;

    struct pollfd_raw pfd = {g_done_pipe[0], POLLIN, 0};
    if (poll(&pfd, 1, 1000) <= 0) return -1;
    unsigned char ok = 0;
    if (read(g_done_pipe[0], &ok, 1) != 1) return -1;
    return ok ? 0 : -1;
}

int main(void) {
    const uint32_t W = 1080;
    const uint32_t H = 2400;
    const size_t FSIZE = (size_t)W * (size_t)H * 4u;
    g_exp_w = W;
    g_exp_h = H;
    g_shm_size = FSIZE;

    if (pipe(g_done_pipe) < 0) {
        dprintf(2, "a15_fb_stream: pipe failed\n");
        return 1;
    }

    int shm_fd = (int)syscall(SYS_memfd_create, "a15_fb", 0);
    if (shm_fd < 0 || ftruncate(shm_fd, (off_t)FSIZE) < 0) {
        dprintf(2, "a15_fb_stream: memfd failed\n");
        return 1;
    }
    g_shm = (unsigned char *)mmap((void *)0, FSIZE, PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
    if (!g_shm || g_shm == (unsigned char *)-1) {
        dprintf(2, "a15_fb_stream: mmap failed\n");
        return 1;
    }

    ABinderProcess_startThreadPool();
    AIBinder_Class *sf_cls = AIBinder_Class_define("android.gui.ISurfaceComposer", stub_create, stub_destroy, stub_transact);
    AIBinder_Class *ls_cls = AIBinder_Class_define("android.gui.IScreenCaptureListener", stub_create, stub_destroy, on_capture_completed);

    AIBinder *sf = AServiceManager_waitForService("SurfaceFlingerAIDL");
    if (!sf) {
        dprintf(2, "a15_fb_stream: SurfaceFlingerAIDL not found\n");
        return 1;
    }
    AIBinder_associateClass(sf, sf_cls);
    int64_t disp_id = get_primary_display_id(sf);
    dprintf(2, "a15_fb_stream: SurfaceFlingerAIDL ready, primary displayId=%lld\n", disp_id);

    AIBinder *listener = AIBinder_new(ls_cls, (void *)0);
    if (!listener) {
        dprintf(2, "a15_fb_stream: failed to create listener binder\n");
        return 1;
    }

    volatile uint32_t *sf_seq = (void *)0;
    int seq_fd = open("/tmp/a15_frame.seq", O_RDONLY);
    if (seq_fd >= 0) {
        void *m = mmap((void *)0, 4096, PROT_READ, MAP_SHARED, seq_fd, 0);
        close(seq_fd);
        if (m && m != (void *)-1) sf_seq = (volatile uint32_t *)m;
    }

    while (1) {
        int sfd = connect_viewer("a15_display");
        if (sfd < 0) {
            usleep(100000);
            continue;
        }

        struct FrameInitMsg init = {W, H, W * 4u, 1u};
        if (send_init_fd(sfd, &init, shm_fd) < 0) {
            close(sfd);
            usleep(100000);
            continue;
        }
        dprintf(2, "a15_fb_stream: connected to @a15_display (%ux%u, shm_fd=%d) [zero-fork Binder mode]\n", W, H, shm_fd);

        uint32_t frame_num = 0;
        uint32_t last_sf_seq = 0xffffffffu;
        long t_start = now_ms();
        long last_cap_ms = 0;

        while (1) {
            long t0 = now_ms();
            if (sf_seq) {
                uint32_t cur = *sf_seq;
                if (cur == last_sf_seq && (t0 - last_cap_ms) < 200) {
                    usleep(4000);
                    continue;
                }
                last_sf_seq = cur;
            }

            if (capture_frame_binder(sf, disp_id, listener) == 0) {
                frame_num++;
                long t1 = now_ms();
                last_cap_ms = t1;
                if (write(sfd, &frame_num, sizeof(frame_num)) != (ssize_t)sizeof(frame_num)) break;
                uint32_t ack = 0;
                if (read_exact(sfd, &ack, sizeof(ack)) < 0) break;
                long t2 = now_ms();
                if (frame_num <= 5 || frame_num == 10 || (frame_num % 30) == 0) {
                    uint32_t mid_px = 0;
                    memcpy(&mid_px, g_shm + ((size_t)(H / 2) * W + (W / 2)) * 4u, 4u);
                    dprintf(2, "a15_fb_stream: frame #%u (cap=%ldms, present=%ldms, total=%ldms, mid=0x%08x)\n",
                            frame_num, t1 - t0, t2 - t1, t2 - t_start, mid_px);
                }
            } else {
                usleep(50000);
            }
        }

        dprintf(2, "a15_fb_stream: disconnected after %u frames, waiting for viewer...\n", frame_num);
        close(sfd);
        usleep(100000);
    }

    munmap(g_shm, FSIZE);
    close(shm_fd);
    return 0;
}

void _start(void) {
    _exit(main());
}
