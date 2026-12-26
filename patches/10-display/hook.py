"""Display & Gallery fixes for Moto G84 5G (bangkk):
1. Disable broken Kirin hardware JPEG decoder in /vendor/etc/param/codec.para so Gallery opens photos via software decode.
2. Disable unsupported AI HDR picture processing in /vendor/etc/sweet/hw_defaults.para if present.
"""


def apply(ctx):
    v = ctx.vendor
    codec_rel = "etc/param/codec.para"
    if v.exists(codec_rel):
        txt = v.read(codec_rel).decode("utf-8", "replace")
        new_txt = txt.replace(
            "persist.multimedia.image.hardwaredecode.enabled=true",
            "persist.multimedia.image.hardwaredecode.enabled=false",
        )
        if new_txt != txt:
            v.write(codec_rel, new_txt.encode("utf-8"), mode="0644")
            ctx.info("  %s: hardwaredecode.enabled=false (Gallery fix)" % codec_rel)

    hwd_rel = "etc/sweet/hw_defaults.para"
    if v.exists(hwd_rel):
        txt = v.read(hwd_rel).decode("utf-8", "replace")
        new_txt = txt.replace(
            "const.display.hdr_picture_support=true",
            "const.display.hdr_picture_support=false",
        )
        if new_txt != txt:
            v.write(hwd_rel, new_txt.encode("utf-8"), mode="0644")
            ctx.info("  %s: hdr_picture_support=false (Gallery HDR fix)" % hwd_rel)
