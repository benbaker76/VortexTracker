#!/usr/bin/env python3
"""Makes the UI's icons from Tabler Icons (https://tabler.io/icons, MIT,
Copyright (c) 2020-2024 Pawel Kuna), outline set.

    python make_icons.py <tabler>/outline

writes <name>.svg (dark strokes: light menus, and recoloured with Slint's
colorize everywhere else) and dark/<name>.svg (light strokes: the Dark window
theme's menus) next to this script.
"""
import os
import re
import sys

# our name: Tabler's name, or a path of our own drawn in Tabler's style
# (24 x 24, stroke 2, round caps); "rot90:" turns it a quarter clockwise
# (the original's pattern-play buttons point down)
ICONS = {
    "new": "file-plus",
    "open": "folder-open",
    "save": "device-floppy",
    "undo": "arrow-back-up",
    "redo": "arrow-forward-up",
    "play": "player-play",
    "stop": "player-stop",
    "play-from-start": "path:M5 4v16|M9 4v16l12 -8l-12 -8",
    "play-pattern": "rot90:player-play",
    "play-pattern-from-start": "rot90:path:M5 4v16|M9 4v16l12 -8l-12 -8",
    "loop": "repeat-once",
    "loop-all": "repeat",
    "patterns": "table",
    "samples": "wave-sine",
    "ornaments": "stairs-up",
    "info": "info-circle",
    "tracks-manager": "arrows-exchange",
    "global-transposition": "arrows-up-down",
    "plugin-manager": "puzzle",
    "options": "settings",
    "cut": "cut",
    "copy": "copy",
    "paste": "clipboard",
    "copy-to": "file-export",
    # plugin tools (vt_plugin.h's icon names)
    "clear": "trash",
    "previous": "player-skip-back",
    "next": "player-skip-forward",
}
LIGHT, DARK = "#333333", "#D0D0D0"  # Win.glyph of the Light and Dark themes


def body(src, spec):
    if spec.startswith("rot90:"):
        return '<g transform="rotate(90 12 12)">%s</g>' % body(src, spec[6:])
    if spec.startswith("path:"):
        return "".join('<path d="%s"/>' % d for d in spec[5:].split("|"))
    text = open(os.path.join(src, spec + ".svg")).read()
    inner = re.search(r"<svg[^>]*>(.*)</svg>", text, re.S).group(1)
    return re.sub(r"\s+", " ", inner).strip()


def main():
    src = sys.argv[1]
    here = os.path.dirname(os.path.abspath(__file__))
    os.makedirs(os.path.join(here, "dark"), exist_ok=True)
    for name, spec in ICONS.items():
        b = body(src, spec)
        for folder, colour in (("", LIGHT), ("dark", DARK)):
            with open(os.path.join(here, folder, name + ".svg"), "w", newline="\n") as f:
                f.write('<!-- Tabler Icons (MIT, (c) 2020-2024 Pawel Kuna): %s -->\n' % spec)
                f.write('<svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" '
                        'fill="none" stroke="%s" stroke-width="2" stroke-linecap="round" '
                        'stroke-linejoin="round">%s</svg>\n' % (colour, b))
    print(len(ICONS), "icons")


if __name__ == "__main__":
    main()
