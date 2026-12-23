# Project: Wyrm OS
# Date: 2026-12-23
# Authors: kwan, oda, sokpheng001
#
# Makes the small TrueType file tests/ttf_test.c reads (with fontTools): glyphs whose
# stored points are set exactly, to cover the outline forms (curves with implied
# on-curve points, a contour of only control points, one starting with a control point),
# an empty glyph) and composite glyphs (moved, scaled, mirrored, turned, nested, placed by
# matching points, and the ones that must be refused: made of themselves, nested too
# deep, too many components). Usage: ttf_fixture.py OUT.ttf

import sys

from fontTools.fontBuilder import FontBuilder
from fontTools.ttLib.tables import ttProgram
from fontTools.ttLib.tables._g_l_y_f import Glyph, GlyphComponent, GlyphCoordinates

USE_MY_METRICS = 0x0200
SCALED_COMPONENT_OFFSET = 0x0800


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


def component(name, x=0, y=0, matrix=None, flags=0, points=None):
    """A component: glyph name, offset, 2x2 matrix ((xx, xy), (yx, yy)), flags, or
    points=(point of the glyph so far, point of the component) instead of an offset."""
    c = GlyphComponent()
    c.glyphName = name
    c.flags = flags
    if points:
        c.firstPt, c.secondPt = points
    else:
        c.x, c.y = x, y
    if matrix:
        c.transform = [list(matrix[0]), list(matrix[1])]
    return c


def composite(*components):
    g = Glyph()
    g.numberOfContours = -1
    g.components = list(components)
    g.xMin = g.yMin = g.xMax = g.yMax = 0
    return g


def main():
    order = [".notdef", "space", "tri", "curve", "ring", "offstart", "comp", "moved",
             "mirror", "xyscale", "nested", "anchor", "self", "rot", "halfoff",
             "badanchor"]
    order += ["deep%d" % k for k in range(1, 10)] + ["many32", "ok1023", "bad1056"]
    fb = FontBuilder(1000, isTTF=True)
    fb.setupGlyphOrder(order)
    cmap = {0x20: "space", 0x41: "tri", 0x42: "curve", 0x43: "ring", 0x44: "offstart",
            0x61: "ring", 0x62: "tri", 0x63: "curve", 0x4E00: "tri"}
    # Composites from U+0100 on, in glyph order.
    cmap.update({0x100 + i: n for i, n in enumerate(order[6:])})
    fb.setupCharacterMap(cmap)
    half = ((0.5, 0), (0, 0.5))
    glyphs = {
        ".notdef": glyph([[(0, 0, 1), (0, 700, 1), (500, 700, 1), (500, 0, 1)]]),
        "space": Glyph(),
        "tri": glyph([[(0, 0, 1), (500, 700, 1), (1000, 0, 1)]]),
        "curve": glyph([[(0, 0, 1), (0, 500, 0), (500, 1000, 0), (1000, 1000, 1)]]),
        "ring": glyph([[(0, 0, 0), (100, 0, 0), (100, 100, 0), (0, 100, 0)]]),
        "offstart": glyph([[(0, 0, 0), (10, 10, 1), (20, 0, 1)],
                           [(-5, -5, 1), (-1, -9, 1), (-9, -9, 1)]]),
        "comp": composite(component("tri")),
        "moved": composite(component("tri", 100, -50), component("curve", 300, 0, half)),
        "mirror": composite(component("tri", 1000, 0, ((-1, 0), (0, 1)), USE_MY_METRICS)),
        "xyscale": composite(component("ring", matrix=((1.5, 0), (0, 0.5)))),
        "nested": composite(component("comp", 10, 20),
                            component("moved", 100, 100, half, SCALED_COMPONENT_OFFSET)),
        "anchor": composite(component("tri"), component("ring", points=(1, 0))),
        "self": composite(component("tri")),  # made of itself below
        "rot": composite(component("tri", matrix=((0, 1), (-1, 0)))),
        "halfoff": composite(component("offstart", matrix=half)),
        "badanchor": composite(component("tri"), component("ring", points=(1, 0))),  # below
        "deep1": composite(component("tri")),
        "many32": composite(*[component("space") for _ in range(32)]),
        "ok1023": composite(*[component("many32") for _ in range(31)]),
        "bad1056": composite(*[component("many32") for _ in range(32)]),
    }
    for k in range(2, 10):
        glyphs["deep%d" % k] = composite(component("deep%d" % (k - 1), 1, 0))
    fb.setupGlyf(glyphs)
    # The two broken ones only after the bounds are worked out (fontTools cannot follow
    # them), and the bounds kept.
    fb.font.recalcBBoxes = False
    glyphs["self"].components[0].glyphName = "self"
    glyphs["badanchor"].components[1].firstPt = 3  # the glyph so far has points 0..2
    fb.setupHorizontalMetrics({n: (600 + 10 * i, 0) for i, n in enumerate(order)})
    fb.setupHorizontalHeader(ascent=800, descent=-200)
    fb.setupOS2()
    fb.setupPost()
    fb.setupNameTable({"familyName": "Wyrm Test", "styleName": "Regular"})
    fb.save(sys.argv[1])


main()
