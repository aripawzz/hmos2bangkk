/*
 * sweet-rproc: bring up the Qualcomm remote processors on the Redmi Note 10 Pro
 * (sm6150, downstream 4.14 kernel) under HarmonyOS, which has none of the
 * Android vendor daemons that normally do it.
 *
 *  1. every subsystem restarts on its own (restart_level RELATED) instead of
 *     taking the whole phone down when it crashes;
 *  2. waits for the firmware partition (/vendor/firmware_mnt) and the qrtr
 *     helpers (qrtr-ns, rmtfs, tqftpserv, pd-mapper: started by init);
 *  3. boots the ADSP (audio) through the adsp-loader sysfs knob;
 *  4. boots the modem (it also runs the WLAN firmware on WCN3990) by holding
 *     /dev/subsys_modem open for as long as this process lives;
 *  5. asks the WLAN host driver to start (/dev/wlan "ON");
 *  6. mounts persist (sensor registry, WLAN MAC) and the Bluetooth firmware
 *     partition, and keeps hexagonrpcd running for the ADSP sensors PD.
 *
 * Each part only runs when the matching hmos2sweet patch dropped its marker
 * in /vendor/etc/sweet (feature_audio, feature_wifi, feature_sensors,
 * feature_bt).
 * Everything is reported to kmsg with the "sweet-rproc:" prefix.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <sched.h>
#include <stdlib.h>
#include <sys/sysmacros.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <net/if.h>
#include <sched.h>
#ifndef CLONE_NEWNS
#define CLONE_NEWNS 0x00020000
#endif
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/if_link.h>
#include <time.h>
#include <zlib.h>

static void klog(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	int n = snprintf(buf, sizeof(buf), "<6>sweet-rproc: ");
	va_start(ap, fmt);
	n += vsnprintf(buf + n, sizeof(buf) - n - 2, fmt, ap);
	va_end(ap);
	buf[n++] = '\n';
	int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		write(fd, buf, n);
		close(fd);
	}
}

static int write_file(const char *path, const char *val)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	int r = write(fd, val, strlen(val)) < 0 ? -errno : 0;
	close(fd);
	return r;
}

static int read_file(const char *path, char *buf, size_t len)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	ssize_t n = read(fd, buf, len - 1);
	close(fd);
	if (n < 0)
		return -errno;
	buf[n] = 0;
	while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == ' '))
		buf[--n] = 0;
	return 0;
}

static void subsys_report(const char *when)
{
	DIR *d = opendir("/sys/bus/msm_subsys/devices");
	struct dirent *de;
	char path[256], name[64], state[64];
	if (!d)
		return;
	while ((de = readdir(d)) != NULL) {
		if (de->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "/sys/bus/msm_subsys/devices/%s/name", de->d_name);
		if (read_file(path, name, sizeof(name)))
			continue;
		snprintf(path, sizeof(path), "/sys/bus/msm_subsys/devices/%s/state", de->d_name);
		if (read_file(path, state, sizeof(state)))
			strcpy(state, "?");
		klog("%s: %s (%s) %s", when, de->d_name, name, state);
	}
	closedir(d);
}

static void set_restart_levels(void)
{
	DIR *d = opendir("/sys/bus/msm_subsys/devices");
	struct dirent *de;
	char path[256];
	if (!d) {
		klog("no msm_subsys bus");
		return;
	}
	while ((de = readdir(d)) != NULL) {
		if (de->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "/sys/bus/msm_subsys/devices/%s/restart_level", de->d_name);
		int r = write_file(path, "related");
		if (r)
			r = write_file(path, "RELATED");
		if (r)
			klog("restart_level %s: %d", de->d_name, r);
	}
	closedir(d);
}

static int wait_path(const char *path, int secs)
{
	struct stat st;
	for (int i = 0; i < secs * 10; i++) {
		if (stat(path, &st) == 0)
			return 0;
		usleep(100000);
	}
	return -1;
}

static const char *find_subsys_state(const char *want, char *state, size_t len)
{
	DIR *d = opendir("/sys/bus/msm_subsys/devices");
	struct dirent *de;
	char path[256], name[64];
	state[0] = 0;
	if (!d)
		return state;
	while ((de = readdir(d)) != NULL) {
		if (de->d_name[0] == '.')
			continue;
		snprintf(path, sizeof(path), "/sys/bus/msm_subsys/devices/%s/name", de->d_name);
		if (read_file(path, name, sizeof(name)) || strcmp(name, want))
			continue;
		snprintf(path, sizeof(path), "/sys/bus/msm_subsys/devices/%s/state", de->d_name);
		read_file(path, state, len);
	}
	closedir(d);
	return state;
}

/* start a helper with its output going to the kernel log */
static pid_t spawn_argv(char *const argv[])
{
	pid_t p = fork();
	if (p == 0) {
		int k = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
		if (k >= 0) {
			dup2(k, 1);
			dup2(k, 2);
		}
		setvbuf(stdout, NULL, _IOLBF, 0);
		execv(argv[0], argv);
		_exit(127);
	}
	klog("started %s (pid %d)", argv[0], (int)p);
	return p;
}

static void spawn(const char *path)
{
	char *const argv[] = {(char *)path, NULL};
	spawn_argv(argv);
}

static int have(const char *feature)
{
	char path[128];
	snprintf(path, sizeof(path), "/vendor/etc/sweet/feature_%s", feature);
	return access(path, F_OK) == 0;
}

static void detect_slot_suffix(char *slot, size_t len)
{
	char cmd[2048] = {0};
	snprintf(slot, len, "_a");
	if (read_file("/proc/cmdline", cmd, sizeof(cmd)) == 0) {
		const char *p = strstr(cmd, "androidboot.slot_suffix=");
		if (p) {
			p += strlen("androidboot.slot_suffix=");
			size_t i = 0;
			while (i + 1 < len && p[i] && p[i] != ' ' && p[i] != '\n')
				slot[i] = p[i], i++;
			if (i > 0)
				slot[i] = 0;
		}
	}
}

static void resolve_part_dev(const char *name, const char *slot, char *dev, size_t len)
{
	char slotted[160];
	snprintf(dev, len, "/dev/block/by-name/%s", name);
	if (access(dev, F_OK) == 0)
		return;
	snprintf(slotted, sizeof(slotted), "/dev/block/by-name/%s%s", name, slot);
	if (access(slotted, F_OK) == 0) {
		if (symlink(slotted, dev) == 0)
			klog("symlink %s -> %s", dev, slotted);
		else
			snprintf(dev, len, "%s", slotted);
	}
}

static void mount_part(const char *name, const char *dir, const char *type, unsigned long flags, const char *opts)
{
	char dev[160], slot[16];
	struct stat a, b;
	char parent[128];
	detect_slot_suffix(slot, sizeof(slot));
	snprintf(parent, sizeof(parent), "%s/..", dir);
	if (stat(dir, &a) == 0 && stat(parent, &b) == 0 && a.st_dev != b.st_dev) {
		/* already mounted by the init cfg (pre-init, before the service
		 * sandboxes are created, so that sandboxed hosts see it too) */
		klog("%s already mounted on %s", name, dir);
		return;
	}
	for (int i = 0; i < 50; i++) {
		resolve_part_dev(name, slot, dev, sizeof(dev));
		if (access(dev, F_OK) == 0)
			break;
		usleep(100000);
	}
	int r = mount(dev, dir, type, flags, opts);
	klog("mount %s (%s) on %s (%s): %d (errno %d)", name, dev, dir, type, r, r ? errno : 0);
}

static void list_dir_klog(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *de;
	char line[400];
	size_t n = 0;
	if (!d) {
		klog("ls %s: errno %d", dir, errno);
		return;
	}
	line[0] = 0;
	while ((de = readdir(d)) != NULL) {
		if (de->d_name[0] == '.')
			continue;
		n += snprintf(line + n, sizeof(line) - n, "%s ", de->d_name);
		if (n > sizeof(line) - 40) {
			klog("ls %s: %s", dir, line);
			n = 0;
			line[0] = 0;
		}
	}
	if (n)
		klog("ls %s: %s", dir, line);
	closedir(d);
}

static void chmod_nodes(const char *dir, const char *prefix, mode_t mode)
{
	DIR *d = opendir(dir);
	struct dirent *de;
	char path[256];
	while (d && (de = readdir(d)) != NULL) {
		struct stat st;
		/* never "." or "..": chmod_nodes("/dev/snd", "") once made /dev
		 * itself 0666 and nobody could open a device node any more */
		if (de->d_name[0] == '.' || strncmp(de->d_name, prefix, strlen(prefix)))
			continue;
		snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
		if (lstat(path, &st) || !(S_ISCHR(st.st_mode) || S_ISBLK(st.st_mode)))
			continue;
		chmod(path, mode);
	}
	if (d)
		closedir(d);
}


/* ------------------------------------------------------------ mobile data
 * The IPA driver exposes rmnet_ipa0 once the modem is up. Configure its
 * QMAP pipes (what Android's netmgrd does) and create the rmnet_data0..3
 * mux devices (mux ids 1..4) that the RIL binds its data calls to. */
#define RMNET_IOCTL_EXTENDED 0x000089FD
#define RMNET_IOCTL_ADD_MUX_CHANNEL 0x0005
#define RMNET_IOCTL_SET_EGRESS_DATA_FORMAT 0x0006
#define RMNET_IOCTL_SET_INGRESS_DATA_FORMAT 0x0007
#define RMNET_IOCTL_EGRESS_FORMAT_MAP (1 << 1)
#define RMNET_IOCTL_INGRESS_FORMAT_MAP (1 << 1)
#define RMNET_IOCTL_INGRESS_FORMAT_DEAGGREGATION (1 << 2)
#define RMNET_IOCTL_INGRESS_FORMAT_DEMUXING (1 << 3)
struct rmnet_ext {
	unsigned int cmd;
	union {
		unsigned int data;
		struct {
			unsigned int mux_id;
			char name[IFNAMSIZ];
		} mux;
		struct {
			unsigned int legacy, agg_size, agg_count;
		} ingress;
		char pad[24];
	} u;
};

static int rmnet_ioctl(int fd, struct rmnet_ext *e)
{
	struct ifreq ifr;
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, "rmnet_ipa0", IFNAMSIZ - 1);
	ifr.ifr_ifru.ifru_data = (char *)e;
	return ioctl(fd, RMNET_IOCTL_EXTENDED, &ifr) < 0 ? -errno : 0;
}

static int set_up(int fd, const char *name, int mtu)
{
	struct ifreq ifr;
	memset(&ifr, 0, sizeof(ifr));
	strncpy(ifr.ifr_name, name, IFNAMSIZ - 1);
	if (mtu > 0) {
		ifr.ifr_mtu = mtu;
		ioctl(fd, SIOCSIFMTU, &ifr);
	}
	if (ioctl(fd, SIOCGIFFLAGS, &ifr) < 0)
		return -errno;
	ifr.ifr_flags |= IFF_UP;
	return ioctl(fd, SIOCSIFFLAGS, &ifr) < 0 ? -errno : 0;
}

static void nla_put(char *buf, int *off, unsigned short type, const void *data, int len)
{
	struct nlattr *a = (struct nlattr *)(buf + *off);
	a->nla_type = type;
	a->nla_len = NLA_HDRLEN + len;
	if (len)
		memcpy(buf + *off + NLA_HDRLEN, data, len);
	*off += NLA_ALIGN(a->nla_len);
}

static int rmnet_newlink(const char *name, int link, unsigned short mux)
{
	char buf[512];
	memset(buf, 0, sizeof(buf));
	struct nlmsghdr *h = (struct nlmsghdr *)buf;
	h->nlmsg_type = RTM_NEWLINK;
	h->nlmsg_flags = NLM_F_REQUEST | NLM_F_CREATE | NLM_F_EXCL | NLM_F_ACK;
	h->nlmsg_seq = mux;
	int off = NLMSG_HDRLEN;
	struct ifinfomsg *ifi = (struct ifinfomsg *)(buf + off);
	ifi->ifi_family = AF_UNSPEC;
	off += NLMSG_ALIGN(sizeof(*ifi));
	unsigned int l = link;
	nla_put(buf, &off, IFLA_LINK, &l, 4);
	nla_put(buf, &off, IFLA_IFNAME, name, strlen(name) + 1);
	int li = off;
	nla_put(buf, &off, IFLA_LINKINFO, NULL, 0);
	nla_put(buf, &off, IFLA_INFO_KIND, "rmnet", 6);
	int di = off;
	nla_put(buf, &off, IFLA_INFO_DATA, NULL, 0);
	nla_put(buf, &off, 1 /* IFLA_RMNET_MUX_ID */, &mux, 2);
	unsigned int fl[2] = {1 /* INGRESS_DEAGGREGATION */, 0xffffffff};
	nla_put(buf, &off, 2 /* IFLA_RMNET_FLAGS */, fl, 8);
	((struct nlattr *)(buf + di))->nla_len = off - di;
	((struct nlattr *)(buf + li))->nla_len = off - li;
	h->nlmsg_len = off;
	int s = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
	if (s < 0)
		return -errno;
	struct sockaddr_nl sa = {.nl_family = AF_NETLINK};
	int ret = -EIO;
	if (sendto(s, buf, off, 0, (struct sockaddr *)&sa, sizeof(sa)) == off) {
		char rb[512];
		int n = recv(s, rb, sizeof(rb), 0);
		if (n >= (int)NLMSG_HDRLEN) {
			struct nlmsghdr *rh = (struct nlmsghdr *)rb;
			ret = rh->nlmsg_type == NLMSG_ERROR ? ((struct nlmsgerr *)NLMSG_DATA(rh))->error : 0;
		}
	}
	close(s);
	return ret;
}

static void setup_mobile_data(void)
{
	struct stat st;
	for (int i = 0; i < 180 && stat("/sys/class/net/rmnet_ipa0", &st); i++)
		sleep(1);
	if (stat("/sys/class/net/rmnet_ipa0", &st)) {
		klog("data: rmnet_ipa0 never appeared, no mobile data");
		return;
	}
	int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return;
	klog("data: rmnet_ipa0 up -> %d", set_up(fd, "rmnet_ipa0", 0));
	struct rmnet_ext e;
	memset(&e, 0, sizeof(e));
	e.cmd = RMNET_IOCTL_SET_INGRESS_DATA_FORMAT;
	e.u.ingress.legacy = RMNET_IOCTL_INGRESS_FORMAT_MAP | RMNET_IOCTL_INGRESS_FORMAT_DEAGGREGATION |
			     RMNET_IOCTL_INGRESS_FORMAT_DEMUXING | (1 << 5); /* AGG_DATA */
	e.u.ingress.agg_size = 16384;
	e.u.ingress.agg_count = 32;
	klog("data: rmnet_ipa0 ingress format -> %d", rmnet_ioctl(fd, &e));
	memset(&e, 0, sizeof(e));
	e.cmd = RMNET_IOCTL_SET_EGRESS_DATA_FORMAT;
	e.u.data = RMNET_IOCTL_EGRESS_FORMAT_MAP;
	klog("data: rmnet_ipa0 egress format -> %d", rmnet_ioctl(fd, &e));
	int link = if_nametoindex("rmnet_ipa0");
	for (int i = 0; i < 4; i++) {
		char name[IFNAMSIZ];
		snprintf(name, sizeof(name), "rmnet_data%d", i);
		int r = rmnet_newlink(name, link, (unsigned short)(i + 1));
		memset(&e, 0, sizeof(e));
		e.cmd = RMNET_IOCTL_ADD_MUX_CHANNEL;
		e.u.mux.mux_id = i + 1;
		strncpy(e.u.mux.name, name, IFNAMSIZ - 1);
		int m = rmnet_ioctl(fd, &e);
		klog("data: %s (mux %d) -> link %d, ipa mux %d, up %d", name, i + 1, r, m, set_up(fd, name, 1500));
	}
	close(fd);
}


/*
 * /dev/access_token_id must stay 0666 (access_token:access_token): every
 * HarmonyOS process opens it to read its own token. Sometimes (seen on a
 * first boot) it ends up unreadable: then foundation sees itself as a
 * non-system caller and refuses to install SceneBoard for the new user, and the
 * phone never leaves the boot animation. Keep it right and log who broke it.
 */
/* keep /dev searchable (it was once left 0666 by the bug fixed in chmod_nodes) */
static void dev_dir_guard(void)
{
	for (;;) {
		struct stat st;
		if (stat("/dev", &st) == 0 && (st.st_mode & 0777) != 0755) {
			klog("/dev was %o, restoring 0755", st.st_mode & 0777);
			chmod("/dev", 0755);
		}
		sleep(5);
	}
}

static int insmod_one(const char *path)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	int r = syscall(__NR_finit_module, fd, "", 0) < 0 ? -errno : 0;
	close(fd);
	if (r && r != -EEXIST)
		klog("insmod %s: %d", path, r);
	return r;
}

static void load_vendor_modules(void)
{
	FILE *fp = fopen("/vendor/lib/modules/modules.load", "r");
	char line[256], path[320];
	int n = 0;
	if (!fp)
		return;
	while (fgets(line, sizeof(line), fp)) {
		size_t l = strlen(line);
		while (l > 0 && (line[l - 1] == '\n' || line[l - 1] == '\r' || line[l - 1] == ' '))
			line[--l] = 0;
		if (!l || line[0] == '#')
			continue;
		snprintf(path, sizeof(path), "/vendor/lib/modules/%s", line);
		if (access(path, F_OK) == 0 && insmod_one(path) == 0)
			n++;
	}
	fclose(fp);
	klog("loaded %d vendor kernel modules", n);
}

static void load_touch_modules(void)
{
	/* Load touchscreen stack in --pre-init (~3s) so ueventd sets /dev/input/event*
	 * to 0660 root:input long before multimodalinput starts (~8.5s) and watches
	 * /dev/input only for IN_CREATE (without IN_ATTRIB). */
	static const char *const mods[] = {
		"mmi_annotate.ko",
		"mmi_relay.ko",
		"mmi_info.ko",
		"sensors_class.ko",
		"touchscreen_mmi.ko",
		"focaltech_v3.ko",
		"bq25980_mmi_iio.ko",
		"mmi-smbcharger-iio.ko",
		"mmi_parallel_charger_iio.ko",
		"qpnp_adaptive_charge.ko",
	};
	char path[320];
	int n = 0;
	for (unsigned i = 0; i < sizeof(mods) / sizeof(mods[0]); i++) {
		snprintf(path, sizeof(path), "/vendor/lib/modules/%s", mods[i]);
		if (access(path, F_OK) == 0 && insmod_one(path) == 0)
			n++;
	}
	if (n > 0)
		klog("pre-init: loaded %d touchscreen modules", n);
}

static int read_rtc_epoch(long long *out)
{
	char buf[64];
	char *end = NULL;
	long long v;
	if (read_file("/sys/class/rtc/rtc0/since_epoch", buf, sizeof(buf)) < 0 || !buf[0])
		return -1;
	v = strtoll(buf, &end, 10);
	if (!end || *end != '\0' || v < 0)
		return -1;
	*out = v;
	return 0;
}

#define HMOS_CLOCK_PATH "/vendor/persist/time/hmos_clock"
#define HMOS_CLOCK_TMP  "/vendor/persist/time/hmos_clock.tmp"
#define MIN_VALID_EPOCH 1577836800LL /* 2020-01-01 00:00:00 UTC */
#define MAX_VALID_EPOCH 4000000000LL /* 2096-10-02 07:06:40 UTC */

static void clock_restore_once(long long *saved_offset_out, int *have_offset_out)
{
	char buf[128];
	long long saved_wall = 0, saved_offset = 0, rtc = 0, target = 0;
	struct timespec ts;
	int have_rtc = (read_rtc_epoch(&rtc) == 0);

	if (read_file(HMOS_CLOCK_PATH, buf, sizeof(buf)) < 0)
		return;
	if (sscanf(buf, "%lld %lld", &saved_wall, &saved_offset) < 1)
		return;

	if (have_rtc && saved_offset != 0) {
		long long cand = rtc + saved_offset;
		if (cand >= MIN_VALID_EPOCH && cand < MAX_VALID_EPOCH) {
			target = cand;
			if (saved_offset_out)
				*saved_offset_out = saved_offset;
			if (have_offset_out)
				*have_offset_out = 1;
		}
	}
	if (!target && saved_wall >= MIN_VALID_EPOCH && saved_wall < MAX_VALID_EPOCH)
		target = saved_wall;
	if (!target)
		return;

	if (clock_gettime(CLOCK_REALTIME, &ts) == 0 && (long long)ts.tv_sec < MIN_VALID_EPOCH) {
		struct timespec nts;
		nts.tv_sec = (time_t)target;
		nts.tv_nsec = 0;
		if (clock_settime(CLOCK_REALTIME, &nts) == 0)
			klog("clock: restored wall=%lld (rtc=%lld offset=%lld)", target, rtc, saved_offset);
		else
			klog("clock: settime(%lld) failed errno=%d", target, errno);
	}
}

static void clock_save(long long wall, long long offset)
{
	char buf[128];
	int fd, n;
	mkdir("/vendor/persist/time", 0755);
	fd = open(HMOS_CLOCK_TMP, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0)
		return;
	n = snprintf(buf, sizeof(buf), "%lld %lld\n", wall, offset);
	if (n > 0 && write(fd, buf, (size_t)n) == n) {
		fsync(fd);
		close(fd);
		rename(HMOS_CLOCK_TMP, HMOS_CLOCK_PATH);
	} else {
		close(fd);
		unlink(HMOS_CLOCK_TMP);
	}
}

static void clock_persist_worker(void)
{
	long long last_offset = 0, last_save_wall = 0;
	int have_saved = 0;

	clock_restore_once(&last_offset, &have_saved);
	for (;;) {
		struct timespec ts;
		long long rtc = 0;
		if (clock_gettime(CLOCK_REALTIME, &ts) == 0 && read_rtc_epoch(&rtc) == 0) {
			long long now = (long long)ts.tv_sec;
			if (now >= MIN_VALID_EPOCH && now < MAX_VALID_EPOCH) {
				long long off = now - rtc;
				long long doff = off - last_offset;
				long long dwall = now - last_save_wall;
				if (doff < 0) doff = -doff;
				if (dwall < 0) dwall = -dwall;
				if (!have_saved || doff >= 2 || dwall >= 60) {
					clock_save(now, off);
					if (!have_saved || doff >= 2)
						klog("clock: saved wall=%lld rtc=%lld offset=%lld", now, rtc, off);
					last_offset = off;
					last_save_wall = now;
					have_saved = 1;
				}
			} else if (have_saved) {
				clock_restore_once(&last_offset, &have_saved);
			}
		}
		sleep(5);
	}
}

static void setup_mot_wifi_mac(void)
{
	if (access("/vendor/persist/wlan_mac.bin", F_OK) == 0)
		return;
	FILE *f = fopen("/proc/cmdline", "r");
	if (!f)
		return;
	char buf[4096];
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = '\0';
	const char *p = strstr(buf, "wifimacaddr=");
	if (!p)
		return;
	p += 12;
	char m0[16] = {0}, m1[16] = {0};
	int i0 = 0, i1 = 0, which = 0;
	while (*p && *p != ' ' && *p != '\n') {
		if (*p == ',') {
			which = 1;
		} else if (*p != ':') {
			if (which == 0 && i0 < 12)
				m0[i0++] = *p;
			else if (which == 1 && i1 < 12)
				m1[i1++] = *p;
		}
		p++;
	}
	if (i0 != 12)
		return;
	FILE *out = fopen("/vendor/persist/wlan_mac.bin", "w");
	if (!out)
		return;
	fprintf(out, "Intf0MacAddress=%s\n", m0);
	if (i1 == 12)
		fprintf(out, "Intf1MacAddress=%s\n", m1);
	fprintf(out, "END\n");
	fclose(out);
	chmod("/vendor/persist/wlan_mac.bin", 0644);
	klog("wifi: wrote /vendor/persist/wlan_mac.bin (%s)", m0);
}

static void setup_mot_fsg(const char *slot)
{
	char dev[160], slotted[160];
	snprintf(slotted, sizeof(slotted), "/dev/block/by-name/fsg%s", slot);
	for (int i = 0; i < 50 && access(slotted, F_OK) != 0; i++)
		usleep(100000);
	mkdir("/dev/fsg_mnt", 0755);
	int r = mount(slotted, "/dev/fsg_mnt", "ext4", MS_RDONLY | MS_NOSUID | MS_NODEV, "");
	klog("fsg: mount %s on /dev/fsg_mnt -> %d (errno %d)", slotted, r, r ? errno : 0);
	if (r != 0 && errno != EBUSY) {
		resolve_part_dev("fsg", slot, dev, sizeof(dev));
		return;
	}
	list_dir_klog("/dev/fsg_mnt");
	list_dir_klog("/dev/fsg_mnt/fsg");

	const char *candidates[] = {
		"/dev/fsg_mnt/bangkkpvt_dsds_euapem.img.gz",
		"/dev/fsg_mnt/bangkkpvt_euapem.img.gz",
		"/dev/fsg_mnt/bangkkpvt_dsds_2.img.gz",
		"/dev/fsg_mnt/bangkkpvt_2.img.gz",
		"/dev/fsg_mnt/bangkkevt2_dsds_euapem.img.gz",
		"/dev/fsg_mnt/bangkkevt2_euapem.img.gz",
		"/dev/fsg_mnt/bangkkdvt2_dsds_euapem.img.gz",
		"/dev/fsg_mnt/bangkkdvt2_euapem.img.gz",
		"/dev/fsg_mnt/0.img.gz",
		NULL
	};
	char chosen[256] = {0};
	for (int i = 0; candidates[i]; i++) {
		if (access(candidates[i], R_OK) == 0) {
			snprintf(chosen, sizeof(chosen), "%s", candidates[i]);
			break;
		}
	}
	if (!chosen[0]) {
		const char *dirs[] = {"/dev/fsg_mnt/fsg", "/dev/fsg_mnt", NULL};
		for (int di = 0; dirs[di] && !chosen[0]; di++) {
			DIR *d = opendir(dirs[di]);
			struct dirent *de;
			while (d && (de = readdir(d)) != NULL) {
				size_t l = strlen(de->d_name);
				if (l > 7 && strcmp(de->d_name + l - 7, ".img.gz") == 0) {
					snprintf(chosen, sizeof(chosen), "%s/%s", dirs[di], de->d_name);
					if (strstr(de->d_name, "euapem"))
						break;
				}
			}
			if (d)
				closedir(d);
		}
	}
	if (!chosen[0]) {
		klog("fsg: no .img.gz found in /dev/fsg_mnt, falling back to raw partition");
		resolve_part_dev("fsg", slot, dev, sizeof(dev));
		return;
	}
	gzFile gz = gzopen(chosen, "rb");
	int out = open("/dev/fsg.bin", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (!gz || out < 0) {
		klog("fsg: open %s (gz=%p) or /dev/fsg.bin (fd=%d) failed", chosen, (void *)gz, out);
		if (gz)
			gzclose(gz);
		if (out >= 0)
			close(out);
		resolve_part_dev("fsg", slot, dev, sizeof(dev));
		return;
	}
	unsigned char buf[16384];
	int n;
	size_t total = 0;
	while ((n = gzread(gz, buf, sizeof(buf))) > 0) {
		if (write(out, buf, (size_t)n) != n)
			break;
		total += (size_t)n;
	}
	gzclose(gz);
	close(out);
	unlink("/dev/block/by-name/fsg");
	int sr = symlink("/dev/fsg.bin", "/dev/block/by-name/fsg");
	klog("fsg: decompressed %s -> /dev/fsg.bin (%zu bytes), symlink=%d", chosen, total, sr);
}

static void dump_kmsg_snapshot(const char *out_path)
{
	int k = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	int f = open(out_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (k >= 0 && f >= 0) {
		char line[1024];
		ssize_t n;
		while ((n = read(k, line, sizeof(line))) > 0)
			write(f, line, (size_t)n);
	}
	if (k >= 0)
		close(k);
	if (f >= 0) {
		fchmod(f, 0644);
		close(f);
	}
}

int main(int argc, char **argv)
{
	if (argc > 1 && strcmp(argv[1], "--pre-init") == 0) {
		char slot[16];
		detect_slot_suffix(slot, sizeof(slot));
		klog("pre-init: slot_suffix=%s", slot);
		mount_part("modem", "/vendor/firmware_mnt", "ext4", MS_RDONLY | MS_NOSUID | MS_NODEV, "");
		mount_part("persist", "/vendor/persist", "ext4", MS_NOSUID | MS_NODEV | MS_NOATIME, "");
		clock_restore_once(NULL, NULL);
		mount_part("dsp", "/vendor/dsp", "ext4", MS_RDONLY | MS_NOSUID | MS_NODEV, "");
		if (have("bt"))
			mount_part("bluetooth", "/vendor/bt_firmware", "ext4", MS_RDONLY | MS_NOSUID | MS_NODEV, "");
		setup_mot_fsg(slot);
		setup_mot_wifi_mac();
		if (access("/vendor/bin/bootanimation_patched", F_OK) == 0)
			mount("/vendor/bin/bootanimation_patched", "/system/bin/bootanimation", NULL, MS_BIND, NULL);
		if (access("/vendor/lib64/libtel_core_service_patched.z.so", F_OK) == 0)
			mount("/vendor/lib64/libtel_core_service_patched.z.so", "/system/lib64/libtel_core_service.z.so", NULL, MS_BIND, NULL);
		load_touch_modules();
		return 0;
	}
	char state[64];
	int r0, r = 0;
	int want_audio = have("audio"), want_wifi = have("wifi");
	int want_sensors = have("sensors"), want_bt = have("bt"), want_ril = have("ril");
	pid_t sensors = -1;
	int sensors_starts = 0;

	klog("start (audio %d, wifi %d, sensors %d, bt %d, ril %d)", want_audio, want_wifi, want_sensors, want_bt,
	     want_ril);
	system("/system/bin/hilog -b I -T CoreService >/dev/null 2>&1; /system/bin/hilog -b I -T CellularData >/dev/null 2>&1");
	load_vendor_modules();
	if (fork() == 0) {
		dev_dir_guard();
		_exit(0);
	}
	if (fork() == 0) {
		for (int attempt = 0; attempt < 40; attempt++) {
			DIR *dp = opendir("/proc");
			int done = 0;
			if (dp) {
				struct dirent *de;
				while ((de = readdir(dp)) != NULL) {
					if (de->d_name[0] < '0' || de->d_name[0] > '9')
						continue;
					char p[64], comm[64] = {0};
					snprintf(p, sizeof(p), "/proc/%s/comm", de->d_name);
					int cfd = open(p, O_RDONLY);
					if (cfd >= 0) {
						ssize_t n = read(cfd, comm, sizeof(comm) - 1);
						close(cfd);
						if (n > 0 && strncmp(comm, "usb_host", 8) == 0) {
							snprintf(p, sizeof(p), "/proc/%s/ns/mnt", de->d_name);
							int nsfd = open(p, O_RDONLY);
							if (nsfd >= 0 && setns(nsfd, CLONE_NEWNS) == 0) {
								mkdir("/dev/usb-ffs", 0771);
								mkdir("/dev/usb-ffs/mtp", 0775);
								chmod("/dev/usb-ffs/mtp", 0775);
								int mr = mount("mtp", "/dev/usb-ffs/mtp", "functionfs", 0,
									       "rmode=0777,fmode=0666,uid=2000,gid=2000");
								int err = errno;
								FILE *lf = fopen("/data/vendor/tmp/ffs_mtp.log", "w");
								if (lf) {
									fprintf(lf, "pid=%s mr=%d errno=%d ep0=%d\n",
										de->d_name, mr, err,
										access("/dev/usb-ffs/mtp/ep0", F_OK));
									fclose(lf);
								}
								chmod("/data/vendor/tmp/ffs_mtp.log", 0644);
								klog("usb_host ns(%s) mount ffs.mtp: mr=%d errno=%d",
								     de->d_name, mr, err);
								done = 1;
							}
							if (nsfd >= 0)
								close(nsfd);
							break;
						}
					}
				}
				closedir(dp);
			}
			if (done)
				break;
			usleep(250000);
		}
		_exit(0);
	}
	set_restart_levels();
	subsys_report("before");

	/* mount the bangkk firmware ("modem") partition (ext4) */
	mount_part("modem", "/vendor/firmware_mnt", "ext4", MS_RDONLY | MS_NOSUID | MS_NODEV, "");
	if (wait_path("/vendor/firmware_mnt/image", 30))
		klog("firmware partition not mounted at /vendor/firmware_mnt: remote processors cannot boot");
	if (want_sensors || want_wifi)
		mount_part("persist", "/vendor/persist", "ext4", MS_NOSUID | MS_NODEV | MS_NOATIME, "");
	else
		mount_part("persist", "/vendor/persist", "ext4", MS_NOSUID | MS_NODEV | MS_NOATIME, "");
	list_dir_klog("/vendor/persist");
	list_dir_klog("/vendor/persist/rfs");
	list_dir_klog("/vendor/persist/rfs/msm");
	list_dir_klog("/vendor/persist/rfs/msm/mpss");
	list_dir_klog("/vendor/persist/rfs/msm/mpss/mot_rfs");
	list_dir_klog("/vendor/persist/mdm");
	if (fork() == 0) {
		clock_persist_worker();
		_exit(0);
	}
	if (want_bt) {
		mount_part("bluetooth", "/vendor/bt_firmware", "ext4", MS_RDONLY | MS_NOSUID | MS_NODEV, "");
		list_dir_klog("/vendor/bt_firmware");
		list_dir_klog("/vendor/bt_firmware/image");
		chmod("/dev/ttyHS0", 0666);
		chmod("/dev/btpower", 0666);
	}

	/* pd-mapper reads the .jsn domain maps and tqftpserv serves files from
	 * the firmware partition: start them only now that it is mounted */
	signal(SIGCHLD, SIG_DFL);
	spawn("/vendor/bin/pd-mapper");
	spawn("/vendor/bin/tqftpserv");
	/* give qrtr-ns / rmtfs / tqftpserv / pd-mapper a moment to register */
	sleep(2);

	{
		char cmdline[2048] = {0};
		read_file("/proc/cmdline", cmdline, sizeof(cmdline));
		if (strstr(cmdline, "hmos.norproc=1")) {
			klog("hmos.norproc=1: remote processors left off");
			for (;;)
				pause();
		}
	}
	if (want_audio || want_sensors) {
		r = write_file("/sys/kernel/boot_adsp/boot", "1");
		klog("adsp boot request: %d", r);
	}
	if (want_ril) {
		/* the IPA hardware (mobile data path) only starts once userspace asks
		 * the driver to load its firmware (ipa_fws, from /vendor/firmware);
		 * Android's init does the same write. Without it rmnet_ipa0 never
		 * shows up. */
		for (int i = 0; i < 10 && access("/dev/ipa", F_OK); i++)
			sleep(1);
		klog("ipa: firmware load request -> %d", write_file("/dev/ipa", "1"));
	}
	int modem = -1;
	if (want_wifi) {
		modem = open("/dev/subsys_modem", O_RDONLY | O_CLOEXEC);
		klog("modem: open /dev/subsys_modem -> %d (errno %d)", modem, modem < 0 ? errno : 0);
		for (int i = 0; i < 30; i++) {
			find_subsys_state("modem", state, sizeof(state));
			if (!strcmp(state, "ONLINE"))
				break;
			sleep(1);
		}
	}
	subsys_report("after");
	if (fork() == 0) {
		sleep(10);
		dump_kmsg_snapshot("/dev/rproc_kmsg.log");
		system("/system/bin/hilog -x -T CoreService > /dev/core_hilog.log 2>&1; chmod 0644 /dev/core_hilog.log");
		sleep(20);
		dump_kmsg_snapshot("/dev/rproc_kmsg.log");
		_exit(0);
	}

	/* the ADSP sensors protection domain stalls (and the watchdog restarts the
	 * whole ADSP every ~40 s) unless a HLOS listener serves its files */
	if (want_sensors) {
		for (int i = 0; i < 20 && access("/dev/adsprpc-smd-secure", F_OK); i++)
			sleep(1);
		chmod_nodes("/dev", "adsprpc-smd", 0660);
		char *const argv[] = {"/vendor/bin/hexagonrpcd", "-f", "/dev/adsprpc-smd-secure", "-d", "adsp",
				      "-R", "/vendor/etc/sweet/hexagonrpc", "-s", NULL};
		sensors = spawn_argv(argv);
		sensors_starts = 1;
	}

	if (want_wifi) {
		/* the WLAN firmware (wlan_pd on the modem) can take a while to report
		 * ready; the host driver gives up after ~20 s, so ask again */
		for (int i = 0; i < 4; i++) {
			struct stat st;
			r = write_file("/dev/wlan", "ON");
			klog("wlan: /dev/wlan ON (try %d) -> %d", i + 1, r);
			if (r == 0 || stat("/sys/class/net/wlan0", &st) == 0)
				break;
			sleep(5);
		}
		for (int i = 0; i < 20; i++) {
			struct stat st;
			unsigned int idx = if_nametoindex("wlan0");
			if (stat("/sys/class/net/wlan0", &st) == 0 && idx > 0) {
				klog("wlan0 is up (ifindex=%u)", idx);
				/* Wait briefly for hdd_wlan_startup / p2p0 / nl80211 to settle
				 * before signaling wifi_host's WaitDriverStart(). */
				usleep(300000);
				int rfd = open("/dev/sweet_rdy_wlan0", O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0644);
				if (rfd >= 0) {
					close(rfd);
					chmod("/dev/sweet_rdy_wlan0", 0644);
					klog("wlan: signaled /dev/sweet_rdy_wlan0");
				}
				break;
			}
			sleep(1);
		}
	}

	if (want_audio) {
		/* the ADSP registers the sound card a few seconds after it boots: open
		 * the ALSA nodes to the audio HDI host (it does not run as root) */
		for (int i = 0; i < 30 && access("/dev/snd/controlC0", F_OK); i++)
			sleep(1);
		chmod_nodes("/dev/snd", "", 0666);
		char cards[256] = "";
		read_file("/proc/asound/cards", cards, sizeof(cards));
		klog("sound cards: %s", cards[0] ? cards : "none");
	}

	/* the data path can take a while (IPA firmware, modem): set it up in a
	 * child so nothing else waits for it */
	if (want_ril && want_wifi) {
		pid_t p = fork();
		if (p == 0) {
			setup_mobile_data();
			_exit(0);
		}
	}

	/* keep the modem reference (closing /dev/subsys_modem shuts the modem
	 * down), restart hexagonrpcd if it exits (e.g. across an ADSP restart),
	 * reap the helpers */
	for (;;) {
		int status;
		pid_t p = wait(&status);
		if (p < 0) {
			if (errno == ECHILD)
				pause();
			continue;
		}
		klog("pid %d exited (status 0x%x)", (int)p, status);
		if (p == sensors && sensors_starts < 50) {
			sleep(5);
			char *const argv[] = {"/vendor/bin/hexagonrpcd", "-f", "/dev/adsprpc-smd-secure", "-d", "adsp",
					      "-R", "/vendor/etc/sweet/hexagonrpc", "-s", NULL};
			sensors = spawn_argv(argv);
			sensors_starts++;
		}
	}
	(void)modem;
	(void)r0;
	return 0;
}
