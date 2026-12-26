#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

static int write_file(const char *path, const char *str) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) return -1;
    ssize_t n = write(fd, str, strlen(str));
    close(fd);
    return n < 0 ? -1 : 0;
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <rootfs> <cmd> [args...]\n", argv[0]);
        return 1;
    }
    const char *rootfs = argv[1];
    uid_t uid = getuid();
    gid_t gid = getgid();

    if (unshare(CLONE_NEWUSER | CLONE_NEWNS | CLONE_NEWPID | CLONE_NEWUTS) < 0) {
        perror("unshare");
        return 1;
    }

    write_file("/proc/self/setgroups", "deny");
    char map[64];
    snprintf(map, sizeof(map), "0 %u 1\n", uid);
    if (write_file("/proc/self/uid_map", map) < 0) perror("uid_map");
    snprintf(map, sizeof(map), "0 %u 1\n", gid);
    if (write_file("/proc/self/gid_map", map) < 0) perror("gid_map");

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        return 1;
    }
    if (pid > 0) {
        int st = 0;
        waitpid(pid, &st, 0);
        return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
    }

    // Inside PID 1 of container
    // Make rootfs a mountpoint and pivot_root into it so /proc/self/fd paths are /apex/... not /data/local/tmp/...
    mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL);
    if (mount(rootfs, rootfs, NULL, MS_BIND | MS_REC, NULL) < 0) {
        perror("bind rootfs");
    }

    char path[512];
    snprintf(path, sizeof(path), "%s/proc", rootfs);
    if (mount("proc", path, "proc", 0, NULL) < 0) perror("mount proc");

    snprintf(path, sizeof(path), "%s/tmp", rootfs);
    if (mount("tmpfs", path, "tmpfs", 0, NULL) < 0) perror("mount tmp");

    snprintf(path, sizeof(path), "%s/linkerconfig", rootfs);
    if (mount("tmpfs", path, "tmpfs", 0, NULL) < 0) perror("mount linkerconfig");

    snprintf(path, sizeof(path), "%s/dev", rootfs);
    mkdir(path, 0755);
    if (mount("tmpfs", path, "tmpfs", 0, "mode=0755") < 0) {
        perror("mount tmpfs /dev");
        return 1;
    }

    char sub[512];
    snprintf(sub, sizeof(sub), "%s/dev/socket", rootfs);
    mkdir(sub, 0777);
    snprintf(sub, sizeof(sub), "%s/dev/pts", rootfs);
    mkdir(sub, 0755);
    mount("/dev/pts", sub, NULL, MS_BIND | MS_REC, NULL);
    snprintf(sub, sizeof(sub), "%s/dev/dri", rootfs);
    mkdir(sub, 0755);
    mount("/dev/dri", sub, NULL, MS_BIND | MS_REC, NULL);

    snprintf(sub, sizeof(sub), "%s/dev/input", rootfs);
    mkdir(sub, 0755);
    {
        const char *inputs[] = {"event2", "event1", "event0"};
        for (int i = 0; i < 3; i++) {
            char src[256], dst[512];
            snprintf(src, sizeof(src), "/dev/input/%s", inputs[i]);
            snprintf(dst, sizeof(dst), "%s/dev/input/%s", rootfs, inputs[i]);
            if (access(src, R_OK) == 0) {
                int fd = open(dst, O_CREAT | O_WRONLY, 0666);
                if (fd >= 0) close(fd);
                mount(src, dst, NULL, MS_BIND, NULL);
            }
        }
    }

    const char *devs[] = {"null", "zero", "full", "urandom", "random", "ashmem", "ion", "kgsl-3d0", "tty", "ptmx"};
    for (int i = 0; i < (int)(sizeof(devs) / sizeof(devs[0])); i++) {
        char src[256], dst[512];
        snprintf(src, sizeof(src), "/dev/%s", devs[i]);
        snprintf(dst, sizeof(dst), "%s/dev/%s", rootfs, devs[i]);
        int fd = open(dst, O_CREAT | O_WRONLY, 0666);
        if (fd >= 0) close(fd);
        mount(src, dst, NULL, MS_BIND, NULL);
    }

    snprintf(path, sizeof(path), "%s/binderfs", rootfs);
    mkdir(path, 0755);
    if (mount("binder", path, "binder", 0, NULL) < 0) {
        perror("mount binderfs");
        return 1;
    }

    const char *bnodes[] = {"binder", "hwbinder", "vndbinder"};
    for (int i = 0; i < 3; i++) {
        char src[512], dst[512];
        snprintf(src, sizeof(src), "%s/binderfs/%s", rootfs, bnodes[i]);
        snprintf(dst, sizeof(dst), "%s/dev/%s", rootfs, bnodes[i]);
        int fd = open(dst, O_CREAT | O_WRONLY, 0666);
        if (fd >= 0) close(fd);
        if (mount(src, dst, NULL, MS_BIND, NULL) < 0) {
            fprintf(stderr, "bind %s -> %s: %s\n", src, dst, strerror(errno));
        }
    }

    char old_root[512];
    snprintf(old_root, sizeof(old_root), "%s/.old_root", rootfs);
    mkdir(old_root, 0755);
    if (syscall(SYS_pivot_root, rootfs, old_root) == 0) {
        if (chdir("/") < 0) { perror("chdir"); return 1; }
        umount2("/.old_root", MNT_DETACH);
        rmdir("/.old_root");
    } else {
        perror("pivot_root (falling back to chroot)");
        rmdir(old_root);
        if (chroot(rootfs) < 0) { perror("chroot"); return 1; }
        if (chdir("/") < 0) { perror("chdir"); return 1; }
    }

    for (int fd = 3; fd < 1024; fd++) close(fd);

    const char *socks[] = {"zygote", "usap_pool_primary", "tombstoned_crash", "tombstoned_intercept", "tombstoned_java_trace", "lmkd"};
    for (int i = 0; i < 6; i++) {
        int stype = (i >= 2) ? SOCK_SEQPACKET : SOCK_STREAM;
        int sfd = socket(AF_UNIX, stype, 0);
        if (sfd >= 0) {
            struct sockaddr_un addr = {0};
            addr.sun_family = AF_UNIX;
            snprintf(addr.sun_path, sizeof(addr.sun_path), "/dev/socket/%s", socks[i]);
            unlink(addr.sun_path);
            if (bind(sfd, (struct sockaddr *)&addr, sizeof(addr)) == 0 && listen(sfd, 128) == 0) {
                chmod(addr.sun_path, 0666);
                char envn[64], envv[16];
                snprintf(envn, sizeof(envn), "ANDROID_SOCKET_%s", socks[i]);
                snprintf(envv, sizeof(envv), "%d", sfd);
                setenv(envn, envv, 1);
            } else {
                close(sfd);
            }
        }
    }

    setenv("PATH", "/system/bin:/apex/com.android.runtime/bin", 1);
    setenv("ANDROID_ROOT", "/system", 1);
    setenv("ANDROID_DATA", "/data", 1);

    execvp(argv[2], &argv[2]);
    perror("execvp");
    return 127;
}
