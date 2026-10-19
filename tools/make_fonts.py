"""Makes the toolkit's embedded fallback UI face (Noto Sans, OFL, no Reserved Font Name) from the variable release:
static Regular (wght 400) and SemiBold (wght 600) instances, subset to Latin-1, Latin Extended-A and common punctuation,
then written as C byte arrays for port/toolkit/third_party/fonts/. Usage: python make_fonts.py <NotoSans[wdth,wght].ttf> <out dir>"""
import os
import sys

from fontTools import subset
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer

src, out = sys.argv[1], sys.argv[2]
UNI = (list(range(0x20, 0x7F)) + list(range(0xA0, 0x180)) + list(range(0x2010, 0x2028)) + list(range(0x2030, 0x203B)) +
       [0x20AC, 0x2122, 0x2190, 0x2191, 0x2192, 0x2193, 0x2212, 0xFFFD])
os.makedirs(out, exist_ok=True)
for w, name in ((400, "Regular"), (600, "SemiBold")):
    f = TTFont(src)
    inst = instancer.instantiateVariableFont(f, {"wght": w, "wdth": 100})
    opts = subset.Options()
    opts.layout_features = ["kern", "liga"]
    opts.hinting = True
    opts.name_IDs = ["*"]
    opts.notdef_outline = True
    s = subset.Subsetter(opts)
    s.populate(unicodes=UNI)
    s.subset(inst)
    ttf = os.path.join(out, "NotoSans-%s-latin.ttf" % name)
    inst.save(ttf)
    data = open(ttf, "rb").read()
    ident = "tk_noto_sans_%s" % name.lower()
    with open(os.path.join(out, "noto_sans_%s.inc" % name.lower()), "w", newline="\n") as o:
        o.write("/* Noto Sans %s (SIL Open Font License 1.1, see OFL-NotoSans.txt), static instance of the variable release, subset to\n"
                " * Latin-1, Latin Extended-A and punctuation by make_fonts.py. %d bytes. */\n" % (name, len(data)))
        o.write("static const unsigned char %s[%d] = {\n" % (ident, len(data)))
        for i in range(0, len(data), 24):
            o.write("    " + ",".join("0x%02X" % b for b in data[i:i + 24]) + ",\n")
        o.write("};\n")
    print(ttf, len(data))
