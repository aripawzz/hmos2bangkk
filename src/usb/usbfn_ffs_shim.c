/*
 * FunctionFS (ffs.mtp) shim for OpenHarmony's libusb_ddk_device.z.so.
 *
 * Huawei's libusb_ddk_device.z.so hardcodes the out-of-tree f_generic kernel
 * driver (/dev/functionfs/%s.ep%d, /config/usb_gadget/g1/functions/f_generic.*).
 * Qualcomm SM6375 (bangkk) uses standard Linux ConfigFS + FunctionFS
 * (CONFIG_USB_CONFIGFS_F_FS=y, /dev/usb-ffs/mtp/ep*).
 *
 * This library implements the UsbFn* DDK API used by usb_host
 * (libusbfn.z.so, libusbfn_mtp_interface_service_1.0.z.so,
 * libusb_interface_service_1.1.z.so) directly over /dev/usb-ffs/mtp.
 */

#define _GNU_SOURCE
#include <dlfcn.h>
#include <endian.h>
#include <errno.h>
#ifndef htole16
#define htole16(x) ((uint16_t)(x))
#define htole32(x) ((uint32_t)(x))
#define le16toh(x) ((uint16_t)(x))
#endif
#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <linux/usb/functionfs.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_PIPES 3
#define EP_DIR_IN 0x80
#define EP_DIR_OUT 0x00

/* OpenHarmony UsbFn enums & structs (matching aarch64 ABI) */
typedef enum {
	USBFN_STATE_BIND = 0,
	USBFN_STATE_UNBIND = 1,
	USBFN_STATE_ENABLE = 2,
	USBFN_STATE_DISABLE = 3,
	USBFN_STATE_SETUP = 4,
	USBFN_STATE_SUSPEND = 5,
	USBFN_STATE_RESUME = 6,
} UsbFnEventType;

typedef enum {
	USB_REQUEST_COMPLETED = 0,
	USB_REQUEST_ERROR = 1,
	USB_REQUEST_CANCELLED = 2,
} UsbFnRequestStatus;

struct UsbFnCtrlRequest {
	uint8_t requestType;
	uint8_t request;
	uint16_t value;
	uint16_t index;
	uint16_t length;
} __attribute__((packed));

struct UsbFnEvent {
	struct UsbFnCtrlRequest *setup;
	UsbFnEventType type;
	uint32_t pad;
	void *context;
};

struct UsbFnPipeInfo {
	uint32_t id;
	uint32_t type;
	uint32_t dir;
	uint16_t maxPacketSize;
	uint8_t interval;
	uint8_t pad;
};

struct UsbFnInterfaceInfo {
	uint8_t index;
	uint8_t numPipes;
	uint8_t interfaceClass;
	uint8_t interfaceSubClass;
	uint8_t interfaceProtocol;
	uint8_t configIndex;
	uint8_t pad[2];
};

struct UsbFnInterface {
	void *object;
	struct UsbFnInterfaceInfo info;
};

struct UsbFnRequest {
	void *obj;                  /* +0 */
	void *reserved0;            /* +8 */
	void *reserved1;            /* +16 */
	uint8_t *buf;               /* +24 */
	uint32_t length;            /* +32 */
	uint32_t type;              /* +36: 1=TX, 2=RX */
	UsbFnRequestStatus status;  /* +40 */
	uint32_t actual;            /* +44 */
	void (*complete)(uint8_t pipe, struct UsbFnRequest *req); /* +48 */
	void *context;              /* +56 */
	/* internal fields (+64..111) */
	struct UsbFnRequest *next;  /* +64 */
	struct UsbFnRequest *prev;  /* +72 */
	uint8_t pipe;               /* +80 */
	int fd;                     /* +84 */
	void *orig_buf;             /* +88 */
	uint32_t buf_len;           /* +96 */
	void *iface;                /* +104 */
};

typedef void (*UsbFnEventCallback)(struct UsbFnEvent *event);

/* FunctionFS v2 descriptors for MTP/PTP (3 endpoints: Bulk IN, Bulk OUT, Int IN) */
struct ffs_mtp_descs {
	struct usb_functionfs_descs_head_v2 header;
	uint32_t fs_count;
	uint32_t hs_count;
	uint32_t ss_count;
	struct {
		struct usb_interface_descriptor intf;
		struct usb_endpoint_descriptor_no_audio bulk_in;
		struct usb_endpoint_descriptor_no_audio bulk_out;
		struct usb_endpoint_descriptor_no_audio intr_in;
	} __attribute__((packed)) fs_descs;
	struct {
		struct usb_interface_descriptor intf;
		struct usb_endpoint_descriptor_no_audio bulk_in;
		struct usb_endpoint_descriptor_no_audio bulk_out;
		struct usb_endpoint_descriptor_no_audio intr_in;
	} __attribute__((packed)) hs_descs;
	struct {
		struct usb_interface_descriptor intf;
		struct usb_endpoint_descriptor_no_audio bulk_in;
		struct usb_ss_ep_comp_descriptor bulk_in_comp;
		struct usb_endpoint_descriptor_no_audio bulk_out;
		struct usb_ss_ep_comp_descriptor bulk_out_comp;
		struct usb_endpoint_descriptor_no_audio intr_in;
		struct usb_ss_ep_comp_descriptor intr_in_comp;
	} __attribute__((packed)) ss_descs;
} __attribute__((packed));

static const struct ffs_mtp_descs g_mtp_descs = {
	.header = {
		.magic = htole32(FUNCTIONFS_DESCRIPTORS_MAGIC_V2),
		.length = htole32(sizeof(g_mtp_descs)),
		.flags = htole32(FUNCTIONFS_HAS_FS_DESC | FUNCTIONFS_HAS_HS_DESC | FUNCTIONFS_HAS_SS_DESC),
	},
	.fs_count = htole32(4),
	.hs_count = htole32(4),
	.ss_count = htole32(7),
	.fs_descs = {
		.intf = {
			.bLength = sizeof(struct usb_interface_descriptor),
			.bDescriptorType = USB_DT_INTERFACE,
			.bInterfaceNumber = 0,
			.bAlternateSetting = 0,
			.bNumEndpoints = 3,
			.bInterfaceClass = USB_CLASS_STILL_IMAGE,
			.bInterfaceSubClass = 1,
			.bInterfaceProtocol = 1,
			.iInterface = 1,
		},
		.bulk_in = {
			.bLength = USB_DT_ENDPOINT_SIZE,
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 1 | USB_DIR_IN,
			.bmAttributes = USB_ENDPOINT_XFER_BULK,
			.wMaxPacketSize = htole16(64),
			.bInterval = 0,
		},
		.bulk_out = {
			.bLength = USB_DT_ENDPOINT_SIZE,
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 1 | USB_DIR_OUT,
			.bmAttributes = USB_ENDPOINT_XFER_BULK,
			.wMaxPacketSize = htole16(64),
			.bInterval = 0,
		},
		.intr_in = {
			.bLength = USB_DT_ENDPOINT_SIZE,
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 2 | USB_DIR_IN,
			.bmAttributes = USB_ENDPOINT_XFER_INT,
			.wMaxPacketSize = htole16(28),
			.bInterval = 6,
		},
	},
	.hs_descs = {
		.intf = {
			.bLength = sizeof(struct usb_interface_descriptor),
			.bDescriptorType = USB_DT_INTERFACE,
			.bInterfaceNumber = 0,
			.bAlternateSetting = 0,
			.bNumEndpoints = 3,
			.bInterfaceClass = USB_CLASS_STILL_IMAGE,
			.bInterfaceSubClass = 1,
			.bInterfaceProtocol = 1,
			.iInterface = 1,
		},
		.bulk_in = {
			.bLength = USB_DT_ENDPOINT_SIZE,
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 1 | USB_DIR_IN,
			.bmAttributes = USB_ENDPOINT_XFER_BULK,
			.wMaxPacketSize = htole16(512),
			.bInterval = 0,
		},
		.bulk_out = {
			.bLength = USB_DT_ENDPOINT_SIZE,
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 1 | USB_DIR_OUT,
			.bmAttributes = USB_ENDPOINT_XFER_BULK,
			.wMaxPacketSize = htole16(512),
			.bInterval = 0,
		},
		.intr_in = {
			.bLength = USB_DT_ENDPOINT_SIZE,
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 2 | USB_DIR_IN,
			.bmAttributes = USB_ENDPOINT_XFER_INT,
			.wMaxPacketSize = htole16(28),
			.bInterval = 6,
		},
	},
	.ss_descs = {
		.intf = {
			.bLength = sizeof(struct usb_interface_descriptor),
			.bDescriptorType = USB_DT_INTERFACE,
			.bInterfaceNumber = 0,
			.bAlternateSetting = 0,
			.bNumEndpoints = 3,
			.bInterfaceClass = USB_CLASS_STILL_IMAGE,
			.bInterfaceSubClass = 1,
			.bInterfaceProtocol = 1,
			.iInterface = 1,
		},
		.bulk_in = {
			.bLength = USB_DT_ENDPOINT_SIZE,
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 1 | USB_DIR_IN,
			.bmAttributes = USB_ENDPOINT_XFER_BULK,
			.wMaxPacketSize = htole16(1024),
			.bInterval = 0,
		},
		.bulk_in_comp = {
			.bLength = USB_DT_SS_EP_COMP_SIZE,
			.bDescriptorType = USB_DT_SS_ENDPOINT_COMP,
			.bMaxBurst = 6,
			.bmAttributes = 0,
			.wBytesPerInterval = 0,
		},
		.bulk_out = {
			.bLength = USB_DT_ENDPOINT_SIZE,
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 1 | USB_DIR_OUT,
			.bmAttributes = USB_ENDPOINT_XFER_BULK,
			.wMaxPacketSize = htole16(1024),
			.bInterval = 0,
		},
		.bulk_out_comp = {
			.bLength = USB_DT_SS_EP_COMP_SIZE,
			.bDescriptorType = USB_DT_SS_ENDPOINT_COMP,
			.bMaxBurst = 6,
			.bmAttributes = 0,
			.wBytesPerInterval = 0,
		},
		.intr_in = {
			.bLength = USB_DT_ENDPOINT_SIZE,
			.bDescriptorType = USB_DT_ENDPOINT,
			.bEndpointAddress = 2 | USB_DIR_IN,
			.bmAttributes = USB_ENDPOINT_XFER_INT,
			.wMaxPacketSize = htole16(28),
			.bInterval = 6,
		},
		.intr_in_comp = {
			.bLength = USB_DT_SS_EP_COMP_SIZE,
			.bDescriptorType = USB_DT_SS_ENDPOINT_COMP,
			.bMaxBurst = 0,
			.bmAttributes = 0,
			.wBytesPerInterval = htole16(28),
		},
	},
};

struct ffs_mtp_strings {
	struct usb_functionfs_strings_head header;
	struct {
		uint16_t code;
		char str1[sizeof("MTP")];
	} __attribute__((packed)) lang0;
} __attribute__((packed));

static const struct ffs_mtp_strings g_mtp_strings = {
	.header = {
		.magic = htole32(FUNCTIONFS_STRINGS_MAGIC),
		.length = htole32(sizeof(g_mtp_strings)),
		.str_count = htole32(1),
		.lang_count = htole32(1),
	},
	.lang0 = {
		.code = htole16(0x0409),
		.str1 = "MTP",
	},
};

struct pipe_queue {
	int fd;
	uint8_t pipe_id;
	uint32_t dir;
	pthread_t thread;
	int running;
	volatile int alive;
	pthread_mutex_t lock;
	pthread_cond_t cond;
	struct UsbFnRequest *head;
	struct UsbFnRequest *tail;
};

struct ffs_device {
	/* Match OHOS struct UsbFnDevice ABI: numInterfaces at +24 */
	void *object;               /* +0 */
	const char *udcName;        /* +8 */
	const char *devName;        /* +16 */
	uint8_t numInterfaces;      /* +24 */
	uint8_t pad_dev[7];         /* +25..31 */
	int ep0_fd;
	int state;
	int last_setup_dir;
	struct UsbFnInterface iface;
	struct pipe_queue pipes[MAX_PIPES];
	int open_count;
	pthread_t ev_thread;
	int ev_running;
	UsbFnEventCallback ev_cb;
	void *ev_ctx;
};

static void sigusr1_noop(int sig) { (void)sig; }

static void install_sigusr1_handler(void)
{
	static int installed = 0;
	if (installed)
		return;
	installed = 1;
	struct sigaction sa;
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = sigusr1_noop;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0; /* no SA_RESTART so read/write return EINTR */
	sigaction(SIGUSR1, &sa, NULL);
}

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct ffs_device *g_dev = NULL;

static void klog_msg(const char *msg)
{
	typedef int (*hilog_fn)(int, int, unsigned int, const char *, const char *, ...);
	static hilog_fn fn = NULL;
	static int looked = 0;
	if (!looked) {
		looked = 1;
		fn = (hilog_fn)dlsym(RTLD_DEFAULT, "HiLogPrint");
	}
	if (fn)
		fn(3, 6, 0xD002510, "usbfn_ffs", "%{public}s (errno=%{public}d)", msg, errno);
	int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		write(fd, msg, strlen(msg));
		close(fd);
	}
}

static void *pipe_worker(void *arg)
{
	struct pipe_queue *pq = (struct pipe_queue *)arg;
	sigset_t set;
	sigemptyset(&set);
	sigaddset(&set, SIGUSR1);
	pthread_sigmask(SIG_UNBLOCK, &set, NULL);
	for (;;) {
		pthread_mutex_lock(&pq->lock);
		while (pq->running && !pq->head)
			pthread_cond_wait(&pq->cond, &pq->lock);
		if (!pq->running && !pq->head) {
			pthread_mutex_unlock(&pq->lock);
			break;
		}
		struct UsbFnRequest *req = pq->head;
		pq->head = req->next;
		if (pq->head)
			pq->head->prev = NULL;
		else
			pq->tail = NULL;
		req->next = req->prev = NULL;
		pthread_mutex_unlock(&pq->lock);

		ssize_t n;
		if (pq->dir == EP_DIR_IN || req->type == 1)
			n = write(pq->fd, req->buf, req->length);
		else
			n = read(pq->fd, req->buf, req->length);

		if (n < 0) {
			req->actual = 0;
			req->status = (errno == ECANCELED || errno == ESHUTDOWN || errno == EINTR)
					      ? USB_REQUEST_CANCELLED
					      : USB_REQUEST_ERROR;
		} else {
			req->actual = (uint32_t)n;
			req->status = USB_REQUEST_COMPLETED;
		}
		if (req->complete)
			req->complete(req->pipe, req);
	}
	pq->alive = 0;
	return NULL;
}

static void stop_pipe_worker(struct pipe_queue *pq)
{
	if (!pq->running)
		return;
	pthread_mutex_lock(&pq->lock);
	pq->running = 0;
	pthread_cond_broadcast(&pq->cond);
	pthread_mutex_unlock(&pq->lock);
	for (int k = 0; k < 20 && pq->alive; k++) {
		pthread_kill(pq->thread, SIGUSR1);
		usleep(10000);
	}
	if (!pq->alive)
		pthread_join(pq->thread, NULL);
	else
		pthread_detach(pq->thread);
}

static void *ep0_event_worker(void *arg)
{
	struct ffs_device *dev = (struct ffs_device *)arg;
	struct usb_functionfs_event ffs_ev[8];

	while (dev->ev_running) {
		struct pollfd pfd = { .fd = dev->ep0_fd, .events = POLLIN };
		int pr = poll(&pfd, 1, 200);
		if (pr <= 0)
			continue;
		if (!(pfd.revents & POLLIN))
			continue;

		ssize_t n = read(dev->ep0_fd, ffs_ev, sizeof(ffs_ev));
		if (n <= 0)
			continue;
		size_t count = (size_t)n / sizeof(struct usb_functionfs_event);
		for (size_t i = 0; i < count; i++) {
			struct UsbFnEvent ev;
			struct UsbFnCtrlRequest setup;
			memset(&ev, 0, sizeof(ev));
			ev.context = dev->ev_ctx;
			switch (ffs_ev[i].type) {
			case FUNCTIONFS_BIND:
				ev.type = USBFN_STATE_BIND;
				dev->state = USBFN_STATE_BIND;
				break;
			case FUNCTIONFS_UNBIND:
				ev.type = USBFN_STATE_UNBIND;
				dev->state = USBFN_STATE_UNBIND;
				break;
			case FUNCTIONFS_ENABLE:
				ev.type = USBFN_STATE_ENABLE;
				dev->state = USBFN_STATE_ENABLE;
				break;
			case FUNCTIONFS_DISABLE:
				ev.type = USBFN_STATE_DISABLE;
				dev->state = USBFN_STATE_DISABLE;
				break;
			case FUNCTIONFS_SETUP:
				ev.type = USBFN_STATE_SETUP;
				dev->last_setup_dir = (ffs_ev[i].u.setup.bRequestType & USB_DIR_IN) ? 1 : 0;
				setup.requestType = ffs_ev[i].u.setup.bRequestType;
				setup.request = ffs_ev[i].u.setup.bRequest;
				setup.value = le16toh(ffs_ev[i].u.setup.wValue);
				setup.index = le16toh(ffs_ev[i].u.setup.wIndex);
				setup.length = le16toh(ffs_ev[i].u.setup.wLength);
				ev.setup = &setup;
				break;
			case FUNCTIONFS_SUSPEND:
				ev.type = USBFN_STATE_SUSPEND;
				dev->state = USBFN_STATE_SUSPEND;
				break;
			case FUNCTIONFS_RESUME:
				ev.type = USBFN_STATE_RESUME;
				dev->state = USBFN_STATE_RESUME;
				break;
			default:
				continue;
			}
			if (dev->ev_cb)
				dev->ev_cb(&ev);
		}
	}
	return NULL;
}

static int ensure_ffs_mtp_mounted(void)
{
	if (access("/dev/usb-ffs/mtp/ep0", F_OK) == 0)
		return 0;
	mkdir("/dev/usb-ffs", 0771);
	mkdir("/dev/usb-ffs/mtp", 0770);
	mkdir("/config/usb_gadget/g1/functions/ffs.mtp", 0770);
	if (mount("mtp", "/dev/usb-ffs/mtp", "functionfs", 0, "rmode=0777,fmode=0666,uid=2000,gid=2000") < 0) {
		if (errno != EBUSY && errno != EPERM)
			return -errno;
	}
	return 0;
}

void *UsbFnMemAlloc(size_t size) { return malloc(size); }
void *UsbFnMemCalloc(size_t size) { return calloc(1, size); }
void UsbFnMemFree(void *mem) { free(mem); }

const void *UsbFnAdapterGetOps(void) { return NULL; }

void *UsbFnCreateDevice(const char *udcName, const char *devName, void *descriptor)
{
	(void)udcName;
	(void)devName;
	(void)descriptor;

	pthread_mutex_lock(&g_lock);
	if (g_dev) {
		pthread_mutex_unlock(&g_lock);
		return g_dev;
	}

	if (ensure_ffs_mtp_mounted() < 0) {
		klog_msg("<3>usbfn_ffs: mount /dev/usb-ffs/mtp failed\n");
		pthread_mutex_unlock(&g_lock);
		return NULL;
	}

	int ep0 = open("/dev/usb-ffs/mtp/ep0", O_RDWR | O_CLOEXEC);
	if (ep0 < 0) {
		klog_msg("<3>usbfn_ffs: open /dev/usb-ffs/mtp/ep0 failed\n");
		pthread_mutex_unlock(&g_lock);
		return NULL;
	}

	if (write(ep0, &g_mtp_descs, sizeof(g_mtp_descs)) != (ssize_t)sizeof(g_mtp_descs) ||
	    write(ep0, &g_mtp_strings, sizeof(g_mtp_strings)) != (ssize_t)sizeof(g_mtp_strings)) {
		klog_msg("<3>usbfn_ffs: write ep0 descriptors/strings failed\n");
		close(ep0);
		pthread_mutex_unlock(&g_lock);
		return NULL;
	}

	struct ffs_device *dev = calloc(1, sizeof(*dev));
	if (!dev) {
		close(ep0);
		pthread_mutex_unlock(&g_lock);
		return NULL;
	}
	dev->object = dev;
	dev->numInterfaces = 1;
	dev->ep0_fd = ep0;
	dev->state = USBFN_STATE_BIND;
	dev->iface.object = dev;
	dev->iface.info.index = 0;
	dev->iface.info.numPipes = MAX_PIPES;
	dev->iface.info.interfaceClass = USB_CLASS_STILL_IMAGE;
	dev->iface.info.interfaceSubClass = 1;
	dev->iface.info.interfaceProtocol = 1;
	dev->iface.info.configIndex = 1;
	for (int i = 0; i < MAX_PIPES; i++) {
		dev->pipes[i].fd = -1;
		dev->pipes[i].pipe_id = (uint8_t)(i + 1);
		pthread_mutex_init(&dev->pipes[i].lock, NULL);
		pthread_cond_init(&dev->pipes[i].cond, NULL);
	}
	g_dev = dev;
	klog_msg("<6>usbfn_ffs: ffs.mtp ep0 ready\n");
	pthread_mutex_unlock(&g_lock);
	return dev;
}

void *UsbFnCreateDefaultDevice(const char *udcName, const char *devName)
{
	return UsbFnCreateDevice(udcName, devName, NULL);
}

int UsbFnRemoveDevice(void *fnDevice)
{
	pthread_mutex_lock(&g_lock);
	struct ffs_device *dev = g_dev;
	if (!dev || (fnDevice && fnDevice != dev)) {
		pthread_mutex_unlock(&g_lock);
		return 0;
	}
	dev->ev_running = 0;
	if (dev->ev_thread)
		pthread_join(dev->ev_thread, NULL);
	for (int i = 0; i < MAX_PIPES; i++) {
		stop_pipe_worker(&dev->pipes[i]);
		if (dev->pipes[i].fd >= 0) {
			close(dev->pipes[i].fd);
			dev->pipes[i].fd = -1;
		}
		pthread_mutex_destroy(&dev->pipes[i].lock);
		pthread_cond_destroy(&dev->pipes[i].cond);
	}
	if (dev->ep0_fd >= 0)
		close(dev->ep0_fd);
	free(dev);
	g_dev = NULL;
	pthread_mutex_unlock(&g_lock);
	return 0;
}

void *UsbFnGetDevice(const char *udcName, const char *devName)
{
	(void)udcName;
	(void)devName;
	return g_dev;
}

int UsbFnGetDeviceState(void *fnDevice, int *state)
{
	struct ffs_device *dev = (struct ffs_device *)fnDevice;
	if (!dev || !state)
		return -3;
	*state = dev->state;
	return 0;
}

struct UsbFnInterface *UsbFnGetInterface(void *fnDevice, uint8_t interfaceIndex)
{
	struct ffs_device *dev = (struct ffs_device *)fnDevice;
	if (!dev || interfaceIndex != 0)
		return NULL;
	return &dev->iface;
}

void *UsbFnOpenInterface(struct UsbFnInterface *iface)
{
	if (!iface || !iface->object)
		return NULL;
	struct ffs_device *dev = (struct ffs_device *)iface->object;
	if (dev->open_count > 0) {
		dev->open_count++;
		return iface;
	}

	install_sigusr1_handler();
	char path[64];
	for (int i = 0; i < MAX_PIPES; i++) {
		snprintf(path, sizeof(path), "/dev/usb-ffs/mtp/ep%d", i + 1);
		int fd = -1;
		for (int t = 0; t < 30; t++) {
			fd = open(path, O_RDWR | O_CLOEXEC);
			if (fd >= 0)
				break;
			usleep(50000);
		}
		if (fd < 0) {
			klog_msg("<3>usbfn_ffs: open ep failed\n");
			for (int j = 0; j < i; j++) {
				close(dev->pipes[j].fd);
				dev->pipes[j].fd = -1;
			}
			return NULL;
		}
		dev->pipes[i].fd = fd;
		struct usb_endpoint_descriptor desc;
		if (ioctl(fd, FUNCTIONFS_ENDPOINT_DESC, &desc) == 0)
			dev->pipes[i].dir = (desc.bEndpointAddress & USB_DIR_IN) ? EP_DIR_IN : EP_DIR_OUT;
		else
			dev->pipes[i].dir = (i == 1) ? EP_DIR_OUT : EP_DIR_IN;

		dev->pipes[i].running = 1;
		dev->pipes[i].alive = 1;
		if (pthread_create(&dev->pipes[i].thread, NULL, pipe_worker, &dev->pipes[i]) != 0) {
			dev->pipes[i].running = 0;
			dev->pipes[i].alive = 0;
		}
	}
	dev->open_count = 1;
	return iface;
}

int UsbFnCloseInterface(void *handle)
{
	struct UsbFnInterface *iface = (struct UsbFnInterface *)handle;
	if (!iface || !iface->object)
		return -3;
	struct ffs_device *dev = (struct ffs_device *)iface->object;
	if (dev->open_count > 0 && --dev->open_count == 0) {
		for (int i = 0; i < MAX_PIPES; i++) {
			stop_pipe_worker(&dev->pipes[i]);
			if (dev->pipes[i].fd >= 0) {
				close(dev->pipes[i].fd);
				dev->pipes[i].fd = -1;
			}
		}
	}
	return 0;
}

int UsbFnGetInterfacePipeInfo(struct UsbFnInterface *iface, uint8_t pipeId, struct UsbFnPipeInfo *info)
{
	if (!iface || !iface->object || !info || pipeId >= MAX_PIPES)
		return -3;
	struct ffs_device *dev = (struct ffs_device *)iface->object;
	int fd = dev->pipes[pipeId].fd;
	if (fd < 0)
		return -3;
	struct usb_endpoint_descriptor desc;
	if (ioctl(fd, FUNCTIONFS_ENDPOINT_DESC, &desc) < 0)
		return -1;
	info->id = (uint32_t)(pipeId + 1);
	info->type = desc.bmAttributes & 0x03;
	info->dir = desc.bEndpointAddress & 0x80;
	info->maxPacketSize = le16toh(desc.wMaxPacketSize);
	info->interval = desc.bInterval;
	return 0;
}

int UsbFnStartRecvInterfaceEvent(struct UsbFnInterface *iface, uint32_t eventMask,
				 UsbFnEventCallback callback, void *context)
{
	(void)eventMask;
	if (!iface || !iface->object || !callback)
		return -3;
	struct ffs_device *dev = (struct ffs_device *)iface->object;
	if (dev->ev_running)
		return 0;
	dev->ev_cb = callback;
	dev->ev_ctx = context;
	dev->ev_running = 1;
	if (pthread_create(&dev->ev_thread, NULL, ep0_event_worker, dev) != 0) {
		dev->ev_running = 0;
		return -1;
	}
	return 0;
}

int UsbFnStopRecvInterfaceEvent(struct UsbFnInterface *iface)
{
	if (!iface || !iface->object)
		return -3;
	struct ffs_device *dev = (struct ffs_device *)iface->object;
	if (dev->ev_running) {
		dev->ev_running = 0;
		pthread_join(dev->ev_thread, NULL);
		dev->ev_thread = 0;
	}
	return 0;
}

struct UsbFnRequest *UsbFnAllocRequest(void *handle, uint8_t pipe, uint32_t len)
{
	struct UsbFnInterface *iface = (struct UsbFnInterface *)handle;
	if (!iface || !iface->object || pipe > MAX_PIPES)
		return NULL;
	struct ffs_device *dev = (struct ffs_device *)iface->object;
	struct UsbFnRequest *req = calloc(1, sizeof(*req));
	if (!req)
		return NULL;
	uint8_t *buf = len ? calloc(1, len) : NULL;
	if (len && !buf) {
		free(req);
		return NULL;
	}
	req->obj = dev;
	req->buf = buf;
	req->orig_buf = buf;
	req->length = len;
	req->buf_len = len;
	req->pipe = pipe;
	req->fd = (pipe == 0) ? dev->ep0_fd : dev->pipes[pipe - 1].fd;
	req->iface = iface;
	return req;
}

struct UsbFnRequest *UsbFnAllocCtrlRequest(void *handle, uint32_t len)
{
	return UsbFnAllocRequest(handle, 0, len);
}

int UsbFnFreeRequest(struct UsbFnRequest *req)
{
	if (!req)
		return -3;
	free(req->orig_buf);
	free(req);
	return 0;
}

int UsbFnSubmitRequestAsync(struct UsbFnRequest *req)
{
	if (!req || !req->obj)
		return -3;
	struct ffs_device *dev = (struct ffs_device *)req->obj;
	if (req->pipe == 0) {
		ssize_t n;
		if (req->type == 1 || dev->last_setup_dir == 1)
			n = write(dev->ep0_fd, req->buf, req->length);
		else
			n = read(dev->ep0_fd, req->buf, req->length);
		req->actual = (n >= 0) ? (uint32_t)n : 0;
		req->status = (n >= 0) ? USB_REQUEST_COMPLETED : USB_REQUEST_ERROR;
		if (req->complete)
			req->complete(req->pipe, req);
		return (n >= 0) ? 0 : -1;
	}
	if (req->pipe > MAX_PIPES)
		return -3;
	struct pipe_queue *pq = &dev->pipes[req->pipe - 1];
	pthread_mutex_lock(&pq->lock);
	req->next = NULL;
	req->prev = pq->tail;
	if (pq->tail)
		pq->tail->next = req;
	else
		pq->head = req;
	pq->tail = req;
	pthread_cond_signal(&pq->cond);
	pthread_mutex_unlock(&pq->lock);
	return 0;
}

int UsbFnSubmitRequestSync(struct UsbFnRequest *req, uint32_t timeout)
{
	if (!req || !req->obj || req->pipe > MAX_PIPES)
		return -3;
	struct ffs_device *dev = (struct ffs_device *)req->obj;
	int fd = (req->pipe == 0) ? dev->ep0_fd : dev->pipes[req->pipe - 1].fd;
	if (fd < 0)
		return -3;

	int is_tx = (req->pipe == 0)
			    ? (req->type == 1 || dev->last_setup_dir == 1)
			    : (dev->pipes[req->pipe - 1].dir == EP_DIR_IN);
	if (req->pipe == 0 && timeout > 0) {
		struct pollfd pfd = {
			.fd = fd,
			.events = is_tx ? POLLOUT : POLLIN,
		};
		int pr = poll(&pfd, 1, (int)timeout);
		if (pr <= 0) {
			req->status = USB_REQUEST_ERROR;
			return -1;
		}
	}

	ssize_t n;
	if (is_tx)
		n = write(fd, req->buf, req->length);
	else
		n = read(fd, req->buf, req->length);
	if (n < 0) {
		req->actual = 0;
		req->status = USB_REQUEST_ERROR;
		return -1;
	}
	req->actual = (uint32_t)n;
	req->status = USB_REQUEST_COMPLETED;
	return 0;
}

int UsbFnCancelRequest(struct UsbFnRequest *req)
{
	if (!req || !req->obj || req->pipe == 0 || req->pipe > MAX_PIPES)
		return 0;
	struct ffs_device *dev = (struct ffs_device *)req->obj;
	struct pipe_queue *pq = &dev->pipes[req->pipe - 1];
	pthread_mutex_lock(&pq->lock);
	for (struct UsbFnRequest *cur = pq->head; cur; cur = cur->next) {
		if (cur == req) {
			if (cur->prev)
				cur->prev->next = cur->next;
			else
				pq->head = cur->next;
			if (cur->next)
				cur->next->prev = cur->prev;
			else
				pq->tail = cur->prev;
			cur->next = cur->prev = NULL;
			cur->status = USB_REQUEST_CANCELLED;
			pthread_mutex_unlock(&pq->lock);
			if (cur->complete)
				cur->complete(cur->pipe, cur);
			return 0;
		}
	}
	pthread_mutex_unlock(&pq->lock);
	return 0;
}

int UsbFnGetRequestStatus(struct UsbFnRequest *req, UsbFnRequestStatus *status)
{
	if (!req || !status)
		return -3;
	*status = req->status;
	return 0;
}
