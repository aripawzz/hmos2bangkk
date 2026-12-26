typedef int int32_t;
typedef long long int64_t;
typedef unsigned int uint32_t;
typedef unsigned short uint16_t;

typedef struct AIBinder AIBinder;
typedef struct AIBinder_Class AIBinder_Class;
typedef struct AParcel AParcel;
typedef int32_t binder_status_t;
typedef uint32_t transaction_code_t;
typedef uint32_t binder_flags_t;

extern AIBinder_Class *AIBinder_Class_define(const char *interfaceDescriptor,
    void *(*onCreate)(void *), void (*onDestroy)(void *),
    binder_status_t (*onTransact)(AIBinder *, transaction_code_t, const AParcel *, AParcel *));
extern AIBinder *AIBinder_new(const AIBinder_Class *clazz, void *args);
extern binder_status_t AServiceManager_addService(AIBinder *binder, const char *instance);
extern void ABinderProcess_startThreadPool(void);
extern void ABinderProcess_joinThreadPool(void);
extern binder_status_t AParcel_writeInt32(AParcel *parcel, int32_t value);
extern int puts(const char *s);
extern int dprintf(int fd, const char *fmt, ...);
extern void _exit(int status);
extern binder_status_t AParcel_writeStrongBinder(AParcel *parcel, AIBinder *binder);
extern binder_status_t AParcel_readStrongBinder(const AParcel *parcel, AIBinder **binder);
extern binder_status_t AParcel_writeInt64(AParcel *parcel, int64_t value);
extern binder_status_t AParcel_writeFloat(AParcel *parcel, float value);
extern binder_status_t AParcel_writeString(AParcel *parcel, const char *str, int32_t length);
extern binder_status_t AParcel_readInt32(const AParcel *parcel, int32_t *value);
extern binder_status_t AParcel_readInt64(const AParcel *parcel, int64_t *value);
extern binder_status_t AParcel_readString(const AParcel *parcel, void *stringData, unsigned char (*allocator)(void *, int32_t, char **));
extern binder_status_t AParcel_writeParcelFileDescriptor(AParcel *parcel, int fd);
extern int32_t AParcel_getDataPosition(const AParcel *parcel);
extern binder_status_t AParcel_setDataPosition(const AParcel *parcel, int32_t position);
extern long syscall(long number, ...);
extern int ftruncate(int fd, long length);
extern int close(int fd);
extern int open(const char *path, int flags, ...);
extern void *mmap(void *addr, unsigned long len, int prot, int flags, int fd, long off);
extern void *malloc(unsigned long sz);
extern void free(void *p);
extern void *memcpy(void *d, const void *s, unsigned long n);
extern void *memset(void *s, int c, unsigned long n);
extern binder_status_t AParcel_writeBool(AParcel *parcel, unsigned char value);
extern binder_status_t AParcel_writeByteArray(AParcel *parcel, const signed char *arrayData, int32_t length);
extern binder_status_t AParcel_readByteArray(const AParcel *parcel, void *arrayData,
    unsigned char (*allocator)(void *, int32_t, signed char **));
extern void *AIBinder_getUserData(AIBinder *binder);
extern int socket(int domain, int type, int protocol);
extern int bind(int sockfd, const void *addr, unsigned int addrlen);
extern int listen(int sockfd, int backlog);
extern int accept(int sockfd, void *addr, unsigned int *addrlen);
extern int connect(int sockfd, const void *addr, unsigned int addrlen);
extern long recv(int sockfd, void *buf, unsigned long len, int flags);
extern long send(int sockfd, const void *buf, unsigned long len, int flags);
extern int chmod(const char *pathname, unsigned int mode);
extern int unlink(const char *pathname);
extern int setsockopt(int sockfd, int level, int optname, const void *optval, unsigned int optlen);
extern int atoi(const char *nptr);
extern char *strchr(const char *s, int c);
extern unsigned long strlen(const char *s);
extern void *EVP_CIPHER_CTX_new(void);
extern void EVP_CIPHER_CTX_free(void *ctx);
extern const void *EVP_aes_256_gcm(void);
extern const void *EVP_aes_128_gcm(void);
extern int EVP_DecryptInit_ex(void *ctx, const void *cipher, void *impl, const unsigned char *key, const unsigned char *iv);
extern int EVP_DecryptUpdate(void *ctx, unsigned char *out, int *outl, const unsigned char *in, int inl);
extern int EVP_DecryptFinal_ex(void *ctx, unsigned char *outm, int *outl);
extern int EVP_CIPHER_CTX_ctrl(void *ctx, int type, int arg, void *ptr);
extern int strcmp(const char *a, const char *b);
extern binder_status_t AIBinder_prepareTransaction(AIBinder *binder, AParcel **in);
extern unsigned char AIBinder_associateClass(AIBinder *binder, const AIBinder_Class *clazz);
extern void AIBinder_incStrong(AIBinder *binder);
extern binder_status_t AIBinder_transact(AIBinder *binder, transaction_code_t code, AParcel **in, AParcel **out, binder_flags_t flags);
extern void AParcel_delete(AParcel *parcel);
extern int pthread_create(unsigned long *thread, const void *attr, void *(*start_routine)(void *), void *arg);
extern int pthread_detach(unsigned long thread);
extern int usleep(unsigned int usec);
struct timespec_raw { long tv_sec; long tv_nsec; };
extern int clock_gettime(int clk_id, struct timespec_raw *tp);

static void *stub_create(void *args) { return args; }
static void stub_destroy(void *userData) { (void)userData; }

static AIBinder_Class *g_comp_client_cls = (void *)0;
static AIBinder_Class *g_cb_cls = (void *)0;
static AIBinder_Class *g_health_cb_cls = (void *)0;
static AIBinder_Class *g_oem_netd_cls = (void *)0;
static AIBinder_Class *g_ks_sec_cls = (void *)0;
static AIBinder_Class *g_ks_op_cls = (void *)0;

static AIBinder *g_comp_cb = (void *)0;
static volatile int g_vsync_enabled = 0;
static volatile uint32_t *g_frame_seq = (void *)0;

static void init_frame_seq(void) {
    int fd = open("/tmp/a15_frame.seq", 0102 /* O_RDWR|O_CREAT */, 0666);
    if (fd >= 0) {
        ftruncate(fd, 4096);
        void *m = mmap((void *)0, 4096, 3 /* PROT_READ|PROT_WRITE */, 1 /* MAP_SHARED */, fd, 0);
        close(fd);
        if (m && m != (void *)-1) g_frame_seq = (volatile uint32_t *)m;
    }
}

static void *vsync_thread(void *arg) {
    (void)arg;
    while (1) {
        usleep(16666);
        AIBinder *cb = g_comp_cb;
        if (cb && g_vsync_enabled) {
            struct timespec_raw ts = {0, 0};
            clock_gettime(1 /* CLOCK_MONOTONIC */, &ts);
            int64_t now = (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
            AParcel *cin = (void *)0, *cout = (void *)0;
            if (AIBinder_prepareTransaction(cb, &cin) == 0) {
                AParcel_writeInt64(cin, 0);        // display
                AParcel_writeInt64(cin, now);      // timestamp
                AParcel_writeInt32(cin, 16666666); // vsyncPeriodNanos
                AIBinder_transact(cb, 4 /* onVsync */, &cin, &cout, 1 /* FLAG_ONEWAY */);
                if (cout) AParcel_delete(cout);
            }
        }
    }
    return (void *)0;
}

static binder_status_t comp_client_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder;
    if (code == 5 /* executeCommands */) {
        if (g_frame_seq) __sync_add_and_fetch(g_frame_seq, 1);
    } else {
        dprintf(2, "composer_client code=%u\n", code);
    }
    if (code == 16777215) {
        AParcel_writeInt32(out, 0);
        AParcel_writeInt32(out, 3);
        return 0;
    }
    if (code == 6 /* getActiveConfig */ || code == 10 /* getDisplayConnectionType */) {
        AParcel_writeInt32(out, 0);
        AParcel_writeInt32(out, 0);
        return 0;
    }
    if (code == 46 /* getDisplayConfigurations */) {
        AParcel_writeInt32(out, 0);   // status OK
        AParcel_writeInt32(out, 1);   // array length = 1
        AParcel_writeInt32(out, 1);   // non-null DisplayConfiguration
        AParcel_writeInt32(out, 44);  // parcelable size
        AParcel_writeInt32(out, 0);   // configId
        AParcel_writeInt32(out, 1080);// width
        AParcel_writeInt32(out, 2400);// height
        AParcel_writeInt32(out, 1);   // non-null Dpi
        AParcel_writeInt32(out, 12);  // Dpi size
        AParcel_writeFloat(out, 400.0f); // x
        AParcel_writeFloat(out, 400.0f); // y
        AParcel_writeInt32(out, 0);   // configGroup
        AParcel_writeInt32(out, 16666666); // vsyncPeriod (60Hz)
        AParcel_writeInt32(out, 0);   // null vrrConfig
        return 0;
    }
    if (code == 42 /* getOverlaySupport */) {
        AParcel_writeInt32(out, 0);
        AParcel_writeInt32(out, 1);
        AParcel_writeInt32(out, 12);
        AParcel_writeInt32(out, 0);
        AParcel_writeInt32(out, 0);
        return 0;
    }
    if (code == 38 /* setVsyncEnabled */) {
        int64_t disp = 0;
        int32_t enabled = 0;
        AParcel_readInt64(in, &disp);
        AParcel_readInt32(in, &enabled);
        g_vsync_enabled = enabled ? 1 : 0;
        dprintf(2, "  setVsyncEnabled=%d\n", g_vsync_enabled);
        AParcel_writeInt32(out, 0);
        return 0;
    }
    if (code == 27 /* registerCallback */) {
        AIBinder *cb = (void *)0;
        if (AParcel_readStrongBinder(in, &cb) == 0 && cb) {
            dprintf(2, "  got callback binder=%p\n", cb);
            AIBinder_associateClass(cb, g_cb_cls);
            AIBinder_incStrong(cb);
            g_comp_cb = cb;
            unsigned long tid = 0;
            pthread_create(&tid, (void *)0, vsync_thread, (void *)0);
            AParcel *cin = (void *)0, *cout = (void *)0;
            if (AIBinder_prepareTransaction(cb, &cin) == 0) {
                AParcel_writeInt64(cin, 0);
                AParcel_writeBool(cin, 1);
                AIBinder_transact(cb, 1 /* onHotplug */, &cin, &cout, 0);
                if (cout) AParcel_delete(cout);
            }
        }
        AParcel_writeInt32(out, 0);
        return 0;
    }
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, 0);
    return 0;
}

static binder_status_t comp_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder; (void)in;
    dprintf(2, "composer code=%u\n", code);
    AParcel_writeInt32(out, 0);
    if (code == 1 /* createClient */) {
        AIBinder *cli = AIBinder_new(g_comp_client_cls, (void *)0);
        AParcel_writeStrongBinder(out, cli);
    } else {
        AParcel_writeInt32(out, 0);
    }
    return 0;
}



static binder_status_t generic_ok_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder; (void)code; (void)in;
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, 0);
    return 0;
}

static binder_status_t installd_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder; (void)in;
    dprintf(2, "installd code=%u\n", code);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, 0);
    return 0;
}

static void write_apex_info(AParcel *out, const char *name, const char *path, int64_t ver, const char *vname) {
    AParcel_writeInt32(out, 1); // non-null
    int32_t sz_pos = AParcel_getDataPosition(out);
    AParcel_writeInt32(out, 0);
    AParcel_writeString(out, name, (int32_t)__builtin_strlen(name));
    AParcel_writeString(out, path, (int32_t)__builtin_strlen(path));
    AParcel_writeString(out, path, (int32_t)__builtin_strlen(path));
    AParcel_writeInt64(out, ver);
    AParcel_writeString(out, vname, (int32_t)__builtin_strlen(vname));
    AParcel_writeBool(out, 1); // isFactory
    AParcel_writeBool(out, 1); // isActive
    AParcel_writeBool(out, 1); // hasClassPathJars
    AParcel_writeBool(out, 0); // activeApexChanged
    int32_t end_pos = AParcel_getDataPosition(out);
    AParcel_setDataPosition(out, sz_pos);
    AParcel_writeInt32(out, end_pos - sz_pos);
    AParcel_setDataPosition(out, end_pos);
}

static binder_status_t apex_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder; (void)in;
    dprintf(2, "apex code=%u\n", code);
    AParcel_writeInt32(out, 0);
    if (code == 7 /* getActivePackages */ || code == 8 /* getAllPackages */) {
        AParcel_writeInt32(out, 1);
        write_apex_info(out, "com.android.tethering", "/system/apex/com.google.android.tethering_compressed.apex", 351010220, "351010220");
    } else {
        AParcel_writeInt32(out, 0);
    }
    return 0;
}

static binder_status_t audio_policy_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder; (void)in;
    dprintf(2, "audio_policy code=%u\n", code);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, 0);
    return 0;
}

static binder_status_t audio_flinger_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder; (void)in;
    dprintf(2, "audio_flinger code=%u\n", code);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, 0);
    return 0;
}

static binder_status_t netd_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder; (void)in;
    dprintf(2, "netd code=%u\n", code);
    AParcel_writeInt32(out, 0);
    if (code == 16777215) {
        AParcel_writeInt32(out, 15);
    } else if (code == 94 /* getOemNetd */) {
        AIBinder *oem = AIBinder_new(g_oem_netd_cls, (void *)0);
        AParcel_writeStrongBinder(out, oem);
    } else if (code == 1 /* isAlive */) {
        AParcel_writeBool(out, 1);
    } else {
        AParcel_writeInt32(out, 0);
    }
    return 0;
}

static binder_status_t vold_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder; (void)in;
    dprintf(2, "vold code=%u\n", code);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, 0);
    return 0;
}

static void write_health_info(AParcel *p) {
    AParcel_writeInt32(p, 1); // non-null HealthInfo
    int32_t sz_pos = AParcel_getDataPosition(p);
    AParcel_writeInt32(p, 0); // size placeholder
    AParcel_writeBool(p, 1);  // chargerAcOnline
    AParcel_writeBool(p, 0);  // chargerUsbOnline
    AParcel_writeBool(p, 0);  // chargerWirelessOnline
    AParcel_writeBool(p, 0);  // chargerDockOnline
    AParcel_writeInt32(p, 2000000); // maxChargingCurrentMicroamps
    AParcel_writeInt32(p, 5000000); // maxChargingVoltageMicrovolts
    AParcel_writeInt32(p, 5); // batteryStatus = FULL
    AParcel_writeInt32(p, 2); // batteryHealth = GOOD
    AParcel_writeBool(p, 1);  // batteryPresent
    AParcel_writeInt32(p, 100); // batteryLevel
    AParcel_writeInt32(p, 4200); // batteryVoltageMillivolts
    AParcel_writeInt32(p, 250); // batteryTemperatureTenthsCelsius
    AParcel_writeInt32(p, 0); // batteryCurrentMicroamps
    AParcel_writeInt32(p, 1); // batteryCycleCount
    AParcel_writeInt32(p, 5000000); // batteryFullChargeUah
    AParcel_writeInt32(p, 5000000); // batteryChargeCounterUah
    AParcel_writeString(p, "Li-ion", 6); // batteryTechnology
    AParcel_writeInt32(p, 0); // batteryCurrentAverageMicroamps
    AParcel_writeInt32(p, 0); // diskStats len=0
    AParcel_writeInt32(p, 0); // storageInfos len=0
    AParcel_writeInt32(p, 5); // batteryCapacityLevel = FULL
    AParcel_writeInt64(p, 0); // batteryChargeTimeToFullNowSeconds
    AParcel_writeInt32(p, 5000000); // batteryFullChargeDesignCapacityUah
    AParcel_writeInt32(p, 2); // chargingState = NORMAL
    AParcel_writeInt32(p, 1); // chargingPolicy = DEFAULT
    AParcel_writeInt32(p, 0); // batteryHealthData = null
    int32_t end_pos = AParcel_getDataPosition(p);
    AParcel_setDataPosition(p, sz_pos);
    AParcel_writeInt32(p, end_pos - sz_pos);
    AParcel_setDataPosition(p, end_pos);
}

static binder_status_t health_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder;
    dprintf(2, "health code=%u\n", code);
    if (code == 16777215) {
        AParcel_writeInt32(out, 0);
        AParcel_writeInt32(out, 3);
    } else if (code == 1 /* registerCallback */) {
        AIBinder *cb = (void *)0;
        if (AParcel_readStrongBinder(in, &cb) == 0 && cb) {
            AIBinder_associateClass(cb, g_health_cb_cls);
            AParcel *cin = (void *)0, *cout = (void *)0;
            if (AIBinder_prepareTransaction(cb, &cin) == 0) {
                write_health_info(cin);
                AIBinder_transact(cb, 1 /* healthInfoChanged */, &cin, &cout, 1 /* FLAG_ONEWAY */);
                if (cout) AParcel_delete(cout);
            }
        }
        AParcel_writeInt32(out, 0);
    } else if (code == 7 /* getCapacity */) {
        AParcel_writeInt32(out, 0);
        AParcel_writeInt32(out, 100);
    } else if (code == 9 /* getChargeStatus */) {
        AParcel_writeInt32(out, 0);
        AParcel_writeInt32(out, 5); // FULL
    } else if (code == 12 /* getHealthInfo */) {
        AParcel_writeInt32(out, 0);
        write_health_info(out);
    } else {
        AParcel_writeInt32(out, 0);
        AParcel_writeInt32(out, 0);
    }
    return 0;
}

static binder_status_t alloc_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder;
    dprintf(2, "alloc code=%u\n", code);
    AParcel_writeInt32(out, 0);
    if (code == 16777215) {
        AParcel_writeInt32(out, 2);
    } else if (code == 4 /* getIMapperLibrarySuffix */) {
        AParcel_writeString(out, "bridge", 6);
    } else if (code == 3 /* isSupported */) {
        AParcel_writeBool(out, 1);
    } else if (code == 2 /* allocate2 */ || code == 1 /* allocate */) {
        // Read BufferDescriptorInfo parcelable: nonNull(i32), size(i32), name(str), width, height, layerCount, format, usage(i64), reservedSize(i64)
        int32_t nonNull = 0, psize = 0, w = 1080, h = 2400, lc = 1, fmt = 1, cnt = 1;
        AParcel_readInt32(in, &nonNull);
        AParcel_readInt32(in, &psize);
        int32_t p0 = AParcel_getDataPosition(in);
        if (psize >= 40) AParcel_setDataPosition(in, p0 + psize - 40);
        AParcel_readInt32(in, &w);
        AParcel_readInt32(in, &h);
        AParcel_readInt32(in, &lc);
        AParcel_readInt32(in, &fmt);
        if (w <= 0) w = 1080;
        if (h <= 0) h = 2400;
        int stride = (w + 63) & ~63;
        int bpp = (fmt == 22) ? 8 : 4;
        int bsz = stride * h * bpp;
        if (bsz <= 0) bsz = 1080 * 2400 * 4;
        int fd = (int)syscall(279 /* __NR_memfd_create */, "gralloc", 1 /* MFD_CLOEXEC */);
        if (fd >= 0) ftruncate(fd, bsz);
        dprintf(2, "  allocate w=%d h=%d fmt=%d stride=%d fd=%d\n", w, h, fmt, stride, fd);

        // Write AllocationResult parcelable
        int32_t res_start = AParcel_getDataPosition(out);
        AParcel_writeInt32(out, 1); // non-null AllocationResult
        int32_t res_size_pos = AParcel_getDataPosition(out);
        AParcel_writeInt32(out, 0); // placeholder size
        AParcel_writeInt32(out, stride);
        AParcel_writeInt32(out, cnt); // results array len = 1
        // NativeHandle parcelable
        AParcel_writeInt32(out, 1); // non-null NativeHandle
        int32_t nh_size_pos = AParcel_getDataPosition(out);
        AParcel_writeInt32(out, 0); // placeholder size
        AParcel_writeInt32(out, 1); // fds array len = 1
        AParcel_writeParcelFileDescriptor(out, fd);
        AParcel_writeInt32(out, 5); // ints array len = 5
        AParcel_writeInt32(out, w);
        AParcel_writeInt32(out, h);
        AParcel_writeInt32(out, fmt);
        AParcel_writeInt32(out, stride);
        AParcel_writeInt32(out, bsz);
        int32_t end_pos = AParcel_getDataPosition(out);
        AParcel_setDataPosition(out, nh_size_pos);
        AParcel_writeInt32(out, end_pos - nh_size_pos);
        AParcel_setDataPosition(out, res_size_pos);
        AParcel_writeInt32(out, end_pos - res_size_pos);
        AParcel_setDataPosition(out, end_pos);
        (void)res_start;
        if (fd >= 0) close(fd);
    } else {
        AParcel_writeInt32(out, 0);
    }
    return 0;
}

static void write_key_descriptor(AParcel *out) {
    int32_t sz_pos = AParcel_getDataPosition(out);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, 4);   // Domain::KEY_ID
    AParcel_writeInt64(out, 1);   // nspace / keyId
    AParcel_writeString(out, "k", 1);
    AParcel_writeInt32(out, -1);  // blob = null
    int32_t end_pos = AParcel_getDataPosition(out);
    AParcel_setDataPosition(out, sz_pos);
    AParcel_writeInt32(out, end_pos - sz_pos);
    AParcel_setDataPosition(out, end_pos);
}

static void write_key_param_i32(AParcel *out, int32_t tag, int32_t vtag, int32_t val) {
    AParcel_writeInt32(out, 1); // non-null KeyParameter
    int32_t sz_pos = AParcel_getDataPosition(out);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, tag);
    AParcel_writeInt32(out, 1); // non-null KeyParameterValue
    AParcel_writeInt32(out, vtag);
    AParcel_writeInt32(out, val);
    int32_t end_pos = AParcel_getDataPosition(out);
    AParcel_setDataPosition(out, sz_pos);
    AParcel_writeInt32(out, end_pos - sz_pos);
    AParcel_setDataPosition(out, end_pos);
}

static void write_key_param_bool(AParcel *out, int32_t tag, unsigned char val) {
    AParcel_writeInt32(out, 1); // non-null KeyParameter
    int32_t sz_pos = AParcel_getDataPosition(out);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, tag);
    AParcel_writeInt32(out, 1); // non-null KeyParameterValue
    AParcel_writeInt32(out, 10); // KeyParameterValue::boolValue
    AParcel_writeBool(out, val);
    int32_t end_pos = AParcel_getDataPosition(out);
    AParcel_setDataPosition(out, sz_pos);
    AParcel_writeInt32(out, end_pos - sz_pos);
    AParcel_setDataPosition(out, end_pos);
}

static void write_key_param_blob(AParcel *out, int32_t tag, const signed char *data, int32_t len) {
    AParcel_writeInt32(out, 1); // non-null KeyParameter
    int32_t sz_pos = AParcel_getDataPosition(out);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, tag);
    AParcel_writeInt32(out, 1); // non-null KeyParameterValue
    AParcel_writeInt32(out, 14); // KeyParameterValue::blob
    AParcel_writeByteArray(out, data, len);
    int32_t end_pos = AParcel_getDataPosition(out);
    AParcel_setDataPosition(out, sz_pos);
    AParcel_writeInt32(out, end_pos - sz_pos);
    AParcel_setDataPosition(out, end_pos);
}

static void write_auth_i32(AParcel *out, int32_t tag, int32_t vtag, int32_t val) {
    AParcel_writeInt32(out, 1); // non-null Authorization
    int32_t sz_pos = AParcel_getDataPosition(out);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, 1); // SecurityLevel::TRUSTED_ENVIRONMENT
    write_key_param_i32(out, tag, vtag, val);
    int32_t end_pos = AParcel_getDataPosition(out);
    AParcel_setDataPosition(out, sz_pos);
    AParcel_writeInt32(out, end_pos - sz_pos);
    AParcel_setDataPosition(out, end_pos);
}

static void write_auth_bool(AParcel *out, int32_t tag, unsigned char val) {
    AParcel_writeInt32(out, 1); // non-null Authorization
    int32_t sz_pos = AParcel_getDataPosition(out);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, 1); // SecurityLevel::TRUSTED_ENVIRONMENT
    write_key_param_bool(out, tag, val);
    int32_t end_pos = AParcel_getDataPosition(out);
    AParcel_setDataPosition(out, sz_pos);
    AParcel_writeInt32(out, end_pos - sz_pos);
    AParcel_setDataPosition(out, end_pos);
}

static void write_key_metadata(AParcel *out) {
    int32_t sz_pos = AParcel_getDataPosition(out);
    AParcel_writeInt32(out, 0);
    AParcel_writeInt32(out, 1);   // non-null KeyDescriptor
    write_key_descriptor(out);
    AParcel_writeInt32(out, 1);   // SecurityLevel::TRUSTED_ENVIRONMENT
    AParcel_writeInt32(out, 8);   // authorizations array len = 8
    write_auth_i32(out, 0x10000002, 1, 32);  // ALGORITHM = AES
    write_auth_i32(out, 0x30000003, 11, 256);// KEY_SIZE = 256
    write_auth_i32(out, 0x20000004, 2, 32);  // BLOCK_MODE = GCM
    write_auth_i32(out, 0x20000006, 3, 1);   // PADDING = NONE
    write_auth_i32(out, 0x20000001, 7, 0);   // PURPOSE = ENCRYPT
    write_auth_i32(out, 0x20000001, 7, 1);   // PURPOSE = DECRYPT
    write_auth_i32(out, 0x30000008, 11, 128);// MIN_MAC_LENGTH = 128
    write_auth_bool(out, 0x700001f7, 1);     // NO_AUTH_REQUIRED = true
    AParcel_writeInt32(out, -1);  // certificate = null
    AParcel_writeInt32(out, -1);  // certificateChain = null
    AParcel_writeInt64(out, 1000);// modificationTimeMs
    int32_t end_pos = AParcel_getDataPosition(out);
    AParcel_setDataPosition(out, sz_pos);
    AParcel_writeInt32(out, end_pos - sz_pos);
    AParcel_setDataPosition(out, end_pos);
}

typedef struct {
    char alias[128];
    unsigned char key[32];
    int key_len;
} StoredKey;

static StoredKey g_keys[16];
static int g_key_count = 0;

typedef struct {
    char *str;
    int32_t len;
} StrBuf;

static unsigned char str_buf_alloc(void *stringData, int32_t length, char **buffer) {
    StrBuf *sb = (StrBuf *)stringData;
    sb->str = (void *)0;
    sb->len = length;
    if (length < 0) { if (buffer) *buffer = (void *)0; return 1; }
    sb->str = (char *)malloc((unsigned long)length + 1);
    if (!sb->str) return 0;
    sb->str[0] = '\0';
    *buffer = sb->str;
    return 1;
}

static void read_key_descriptor_alias(const AParcel *in, char *out_alias, int out_sz) {
    out_alias[0] = '\0';
    int32_t kd_nn = 0, kd_sz = 0;
    AParcel_readInt32(in, &kd_nn);
    if (!kd_nn) return;
    int32_t kd_pos = AParcel_getDataPosition(in);
    AParcel_readInt32(in, &kd_sz);
    int32_t dom = 0;
    int64_t nsp = 0;
    StrBuf sb = {(void *)0, 0};
    AParcel_readInt32(in, &dom);
    AParcel_readInt64(in, &nsp);
    if (AParcel_readString(in, &sb, str_buf_alloc) == 0 && sb.str && sb.len > 0) {
        int n = (sb.len < out_sz - 1) ? sb.len : (out_sz - 1);
        memcpy(out_alias, sb.str, (unsigned long)n);
        out_alias[n] = '\0';
    }
    if (sb.str) free(sb.str);
    if (kd_sz >= 4) AParcel_setDataPosition(in, kd_pos + kd_sz);
}

static StoredKey *find_stored_key(const char *alias) {
    if (alias && alias[0]) {
        for (int i = g_key_count - 1; i >= 0; i--) {
            if (strcmp(g_keys[i].alias, alias) == 0) return &g_keys[i];
        }
    }
    return (g_key_count > 0) ? &g_keys[g_key_count - 1] : (void *)0;
}

typedef struct {
    int is_decrypt;
    int len;
    int aad_len;
    int iv_len;
    int key_len;
    unsigned char key[32];
    unsigned char iv[16];
    unsigned char aad[256];
    signed char buf[4096];
} KsOpState;

typedef struct {
    signed char *data;
    int32_t len;
} ByteBuf;

static unsigned char byte_buf_alloc(void *arrayData, int32_t length, signed char **outBuffer) {
    ByteBuf *bb = (ByteBuf *)arrayData;
    bb->data = (void *)0;
    bb->len = length;
    if (length < 0) {
        if (outBuffer) *outBuffer = (void *)0;
        return 1;
    }
    bb->data = (signed char *)malloc((unsigned long)(length > 0 ? length : 1));
    if (!bb->data) return 0;
    *outBuffer = bb->data;
    return 1;
}

static void ks_op_destroy(void *userData) {
    if (userData) free(userData);
}

static binder_status_t ks_op_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    KsOpState *st = (KsOpState *)AIBinder_getUserData(binder);
    dprintf(2, "ks_op code=%u dec=%d\n", code, st ? st->is_decrypt : -1);
    AParcel_writeInt32(out, 0);
    if (code == 16777215) {
        AParcel_writeInt32(out, 4);
    } else if (code == 1 /* updateAad */) {
        ByteBuf bb = {(void *)0, 0};
        if (AParcel_readByteArray(in, &bb, byte_buf_alloc) == 0 && bb.data && bb.len > 0 && st) {
            int avail = (int)sizeof(st->aad) - st->aad_len;
            int n = (bb.len < avail) ? bb.len : avail;
            if (n > 0) {
                memcpy(st->aad + st->aad_len, bb.data, (unsigned long)n);
                st->aad_len += n;
            }
        }
        if (bb.data) free(bb.data);
    } else if (code == 2 /* update */) {
        ByteBuf bb = {(void *)0, 0};
        if (AParcel_readByteArray(in, &bb, byte_buf_alloc) == 0 && bb.data && bb.len > 0 && st) {
            int avail = (int)sizeof(st->buf) - st->len - 32;
            int n = (bb.len < avail) ? bb.len : avail;
            if (n > 0) {
                memcpy(st->buf + st->len, bb.data, (unsigned long)n);
                st->len += n;
            }
        }
        if (bb.data) free(bb.data);
        AParcel_writeInt32(out, -1); // null byte[]
    } else if (code == 3 /* finish */) {
        ByteBuf bb = {(void *)0, 0};
        if (AParcel_readByteArray(in, &bb, byte_buf_alloc) == 0 && bb.data && bb.len > 0 && st) {
            int avail = (int)sizeof(st->buf) - st->len - 32;
            int n = (bb.len < avail) ? bb.len : avail;
            if (n > 0) {
                memcpy(st->buf + st->len, bb.data, (unsigned long)n);
                st->len += n;
            }
        }
        if (bb.data) free(bb.data);
        if (st && st->is_decrypt && st->key_len >= 16 && st->iv_len > 0 && st->len >= 16) {
            int ct_len = st->len - 16;
            unsigned char *tag = (unsigned char *)st->buf + ct_len;
            signed char pt[4096];
            int outl = 0, fl = 0, ok = 0;
            void *ctx = EVP_CIPHER_CTX_new();
            const void *ciph = (st->key_len == 16) ? EVP_aes_128_gcm() : EVP_aes_256_gcm();
            if (ctx) {
                if (EVP_DecryptInit_ex(ctx, ciph, (void *)0, (void *)0, (void *)0) == 1 &&
                    EVP_CIPHER_CTX_ctrl(ctx, 0x9 /* EVP_CTRL_GCM_SET_IVLEN */, st->iv_len, (void *)0) == 1 &&
                    EVP_DecryptInit_ex(ctx, (void *)0, (void *)0, st->key, st->iv) == 1) {
                    int dummy = 0;
                    if (st->aad_len > 0) {
                        EVP_DecryptUpdate(ctx, (void *)0, &dummy, st->aad, st->aad_len);
                    }
                    if (EVP_DecryptUpdate(ctx, (unsigned char *)pt, &outl, (unsigned char *)st->buf, ct_len) == 1 &&
                        EVP_CIPHER_CTX_ctrl(ctx, 0x11 /* EVP_CTRL_GCM_SET_TAG */, 16, tag) == 1 &&
                        EVP_DecryptFinal_ex(ctx, (unsigned char *)pt + outl, &fl) == 1) {
                        ok = 1;
                    }
                }
                EVP_CIPHER_CTX_free(ctx);
            }
            dprintf(2, "  ks_op AES-GCM DECRYPT key=%d iv=%d aad=%d ct=%d -> ok=%d pt=%d\n",
                    st->key_len, st->iv_len, st->aad_len, ct_len, ok, outl + fl);
            if (ok) {
                AParcel_writeByteArray(out, pt, outl + fl);
            } else {
                AParcel_writeByteArray(out, st->buf, ct_len);
            }
        } else if (st && st->is_decrypt) {
            int out_len = (st->len >= 16) ? (st->len - 16) : st->len;
            dprintf(2, "  ks_op finish DECRYPT fallback in=%d -> out=%d\n", st->len, out_len);
            AParcel_writeByteArray(out, st->buf, out_len);
        } else if (st) {
            memset(st->buf + st->len, 0x5a, 16);
            int out_len = st->len + 16;
            dprintf(2, "  ks_op finish ENCRYPT in=%d -> out=%d\n", st->len, out_len);
            AParcel_writeByteArray(out, st->buf, out_len);
        } else {
            AParcel_writeInt32(out, -1);
        }
    }
    return 0;
}

static binder_status_t ks_sec_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder;
    dprintf(2, "ks_sec code=%u\n", code);
    AParcel_writeInt32(out, 0);
    if (code == 16777215) {
        AParcel_writeInt32(out, 4);
    } else if (code == 1 /* createOperation */) {
        char alias[128];
        read_key_descriptor_alias(in, alias, (int)sizeof(alias));
        int is_decrypt = 0;
        unsigned char iv[16];
        int iv_len = 0;
        memset(iv, 0, sizeof(iv));
        int32_t np = 0;
        if (AParcel_readInt32(in, &np) == 0 && np > 0 && np < 64) {
            for (int32_t i = 0; i < np; i++) {
                int32_t p_nn = 0, p_sz = 0;
                AParcel_readInt32(in, &p_nn);
                if (!p_nn) continue;
                int32_t p_pos = AParcel_getDataPosition(in);
                AParcel_readInt32(in, &p_sz);
                int32_t tag = 0, v_nn = 0, vtag = 0, val = 0;
                AParcel_readInt32(in, &tag);
                AParcel_readInt32(in, &v_nn);
                if (v_nn) {
                    AParcel_readInt32(in, &vtag);
                    if (tag == 0x20000001 /* PURPOSE */ && vtag == 7) {
                        AParcel_readInt32(in, &val);
                        if (val == 1 /* DECRYPT */) is_decrypt = 1;
                    } else if ((uint32_t)tag == 0x900003e9u /* Tag::NONCE */ && vtag == 14) {
                        ByteBuf nbb = {(void *)0, 0};
                        if (AParcel_readByteArray(in, &nbb, byte_buf_alloc) == 0 && nbb.data && nbb.len > 0) {
                            iv_len = (nbb.len <= 16) ? nbb.len : 16;
                            memcpy(iv, nbb.data, (unsigned long)iv_len);
                        }
                        if (nbb.data) free(nbb.data);
                    }
                }
                if (p_sz >= 4) AParcel_setDataPosition(in, p_pos + p_sz);
            }
        }
        StoredKey *sk = find_stored_key(alias);
        dprintf(2, "  createOperation alias='%s' is_decrypt=%d iv_len=%d key_len=%d\n",
                alias, is_decrypt, iv_len, sk ? sk->key_len : 0);
        KsOpState *st = (KsOpState *)malloc(sizeof(KsOpState));
        if (st) {
            memset(st, 0, sizeof(*st));
            st->is_decrypt = is_decrypt;
            st->iv_len = iv_len;
            if (iv_len > 0) memcpy(st->iv, iv, (unsigned long)iv_len);
            if (sk && sk->key_len > 0) {
                st->key_len = sk->key_len;
                memcpy(st->key, sk->key, (unsigned long)sk->key_len);
            }
        }
        AParcel_writeInt32(out, 1); // non-null CreateOperationResponse
        int32_t sz_pos = AParcel_getDataPosition(out);
        AParcel_writeInt32(out, 0);
        AIBinder *op = AIBinder_new(g_ks_op_cls, st);
        AParcel_writeStrongBinder(out, op);
        AParcel_writeInt32(out, 0);  // operationChallenge = null
        if (!is_decrypt) {
            static const signed char iv12[12] = {1,2,3,4,5,6,7,8,9,10,11,12};
            AParcel_writeInt32(out, 1); // non-null KeyParameters
            int32_t kp_pos = AParcel_getDataPosition(out);
            AParcel_writeInt32(out, 0);
            AParcel_writeInt32(out, 1); // keyParameter array len = 1
            write_key_param_blob(out, (int32_t)0x900003e9u /* Tag::NONCE */, iv12, 12);
            int32_t kp_end = AParcel_getDataPosition(out);
            AParcel_setDataPosition(out, kp_pos);
            AParcel_writeInt32(out, kp_end - kp_pos);
            AParcel_setDataPosition(out, kp_end);
        } else {
            AParcel_writeInt32(out, 0);  // parameters = null
        }
        AParcel_writeInt32(out, -1); // upgradedBlob = null
        int32_t end_pos = AParcel_getDataPosition(out);
        AParcel_setDataPosition(out, sz_pos);
        AParcel_writeInt32(out, end_pos - sz_pos);
        AParcel_setDataPosition(out, end_pos);
    } else if (code == 3 /* importKey */) {
        char alias[128], dummy_att[16];
        read_key_descriptor_alias(in, alias, (int)sizeof(alias));
        read_key_descriptor_alias(in, dummy_att, (int)sizeof(dummy_att));
        int32_t np = 0;
        if (AParcel_readInt32(in, &np) == 0 && np > 0 && np < 64) {
            for (int32_t i = 0; i < np; i++) {
                int32_t p_nn = 0, p_sz = 0;
                AParcel_readInt32(in, &p_nn);
                if (!p_nn) continue;
                int32_t p_pos = AParcel_getDataPosition(in);
                AParcel_readInt32(in, &p_sz);
                if (p_sz >= 4) AParcel_setDataPosition(in, p_pos + p_sz);
            }
        }
        int32_t flags = 0;
        AParcel_readInt32(in, &flags);
        ByteBuf kbb = {(void *)0, 0};
        if (AParcel_readByteArray(in, &kbb, byte_buf_alloc) == 0 && kbb.data && kbb.len > 0 && kbb.len <= 32) {
            StoredKey *slot = &g_keys[g_key_count < 16 ? g_key_count++ : 15];
            memset(slot, 0, sizeof(*slot));
            memcpy(slot->alias, alias, sizeof(slot->alias));
            memcpy(slot->key, kbb.data, (unsigned long)kbb.len);
            slot->key_len = kbb.len;
            dprintf(2, "  importKey alias='%s' key_len=%d\n", slot->alias, slot->key_len);
        }
        if (kbb.data) free(kbb.data);
        AParcel_writeInt32(out, 1); // non-null KeyMetadata
        write_key_metadata(out);
    } else if (code == 2 /* generateKey */ || code == 4 /* importWrappedKey */) {
        AParcel_writeInt32(out, 1); // non-null KeyMetadata
        write_key_metadata(out);
    }
    return 0;
}

static binder_status_t ks_transact(AIBinder *binder, transaction_code_t code, const AParcel *in, AParcel *out) {
    (void)binder; (void)in;
    dprintf(2, "ks code=%u\n", code);
    AParcel_writeInt32(out, 0);
    if (code == 16777215) {
        AParcel_writeInt32(out, 4);
    } else if (code == 1 /* getSecurityLevel */) {
        AIBinder *sec = AIBinder_new(g_ks_sec_cls, (void *)0);
        AParcel_writeStrongBinder(out, sec);
    } else if (code == 2 /* getKeyEntry */) {
        AParcel_writeInt32(out, 1); // non-null KeyEntryResponse
        int32_t sz_pos = AParcel_getDataPosition(out);
        AParcel_writeInt32(out, 0);
        AIBinder *sec = AIBinder_new(g_ks_sec_cls, (void *)0);
        AParcel_writeStrongBinder(out, sec);
        AParcel_writeInt32(out, 1); // non-null KeyMetadata
        write_key_metadata(out);
        int32_t end_pos = AParcel_getDataPosition(out);
        AParcel_setDataPosition(out, sz_pos);
        AParcel_writeInt32(out, end_pos - sz_pos);
        AParcel_setDataPosition(out, end_pos);
    } else if (code == 4 /* listEntries */ || code == 9 /* listEntriesBatched */) {
        AParcel_writeInt32(out, 0); // empty array
    } else if (code == 8 /* getNumberOfEntries */) {
        AParcel_writeInt32(out, 0);
    }
    return 0;
}

static uint32_t be32(uint32_t v) {
    return ((v & 0xffu) << 24) | ((v & 0xff00u) << 8) |
           ((v & 0xff0000u) >> 8) | ((v & 0xff000000u) >> 24);
}

static uint16_t be16(uint16_t v) {
    return (uint16_t)(((v & 0xffu) << 8) | ((v & 0xff00u) >> 8));
}

static int parse_ipv4_literal(const char *s, unsigned char out4[4]) {
    unsigned int a, b, c, d;
    const char *p = s;
    unsigned int *vals[4] = {&a, &b, &c, &d};
    for (int i = 0; i < 4; i++) {
        if (*p < '0' || *p > '9') return 0;
        unsigned int v = 0;
        while (*p >= '0' && *p <= '9') {
            v = v * 10u + (unsigned int)(*p - '0');
            if (v > 255u) return 0;
            p++;
        }
        *vals[i] = v;
        if (i < 3) {
            if (*p != '.') return 0;
            p++;
        }
    }
    if (*p != '\0') return 0;
    out4[0] = (unsigned char)a;
    out4[1] = (unsigned char)b;
    out4[2] = (unsigned char)c;
    out4[3] = (unsigned char)d;
    return 1;
}

static int dns_query_a(const char *host, unsigned char addrs[][4], int max_addrs) {
    unsigned char q[512];
    memset(q, 0, sizeof(q));
    q[0] = 0x12; q[1] = 0x34; // TXID
    q[2] = 0x01; q[3] = 0x00; // RD=1
    q[5] = 1;                 // QDCOUNT=1
    int pos = 12;
    const char *p = host;
    while (*p && pos < 400) {
        const char *dot = strchr(p, '.');
        int len = dot ? (int)(dot - p) : (int)strlen(p);
        if (len <= 0 || len > 63) return 0;
        q[pos++] = (unsigned char)len;
        memcpy(q + pos, p, (unsigned long)len);
        pos += len;
        if (!dot) break;
        p = dot + 1;
    }
    q[pos++] = 0;
    q[pos++] = 0; q[pos++] = 1; // QTYPE = A
    q[pos++] = 0; q[pos++] = 1; // QCLASS = IN

    int ufd = socket(2 /* AF_INET */, 2 /* SOCK_DGRAM */, 0);
    if (ufd < 0) return 0;
    struct { long tv_sec; long tv_usec; } tv = {2, 0};
    setsockopt(ufd, 1 /* SOL_SOCKET */, 20 /* SO_RCVTIMEO */, &tv, sizeof(tv));

    unsigned char saddr[16];
    memset(saddr, 0, sizeof(saddr));
    saddr[0] = 2; saddr[1] = 0; // AF_INET
    saddr[2] = 0; saddr[3] = 53; // port 53
    saddr[4] = 8; saddr[5] = 8; saddr[6] = 8; saddr[7] = 8; // 8.8.8.8
    if (connect(ufd, saddr, 16) < 0) { close(ufd); return 0; }
    if (send(ufd, q, (unsigned long)pos, 0) != pos) { close(ufd); return 0; }

    unsigned char r[1024];
    long rlen = recv(ufd, r, sizeof(r), 0);
    close(ufd);
    if (rlen < 12) return 0;

    int qd = (r[4] << 8) | r[5];
    int an = (r[6] << 8) | r[7];
    int rp = 12;
    for (int i = 0; i < qd && rp < rlen; i++) {
        while (rp < rlen) {
            unsigned char l = r[rp];
            if (l == 0) { rp++; break; }
            if ((l & 0xc0) == 0xc0) { rp += 2; break; }
            rp += 1 + l;
        }
        rp += 4;
    }
    int found = 0;
    for (int i = 0; i < an && rp + 10 < rlen && found < max_addrs; i++) {
        while (rp < rlen) {
            unsigned char l = r[rp];
            if (l == 0) { rp++; break; }
            if ((l & 0xc0) == 0xc0) { rp += 2; break; }
            rp += 1 + l;
        }
        if (rp + 10 > rlen) break;
        int typ = (r[rp] << 8) | r[rp + 1];
        int rdlen = (r[rp + 8] << 8) | r[rp + 9];
        rp += 10;
        if (rp + rdlen > rlen) break;
        if (typ == 1 /* A */ && rdlen == 4) {
            memcpy(addrs[found++], r + rp, 4);
        }
        rp += rdlen;
    }
    return found;
}

static void *dns_client_thread(void *arg) {
    int cfd = (int)(long)arg;
    char req[512];
    long n = recv(cfd, req, sizeof(req) - 1, 0);
    if (n > 0) {
        req[n] = '\0';
        dprintf(2, "dnsproxyd req: %s\n", req);
        char host[256], serv[64];
        int flags = 0, fam = 0, stype = 0, proto = 0;
        host[0] = '\0'; serv[0] = '\0';
        /* Format: "getaddrinfo <host> <serv> <flags> <fam> <stype> <proto> <netid>" */
        if (__builtin_strncmp(req, "getaddrinfo ", 12) == 0) {
            const char *p = req + 12;
            const char *sp = strchr(p, ' ');
            if (sp) {
                int hl = (int)(sp - p);
                if (hl > 0 && hl < (int)sizeof(host)) {
                    memcpy(host, p, (unsigned long)hl);
                    host[hl] = '\0';
                }
                p = sp + 1;
                sp = strchr(p, ' ');
                if (sp) {
                    int sl = (int)(sp - p);
                    if (sl > 0 && sl < (int)sizeof(serv)) {
                        memcpy(serv, p, (unsigned long)sl);
                        serv[sl] = '\0';
                    }
                    p = sp + 1;
                    flags = atoi(p);
                    sp = strchr(p, ' '); if (sp) { p = sp + 1; fam = atoi(p); }
                    sp = strchr(p, ' '); if (sp) { p = sp + 1; stype = atoi(p); }
                    sp = strchr(p, ' '); if (sp) { p = sp + 1; proto = atoi(p); }
                }
            }
            (void)flags; (void)fam;
            uint16_t port = 0;
            if (serv[0] && strcmp(serv, "^") != 0) port = (uint16_t)atoi(serv);
            if (stype == 0) stype = 1; // SOCK_STREAM
            if (proto == 0) proto = (stype == 2) ? 17 : 6;

            unsigned char ips[8][4];
            int nip = 0;
            if (strcmp(host, "localhost") == 0) {
                ips[0][0] = 127; ips[0][1] = 0; ips[0][2] = 0; ips[0][3] = 1;
                nip = 1;
            } else if (parse_ipv4_literal(host, ips[0])) {
                nip = 1;
            } else if (host[0] && strcmp(host, "^") != 0) {
                nip = dns_query_a(host, ips, 8);
            }

            unsigned char outbuf[1024];
            int o = 0;
            memcpy(outbuf + o, "222\0", 4); o += 4;
            for (int i = 0; i < nip; i++) {
                uint32_t one = be32(1);
                uint32_t f_be = be32(0);
                uint32_t af_be = be32(2 /* AF_INET */);
                uint32_t st_be = be32((uint32_t)stype);
                uint32_t pr_be = be32((uint32_t)proto);
                uint32_t alen_be = be32(16);
                uint32_t z = 0;
                unsigned char sa[16];
                memset(sa, 0, sizeof(sa));
                sa[0] = 2; sa[1] = 0; // AF_INET
                uint16_t p_be = be16(port);
                memcpy(sa + 2, &p_be, 2);
                memcpy(sa + 4, ips[i], 4);
                memcpy(outbuf + o, &one, 4); o += 4;
                memcpy(outbuf + o, &f_be, 4); o += 4;
                memcpy(outbuf + o, &af_be, 4); o += 4;
                memcpy(outbuf + o, &st_be, 4); o += 4;
                memcpy(outbuf + o, &pr_be, 4); o += 4;
                memcpy(outbuf + o, &alen_be, 4); o += 4;
                memcpy(outbuf + o, sa, 16); o += 16;
                memcpy(outbuf + o, &z, 4); o += 4;
            }
            uint32_t zero = 0;
            memcpy(outbuf + o, &zero, 4); o += 4;
            send(cfd, outbuf, (unsigned long)o, 0);
        } else if (__builtin_strncmp(req, "gethostbyname ", 14) == 0) {
            /* Format: "gethostbyname <netid> <host> <af>" */
            const char *p = req + 14;
            const char *sp = strchr(p, ' ');
            if (sp) {
                p = sp + 1;
                sp = strchr(p, ' ');
                int hl = sp ? (int)(sp - p) : (int)__builtin_strlen(p);
                if (hl > 0 && hl < (int)sizeof(host)) {
                    memcpy(host, p, (unsigned long)hl);
                    host[hl] = '\0';
                }
            }
            unsigned char ips[8][4];
            int nip = 0;
            if (strcmp(host, "localhost") == 0) {
                ips[0][0] = 127; ips[0][1] = 0; ips[0][2] = 0; ips[0][3] = 1;
                nip = 1;
            } else if (parse_ipv4_literal(host, ips[0])) {
                nip = 1;
            } else if (host[0]) {
                nip = dns_query_a(host, ips, 8);
            }
            unsigned char outbuf[1024];
            int o = 0;
            if (nip > 0) {
                memcpy(outbuf + o, "222\0", 4); o += 4;
                uint32_t hlen = (uint32_t)__builtin_strlen(host) + 1;
                uint32_t hlen_be = be32(hlen);
                memcpy(outbuf + o, &hlen_be, 4); o += 4;
                memcpy(outbuf + o, host, hlen); o += (int)hlen;
                uint32_t zero = 0, af_be = be32(2), alen_be = be32(4), cnt_be = be32((uint32_t)nip);
                memcpy(outbuf + o, &zero, 4); o += 4; // 0 aliases
                memcpy(outbuf + o, &af_be, 4); o += 4;
                memcpy(outbuf + o, &alen_be, 4); o += 4;
                memcpy(outbuf + o, &cnt_be, 4); o += 4;
                for (int i = 0; i < nip; i++) {
                    memcpy(outbuf + o, &alen_be, 4); o += 4;
                    memcpy(outbuf + o, ips[i], 4); o += 4;
                }
            } else {
                memcpy(outbuf + o, "401\0", 4); o += 4;
            }
            send(cfd, outbuf, (unsigned long)o, 0);
        }
    }
    close(cfd);
    return (void *)0;
}

static void *dnsproxyd_thread(void *arg) {
    (void)arg;
    int sfd = socket(1 /* AF_UNIX */, 1 /* SOCK_STREAM */, 0);
    if (sfd < 0) return (void *)0;
    struct { unsigned short fam; char path[108]; } addr;
    memset(&addr, 0, sizeof(addr));
    addr.fam = 1;
    memcpy(addr.path, "/dev/socket/dnsproxyd", 22);
    unlink("/dev/socket/dnsproxyd");
    if (bind(sfd, &addr, sizeof(addr)) == 0 && listen(sfd, 32) == 0) {
        chmod("/dev/socket/dnsproxyd", 0666);
        dprintf(2, "a15_stubs: dnsproxyd listening on /dev/socket/dnsproxyd\n");
        while (1) {
            int cfd = accept(sfd, (void *)0, (void *)0);
            if (cfd >= 0) {
                unsigned long tid = 0;
                if (pthread_create(&tid, (void *)0, dns_client_thread, (void *)(long)cfd) == 0) {
                    pthread_detach(tid);
                } else {
                    close(cfd);
                }
            }
        }
    }
    close(sfd);
    return (void *)0;
}

int main(void) {
    init_frame_seq();
    {
        unsigned long dtid = 0;
        pthread_create(&dtid, (void *)0, dnsproxyd_thread, (void *)0);
    }
    g_comp_client_cls = AIBinder_Class_define("android.hardware.graphics.composer3.IComposerClient", stub_create, stub_destroy, comp_client_transact);
    g_cb_cls = AIBinder_Class_define("android.hardware.graphics.composer3.IComposerCallback", stub_create, stub_destroy, generic_ok_transact);
    g_health_cb_cls = AIBinder_Class_define("android.hardware.health.IHealthInfoCallback", stub_create, stub_destroy, generic_ok_transact);
    AIBinder_Class *apex_cls = AIBinder_Class_define("android.apex.IApexService", stub_create, stub_destroy, apex_transact);
    AServiceManager_addService(AIBinder_new(apex_cls, (void *)0), "apexservice");

    AIBinder_Class *inst_cls = AIBinder_Class_define("android.os.IInstalld", stub_create, stub_destroy, installd_transact);
    AServiceManager_addService(AIBinder_new(inst_cls, (void *)0), "installd");

    AIBinder_Class *susp_cls = AIBinder_Class_define("android.system.suspend.ISystemSuspend", stub_create, stub_destroy, generic_ok_transact);
    AServiceManager_addService(AIBinder_new(susp_cls, (void *)0), "android.system.suspend.ISystemSuspend/default");

    AIBinder_Class *sc_cls = AIBinder_Class_define("android.system.suspend.ISuspendControlService", stub_create, stub_destroy, generic_ok_transact);
    AServiceManager_addService(AIBinder_new(sc_cls, (void *)0), "suspend_control");

    AIBinder_Class *comp_cls = AIBinder_Class_define("android.hardware.graphics.composer3.IComposer", stub_create, stub_destroy, comp_transact);
    AServiceManager_addService(AIBinder_new(comp_cls, (void *)0), "android.hardware.graphics.composer3.IComposer/default");

    /* Use real QTI allocator@4.0 + mapper@4.0 for Adreno 619 GPU rendering */
    (void)alloc_transact;

    AIBinder_Class *health_cls = AIBinder_Class_define("android.hardware.health.IHealth", stub_create, stub_destroy, health_transact);
    AServiceManager_addService(AIBinder_new(health_cls, (void *)0), "android.hardware.health.IHealth/default");

    AIBinder_Class *vold_cls = AIBinder_Class_define("android.os.IVold", stub_create, stub_destroy, vold_transact);
    AServiceManager_addService(AIBinder_new(vold_cls, (void *)0), "vold");

    AIBinder_Class *stor_cls = AIBinder_Class_define("android.os.IStoraged", stub_create, stub_destroy, generic_ok_transact);
    AServiceManager_addService(AIBinder_new(stor_cls, (void *)0), "storaged");

    g_oem_netd_cls = AIBinder_Class_define("com.android.internal.net.IOemNetd", stub_create, stub_destroy, generic_ok_transact);
    AIBinder_Class *netd_cls = AIBinder_Class_define("android.net.INetd", stub_create, stub_destroy, netd_transact);
    AServiceManager_addService(AIBinder_new(netd_cls, (void *)0), "netd");

    AIBinder_Class *dns_cls = AIBinder_Class_define("android.net.IDnsResolver", stub_create, stub_destroy, generic_ok_transact);
    AServiceManager_addService(AIBinder_new(dns_cls, (void *)0), "dnsresolver");

    AIBinder_Class *ap_cls = AIBinder_Class_define("android.media.IAudioPolicyService", stub_create, stub_destroy, audio_policy_transact);
    AServiceManager_addService(AIBinder_new(ap_cls, (void *)0), "media.audio_policy");

    AIBinder_Class *af_cls = AIBinder_Class_define("android.media.IAudioFlingerService", stub_create, stub_destroy, audio_flinger_transact);
    AServiceManager_addService(AIBinder_new(af_cls, (void *)0), "media.audio_flinger");

    AIBinder_Class *gk_cls = AIBinder_Class_define("android.service.gatekeeper.IGateKeeperService", stub_create, stub_destroy, generic_ok_transact);
    AServiceManager_addService(AIBinder_new(gk_cls, (void *)0), "android.service.gatekeeper.IGateKeeperService");

    g_ks_op_cls = AIBinder_Class_define("android.system.keystore2.IKeystoreOperation", stub_create, ks_op_destroy, ks_op_transact);
    g_ks_sec_cls = AIBinder_Class_define("android.system.keystore2.IKeystoreSecurityLevel", stub_create, stub_destroy, ks_sec_transact);
    AIBinder_Class *ks_cls = AIBinder_Class_define("android.system.keystore2.IKeystoreService", stub_create, stub_destroy, ks_transact);
    AServiceManager_addService(AIBinder_new(ks_cls, (void *)0), "android.system.keystore2.IKeystoreService/default");

    AIBinder_Class *ks_auth_cls = AIBinder_Class_define("android.security.authorization.IKeystoreAuthorization", stub_create, stub_destroy, generic_ok_transact);
    AServiceManager_addService(AIBinder_new(ks_auth_cls, (void *)0), "android.security.authorization");

    AIBinder_Class *ks_leg_cls = AIBinder_Class_define("android.security.legacykeystore.ILegacyKeystore", stub_create, stub_destroy, generic_ok_transact);
    AServiceManager_addService(AIBinder_new(ks_leg_cls, (void *)0), "android.security.legacykeystore");

    AIBinder_Class *ks_maint_cls = AIBinder_Class_define("android.security.maintenance.IKeystoreMaintenance", stub_create, stub_destroy, generic_ok_transact);
    AServiceManager_addService(AIBinder_new(ks_maint_cls, (void *)0), "android.security.maintenance");

    AIBinder_Class *fp_cls = AIBinder_Class_define("android.hardware.fingerprint.IFingerprintService", stub_create, stub_destroy, generic_ok_transact);
    AServiceManager_addService(AIBinder_new(fp_cls, (void *)0), "fingerprint");

    puts("a15_stubs: registered all stubs + keystore2 + maintenance + fingerprint");
    ABinderProcess_startThreadPool();
    ABinderProcess_joinThreadPool();
    return 0;
}

void _start(void) {
    _exit(main());
}
