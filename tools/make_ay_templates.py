#!/usr/bin/env python3
"""Makes the AY template set for File > Import MIDI: hand-style samples, made
the way AY musicians make them rather than measured from recordings.

A square wave can't copy an instrument's timbre, so a faithful loudness curve
only gives a dull square fading out. These exaggerate instead: a bright first
tick or two (noise, a louder level, an attack ornament a tick each from the
.ini), a quick drop to a clear body level, then movement (vibrato, a slight
level wobble, a decay). Basses get the hardware envelope's buzz from the
importer; this set's Bass is the fallback when the chip's envelope is taken.

    app/data/Samples/AY/*.vts     the templates
    app/data/MidiImportAY.ini     General MIDI programs and drum keys to them

Edit the recipes here (or the .vts files in the tracker) and run again.
"""

import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(HERE, "..", "app", "data")


def tick(amp, tone=True, noise=False, env=False, offset=0, noise_period=0, slide=""):
    return dict(amp=amp, tone=tone, noise=noise, env=env, offset=offset, noise_period=noise_period, slide=slide)


def vts(ticks, loop):
    """A sample's text: TNE, tone offset (periods, hex), noise offset, level, loop mark."""
    lines = ["[Sample]"]
    for i, t in enumerate(ticks):
        mix = ("T" if t["tone"] else ".") + ("N" if t["noise"] else ".") + ("E" if t["env"] else ".")
        off = t["offset"]
        tone = ("+" if off >= 0 else "-") + "%03X" % abs(off)
        n = t["noise_period"]
        noise = ("+" if n >= 0 else "-") + "%02X" % abs(n)
        amp = "%X" % max(0, min(15, t["amp"]))
        slide = t["slide"] or "_"
        lines.append("%s %s_ %s_ %s%s%s" % (mix, tone, noise, amp, slide, " L" if i == loop else ""))
    return "\n".join(lines) + "\n"


def decay(start, ticks_per_level, to=0):
    """Levels falling one at a time, `ticks_per_level` ticks each."""
    out = []
    level = start
    while level >= to:
        out += [level] * ticks_per_level
        level -= 1
    return out


def vibrato(n, depth, cycle, onset=0):
    """Tone offsets: a sine `depth` periods each way, `cycle` ticks a round."""
    return [0 if i < onset else int(round(depth * math.sin(2 * math.pi * (i - onset) / cycle))) for i in range(n)]


def held(attack_levels, body, loop_len, vib_depth=0, vib_cycle=8, wobble=0, wobble_cycle=12, onset=0):
    """An attack, then a held body whose loop is whole vibrato and wobble cycles."""
    ticks = [tick(a) for a in attack_levels]
    while len(ticks) < onset:
        ticks.append(tick(body))
    loop = len(ticks)
    for i in range(loop_len):
        w = int(round(wobble * math.sin(2 * math.pi * i / wobble_cycle))) if wobble else 0
        v = int(round(vib_depth * math.sin(2 * math.pi * i / vib_cycle))) if vib_depth else 0
        ticks.append(tick(body + w, offset=v))
    return ticks, loop


def ended(ticks):
    """A sound that stops: a silent last tick to loop on."""
    ticks = list(ticks) + [tick(0, tone=False)]
    return ticks, len(ticks) - 1


TEMPLATES = {}

# ---- melodic -------------------------------------------------------------------------
# Piano: tone + noise at 15 (the hammer), 13-12 by tick 3, then a slow decay
TEMPLATES["Piano"] = ended([tick(15, noise=True, noise_period=4), tick(14), tick(13), tick(12)] +
                           [tick(a) for a in decay(11, 4, 1)])
# Electric piano: no noise, softer; the .ini adds an attack a twelfth up
TEMPLATES["EPiano"] = ended([tick(13), tick(12), tick(11)] + [tick(a) for a in decay(10, 4, 1)])
# Guitar, harp: 15-12-10-9, then a steady decay (the .ini adds an octave-up first tick)
TEMPLATES["Pluck"] = ended([tick(15), tick(12), tick(10), tick(9)] + [tick(a) for a in decay(8, 3, 1)])
# Muted guitar, pizzicato: gone in 7 ticks
TEMPLATES["MutedPluck"] = ended([tick(a) for a in (15, 12, 8, 5, 3, 1)])
# Organ: flat, instant on and off, a breath of vibrato
TEMPLATES["Organ"] = held([], 13, 8, vib_depth=1, vib_cycle=8)
# Bass (when the chip's envelope is taken): punchy, then held slightly lower
TEMPLATES["Bass"] = held([15, 13, 12, 12, 11], 11, 1)
# Strings: an attack over 6 ticks to 12, vibrato from tick 12 (+-2, 6 Hz) and a
# +-1 level wobble on a different loop (8 and 12: 24 ticks)
TEMPLATES["Strings"] = held([4, 6, 8, 10, 11, 12], 12, 24, vib_depth=2, vib_cycle=8, wobble=1, wobble_cycle=12, onset=12)
# Choir, ensembles: slower and softer, a wider wobble
TEMPLATES["Choir"] = held([3, 5, 6, 7, 8, 9, 10, 11], 11, 24, vib_depth=2, vib_cycle=8, wobble=1, wobble_cycle=12, onset=10)
# Synth pad: a slow swell, slow movement
TEMPLATES["SynthPad"] = held([2, 3, 4, 5, 6, 7, 8, 9, 10, 11], 11, 16, vib_depth=1, vib_cycle=16, wobble=1, wobble_cycle=8)
# Brass: 9-12-15 over 3 ticks rising from slightly flat (a larger period is
# lower), settling at 13, a late vibrato
t, _ = held([], 13, 8, vib_depth=2, vib_cycle=8)
brass = [tick(9, offset=3), tick(12, offset=2), tick(15, offset=1), tick(14)] + [tick(13)] * 11
TEMPLATES["Brass"] = (brass + t, len(brass))
# Reeds: a quick rise, held, a late, narrow vibrato
TEMPLATES["Reed"] = held([11, 13], 13, 8, vib_depth=1, vib_cycle=8, onset=12)
# Flute, pipes: a breath (tone + noise, low) then the tone at 11, late vibrato
t, _ = held([], 11, 8, vib_depth=1, vib_cycle=8)
pipe = [tick(7, noise=True, noise_period=2), tick(9, noise=True, noise_period=2)] + [tick(11)] * 12
TEMPLATES["Pipe"] = (pipe + t, len(pipe))
# Lead: 15 at once, 13 held, vibrato after 12 ticks
TEMPLATES["Lead"] = held([15, 14], 13, 8, vib_depth=2, vib_cycle=8, onset=12)
# Bell, mallets: bright then a long decay (the .ini adds the +12 / +19 attack)
TEMPLATES["Bell"] = ended([tick(15), tick(14), tick(13)] + [tick(a) for a in decay(12, 5, 1)])
TEMPLATES["Mallet"] = ended([tick(15), tick(12), tick(10)] + [tick(a) for a in decay(9, 2, 1)])

# ---- drums -----------------------------------------------------------------------------
# Kick: a tick of tone + noise, then the tone falling fast, over in 8
kick = [0, 60, 140, 240, 380, 560, 760, 980]
TEMPLATES["Kick"] = ended([tick(15, noise=True, noise_period=8, offset=0)] +
                          [tick(a, offset=o) for a, o in zip((15, 15, 14, 12, 9, 6, 3), kick[1:])])
# Toms: the kick's shape, higher (the .ini's note) and longer
tom = [0, 30, 70, 110, 150, 190, 230, 270, 310, 350, 390, 430]
TEMPLATES["Tom"] = ended([tick(15, noise=True, noise_period=6)] +
                         [tick(a, offset=o) for a, o in zip((15, 14, 13, 12, 11, 9, 7, 5, 3, 2, 1), tom[1:])])
# Snare: two ticks of a falling tone and noise, then the noise alone
TEMPLATES["Snare"] = ended([tick(15, noise=True, noise_period=5), tick(14, noise=True, noise_period=5, offset=80)] +
                           [tick(a, tone=False, noise=True, noise_period=5) for a in (13, 11, 9, 7, 5, 3, 2, 1)])
TEMPLATES["Clap"] = ended([tick(a, tone=False, noise=True, noise_period=3) for a in (15, 6, 14, 5, 13, 11, 9, 7, 5, 3, 1)])
TEMPLATES["SideStick"] = ended([tick(15, noise=True, noise_period=2), tick(8)])
TEMPLATES["ClosedHat"] = ended([tick(a, tone=False, noise=True, noise_period=1) for a in (13, 8)])
TEMPLATES["PedalHat"] = ended([tick(a, tone=False, noise=True, noise_period=1) for a in (11, 6)])
TEMPLATES["OpenHat"] = ended([tick(a, tone=False, noise=True, noise_period=1) for a in (14, 13, 12, 11, 10, 9, 8, 6, 4, 2)])
TEMPLATES["Shaker"] = ended([tick(a, tone=False, noise=True, noise_period=0) for a in (12, 9, 6, 3)])
TEMPLATES["Ride"] = ended([tick(a, tone=False, noise=True, noise_period=2) for a in [12, 11] + decay(10, 2, 1)])
# Crash: noise whose period rises slowly (darkening) over 40 ticks
crash = decay(15, 3, 1)
TEMPLATES["Crash"] = ended([tick(a, tone=False, noise=True, noise_period=1 + i // 8) for i, a in enumerate(crash)])
TEMPLATES["Cowbell"] = ended([tick(a) for a in (14, 12, 10, 8, 6, 4, 2)])
TEMPLATES["Woodblock"] = ended([tick(a) for a in (15, 9, 3)])

# ---- the .ini -----------------------------------------------------------------------------
FAMILIES = [  # program / 8 -> template, attack ornament
    ("Piano", ""), ("Bell", "19"), ("Organ", ""), ("Pluck", "12"), ("Bass", "12"), ("Strings", ""),
    ("Choir", ""), ("Brass", ""), ("Reed", ""), ("Pipe", ""), ("Lead", ""), ("SynthPad", ""),
    ("SynthPad", ""), ("Pluck", "12"), ("Mallet", "12"), (None, ""),
]
PROGRAMS = {
    4: ("EPiano", "19"), 5: ("EPiano", "19"), 6: ("Pluck", "12"), 7: ("Pluck", "12"),
    11: ("EPiano", "12"), 12: ("Mallet", "12"), 13: ("Mallet", "12"), 14: ("Bell", "12 19"), 15: ("Pluck", "12"),
    28: ("MutedPluck", "12"), 29: ("Lead", ""), 30: ("Lead", ""), 31: ("Bell", "12"),
    44: ("Strings", ""), 45: ("MutedPluck", ""), 46: ("Pluck", "12"), 47: ("Tom", ""),
    48: ("Strings", ""), 49: ("Strings", ""), 55: ("Brass", ""),
    104: ("Pluck", "12"), 105: ("Pluck", "12"), 106: ("Pluck", "12"), 107: ("Pluck", "12"), 108: ("Mallet", "12"),
    109: ("Reed", ""), 110: ("Strings", ""), 111: ("Reed", ""),
    112: ("Bell", "19"), 113: ("Cowbell", ""), 114: ("Bell", "12"), 115: ("Woodblock", ""), 116: ("Tom", ""),
    117: ("Tom", ""), 118: ("Tom", ""), 119: ("Crash", ""),
}
DRUMS = {  # key -> template, note
    35: ("Kick", "C-3"), 36: ("Kick", "C-3"), 37: ("SideStick", "C-5"), 38: ("Snare", "C-4"), 39: ("Clap", "C-4"),
    40: ("Snare", "D-4"), 41: ("Tom", "G-2"), 42: ("ClosedHat", "C-5"), 43: ("Tom", "B-2"), 44: ("PedalHat", "C-5"),
    45: ("Tom", "D-3"), 46: ("OpenHat", "C-5"), 47: ("Tom", "F-3"), 48: ("Tom", "A-3"), 49: ("Crash", "C-5"),
    50: ("Tom", "C-4"), 51: ("Ride", "C-5"), 52: ("Crash", "C-5"), 53: ("Ride", "C-5"), 54: ("Shaker", "C-5"),
    55: ("Crash", "C-5"), 56: ("Cowbell", "G-4"), 57: ("Crash", "C-5"), 59: ("Ride", "C-5"), 60: ("Tom", "C-5"),
    61: ("Tom", "G-4"), 62: ("Tom", "D-5"), 63: ("Tom", "C-5"), 64: ("Tom", "G-4"), 65: ("Tom", "E-4"),
    66: ("Tom", "C-4"), 69: ("Shaker", "C-5"), 70: ("Shaker", "C-5"), 75: ("Woodblock", "C-6"),
    76: ("Woodblock", "E-5"), 77: ("Woodblock", "C-5"),
}


def main():
    out = os.path.join(DATA, "Samples", "AY")
    os.makedirs(out, exist_ok=True)
    for name, (ticks, loop) in TEMPLATES.items():
        if len(ticks) > 64:
            sys.exit("%s: %d ticks (64 at most)" % (name, len(ticks)))
        with open(os.path.join(out, name + ".vts"), "w", newline="\n") as f:
            f.write(vts(ticks, loop))
    with open(os.path.join(DATA, "MidiImportAY.ini"), "w", newline="\n") as f:
        f.write("; File > Import MIDI's AY template set: hand-style samples (tools/make_ay_templates.py),\n"
                "; a bright attack, a clear body level, then movement, as AY musicians make them.\n"
                "; path or path,attack: the attack ornament's semitones, a tick each from the note's start.\n"
                "; The sound effects family keeps the measured General MIDI samples.\n\n[Families]\n")
        for fam, (name, attack) in enumerate(FAMILIES):
            path = "AY/%s.vts" % name if name else "GM/Programs/%03d %s.vts" % (fam * 8, "Guitar Fret Noise")
            f.write("%d=%s%s\n" % (fam, path, "," + attack if attack else ""))
        f.write("\n[Programs]\n")
        for p in range(120, 128):
            pass
        for p, (name, attack) in sorted(PROGRAMS.items()):
            f.write("%d=AY/%s.vts%s\n" % (p, name, "," + attack if attack else ""))
        sfx = ["Guitar Fret Noise", "Breath Noise", "Seashore", "Bird Tweet", "Telephone Ring", "Helicopter",
               "Applause", "Gunshot"]
        for i, n in enumerate(sfx):
            f.write("%d=GM/Programs/%03d %s.vts\n" % (120 + i, 120 + i, n))
        f.write("\n[Drums]\n")
        for key, (name, note) in sorted(DRUMS.items()):
            f.write("%d=AY/%s.vts,%s\n" % (key, name, note))
        f.write("Default=AY/ClosedHat.vts,C-5\n")
    print("%d templates" % len(TEMPLATES))


if __name__ == "__main__":
    main()
