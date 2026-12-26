"""Display geometry for the Moto G84 5G (bangkk) panel (1080x2400, centred punch hole).

Takes the window manager config shipped in sys_prod and rewrites the values
that describe the screen, so other keys of newer HarmonyOS versions are kept.
"""
import re

PATH = "etc/window/resources/display_manager_config.xml"
VALUES = {
    "dpi": "405",
    "cutoutArea": "444 30 192 66",
    "defaultDisplayCutoutPath": "M507 30 L573 30 v 66 h -66 Z",
    "curvedScreenBoundary": "0 0 0 0",
}


def apply(ctx):
    xml = ctx.image_file("sys_prod", PATH)
    if xml is None:
        ctx.warn("  /sys_prod/%s not found: geometry patch skipped" % PATH)
        return
    s = xml.decode("utf-8")
    for tag, val in VALUES.items():
        if re.search(r"<%s>.*?</%s>" % (tag, tag), s, re.S):
            s = re.sub(r"<%s>.*?</%s>" % (tag, tag), "<%s>%s</%s>" % (tag, val, tag), s, flags=re.S)
        else:
            s = s.replace("</Configs>", "  <%s>%s</%s>\n</Configs>" % (tag, val, tag))
    s = re.sub(r'<isWaterfallDisplay enable="true"', '<isWaterfallDisplay enable="false"', s)
    s = s.replace("<Configs>", "<!-- hmos2bangkk: Moto G84 5G (bangkk) geometry -->\n<Configs>", 1)
    ctx.vendor.write("etc/sweet/display_manager_config.xml", s.encode("utf-8"))
    ctx.info("  display_manager_config.xml: dpi 405, centred cutout")
