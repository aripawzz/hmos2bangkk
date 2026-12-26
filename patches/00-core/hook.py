"""Patch sys_prod bootanimation config to use Huawei cust_bootpic.zip + cust_bootsound.wav and set model name."""
import json
import os


def apply(ctx):
    sp = ctx.sys_prod()
    if sp is None:
        ctx.warn("no sys_prod image: bootanimation_custom_config.json not patched")
        return
    rel = "etc/bootanimation/bootanimation_custom_config.json"
    if not sp.exists(rel):
        ctx.warn("sys_prod/%s not found" % rel)
        return
    files_dir = os.path.join(ctx.patch.dir, "files", "sys_prod", "etc", "bootanimation")
    pic_src = os.path.join(files_dir, "cust_bootpic.zip")
    wav_src = os.path.join(files_dir, "cust_bootsound.wav")
    if os.path.isfile(pic_src) and os.path.isfile(wav_src):
        sp.write("etc/bootanimation/cust_bootpic.zip", open(pic_src, "rb").read())
        sp.write("etc/bootanimation/cust_bootsound.wav", open(wav_src, "rb").read())
        cfg = {
            "cust.bootanimation.pics": "/sys_prod/etc/bootanimation/cust_bootpic.zip",
            "cust.bootanimation.sounds": "/sys_prod/etc/bootanimation/cust_bootsound.wav",
            "cust.bootanimation.video": "",
        }
        ctx.info("  sys_prod/%s -> cust_bootpic.zip + cust_bootsound.wav" % rel)
    else:
        cfg = {
            "cust.bootanimation.pics": "/system/etc/graphic/bootpic.zip",
            "cust.bootanimation.sounds": "",
            "cust.bootanimation.video": "",
        }
        ctx.info("  sys_prod/%s -> bootpic.zip" % rel)
    sp.write(rel, (json.dumps(cfg, indent="\t") + "\n").encode())

    para_rel = "etc/param/hw_defaults.para"
    if sp.exists(para_rel):
        txt = sp.read(para_rel).decode("utf-8", "replace")
        new_txt = txt.replace("const.product.name=HUAWEI Pura 70", "const.product.name=moto g84 5g")
        new_txt = new_txt.replace("const.telephony.efl_forbidden=true", "const.telephony.efl_forbidden=false")
        new_txt = new_txt.replace("const.display.hdr_picture_support=true", "const.display.hdr_picture_support=false")
        if new_txt != txt:
            sp.write(para_rel, new_txt.encode("utf-8"))
            ctx.info("  sys_prod/%s -> moto g84 5g, efl_forbidden=false, hdr_picture_support=false" % para_rel)
