/*
 * qseecomd_launch: native launcher for Android's qseecomd under OpenHarmony init.
 *
 * OpenHarmony init does not invoke a shell for redirections inside service "path",
 * so this tiny static binary sets up LD_PRELOAD / LD_LIBRARY_PATH, redirects
 * stdout/stderr to /data/local/tmp/qseecomd2.log, and execs Android linker64
 * with /data/local/tmp/fp_test/qseecomd (inheriting root + CAP_SYS_RAWIO).
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void)
{
    int fd = open("/data/local/tmp/qseecomd2.log", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd >= 0) {
        fchmod(fd, 0644);
        dup2(fd, 1);
        dup2(fd, 2);
        if (fd > 2) close(fd);
    }

    /* Wait briefly for sweet-rproc to mount /vendor/firmware_mnt and /vendor/persist */
    for (int i = 0; i < 30; i++) {
        if (access("/vendor/firmware_mnt/image", F_OK) == 0 &&
            access("/dev/qseecom", F_OK) == 0 &&
            access("/dev/ufs-bsg0", F_OK) == 0)
            break;
        usleep(500000);
    }
    fprintf(stderr, "qseecomd_launch: uid=%u euid=%u launching qseecomd\n", getuid(), geteuid());
    fflush(stderr);

    setenv("LD_PRELOAD", "/data/local/tmp/fp_test/liblog_shim.so", 1);
    setenv("LD_LIBRARY_PATH",
           "/data/local/tmp/fp_test:"
           "/data/local/tmp/sweetcam_android/vendor/lib64:"
           "/data/local/tmp/sweetcam_android/system/lib64:"
           "/data/local/tmp/sweetcam_android/apex/com.android.runtime/lib64/bionic",
           1);

    char *const argv[] = {
        "/data/local/tmp/sweetcam_android/apex/com.android.runtime/bin/linker64",
        "/data/local/tmp/fp_test/qseecomd",
        NULL
    };
    execv(argv[0], argv);
    perror("qseecomd_launch: execv failed");
    return 127;
}
