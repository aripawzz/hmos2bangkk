"""Patch system libEGL.so to drop EGL_KHR_partial_update and make
eglSetDamageRegionKHR a silent no-op returning EGL_TRUE so render_service stops
spamming DamageFrame: eglSetDamageRegionKHR is failed on every frame."""
import struct

TARGET = b"EGL_KHR_partial_update"


def _elf_sym_file_offset(data, sym_name):
    """Return file offset of exported symbol *sym_name* in an ELF64 binary, or None."""
    if data[:4] != b"\x7fELF" or data[4] != 2:
        return None
    e_phoff = struct.unpack_from("<Q", data, 32)[0]
    e_shoff = struct.unpack_from("<Q", data, 40)[0]
    e_phentsize, e_phnum, e_shentsize, e_shnum, _ = struct.unpack_from("<HHHHH", data, 54)

    vaddr = None
    for i in range(e_shnum):
        sh_off = e_shoff + i * e_shentsize
        _, sh_type, _, _, sh_offset, sh_size, sh_link, _, _, sh_entsize = struct.unpack_from(
            "<IIQQQQIIQQ", data, sh_off)
        if sh_type == 11 and sh_entsize:  # SHT_DYNSYM
            str_sh = e_shoff + sh_link * e_shentsize
            str_off, str_size = struct.unpack_from("<QQ", data, str_sh + 24)
            strtab = data[str_off:str_off + str_size]
            for j in range(sh_size // sh_entsize):
                st_name, _, _, st_shndx, st_value, _ = struct.unpack_from(
                    "<IBBHQQ", data, sh_offset + j * sh_entsize)
                if st_shndx == 0 or st_value == 0:
                    continue
                end = strtab.find(b"\x00", st_name)
                if strtab[st_name:end] == sym_name:
                    vaddr = st_value
                    break
            if vaddr is not None:
                break
    if vaddr is None:
        return None

    for i in range(e_phnum):
        p_type, _, p_offset, p_vaddr, _, p_filesz, _, _ = struct.unpack_from(
            "<IIQQQQQQ", data, e_phoff + i * e_phentsize)
        if p_type == 1 and p_vaddr <= vaddr < p_vaddr + p_filesz:
            return vaddr - p_vaddr + p_offset
    return None


def apply(ctx):
    data = ctx.image_file("system", "system/lib64/libEGL.so")
    if data is None:
        ctx.warn("  /system/lib64/libEGL.so not found: partial_update patch skipped")
        return

    patched = bytearray(data)
    if TARGET in patched:
        patched = bytearray(bytes(patched).replace(TARGET, b" " * len(TARGET)))
        ctx.info("  libEGL.so: stripped EGL_KHR_partial_update")
    else:
        ctx.info("  libEGL.so: EGL_KHR_partial_update already absent")

    # Inside eglSetDamageRegionKHR, the unsupported/error branch at +0x7c logs
    # via HiLogPrintDictNew and returns EGL_FALSE (+0xc0: mov w0, wzr). Replace
    # +0x7c..+0x84 with "mov w0, #1; b +0x44" so it jumps straight to the normal
    # PAC-checked epilogue at +0xc4 and returns EGL_TRUE silently.
    fn_off = _elf_sym_file_offset(bytes(patched), b"eglSetDamageRegionKHR")
    if fn_off is not None and patched[fn_off + 0xc0:fn_off + 0xc4] == bytes.fromhex("e0031f2a"):
        err_off = fn_off + 0x7c
        # Verify the error branch ends at mov w0, wzr (+0x44 bytes after err_off)
        if patched[err_off + 0x44:err_off + 0x48] == bytes.fromhex("e0031f2a"):
            patched[err_off:err_off + 8] = bytes.fromhex("2000805211000014")
            ctx.info("  libEGL.so: silenced eglSetDamageRegionKHR error return -> EGL_TRUE")
        call_off = fn_off + 0x120
        # Replace `blr x8` (d63f0100) with `mov w0, #1` (20008052) so eglSetDamageRegionKHR
        # returns EGL_TRUE without calling Mesa (where KHR_partial_update is disabled).
        if patched[call_off:call_off + 4] == bytes.fromhex("00013fd6"):
            patched[call_off:call_off + 4] = bytes.fromhex("20008052")
            ctx.info("  libEGL.so: bypassed eglSetDamageRegionKHR Mesa call -> EGL_TRUE")
        else:
            ctx.warn("  libEGL.so: unexpected eglSetDamageRegionKHR layout; error log kept")
    else:
        ctx.warn("  libEGL.so: eglSetDamageRegionKHR symbol not matched; error log kept")

    ctx.vendor.write("etc/sweet/libEGL.so", bytes(patched))
