#!/usr/bin/env python3
"""Runs vtcli (libvt) over every module in manifest.json and compares its
.vt2 dumps and PCM renders with the C# library's, by SHA-256.

    tools/golden/compare.py <vtcli> [--modules DIR] [--out DIR] [--filter TEXT] [-j N]

DIR defaults to the C# repo's Data/TestModules. For a PCM mismatch it reports
the first differing frame and the largest sample difference, which is what
tells a rounding slip (a difference of 1) from a real bug, provided
tools/golden/out holds the C# PCM (run.sh writes it there).
"""

import argparse
import concurrent.futures
import hashlib
import json
import os
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_MODULES = "/mnt/d/Projects/GitHub/VortexTracker-CSharp/Data/TestModules"


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def pcm_diff(a, b):
    """First differing frame and the largest |difference| of a sample."""
    if not os.path.exists(a) or not os.path.exists(b):
        return None
    da, db = open(a, "rb").read(), open(b, "rb").read()
    n = min(len(da), len(db)) // 2
    sa = struct.unpack("<%dh" % n, da[: n * 2])
    sb = struct.unpack("<%dh" % n, db[: n * 2])
    first, worst = None, 0
    for i in range(n):
        d = abs(sa[i] - sb[i])
        if d:
            if first is None:
                first = i // 2
            worst = max(worst, d)
    return {"first_frame": first, "max_diff": worst, "len_ours": len(db) // 4, "len_cs": len(da) // 4}


def run_one(args, entry):
    rel = entry["Path"]
    src = os.path.join(args.modules, rel)
    base = os.path.join(args.out, rel)
    os.makedirs(os.path.dirname(base), exist_ok=True)
    r = subprocess.run([args.vtcli, src, base], capture_output=True, text=True)
    result = {"path": rel, "problems": []}
    if entry.get("Loader") != "ok":
        result["skipped"] = entry.get("Loader")
        return result
    if r.returncode not in (0,):
        result["problems"].append("vtcli exit %d: %s" % (r.returncode, (r.stdout + r.stderr).strip()[-300:]))
    for v in entry.get("Vt2") or []:
        ours = os.path.join(args.out, v["File"])
        if not os.path.exists(ours) or sha(ours) != v["Sha256"]:
            result["problems"].append("vt2 differs: " + v["File"])
    for p in entry.get("Pcm") or []:
        ours = os.path.join(args.out, p["File"])
        if not os.path.exists(ours):
            result["problems"].append("%s pcm missing" % p["Kind"])
        elif sha(ours) != p["Sha256"]:
            d = pcm_diff(os.path.join(HERE, "out", p["File"]), ours)
            result["problems"].append("%s pcm differs %s" % (p["Kind"], d))
    return result


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("vtcli")
    ap.add_argument("--modules", default=DEFAULT_MODULES)
    ap.add_argument("--out", default=os.path.join(HERE, "cpp-out"))
    ap.add_argument("--filter", default="")
    ap.add_argument("-j", type=int, default=os.cpu_count() or 4)
    args = ap.parse_args()

    manifest = json.load(open(os.path.join(HERE, "manifest.json")))
    entries = [e for e in manifest["Modules"] if args.filter in e["Path"]]
    ok = bad = skipped = 0
    with concurrent.futures.ThreadPoolExecutor(args.j) as pool:
        for r in pool.map(lambda e: run_one(args, e), entries):
            if "skipped" in r:
                skipped += 1
            elif r["problems"]:
                bad += 1
                print("FAIL", r["path"])
                for p in r["problems"]:
                    print("     ", p)
            else:
                ok += 1
    print("%d match, %d differ, %d skipped (the C# could not load them)" % (ok, bad, skipped))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
