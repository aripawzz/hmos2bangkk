#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <hilog/log.h>

#undef LOG_DOMAIN
#undef LOG_TAG
#define LOG_DOMAIN 0xD000301
#define LOG_TAG "SecNfcHal"

#define SEC_NFC_MAGIC 'S'
#define SEC_NFC_GET_MODE _IOW(SEC_NFC_MAGIC, 0, unsigned int)
#define SEC_NFC_SET_MODE _IOW(SEC_NFC_MAGIC, 1, unsigned int)
#define SEC_NFC_SLEEP    _IOW(SEC_NFC_MAGIC, 2, unsigned int)
#define SEC_NFC_WAKEUP   _IOW(SEC_NFC_MAGIC, 3, unsigned int)

typedef void (*NfcStackCallbackT)(uint8_t event, uint8_t status);
typedef void (*NfcStackDataCallbackT)(uint16_t data_len, uint8_t *p_data);

static int g_fd = -1;
static pthread_t g_rx_thread;
static volatile bool g_running = false;
static NfcStackCallbackT g_cback = NULL;
static NfcStackDataCallbackT g_data_cback = NULL;

static ssize_t read_exact(int fd, uint8_t *dst, size_t len) {
    size_t got = 0;
    while (got < len && g_running) {
        ssize_t n = read(fd, dst + got, len - got);
        if (n <= 0) return n;
        got += (size_t)n;
    }
    return (ssize_t)got;
}

static pthread_mutex_t g_vs_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_vs_cv = PTHREAD_COND_INITIALIZER;
static volatile bool g_vs_waiting = false;
static volatile bool g_vs_got_rsp = false;
static uint8_t g_vs_rsp[512];
static uint16_t g_vs_rsp_len = 0;

static void *rx_loop(void *arg) {
    (void)arg;
    uint8_t buf[512];
    while (g_running && g_fd >= 0) {
        struct pollfd pfd = { .fd = g_fd, .events = POLLIN, .revents = 0 };
        int pr = poll(&pfd, 1, 200);
        if (pr <= 0) continue;
        if (pfd.revents & POLLIN) {
            /* Samsung sec_nfc i2c_master_recv requires exact-length reads:
             * 3-byte NCI header first, then payload_len bytes. */
            if (read_exact(g_fd, buf, 3) != 3) continue;
            uint8_t plen = buf[2];
            if (plen > 0) {
                if (read_exact(g_fd, buf + 3, plen) != (ssize_t)plen) continue;
            }
            uint16_t total = (uint16_t)(3 + plen);
            HILOG_ERROR(LOG_CORE, "SecNfcHal: rx %{public}u bytes [%{public}02x %{public}02x %{public}02x %{public}02x]",
                       total, buf[0], buf[1], buf[2], total > 3 ? buf[3] : 0);
            if (buf[0] == 0x61 && buf[1] == 0x05) {
                char hex[128] = {0};
                int pos = 0;
                for (uint16_t k = 0; k < total && pos + 4 < (int)sizeof(hex); k++) {
                    pos += snprintf(hex + pos, sizeof(hex) - pos, "%02x ", buf[k]);
                }
                HILOG_ERROR(LOG_CORE, "SecNfcHal: 61 05 full: %{public}s", hex);
            }
            pthread_mutex_lock(&g_vs_mu);
            bool intercepted = false;
            if (g_vs_waiting && (buf[0] & 0xEF) == 0x4F) {
                memcpy(g_vs_rsp, buf, total);
                g_vs_rsp_len = total;
                g_vs_got_rsp = true;
                intercepted = true;
                pthread_cond_signal(&g_vs_cv);
            }
            pthread_mutex_unlock(&g_vs_mu);
            if (!intercepted && g_data_cback) {
                g_data_cback(total, buf);
            }
        }
    }
    return NULL;
}

int phNxpNciHal_open(NfcStackCallbackT *p_cback, NfcStackDataCallbackT *p_data_cback) {
    HILOG_ERROR(LOG_CORE, "SecNfcHal: open /dev/sec-nfc");
    g_cback = (NfcStackCallbackT)p_cback;
    g_data_cback = (NfcStackDataCallbackT)p_data_cback;
    g_fd = open("/dev/sec-nfc", O_RDWR);
    if (g_fd < 0) {
        HILOG_ERROR(LOG_CORE, "SecNfcHal: open /dev/sec-nfc failed");
        if (g_cback) g_cback(0, 1); /* OPEN_CPLT, FAILED */
        return -1;
    }
    ioctl(g_fd, SEC_NFC_SET_MODE, (unsigned long)1);
    usleep(50000);
    ioctl(g_fd, SEC_NFC_WAKEUP, 0);
    usleep(20000);
    g_running = true;
    pthread_create(&g_rx_thread, NULL, rx_loop, NULL);
    if (g_cback) g_cback(0, 0); /* HAL_NFC_OPEN_CPLT_EVT, HAL_NFC_STATUS_OK */
    return 0;
}

int phNxpNciHal_write(uint16_t data_len, const uint8_t *p_data) {
    if (g_fd < 0 || !p_data || data_len == 0) return -1;
    if (data_len >= 3 && p_data[0] == 0x20 && p_data[1] == 0x09) {
        /* NCI 2.0 CORE_SET_POWER_SUB_STATE_CMD (20 09 01 xx):
         * Samsung S3NRN4V enters sleep / ignores this without sending 40 09 01 00.
         * Intercept it and return CORE_SET_POWER_SUB_STATE_RSP (40 09 01 00). */
        uint8_t pwr_rsp[4] = { 0x40, 0x09, 0x01, 0x00 };
        HILOG_ERROR(LOG_CORE, "SecNfcHal: intercept 20 09 -> synth 40 09 01 00");
        if (g_data_cback) {
            g_data_cback(4, pwr_rsp);
        }
        return 0;
    }
    uint8_t disc_buf[64];
    if (data_len >= 6 && p_data[0] == 0x21 && p_data[1] == 0x03 && data_len <= sizeof(disc_buf)) {
        HILOG_ERROR(LOG_CORE, "SecNfcHal: raw 21 03 len=%{public}u [%{public}02x %{public}02x %{public}02x %{public}02x %{public}02x %{public}02x %{public}02x %{public}02x %{public}02x %{public}02x %{public}02x %{public}02x]",
                   data_len,
                   data_len > 4 ? p_data[4] : 0, data_len > 5 ? p_data[5] : 0,
                   data_len > 6 ? p_data[6] : 0, data_len > 7 ? p_data[7] : 0,
                   data_len > 8 ? p_data[8] : 0, data_len > 9 ? p_data[9] : 0,
                   data_len > 10 ? p_data[10] : 0, data_len > 11 ? p_data[11] : 0,
                   data_len > 12 ? p_data[12] : 0, data_len > 13 ? p_data[13] : 0,
                   data_len > 14 ? p_data[14] : 0, data_len > 15 ? p_data[15] : 0);
        /* RF_DISCOVER_CMD (21 03 <len> <num_configs> [<mode> <freq>]...):
         * Filter out NXP proprietary poll modes (>= 0x70, such as 0x70/0x71/0x80/0x81)
         * that cause Samsung S3NRN4V to ignore RF_DISCOVER_CMD, keeping standard NCI
         * poll/listen modes (0x00..0x06, 0x80..0x86 if standard listen). */
        uint8_t num = p_data[3];
        uint8_t out_num = 0;
        uint16_t out_idx = 4;
        for (uint8_t i = 0; i < num && (uint16_t)(4 + i * 2 + 1) < data_len; i++) {
            uint8_t mode = p_data[4 + i * 2];
            uint8_t freq = p_data[4 + i * 2 + 1];
            if (mode == 0x00 || mode == 0x01 || mode == 0x02 || mode == 0x06 ||
                mode == 0x80 || mode == 0x81 || mode == 0x82) {
                disc_buf[out_idx++] = mode;
                disc_buf[out_idx++] = freq;
                out_num++;
            }
        }
        if (out_num == 0) {
            disc_buf[out_idx++] = 0x00; disc_buf[out_idx++] = 0x01; /* NFC-A Poll */
            disc_buf[out_idx++] = 0x01; disc_buf[out_idx++] = 0x01; /* NFC-B Poll */
            disc_buf[out_idx++] = 0x02; disc_buf[out_idx++] = 0x01; /* NFC-F Poll */
            disc_buf[out_idx++] = 0x06; disc_buf[out_idx++] = 0x01; /* NFC-V Poll */
            out_num = 4;
        }
        disc_buf[0] = 0x21;
        disc_buf[1] = 0x03;
        disc_buf[2] = (uint8_t)(1 + out_num * 2);
        disc_buf[3] = out_num;
        p_data = disc_buf;
        data_len = out_idx;
    }
    if (p_data[0] == 0x21 && p_data[1] == 0x01) {
        char hex[160] = {0};
        int pos = 0;
        for (uint16_t k = 0; k < data_len && pos + 4 < (int)sizeof(hex); k++) {
            pos += snprintf(hex + pos, sizeof(hex) - pos, "%02x ", p_data[k]);
        }
        HILOG_ERROR(LOG_CORE, "SecNfcHal: 21 01 full: %{public}s", hex);
    }
    ssize_t w = write(g_fd, p_data, data_len);
    HILOG_ERROR(LOG_CORE, "SecNfcHal: tx %{public}u -> %{public}zd [%{public}02x %{public}02x %{public}02x %{public}02x]",
               data_len, w, data_len > 0 ? p_data[0] : 0,
               data_len > 1 ? p_data[1] : 0, data_len > 2 ? p_data[2] : 0,
               data_len > 3 ? p_data[3] : 0);
    if (w == (ssize_t)data_len && data_len >= 3) {
        if (p_data[0] == 0x2f) {
            /* If libnfc_nci_t001 sends an NXP proprietary command (GID 0x2F) that
             * Samsung S3NRN4V ignores, synthesize an OK response (0x4F, OID, len=1, 0x00)
             * if no response arrives within 60ms. */
            struct pollfd pfd = { .fd = g_fd, .events = POLLIN, .revents = 0 };
            if (poll(&pfd, 1, 60) == 0 && g_data_cback) {
                uint8_t fake_rsp[4] = { 0x4f, p_data[1], 0x01, 0x00 };
                HILOG_ERROR(LOG_CORE, "SecNfcHal: synth 4f %{public}02x 01 00 for prop cmd", p_data[1]);
                g_data_cback(4, fake_rsp);
            }
        }
    }
    return (w == (ssize_t)data_len) ? 0 : -1;
}

static bool send_vs_sync(const uint8_t *cmd, uint16_t len, int timeout_ms) {
    if (g_fd < 0) return false;
    pthread_mutex_lock(&g_vs_mu);
    g_vs_got_rsp = false;
    g_vs_waiting = true;
    pthread_mutex_unlock(&g_vs_mu);

    ssize_t w = write(g_fd, cmd, len);
    if (w != (ssize_t)len) {
        pthread_mutex_lock(&g_vs_mu);
        g_vs_waiting = false;
        pthread_mutex_unlock(&g_vs_mu);
        return false;
    }

    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_ms / 1000;
    ts.tv_nsec += (timeout_ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec++;
        ts.tv_nsec -= 1000000000L;
    }
    pthread_mutex_lock(&g_vs_mu);
    while (!g_vs_got_rsp) {
        if (pthread_cond_timedwait(&g_vs_cv, &g_vs_mu, &ts) != 0) break;
    }
    bool ok = g_vs_got_rsp;
    g_vs_waiting = false;
    pthread_mutex_unlock(&g_vs_mu);
    return ok;
}

static uint8_t *read_blob(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 65536) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    *out_len = n;
    return buf;
}

static void load_samsung_rfreg(void) {
    uint8_t clk_cmd[4] = { 0x2F, 0x28, 0x01, 0x11 };
    bool clk_ok = send_vs_sync(clk_cmd, sizeof(clk_cmd), 200);
    HILOG_ERROR(LOG_CORE, "SecNfcHal: FW_CFG_CLK_SPEED -> %{public}d", clk_ok ? 1 : 0);

    size_t hw_len = 0, sw_len = 0;
    uint8_t *hw = read_blob("/vendor/etc/sec_s3nrn4v_hwreg.bin", &hw_len);
    uint8_t *sw = read_blob("/vendor/etc/sec_s3nrn4v_swreg.bin", &sw_len);
    if (!hw || !sw || hw_len + sw_len == 0) {
        HILOG_ERROR(LOG_CORE, "SecNfcHal: missing hwreg/swreg");
        free(hw);
        free(sw);
        return;
    }
    size_t total = hw_len + sw_len;
    uint8_t *merged = (uint8_t *)malloc(total);
    if (!merged) { free(hw); free(sw); return; }
    memcpy(merged, hw, hw_len);
    memcpy(merged + hw_len, sw, sw_len);
    free(hw);
    free(sw);

    uint8_t start_cmd[4] = { 0x2F, 0x2A, 0x01, 0x01 };
    bool st_ok = send_vs_sync(start_cmd, sizeof(start_cmd), 300);
    HILOG_ERROR(LOG_CORE, "SecNfcHal: rfreg start (2F 2A 01) -> %{public}d", st_ok ? 1 : 0);

    uint8_t sector = 0;
    size_t off = 0;
    while (off < total) {
        size_t chunk = total - off;
        if (chunk > 252) chunk = 252;
        uint8_t pkt[260];
        pkt[0] = 0x2F;
        pkt[1] = 0x22;
        pkt[2] = (uint8_t)(1 + chunk);
        pkt[3] = sector;
        memcpy(pkt + 4, merged + off, chunk);
        if (!send_vs_sync(pkt, (uint16_t)(4 + chunk), 300)) {
            HILOG_ERROR(LOG_CORE, "SecNfcHal: rfreg sector %{public}u timeout", sector);
            break;
        }
        off += chunk;
        sector++;
    }
    free(merged);

    uint8_t commit_cmd[11] = { 0x2F, 0x25, 0x08, 0, 0, 0, 0, 0, 0, 0, 0 };
    send_vs_sync(commit_cmd, sizeof(commit_cmd), 300);

    uint8_t end_cmd[4] = { 0x2F, 0x2A, 0x01, 0x03 };
    bool end_ok = send_vs_sync(end_cmd, sizeof(end_cmd), 300);
    HILOG_ERROR(LOG_CORE, "SecNfcHal: rfreg done (sectors=%{public}u end=%{public}d)", sector, end_ok ? 1 : 0);
}

int phNxpNciHal_core_initialized(uint16_t core_init_rsp_len, uint8_t *p_core_init_rsp_params) {
    (void)core_init_rsp_len; (void)p_core_init_rsp_params;
    load_samsung_rfreg();
    if (g_cback) g_cback(2, 0); /* HAL_NFC_POST_INIT_CPLT_EVT, OK */
    return 0;
}

int phNxpNciHal_pre_discover(void) {
    return 0;
}

int phNxpNciHal_close(bool bShutdown) {
    (void)bShutdown;
    HILOG_INFO(LOG_CORE, "SecNfcHal: close");
    g_running = false;
    if (g_fd >= 0) {
        pthread_join(g_rx_thread, NULL);
        ioctl(g_fd, SEC_NFC_SET_MODE, (unsigned long)0);
        close(g_fd);
        g_fd = -1;
    }
    if (g_cback) g_cback(1, 0); /* HAL_NFC_CLOSE_CPLT_EVT, OK */
    return 0;
}

int phNxpNciHal_control_granted(void) { return 0; }
int phNxpNciHal_power_cycle(void) { return 0; }
int phNxpNciHal_ioctl(long arg, void *p_data) { (void)arg; (void)p_data; return 0; }
void phNxpNciHal_getVendorConfig_1_2(void *config) { (void)config; }
void phNxpNciHal_do_factory_reset(void) {}
int phNxpNciHal_configDiscShutdown(void) { return 0; }
uint16_t phNxpNciHal_MinOpen(bool isHalPreOpen) { (void)isHalPreOpen; return 0; }
uint16_t phNxpNciHal_MinClose(void) { return 0; }
