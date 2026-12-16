"""Generates Winakase's branding assets from the pixel drawings below.

Outputs (paths relative to branding/):
  fonts/winakase-symbols.ttf               the mark at U+E900, substituted for Omarchy's "omarchy" font
  overlay/default/splash/ui/Logo.qml       the wordmark for the startup cover (same interface as Omarchy's)
  winakase-mark.svg, winakase-wordmark.svg previews

Run with a Python that has fontTools:  python make-branding.py
"""

from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

ROOT = Path(__file__).resolve().parent.parent

# The mark: a bento box seen from above. Omakase, served as compartments: one
# large pane and two stacked ones, the way a tiled workspace splits. Solid, with
# the dividers as narrow cuts, so it still reads at bar size (~15px).
MARK = [
    ".XXX.XXX.",
    "XXXX.XXXX",
    "XXXX.XXXX",
    "XXXX.XXXX",
    "XXXX.....",
    "XXXX.XXXX",
    "XXXX.XXXX",
    "XXXX.XXXX",
    ".XXX.XXX.",
]

# The wordmark: our own 7-row pixel letters.
LETTERS = {
    "W": ["X...X", "X...X", "X...X", "X.X.X", "X.X.X", "XX.XX", "X...X"],
    "I": ["XXX", ".X.", ".X.", ".X.", ".X.", ".X.", "XXX"],
    "N": ["X...X", "XX..X", "XX..X", "X.X.X", "X..XX", "X..XX", "X...X"],
    "A": [".XXX.", "X...X", "X...X", "XXXXX", "X...X", "X...X", "X...X"],
    "K": ["X...X", "X..X.", "X.X..", "XX...", "X.X..", "X..X.", "X...X"],
    "S": [".XXXX", "X....", "X....", ".XXX.", "....X", "....X", "XXXX."],
    "E": ["XXXXX", "X....", "X....", "XXXX.", "X....", "X....", "XXXXX"],
}
WORD = "WINAKASE"


def runs(bitmap):
    """Horizontal runs of set pixels: (x, y, width), y counted from the top."""
    out = []
    for y, row in enumerate(bitmap):
        x = 0
        while x < len(row):
            if row[x] == "X":
                start = x
                while x < len(row) and row[x] == "X":
                    x += 1
                out.append((start, y, x - start))
            else:
                x += 1
    return out


def outlines(bitmap):
    """The filled pixels' outer boundary as closed polygons, clockwise with y up (TrueType).
    One outline per shape, not one box per pixel: abutting boxes leave seams in
    Qt Quick's distance-field text."""
    h = len(bitmap)
    edges = {}
    for row, line in enumerate(bitmap):
        for x, ch in enumerate(line):
            if ch != "X":
                continue
            y = h - 1 - row
            for a, b in (((x, y), (x, y + 1)), ((x, y + 1), (x + 1, y + 1)),
                         ((x + 1, y + 1), (x + 1, y)), ((x + 1, y), (x, y))):
                if (b, a) in edges:
                    del edges[(b, a)]  # shared with a neighbour: interior
                else:
                    edges[(a, b)] = True
    nexts = {}
    for a, b in edges:
        nexts.setdefault(a, []).append(b)
    loops = []
    while nexts:
        start = next(iter(nexts))
        loop, point = [start], start
        while True:
            b = nexts[point].pop()
            if not nexts[point]:
                del nexts[point]
            if b == start:
                break
            loop.append(b)
            point = b
        # Drop points in the middle of straight lines.
        simple = [q for i, q in enumerate(loop)
                  if (loop[i - 1][0] - q[0]) * (loop[(i + 1) % len(loop)][1] - q[1])
                  != (loop[i - 1][1] - q[1]) * (loop[(i + 1) % len(loop)][0] - q[0])]
        loops.append(simple)
    return loops


def wordmark_bitmap():
    rows = [""] * 7
    for i, ch in enumerate(WORD):
        glyph = LETTERS[ch]
        for r in range(7):
            rows[r] += ("." if i else "") + glyph[r]
    return rows


def svg(bitmap, unit, fill):
    w, h = len(bitmap[0]) * unit, len(bitmap) * unit
    rects = "".join(
        f'<rect x="{x * unit}" y="{y * unit}" width="{n * unit}" height="{unit}"/>' for x, y, n in runs(bitmap)
    )
    return f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" fill="{fill}">{rects}</svg>\n'


def build_font(path):
    em, px = 1000, 90  # 9 pixels of 90 units, sitting on the baseline like a capital
    advance = len(MARK[0]) * px + 2 * 50
    pen = TTGlyphPen(None)
    for loop in outlines(MARK):
        points = [(50 + x * px, y * px - 50) for x, y in loop]
        pen.moveTo(points[0])
        for point in points[1:]:
            pen.lineTo(point)
        pen.closePath()
    mark = pen.glyph()
    empty = TTGlyphPen(None).glyph()

    fb = FontBuilder(em, isTTF=True)
    fb.setupGlyphOrder([".notdef", "space", "winakase"])
    fb.setupCharacterMap({0x20: "space", 0xE900: "winakase"})
    fb.setupGlyf({".notdef": empty, "space": empty, "winakase": mark})
    fb.setupHorizontalMetrics({".notdef": (500, 0), "space": (300, 0), "winakase": (advance, 50)})
    fb.setupHorizontalHeader(ascent=800, descent=-200)
    fb.setupNameTable({"familyName": "Winakase Symbols", "styleName": "Regular"})
    fb.setupOS2(sTypoAscender=800, sTypoDescender=-200, usWinAscent=800, usWinDescent=200)
    fb.setupPost()
    path.parent.mkdir(parents=True, exist_ok=True)
    fb.save(str(path))


LOGO_QML = """import QtQuick

// Winakase's wordmark for the startup cover. Generated by branding/tools/make-branding.py:
// edit the pixel drawings there, not this file.
//
// Same interface as Omarchy's default/splash/ui/Logo.qml (a `color`, an 810x190 box),
// so the shell's startup cover loads it unchanged. Each pixel row takes its own shade of
// the theme accent, light at the top and deep at the bottom.
Item {{
  id: logo

  property color color

  width: 810
  height: 190

  readonly property int columns: {columns}
  readonly property int rows: {rows}
  readonly property real unit: Math.min(width / columns, height / rows)
  readonly property var runs: {runs}

  function shade(row) {{
    const h = color.hslHue < 0 ? 0 : color.hslHue
    const s = color.hslSaturation
    const mid = Math.max(0.45, Math.min(0.72, color.hslLightness))
    const top = Math.min(0.9, mid + (1 - mid) * 0.55)
    const bottom = Math.max(0.22, mid * 0.5)
    const t = row / (rows - 1)
    return Qt.hsla(h, s * (1 - 0.4 * t), top + (bottom - top) * t, 1)
  }}

  Item {{
    width: logo.columns * logo.unit
    height: logo.rows * logo.unit
    anchors.centerIn: parent

    Repeater {{
      model: logo.runs

      Rectangle {{
        required property var modelData
        x: modelData[0] * logo.unit
        y: modelData[1] * logo.unit
        width: modelData[2] * logo.unit
        height: logo.unit
        color: logo.shade(modelData[1])
        antialiasing: false
      }}
    }}
  }}
}}
"""


def main():
    word = wordmark_bitmap()
    build_font(ROOT / "fonts" / "winakase-symbols.ttf")
    qml = LOGO_QML.format(columns=len(word[0]), rows=len(word), runs=[list(r) for r in runs(word)])
    logo = ROOT / "overlay" / "default" / "splash" / "ui" / "Logo.qml"
    logo.parent.mkdir(parents=True, exist_ok=True)
    logo.write_text(qml, encoding="utf-8")
    (ROOT / "winakase-mark.svg").write_text(svg(MARK, 10, "#7aa2f7"), encoding="utf-8")
    (ROOT / "winakase-wordmark.svg").write_text(svg(word, 10, "#7aa2f7"), encoding="utf-8")
    print("\n".join(word))


if __name__ == "__main__":
    main()
