# Project: Wyrm OS
# Date: 2026-12-22
# Authors: kwan, oda, sokpheng001
#
# Checks the TrueType files tools/mkfont.c makes, with fontTools as the validator: every
# table and the checksums read without error, the names, weight and style, 96 glyphs,
# the character map for space to '~', each glyph's advance (the stroke font's, with the
# Bold spacing), outlines inside the advance and the Windows line height, and the
# outlines themselves: straight lines whose contours never overlap (the winding number,
# swept along rows ROW_STEP font units apart, only ever 0 outside or -1 inside: outer
# contours clockwise, holes counter-clockwise), so every rasterizer fills them the same,
# and covering what the kernel draws: every pixel the kernel covers in full is inside,
# every one it leaves empty outside. The notdef box's hole turns the other way. Usage:
# font_check.py DIR ADVANCES INK (from mkfont_test: ADVANCES "family weight a0 a1 ..."
# lines, INK each glyph's pixels as the kernel draws them).

import io
import math
import sys

from fontTools.ttLib import TTFont

NAMES = {"sans": "Wyrm Sans", "rounded": "Wyrm Rounded", "serif": "Wyrm Serif",
         "simple": "Wyrm Simple"}


def fail(msg):
    print("font_check: " + msg)
    sys.exit(1)


ROW_STEP = 2
INK_SCALE, INK_X, INK_UNIT_PX, INK_TOP = 8, 4, 0.058, 46  # tests/mkfont_test.c, stroke.h


def contours(glyf, name):
    g = glyf[name]
    coords, ends, flags = g.getCoordinates(glyf)
    if any(not (fl & 1) for fl in flags):
        fail("%s has curve points (expected straight lines only)" % name)
    out, start = [], 0
    for end in ends:
        out.append(list(coords[start:end + 1]))
        start = end + 1
    return out


class Rows:
    """The glyph's edges bucketed by the rows they cross, for fast row sweeps."""

    def __init__(self, cs):
        self.edges = {}
        for pts in cs:
            for i, (x0, y0) in enumerate(pts):
                x1, y1 = pts[(i + 1) % len(pts)]
                if y0 == y1:
                    continue
                for r in range(math.ceil(min(y0, y1)), math.floor(max(y0, y1)) + 1):
                    self.edges.setdefault(r, []).append((x0, y0, x1, y1))

    def crossings(self, y):
        """Sorted (x, d) where the row at y (never a whole number) crosses an edge:
        d +1 for an edge going up, -1 down."""
        out = []
        # Points are whole units: an edge crossing y spans its whole unit floor(y).
        for x0, y0, x1, y1 in self.edges.get(math.floor(y), ()):
            if (y0 < y) != (y1 < y):
                x = x0 + (y - y0) * (x1 - x0) / (y1 - y0)
                out.append((x, 1 if y1 > y0 else -1))
        return sorted(out)

    def windings(self, y):
        """[(x, winding right of x)] along the row, starting from 0 at the left."""
        cs = self.crossings(y)
        w = sum(d for _, d in cs)  # winding at the far left, counted rightwards
        out = []
        for x, d in cs:
            w -= d
            out.append((x, w))
        return [(-math.inf, sum(d for _, d in cs))] + out


def check_outline(path, c, glyph, cs, ink):
    rows = Rows(cs)
    y = glyph.yMin + 0.371
    while y < glyph.yMax:
        ws = rows.windings(y)
        if ws[0][1] != 0 or any(w not in (0, -1) for _, w in ws):
            fail("%s: %r has overlapping or wrongly turned contours (row %.1f)" %
                 (path, chr(c), y))
        y += ROW_STEP
    if ink is None:
        return
    ppt = INK_SCALE * INK_UNIT_PX  # pixels per tenth of a unit
    for py, line in enumerate(ink):
        fy = (180 - ((py + 0.5) / ppt + INK_TOP)) * 10
        ws = rows.windings(fy + 1e-7)
        for px, ch in enumerate(line):
            if ch == "+":
                continue
            fx = ((px + 0.5) - INK_X) / ppt * 10
            w = [w for x, w in ws if x < fx][-1]
            if (w != 0) != (ch == "#"):
                fail("%s: %r differs from the kernel's drawing at pixel %d,%d" %
                     (path, chr(c), px, py))


def read_ink(path):
    out, lines = {}, open(path).read().split("\n")
    i = 0
    while i < len(lines) and lines[i]:
        fam, weight, code = lines[i].split()
        h = 0
        while i + 1 + h < len(lines) and lines[i + 1 + h][:1] in ("#", ".", "+"):
            h += 1
        out[(fam, weight, int(code))] = lines[i + 1:i + 1 + h]
        i += 1 + h
    return out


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
    inks = read_ink(sys.argv[3])
    if len(inks) != 8 * 94:
        fail("kernel drawings missing")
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
            check_outline(path, c, glyph, contours(glyf, g), inks[(fam, weight, c)])
        if [a < 0 for a in contour_areas(glyf, ".notdef")] != [True, False]:
            fail(path + ": .notdef box wrong")
    print("font_check: all passed")


main()
