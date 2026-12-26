/*
 * fp_bridge_launch: native root launcher for Egis fingerprint HIDL bridge
 * under OpenHarmony init.
 *
 * Waits for qseecomd + /dev/esfp0 + /dev/input/event2, redirects logs to
 * /data/local/tmp/fp_bridge.log, and execs Android linker64 with
 * android.hardware.biometrics.fingerprint@2.1-service-ets + libfp_bridge.so.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void)
{
    int fd = open("/data/local/tmp/fp_bridge.log", O_CREAT | O_WRONLY | O_TRUNC, 0644);
    if (fd >= 0) {
        fchmod(fd, 0644);
        dup2(fd, 1);
        dup2(fd, 2);
        if (fd > 2) close(fd);
    }

    /* Wait for qseecomd + Egis device node + firmware_mnt */
    for (int i = 0; i < 40; i++) {
        if (access("/vendor/firmware_mnt/image", F_OK) == 0 &&
            access("/dev/qseecom", F_OK) == 0 &&
            access("/dev/esfp0", F_OK) == 0 &&
            access("/data/local/tmp/fp_test/libfp_bridge.so", F_OK) == 0)
            break;
        usleep(500000);
    }
    /* Give qseecomd 2s to finish registering RPMB/SSD/FS listeners */
    sleep(2);

    fprintf(stderr, "fp_bridge_launch: uid=%u euid=%u launching egis fp bridge\n",
            getuid(), geteuid());
    fflush(stderr);

    setenv("LD_PRELOAD", "/data/local/tmp/fp_test/libfp_bridge.so", 1);
    setenv("LD_LIBRARY_PATH",
           "/data/local/tmp/fp_test:"
           "/data/local/tmp/sweetcam_android/vendor/lib64:"
           "/data/local/tmp/sweetcam_android/system/lib64:"
           "/data/local/tmp/sweetcam_android/apex/com.android.runtime/lib64/bionic",
           1);

    char *const argv[] = {
        "/data/local/tmp/sweetcam_android/apex/com.android.runtime/bin/linker64",
        "/data/local/tmp/fp_test/android.hardware.biometrics.fingerprint@2.1-service-ets",
        NULL
    };
    execv(argv[0], argv);
    perror("fp_bridge_launch: execv failed");
    return 127;
}
