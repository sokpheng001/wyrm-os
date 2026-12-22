# Project: Wyrm OS
# Date: 2026-12-23
# Authors: kwan, oda, sokpheng001
#
# Makes the small TrueType file tests/ttf_test.c reads (with fontTools): glyphs whose
# stored points are set exactly, to cover the outline forms (curves with implied
# on-curve points, a contour of only control points, one starting with a control point),
# an empty glyph and a composite one. Usage: ttf_fixture.py OUT.ttf

import sys

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib.tables import ttProgram
from fontTools.ttLib.tables._g_l_y_f import Glyph, GlyphCoordinates


def glyph(contours):
    """contours: lists of (x, y, on)."""
    g = Glyph()
    pts, flags, ends = [], [], []
    for c in contours:
        for x, y, on in c:
            pts.append((x, y))
            flags.append(1 if on else 0)
        ends.append(len(pts) - 1)
    g.coordinates = GlyphCoordinates(pts)
    g.flags = bytearray(flags)
    g.endPtsOfContours = ends
    g.numberOfContours = len(ends)
    g.program = ttProgram.Program()
    g.program.fromBytecode(b"")
    return g


def main():
    order = [".notdef", "space", "tri", "curve", "ring", "offstart", "comp"]
    fb = FontBuilder(1000, isTTF=True)
    fb.setupGlyphOrder(order)
    fb.setupCharacterMap({0x20: "space", 0x41: "tri", 0x42: "curve", 0x43: "ring",
                          0x44: "offstart", 0x45: "comp", 0x61: "ring", 0x62: "tri",
                          0x63: "curve", 0x4E00: "tri"})
    pen = TTGlyphPen({"tri": None})
    pen.addComponent("tri", (1, 0, 0, 1, 0, 0))
    glyphs = {
        ".notdef": glyph([[(0, 0, 1), (0, 700, 1), (500, 700, 1), (500, 0, 1)]]),
        "space": Glyph(),
        "tri": glyph([[(0, 0, 1), (500, 700, 1), (1000, 0, 1)]]),
        "curve": glyph([[(0, 0, 1), (0, 500, 0), (500, 1000, 0), (1000, 1000, 1)]]),
        "ring": glyph([[(0, 0, 0), (100, 0, 0), (100, 100, 0), (0, 100, 0)]]),
        "offstart": glyph([[(0, 0, 0), (10, 10, 1), (20, 0, 1)],
                           [(-5, -5, 1), (-1, -9, 1), (-9, -9, 1)]]),
        "comp": pen.glyph(),
    }
    fb.setupGlyf(glyphs)
    fb.setupHorizontalMetrics({n: (600 + 10 * i, 0) for i, n in enumerate(order)})
    fb.setupHorizontalHeader(ascent=800, descent=-200)
    fb.setupOS2()
    fb.setupPost()
    fb.setupNameTable({"familyName": "Wyrm Test", "styleName": "Regular"})
    fb.save(sys.argv[1])


main()
