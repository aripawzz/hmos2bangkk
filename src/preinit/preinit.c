/*
 * hmos-preinit: first process on the Redmi Note 10 Pro (sweet) when booting
 * the HarmonyOS 5.x userspace.
 *
 *  1. mounts proc/sysfs/devtmpfs temporarily
 *  2. finds the Android "super" partition and parses its LP metadata
 *  3. creates one dm-linear device per logical partition (system, vendor,
 *     chip_prod, sys_prod, cust, ...) -- they become /dev/block/dm-N in
 *     the order listed in the metadata; the mapping is written to kmsg and
 *     to /hmos_dm.txt so fstab.required can be checked against it
 *  4. forks a logger that copies /dev/kmsg to <cache>/hmos/kmsg-N.log so
 *     the boot log survives a crash/reboot (read it back from recovery)
 *  5. unmounts everything and execs the real HarmonyOS /bin/init_early as PID 1
 *
 * License: GPL-2.0
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/dm-ioctl.h>
#include <linux/fs.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <linux/reboot.h>
#include <linux/input.h>
#include <sys/reboot.h>
#include <zlib.h>

#define REAL_INIT "/bin/init_early"
#define TWRP_ARCHIVE "/twrp.cpio.gz"
#define LP_RESERVED 4096
#define LP_GEOMETRY_MAGIC 0x616c4467u
#define LP_HEADER_MAGIC 0x414C5030u
#define LP_ATTR_READONLY 1u
#define MAX_PARTS 32

static int kfd = -1;
static FILE *mapf;
static FILE *fstab;

/* logical partition -> HarmonyOS mount point (first-stage, read-only) */
static const struct { const char *name, *mnt, *flags; } hm_mounts[] = {
	{ "system",    "/usr",       "wait,required" },
	{ "vendor",    "/vendor",    "wait,required" },
	{ "chip_prod", "/chip_prod", "wait,required,nofail" },
	{ "sys_prod",  "/sys_prod",  "wait,required,nofail" },
	{ "cust",      "/cust",      "wait,required,nofail" },
	{ "patch",     "/patch_hw",  "wait,required,nofail" },
	{ "version",   "/version",   "wait,required,nofail" },
	{ "preload",   "/preload",   "wait,required,nofail" },
};

static char slot_suffix[8];

static void detect_slot_suffix(void)
{
	char cmd[2048] = {0};
	int fd = open("/proc/cmdline", O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return;
	ssize_t n = read(fd, cmd, sizeof(cmd) - 1);
	close(fd);
	if (n <= 0)
		return;
	const char *p = strstr(cmd, "androidboot.slot_suffix=");
	if (p) {
		p += strlen("androidboot.slot_suffix=");
		size_t i = 0;
		while (i + 1 < sizeof(slot_suffix) && p[i] && p[i] != ' ' && p[i] != '\n')
			slot_suffix[i] = p[i], i++;
		slot_suffix[i] = 0;
	}
}

static void fstab_add(const char *name, unsigned mn)
{
	for (size_t i = 0; i < sizeof(hm_mounts) / sizeof(hm_mounts[0]); i++) {
		const char *base = hm_mounts[i].name;
		size_t blen = strlen(base);
		int match = !strcmp(name, base) ||
			    (slot_suffix[0] && !strncmp(name, base, blen) &&
			     !strcmp(name + blen, slot_suffix));
		if (match && fstab)
			fprintf(fstab, "/dev/block/dm-%u %s erofs ro %s\n", mn,
				hm_mounts[i].mnt, hm_mounts[i].flags);
	}
}

static void klog(const char *fmt, ...)
{
	char buf[512];
	int n = snprintf(buf, sizeof(buf), "<3>hmos-preinit: ");
	va_list ap;
	va_start(ap, fmt);
	n += vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(buf) - 2)
		n = sizeof(buf) - 2;
	buf[n++] = '\n';
	if (kfd >= 0)
		write(kfd, buf, n);
}

#pragma pack(push, 1)
struct lp_geometry {
	uint32_t magic, struct_size;
	uint8_t checksum[32];
	uint32_t metadata_max_size, metadata_slot_count, logical_block_size;
};
struct lp_table_desc { uint32_t offset, num_entries, entry_size; };
struct lp_header {
	uint32_t magic;
	uint16_t major, minor;
	uint32_t header_size;
	uint8_t header_checksum[32];
	uint32_t tables_size;
	uint8_t tables_checksum[32];
	struct lp_table_desc partitions, extents, groups, block_devices;
};
struct lp_partition {
	char name[36];
	uint32_t attributes, first_extent_index, num_extents, group_index;
};
struct lp_extent {
	uint64_t num_sectors;
	uint32_t target_type;
	uint64_t target_data;
	uint32_t target_source;
};
#pragma pack(pop)

static int find_super(char *devpath, size_t len)
{
	DIR *d = opendir("/sys/class/block");
	struct dirent *e;
	char p[300], buf[1024];
	if (!d)
		return -1;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.')
			continue;
		snprintf(p, sizeof(p), "/sys/class/block/%s/uevent", e->d_name);
		int fd = open(p, O_RDONLY);
		if (fd < 0)
			continue;
		ssize_t n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		if (n <= 0)
			continue;
		buf[n] = 0;
		if (strstr(buf, "PARTNAME=super\n")) {
			snprintf(devpath, len, "/dev/%s", e->d_name);
			closedir(d);
			return 0;
		}
	}
	closedir(d);
	return -1;
}

static int dm_ctl = -1;

static void dm_init(struct dm_ioctl *io, size_t size, const char *name)
{
	memset(io, 0, size);
	io->version[0] = DM_VERSION_MAJOR;
	io->version[1] = 0;
	io->version[2] = 0;
	io->data_size = size;
	io->data_start = sizeof(*io);
	strncpy(io->name, name, sizeof(io->name) - 1);
}

static int dm_create_linear(const char *name, int ro, const char *super_mm,
			    struct lp_extent *ext, uint32_t n_ext, unsigned *minor_out)
{
	char buf[16384];
	struct dm_ioctl *io = (struct dm_ioctl *)buf;
	uint64_t start = 0;

	dm_init(io, sizeof(buf), name);
	if (ioctl(dm_ctl, DM_DEV_CREATE, io)) {
		klog("DM_DEV_CREATE %s: %s", name, strerror(errno));
		return -1;
	}
	*minor_out = minor(io->dev);

	dm_init(io, sizeof(buf), name);
	if (ro)
		io->flags |= DM_READONLY_FLAG;
	char *p = buf + sizeof(*io);
	char *end = buf + sizeof(buf);
	for (uint32_t i = 0; i < n_ext; i++) {
		struct dm_target_spec *ts = (struct dm_target_spec *)p;
		char *params = p + sizeof(*ts);
		memset(ts, 0, sizeof(*ts));
		ts->sector_start = start;
		ts->length = ext[i].num_sectors;
		if (ext[i].target_type == 0) {
			strcpy(ts->target_type, "linear");
			snprintf(params, end - params, "%s %llu", super_mm,
				 (unsigned long long)ext[i].target_data);
		} else {
			strcpy(ts->target_type, "zero");
			params[0] = 0;
		}
		size_t l = sizeof(*ts) + strlen(params) + 1;
		l = (l + 7) & ~(size_t)7;
		ts->next = l;
		p += l;
		start += ext[i].num_sectors;
		io->target_count++;
	}
	if (ioctl(dm_ctl, DM_TABLE_LOAD, io)) {
		klog("DM_TABLE_LOAD %s: %s", name, strerror(errno));
		return -1;
	}
	dm_init(io, sizeof(buf), name);
	if (ioctl(dm_ctl, DM_DEV_SUSPEND, io)) { /* resume */
		klog("DM resume %s: %s", name, strerror(errno));
		return -1;
	}
	return 0;
}

static int map_super(void)
{
	char super[64];
	struct stat st;
	if (find_super(super, sizeof(super))) {
		klog("super partition not found");
		return -1;
	}
	int fd = open(super, O_RDONLY);
	if (fd < 0 || fstat(fd, &st)) {
		klog("open %s: %s", super, strerror(errno));
		return -1;
	}
	char super_mm[32];
	snprintf(super_mm, sizeof(super_mm), "%u:%u", major(st.st_rdev), minor(st.st_rdev));

	struct lp_geometry g;
	if (pread(fd, &g, sizeof(g), LP_RESERVED) != sizeof(g) || g.magic != LP_GEOMETRY_MAGIC) {
		klog("bad LP geometry on %s", super);
		return -1;
	}
	/* primary metadata slot 0: reserved + geometry + backup geometry */
	off_t moff = LP_RESERVED + 2 * 4096;
	char *meta = malloc(g.metadata_max_size);
	if (!meta || pread(fd, meta, g.metadata_max_size, moff) != (ssize_t)g.metadata_max_size) {
		klog("cannot read LP metadata");
		return -1;
	}
	struct lp_header *h = (struct lp_header *)meta;
	if (h->magic != LP_HEADER_MAGIC) {
		klog("bad LP header magic");
		return -1;
	}
	char *tables = meta + h->header_size;
	klog("super=%s (%s) LP v%u.%u, %u partitions", super, super_mm, h->major,
	     h->minor, h->partitions.num_entries);

	dm_ctl = open("/dev/mapper/control", O_RDWR);
	if (dm_ctl < 0) {
		mknod("/dev/device-mapper", S_IFCHR | 0600, makedev(10, 236));
		dm_ctl = open("/dev/device-mapper", O_RDWR);
	}
	if (dm_ctl < 0) {
		klog("no device-mapper control: %s", strerror(errno));
		return -1;
	}
	mapf = fopen("/hmos_dm.txt", "w");
	mkdir("/etc", 0755);
	fstab = fopen("/etc/fstab.required", "w");
	if (fstab)
		fprintf(fstab, "# generated by hmos-preinit from the super LP metadata\n");
	for (uint32_t i = 0; i < h->partitions.num_entries; i++) {
		struct lp_partition *pt = (struct lp_partition *)(tables + h->partitions.offset +
								 i * h->partitions.entry_size);
		char name[37];
		memcpy(name, pt->name, 36);
		name[36] = 0;
		if (!pt->num_extents)
			continue;
		struct lp_extent ext[64];
		uint32_t n = pt->num_extents > 64 ? 64 : pt->num_extents;
		for (uint32_t k = 0; k < n; k++)
			memcpy(&ext[k], tables + h->extents.offset +
					    (pt->first_extent_index + k) * h->extents.entry_size,
			       sizeof(struct lp_extent));
		unsigned mn = 0;
		if (!dm_create_linear(name, pt->attributes & LP_ATTR_READONLY, super_mm, ext, n, &mn)) {
			klog("mapped %s -> dm-%u (%u extents)", name, mn, n);
			if (mapf)
				fprintf(mapf, "%s dm-%u\n", name, mn);
			fstab_add(name, mn);
		}
	}
	if (mapf)
		fclose(mapf);
	if (fstab)
		fclose(fstab);
	free(meta);
	close(fd);
	return 0;
}

/* ---- persistent kmsg logger on the cache partition ---- */
static int find_part(const char *name, char *devpath, size_t len)
{
	DIR *d = opendir("/sys/class/block");
	struct dirent *e;
	char p[300], buf[1024], want[64];
	snprintf(want, sizeof(want), "PARTNAME=%s\n", name);
	if (!d)
		return -1;
	while ((e = readdir(d))) {
		snprintf(p, sizeof(p), "/sys/class/block/%s/uevent", e->d_name);
		int fd = open(p, O_RDONLY);
		if (fd < 0)
			continue;
		ssize_t n = read(fd, buf, sizeof(buf) - 1);
		close(fd);
		if (n > 0) {
			buf[n] = 0;
			if (strstr(buf, want)) {
				snprintf(devpath, len, "/dev/%s", e->d_name);
				closedir(d);
				return 0;
			}
		}
	}
	closedir(d);
	return -1;
}

/*
 * Diagnostics snapshots: run HarmonyOS's own tools inside its root
 * (/proc/1/root) and store their output next to the kernel log, so every
 * test boot also yields decoded hilog, process list, devices and dumpers.
 */
static int snap_dir = -1;
/* kept light on purpose: heavy dumpers (hidumper RenderService, bm/aa dump,
 * screenshots, kernel stacks of every thread) caused visible hitches and are
 * not needed once the system boots */
static const char *snap_cmds[][9] = {
	{ "ps.txt", "/system/bin/ps", "-ef", NULL },
	{ "threads.txt", "/system/bin/sh", "-c",
	  "top -H -b -n 1 -m 40; for p in $(pidof composer_host render_service riladapter_host audio_host "
	  "foundation); do echo fds $p $(cat /proc/$p/comm) $(ls /proc/$p/fd | wc -l); done", NULL },
	{ "dev.txt", "/system/bin/ls", "-lZ", "/dev/dri", "/dev/binder", "/dev/graphics", "/dev/input", NULL },
	{ "param.txt", "/system/bin/param", "get", NULL },
	{ "sa.txt", "/system/bin/hidumper", "-ls", NULL },
	{ "mounts.txt", "/system/bin/cat", "/proc/mounts", NULL },
	{ "gpu.txt", "/system/bin/ls", "-lZ", "/dev/kgsl-3d0", "/dev/ion", "/vendor/firmware", NULL },
	{ "hw.txt", "/system/bin/sh", "-c",
	  "cat /proc/asound/cards; ls /sys/class/net; for s in /sys/bus/msm_subsys/devices/*; do "
	  "echo $s $(cat $s/name) $(cat $s/state); done; ls /vendor/firmware_mnt/image | head -80; "
	  "ls -R /vendor/bt_firmware | head -40; "
	  "ps -ef | grep -E 'qrtr|rmtfs|tqftp|pd-mapper|sweet-rproc|hexagonrpc' | grep -v grep", NULL },
};

/* kernel stack + wchan of every task: shows where services are stuck */
static void dump_stacks(int round)
{
	char name[64], path[96], buf[4096];
	snprintf(name, sizeof(name), "snap%d-stacks.txt", round);
	int out = openat(snap_dir, name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (out < 0)
		return;
	DIR *d = opendir("/hmosproc");
	struct dirent *e;
	while (d && (e = readdir(d))) {
		if (e->d_name[0] < '1' || e->d_name[0] > '9')
			continue;
		char tdir[64];
		snprintf(tdir, sizeof(tdir), "/hmosproc/%s/task", e->d_name);
		DIR *td = opendir(tdir);
		struct dirent *t;
		while (td && (t = readdir(td))) {
			if (t->d_name[0] < '1' || t->d_name[0] > '9')
				continue;
			const char *files[] = { "comm", "wchan", "stack" };
			dprintf(out, "== pid %s tid %s\n", e->d_name, t->d_name);
			for (int i = 0; i < 3; i++) {
				snprintf(path, sizeof(path), "%s/%s/%s", tdir, t->d_name, files[i]);
				int fd = open(path, O_RDONLY | O_CLOEXEC);
				if (fd < 0)
					continue;
				ssize_t n = read(fd, buf, sizeof(buf) - 1);
				close(fd);
				if (n > 0) {
					buf[n] = 0;
					dprintf(out, "%s: %s%s", files[i], buf, buf[n - 1] == '\n' ? "" : "\n");
				}
			}
		}
		if (td)
			closedir(td);
	}
	if (d)
		closedir(d);
	close(out);
}

static void run_snapshot(int round)
{
	static int proc_ok;
	if (!proc_ok) {
		mkdir("/hmosproc", 0700);
		proc_ok = (mount("proc", "/hmosproc", "proc", 0, NULL) == 0);
		if (!proc_ok)
			return;
	}
	for (size_t i = 0; i < sizeof(snap_cmds) / sizeof(snap_cmds[0]); i++) {
		char name[64];
		snprintf(name, sizeof(name), "snap%d-%s", round, snap_cmds[i][0]);
		int fd = openat(snap_dir, name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
		if (fd < 0)
			continue;
		pid_t pid = fork();
		if (pid == 0) {
			dup2(fd, 1);
			dup2(fd, 2);
			if (chroot("/hmosproc/1/root") || chdir("/"))
				_exit(126);
			char *const env[] = { "PATH=/system/bin:/vendor/bin", "LD_LIBRARY_PATH=", NULL };
			execve(snap_cmds[i][1], (char *const *)&snap_cmds[i][1], env);
			_exit(127);
		}
		/* give each tool at most 20 s */
		for (int t = 0; pid > 0 && t < 200; t++) {
			if (waitpid(pid, NULL, WNOHANG) == pid) {
				pid = 0;
				break;
			}
			usleep(100000);
		}
		if (pid > 0) {
			kill(pid, SIGKILL);
			waitpid(pid, NULL, 0);
		}
		fsync(fd);
		close(fd);
	}
}

/* hmos.autorecovery=N: after N s reboot into recovery so the logs can be
 * pulled with adb without anyone pressing buttons (unattended bring-up) */
static int autorecovery_secs;

/* ---------------- boot verbose (hmos.verbose=1) ---------------- */
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include "hmos_text.h"

static int verbose_on;
static int kms_fd = -1;

#define VLINES 160
#define VLINE_LEN 220
static char vring[VLINES][VLINE_LEN];
static int vhead, vcount, vdirty;

static void vpush(const char *s)
{
	snprintf(vring[vhead], VLINE_LEN, "%s", s);
	vhead = (vhead + 1) % VLINES;
	if (vcount < VLINES)
		vcount++;
	vdirty = 1;
}

/* kmsg record: "pri,seq,usec,flags;message\n KEY=VAL..." */
static void vparse_kmsg(const char *rec, ssize_t n)
{
	char buf[512];
	const char *semi = memchr(rec, ';', n);
	if (!semi)
		return;
	unsigned long long usec = 0;
	sscanf(rec, "%*d,%*d,%llu", &usec);
	const char *msg = semi + 1;
	/* boot finished: tell the composer to drop the overlay */
	if (memmem(rec, n, "bootevent.boot.completed", 24)) {
		int d = open("/hmosproc/1/root/dev/hmos_verbose_done", O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
		if (d >= 0) {
			fchmod(d, 0644);
			close(d);
		}
	}
	const char *end = memchr(msg, '\n', n - (msg - rec));
	int len = end ? (int)(end - msg) : (int)(n - (msg - rec));
	if (len > (int)sizeof(buf) - 32)
		len = sizeof(buf) - 32;
	/* skip the noisiest kernel chatter */
	if (memmem(msg, len, "avc:", 4) || memmem(msg, len, "GTP-INF", 7) || memmem(msg, len, "audit", 5) ||
	    memmem(msg, len, "QG-K", 4) || memmem(msg, len, "smblib", 6) || memmem(msg, len, "bq2597x", 7) ||
	    (len > 5 && !memcmp(msg, "[drm:", 5)) ||
	    memmem(msg, len, "CameraDaemon", 12) || memmem(msg, len, "starttime:", 10) ||
	    memmem(msg, len, "init_context_static", 19))
		return;
	snprintf(buf, sizeof(buf), "[%5llu.%03llu] %.*s", usec / 1000000, (usec / 1000) % 1000, len, msg);
	vpush(buf);
}

static size_t vtext(char *out, size_t cap)
{
	size_t o = 0;
	for (int i = 0; i < vcount && o + VLINE_LEN + 2 < cap; i++) {
		int idx = (vhead - vcount + i + VLINES) % VLINES;
		size_t l = strlen(vring[idx]);
		memcpy(out + o, vring[idx], l);
		o += l;
		out[o++] = '\n';
	}
	out[o] = 0;
	return o;
}

struct kms_state {
	int ok, gave_up, fails, modeset_done, front;
	uint32_t conn, crtc, pitch, w, h;
	uint32_t fb[2], handle[2];
	uint64_t size;
	uint8_t *map[2];
	struct drm_mode_modeinfo mode;
};
static struct kms_state kms;

static int kms_setup(void)
{
	struct drm_mode_card_res res = {0};
	if (ioctl(kms_fd, DRM_IOCTL_MODE_GETRESOURCES, &res))
		return -1;
	uint32_t conns[16] = {0}, crtcs[16] = {0}, encs[16] = {0};
	if (res.count_connectors > 16 || res.count_crtcs > 16 || res.count_encoders > 16)
		return -1;
	res.connector_id_ptr = (uintptr_t)conns;
	res.crtc_id_ptr = (uintptr_t)crtcs;
	res.encoder_id_ptr = (uintptr_t)encs;
	res.count_fbs = 0;
	if (ioctl(kms_fd, DRM_IOCTL_MODE_GETRESOURCES, &res))
		return -1;
	for (uint32_t i = 0; i < res.count_connectors; i++) {
		struct drm_mode_get_connector c = {0};
		c.connector_id = conns[i];
		if (ioctl(kms_fd, DRM_IOCTL_MODE_GETCONNECTOR, &c))
			continue;
		if (c.connection != 1 || c.count_modes == 0)
			continue;
		struct drm_mode_modeinfo modes[32];
		uint32_t cenc[8];
		uint32_t nmodes = c.count_modes > 32 ? 32 : c.count_modes;
		struct drm_mode_get_connector c2 = {0};
		c2.connector_id = conns[i];
		c2.count_modes = nmodes;
		c2.modes_ptr = (uintptr_t)modes;
		c2.count_encoders = c.count_encoders > 8 ? 8 : c.count_encoders;
		c2.encoders_ptr = (uintptr_t)cenc;
		if (ioctl(kms_fd, DRM_IOCTL_MODE_GETCONNECTOR, &c2))
			continue;
		kms.mode = modes[0];
		for (uint32_t m = 0; m < nmodes; m++)
			if (modes[m].type & DRM_MODE_TYPE_PREFERRED) {
				kms.mode = modes[m];
				break;
			}
		uint32_t enc_id = c2.encoder_id ? c2.encoder_id : (c2.count_encoders ? cenc[0] : 0);
		struct drm_mode_get_encoder e = {0};
		e.encoder_id = enc_id;
		if (enc_id && ioctl(kms_fd, DRM_IOCTL_MODE_GETENCODER, &e) == 0) {
			kms.crtc = e.crtc_id;
			if (!kms.crtc)
				for (uint32_t k = 0; k < res.count_crtcs; k++)
					if (e.possible_crtcs & (1u << k)) {
						kms.crtc = crtcs[k];
						break;
					}
		}
		if (!kms.crtc && res.count_crtcs)
			kms.crtc = crtcs[0];
		kms.conn = conns[i];
		break;
	}
	if (!kms.conn || !kms.crtc)
		return -1;
	kms.w = kms.mode.hdisplay;
	kms.h = kms.mode.vdisplay;
	/* two scanout buffers: draw into the hidden one, then flip */
	for (int b = 0; b < 2; b++) {
		struct drm_mode_create_dumb cd = {0};
		cd.width = kms.w;
		cd.height = kms.h;
		cd.bpp = 32;
		if (ioctl(kms_fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd))
			return -1;
		kms.handle[b] = cd.handle;
		kms.pitch = cd.pitch;
		kms.size = cd.size;
		struct drm_mode_fb_cmd fb = {0};
		fb.width = kms.w;
		fb.height = kms.h;
		fb.pitch = kms.pitch;
		fb.bpp = 32;
		fb.depth = 24;
		fb.handle = cd.handle;
		if (ioctl(kms_fd, DRM_IOCTL_MODE_ADDFB, &fb))
			return -1;
		kms.fb[b] = fb.fb_id;
		struct drm_mode_map_dumb md = {0};
		md.handle = cd.handle;
		if (ioctl(kms_fd, DRM_IOCTL_MODE_MAP_DUMB, &md))
			return -1;
		kms.map[b] = mmap(NULL, kms.size, PROT_READ | PROT_WRITE, MAP_SHARED, kms_fd, md.offset);
		if (kms.map[b] == MAP_FAILED)
			return -1;
		memset(kms.map[b], 0, kms.size);
	}
	kms.front = 1;
	kms.ok = 1;
	klog("verbose: %ux%u on crtc %u connector %u", kms.w, kms.h, kms.crtc, kms.conn);
	return 0;
}

/*
 * For a short window after the composer takes over, turn on DRM atomic
 * debugging so a rejected commit says why in kmsg.
 */
static time_t drm_dbg_until;
static void drm_debug_set(const char *v)
{
	int fd = open("/hmosproc/1/root/sys/module/drm/parameters/debug", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		write(fd, v, strlen(v));
		close(fd);
	}
}
static void drm_debug_window(int secs)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	drm_dbg_until = t.tv_sec + secs;
	drm_debug_set("0x14"); /* KMS | ATOMIC */
}
static void drm_debug_tick(const struct timespec *now)
{
	if (drm_dbg_until && now->tv_sec >= drm_dbg_until) {
		drm_debug_set("0");
		drm_dbg_until = 0;
		klog("verbose: drm debug window closed");
	}
}

/* draw on the panel until the HarmonyOS composer owns the display */
static void kms_draw(const char *text)
{
	if (kms_fd < 0 || kms.gave_up)
		return;
	if (!kms.ok && kms_setup()) {
		kms.gave_up = 1;
		return;
	}
	/* while someone else holds master only probe once a second */
	if (kms.fails >= 5 && (++kms.fails % 10) != 0)
		return;
	if (ioctl(kms_fd, DRM_IOCTL_SET_MASTER, 0)) {
		if (kms.fails < 5 && ++kms.fails == 5) {
			klog("verbose: display master taken by the HarmonyOS composer (errno %d), handing over", errno);
			drm_debug_window(30);
		}
		return;
	}
	if (kms.fails >= 5) {
		klog("verbose: got the display back, redrawing");
		kms.modeset_done = 0; /* the composer changed the plane setup */
	}
	kms.fails = 0;
	int back = kms.front ^ 1;
	uint8_t *map = kms.map[back];
	memset(map, 0, kms.size);
	hmos_draw_screen(map, kms.pitch, kms.w, kms.h, text, 0);
	if (!kms.modeset_done) {
		/* first frame: one real mode set (replaces the bootloader splash) */
		struct drm_mode_crtc c = {0};
		c.crtc_id = kms.crtc;
		c.fb_id = kms.fb[back];
		c.set_connectors_ptr = (uintptr_t)&kms.conn;
		c.count_connectors = 1;
		c.mode = kms.mode;
		c.mode_valid = 1;
		if (ioctl(kms_fd, DRM_IOCTL_MODE_SETCRTC, &c) == 0)
			kms.modeset_done = 1;
	} else {
		/* afterwards just swap buffers: no blanking, no tearing */
		struct drm_mode_crtc_page_flip pf = {0};
		pf.crtc_id = kms.crtc;
		pf.fb_id = kms.fb[back];
		for (int t = 0; t < 20; t++) {
			if (ioctl(kms_fd, DRM_IOCTL_MODE_PAGE_FLIP, &pf) == 0 || errno != EBUSY)
				break;
			usleep(5000);
		}
	}
	kms.front = back;
	ioctl(kms_fd, DRM_IOCTL_DROP_MASTER, 0);
}

static void verbose_flush(void)
{
	static char text[VLINES * (VLINE_LEN + 1) + 1];
	if (!vdirty)
		return;
	vdirty = 0;
	size_t n = vtext(text, sizeof(text));
	/* the composer reads this file and overlays it on every frame */
	int fd = open("/hmosproc/1/root/dev/hmos_verbose", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) {
		write(fd, text, n);
		fchmod(fd, 0644);
		close(fd);
	}
	kms_draw(text);
}

/* hilog flow control drops most of SceneBoard's lines (window, display
 * power, lock screen): switch it off for the debug stream */
static void hilog_flowctrl_off(void)
{
	static const char *const modes[] = { "pidoff", "domainoff" };
	for (int i = 0; i < 2; i++) {
		pid_t pid = fork();
		if (pid == 0) {
			int nfd = open("/dev/null", O_RDWR);
			if (nfd >= 0) {
				dup2(nfd, 1);
				dup2(nfd, 2);
			}
			if (chroot("/hmosproc/1/root") || chdir("/"))
				_exit(126);
			char *const argv[] = { "/system/bin/hilog", "-Q", (char *)modes[i], NULL };
			char *const env[] = { "PATH=/system/bin:/vendor/bin", NULL };
			execve(argv[0], argv, env);
			_exit(127);
		}
		if (pid > 0)
			waitpid(pid, NULL, 0);
	}
}

/* continuous decoded hilog into the per-boot directory */
static pid_t hilog_pid = -1;
static char hilog_cur[64];
static int hilog_capped = 0;
#define HILOG_STREAM_MAX_BYTES (1536 * 1024)

static void hilog_stream_tick(void)
{
	if (hilog_capped)
		return;
	if (hilog_pid > 0) {
		struct stat st;
		if (snap_dir >= 0 && hilog_cur[0] &&
		    fstatat(snap_dir, hilog_cur, &st, 0) == 0 &&
		    st.st_size >= HILOG_STREAM_MAX_BYTES) {
			klog("hilog stream reached %lld bytes, stopping", (long long)st.st_size);
			kill(hilog_pid, SIGKILL);
			waitpid(hilog_pid, NULL, 0);
			hilog_pid = -1;
			hilog_capped = 1;
			return;
		}
		if (waitpid(hilog_pid, NULL, WNOHANG) == 0)
			return;
		hilog_pid = -1;
	}
	if (snap_dir < 0)
		return;
	hilog_flowctrl_off();
	static int seq;
	snprintf(hilog_cur, sizeof(hilog_cur), "hilog-stream-%d.txt", seq++);
	int fd = openat(snap_dir, hilog_cur, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0)
		return;
	pid_t pid = fork();
	if (pid == 0) {
		dup2(fd, 1);
		dup2(fd, 2);
		if (chroot("/hmosproc/1/root") || chdir("/"))
			_exit(126);
		char *const argv[] = { "/system/bin/hilog", NULL };
		char *const env[] = { "PATH=/system/bin:/vendor/bin", NULL };
		execve(argv[0], argv, env);
		_exit(127);
	}
	close(fd);
	hilog_pid = pid;
}

static void start_logger(void)
{
	char dev[64], path[128];
	const char *log_part = "metadata";
	if (find_part("metadata", dev, sizeof(dev))) {
		if (find_part("cache", dev, sizeof(dev))) {
			klog("no metadata/cache partition, persistent log disabled");
			return;
		}
		log_part = "cache";
	}
	mkdir("/hmoslog", 0700);
	if (mount(dev, "/hmoslog", "ext4", MS_NOATIME | MS_NOSUID | MS_NODEV, NULL) &&
	    mount(dev, "/hmoslog", "f2fs", MS_NOATIME | MS_NOSUID | MS_NODEV, NULL)) {
		klog("mount %s failed: %s", log_part, strerror(errno));
		return;
	}
	mkdir("/hmoslog/hmos", 0700);
	if (autorecovery_secs) {
		/* unattended mode: if the previous boot never reached its planned
		 * reboot (kernel panic, hang, watchdog), go straight to recovery so
		 * the logs can be collected instead of looping */
		if (access("/hmoslog/hmos/boot_inflight", F_OK) == 0) {
			int m = open("/hmoslog/hmos/PREVIOUS_BOOT_CRASHED", O_WRONLY | O_CREAT | O_TRUNC, 0600);
			if (m >= 0)
				close(m);
			unlink("/hmoslog/hmos/boot_inflight");
			sync();
			klog("autorecovery: previous boot did not finish, rebooting to recovery");
			syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
				LINUX_REBOOT_CMD_RESTART2, "recovery");
		}
		int f = open("/hmoslog/hmos/boot_inflight", O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if (f >= 0) {
			fsync(f);
			close(f);
		}
	}
	int idx = 0;
	for (idx = 0; idx < 4; idx++) {
		snprintf(path, sizeof(path), "/hmoslog/hmos/kmsg-%d.log", idx);
		if (access(path, F_OK))
			break;
	}
	if (idx == 4) { /* rotate: keep small on metadata (16 MB) */
		idx = 0;
		snprintf(path, sizeof(path), "/hmoslog/hmos/kmsg-0.log");
	}
	int out = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	int in = open("/dev/kmsg", O_RDONLY | O_CLOEXEC);
	if (out < 0 || in < 0) {
		klog("logger open failed");
		return;
	}
	klog("persistent log: %s:/hmos/kmsg-%d.log", log_part, idx);
	/* per-boot directory for the diagnostics snapshots */
	char sdir[128];
	snprintf(sdir, sizeof(sdir), "/hmoslog/hmos/boot-%d", idx);
	mkdir(sdir, 0700);
	snap_dir = open(sdir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	pid_t pid = fork();
	if (pid == 0) {
		/* double fork so init_early never has to wait for us directly */
		if (fork())
			_exit(0);
		setsid();
		mkdir("/hmosproc", 0700);
		mount("proc", "/hmosproc", "proc", 0, NULL);
		char line[8192];
		unsigned lines = 0;
		int dirty = 0;
		struct timespec last_flush = {0}, last_hilog = {0};
		/* snapshot schedule (seconds after the logger started) */
		static const int snap_at[] = { 40, 150, 600 };
		int next_snap = 0;
		struct timespec t0, now;
		clock_gettime(CLOCK_MONOTONIC, &t0);
		for (;;) {
			clock_gettime(CLOCK_MONOTONIC, &now);
			if (snap_dir >= 0 && next_snap < (int)(sizeof(snap_at) / sizeof(snap_at[0])) &&
			    now.tv_sec - t0.tv_sec >= snap_at[next_snap]) {
				run_snapshot(next_snap);
				next_snap++;
			}
			drm_debug_tick(&now);
			if (autorecovery_secs && now.tv_sec - t0.tv_sec >= autorecovery_secs) {
				klog("autorecovery: %d s elapsed, final snapshot then reboot to recovery", autorecovery_secs);
				if (snap_dir >= 0)
					run_snapshot(9);
				fdatasync(out);
				unlink("/hmoslog/hmos/boot_inflight");
				sync();
				syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2,
					LINUX_REBOOT_CMD_RESTART2, "recovery");
				autorecovery_secs = 0; /* refused: keep logging */
			}
			/* verbose overlay: up to 10 refreshes per second (page-flipped) */
			if (verbose_on) {
				long ms = (now.tv_sec - last_flush.tv_sec) * 1000 + (now.tv_nsec - last_flush.tv_nsec) / 1000000;
				if (ms >= 100) {
					verbose_flush();
					last_flush = now;
				}
			}
			/* decoded hilog stream, (re)started every 5 s once hilogd is up */
			if (now.tv_sec - t0.tv_sec >= 12 && now.tv_sec - last_hilog.tv_sec >= 5) {
				hilog_stream_tick();
				last_hilog = now;
			}
			struct pollfd pfd = { .fd = in, .events = POLLIN };
			if (poll(&pfd, 1, verbose_on ? 100 : 1000) == 0) {
				/* idle for 1s: make sure the tail of the log is on disk */
				if (dirty) {
					fdatasync(out);
					dirty = 0;
				}
				continue;
			}
			ssize_t n = read(in, line, sizeof(line));
			if (n < 0) {
				if (errno == EPIPE || errno == EINTR)
					continue;
				usleep(100000);
				continue;
			}
			write(out, line, n);
			if (verbose_on)
				vparse_kmsg(line, n);
			dirty = 1;
			if (++lines % 20 == 0) {
				fdatasync(out);
				dirty = 0;
			}
		}
	}
	waitpid(pid, NULL, 0);
	close(in);
	close(out);
	umount2("/hmoslog", MNT_DETACH);
}

/*
 * Off-mode charging: with a charger plugged in, "power off" makes the PMIC
 * start the phone again and the bootloader passes androidboot.mode=charger.
 * Android shows its charging screen then; booting HarmonyOS here would look
 * like the phone rebooted instead of switching off. Stay in a minimal loop
 * (screen off, charging continues in hardware): unplugging the charger powers
 * the phone off, holding the power key for 1.5 s boots HarmonyOS.
 */
static int read_int_file(const char *p)
{
	char b[16] = {0};
	int fd = open(p, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	int n = read(fd, b, sizeof(b) - 1);
	close(fd);
	return n > 0 ? atoi(b) : -1;
}

static int charger_online(void)
{
	static const char *nodes[] = {
		"/sys/class/power_supply/usb/online", "/sys/class/power_supply/usb/present",
		"/sys/class/power_supply/ac/online", "/sys/class/power_supply/dc/online",
	};
	int seen = 0;
	for (unsigned i = 0; i < sizeof(nodes) / sizeof(nodes[0]); i++) {
		int v = read_int_file(nodes[i]);
		if (v > 0)
			return 1;
		if (v == 0)
			seen = 1;
	}
	return seen ? 0 : 1; /* unknown: assume plugged in */
}

static void charger_load_modules(void)
{
	FILE *f = fopen("/hmos_dm.txt", "r");
	if (!f)
		return;
	char line[128], dev[64] = {0};
	char target[32];
	snprintf(target, sizeof(target), "vendor%s", slot_suffix);
	while (fgets(line, sizeof(line), f)) {
		char name[64], dm[32];
		if (sscanf(line, "%63s %31s", name, dm) == 2 &&
		    (!strcmp(name, target) || !strcmp(name, "vendor"))) {
			snprintf(dev, sizeof(dev), "/dev/%s", dm);
			if (access(dev, F_OK) != 0)
				snprintf(dev, sizeof(dev), "/dev/block/%s", dm);
			break;
		}
	}
	fclose(f);
	if (!dev[0])
		return;
	mkdir("/vendor", 0755);
	if (mount(dev, "/vendor", "erofs", MS_RDONLY, NULL) != 0) {
		klog("charger: mount %s on /vendor failed: %s", dev, strerror(errno));
		return;
	}
	static const char *const mods[] = {
		"/vendor/lib/modules/bq25980_mmi_iio.ko",
		"/vendor/lib/modules/mmi-smbcharger-iio.ko",
		"/vendor/lib/modules/mmi_parallel_charger_iio.ko",
		"/vendor/lib/modules/qpnp_adaptive_charge.ko",
	};
	for (unsigned i = 0; i < sizeof(mods) / sizeof(mods[0]); i++) {
		int mfd = open(mods[i], O_RDONLY | O_CLOEXEC);
		if (mfd < 0)
			continue;
		if (syscall(__NR_finit_module, mfd, "", 0) != 0 && errno != EEXIST)
			klog("charger: finit_module %s: %s", mods[i], strerror(errno));
		close(mfd);
	}
	usleep(300000);
}

static void charger_fill_rect(uint8_t *base, int stride, int w, int h,
			      int x0, int y0, int x1, int y1, uint32_t color)
{
	if (x0 < 0) x0 = 0;
	if (y0 < 0) y0 = 0;
	if (x1 > w) x1 = w;
	if (y1 > h) y1 = h;
	for (int y = y0; y < y1; y++) {
		uint32_t *line = (uint32_t *)(base + (size_t)y * stride);
		for (int x = x0; x < x1; x++)
			line[x] = color;
	}
}

static void charger_draw_centered(uint8_t *base, int stride, int w, int h,
				  int y, const char *s, uint32_t color, int scale)
{
	int len = (int)strlen(s);
	int gw = 8 * scale;
	int x = (w - len * gw) / 2;
	for (int i = 0; i < len; i++)
		hmos_draw_char_s(base, stride, w, h, x + i * gw, y, (unsigned char)s[i], color, scale);
}

static void charger_blank_screen(void)
{
	if (kms_fd < 0 || !kms.ok || !kms.modeset_done)
		return;
	if (ioctl(kms_fd, DRM_IOCTL_SET_MASTER, 0) == 0) {
		struct drm_mode_crtc c = {0};
		c.crtc_id = kms.crtc;
		c.fb_id = 0;
		ioctl(kms_fd, DRM_IOCTL_MODE_SETCRTC, &c);
		ioctl(kms_fd, DRM_IOCTL_DROP_MASTER, 0);
	}
	kms.modeset_done = 0;
}

static void charger_draw(int cap)
{
	if (kms_fd < 0) {
		kms_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
		if (kms_fd < 0)
			return;
	}
	if (!kms.ok && kms_setup()) {
		close(kms_fd);
		kms_fd = -1;
		return;
	}
	if (ioctl(kms_fd, DRM_IOCTL_SET_MASTER, 0))
		return;

	int back = kms.front ^ 1;
	uint8_t *map = kms.map[back];
	int w = kms.w, h = kms.h;
	memset(map, 0, kms.size);

	if (cap < 0) cap = 0;
	if (cap > 100) cap = 100;

	/* Centered battery icon */
	int bw = 260, bh = 440, border = 10;
	int bx = (w - bw) / 2;
	int by = (h - bh) / 2 - 120;
	int nw = 96, nh = 22;
	int nx = (w - nw) / 2;
	int ny = by - nh - 4;

	uint32_t frame_col = 0xFFE0E0E0;
	uint32_t fill_col = cap >= 20 ? 0xFF2ECC71 : (cap >= 10 ? 0xFFF39C12 : 0xFFE74C3C);

	/* Terminal nub + outer border */
	charger_fill_rect(map, kms.pitch, w, h, nx, ny, nx + nw, ny + nh, frame_col);
	charger_fill_rect(map, kms.pitch, w, h, bx, by, bx + bw, by + bh, frame_col);
	charger_fill_rect(map, kms.pitch, w, h, bx + border, by + border,
			  bx + bw - border, by + bh - border, 0xFF000000);

	/* Inner fill bar */
	int pad = border + 10;
	int max_fh = bh - 2 * pad;
	int fh = (max_fh * cap) / 100;
	if (fh > 0) {
		charger_fill_rect(map, kms.pitch, w, h,
				  bx + pad, by + bh - pad - fh,
				  bx + bw - pad, by + bh - pad, fill_col);
	}

	char pct[16];
	snprintf(pct, sizeof(pct), "%d%%", cap);
	charger_draw_centered(map, kms.pitch, w, h, by + bh + 60, pct, 0xFFFFFFFF, 6);
	charger_draw_centered(map, kms.pitch, w, h, by + bh + 190,
			      cap >= 100 ? "Full" : "Charging", fill_col, 3);
	charger_draw_centered(map, kms.pitch, w, h, h - 140,
			      "Hold Power to boot", 0xFF888888, 2);

	if (!kms.modeset_done) {
		struct drm_mode_crtc c = {0};
		c.crtc_id = kms.crtc;
		c.fb_id = kms.fb[back];
		c.set_connectors_ptr = (uintptr_t)&kms.conn;
		c.count_connectors = 1;
		c.mode = kms.mode;
		c.mode_valid = 1;
		if (ioctl(kms_fd, DRM_IOCTL_MODE_SETCRTC, &c) == 0)
			kms.modeset_done = 1;
	} else {
		struct drm_mode_crtc_page_flip pf = {0};
		pf.crtc_id = kms.crtc;
		pf.fb_id = kms.fb[back];
		for (int t = 0; t < 20; t++) {
			if (ioctl(kms_fd, DRM_IOCTL_MODE_PAGE_FLIP, &pf) == 0 || errno != EBUSY)
				break;
			usleep(5000);
		}
	}
	kms.front = back;
	ioctl(kms_fd, DRM_IOCTL_DROP_MASTER, 0);
}

static void charger_mode(void)
{
	klog("androidboot.mode=charger: off-mode charging (unplug = power off, hold power = boot)");
	charger_load_modules();
	int fds[16], nfd = 0;
	for (int i = 0; i < 16 && nfd < 16; i++) {
		char p[32];
		snprintf(p, sizeof(p), "/dev/input/event%d", i);
		int fd = open(p, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
		if (fd >= 0)
			fds[nfd++] = fd;
	}
	struct timespec down = {0}, screen_on = {0};
	clock_gettime(CLOCK_MONOTONIC, &screen_on);
	int pressed = 0, unplugged = 0, disp_on = 1, last_cap = -2;
	for (;;) {
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		int cap = read_int_file("/sys/class/power_supply/battery/capacity");
		if (disp_on) {
			long on_ms = (now.tv_sec - screen_on.tv_sec) * 1000 +
				     (now.tv_nsec - screen_on.tv_nsec) / 1000000;
			if (on_ms >= 8000) {
				charger_blank_screen();
				disp_on = 0;
			} else if (cap != last_cap || !kms.modeset_done) {
				charger_draw(cap);
				last_cap = cap;
			}
		}

		struct pollfd pf[16];
		for (int i = 0; i < nfd; i++) {
			pf[i].fd = fds[i];
			pf[i].events = POLLIN;
			pf[i].revents = 0;
		}
		poll(pf, nfd, 500);
		for (int i = 0; i < nfd; i++) {
			struct input_event ev;
			while (read(fds[i], &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
				if (ev.type == EV_KEY && ev.code == KEY_POWER) {
					pressed = ev.value != 0;
					if (pressed) {
						clock_gettime(CLOCK_MONOTONIC, &down);
						clock_gettime(CLOCK_MONOTONIC, &screen_on);
						if (!disp_on) {
							disp_on = 1;
							last_cap = -2;
						}
					}
				}
			}
		}
		if (pressed) {
			clock_gettime(CLOCK_MONOTONIC, &now);
			long ms = (now.tv_sec - down.tv_sec) * 1000 + (now.tv_nsec - down.tv_nsec) / 1000000;
			if (ms >= 1500) {
				klog("power key held: booting HarmonyOS");
				sync();
				syscall(__NR_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_RESTART, NULL);
			}
		}
		if (!charger_online()) {
			if (++unplugged >= 4) {
				klog("charger unplugged: powering off");
				sync();
				syscall(__NR_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_POWER_OFF, NULL);
			}
		} else {
			unplugged = 0;
		}
	}
}

static int gz_read_full(gzFile gz, void *buf, size_t n)
{
	uint8_t *p = (uint8_t *)buf;
	while (n > 0) {
		unsigned chunk = n > 65536 ? 65536u : (unsigned)n;
		int r = gzread(gz, p, chunk);
		if (r <= 0)
			return -1;
		p += r;
		n -= (size_t)r;
	}
	return 0;
}

static unsigned long parse_hex8(const char *s)
{
	unsigned long v = 0;
	for (int i = 0; i < 8; i++) {
		char c = s[i];
		v <<= 4;
		if (c >= '0' && c <= '9') v |= (unsigned long)(c - '0');
		else if (c >= 'a' && c <= 'f') v |= (unsigned long)(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F') v |= (unsigned long)(c - 'A' + 10);
	}
	return v;
}

static void mkdir_parents(char *path)
{
	for (char *p = path + 1; *p; p++) {
		if (*p == '/') {
			*p = 0;
			mkdir(path, 0755);
			*p = '/';
		}
	}
}

static void rm_old_rootfs(const char *dir, dev_t root_dev, const char *keep_name)
{
	DIR *d = opendir(dir);
	if (!d)
		return;
	struct dirent *e;
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		if (keep_name && !strcmp(e->d_name, keep_name))
			continue;
		char p[PATH_MAX];
		snprintf(p, sizeof(p), "%s/%s", !strcmp(dir, "/") ? "" : dir, e->d_name);
		struct stat st;
		if (lstat(p, &st) != 0 || st.st_dev != root_dev)
			continue;
		if (S_ISDIR(st.st_mode)) {
			rm_old_rootfs(p, root_dev, NULL);
			rmdir(p);
		} else {
			unlink(p);
		}
	}
	closedir(d);
}

static int is_recovery_boot(const char *cmdline)
{
	if (strstr(cmdline, "androidboot.mode=charger"))
		return 0;
	if (strstr(cmdline, "hmos.recovery=1") || strstr(cmdline, "androidboot.mode=recovery"))
		return 1;
	/* On A/B boot-v3 devices without a dedicated recovery partition (Moto G84 / bangkk),
	 * ABL passes androidboot.force_normal_boot=1 for normal boots and omits it for recovery. */
	if (strstr(cmdline, "androidboot.force_normal_boot=1") == NULL)
		return 1;
	return 0;
}

static void boot_twrp(char **argv)
{
	klog("recovery boot detected: extracting " TWRP_ARCHIVE);
	umask(0);
	mkdir("/twrp_root", 0755);
	if (mount("tmpfs", "/twrp_root", "tmpfs", 0, "size=512m,mode=0755") != 0) {
		klog("mount /twrp_root tmpfs failed: %s", strerror(errno));
		return;
	}
	gzFile gz = gzopen(TWRP_ARCHIVE, "rb");
	if (!gz) {
		klog("gzopen " TWRP_ARCHIVE " failed: %s", strerror(errno));
		umount2("/twrp_root", MNT_DETACH);
		return;
	}
	static uint8_t io_buf[65536];
	int count = 0;
	int ok = 0;
	for (;;) {
		char hdr[110];
		if (gz_read_full(gz, hdr, 110) != 0) {
			klog("cpio truncated header at entry %d", count);
			break;
		}
		if (memcmp(hdr, "070701", 6) != 0) {
			klog("cpio bad magic at entry %d", count);
			break;
		}
		mode_t mode = (mode_t)parse_hex8(hdr + 14);
		uid_t uid = (uid_t)parse_hex8(hdr + 22);
		gid_t gid = (gid_t)parse_hex8(hdr + 30);
		size_t filesize = (size_t)parse_hex8(hdr + 54);
		unsigned rdevmaj = (unsigned)parse_hex8(hdr + 78);
		unsigned rdevmin = (unsigned)parse_hex8(hdr + 86);
		size_t namesize = (size_t)parse_hex8(hdr + 94);
		if (namesize == 0 || namesize > 4096) {
			klog("cpio bad namesize %zu", namesize);
			break;
		}
		char name[4096];
		if (gz_read_full(gz, name, namesize) != 0)
			break;
		name[namesize - 1] = 0;
		size_t npad = (4 - ((110 + namesize) & 3)) & 3;
		if (npad && gz_read_full(gz, io_buf, npad) != 0)
			break;
		if (!strcmp(name, "TRAILER!!!")) {
			ok = 1;
			break;
		}
		const char *rel = name;
		while (*rel == '/' || (rel[0] == '.' && rel[1] == '/'))
			rel += (*rel == '/') ? 1 : 2;
		char full[PATH_MAX];
		snprintf(full, sizeof(full), "/twrp_root/%s", rel);
		if (*rel) {
			mkdir_parents(full);
			if (S_ISDIR(mode)) {
				mkdir(full, mode & 07777);
				chmod(full, mode & 07777);
				chown(full, uid, gid);
			} else if (S_ISLNK(mode)) {
				char *target = (char *)malloc(filesize + 1);
				if (!target || gz_read_full(gz, target, filesize) != 0) {
					free(target);
					break;
				}
				target[filesize] = 0;
				unlink(full);
				symlink(target, full);
				lchown(full, uid, gid);
				free(target);
			} else if (S_ISREG(mode)) {
				unlink(full);
				int fd = open(full, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode & 07777);
				size_t rem = filesize;
				int werr = 0;
				while (rem > 0) {
					size_t ch = rem > sizeof(io_buf) ? sizeof(io_buf) : rem;
					if (gz_read_full(gz, io_buf, ch) != 0) {
						werr = 1;
						break;
					}
					if (fd >= 0)
						(void)write(fd, io_buf, ch);
					rem -= ch;
				}
				if (fd >= 0) {
					fchmod(fd, mode & 07777);
					fchown(fd, uid, gid);
					close(fd);
				}
				if (werr)
					break;
			} else if (S_ISCHR(mode) || S_ISBLK(mode) || S_ISFIFO(mode)) {
				unlink(full);
				mknod(full, mode, makedev(rdevmaj, rdevmin));
				chmod(full, mode & 07777);
				chown(full, uid, gid);
			} else if (filesize > 0) {
				size_t rem = filesize;
				while (rem > 0) {
					size_t ch = rem > sizeof(io_buf) ? sizeof(io_buf) : rem;
					if (gz_read_full(gz, io_buf, ch) != 0)
						break;
					rem -= ch;
				}
			}
		} else if (filesize > 0) {
			size_t rem = filesize;
			while (rem > 0) {
				size_t ch = rem > sizeof(io_buf) ? sizeof(io_buf) : rem;
				if (gz_read_full(gz, io_buf, ch) != 0)
					break;
				rem -= ch;
			}
		}
		size_t dpad = (4 - (filesize & 3)) & 3;
		if (dpad && gz_read_full(gz, io_buf, dpad) != 0)
			break;
		count++;
	}
	gzclose(gz);
	struct stat ist;
	if (!ok || lstat("/twrp_root/init", &ist) != 0) {
		klog("TWRP extraction failed (ok=%d count=%d), falling back to HarmonyOS", ok, count);
		umount2("/twrp_root", MNT_DETACH);
		rmdir("/twrp_root");
		unlink(TWRP_ARCHIVE);
		return;
	}
	klog("TWRP extracted (%d entries), switching root to TWRP /init", count);
	if (kfd >= 0) {
		close(kfd);
		kfd = -1;
	}
	umount2("/dev", MNT_DETACH);
	umount2("/sys", MNT_DETACH);
	umount2("/proc", MNT_DETACH);

	struct stat rst;
	if (stat("/", &rst) == 0)
		rm_old_rootfs("/", rst.st_dev, "twrp_root");

	if (chdir("/twrp_root") == 0 &&
	    mount(".", "/", NULL, MS_MOVE, NULL) == 0 &&
	    chroot(".") == 0 &&
	    chdir("/") == 0) {
		argv[0] = "/init";
		execv("/init", argv);
	}
	/* Should never reach here */
	for (;;)
		pause();
}

int main(int argc, char **argv)
{
	(void)argc;
	mkdir("/proc", 0755);
	mkdir("/sys", 0755);
	mkdir("/dev", 0755);
	mount("proc", "/proc", "proc", 0, NULL);
	mount("sysfs", "/sys", "sysfs", 0, NULL);
	mount("devtmpfs", "/dev", "devtmpfs", 0, "mode=0755");
	kfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	klog("starting (HarmonyOS userspace on bangkk, stage 1)");

	char cmdline[2048] = {0};
	int cfd = open("/proc/cmdline", O_RDONLY | O_CLOEXEC);
	if (cfd >= 0) {
		read(cfd, cmdline, sizeof(cmdline) - 1);
		close(cfd);
	}

	if (is_recovery_boot(cmdline) && access(TWRP_ARCHIVE, R_OK) == 0) {
		boot_twrp(argv);
	} else if (access(TWRP_ARCHIVE, F_OK) == 0) {
		/* Normal/charger boot: free ~26 MiB initramfs RAM immediately */
		unlink(TWRP_ARCHIVE);
	}

	detect_slot_suffix();

	/* devtmpfs needs a moment for UFS partitions on some boots */
	char tmp[64];
	for (int i = 0; i < 50 && find_super(tmp, sizeof(tmp)); i++)
		usleep(100000);

	map_super();

	/* boot verbose: hmos.verbose=1 on the kernel command line */
	verbose_on = strstr(cmdline, "hmos.verbose=1") != NULL;
	const char *ar = strstr(cmdline, "hmos.autorecovery=");
	if (ar)
		autorecovery_secs = atoi(ar + strlen("hmos.autorecovery="));
	if (verbose_on) {
		kms_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
		if (kms_fd >= 0)
			ioctl(kms_fd, DRM_IOCTL_DROP_MASTER, 0); /* first opener becomes master: give it back */
		klog("boot verbose on (kms fd %d)", kms_fd);
	}
	start_logger();

	if (strstr(cmdline, "androidboot.mode=charger") && !strstr(cmdline, "hmos.charger=boot"))
		charger_mode();

	klog("handing over to " REAL_INIT);
	if (kfd >= 0)
		close(kfd);
	umount2("/dev", MNT_DETACH);
	umount2("/sys", MNT_DETACH);
	umount2("/proc", MNT_DETACH);

	argv[0] = "/init";
	execv(REAL_INIT, argv);
	/* should never get here */
	kfd = open("/dev/kmsg", O_WRONLY);
	klog("exec " REAL_INIT " failed: %s", strerror(errno));
	for (;;)
		pause();
}
