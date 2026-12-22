# Project: Wyrm OS
# Date: 2026-12-22
# Authors: kwan, oda, sokpheng001
#
# Checks the TrueType files tools/mkfont.c makes, with fontTools as the validator: every
# table and the checksums read without error, the names, weight and style, 96 glyphs,
# the character map for space to '~', each glyph's advance (the stroke font's, with the
# Bold spacing), outlines inside the advance and the Windows line height, and every contour turning clockwise
# (the notdef box's hole the other way). Usage: font_check.py DIR ADVANCES
# (ADVANCES: "family weight a0 a1 ..." lines from mkfont_test's dump).

import io
import sys

from fontTools.ttLib import TTFont

NAMES = {"sans": "Wyrm Sans", "rounded": "Wyrm Rounded", "serif": "Wyrm Serif",
         "simple": "Wyrm Simple"}


def fail(msg):
    print("font_check: " + msg)
    sys.exit(1)


def contour_areas(glyf, name):
    g = glyf[name]
    if g.numberOfContours <= 0:
        return []
    coords = g.getCoordinates(glyf)[0]
    out, start = [], 0
    for end in g.endPtsOfContours:
        pts = coords[start:end + 1]
        a = sum(pts[i][0] * pts[(i + 1) % len(pts)][1] - pts[(i + 1) % len(pts)][0] * pts[i][1]
                for i in range(len(pts)))
        out.append(a)
        start = end + 1
    return out


def main():
    folder, adv_file = sys.argv[1], sys.argv[2]
    for line in open(adv_file):
        fam, weight, *adv = line.split()
        adv = [int(a) for a in adv]
        path = "%s/%s-%s.ttf" % (folder, fam, weight)
        f = TTFont(path, checkChecksums=2)  # a wrong checksum raises
        for tag in f.keys():
            f[tag]
        f.saveXML(io.StringIO())  # every table decoded in full
        style = "Bold" if weight == "bold" else "Regular"
        name = f["name"]
        if (name.getDebugName(1) != NAMES[fam] or name.getDebugName(2) != style or
                name.getDebugName(4) != NAMES[fam] + " " + style or
                "Open Font License" not in name.getDebugName(13)):
            fail(path + ": names wrong")
        bold = weight == "bold"
        if (f["OS/2"].usWeightClass != (700 if bold else 400) or
                bool(f["head"].macStyle & 1) != bold or f["OS/2"].fsType != 0):
            fail(path + ": weight or style wrong")
        order = f.getGlyphOrder()
        cmap = f.getBestCmap()
        if len(order) != 96 or sorted(cmap) != list(range(32, 127)):
            fail(path + ": glyphs or character map wrong")
        glyf, hmtx = f["glyf"], f["hmtx"]
        for c in range(32, 127):
            g = cmap[c]
            if hmtx[g][0] != adv[c - 32] * 10:
                fail("%s: advance of %r wrong" % (path, chr(c)))
            glyph = glyf[g]
            if c == 32:
                if glyph.numberOfContours != 0:
                    fail(path + ": space has outlines")
                continue
            if glyph.numberOfContours <= 0:
                fail("%s: %r has no outlines" % (path, chr(c)))
            os2 = f["OS/2"]
            # Inside the advance, and inside the Windows line (beyond it is clipped).
            if glyph.yMax > os2.usWinAscent or -glyph.yMin > os2.usWinDescent or \
                    glyph.xMin < 0 or glyph.xMax > hmtx[g][0]:
                fail("%s: %r outside its box" % (path, chr(c)))
            if any(a >= 0 for a in contour_areas(glyf, g)):
                fail("%s: %r has a contour that is not clockwise" % (path, chr(c)))
        if [a < 0 for a in contour_areas(glyf, ".notdef")] != [True, False]:
            fail(path + ": .notdef box wrong")
    print("font_check: all passed")


main()
