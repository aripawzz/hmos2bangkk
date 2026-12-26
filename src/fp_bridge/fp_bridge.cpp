#include <stdarg.h>

typedef unsigned char uint8_t;
typedef unsigned int uint32_t;
typedef unsigned long long uint64_t;
typedef long long int64_t;

extern "C" {
int vfprintf(void *stream, const char *fmt, va_list ap);
int fprintf(void *stream, const char *fmt, ...);
void *memset(void *s, int c, unsigned long n);
void *memcpy(void *dest, const void *src, unsigned long n);
unsigned long strlen(const char *s);
int mkdir(const char *pathname, unsigned int mode);
int socket(int domain, int type, int protocol);
int bind(int sockfd, const void *addr, unsigned int addrlen);
int listen(int sockfd, int backlog);
int accept(int sockfd, void *addr, unsigned int *addrlen);
long read(int fd, void *buf, unsigned long count);
long write(int fd, const void *buf, unsigned long count);
int close(int fd);
int open(const char *path, int flags, ...);
int ioctl(int fd, unsigned long request, ...);
int usleep(unsigned int usec);
int pthread_create(unsigned long *thread, const void *attr, void *(*start_routine)(void *), void *arg);
void *dlsym(void *handle, const char *symbol);
void *dlopen(const char *filename, int flags);
char *dlerror(void);
int fflush(void *stream);
int pthread_mutex_lock(void *mutex);
int pthread_mutex_unlock(void *mutex);
extern void *stderr;

#define RTLD_DEFAULT ((void *)0)
#define AF_UNIX 1
#define SOCK_STREAM 1

int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "[%d/%s] ", prio, tag ? tag : "");
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
    return 0;
}
int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap) {
    fprintf(stderr, "[%d/%s] ", prio, tag ? tag : "");
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    return 0;
}
int __android_log_write(int prio, const char *tag, const char *text) {
    fprintf(stderr, "[%d/%s] %s\n", prio, tag ? tag : "", text ? text : "");
    return 0;
}
void __android_log_assert(const char *cond, const char *tag, const char *fmt, ...) {
    fprintf(stderr, "[ASSERT/%s] %s\n", tag ? tag : "", cond ? cond : "");
}
int strcmp(const char *a, const char *b);
char *strcpy(char *dst, const char *src);
int property_get(const char *key, char *value, const char *default_value) {
    const char *v = default_value ? default_value : "";
    if (key && strcmp(key, "vendor.sys.listeners.registered") == 0) v = "true";
    if (value) strcpy(value, v);
    return (int)strlen(v);
}
}

struct FpReq {
    uint32_t cmd;
    uint32_t u32_a;
    uint32_t u32_b;
    uint32_t pad;
    uint64_t u64_a;
    uint8_t  hat[69];
    char     path[128];
};

struct FpEvt {
    uint32_t type;   // 0=SYNC_REPLY, 1=ON_ENROLL_RESULT, 2=ON_ACQUIRED, 3=ON_AUTHENTICATED, 4=ON_ERROR, 5=ON_REMOVED, 6=ON_ENUMERATE
    uint32_t u32_a;
    uint32_t u32_b;
    uint32_t u32_c;
    uint64_t u64_a;
};

static int g_client_fd = -1;
static unsigned char g_tx_mutex[64]; // pthread_mutex_t (40 bytes on arm64 bionic, zero-init = unlocked)
static uint64_t g_last_challenge = 0;
static volatile int g_fp_active = 0;
static volatile int g_fod_pressed = 0;

typedef int (*touch_fn)(int);
typedef int (*touch_get_fn)(void);
static void *g_rbs_handle = nullptr;
static touch_fn g_touch_enable = nullptr;
static touch_get_fn g_touch_is_enable = nullptr;
static touch_fn g_touch_on = nullptr;
static touch_fn g_touch_off = nullptr;

static void resolve_rbs_syms(void) {
    if (!g_rbs_handle) {
        g_rbs_handle = dlopen("libRbsFlow.so", 2 /* RTLD_NOW */);
        if (!g_rbs_handle) g_rbs_handle = dlopen("/data/local/tmp/fp_test/libRbsFlow.so", 2);
    }
    void *h = g_rbs_handle ? g_rbs_handle : RTLD_DEFAULT;
    if (!g_touch_on) g_touch_on = (touch_fn)dlsym(h, "host_touch_set_finger_on");
    if (!g_touch_off) g_touch_off = (touch_fn)dlsym(h, "host_touch_set_finger_off");
    if (!g_touch_enable) g_touch_enable = (touch_fn)dlsym(h, "host_touch_set_enable");
    if (!g_touch_is_enable) g_touch_is_enable = (touch_get_fn)dlsym(h, "host_touch_is_enable");
}

static int set_panel_hbm(int mode) {
    int fd = open("/sys/devices/platform/soc/soc:qcom,dsi-display-primary/hbm", 1 /* O_WRONLY */);
    if (fd >= 0) {
        char val[2] = { (char)('0' + (mode & 3)), '\n' };
        long w = write(fd, val, 2);
        close(fd);
        fprintf(stderr, "[BRIDGE] set_panel_hbm(%d) wrote=%ld\n", mode, w);
        fflush(stderr);
        return (w == 2) ? 0 : -1;
    } else {
        fprintf(stderr, "[BRIDGE] set_panel_hbm(%d) open failed\n", mode);
        fflush(stderr);
        return -1;
    }
}

extern "C" int set_hbm(int mode) {
    return set_panel_hbm(mode ? 2 : 0);
}

static void send_evt(const FpEvt *evt);

static void fod_set_finger(int down) {
    resolve_rbs_syms();

    if (down && !g_fod_pressed) {
        g_fod_pressed = 1;
        if (g_touch_is_enable && !g_touch_is_enable() && g_touch_enable) {
            int er = g_touch_enable(1);
            fprintf(stderr, "[BRIDGE] host_touch_set_enable(1) = %d\n", er);
        }
        set_panel_hbm(2); // HBM_FOD_ON_STATE (hardware local HBM spot)
        FpEvt de = {7, 0, 0, 0, 0}; // FOD_FINGER_DOWN
        send_evt(&de);
        usleep(40000);
        if (g_touch_on) {
            int r = g_touch_on(1);
            fprintf(stderr, "[BRIDGE] host_touch_set_finger_on(1) = %d\n", r);
            fflush(stderr);
        }
    } else if (!down && g_fod_pressed) {
        g_fod_pressed = 0;
        if (g_touch_off) {
            int r = g_touch_off(1);
            fprintf(stderr, "[BRIDGE] host_touch_set_finger_off(1) = %d\n", r);
            fflush(stderr);
        }
        set_panel_hbm(0);
        FpEvt ue = {8, 0, 0, 0, 0}; // FOD_FINGER_UP
        send_evt(&ue);
    }
}

struct input_event_raw {
    long tv_sec;
    long tv_usec;
    unsigned short type;
    unsigned short code;
    int value;
};

struct input_absinfo_raw {
    int value;
    int minimum;
    int maximum;
    int fuzz;
    int flat;
    int resolution;
};

static void *touch_monitor_thread(void *) {
    int fd = open("/dev/input/event2", 0 /* O_RDONLY */);
    if (fd < 0) {
        fprintf(stderr, "[BRIDGE] touch_monitor: cannot open /dev/input/event2\n");
        fflush(stderr);
        return nullptr;
    }
    struct input_absinfo_raw ax = {}, ay = {};
    int max_x = 17280, max_y = 38400;
    if (ioctl(fd, 0x80184575UL /* EVIOCGABS(ABS_MT_POSITION_X) */, &ax) == 0 && ax.maximum > 0) max_x = ax.maximum;
    if (ioctl(fd, 0x80184576UL /* EVIOCGABS(ABS_MT_POSITION_Y) */, &ay) == 0 && ay.maximum > 0) max_y = ay.maximum;
    fprintf(stderr, "[BRIDGE] touch_monitor: listening on /dev/input/event2 fd=%d max=(%d,%d)\n", fd, max_x, max_y);
    fflush(stderr);

    int cur_slot = 0;
    int cur_x = -1, cur_y = -1;
    int touching = 0;
    int prev_touching = 0;
    int debug_logged = 0;
    struct input_event_raw ev;
    while (read(fd, &ev, sizeof(ev)) == (long)sizeof(ev)) {
        if (ev.type == 3 /* EV_ABS */) {
            if (ev.code == 0x2f /* ABS_MT_SLOT */) {
                cur_slot = ev.value;
            } else if (cur_slot == 0) {
                if (ev.code == 0x35 /* ABS_MT_POSITION_X */) cur_x = ev.value;
                else if (ev.code == 0x36 /* ABS_MT_POSITION_Y */) cur_y = ev.value;
                else if (ev.code == 0x39 /* ABS_MT_TRACKING_ID */) {
                    touching = (ev.value >= 0) ? 1 : 0;
                }
            }
        } else if (ev.type == 1 /* EV_KEY */ && ev.code == 0x14a /* BTN_TOUCH */) {
            if (!ev.value) touching = 0;
        } else if (ev.type == 0 /* EV_SYN */ && ev.code == 0 /* SYN_REPORT */) {
            int px = (cur_x >= 0) ? (int)(((long long)cur_x * 1080) / max_x) : -1;
            int py = (cur_y >= 0) ? (int)(((long long)cur_y * 2400) / max_y) : -1;
            if (touching != prev_touching) {
                if (g_fp_active || debug_logged < 6) {
                    fprintf(stderr, "[BRIDGE] touch=%d raw=(%d,%d) px=(%d,%d) active=%d\n",
                            touching, cur_x, cur_y, px, py, (int)g_fp_active);
                    fflush(stderr);
                    if (!g_fp_active) debug_logged++;
                }
                prev_touching = touching;
            }
            if (g_fp_active) {
                int in_zone = 0;
                if (touching && px >= 0 && py >= 0) {
                    int dx = px - 540;
                    int dy = py - 2158;
                    if (dx * dx + dy * dy <= 220 * 220) in_zone = 1;
                }
                if (in_zone && !g_fod_pressed) {
                    fprintf(stderr, "[BRIDGE] FOD touch DOWN at px=(%d,%d) raw=(%d,%d)\n", px, py, cur_x, cur_y);
                    fflush(stderr);
                    fod_set_finger(1);
                } else if (!in_zone && g_fod_pressed) {
                    fprintf(stderr, "[BRIDGE] FOD touch UP\n");
                    fflush(stderr);
                    fod_set_finger(0);
                }
            } else if (g_fod_pressed) {
                fod_set_finger(0);
            }
        }
    }
    close(fd);
    return nullptr;
}

/* Gatekeeper TrustZone HAT minter */
static void *g_gk_dev = nullptr;
typedef int (*gk_enroll_fn)(void *, uint32_t, const uint8_t *, uint32_t, const uint8_t *, uint32_t,
                            const uint8_t *, uint32_t, uint8_t **, uint32_t *);
typedef int (*gk_verify_fn)(void *, uint32_t, uint64_t, const uint8_t *, uint32_t,
                            const uint8_t *, uint32_t, uint8_t **, uint32_t *, bool *);
static gk_enroll_fn g_gk_enroll = nullptr;
static gk_verify_fn g_gk_verify = nullptr;
static uint8_t *g_gk_handle = nullptr;
static uint32_t g_gk_handle_len = 0;

static bool mint_tz_hat(uint64_t challenge, uint8_t out_hat[69]) {
    static const uint8_t pw[] = "189763";
    if (!g_gk_dev) {
        void *h = dlopen("/data/local/tmp/fp_test/android.hardware.gatekeeper@1.0-impl-qti.so", 2);
        if (!h) {
            fprintf(stderr, "[BRIDGE] dlopen gatekeeper failed: %s\n", dlerror());
            return false;
        }
        typedef void *(*fetch_fn)(const char *);
        fetch_fn fetch = (fetch_fn)dlsym(h, "HIDL_FETCH_IGatekeeper");
        g_gk_enroll = (gk_enroll_fn)dlsym(h, "_ZN19GatekeeperHalDevice6enrollEjPKhjS1_jS1_jPPhPj");
        g_gk_verify = (gk_verify_fn)dlsym(h, "_ZN19GatekeeperHalDevice6verifyEjmPKhjS1_jPPhPjPb");
        if (!fetch || !g_gk_enroll || !g_gk_verify) {
            fprintf(stderr, "[BRIDGE] missing gatekeeper syms\n");
            return false;
        }
        void *gk = fetch("default");
        if (!gk) {
            fprintf(stderr, "[BRIDGE] HIDL_FETCH_IGatekeeper returned null\n");
            return false;
        }
        g_gk_dev = *(void **)((char *)gk + 8);
    }
    if (!g_gk_handle) {
        int r1 = g_gk_enroll(g_gk_dev, 0, nullptr, 0, nullptr, 0, pw, 6, &g_gk_handle, &g_gk_handle_len);
        fprintf(stderr, "[BRIDGE] gk_enroll=%d handle_len=%u\n", r1, g_gk_handle_len);
        if (r1 != 0 || !g_gk_handle) return false;
    }
    uint8_t *hat = nullptr;
    uint32_t hat_len = 0;
    bool reenroll = false;
    int r2 = g_gk_verify(g_gk_dev, 0, challenge, g_gk_handle, g_gk_handle_len, pw, 6, &hat, &hat_len, &reenroll);
    fprintf(stderr, "[BRIDGE] gk_verify(challenge=%llx) = %d hat_len=%u\n",
            (unsigned long long)challenge, r2, hat_len);
    if (r2 != 0 || !hat || hat_len < 69) return false;
    memcpy(out_hat, hat, 69);
    fprintf(stderr, "[BRIDGE] minted TZ HAT hmac[0..3]=%02x%02x%02x%02x\n",
            out_hat[37], out_hat[38], out_hat[39], out_hat[40]);
    fflush(stderr);
    return true;
}

static void send_evt(const FpEvt *evt) {
    pthread_mutex_lock(g_tx_mutex);
    if (g_client_fd >= 0) {
        long n = write(g_client_fd, evt, sizeof(*evt));
        if (n <= 0) {
            close(g_client_fd);
            g_client_fd = -1;
        }
    }
    pthread_mutex_unlock(g_tx_mutex);
}

struct HidlRetVoid {
    uint64_t words[5];
    ~HidlRetVoid() {}
};

struct HidlRet64 {
    uint64_t words[8];
    ~HidlRet64() {}
};

static HidlRetVoid cb_ok() {
    HidlRetVoid r;
    memset(&r, 0, sizeof(r));
    return r;
}
static HidlRetVoid cb_noop(void *) { return cb_ok(); }

static HidlRetVoid on_enroll_result(void *, uint64_t devId, uint32_t fid, uint32_t gid, uint32_t rem) {
    fprintf(stderr, "[CB] onEnrollResult(fid=%u, gid=%u, rem=%u)\n", fid, gid, rem);
    fflush(stderr);
    if (rem == 0) { g_fp_active = 0; fod_set_finger(0); }
    FpEvt e = {1, fid, gid, rem, devId};
    send_evt(&e);
    return cb_ok();
}
static HidlRetVoid on_acquired(void *, uint64_t devId, uint32_t info, int vendorCode) {
    fprintf(stderr, "[CB] onAcquired(info=%u, vendor=%d)\n", info, vendorCode);
    fflush(stderr);
    FpEvt e = {2, info, (uint32_t)vendorCode, 0, devId};
    send_evt(&e);
    return cb_ok();
}
struct hidl_vec_u8 {
    const uint8_t *data;
    uint64_t size;
    bool owns;
};
static HidlRetVoid on_authenticated(void *, uint64_t devId, uint32_t fid, uint32_t gid, const hidl_vec_u8 *token) {
    fprintf(stderr, "[CB] onAuthenticated(fid=%u, gid=%u, token_len=%llu)\n",
            fid, gid, token ? (unsigned long long)token->size : 0ULL);
    fflush(stderr);
    if (fid != 0) {
        g_fp_active = 0;
        fod_set_finger(0);
    }
    FpEvt e = {3, fid, gid, token ? (uint32_t)token->size : 0U, devId};
    send_evt(&e);
    return cb_ok();
}
static HidlRetVoid on_error(void *, uint64_t devId, uint32_t err, int vendorCode) {
    fprintf(stderr, "[CB] onError(err=%u, vendor=%d)\n", err, vendorCode);
    fflush(stderr);
    g_fp_active = 0;
    fod_set_finger(0);
    FpEvt e = {4, err, (uint32_t)vendorCode, 0, devId};
    send_evt(&e);
    return cb_ok();
}
static HidlRetVoid on_removed(void *, uint64_t devId, uint32_t fid, uint32_t gid, uint32_t rem) {
    fprintf(stderr, "[CB] onRemoved(fid=%u, gid=%u, rem=%u)\n", fid, gid, rem);
    FpEvt e = {5, fid, gid, rem, devId};
    send_evt(&e);
    return cb_ok();
}
static HidlRetVoid on_enumerate(void *, uint64_t devId, uint32_t fid, uint32_t gid, unsigned int rem) {
    fprintf(stderr, "[CB] onEnumerate(fid=%u, gid=%u, rem=%u)\n", fid, gid, rem);
    FpEvt e = {6, fid, gid, rem, devId};
    send_evt(&e);
    return cb_ok();
}

struct FakeCbVtable {
    int64_t vbase_offset;
    int64_t top_offset;
    void *rtti;
    void *slots[20];
};

static FakeCbVtable g_cb_vtable = {
    16, 0, nullptr,
    {
        (void *)cb_noop, (void *)cb_noop, (void *)cb_noop, (void *)cb_noop,
        (void *)cb_noop, (void *)cb_noop, (void *)cb_noop, (void *)cb_noop,
        (void *)cb_noop, (void *)cb_noop, (void *)cb_noop,
        (void *)cb_noop, (void *)cb_noop,
        (void *)on_enroll_result,
        (void *)on_acquired,
        (void *)on_authenticated,
        (void *)on_error,
        (void *)on_removed,
        (void *)on_enumerate,
        nullptr
    }
};

struct FakeCbObj {
    void *vptr;
    uint64_t pad;
    uint8_t refbase[32];
};
static FakeCbObj g_cb;
static void *g_fp_hal = nullptr;

extern "C" int _ZN7android8hardware10biometrics11fingerprint4V2_122IBiometricsFingerprint17registerAsServiceERKNSt3__112basic_stringIcNS5_11char_traitsIcEENS5_9allocatorIcEEEE(void *self, const void *) {
    g_fp_hal = self;
    return 0;
}
extern "C" int _ZN3com8motorola8hardware9biometric11fingerprint4V1_016IMotoFingerPrint17registerAsServiceERKNSt3__112basic_stringIcNS6_11char_traitsIcEENS6_9allocatorIcEEEE(void *, const void *) { return 0; }
extern "C" int _ZN3com8motorola8hardware9biometric11fingerprint4V1_026IMotoFingerPrintSensorTest17registerAsServiceERKNSt3__112basic_stringIcNS6_11char_traitsIcEENS6_9allocatorIcEEEE(void *, const void *) { return 0; }
extern "C" int _ZN6vendor7egistec8hardware11fingerprint4V4_025IBiometricsFingerprintRbs17registerAsServiceERKNSt3__112basic_stringIcNS5_11char_traitsIcEENS5_9allocatorIcEEEE(void *, const void *) { return 0; }

struct hidl_string_raw {
    const char *mBuffer;
    uint32_t mSize;
    bool mOwnsBuffer;
};

struct sockaddr_un_raw {
    unsigned short sun_family;
    char sun_path[108];
};

extern "C" void _ZN7android8hardware17joinRpcThreadpoolEv(void) {
    fprintf(stderr, "[BRIDGE] joinRpcThreadpool! g_fp_hal=%p\n", g_fp_hal);
    if (!g_fp_hal) return;

    memset(&g_cb, 0, sizeof(g_cb));
    g_cb.vptr = (void *)&g_cb_vtable.slots[0];
    typedef void (*refbase_ctor_fn)(void *);
    refbase_ctor_fn rb_ctor = (refbase_ctor_fn)dlsym(RTLD_DEFAULT, "_ZN7android7RefBaseC2Ev");
    if (rb_ctor) rb_ctor(g_cb.refbase);

    void **vtable = *(void ***)g_fp_hal;
    void *cb_ptr = &g_cb;

    typedef HidlRet64 (*setNotify_fn)(void *, void **);
    typedef HidlRet64 (*u64_fn)(void *);
    typedef HidlRet64 (*enroll_fn)(void *, const uint8_t (*)[69], uint32_t, uint32_t);
    typedef HidlRet64 (*cancel_fn)(void *);
    typedef HidlRet64 (*remove_fn)(void *, uint32_t, uint32_t);
    typedef HidlRet64 (*setActiveGroup_fn)(void *, uint32_t, const hidl_string_raw *);
    typedef HidlRet64 (*auth_fn)(void *, uint64_t, uint32_t);

    HidlRet64 r1 = ((setNotify_fn)vtable[13])(g_fp_hal, &cb_ptr);
    fprintf(stderr, "[BRIDGE] setNotify devId=%llu\n", (unsigned long long)r1.words[5]);

    mkdir("/data/local/tmp/fp_data", 0777);
    hidl_string_raw def_path = {"/data/local/tmp/fp_data", 23, false};
    ((setActiveGroup_fn)vtable[21])(g_fp_hal, 0, &def_path);

    int srv = socket(AF_UNIX, SOCK_STREAM, 0);
    sockaddr_un_raw addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    const char *name = "egisfp_bridge";
    memcpy(addr.sun_path + 1, name, 13);
    unsigned int addrlen = 2 + 1 + 13;
    if (bind(srv, &addr, addrlen) < 0 || listen(srv, 4) < 0) {
        fprintf(stderr, "[BRIDGE] bind/listen failed\n");
        return;
    }
    fprintf(stderr, "[BRIDGE] Listening on @egisfp_bridge\n");
    resolve_rbs_syms();
    fprintf(stderr, "[BRIDGE] rbs=%p on=%p off=%p en=%p is_en=%p\n",
            g_rbs_handle, (void *)g_touch_on, (void *)g_touch_off,
            (void *)g_touch_enable, (void *)g_touch_is_enable);
    fflush(stderr);
    unsigned long touch_tid = 0;
    pthread_create(&touch_tid, nullptr, touch_monitor_thread, nullptr);

    while (1) {
        int cfd = accept(srv, nullptr, nullptr);
        if (cfd < 0) continue;
        pthread_mutex_lock(g_tx_mutex);
        if (g_client_fd >= 0) close(g_client_fd);
        g_client_fd = cfd;
        pthread_mutex_unlock(g_tx_mutex);
        fprintf(stderr, "[BRIDGE] Client connected fd=%d\n", cfd);

        while (1) {
            FpReq req;
            uint8_t *p = (uint8_t *)&req;
            unsigned long got = 0;
            while (got < sizeof(req)) {
                long r = read(cfd, p + got, sizeof(req) - got);
                if (r <= 0) { got = 0; break; }
                got += (unsigned long)r;
            }
            if (got < sizeof(req)) break;

            FpEvt reply = {0, 0, 0, 0, 0};
            if (req.cmd == 1) { // PRE_ENROLL
                HidlRet64 r = ((u64_fn)vtable[14])(g_fp_hal);
                g_last_challenge = r.words[5];
                reply.u64_a = g_last_challenge;
            } else if (req.cmd == 2) { // ENROLL
                uint64_t ch = g_last_challenge;
                if (ch == 0) memcpy(&ch, req.hat + 1, sizeof(uint64_t));
                mint_tz_hat(ch, req.hat);
                g_fp_active = 1;
                HidlRet64 r = ((enroll_fn)vtable[15])(g_fp_hal, &req.hat, req.u32_a, req.u32_b);
                reply.u32_a = (uint32_t)r.words[5];
                fprintf(stderr, "[BRIDGE] enroll() ret=%u g_fp_active=%d\n", reply.u32_a, (int)g_fp_active);
                fflush(stderr);
            } else if (req.cmd == 3) { // POST_ENROLL
                g_fp_active = 0;
                fod_set_finger(0);
                HidlRet64 r = ((cancel_fn)vtable[16])(g_fp_hal);
                reply.u32_a = (uint32_t)r.words[5];
            } else if (req.cmd == 4) { // AUTHENTICATE
                g_fp_active = 1;
                HidlRet64 r = ((auth_fn)vtable[22])(g_fp_hal, req.u64_a, req.u32_a);
                reply.u32_a = (uint32_t)r.words[5];
                fprintf(stderr, "[BRIDGE] authenticate() ret=%u g_fp_active=%d\n", reply.u32_a, (int)g_fp_active);
                fflush(stderr);
            } else if (req.cmd == 5) { // CANCEL
                g_fp_active = 0;
                fod_set_finger(0);
                HidlRet64 r = ((cancel_fn)vtable[18])(g_fp_hal);
                reply.u32_a = (uint32_t)r.words[5];
            } else if (req.cmd == 6) { // ENUMERATE
                HidlRet64 r = ((cancel_fn)vtable[19])(g_fp_hal);
                reply.u32_a = (uint32_t)r.words[5];
            } else if (req.cmd == 7) { // REMOVE
                HidlRet64 r = ((remove_fn)vtable[20])(g_fp_hal, req.u32_a, req.u32_b);
                reply.u32_a = (uint32_t)r.words[5];
            } else if (req.cmd == 8) { // SET_ACTIVE_GROUP
                req.path[127] = '\0';
                hidl_string_raw spath = {req.path, (uint32_t)strlen(req.path), false};
                HidlRet64 r = ((setActiveGroup_fn)vtable[21])(g_fp_hal, req.u32_a, &spath);
                reply.u32_a = (uint32_t)r.words[5];
            } else if (req.cmd == 9) { // GET_AUTH_ID
                HidlRet64 r = ((u64_fn)vtable[17])(g_fp_hal);
                reply.u64_a = r.words[5];
            }
            send_evt(&reply);
        }
        pthread_mutex_lock(g_tx_mutex);
        if (g_client_fd == cfd) { close(g_client_fd); g_client_fd = -1; }
        pthread_mutex_unlock(g_tx_mutex);
        fprintf(stderr, "[BRIDGE] Client disconnected\n");
    }
}
