"""USB gadget init cfg for Moto G84 5G (bangkk).

/system/etc/init.usb.cfg imports /vendor/etc/init.${ohos.boot.hardware}.usb.cfg;
with hardware=bangkk on the kernel command line that becomes
init.bangkk.usb.cfg, generated from the OTA's own file with the sm6375
controller (4e00000.dwc3) and without the Huawei-only functions.
"""
import json
import os
import re
import struct

CONTROLLER = "4e00000.dwc3"
HUAWEI_ONLY = ("hw_acm", "fxfer", "f_generic", "port_mode", "/sys/devices/platform/mt_usb",
               "/sys/class/gadget_usb", "start_atdiag", "${ohos.boot.sn}", "${ro.cust.cdrom}")


def _hcb_cstr(b, o):
    e = b.index(0, o)
    return b[o:e], e + 1


def _hcb_parse_term(b, o):
    op = b[o]
    o += 1
    if op == 0x10:
        return ("raw", op, b[o:o + 1]), o + 1
    if op == 0x11:
        return ("raw", op, b[o:o + 2]), o + 2
    if op == 0x12:
        return ("raw", op, b[o:o + 4]), o + 4
    if op == 0x13:
        return ("raw", op, b[o:o + 8]), o + 8
    if op == 0x14:
        s, o = _hcb_cstr(b, o)
        return ("str", s), o
    if op == 0x04:
        cnt = struct.unpack_from("<H", b, o)[0]
        o += 2
        items = []
        for _ in range(cnt):
            it, o = _hcb_parse_term(b, o)
            items.append(it)
        return ("arr", items), o
    if op == 0x05:
        return ("raw", op, b[o:o + 4]), o + 4
    raise ValueError("Unknown HCB term opcode 0x%x at 0x%x" % (op, o - 1))


def _hcb_parse_nodes(b, o, end):
    out = []
    while o < end:
        op = b[o]
        o += 1
        name, o = _hcb_cstr(b, o)
        if op == 1:
            sz = struct.unpack_from("<I", b, o)[0]
            o += 4
            kids = _hcb_parse_nodes(b, o, o + sz)
            o += sz
            out.append(("node", name, kids))
        elif op == 2:
            term, o = _hcb_parse_term(b, o)
            out.append(("attr", name, term))
        elif op == 3:
            out.append(("ref", name, b[o:o + 4]))
            o += 4
        else:
            raise ValueError("Unknown HCB node opcode 0x%x at 0x%x" % (op, o - 1))
    if o != end:
        raise ValueError("HCB node size mismatch (%d != %d)" % (o, end))
    return out


def _hcb_encode_term(t, repls, hits):
    kind = t[0]
    if kind == "raw":
        return bytes([t[1]]) + t[2]
    if kind == "str":
        s = t[1]
        if s in repls:
            hits[s] = hits.get(s, 0) + 1
            s = repls[s]
        return b"\x14" + s + b"\x00"
    if kind == "arr":
        return b"\x04" + struct.pack("<H", len(t[1])) + b"".join(
            _hcb_encode_term(it, repls, hits) for it in t[1]
        )
    raise ValueError("Unknown term kind %r" % (kind,))


def _hcb_encode_nodes(nodes, repls, hits):
    buf = bytearray()
    for it in nodes:
        if it[0] == "node":
            sub = _hcb_encode_nodes(it[2], repls, hits)
            buf.append(1)
            buf.extend(it[1])
            buf.append(0)
            buf.extend(struct.pack("<I", len(sub)))
            buf.extend(sub)
        elif it[0] == "attr":
            buf.append(2)
            buf.extend(it[1])
            buf.append(0)
            buf.extend(_hcb_encode_term(it[2], repls, hits))
        elif it[0] == "ref":
            buf.append(3)
            buf.extend(it[1])
            buf.append(0)
            buf.extend(it[2])
    return bytes(buf)


def _hcb_replace_strings(hcb, repls):
    """Parse an HCB bytecode blob, replace exact string values, and recalculate node sizes."""
    nodes = _hcb_parse_nodes(hcb, 20, len(hcb))
    roundtrip = hcb[:16] + struct.pack("<I", len(hcb) - 20) + _hcb_encode_nodes(nodes, {}, {})
    if roundtrip != hcb:
        raise ValueError("HCB round-trip verification failed")
    hits = {}
    body = _hcb_encode_nodes(nodes, repls, hits)
    patched = hcb[:16] + struct.pack("<I", len(body)) + body
    _hcb_parse_nodes(patched, 20, len(patched))
    return patched, hits


def _strip_huawei(text):
    lines = [l for l in text.splitlines() if not any(h in l for h in HUAWEI_ONLY)]
    out = "\n".join(lines) + "\n"
    return re.sub(r",(\s*\n\s*\])", r"\1", out)


def apply(ctx):
    v = ctx.vendor
    etc = v.path("etc")
    cands = sorted(f for f in os.listdir(etc) if re.match(r"init\..+\.usb\.cfg$", f) and f != "init.bangkk.usb.cfg")
    if not cands:
        ctx.warn("  no init.<hardware>.usb.cfg in this OTA: USB gadget not configured")
        return
    src = cands[0]
    text = _strip_huawei(v.read("etc/" + src).decode("utf-8"))
    out = []
    for l in text.splitlines():
        l = re.sub(r"(setparam sys\.usb\.controller )\S+?(\"?,?)$", r"\g<1>%s\2" % CONTROLLER, l)
        l = l.replace("manufacturer HISILICON", "manufacturer Motorola")
        l = l.replace('"copy /proc/bootdevice/cid /config/usb_gadget/g1/strings/0x409/serialnumber"',
                      '"write /config/usb_gadget/g1/strings/0x409/serialnumber bangkk0001"')
        out.append(l)
    text = "\n".join(out) + "\n"
    try:
        cfg = json.loads(text)
        # Kirin's init.*.usb.cfg omits start hdcd / ffs.hdc symlink / UDC write on
        # sys.usb.config=hdc (relied on Kirin port_mode). Wire hdc_only-style gadget setup.
        for j in cfg.get("jobs", []):
            name = j.get("name", "")
            if name == "param:sys.usb.config=hdc && param:sys.usb.configfs=1":
                if "start hdcd" not in j["cmds"]:
                    j["cmds"] = ["start hdcd"] + j["cmds"]
            elif name == "param:sys.usb.ffs.ready=1 && param:sys.usb.config=hdc && param:sys.usb.configfs=1 && param:sys.usb.ffs.ready.hdc=1":
                j["cmds"] = [
                    "setparam sys.usb.ffs.ready.hdc 0",
                    "write /config/usb_gadget/g1/UDC none",
                    "write /config/usb_gadget/g1/configs/b.1/strings/0x409/configuration hdc",
                    "rm /config/usb_gadget/g1/configs/b.1/f1",
                    "rm /config/usb_gadget/g1/configs/b.1/f2",
                    "rm /config/usb_gadget/g1/configs/b.1/f3",
                    "rm /config/usb_gadget/g1/configs/b.1/f4",
                    "symlink /config/usb_gadget/g1/functions/ffs.hdc /config/usb_gadget/g1/configs/b.1/f1",
                    "write /config/usb_gadget/g1/idProduct 0x5000",
                    "write /config/usb_gadget/g1/os_desc/use 1",
                    "write /config/usb_gadget/g1/UDC ${sys.usb.controller}",
                    "setparam sys.usb.state ${sys.usb.config}",
                    "setparam persist.sys.usb.config ${sys.usb.config}",
                ]
        text = json.dumps(cfg, indent=4) + "\n"
    except ValueError as e:
        ctx.warn("  %s could not be adapted (%s): USB gadget not configured" % (src, e))
        return
    if CONTROLLER not in text:
        ctx.warn("  %s sets no sys.usb.controller: adding it" % src)
    v.write("etc/init.bangkk.usb.cfg", text.encode("utf-8"))
    ctx.info("  init.bangkk.usb.cfg from %s (controller %s)" % (src, CONTROLLER))

    # system/variant/phone/*/etc/param/hw_defaults.para sets const.usb.port.user_hdc.disable=true
    # and Motorola has no /proc/dsmm/developer or Huawei oeminfo RPMB to persist developer mode
    # across reboot. Override both in /vendor/etc/param (loaded earlier; const.* is add-once).
    v.write("etc/param/sweet_usb.para",
            b"const.usb.port.user_hdc.disable=false\n"
            b"const.security.developermode.state=true\n")
    ctx.info("  etc/param/sweet_usb.para: user_hdc + developermode enabled")

    cfgfs = "etc/init/init.usb.configfs.cfg"
    if v.exists(cfgfs):
        cleaned = _strip_huawei(v.read(cfgfs).decode("utf-8"))
        try:
            json.loads(cleaned)
            v.write(cfgfs, cleaned.encode("utf-8"))
        except ValueError as e:
            ctx.warn("  %s invalid JSON after strip (%s)" % (cfgfs, e))

    # chip_prod/etc/hdfconfig/hdf_default.hcb still hardcodes Kirin's f8600000.dwc3
    # for usb_host/usbfn; rewrite those string nodes via AST rebuild so all HCB
    # node lengths stay valid (double-NUL padding breaks strlen+1 parsing), and
    # bind-mount it at pre-init.
    hcb = ctx.cat_image_file("chip_prod", "etc/hdfconfig/hdf_default.hcb")
    repls = {
        b"f8600000.dwc3": b"4e00000.dwc3",
        b"/sys/class/gadget_usb/gadget0/state": b"/sys/class/android_usb/android0/state",
        b"/devices/virtual/gadget_usb/gadget0": b"/devices/virtual/android_usb/android0",
    }
    if hcb:
        patched_hcb, hits = _hcb_replace_strings(hcb, repls)
        v.write("etc/sweet/hdf_default.hcb", patched_hcb)
        summary = ", ".join("%s (%dx)" % (k.decode(), hits[k]) for k in sorted(hits))
        ctx.info("  etc/sweet/hdf_default.hcb: %s" % (summary or "kept original"))
    else:
        ctx.warn("  chip_prod/etc/hdfconfig/hdf_default.hcb not found")
