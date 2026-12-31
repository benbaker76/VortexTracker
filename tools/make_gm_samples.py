#!/usr/bin/env python3
"""Makes the General MIDI sample set for File > Import MIDI.

Each of General MIDI's 128 programs (one held note) and each drum key (35-81)
is played through a SoundFont with FluidSynth, and vtimport's wav2vts turns
the recording into a Vortex Tracker sample:

    app/data/Samples/GM/Programs/000 Acoustic Grand Piano.vts ...
    app/data/Samples/GM/Drums/36 Bass Drum.vts ...
    app/data/MidiImportGM.ini   (File > Import MIDI's "General MIDI" set)

    tools/make_gm_samples.py --fluidsynth fluidsynth --soundfont FluidR3_GM.sf2 \\
        --vtimport build/vtimport --work build/gm

FluidR3_GM (Frank Wen, MIT licence) made the set in the repository. A
Windows fluidsynth.exe works from WSL if --work is on a Windows drive (the
paths it is given are relative to --work).
"""

import argparse
import os
import struct
import subprocess
import sys

PROGRAMS = [
    "Acoustic Grand Piano", "Bright Acoustic Piano", "Electric Grand Piano", "Honky-tonk Piano",
    "Electric Piano 1", "Electric Piano 2", "Harpsichord", "Clavinet",
    "Celesta", "Glockenspiel", "Music Box", "Vibraphone", "Marimba", "Xylophone", "Tubular Bells", "Dulcimer",
    "Drawbar Organ", "Percussive Organ", "Rock Organ", "Church Organ", "Reed Organ", "Accordion", "Harmonica",
    "Tango Accordion",
    "Nylon Guitar", "Steel Guitar", "Jazz Guitar", "Clean Guitar", "Muted Guitar", "Overdriven Guitar",
    "Distortion Guitar", "Guitar Harmonics",
    "Acoustic Bass", "Fingered Bass", "Picked Bass", "Fretless Bass", "Slap Bass 1", "Slap Bass 2",
    "Synth Bass 1", "Synth Bass 2",
    "Violin", "Viola", "Cello", "Contrabass", "Tremolo Strings", "Pizzicato Strings", "Orchestral Harp", "Timpani",
    "String Ensemble 1", "String Ensemble 2", "Synth Strings 1", "Synth Strings 2", "Choir Aahs", "Voice Oohs",
    "Synth Voice", "Orchestra Hit",
    "Trumpet", "Trombone", "Tuba", "Muted Trumpet", "French Horn", "Brass Section", "Synth Brass 1", "Synth Brass 2",
    "Soprano Sax", "Alto Sax", "Tenor Sax", "Baritone Sax", "Oboe", "English Horn", "Bassoon", "Clarinet",
    "Piccolo", "Flute", "Recorder", "Pan Flute", "Blown Bottle", "Shakuhachi", "Whistle", "Ocarina",
    "Square Lead", "Sawtooth Lead", "Calliope Lead", "Chiff Lead", "Charang Lead", "Voice Lead", "Fifths Lead",
    "Bass + Lead",
    "New Age Pad", "Warm Pad", "Polysynth Pad", "Choir Pad", "Bowed Pad", "Metallic Pad", "Halo Pad", "Sweep Pad",
    "Rain", "Soundtrack", "Crystal", "Atmosphere", "Brightness", "Goblins", "Echoes", "Sci-fi",
    "Sitar", "Banjo", "Shamisen", "Koto", "Kalimba", "Bagpipe", "Fiddle", "Shanai",
    "Tinkle Bell", "Agogo", "Steel Drums", "Woodblock", "Taiko Drum", "Melodic Tom", "Synth Drum", "Reverse Cymbal",
    "Guitar Fret Noise", "Breath Noise", "Seashore", "Bird Tweet", "Telephone Ring", "Helicopter", "Applause",
    "Gunshot",
]
DRUMS = [
    "Acoustic Bass Drum", "Bass Drum", "Side Stick", "Acoustic Snare", "Hand Clap", "Electric Snare",
    "Low Floor Tom", "Closed Hi-Hat", "High Floor Tom", "Pedal Hi-Hat", "Low Tom", "Open Hi-Hat",
    "Low-Mid Tom", "Hi-Mid Tom", "Crash Cymbal 1", "High Tom", "Ride Cymbal 1", "Chinese Cymbal",
    "Ride Bell", "Tambourine", "Splash Cymbal", "Cowbell", "Crash Cymbal 2", "Vibraslap",
    "Ride Cymbal 2", "Hi Bongo", "Low Bongo", "Mute Hi Conga", "Open Hi Conga", "Low Conga",
    "High Timbale", "Low Timbale", "High Agogo", "Low Agogo", "Cabasa", "Maracas",
    "Short Whistle", "Long Whistle", "Short Guiro", "Long Guiro", "Claves", "Hi Wood Block",
    "Low Wood Block", "Mute Cuica", "Open Cuica", "Mute Triangle", "Open Triangle",
]
FAMILIES = ["Piano", "Chromatic Percussion", "Organ", "Guitar", "Bass", "Strings", "Ensemble", "Brass",
            "Reed", "Pipe", "Synth Lead", "Synth Pad", "Synth Effects", "Ethnic", "Percussive", "Sound Effects"]

# The key each program is played at: middle C, lower for the low instruments
LOW = {42: 48, 43: 36, 47: 48, 57: 48, 58: 36, 67: 48, 70: 48, 87: 48, 116: 48, 117: 48}
HIGH = {72: 72}


# The instruments played with a vibrato: cents each way, ticks a cycle (8 is
# about 6 Hz), the tick it starts on. Added when the recording has none (a
# SoundFont's patches mostly leave vibrato to the mod wheel), as the
# original library's synths and long notes have it.
VIBRATO = {}
for p in (40, 41, 42, 43, 110, 111):           # solo strings, fiddle, shanai
    VIBRATO[p] = "20:8:10"
for p in (48, 49, 50, 51):                     # string ensembles
    VIBRATO[p] = "12:8:8"
for p in (52, 53, 54):                         # voices
    VIBRATO[p] = "15:9:8"
for p in range(56, 62):                        # brass
    VIBRATO[p] = "12:8:12"
for p in (62, 63):                             # synth brass
    VIBRATO[p] = "10:8:6"
for p in range(64, 72):                        # reeds
    VIBRATO[p] = "15:8:10"
for p in (72, 73, 75, 76, 77, 78, 79):         # pipes (not the recorder)
    VIBRATO[p] = "15:8:10"
for p in range(80, 88):                        # synth leads
    VIBRATO[p] = "20:8:6"
for p, v in {88: "15:9:0", 89: "20:8:0", 90: "15:8:0", 91: "20:9:0", 92: "20:8:0", 93: "10:8:0",
             94: "25:8:0", 95: "20:8:0"}.items():  # synth pads
    VIBRATO[p] = v


def key_for(program):
    if 32 <= program <= 39:
        return 36
    return LOW.get(program, HIGH.get(program, 60))


def vlq(v):
    out = [v & 0x7F]
    v >>= 7
    while v:
        out.insert(0, 0x80 | (v & 0x7F))
        v >>= 7
    return bytes(out)


def midi_file(channel, program, key, held, length, ppq=480):
    """One note: 120 BPM, so a beat (ppq ticks) is half a second."""
    tick = lambda s: int(s * 2 * ppq)
    ev = b""
    ev += vlq(0) + bytes([0xC0 | channel, program])
    ev += vlq(0) + bytes([0x90 | channel, key, 100])
    ev += vlq(tick(held)) + bytes([0x80 | channel, key, 0])
    ev += vlq(tick(length - held)) + b"\xff\x2f\x00"
    head = b"MThd" + struct.pack(">IHHH", 6, 0, 1, ppq)
    return head + b"MTrk" + struct.pack(">I", len(ev)) + ev


def note_name(n):
    names = ["C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"]
    return names[n % 12] + str(n // 12 + 1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--fluidsynth", required=True)
    ap.add_argument("--soundfont", required=True, help="relative to --work for a Windows fluidsynth.exe")
    ap.add_argument("--vtimport", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--data", default=os.path.join(os.path.dirname(__file__), "..", "app", "data"))
    args = ap.parse_args()

    data = os.path.abspath(args.data)
    out_programs = os.path.join(data, "Samples", "GM", "Programs")
    out_drums = os.path.join(data, "Samples", "GM", "Drums")
    os.makedirs(out_programs, exist_ok=True)
    os.makedirs(out_drums, exist_ok=True)
    os.makedirs(args.work, exist_ok=True)

    def render(name, midi):
        with open(os.path.join(args.work, name + ".mid"), "wb") as f:
            f.write(midi)
        subprocess.run([args.fluidsynth, "-ni", "-q", "-R", "0", "-C", "0", "-g", "0.6", "-r", "44100",
                        "-F", name + ".wav", args.soundfont, name + ".mid"],
                       cwd=args.work, check=True, stdout=subprocess.DEVNULL)
        return os.path.join(args.work, name + ".wav")

    def convert(wav, vts, extra):
        r = subprocess.run([args.vtimport, "wav2vts", wav, vts] + extra, check=True, capture_output=True, text=True)
        return r.stdout.split()[0]

    programs = {}
    for p, name in enumerate(PROGRAMS):
        key = key_for(p)
        wav = render("p%03d" % p, midi_file(0, p, key, 2.0, 2.3))
        rel = "GM/Programs/%03d %s.vts" % (p, name)
        extra = ["--note", str(key - 24)]
        if p in VIBRATO:
            extra += ["--vibrato", VIBRATO[p]]
        convert(wav, os.path.join(data, "Samples", rel), extra)
        programs[p] = rel
        print("program %3d %s" % (p, name))
    drums = {}
    for i, name in enumerate(DRUMS):
        key = 35 + i
        wav = render("d%02d" % key, midi_file(9, 0, key, 0.3, 1.6))
        rel = "GM/Drums/%02d %s.vts" % (key, name)
        note = convert(wav, os.path.join(data, "Samples", rel), ["--drum"])
        drums[key] = (rel, note)
        print("drum %2d %s at %s" % (key, name, note))

    with open(os.path.join(data, "MidiImportGM.ini"), "w", newline="\n") as f:
        f.write("; File > Import MIDI's General MIDI set: made by tools/make_gm_samples.py from\n"
                "; the FluidR3_GM SoundFont (Copyright (c) 2000-2002, 2008 Frank Wen, MIT licence).\n"
                "; Each program and drum key played and measured: its loudness, pitch and noise\n"
                "; over time (app/src/import/WavToSample). A path is under data/Samples.\n\n"
                "[Families]\n")
        for fam in range(16):
            f.write("%d=%s ; %s\n" % (fam, programs[fam * 8], FAMILIES[fam]))
        f.write("\n[Programs]\n")
        for p in range(128):
            f.write("%d=%s\n" % (p, programs[p]))
        f.write("\n[Drums]\n")
        for key, (rel, note) in sorted(drums.items()):
            f.write("%d=%s,%s\n" % (key, rel, note))
        f.write("Default=%s,%s\n" % drums[42])


if __name__ == "__main__":
    sys.exit(main())
