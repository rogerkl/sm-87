#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Roger Klaveness
"""The sounds a release package brings, from an Axs7 memory file (its saved memory: a .zip of memory.json and the
samples' WAV files), into the folder the builds take them from: resources/, the sm-87-sounds repository (a
submodule; README.md "The sounds").

  .venv/bin/python tools/frommemory.py MEMORY.zip [OUT]          (OUT: resources)

It writes, in place of what was there:
  OUT/kit/       the DRUMS bank as SM-87's drum kit: kit.txt and a WAV file a sound (tools/mkkit.py, mkrom.py --kit).
                 P1-P16 are the HR-16's drums, each on its pad, note and group (web/sm87bank.js HR16_DRUMS); a drum's
                 sound is its sample from START to END at its rate (reversed if it plays so, a loop's END its loop
                 end), its pad tuned as Axs7 tunes it (C3 plays the keygroup: its root, semitones and cents), at the
                 program's LEVEL and pan
  OUT/samples/   the SAMPLES bank's samples, NN-NAME.wav for slot NN, each with its settings in an "axs7" chunk (its
                 name, START, END, loop, scan mode, sound, keygroups: mkrom.py --samples)

The same as Axs7 puts into a package (model/sm87.ts sm87Contents), so a release package holds what Axs7 would make of
the memory file.
"""
import argparse
import io
import json
import re
import struct
import sys
import wave
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TUNE_KEY, TUNE_MAX, FINE_MAX, PAN_MAX = 60, 24, 16, 3   # (Axs7 model/sm87.ts SM87_TUNE_KEY ...)
LOOPED = ("forward", "alternating")


def hr16_drums():
    """web/sm87bank.js HR16_DRUMS: the HR-16's drums in its order (P1-P16), each its pad, name, note, group, poly"""
    js = (ROOT / "web" / "sm87bank.js").read_text()
    body = js[js.index("export const HR16_DRUMS"):]
    body = body[:body.index("];")]
    drums = []
    for m in re.finditer(r"\{([^}]*)\}", body):
        d = {k: (int(v) if v.lstrip("-").isdigit() else v.strip('"'))
             for k, v in re.findall(r'(\w+):\s*("[^"]*"|-?\d+)', m.group(1))}
        drums.append(d)
    if len(drums) != 16 or sorted(d["pad"] for d in drums) != list(range(16)):
        raise SystemExit("web/sm87bank.js HR16_DRUMS: not the 16 drums on the 16 pads")
    return drums


def wav_read(data):
    """16-bit mono PCM: (frames as bytes, rate, the other chunks [(id, body)])"""
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise SystemExit("not a WAV file")
    chunks, i = [], 12
    while i + 8 <= len(data):
        cid, n = data[i:i + 4], struct.unpack("<I", data[i + 4:i + 8])[0]
        chunks.append((cid, data[i + 8:i + 8 + n]))
        i += 8 + n + (n & 1)
    fmt = dict(chunks)[b"fmt "]
    tag, ch, rate, _, _, bits = struct.unpack("<HHIIHH", fmt[:16])
    if (tag, ch, bits) != (1, 1, 16):
        raise SystemExit(f"a WAV of format {tag}, {ch} channels, {bits} bits: Axs7's are 16-bit mono")
    return dict(chunks)[b"data"], rate, [(c, b) for c, b in chunks if c not in (b"fmt ", b"data")]


def wav_write(path, frames, rate, extra=()):
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(frames)
    b = bytearray(buf.getvalue())
    for cid, body in extra:
        b += cid + struct.pack("<I", len(body)) + body + (b"\0" if len(body) & 1 else b"")
    struct.pack_into("<I", b, 4, len(b) - 8)
    path.write_bytes(bytes(b))


def safe(name):
    return re.sub(r"[^A-Za-z0-9]+", "_", name).strip("_") or "SAMPLE"


KIT_HEAD = """\
# SM-87's drum kit, made by tools/frommemory.py from an Axs7 memory file ({src}): its DRUMS bank, the HR-16's drums
# P1-P16 on SM-87's pads (web/sm87bank.js HR16_DRUMS), each sound its sample from START to END. Change it in Axs7 and
# make it again rather than here. A release package brings it, with the samples beside it (the release workflow:
# tools/mkrom.py PACKAGE --samples resources/samples --kit resources/kit/kit.txt); the host simulator and the browser
# emulator have the kit built in (app/fm1.toml gen: tools/mkkit.py).
#
#   sound NAME FILE [vel=N]
#       a WAV file in this folder, mixed down to mono, at one of the sampler's rates (or resampled to the nearest),
#       12 bits as the sampler keeps it. NAME: up to 6 characters. vel: velocity's say in its level, 0..99 (the
#       sampler's VEL>LV; 60 unless told)
#   pad NAME SOUND [tune=N] [fine=N] [level=N] [pan=N] [note=N] [group=N] [poly=N]
#       the pads in order, up to 16 (the white keys from the lowest); SOUND a sound's NAME. tune: semitones
#       (-24..24), fine: sixteenths of a semitone more (-16..16, 0), level 0..99 (85), pan -3..3 (0), note: its MIDI
#       note (General MIDI's), group: pads that cut each other (the hats: 1), poly: its voices at once, 1 or 2 (the
#       HR-16's crash: 2; its ride has one)
#
# A pad saved keeps its sound by number: the sounds are in the HR-16's order, P1-P16, each kit made the same way.
"""


def sound_image(s, frames):
    """a sample's words from START to END as the sampler plays it (reversed if it plays so; a loop ends it)"""
    n = len(frames) // 2
    start, end = int(s["start"]), int(s["end"])
    if s.get("loopMode") in LOOPED:
        end = min(end, int(s["loopEnd"]))
    if s.get("reverse"):
        w = struct.unpack(f"<{n}h", frames)[::-1]
        frames = struct.pack(f"<{n}h", *w)
        start, end = n - end, n - start
    start, end = max(0, start), min(n, end)
    return frames[2 * start:2 * end]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("memory", type=Path, help="Axs7's saved memory (.zip)")
    ap.add_argument("out", type=Path, nargs="?", default=ROOT / "resources")
    a = ap.parse_args()
    z = zipfile.ZipFile(a.memory)
    mem = json.loads(z.read("memory.json"))
    if mem.get("format") != "axs7-memory":
        raise SystemExit(f"{a.memory}: not an Axs7 memory file")
    banks = {b.get("sm87"): b for b in mem["banks"] if b.get("sm87")}
    if "drums" not in banks and "samples" not in banks:
        raise SystemExit(f"{a.memory}: no DRUMS or SAMPLES bank for SM-87 in it")
    samples = mem["samples"]
    by_id = {s["id"]: s for s in samples}
    notes = []

    kit_dir, smp_dir = a.out / "kit", a.out / "samples"
    for d in (kit_dir, smp_dir):
        d.mkdir(parents=True, exist_ok=True)
        for f in list(d.glob("*.wav")) + list(d.glob("kit.txt")):
            f.unlink()

    # the drum kit: the DRUMS bank's P1-P16
    bank = banks.get("drums")
    if bank:
        drums, mine = hr16_drums(), sorted((s for s in samples if s.get("bankId") == bank["id"]),
                                           key=lambda s: s.get("slot") or 0)
        sounds, sound_of, pads = [], {}, [None] * 16
        for i, drum in enumerate(drums):
            kgs = [k for s in mine for k in s["keygroups"] if k["program"] == i]
            s = by_id.get(kgs[0]["sampleId"]) if kgs else None
            pad = {"name": drum["name"], "note": drum["note"], "group": drum.get("group", 0),
                   "poly": drum.get("poly", 1), "sound": None}
            if s is not None:
                if len(kgs) > 1:
                    notes.append(f"{drum['drum']}: {len(kgs)} keygroups, a drum plays its first one")
                if s["id"] not in sound_of:
                    frames, rate, _ = wav_read(z.read(s["file"]))
                    image = sound_image(s, frames)
                    if not image:
                        notes.append(f"{drum['drum']}: {s['name']} has nothing between START and END")
                    else:
                        sound_of[s["id"]] = drum["name"]
                        sounds.append((drum["name"], f"{drum['name']}.wav", int(round(s["sound"]["velLevel"]))))
                        wav_write(kit_dir / f"{drum['name']}.wav", image, rate)
                if s["id"] in sound_of:
                    k, prog = kgs[0], bank["programs"][i]
                    tune = (0 if k.get("fixedPitch") else TUNE_KEY - k["root"]) + k["semitones"]
                    fine = round(k["cents"] * 16 / 100)
                    pad.update(sound=sound_of[s["id"]], tune=max(-TUNE_MAX, min(TUNE_MAX, tune)),
                               fine=max(-FINE_MAX, min(FINE_MAX, fine)),
                               level=max(0, min(99, int(round(prog.get("level", s["sound"]["level"]))))),
                               pan=max(-PAN_MAX, min(PAN_MAX, int(round(prog.get("pan", 0))))))
            pads[drum["pad"]] = pad
        lines = [KIT_HEAD.format(src=a.memory.name)]
        lines += [f"sound {n:6} {f} vel={v}" for n, f, v in sounds] + [""]
        for p in pads:
            if p["sound"] is None:
                notes.append(f"pad {p['name']}: no sound")
                continue
            opt = [f"{k}={p[k]}" for k in ("tune", "fine") if p[k]] + [f"level={p['level']}"]
            opt += [f"pan={p['pan']}"] if p["pan"] else []
            opt += [f"note={p['note']}"] + [f"{k}={p[k]}" for k, d in (("group", 0), ("poly", 1)) if p[k] != d]
            lines.append(f"pad {p['name']:6} {p['sound']:6} {' '.join(opt)}")
        (kit_dir / "kit.txt").write_text("\n".join(lines) + "\n")
        print(f"{kit_dir}: {len(sounds)} sounds, {sum(p['sound'] is not None for p in pads)} pads")

    # the samples: the SAMPLES bank's, by slot
    bank = banks.get("samples")
    n = 0
    for s in sorted((s for s in samples if bank and s.get("bankId") == bank["id"] and s.get("slot") is not None),
                    key=lambda s: s["slot"]):
        if s["slot"] >= 16:
            notes.append(f"{s['name']}: slot {s['slot'] + 1}, SM-87 has 16: left out")
            continue
        frames, rate, extra = wav_read(z.read(s["file"]))
        keep = ("start", "end", "loopStart", "loopEnd", "loopMode", "reverse", "sound")
        settings = {k: s[k] for k in keep if k in s}
        settings["keygroups"] = [{k: kg[k] for k in ("program", "low", "high", "root", "semitones", "cents",
                                                      "fixedPitch") if k in kg} for kg in s["keygroups"]]
        meta = json.dumps({"name": s["name"], "settings": settings}, separators=(",", ":")).encode()
        extra = [(c, b) for c, b in extra if c != b"axs7"] + [(b"axs7", meta)]
        wav_write(smp_dir / f"{s['slot'] + 1:02d}-{safe(s['name'])}.wav", frames, rate, extra)
        n += 1
    print(f"{smp_dir}: {n} samples")
    for line in notes:
        print("note:", line)


if __name__ == "__main__":
    sys.exit(main())
