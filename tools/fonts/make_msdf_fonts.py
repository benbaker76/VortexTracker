#!/usr/bin/env python3
"""Turns the TrueType faces in sources/Resources into distance-field
atlases the app carries inside it.

    tools/make_msdf_fonts.py [--size 32] [--range 4]

Each face becomes one multi-channel signed distance field atlas: a PNG
where every pixel holds three distances to the glyph's outline rather
than ink. Taking the median of the three at draw time reconstructs the
outline exactly, corners included, at whatever size the text is drawn --
which is the point, since VTX has to look right on a phone and on an
iPad, and has to survive being zoomed.

Only the printable ASCII is in the atlas. VTX's own glyphs live in the
low slots -- the slider segments at 1 to 9, the playhead at 0x1E -- and
a text face has nothing to put there, so those stay on the bitmap font
(sources/Resources/*.png, tools/make_fonts.py).

The atlases and their metrics are written into sources/Resources/
MsdfFonts.h, which is committed; builds do not need this script. It
needs msdf-atlas-gen, which is not packaged here:

    git clone --recursive https://github.com/Chlumsky/msdf-atlas-gen
    cmake -S . -B build -DMSDF_ATLAS_USE_VCPKG=OFF -DMSDF_ATLAS_USE_SKIA=OFF \\
          -DMSDFGEN_USE_VCPKG=OFF -DMSDFGEN_USE_SKIA=OFF
    cmake --build build -j8

Point MSDF_ATLAS_GEN at the binary if it is not on the path.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
RESOURCES = os.path.join(ROOT, "app", "resources", "fonts")
HEADER = os.path.join(ROOT, "app", "resources", "MsdfFonts.h")

# the name the font row shows, and the file it comes from
FACES = [
    # The original's pattern font was Consolas 16 Regular, its test lines
    # Consolas 15 Bold (MainForm.cs). Consolas can't be redistributed;
    # Consola Mono, an OFL look-alike, shipped in the original's font pack.
    ("consolamono", "Consola Mono.ttf"),
    ("consolamonobold", "Consola Mono Bold.ttf"),
    # the rest of the pack's redistributable monospace faces (the
    # original's Options > Appearance offered them)
    ("hack", "Hack Regular.ttf"),
    ("hackbold", "Hack Bold.ttf"),
    ("liberationmono", "Liberation Mono.ttf"),
    ("liberationmonobold", "Liberation Mono Bold.ttf"),
    ("robotomono", "Roboto Mono.ttf"),
    ("robotomonobold", "Roboto Mono Bold.ttf"),
    ("droidsansmono", "Droid Sans Mono.ttf"),
    ("sharetechmono", "Share Tech Mono.ttf"),
    ("zxspectrum", "ZX Spectrum.ttf"),
]

FIRST_CHAR, LAST_CHAR = 32, 126

# The console face: box drawing and block elements from one font,
# mapped into the slots VTX's character screen keeps for glyphs of its
# own. The screen is a byte a cell and the whole app is built on that --
# the dumps, the damage tracking, the bitmap fallback -- so the pieces
# come in below 32 rather than the screen being widened to Unicode.
#
# 0x1E is the playhead, drawn from vector art, and 0 ends a string.
CONSOLE_FACE = "FiraCode-Bold.ttf"
CONSOLE_GLYPHS = [
    # eighths that fill left to right, for bars
    (0x01, 0x258F), (0x02, 0x258E), (0x03, 0x258D), (0x04, 0x258C),
    (0x05, 0x258B), (0x06, 0x258A), (0x07, 0x2589), (0x08, 0x2588),
    (0x09, 0x2591),                                   # light shade
    # eighths that fill bottom to top, for meters
    (0x0A, 0x2581), (0x0B, 0x2582), (0x0C, 0x2583), (0x0D, 0x2584),
    (0x0E, 0x2585), (0x0F, 0x2586), (0x10, 0x2587), (0x11, 0x2588),
    # the box
    (0x12, 0x2500), (0x13, 0x2502), (0x14, 0x250C), (0x15, 0x2510),
    (0x16, 0x2514), (0x17, 0x2518), (0x18, 0x251C), (0x19, 0x2524),
    (0x1A, 0x252C), (0x1B, 0x2534), (0x1C, 0x253C),
]

def c_array(data, name):
    out = ["static const unsigned char %s[] = {" % name]
    for i in range(0, len(data), 20):
        out.append("\t" + ",".join(str(b) for b in data[i:i + 20]) + ",")
    out.append("} ;")
    return "\n".join(out)


def build(tool, ttf, out_png, out_json, size, prange, codes=None):
    charset = os.path.join(os.path.dirname(out_png), "charset.txt")
    with open(charset, "w") as f:
        if codes is None:
            f.write("[%d, %d]" % (FIRST_CHAR, LAST_CHAR))
        else:
            f.write(", ".join("0x%04X" % c for c in codes))
    cmd = [tool, "-font", ttf, "-charset", charset, "-type", "msdf",
           "-size", str(size), "-pxrange", str(prange),
           "-imageout", out_png, "-json", out_json, "-yorigin", "top"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("msdf-atlas-gen failed for %s:\n%s%s" % (ttf, r.stdout, r.stderr))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--size", type=int, default=32, help="pixels per em in the atlas")
    ap.add_argument("--range", type=int, default=4, dest="prange",
                    help="how many pixels the field reaches either side of the outline")
    args = ap.parse_args()

    tool = os.environ.get("MSDF_ATLAS_GEN", "msdf-atlas-gen")
    if not shutil.which(tool) and not os.path.isfile(tool):
        sys.exit("no msdf-atlas-gen (set MSDF_ATLAS_GEN); see the top of this file")

    body = []
    table = []
    tmp = tempfile.mkdtemp()

    def emit(name, filename, meta, data, code_of):
        """One face into the header: its picture, its glyph table and its
           row in the list. code_of maps a unicode point to the slot the
           character screen uses for it."""
        atlas, metrics = meta["atlas"], meta["metrics"]
        rows = []
        for g in meta["glyphs"]:
            for slot in code_of(g["unicode"]):
                if "planeBounds" not in g:
                    rows.append("\t{ %d, %ff, 0,0,0,0, 0,0,0,0 }," % (slot, g["advance"]))
                    continue
                pb, ab = g["planeBounds"], g["atlasBounds"]
                rows.append("\t{ %d, %ff, %ff,%ff,%ff,%ff, %ff,%ff,%ff,%ff }," % (
                    slot, g["advance"],
                    pb["left"], pb["top"], pb["right"], pb["bottom"],
                    ab["left"], ab["top"], ab["right"], ab["bottom"]))
        rows.sort(key=lambda r: int(r.split(",")[0].strip().lstrip("{ ")))
        body.append("// sources/Resources/%s, %d bytes, %dx%d" % (
            filename, len(data), atlas["width"], atlas["height"]))
        body.append(c_array(data, name + "MsdfPng"))
        body.append("")
        body.append("static const MsdfGlyph %sMsdfGlyphs[] = {" % name)
        body.extend(rows)
        body.append("} ;")
        body.append("")
        table.append('\t{ "%s", %sMsdfPng, sizeof(%sMsdfPng), %d, %d, %ff, %ff, '
                     '%ff, %ff, %ff, %sMsdfGlyphs, %d },' % (
                         name, name, name,
                         atlas["width"], atlas["height"],
                         float(atlas["size"]), float(atlas["distanceRange"]),
                         metrics["lineHeight"], metrics["ascender"],
                         metrics["descender"], name, len(rows)))
        print("%-11s %-28s %5d bytes  %dx%d  %d glyphs" % (
            name, filename, len(data), atlas["width"], atlas["height"], len(rows)))

    try:
        for name, filename in FACES:
            ttf = os.path.join(RESOURCES, filename)
            if not os.path.isfile(ttf):
                sys.exit("no %s" % ttf)
            png = os.path.join(tmp, name + ".png")
            meta_path = os.path.join(tmp, name + ".json")
            build(tool, ttf, png, meta_path, args.size, args.prange)
            meta = json.load(open(meta_path))
            atlas, metrics = meta["atlas"], meta["metrics"]
            data = open(png, "rb").read()

            emit(name, filename, meta, data, lambda u: [u])

        # and the console face, remapped into the low slots (VTX's; Vortex
        # Tracker draws none of those)
        ttf = os.path.join(RESOURCES, CONSOLE_FACE)
        if not os.path.isfile(ttf):
            raise StopIteration
        png = os.path.join(tmp, "console.png")
        meta_path = os.path.join(tmp, "console.json")
        build(tool, ttf, png, meta_path, args.size, args.prange,
              codes=[u for _, u in CONSOLE_GLYPHS])
        meta = json.load(open(meta_path))
        # a glyph can answer to more than one slot: the full block is
        # both the last eighth across and the last one up
        slots = {}
        for s, u in CONSOLE_GLYPHS:
            slots.setdefault(u, []).append(s)
        emit("console", CONSOLE_FACE, meta, open(png, "rb").read(),
             lambda u: slots.get(u, []))
    except StopIteration:
        pass
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    with open(HEADER, "w") as f:
        f.write("""/* Generated by tools/fonts/make_msdf_fonts.py from app/resources/fonts.

   Each face is one multi-channel distance field atlas: the median of a
   pixel's three channels is the distance to the outline, so the shader
   can draw a sharp edge at any size. planeBounds are in em, relative to
   the baseline, y down; atlasBounds are pixels in the atlas. */
#ifndef _VTX_MSDF_FONTS_H_
#define _VTX_MSDF_FONTS_H_

struct MsdfGlyph {
\tunsigned short code ;
\tfloat advance ;                                  // em
\tfloat planeLeft, planeTop, planeRight, planeBottom ;   // em, baseline at 0
\tfloat atlasLeft, atlasTop, atlasRight, atlasBottom ;   // pixels
} ;

struct MsdfFont {
\tconst char *name ;
\tconst unsigned char *png ;
\tunsigned int size ;
\tint width, height ;          // the atlas picture
\tfloat emSize ;               // pixels per em it was built at
\tfloat distanceRange ;        // pixels of field either side of the outline
\tfloat lineHeight, ascender, descender ;          // em
\tconst MsdfGlyph *glyphs ;
\tint glyphCount ;
} ;

""")
        f.write("\n".join(body))
        f.write("\nstatic const MsdfFont embeddedMsdfFonts[] = {\n")
        f.write("\n".join(table))
        f.write("\n} ;\n\n#endif\n")
    print("-> %s" % os.path.relpath(HEADER, ROOT))


if __name__ == "__main__":
    main()
