#include <stdarg.h>
extern int vfprintf(void *stream, const char *fmt, va_list ap);
extern int fprintf(void *stream, const char *fmt, ...);
extern void *stderr;
extern void *fopen(const char *path, const char *mode);
extern int fclose(void *fp);
extern void *freopen(const char *path, const char *mode, void *stream);
extern int strcmp(const char *a, const char *b);
extern char *strcpy(char *dst, const char *src);
extern unsigned long strlen(const char *s);
extern void abort(void);
extern void *fopen(const char *path, const char *mode);
extern int fclose(void *fp);
extern void *freopen(const char *path, const char *mode, void *stream);
extern char *fgets(char *s, int size, void *fp);
extern void *malloc(unsigned long size);
extern char *strdup(const char *s);
extern char *strchr(const char *s, int c);
extern int strncmp(const char *a, const char *b, unsigned long n);
extern char *strstr(const char *h, const char *n);
extern void *memset(void *s, int c, unsigned long n);
extern void *memcpy(void *d, const void *s, unsigned long n);
extern int open(const char *p, int flags, ...);
extern int close(int fd);
extern long read(int fd, void *buf, unsigned long count);
extern long write(int fd, const void *buf, unsigned long count);
extern long lseek(int fd, long offset, int whence);
extern int sprintf(char *str, const char *fmt, ...);
extern int ftruncate(int fd, long length);
extern int getpid(void);
extern void *mmap(void *addr, unsigned long len, int prot, int flags, int fd, long off);

typedef struct {
    const char *dli_fname;
    void *dli_fbase;
    const char *dli_sname;
    void *dli_saddr;
} Dl_info;
extern int dladdr(const void *addr, Dl_info *info);
extern void *dlsym(void *handle, const char *symbol);
#define RTLD_NEXT ((void *)-1)

static void log_v(int prio, const char *tag, const char *fmt, va_list ap) {
    void *fp = fopen("/tmp/a15.log", "a");
    void *out = fp ? fp : stderr;
    fprintf(out, "[%d/%s] ", prio, tag ? tag : "");
    vfprintf(out, fmt, ap);
    fprintf(out, "\n");
    if (fp) fclose(fp);
}

int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    log_v(prio, tag, fmt, ap);
    va_end(ap);
    return 0;
}

int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap) {
    log_v(prio, tag, fmt, ap);
    return 0;
}

int __android_log_write(int prio, const char *tag, const char *text) {
    void *fp = fopen("/tmp/a15.log", "a");
    void *out = fp ? fp : stderr;
    fprintf(out, "[%d/%s] %s\n", prio, tag ? tag : "", text ? text : "");
    if (fp) fclose(fp);
    return 0;
}

int __android_log_buf_write(int bufID, int prio, const char *tag, const char *text) {
    (void)bufID;
    return __android_log_write(prio, tag, text);
}

int __android_log_buf_print(int bufID, int prio, const char *tag, const char *fmt, ...) {
    (void)bufID;
    va_list ap;
    va_start(ap, fmt);
    log_v(prio, tag, fmt, ap);
    va_end(ap);
    return 0;
}

void android_set_abort_message(const char *msg) {
    void *fp = fopen("/tmp/a15.log", "a");
    void *out = fp ? fp : stderr;
    fprintf(out, "[ABORT] %s\n", msg ? msg : "");
    if (fp) fclose(fp);
}

int selinux_status_open(int fallback) { (void)fallback; return 0; }
int selinux_status_updated(void) { return 0; }
int selinux_check_access(const char *scon, const char *tcon, const char *tclass, const char *perm, void *aux) {
    (void)scon; (void)tcon; (void)tclass; (void)perm; (void)aux;
    return 0;
}
int is_selinux_enabled(void) { return 0; }
static int g_in_sys = 0;
int setcon(const char *ctx) { (void)ctx; return 0; }
int selinux_android_setcon(const char *ctx) {
    (void)ctx;
    g_in_sys = 1;
    return 0;
}
int selinux_android_setcontext(unsigned int uid, int isSystemServer, const char *seinfo, const char *name) {
    (void)uid; (void)isSystemServer; (void)seinfo; (void)name;
    return 0;
}
int selinux_android_restorecon(const char *file, unsigned int flags) { (void)file; (void)flags; return 0; }
int selinux_android_restorecon_pkgdir(const char *pkgdir, const char *seinfo, unsigned int uid, unsigned int flags) {
    (void)pkgdir; (void)seinfo; (void)uid; (void)flags;
    return 0;
}
int lsetfilecon(const char *path, const char *con) { (void)path; (void)con; return 0; }
int lgetfilecon(const char *path, char **con) { (void)path; if (con) *con = strdup("u:object_r:system_data_file:s0"); return 30; }

static unsigned int g_uid = 0;
static unsigned int g_gid = 0;
static unsigned int *g_uid_map = (void *)0;
#define UID_MAP_SLOTS 65536

static unsigned int *get_uid_map(void) {
    if (g_uid_map) return g_uid_map;
    int fd = open("/tmp/a15_uids.bin", 0102 /* O_RDWR|O_CREAT */, 0666);
    if (fd < 0) return (void *)0;
    ftruncate(fd, UID_MAP_SLOTS * 4);
    void *m = mmap((void *)0, UID_MAP_SLOTS * 4, 3 /* PROT_READ|PROT_WRITE */, 1 /* MAP_SHARED */, fd, 0);
    close(fd);
    if (m && m != (void *)-1) g_uid_map = (unsigned int *)m;
    return g_uid_map;
}

static void record_my_uid(unsigned int uid) {
    unsigned int *m = get_uid_map();
    int pid = getpid();
    if (m && pid > 0 && pid < UID_MAP_SLOTS) {
        m[pid] = uid + 1; /* 0 means unset, uid+1 stores uid */
    }
}

static unsigned int lookup_pid_uid(int pid) {
    unsigned int *m = get_uid_map();
    if (m && pid > 0 && pid < UID_MAP_SLOTS) {
        unsigned int v = m[pid];
        if (v != 0) return v - 1;
    }
    return 0xffffffffu;
}

unsigned int getuid(void) { return g_uid; }
unsigned int geteuid(void) { return g_uid; }
unsigned int getgid(void) { return g_gid; }
unsigned int getegid(void) { return g_gid; }

int setuid(unsigned int uid) { g_uid = uid; record_my_uid(uid); return 0; }
int setgid(unsigned int gid) { g_gid = gid; return 0; }
int setreuid(unsigned int ruid, unsigned int euid) {
    (void)ruid;
    if (euid != 0xffffffffu) { g_uid = euid; record_my_uid(euid); }
    return 0;
}
int setregid(unsigned int rgid, unsigned int egid) {
    (void)rgid;
    if (egid != 0xffffffffu) g_gid = egid;
    return 0;
}
int setresuid(unsigned int ruid, unsigned int euid, unsigned int suid) {
    (void)ruid; (void)suid;
    if (euid != 0xffffffffu) { g_uid = euid; record_my_uid(euid); }
    return 0;
}
int setresgid(unsigned int rgid, unsigned int egid, unsigned int sgid) {
    (void)rgid; (void)sgid;
    if (egid != 0xffffffffu) g_gid = egid;
    return 0;
}
int setgroups(unsigned long size, const unsigned int *list) { (void)size; (void)list; return 0; }

int timerfd_create(int clockid, int flags) {
    if (clockid == 8 /* CLOCK_REALTIME_ALARM */) clockid = 0 /* CLOCK_REALTIME */;
    else if (clockid == 9 /* CLOCK_BOOTTIME_ALARM */) clockid = 7 /* CLOCK_BOOTTIME */;
    typedef int (*tfd_fn)(int, int);
    static tfd_fn real_tfd = (void *)0;
    if (!real_tfd) real_tfd = (tfd_fn)dlsym(RTLD_NEXT, "timerfd_create");
    return real_tfd ? real_tfd(clockid, flags) : -1;
}

int ioctl(int fd, int request, ...) {
    va_list ap;
    va_start(ap, request);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    typedef int (*ioctl_fn)(int, int, void *);
    static ioctl_fn real_ioctl = (void *)0;
    if (!real_ioctl) real_ioctl = (ioctl_fn)dlsym(RTLD_NEXT, "ioctl");
    int r = real_ioctl ? real_ioctl(fd, request, arg) : -1;
    if (r == 0 && (unsigned int)request == 0xc0306201u /* BINDER_WRITE_READ */ && arg) {
        unsigned long long *bwr = (unsigned long long *)arg;
        unsigned long long read_consumed = bwr[4];
        unsigned char *rbuf = (unsigned char *)bwr[5];
        if (rbuf && read_consumed >= 4) {
            unsigned long long off = 0;
            while (off + 4 <= read_consumed) {
                unsigned int cmd = *(unsigned int *)(rbuf + off);
                unsigned int sz = (cmd >> 16) & 0x3fffu;
                off += 4;
                if (off + sz > read_consumed) break;
                if ((cmd == 0x80407202u /* BR_TRANSACTION */ ||
                     cmd == 0x80487212u /* BR_TRANSACTION_SEC_CTX */) && sz >= 32) {
                    int spid = *(int *)(rbuf + off + 24);
                    unsigned int muid = lookup_pid_uid(spid);
                    if (muid != 0xffffffffu) {
                        *(unsigned int *)(rbuf + off + 28) = muid;
                    }
                }
                off += sz;
            }
        }
    }
    return r;
}

int socket(int domain, int type, int protocol) {
    if (domain == 15 /* AF_KEY / PF_KEY for synchronizeKernelRCU */) {
        return open("/dev/null", 2);
    }
    typedef int (*sock_fn)(int, int, int);
    static sock_fn real_sock = (void *)0;
    if (!real_sock) real_sock = (sock_fn)dlsym(RTLD_NEXT, "socket");
    return real_sock ? real_sock(domain, type, protocol) : -1;
}

int getsockopt(int sockfd, int level, int optname, void *optval, unsigned int *optlen) {
    typedef int (*gso_fn)(int, int, int, void *, unsigned int *);
    static gso_fn real_gso = (void *)0;
    if (!real_gso) real_gso = (gso_fn)dlsym(RTLD_NEXT, "getsockopt");
    int r = real_gso ? real_gso(sockfd, level, optname, optval, optlen) : -1;
    if (r == 0 && level == 1 /* SOL_SOCKET */ && optname == 17 /* SO_PEERCRED */ &&
        optval && optlen && *optlen >= 12) {
        unsigned int *ucred = (unsigned int *)optval;
        if (ucred[1] == 0) {
            unsigned int muid = lookup_pid_uid((int)ucred[0]);
            if (muid != 0xffffffffu) {
                ucred[1] = muid;
                ucred[2] = muid;
            } else if (g_uid == 0) {
                ucred[1] = 1000;
                ucred[2] = 1000;
            }
        }
    }
    return r;
}

int mount(const char *src, const char *tgt, const char *fstype, unsigned long flags, const void *data) {
    typedef int (*mount_fn)(const char *, const char *, const char *, unsigned long, const void *);
    static mount_fn real_mount = (void *)0;
    if (!real_mount) real_mount = (mount_fn)dlsym(RTLD_NEXT, "mount");
    int r = real_mount ? real_mount(src, tgt, fstype, flags, data) : -1;
    if (r < 0 && tgt && strcmp(tgt, "/") == 0) return 0;
    return r;
}

extern int *__errno(void);
int chown(const char *path, unsigned int owner, unsigned int group) { (void)path; (void)owner; (void)group; return 0; }

static int is_ro_partition(const char *p) {
    if (!p) return 0;
    return strncmp(p, "/system/", 8) == 0 || strncmp(p, "/system_ext/", 12) == 0 ||
           strncmp(p, "/product/", 9) == 0 || strncmp(p, "/vendor/", 8) == 0 ||
           strncmp(p, "/apex/", 6) == 0;
}

int access(const char *path, int mode) {
    if ((mode & 2 /* W_OK */) && is_ro_partition(path)) {
        *__errno() = 13 /* EACCES */;
        return -1;
    }
    typedef int (*acc_fn)(const char *, int);
    static acc_fn real_acc = (void *)0;
    if (!real_acc) real_acc = (acc_fn)dlsym(RTLD_NEXT, "access");
    return real_acc ? real_acc(path, mode) : -1;
}

int faccessat(int dirfd, const char *path, int mode, int flags) {
    if ((mode & 2 /* W_OK */) && is_ro_partition(path)) {
        *__errno() = 13 /* EACCES */;
        return -1;
    }
    typedef int (*facc_fn)(int, const char *, int, int);
    static facc_fn real_facc = (void *)0;
    if (!real_facc) real_facc = (facc_fn)dlsym(RTLD_NEXT, "faccessat");
    return real_facc ? real_facc(dirfd, path, mode, flags) : -1;
}
int fchown(int fd, unsigned int owner, unsigned int group) { (void)fd; (void)owner; (void)group; return 0; }
int lchown(const char *path, unsigned int owner, unsigned int group) { (void)path; (void)owner; (void)group; return 0; }
int fchownat(int dirfd, const char *path, unsigned int owner, unsigned int group, int flags) {
    (void)dirfd; (void)path; (void)owner; (void)group; (void)flags;
    return 0;
}

static int parse_proc_pid(const char *path, int *is_status) {
    if (!path || strncmp(path, "/proc/", 6) != 0) return -1;
    const char *p = path + 6;
    if (*p < '0' || *p > '9') return -1;
    int pid = 0;
    while (*p >= '0' && *p <= '9') {
        pid = pid * 10 + (*p - '0');
        p++;
    }
    if (*p == '\0') {
        if (is_status) *is_status = 0;
        return pid;
    }
    if (strcmp(p, "/status") == 0) {
        if (is_status) *is_status = 1;
        return pid;
    }
    return -1;
}

static int spoof_proc_status_fd(int real_fd, unsigned int muid) {
    if (real_fd < 0) return real_fd;
    char buf[4096];
    long n = read(real_fd, buf, sizeof(buf) - 1);
    close(real_fd);
    if (n <= 0) return -1;
    buf[n] = '\0';
    char out[4608];
    unsigned long o = 0;
    const char *line = buf;
    while (*line) {
        const char *nl = strchr(line, '\n');
        unsigned long llen = nl ? (unsigned long)(nl - line + 1) : strlen(line);
        if (strncmp(line, "Uid:\t", 5) == 0) {
            o += (unsigned long)sprintf(out + o, "Uid:\t%u\t%u\t%u\t%u\n", muid, muid, muid, muid);
        } else if (strncmp(line, "Gid:\t", 5) == 0) {
            o += (unsigned long)sprintf(out + o, "Gid:\t%u\t%u\t%u\t%u\n", muid, muid, muid, muid);
        } else if (o + llen < sizeof(out) - 1) {
            memcpy(out + o, line, llen);
            o += llen;
        }
        line += llen;
    }
    typedef long (*sc_fn)(long, long, long, long, long, long, long);
    static sc_fn real_sc2 = (void *)0;
    if (!real_sc2) real_sc2 = (sc_fn)dlsym(RTLD_NEXT, "syscall");
    int mfd = real_sc2 ? (int)real_sc2(279 /* __NR_memfd_create */, (long)"pstat", 0, 0, 0, 0, 0) : -1;
    if (mfd < 0) return -1;
    if (write(mfd, out, o) < 0) { close(mfd); return -1; }
    lseek(mfd, 0, 0 /* SEEK_SET */);
    return mfd;
}

static void maybe_grab_input(const char *path, int fd) {
    if (fd < 0 || !path) return;
    if (strcmp(path, "/dev/input/event2") == 0) {
        typedef int (*ioctl_fn)(int, int, void *);
        static ioctl_fn real_ioctl = (void *)0;
        if (!real_ioctl) real_ioctl = (ioctl_fn)dlsym(RTLD_NEXT, "ioctl");
        if (real_ioctl) {
            int gr = real_ioctl(fd, 0x40044590 /* EVIOCGRAB */, (void *)1);
            void *fp = fopen("/tmp/a15.log", "a");
            if (fp) {
                fprintf(fp, "[4/a15_input] opened %s fd=%d pid=%d EVIOCGRAB=%d\n", path, fd, getpid(), gr);
                fclose(fp);
            }
        }
    }
}

int open(const char *path, int flags, ...) {
    unsigned int mode = 0;
    if (flags & 0100 /* O_CREAT */) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, unsigned int);
        va_end(ap);
    }
    typedef int (*open_fn)(const char *, int, unsigned int);
    static open_fn real_open = (void *)0;
    if (!real_open) real_open = (open_fn)dlsym(RTLD_NEXT, "open");
    int fd = real_open ? real_open(path, flags, mode) : -1;
    maybe_grab_input(path, fd);
    int is_st = 0;
    int pid = (fd >= 0) ? parse_proc_pid(path, &is_st) : -1;
    if (pid > 0 && is_st) {
        unsigned int muid = lookup_pid_uid(pid);
        if (muid != 0xffffffffu) return spoof_proc_status_fd(fd, muid);
    }
    return fd;
}

int __open_2(const char *path, int flags) {
    return open(path, flags);
}

int openat(int dirfd, const char *path, int flags, ...) {
    unsigned int mode = 0;
    if (flags & 0100 /* O_CREAT */) {
        va_list ap;
        va_start(ap, flags);
        mode = va_arg(ap, unsigned int);
        va_end(ap);
    }
    typedef int (*openat_fn)(int, const char *, int, unsigned int);
    static openat_fn real_openat = (void *)0;
    if (!real_openat) real_openat = (openat_fn)dlsym(RTLD_NEXT, "openat");
    int fd = real_openat ? real_openat(dirfd, path, flags, mode) : -1;
    maybe_grab_input(path, fd);
    int is_st = 0;
    int pid = (fd >= 0) ? parse_proc_pid(path, &is_st) : -1;
    if (pid > 0 && is_st) {
        unsigned int muid = lookup_pid_uid(pid);
        if (muid != 0xffffffffu) return spoof_proc_status_fd(fd, muid);
    }
    return fd;
}

int __openat_2(int dirfd, const char *path, int flags) {
    return openat(dirfd, path, flags);
}

int stat(const char *path, void *st) {
    typedef int (*stat_fn)(const char *, void *);
    static stat_fn real_stat = (void *)0;
    if (!real_stat) real_stat = (stat_fn)dlsym(RTLD_NEXT, "stat");
    int r = real_stat ? real_stat(path, st) : -1;
    int is_st = 0;
    int pid = (r == 0 && st) ? parse_proc_pid(path, &is_st) : -1;
    if (pid > 0 && !is_st) {
        unsigned int muid = lookup_pid_uid(pid);
        if (muid != 0xffffffffu) {
            *(unsigned int *)((char *)st + 24) = muid;
            *(unsigned int *)((char *)st + 28) = muid;
        }
    }
    return r;
}

int fstatat(int dirfd, const char *path, void *st, int flags) {
    typedef int (*fstatat_fn)(int, const char *, void *, int);
    static fstatat_fn real_fstatat = (void *)0;
    if (!real_fstatat) real_fstatat = (fstatat_fn)dlsym(RTLD_NEXT, "fstatat");
    int r = real_fstatat ? real_fstatat(dirfd, path, st, flags) : -1;
    int is_st = 0;
    int pid = (r == 0 && st) ? parse_proc_pid(path, &is_st) : -1;
    if (pid > 0 && !is_st) {
        unsigned int muid = lookup_pid_uid(pid);
        if (muid != 0xffffffffu) {
            *(unsigned int *)((char *)st + 24) = muid;
            *(unsigned int *)((char *)st + 28) = muid;
        }
    }
    return r;
}

int lstat(const char *path, void *st) {
    if (path && (strncmp(path, "/sys/fs/bpf", 11) == 0 || strstr(path, "for-system")) && st) {
        memset(st, 0, 128);
        unsigned int mode = 0041777, uid = 0, gid = 0;
        if (strstr(path, "/prog_")) { mode = 0100440; gid = 1000; }
        else if (strstr(path, "/map_")) { mode = 0100660; gid = 1000; }
        else if (strstr(path, "for-system/clatd")) { mode = 0106755; uid = 1029; gid = 1029; }
        else if (strstr(path, "for-system")) { mode = 0040750; gid = 1000; }
        *(unsigned int *)((char *)st + 16) = mode;
        *(unsigned int *)((char *)st + 24) = uid;
        *(unsigned int *)((char *)st + 28) = gid;
        return 0;
    }
    typedef int (*lstat_fn)(const char *, void *);
    static lstat_fn real_lstat = (void *)0;
    if (!real_lstat) real_lstat = (lstat_fn)dlsym(RTLD_NEXT, "lstat");
    return real_lstat ? real_lstat(path, st) : -1;
}

long lgetxattr(const char *path, const char *name, void *value, unsigned long size) {
    if (path && (strncmp(path, "/sys/fs/bpf", 11) == 0 || strstr(path, "for-system"))) {
        const char *ctx = "u:object_r:fs_bpf:s0";
        if (strstr(path, "/net_shared")) ctx = "u:object_r:fs_bpf_net_shared:s0";
        else if (strstr(path, "/tethering")) ctx = "u:object_r:fs_bpf_tethering:s0";
        else if (strstr(path, "for-system/clatd")) ctx = "u:object_r:clatd_exec:s0";
        else if (strstr(path, "for-system")) ctx = "u:object_r:system_file:s0";
        unsigned long len = strlen(ctx) + 1;
        if (value && size >= len) memcpy(value, ctx, len);
        return (long)len;
    }
    typedef long (*lgx_fn)(const char *, const char *, void *, unsigned long);
    static lgx_fn real_lgx = (void *)0;
    if (!real_lgx) real_lgx = (lgx_fn)dlsym(RTLD_NEXT, "lgetxattr");
    return real_lgx ? real_lgx(path, name, value, size) : -1;
}

extern int *__errno(void);
static struct { int fd; int ks; int vs; int is_cfg; unsigned int cfg_val[4]; } g_bpf_maps[64];
static int g_bpf_cnt = 0;

long syscall(long number, long a1, long a2, long a3, long a4, long a5, long a6) {
    if (number == 280 /* __NR_bpf */) {
        if (a1 == 7 /* BPF_OBJ_GET */ && a2) {
            const char *p = *(const char **)a2;
            int fd = open("/dev/null", 2);
            if (fd >= 0 && p && g_bpf_cnt < 64) {
                int ks = 4, vs = 4, is_cfg = 0;
                if (strstr(p, "cookie_tag")) { ks = 8; vs = 8; }
                else if (strstr(p, "uid_owner")) { ks = 4; vs = 8; }
                else if (strstr(p, "uid_counterset") || strstr(p, "uid_permission")) { ks = 4; vs = 1; }
                else if (strstr(p, "app_uid_stats") || strstr(p, "iface_stats") || strstr(p, "data_saver")) { ks = 4; vs = (strstr(p, "data_saver") ? 1 : 32); }
                else if (strstr(p, "stats_map")) { ks = 16; vs = 32; }
                else if (strstr(p, "ingress_discard")) { ks = 16; vs = 8; }
                else if (strstr(p, "configuration_map")) { ks = 4; vs = 4; is_cfg = 1; }
                g_bpf_maps[g_bpf_cnt].fd = fd;
                g_bpf_maps[g_bpf_cnt].ks = ks;
                g_bpf_maps[g_bpf_cnt].vs = vs;
                g_bpf_maps[g_bpf_cnt].is_cfg = is_cfg;
                memset(g_bpf_maps[g_bpf_cnt].cfg_val, 0, sizeof(g_bpf_maps[g_bpf_cnt].cfg_val));
                g_bpf_cnt++;
            }
            return fd;
        }
        if (a1 == 15 /* BPF_OBJ_GET_INFO_BY_FD */ && a2) {
            int fd = *(int *)a2;
            void *info = (void *)(*(unsigned long long *)((char *)a2 + 8));
            int ks = 4, vs = 4, is_cfg = 0;
            for (int i = g_bpf_cnt - 1; i >= 0; i--) {
                if (g_bpf_maps[i].fd == fd) { ks = g_bpf_maps[i].ks; vs = g_bpf_maps[i].vs; is_cfg = g_bpf_maps[i].is_cfg; break; }
            }
            if (info) {
                *(unsigned int *)((char *)info + 0) = is_cfg ? 2 : 1; /* ARRAY vs HASH */
                *(unsigned int *)((char *)info + 4) = (unsigned int)fd;
                *(unsigned int *)((char *)info + 8) = (unsigned int)ks;
                *(unsigned int *)((char *)info + 12) = (unsigned int)vs;
                *(unsigned int *)((char *)info + 16) = is_cfg ? 2 : 1024;
            }
            return 0;
        }
        if (a1 == 2 /* BPF_MAP_UPDATE_ELEM */ && a2) {
            int fd = *(int *)a2;
            void *kptr = (void *)(*(unsigned long long *)((char *)a2 + 8));
            void *vptr = (void *)(*(unsigned long long *)((char *)a2 + 16));
            for (int i = g_bpf_cnt - 1; i >= 0; i--) {
                if (g_bpf_maps[i].fd == fd && g_bpf_maps[i].is_cfg && kptr && vptr) {
                    unsigned int k = *(unsigned int *)kptr;
                    if (k < 4) g_bpf_maps[i].cfg_val[k] = *(unsigned int *)vptr;
                    break;
                }
            }
            return 0;
        }
        if (a1 == 1 /* BPF_MAP_LOOKUP_ELEM */ && a2) {
            int fd = *(int *)a2;
            void *kptr = (void *)(*(unsigned long long *)((char *)a2 + 8));
            void *vptr = (void *)(*(unsigned long long *)((char *)a2 + 16));
            for (int i = g_bpf_cnt - 1; i >= 0; i--) {
                if (g_bpf_maps[i].fd == fd && g_bpf_maps[i].is_cfg && kptr && vptr) {
                    unsigned int k = *(unsigned int *)kptr;
                    *(unsigned int *)vptr = (k < 4) ? g_bpf_maps[i].cfg_val[k] : 0;
                    return 0;
                }
            }
            *__errno() = 2;
            return -1;
        }
        if (a1 == 3 || a1 == 4) { *__errno() = 2; return -1; }
    }
    typedef long (*sc_fn)(long, long, long, long, long, long, long);
    static sc_fn real_sc = (void *)0;
    if (!real_sc) real_sc = (sc_fn)dlsym(RTLD_NEXT, "syscall");
    return real_sc ? real_sc(number, a1, a2, a3, a4, a5, a6) : -1;
}

typedef struct {
    const char *name;
    const char *value;
} PropEntry;

static const PropEntry g_props[] = {
    {"servicemanager.ready", "true"},
    {"hwservicemanager.ready", "true"},
    {"vendor.sys.listeners.registered", "true"},
    {"ro.build.version.sdk", "35"},
    {"ro.build.version.release", "15"},
    {"ro.build.version.release_or_codename", "15"},
    {"ro.build.version.codename", "REL"},
    {"ro.product.cpu.abilist", "arm64-v8a"},
    {"ro.product.cpu.abilist64", "arm64-v8a"},
    {"ro.product.cpu.abilist32", ""},
    {"ro.zygote", "zygote64"},
    {"dalvik.vm.isa.arm64.variant", "kryo"},
    {"dalvik.vm.isa.arm64.features", "default"},
    {"persist.sys.backlight_moto_gamma_a", "0"},
    {"persist.sys.backlight_moto_gamma_r", "1.0"},
    {"ro.hardware.egl", "adreno"},
    {"ro.board.platform", "holi"},
    {"dalvik.vm.boot-image", "/system/framework/boot.art"},
    {"dalvik.vm.stack-trace-dir", "/data/anr"},
    {"dalvik.vm.stack-trace-file", "/data/anr/traces.txt"},
    {"ro.build.ab_update", "false"},
    {"sys.cppreopt", "finished"},
    {"ro.cp_system_other_odex", "0"},
};

static PropEntry g_file_props[1024];
static int g_file_props_count = 0;
static int g_file_props_loaded = 0;

static void load_prop_file(const char *path) {
    void *fp = fopen(path, "r");
    if (!fp) return;
    char line[512];
    while (fgets(line, sizeof(line), fp) && g_file_props_count < 1024) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *val = eq + 1;
        unsigned long len = strlen(val);
        while (len > 0 && (val[len - 1] == '\n' || val[len - 1] == '\r')) {
            val[--len] = '\0';
        }
        g_file_props[g_file_props_count].name = strdup(line);
        g_file_props[g_file_props_count].value = strdup(val);
        g_file_props_count++;
    }
    fclose(fp);
}

static const PropEntry *find_prop(const char *name) {
    if (!name) return (void *)0;
    if (!g_file_props_loaded) {
        g_file_props_loaded = 1;
        load_prop_file("/system/build.prop");
        load_prop_file("/system_ext/etc/build.prop");
    }
    for (unsigned long i = 0; i < sizeof(g_props) / sizeof(g_props[0]); i++) {
        if (strcmp(name, g_props[i].name) == 0) return &g_props[i];
    }
    for (int i = g_file_props_count - 1; i >= 0; i--) {
        if (strcmp(name, g_file_props[i].name) == 0) return &g_file_props[i];
    }
    return (void *)0;
}

const void *__system_property_find(const char *name) {
    return find_prop(name);
}
void __system_property_read_callback(const void *pi,
    void (*cb)(void *cookie, const char *name, const char *value, unsigned int serial),
    void *cookie) {
    const PropEntry *p = (const PropEntry *)pi;
    if (p && cb) cb(cookie, p->name, p->value, 1);
}
unsigned char __system_property_wait(const void *pi, unsigned int old_serial, unsigned int *new_serial, const void *rel) {
    (void)pi; (void)old_serial; (void)rel;
    if (new_serial) *new_serial = 1;
    return 1;
}
int __system_property_get(const char *name, char *value) {
    const PropEntry *p = find_prop(name);
    if (p) {
        strcpy(value, p->value);
        return (int)strlen(p->value);
    }
    value[0] = '\0';
    return 0;
}

void __android_log_assert(const char *cond, const char *tag, const char *fmt, ...) {
    va_list ap;
    fprintf(stderr, "[ASSERT/%s] %s: ", tag ? tag : "", cond ? cond : "");
    if (fmt) {
        va_start(ap, fmt);
        vfprintf(stderr, fmt, ap);
        va_end(ap);
    }
    fprintf(stderr, "\n");
    abort();
}

int property_get(const char *key, char *value, const char *def) {
    const PropEntry *p = find_prop(key);
    if (p) {
        strcpy(value, p->value);
        return (int)strlen(p->value);
    }
    if (def) {
        strcpy(value, def);
        return (int)strlen(def);
    }
    value[0] = '\0';
    return 0;
}

int __system_property_set(const char *key, const char *value) {
    if (!key || !value) return -1;
    if (!g_file_props_loaded) find_prop("ro.build.version.sdk");
    for (int i = g_file_props_count - 1; i >= 0; i--) {
        if (strcmp(key, g_file_props[i].name) == 0) {
            g_file_props[i].value = strdup(value);
            goto save;
        }
    }
    if (g_file_props_count < 1024) {
        g_file_props[g_file_props_count].name = strdup(key);
        g_file_props[g_file_props_count].value = strdup(value);
        g_file_props_count++;
    }
save:
    {
        void *fp = fopen("/tmp/a15_props.txt", "a");
        if (fp) {
            fprintf(fp, "%s=%s\n", key, value);
            fclose(fp);
        }
    }
    return 0;
}

int property_set(const char *key, const char *value) {
    return __system_property_set(key, value);
}
