#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Roger Klaveness
"""tools/frommemory.py on a made-up Axs7 memory file: the DRUMS bank's P1-P16 on SM-87's pads as Axs7 puts them
(web/sm87bank.js HR16_DRUMS; model/sm87.ts drumTune, drumFine), each sound START to END (reversed, a loop's end), and
the SAMPLES bank's samples as NN-NAME.wav, which tools/mkrom.py --samples takes with their names and settings.

  .venv/bin/python test/frommemory_test.py      (test/run.sh does it)
"""
import io
import json
import struct
import subprocess
import sys
import tempfile
import wave
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import mkrom  # noqa: E402

failed = checks = 0


def check(ok, what):
    global failed, checks
    checks += 1
    if not ok:
        failed += 1
        print("FAIL", what)


def wav(words, rate):
    b = io.BytesIO()
    with wave.open(b, "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(rate)
        w.writeframes(struct.pack(f"<{len(words)}h", *words))
    return b.getvalue()


def sample(sid, name, f, bank, slot, kgs, **kw):
    s = {"id": sid, "name": name, "file": f, "rate": 22199.53, "start": 0, "end": 100, "loopStart": 0, "loopEnd": 100,
         "loopMode": "drum", "reverse": False, "bankId": bank, "slot": slot,
         "sound": {"level": 80, "velLevel": 40, "filter": 99, "velFilter": 0, "release": 30, "velRelease": 0,
                   "lfoSpeed": 0, "lfoDepth": 0, "lfoDelay": 0, "pressure": 7},
         "keygroups": [dict({"id": f"k{sid}{i}", "sampleId": sid, "fixedPitch": False, "cents": 0, "semitones": 0},
                            **k) for i, k in enumerate(kgs)]}
    s.update(kw)
    return s


def main():
    ramp = list(range(0, 2000, 10))                      # 200 words, each its index * 10
    drums = [{"id": f"p{i}", "name": f"P{i + 1}", "pan": 0, "level": 99} for i in range(32)]
    drums[0].update(level=70, pan=-3)                    # KICK
    drums[2].update(level=60, pan=2)                     # CLS HAT
    mem = {"format": "axs7-memory", "version": 5, "slotCount": 16, "banks": [
        {"id": "D", "name": "DRUMS", "sm87": "drums", "programs": drums},
        {"id": "S", "name": "SAMPLES", "sm87": "samples", "programs": [{"id": f"s{i}"} for i in range(32)]}],
        "samples": [
            # KICK (P1): root 62, 25 cents: tune -2 (C3 plays it two below its root), FINE 4; START 10 to END 60
            sample("a", "BOOM", "samples/a.wav", "D", 0, [{"program": 0, "low": 0, "high": 127, "root": 62,
                                                         "cents": 25}], start=10, end=60),
            # CLS HAT (P3), reversed: words 150..20 backwards, as it plays
            sample("b", "TSS", "samples/b.wav", "D", 1, [{"program": 2, "low": 0, "high": 127, "root": 60,
                                                        "semitones": 3}], start=20, end=150, reverse=True),
            # a sampler sample in slot 2: program 1, keys 30-80, looped
            sample("c", "MY SAMPLE", "samples/c.wav", "S", 1, [{"program": 0, "low": 30, "high": 80, "root": 60}],
                   start=5, end=180, loopStart=40, loopEnd=180, loopMode="forward")]}
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        z = tmp / "memory.zip"
        with zipfile.ZipFile(z, "w") as zf:
            zf.writestr("memory.json", json.dumps(mem))
            for f in ("a", "b", "c"):
                zf.writestr(f"samples/{f}.wav", wav(ramp, 22200))
        out = tmp / "res"
        r = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "frommemory.py"), str(z), str(out)],
                           capture_output=True, text=True)
        check(r.returncode == 0, f"frommemory.py ran: {r.stderr.strip()}")
        kit = (out / "kit" / "kit.txt").read_text().splitlines()
        sounds = [ln.split() for ln in kit if ln.startswith("sound ")]
        pads = {ln.split()[1]: ln.split()[2:] for ln in kit if ln.startswith("pad ")}
        check([s[1] for s in sounds] == ["KICK", "CLHAT"] and sounds[0][3] == "vel=40",
              f"the kit's sounds, in the HR-16's order, named as its drums: {sounds}")
        check(pads.get("KICK") == ["KICK", "tune=-2", "fine=4", "level=70", "pan=-3", "note=36"],
              f"KICK's pad: tuned as C3 plays it, the program's level and pan: {pads.get('KICK')}")
        check(pads.get("CLHAT") == ["CLHAT", "tune=3", "level=60", "pan=2", "note=42", "group=1"],
              f"CLS HAT on the CLHAT pad, in the hats' group: {pads.get('CLHAT')}")
        check(len(pads) == 2, f"drums without a sample: no pad ({sorted(pads)})")
        x, rate, _, _ = mkrom.read_wav(out / "kit" / "KICK.wav")
        check(rate == 22200 and len(x) == 50 and round(x[0] * 32768) == 100,
              f"KICK's sound: START to END (50 words from 100), at its rate: {len(x)} from {x[0] * 32768:.0f}")
        x, _, _, _ = mkrom.read_wav(out / "kit" / "CLHAT.wav")
        check(len(x) == 130 and round(x[0] * 32768) == 1490 and round(x[-1] * 32768) == 200,
              f"the reversed hat: 149 down to 20 ({x[0] * 32768:.0f} .. {x[-1] * 32768:.0f}, {len(x)} words)")
        files = sorted(f.name for f in (out / "samples").iterdir())
        check(files == ["02-MY_SAMPLE.wav"], f"the sampler's sample, by slot: {files}")
        items = mkrom.load_items(mkrom.samples_in(out / "samples"))
        slot, name, words, p, pressure = items[0]
        check(slot == 1 and name == "MY SAMPLE" and pressure == 7, f"slot 2, its name, its pressure: {items[0][:2]}")
        check(mkrom.word(p, mkrom.P_SSTRT) == 5 and mkrom.word(p, mkrom.P_SEND) == 180 and
              mkrom.word(p, mkrom.P_SLOOP) == 40 and p[mkrom.P_RPMODE] == 2 and p[mkrom.P_LDNSS] == 80,
              "its START, END, loop, scan mode and level, as the memory had them")
        check(p[0] == 30 and p[1] == 80, f"program 1: keys 30-80 ({p[0]}-{p[1]})")
    print(f"frommemory: {checks} checks, {failed} failed")
    return failed != 0


if __name__ == "__main__":
    sys.exit(main())
