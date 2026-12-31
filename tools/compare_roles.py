#!/usr/bin/env python3
"""A song split into its parts, for judging File > Import MIDI's sample sets
one kind of sound at a time.

For each group of MIDI channels (drums, bass, leads, pads, plucks...): the
original (the MIDI played by a SoundFont through FluidSynth), and the group
imported and rendered with each sample set (vtimport midi2wav --only). The
four of a group are matched in loudness, so only the sound differs. An
index.html plays them side by side.

    tools/compare_roles.py --midi song.mid --out dir --vtimport build/vtimport \\
        --fluidsynth fluidsynth --soundfont FluidR3_GM.sf2 \\
        --group "Drums=10" --group "Bass=4,9" ...

A Windows fluidsynth.exe works from WSL when --out is on a Windows drive.
"""

import argparse
import array
import html
import math
import os
import struct
import subprocess
import sys
import wave

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(HERE, "..", "app", "data")
SETS = [("A library", "MidiImport.ini"), ("B measured GM", "MidiImportGM.ini"), ("C AY templates", "MidiImportAY.ini")]


def vlq_read(d, p):
    v = 0
    while True:
        c = d[p]
        p += 1
        v = (v << 7) | (c & 0x7F)
        if c < 0x80:
            return v, p


def vlq(v):
    out = [v & 0x7F]
    v >>= 7
    while v:
        out.insert(0, 0x80 | (v & 0x7F))
        v >>= 7
    return bytes(out)


def filter_midi(data, keep):
    """The file with only `keep`'s channel events (1-based); meta and sysex kept."""
    out = bytearray(data[:14])
    pos = 14
    while pos + 8 <= len(data):
        kind, length = data[pos:pos + 4], struct.unpack(">I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + length]
        pos += 8 + length
        if kind != b"MTrk":
            continue
        p, status, now, last, events = 0, 0, 0, 0, bytearray()
        while p < len(body):
            delta, p = vlq_read(body, p)
            now += delta
            b = body[p]
            if b == 0xFF:
                t = body[p + 1]
                n, q = vlq_read(body, p + 2)
                ev = body[p:q + n]
                p = q + n
            elif b in (0xF0, 0xF7):
                n, q = vlq_read(body, p + 1)
                ev = body[p:q + n]
                p = q + n
            else:
                if b & 0x80:
                    status = b
                    p += 1
                size = 1 if (status & 0xF0) in (0xC0, 0xD0) else 2
                ev = bytes([status]) + body[p:p + size]
                p += size
                if (status & 0x0F) + 1 not in keep:
                    continue
            events += vlq(now - last) + ev
            last = now
        out += b"MTrk" + struct.pack(">I", len(events)) + events
    return bytes(out)


def load(path):
    w = wave.open(path)
    params = w.getparams()
    frames = array.array("h", w.readframes(w.getnframes()))
    w.close()
    if params.nchannels == 1:  # as stereo
        frames = array.array("h", (x for v in frames for x in (v, v)))
        params = params._replace(nchannels=2)
    return params, frames


def rms(d):
    s = d[::5]
    return math.sqrt(sum(x * x for x in s) / max(1, len(s)))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--midi", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--vtimport", required=True)
    ap.add_argument("--fluidsynth", required=True)
    ap.add_argument("--soundfont", required=True, help="relative to --out for a Windows fluidsynth.exe")
    ap.add_argument("--group", action="append", required=True, help="Name=channels, e.g. Bass=4,9")
    args = ap.parse_args()
    os.makedirs(args.out, exist_ok=True)
    data = open(args.midi, "rb").read()
    song = os.path.splitext(os.path.basename(args.midi))[0]
    rows = []
    for g in args.group:
        name, chans = g.split("=", 1)
        keep = {int(c) for c in chans.split(",")}
        base = "%s - %s" % (song, name)
        mid = os.path.join(args.out, base + ".mid")
        with open(mid, "wb") as f:
            f.write(filter_midi(data, keep))
        files = [base + " - 0 original.wav"]
        subprocess.run([args.fluidsynth, "-ni", "-q", "-R", "0", "-C", "0", "-g", "0.6", "-r", "44100", "-F", files[0],
                        args.soundfont, base + ".mid"], cwd=args.out, check=True, stdout=subprocess.DEVNULL)
        for tag, ini in SETS:
            wav = "%s - %s.wav" % (base, tag)
            subprocess.run([args.vtimport, "midi2wav", mid, os.path.join(args.out, wav), "--ini", os.path.join(DATA, ini),
                            "--samples", os.path.join(DATA, "Samples"), "--only", chans],
                           check=True, stdout=subprocess.DEVNULL)
            files.append(wav)
        # the same loudness for all four: the loudest none of them clips at
        loaded = [load(os.path.join(args.out, f)) for f in files]
        target = min(rms(d) * 32000.0 / max(1, max(abs(x) for x in d)) for _, d in loaded)
        for f, (p, d) in zip(files, loaded):
            g_ = target / max(1.0, rms(d))
            w = wave.open(os.path.join(args.out, f), "wb")
            w.setparams(p)
            w.writeframes(array.array("h", (int(round(x * g_)) for x in d)).tobytes())
            w.close()
        rows.append((name, chans, files))
        print("%s (channels %s)" % (name, chans))
    cells = "".join(
        "<tr><th>%s<br><small>channels %s</small></th>%s</tr>\n" % (
            html.escape(n), html.escape(c),
            "".join('<td><audio controls preload="none" src="%s"></audio></td>' % html.escape(f) for f in fs))
        for n, c, fs in rows)
    with open(os.path.join(args.out, "index.html"), "w") as f:
        f.write("""<!doctype html><meta charset="utf-8"><title>%s: the parts, four ways</title>
<style>body{font:14px system-ui;margin:24px;background:#1e2128;color:#ddd}table{border-collapse:collapse}
th,td{padding:8px 10px;border-bottom:1px solid #333;text-align:left;vertical-align:middle}audio{width:230px}small{color:#999}</style>
<h1>%s: each part four ways</h1>
<p>Each row is one kind of sound, alone. The original is the MIDI played by the FluidR3 SoundFont; A, B and C are
the same notes imported into Vortex Tracker with each sample set (levels by role and buzz bass on) and rendered on
the emulated chip. The four in a row are matched in loudness.</p>
<table><tr><th>Part</th><th>Original MIDI instrument</th><th>A: original library</th><th>B: measured from FluidR3</th><th>C: AY templates</th></tr>
%s</table>
""" % (html.escape(song), html.escape(song), cells))


if __name__ == "__main__":
    sys.exit(main())
