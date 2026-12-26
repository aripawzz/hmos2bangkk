"""boot.img & vendor_boot.img (header v3) for Moto G84 5G (bangkk).

boot.img (v3) contains:
  - LineageOS 5.4 kernel Image
  - HarmonyOS ramdisk from the OTA with hmos-preinit as /init

vendor_boot.img (v3) contains:
  - vendor ramdisk (empty or minimal cpio, e.g. early fstab / modules)
  - bangkk DTB (from prebuilt/kernel)
  - kernel command line
"""
import gzip
import io
import os
import struct
import zlib

from .util import die, info

CPIO_MAGIC = b"070701"
PAGE_SIZE = 4096


def unpack_ramdisk(data):
    """Return the cpio archive inside a HarmonyOS ramdisk.img (or a plain gzip/cpio)."""
    if data.startswith(CPIO_MAGIC):
        return data
    start = data.find(b"\x1f\x8b\x08")
    if start < 0 or start > 1 << 20:
        die("ramdisk.img: no gzip payload found (unknown format)")
    d = zlib.decompressobj(16 + zlib.MAX_WBITS)
    cpio = d.decompress(data[start:])
    if not cpio.startswith(CPIO_MAGIC):
        die("ramdisk.img: payload is not a newc cpio archive")
    return cpio


def read_cpio(cpio):
    """Parse a newc archive into a list of entries."""
    entries = []
    p = 0
    while True:
        if cpio[p:p + 6] != CPIO_MAGIC:
            die("corrupt cpio at %d" % p)
        f = [int(cpio[p + 6 + 8 * i:p + 14 + 8 * i], 16) for i in range(13)]
        namesize, filesize = f[11], f[6]
        name = cpio[p + 110:p + 110 + namesize - 1].decode()
        p = (p + 110 + namesize + 3) & ~3
        body = cpio[p:p + filesize]
        p = (p + filesize + 3) & ~3
        if name == "TRAILER!!!":
            break
        entries.append({"name": name, "mode": f[1], "uid": f[2], "gid": f[3], "nlink": f[4],
                        "mtime": f[5], "rdevmajor": f[9], "rdevminor": f[10], "data": body})
    return entries


def write_cpio(entries):
    out = io.BytesIO()
    ino = 300000
    for e in sorted(entries, key=lambda e: e["name"]) + [{"name": "TRAILER!!!", "mode": 0, "uid": 0, "gid": 0,
                                                          "nlink": 1, "mtime": 0, "rdevmajor": 0,
                                                          "rdevminor": 0, "data": b""}]:
        name = e["name"].encode() + b"\0"
        ino += 1
        hdr = CPIO_MAGIC + b"".join(b"%08X" % v for v in (
            ino, e["mode"], 0, 0, e.get("nlink", 1), 0, len(e["data"]), 0, 0,
            e.get("rdevmajor", 0), e.get("rdevminor", 0), len(name), 0))
        out.write(hdr + name)
        out.write(b"\0" * ((-out.tell()) % 4))
        out.write(e["data"])
        out.write(b"\0" * ((-out.tell()) % 4))
    return out.getvalue()


def build_ramdisk(ota_ramdisk, preinit, twrp_gz=None):
    entries = read_cpio(unpack_ramdisk(open(ota_ramdisk, "rb").read()))
    names = {e["name"] for e in entries}
    if "bin/init_early" not in names:
        die("the OTA ramdisk has no /bin/init_early: unsupported HarmonyOS ramdisk layout")
    entries = [e for e in entries if e["name"] not in ("init", "hmoslog", "twrp.cpio.gz")]
    entries.append({"name": "init", "mode": 0o100755, "uid": 0, "gid": 0, "nlink": 1, "mtime": 0,
                    "rdevmajor": 0, "rdevminor": 0, "data": open(preinit, "rb").read()})
    entries.append({"name": "hmoslog", "mode": 0o040755, "uid": 0, "gid": 0, "nlink": 2, "mtime": 0,
                    "rdevmajor": 0, "rdevminor": 0, "data": b""})
    if twrp_gz and os.path.isfile(twrp_gz):
        tdata = open(twrp_gz, "rb").read()
        entries.append({"name": "twrp.cpio.gz", "mode": 0o100644, "uid": 0, "gid": 0, "nlink": 1, "mtime": 0,
                        "rdevmajor": 0, "rdevminor": 0, "data": tdata})
        info("ramdisk: %d entries, /init = hmos-preinit, bundled TWRP (%d bytes)" % (len(entries), len(tdata)))
        return gzip.compress(write_cpio(entries), 1, mtime=0)
    info("ramdisk: %d entries, /init = hmos-preinit" % len(entries))
    return gzip.compress(write_cpio(entries), 9, mtime=0)


def build_empty_vendor_ramdisk():
    return gzip.compress(write_cpio([]), 9, mtime=0)


def _pad(b, page=PAGE_SIZE):
    return b + b"\0" * ((-len(b)) % page)


def build_boot_v3(kernel, ramdisk, out, cmdline="", os_version=0x160001aa):
    """Android boot image header v3 (boot_img_hdr_v3)."""
    k = open(kernel, "rb").read()
    r = ramdisk
    cmd = cmdline.encode()
    if len(cmd) >= 1536:
        die("boot v3 command line too long")
    # boot_img_hdr_v3: magic(8s), kernel_size(I), ramdisk_size(I), os_version(I),
    # header_size(I=1580), reserved(4I), header_version(I=3), cmdline(1536s)
    hdr = struct.pack("<8s8II1536s", b"ANDROID!", len(k), len(r), os_version, 1580,
                      0, 0, 0, 0, 3, cmd)
    with open(out, "wb") as o:
        o.write(_pad(hdr) + _pad(k) + _pad(r))
    info("boot.img (v3): kernel %d, ramdisk %d bytes" % (len(k), len(r)))


def build_vendor_boot_v3(dtb, vendor_ramdisk, cmdline, out,
                         pagesize=PAGE_SIZE, kernel_addr=0x8000,
                         ramdisk_addr=0x01000000, tags_addr=0x100,
                         dtb_addr=0x01f00000, name=b""):
    """Android vendor_boot image header v3 (vendor_boot_img_hdr_v3)."""
    d = open(dtb, "rb").read()
    vr = vendor_ramdisk
    cmd = cmdline.encode()
    if len(cmd) >= 2048:
        die("vendor_boot v3 command line too long")
    # vendor_boot_img_hdr_v3: magic(8s), header_version(I=3), page_size(I),
    # kernel_addr(I), ramdisk_addr(I), vendor_ramdisk_size(I), cmdline(2048s),
    # tags_addr(I), name(16s), header_size(I=2112), dtb_size(I), dtb_addr(Q)
    hdr = struct.pack("<8s5I2048sI16sIIQ", b"VNDRBOOT", 3, pagesize,
                      kernel_addr, ramdisk_addr, len(vr), cmd,
                      tags_addr, name, 2112, len(d), dtb_addr)
    with open(out, "wb") as o:
        o.write(_pad(hdr, pagesize) + _pad(vr, pagesize) + _pad(d, pagesize))
    info("vendor_boot.img (v3): vramdisk %d, dtb %d bytes" % (len(vr), len(d)))
