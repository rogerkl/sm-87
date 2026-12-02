#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Roger Klaveness
"""A video of a recording session on SM-87 (30 fps, with its sound): the FM-1's panel with the firmware's own screen and
lights (after fm1-base web/fm1panel.js's drawing and the emulator's screen), a table of the drums and the tracks
(each one's channel and the program that plays it, recording, playing, muted) under the sampler's MIDI mode, a caption
for each step, and what is pressed. Wide (1920 x 1080): the title, what is pressed and the panel (its screen at 1x)
down the left, the table and the captions beside it. --tall (1080 x 1920, for shorts, under 3 minutes): the panel the
video's width, the title above it, the table and the caption below. What it shows and when is tools/demo_video/plan.py;
where, LAYOUTS below.

    .venv/bin/python tools/demo_video/video.py [--tall] [--out FILE.mp4] [--work DIR] [--no-build] [--no-run]
                                               [--still T ...]

It builds a host simulator with the release's sounds (resources/, the sounds' submodule: tools/mkrom.py --emu
--samples --kit, as the release's emulator has them; app/rom/emu_bank.h, yours if you have one, set aside meanwhile
and put back, and the host build made again with it) and keeps it in the work directory; --no-build uses the one
there. Then it writes the host script (the plan's set-up, then a frame and the lights every 1/30 s, the plan's presses
between), runs it, stops on a failed check (every take's events, the pattern's hits, each MIDI mode, each mute), draws
the frames and joins them with the sound in ffmpeg: the sound faded over the plan's FADE and raised to -1 dBFS at its
peak. --no-run draws from the last run's frames (a caption changed); --still T draws the frames at those times
(seconds) as PNGs in the work directory, and no video. Needs Pillow, numpy and ffmpeg. Work files and the video in
app/build/video (wide) or app/build/video-tall."""
import argparse
import math
import multiprocessing
import shutil
import subprocess
import sys
import wave
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import plan as P  # noqa: E402

FONTS = ROOT / "fm1-base/assets/fonts"
FPS = P.FPS
END, FADE, A, C = P.END, P.FADE, P.A, P.C
NF = int(round(END * FPS))


# ---- the host simulator, with the release's sounds ----

def build(log):
    r = subprocess.run([sys.executable, "tools/build.py", "../app", "--host"], cwd=ROOT / "fm1-base",
                       capture_output=True, text=True)
    log.write_text(r.stdout + r.stderr)
    if r.returncode:
        raise SystemExit(f"the host build failed ({log})")


def build_host(work):
    """the host simulator with resources/'s samples and kit, kept as work/sm87_host; app/rom/emu_bank.h as it was"""
    bank, kept = ROOT / "app/rom/emu_bank.h", work / "emu_bank.h.yours"
    if not (ROOT / "resources/samples").is_dir():
        raise SystemExit("no resources/samples: git submodule update --init resources")
    if kept.exists():
        raise SystemExit(f"{kept} is there (a run that didn't finish?): put it back as {bank} first")
    had = bank.exists()
    if had:
        shutil.move(bank, kept)
    try:
        r = subprocess.run([sys.executable, "-I", "tools/mkrom.py", "--emu", "--samples", "resources/samples", "--kit",
                            "resources/kit/kit.txt"], cwd=ROOT, capture_output=True, text=True)
        if r.returncode:
            raise SystemExit("mkrom.py --emu failed:\n" + r.stdout + r.stderr)
        build(work / "build.log")
        shutil.copy2(ROOT / "app/build/host/sm87_host", work / "sm87_host")
    finally:
        bank.unlink(missing_ok=True)
        if had:
            shutil.move(kept, bank)
        build(work / "build-back.log")          # (the host build as it was: your samples, or none)
    print(f"host: {work / 'sm87_host'}, with the release's sounds")


# ---- the host script ----

def ms_of(t):
    return int(round(t * 1000))


def actions():
    """the plan as host commands (ms, order, line, its duration in ms); the presses (from, to, what it is called)
    and the detents (ms, encoder, +-1) for the drawing"""
    cmds, press, turns = [], [], []
    for o, a in enumerate(A):
        t, kind = ms_of(a[0]), a[1]
        if kind == "tap":
            cmds += [(t, o, f"press {a[2]}", 2), (t + 120, o, f"release {a[2]}", 2)]
            press.append((t, t + 120, a[2], a[2]))
        elif kind == "note":                     # (KEY, velocity, seconds, its name)
            d = max(30, int(round(a[4] * 1000)))
            cmds += [(t, o, f"key {a[2]} down {a[3]}", 2), (t + d, o, f"key {a[2]} up", 2)]
            press.append((t, t + d, a[2], a[5]))
        elif kind == "hold":                     # (BUTTON, KEY, seconds, the key's name[, velocity, seconds before it])
            d = int(a[4] * 1000)
            vel = f" {a[6]}" if len(a) > 6 and a[6] else ""
            k = int(round(a[7] * 1000)) if len(a) > 7 else 150
            cmds += [(t, o, f"press {a[2]}", 2), (t + k, o, f"key {a[3]} down{vel}", 2),
                     (t + k + d, o, f"key {a[3]} up", 2), (t + k + d + 100, o, f"release {a[2]}", 2)]
            press += [(t, t + k + d + 100, a[2], a[2]), (t + k, t + k + d, a[3], a[5])]
        elif kind == "turn":                     # (ENCODER, detents, seconds between)
            s, gap = (1 if a[3] > 0 else -1), int(round(a[4] * 1000))
            for i in range(abs(a[3])):
                cmds.append((t + gap * i, o, f"turn {a[2]} {s} 1", 1))
                turns.append((t + gap * i, a[2], s))
        elif kind == "expect":
            cmds.append((t, o, f"expect {a[2]} {a[3]}", 0))
        else:
            raise SystemExit(f"plan: no action {kind}")
    cmds.sort()
    return cmds, press, turns


def host_script(cmds):
    L = P.setup() + ["wav video.wav"]
    now, i = 0, 0

    def frames_until(limit):
        nonlocal now, i
        while i < NF and int(round(i * 1000 / FPS)) < limit:
            due = int(round(i * 1000 / FPS))
            if due > now:
                L.append(f"wait {due - now}")
                now = due
            L.extend([f"shot f{i:05d}.png", "leds"])
            i += 1
    for at, _, line, dur in cmds:
        frames_until(at)
        if at > now:
            L.append(f"wait {at - now}")
            now = at
        L.append(line)
        now += dur
    frames_until(1 << 40)
    L += ["wavstop", "usb plug", "tap SEQ", "turn ALGO 13", "expect fn 13", "sysex_out", "tap REC", "wait 400",
          "sysex_out", "tap ARP", "turn ALGO 20", "tap REC", "wait 400", "sysex_out"]   # (the memory as the MMT-8's
    # and the HR-16's dumps, in host.log: to compare with the session's)
    return "\n".join(L) + "\n"


def run_host(work):
    frames = work / "frames"
    frames.mkdir(parents=True, exist_ok=True)
    for f in frames.glob("f*.png"):
        f.unlink()
    cmds, _, _ = actions()
    (work / "video.txt").write_text(host_script(cmds))
    host = work / "sm87_host"
    if not host.exists():
        raise SystemExit(f"no {host}: run without --no-build")
    r = subprocess.run([str(host), str(work / "video.txt"), str(frames)], cwd=ROOT, capture_output=True, text=True)
    (work / "host.log").write_text(r.stdout + r.stderr)
    fails = [l for l in r.stdout.splitlines() if "FAIL" in l]
    if r.returncode or fails:
        raise SystemExit("the host run failed (host.log):\n" + "\n".join(fails or r.stdout.splitlines()[-5:]))
    print(f"host: {NF} frames, every check passed")


# ---- the picture ----

def font(weight, size):
    return ImageFont.truetype(str(FONTS / f"BarlowSemiCondensed-{weight}.ttf"), size)


BG, INK, INK2, INK3, ACC, RED = (14, 15, 17), (232, 232, 234), (150, 155, 162), (78, 82, 88), (246, 141, 57), \
    (232, 72, 60)
SS = 2                                          # the panel's controls drawn at twice, then reduced
# the layouts: the frame (W, H); the panel's scale (its viewBox is 1000 x 640) and place; the title and the line under
# it (x, y, anchor, size); what is pressed (x, y, height, size; x None: centred); the table (x, y, the columns, a row's
# height, its width, the sizes: header, row, status); the caption (x, y, width, centred, the title's size, the
# text's, its first line, its line height, its most lines). The wide panel at 1.2: its screen (200 units) the
# emulator's 240 pixels, one to one.
LAYOUTS = {
    "wide": dict(W=1920, H=1080, PS=1.2, PX=56, PY=266, head=(60, 44, "lt", 64), sub=(62, 120, "lt", 26),
                 chip=(60, 192, 46, 27), table=(1310, 268, 1, 50, 560, 30, 27, 25),
                 cap=(1310, 744, 560, False, 40, 28, 58, 37, 7)),
    "tall": dict(W=1080, H=1920, PS=1.0, PX=40, PY=590, head=(540, 290, "mt", 92), sub=(540, 402, "mt", 34),
                 chip=(None, 500, 52, 31), table=(60, 1262, 2, 54, 960, 34, 29, 29),
                 cap=(60, 1560, 960, True, 52, 36, 72, 48, 6)),
}
LAY = LAYOUTS["wide"]
W, H, PS, PX, PY = LAY["W"], LAY["H"], LAY["PS"], LAY["PX"], LAY["PY"]
BODY, TRAY, KEY_W, KEY_B, KNOB, BTNC, LABEL = "#3a3d42", "#26282c", "#d9dadc", "#c9cacd", "#1f2124", "#2e3135", "#e8e8ea"
LIT, LIT_INK, LIT_W, LIT_B = "#f28a5a", "#2a140a", "#f6b48e", "#4cc3b6"
DIM, DIM_W, DIM_B = "#6e4636", "#e8c9b6", "#8ac6bf"
KNOBS = {"MASTER": (105, 100, 24), "SELECT": (215, 100, 24), "PRESET": (105, 205, 24), "ALGO": (215, 205, 24),
         "K1": (610, 100, 22), "K2": (714, 100, 22), "K3": (818, 100, 22), "K4": (922, 100, 22)}
KLABEL = {"MASTER": "MASTER", "SELECT": "SELECT", "PRESET": "PRESETS", "ALGO": "ALGORITHM", "K1": "KNOB1",
          "K2": "KNOB2", "K3": "KNOB3", "K4": "KNOB4"}
ROW1, ROW2 = ["FX", "SEL", "ENV", "LFO", "EDIT", "GLO"], ["HOME", "SAVE", "ARP", "SEQ", "PLAY", "REC"]
BTNS = {b: (582 + i * 63, 174, 54, 48) for i, b in enumerate(ROW1)}
BTNS.update({b: (582 + i * 63, 236, 54, 48) for i, b in enumerate(ROW2)})
BTNS["OCT-"], BTNS["OCT+"] = (72, 268, 82, 38), (170, 268, 82, 38)
KX0, KY0, KBW, KBH = 36, 340, 928, 270
PITCH = (KBW - 24) / 16
KW = PITCH * 0.78
WHITE = [(KX0 + 12 + i * PITCH + (PITCH - KW) / 2, KY0 + KBH * 0.43, KW, KBH * 0.52) for i in range(16)]
BLACK = [(KX0 + 12 + (a + 1) * PITCH - KW / 2, KY0 + KBH * 0.06, KW, KBH * 0.33)
         for a in (0, 1, 2, 4, 5, 7, 8, 9, 11, 12, 14)]
BEZEL = (300, 44, 236, 236)
SCREEN = (318, 62, 200)                         # the screen over the bezel, as the emulator places it


def use(layout):
    global LAY, W, H, PS, PX, PY
    LAY = LAYOUTS[layout]
    W, H, PS, PX, PY = LAY["W"], LAY["H"], LAY["PS"], LAY["PX"], LAY["PY"]


def sc(v):                                       # viewBox units to the supersampled panel's pixels
    return v * PS * SS


def reduce(im):
    return im.resize((im.width // SS, im.height // SS), Image.LANCZOS)


def panel_base():
    im = Image.new("RGBA", (round(sc(1000)), round(sc(640))), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)

    def rr(x, y, w, h, r, fill):
        d.rounded_rectangle([sc(x), sc(y), sc(x + w), sc(y + h)], radius=sc(r), fill=fill)
    rr(4, 4, 992, 632, 44, BODY)
    for k, (x, y, r) in KNOBS.items():
        d.ellipse([sc(x - r - 5), sc(y - r - 5), sc(x + r + 5), sc(y + r + 5)], fill=TRAY)
        d.text((sc(x), sc(y - r - 12)), KLABEL[k], font=font("SemiBold", round(sc(17))), fill=LABEL, anchor="ms")
    rr(58, 258, 210, 58, 14, TRAY)
    rr(*BEZEL, 26, "#111214")
    rr(568, 160, 400, 140, 18, TRAY)
    rr(KX0, KY0, KBW, KBH, 18, TRAY)
    return reduce(im)


SPR = {}


def sprite(key, box, draw):
    """a control's look over its box (viewBox units, padded), drawn at SS and reduced: (image, its place)"""
    if key not in SPR:
        x, y, w, h = box
        pad = 12
        x0, y0 = math.floor(sc(x - pad) / SS) * SS, math.floor(sc(y - pad) / SS) * SS
        im = Image.new("RGBA", (math.ceil(sc(w + 2 * pad) / SS) * SS + SS, math.ceil(sc(h + 2 * pad) / SS) * SS + SS),
                       (0, 0, 0, 0))
        draw(ImageDraw.Draw(im), x0, y0)
        SPR[key] = (reduce(im), (x0 // SS, y0 // SS))
    return SPR[key]


def button_sprite(b, state, pressed):
    x, y, w, h = BTNS[b]
    fill, ink = {"lit": LIT, "dim": DIM}.get(state, BTNC), LIT_INK if state == "lit" else LABEL

    def draw(d, x0, y0):
        d.rounded_rectangle([sc(x) - x0, sc(y) - y0, sc(x + w) - x0, sc(y + h) - y0], radius=sc(9), fill=fill,
                            outline="#ffffff" if pressed else "#4a4d52", width=round(sc(3.5 if pressed else 1.5)))
        cx = sc(x + w / 2) - x0
        if b == "PLAY":
            f = font("SemiBold", round(sc(12)))
            d.text((cx, sc(y + h / 2 - 1) - y0), "PLAY", font=f, fill=ink, anchor="ms")
            d.text((cx, sc(y + h / 2 + 12) - y0), "STOP", font=f, fill=ink, anchor="ms")
        else:
            d.text((cx, sc(y + h / 2 + 5) - y0), b, font=font("SemiBold", round(sc(15))), fill=ink, anchor="ms")
    return sprite(("b", b, state, pressed), (x, y, w, h), draw)


def key_sprite(kind, i, state, pressed):
    x, y, w, h = (WHITE if kind == "w" else BLACK)[i]
    fill = {"lit": LIT_W if kind == "w" else LIT_B, "dim": DIM_W if kind == "w" else DIM_B}.get(
        state, KEY_W if kind == "w" else KEY_B)

    def draw(d, x0, y0):
        d.rounded_rectangle([sc(x) - x0, sc(y) - y0, sc(x + w) - x0, sc(y + h) - y0], radius=sc(w / 2), fill=fill,
                            outline="#ffffff" if pressed else None, width=round(sc(4)) if pressed else 0)
        if pressed:                              # a finger on it
            cx, cy, r = sc(x + w / 2) - x0, sc(y + h * (0.72 if kind == "w" else 0.6)) - y0, sc(9)
            d.ellipse([cx - r, cy - r, cx + r, cy + r], fill="#202226")
    return sprite(("k", kind, i, state, pressed), (x, y, w, h), draw)


def knob_sprite(k, angle, active):
    x, y, r = KNOBS[k]

    def draw(d, x0, y0):
        cx, cy = sc(x) - x0, sc(y) - y0
        if active:
            q = sc(r + 9)
            d.ellipse([cx - q, cy - q, cx + q, cy + q], outline=ACC, width=round(sc(3)))
        q = sc(r)
        d.ellipse([cx - q, cy - q, cx + q, cy + q], fill=KNOB, outline="#44474c", width=round(sc(2)))
        a = math.radians(angle)
        ends = [(cx + math.sin(a) * sc(r - v), cy - math.cos(a) * sc(r - v)) for v in (5, 15)]
        d.line(ends, fill=LABEL, width=round(sc(3)))
        for px, py in ends:
            q = sc(1.5)
            d.ellipse([px - q, py - q, px + q, py + q], fill=LABEL)
    return sprite(("n", k, angle % 360, active), (x - r - 10, y - r - 10, 2 * r + 20, 2 * r + 20), draw)


def wrap(s, f, width):
    """s in lines of at most width (a no-break space keeps two words on one)"""
    out, line = [], ""
    for w in (w for w in s.split(" ") if w):
        t = (line + " " + w).strip()
        if f.getlength(t) <= width:
            line = t
        else:
            out.append(line)
            line = w
    return out + [line]


# ---- what the table shows at t (from the plan's EVENTS and PHASES) ----

def state(t):
    """the table at t: the mode (OMNI or the MULTI base), the program the keys play, and each row's (0 the drums,
    1-5 the tracks) pass, rec, done, ch, mute"""
    s = {"mode": 1, "program": 1, "rows": [dict(pass_=0, rec=0, done=0, ch=None, mute=0, at=-1.0) for _ in range(6)]}
    for r, (tk, prog, _) in enumerate([(0, 0, 0)] + P.TAKES):
        s["rows"][r]["ch"] = 10 if r == 0 else prog   # (the keys' channel in MULTI 1-16: the program's)
    for te, row, what, v in P.EVENTS:
        if te > t:
            break
        if row is None:
            s[what] = v
            if what == "mode":
                s["mode_at"] = te
        else:
            s["rows"][row]["pass_" if what == "pass" else what] = v
            s["rows"][row]["at"] = te
    return s


def phase(t):
    return next((p for p in reversed(P.PHASES) if p[0] <= t), P.PHASES[0])


def program_of(s, ch):
    """the program a channel plays (0: none, the sampler not hearing it)"""
    if s["mode"] == "OMNI":
        return s["program"]
    return (s["mode"] - 1 + ch - 1) % 32 + 1


class Video:
    def __init__(self, work):
        self.work = work
        self.leds = []
        for line in (work / "host.log").read_text().splitlines():
            if line.startswith("  leds: buttons"):
                a, b = line[len("  leds: buttons"):].split("|")
                p = b.split()
                self.leds.append((set(a.split()), p[1], p[3]))
        if len(self.leds) != NF:
            raise SystemExit(f"host.log has {len(self.leds)} frames' lights, the plan {NF}: run it again")
        _, self.press, self.turns = actions()
        self.f_chip = font("SemiBold", LAY["chip"][3])
        tb = LAY["table"]
        self.f_head, self.f_head2 = font("Bold", tb[5]), font("Medium", round(tb[5] * 0.8))
        self.f_row, self.f_row2, self.f_box = font("SemiBold", tb[6]), font("Medium", tb[6]), font("Bold", tb[6])
        self.f_status = font("Medium", tb[7])
        panel = panel_base()
        self.base = self.base_image(panel)
        self.empty = Image.new("RGBA", panel.size, (0, 0, 0, 0))
        self.caps = {}

    @staticmethod
    def base_image(panel):
        """what doesn't move: the title, the line under it, the panel"""
        im = Image.new("RGB", (W, H), BG)
        d = ImageDraw.Draw(im)
        x, y, anchor, n = LAY["head"]
        d.text((x, y), "SM-87", font=font("Bold", n), fill=INK, anchor=anchor)
        x, y, anchor, n = LAY["sub"]
        d.text((x, y), "A recording session  ·  " + P.SUB, font=font("Medium", n), fill=INK2, anchor=anchor)
        im.paste(panel, (PX, PY), panel)
        return im

    def caption(self, i):
        if i not in self.caps:
            _, _, w, centred, ft, fx, first, lh, most = LAY["cap"]
            f_text = font("Medium", fx)
            im = Image.new("RGBA", (w, first + lh * most + 20), (0, 0, 0, 0))
            d = ImageDraw.Draw(im)
            x, anchor = (w // 2, "mt") if centred else (0, "lt")
            d.text((x, 0), C[i][1], font=font("Bold", ft), fill=INK, anchor=anchor)
            lines = wrap(C[i][2], f_text, w)
            if len(lines) > most:
                raise SystemExit(f"plan: the caption at {C[i][0]} s takes {len(lines)} lines, the layout {most}")
            for k, line in enumerate(lines):
                d.text((x, first + k * lh), line, font=f_text, fill=INK2, anchor=anchor)
            self.caps[i] = im
        return self.caps[i]

    def chip(self, ms):
        """what is pressed, in words: while it is and 0.7 s after"""
        names = [name for a, b, _, name in self.press if a <= ms < b + 700]
        last = {}
        for t, e, s in self.turns:
            if t <= ms < t + 700:
                last[e] = s
        names += [f"{KLABEL[e]} turned {'right' if s > 0 else 'left'}" for e, s in last.items()]
        return "  +  ".join(dict.fromkeys(names))

    def table(self, d, t, ms):
        """the sampler's MIDI mode and the program the keys play; a row for the drums and each track: its channel,
        what plays it, and whether it records, plays or is muted; the transport under it"""
        x0, y0, cols, rh, tw, _, _, _ = LAY["table"]
        s, ph = state(t), phase(t)
        playing = ph[2] in ("drums", "take", "playing")
        mode = "OMNI ON" if s["mode"] == "OMNI" else f"MULTI {s['mode']}-{(s['mode'] + 14) % 32 + 1}"
        fresh = t - s.get("mode_at", -9) < 1.2 and s.get("mode_at", -9) > 0
        d.text((x0, y0), "SAMPLER", font=self.f_head2, fill=INK2, anchor="ls")
        w1 = self.f_head2.getlength("SAMPLER  ")
        d.text((x0 + w1, y0), mode, font=self.f_head, fill=ACC if fresh else INK, anchor="ls")
        keys = f"P{s['program']} {P.PROGRAMS.get(s['program'], '')}"
        d.text((x0 + tw, y0), keys, font=self.f_head, fill=INK, anchor="rs")
        d.text((x0 + tw - self.f_head.getlength(keys) - 12, y0), "KEYS", font=self.f_head2, fill=INK2, anchor="rs")
        per = 6 // cols
        cw = (tw - (cols - 1) * 24) / cols
        box = rh - 10
        for r in range(6):
            row = s["rows"][r]
            cx = x0 + (r // per) * (cw + 24)
            cy = y0 + 24 + (r % per) * rh
            name = "DR" if r == 0 else str(r)
            ch = row["ch"]
            prog = program_of(s, ch) if ch else 0
            if r == 0:
                text = "PATT 00" + (f"  ·  {[n for _, n in P.PASSES][row['pass_'] - 1]}" if 0 < row["pass_"] <= 4
                                    else "")
                if s["mode"] == "OMNI" and row["done"]:
                    text += f"  +  P{prog}"
                silent = False
            else:
                silent = prog not in P.PROGRAMS
                text = (f"P{prog} " + P.PROGRAMS.get(prog, "(empty)")) if (row["done"] or row["rec"]) else "—"
            recording = (r == 0 and 0 < row["pass_"] <= 4) or (r and row["rec"] and ph[2] == "take")
            counting = r and row["rec"] and ph[2] == "countin"
            sounding = row["done"] and playing and not row["mute"] and not silent
            bx = [cx, cy, cx + box, cy + box]
            if recording:
                d.rounded_rectangle(bx, radius=8, fill=RED)
                ink = (255, 255, 255)
            elif counting:
                on = (ms // 250) % 2 == 0
                d.rounded_rectangle(bx, radius=8, outline=RED if on else INK3, width=3)
                ink = INK
            elif sounding:
                d.rounded_rectangle(bx, radius=8, fill=ACC)
                ink = (30, 18, 8)
            elif row["done"] and not row["mute"]:
                d.rounded_rectangle(bx, radius=8, outline=INK if not silent else INK3, width=2)
                ink = INK if not silent else INK2
            else:
                d.rounded_rectangle(bx, radius=8, outline=INK3, width=2)
                ink = INK3 if not row["done"] else INK2
            d.text((cx + box / 2, cy + box / 2 + 1), name, font=self.f_box, fill=ink, anchor="mm")
            tx = cx + box + 14
            live = row["done"] or row["rec"] or r == 0
            d.text((tx, cy + box / 2), f"CH {ch}" if live else "CH –", font=self.f_row2,
                   fill=INK2 if live and not row["mute"] else INK3, anchor="lm")
            tx += self.f_row2.getlength("CH 10") + 16
            tag = "REC" if recording else "MUTED" if row["mute"] else ""
            tagw = self.f_row2.getlength(tag) + 8 if tag else 0
            f = self.f_row
            while f.getlength(text) > cx + cw - tagw - tx and f.size > 14:
                f = font("SemiBold", f.size - 1)
            d.text((tx, cy + box / 2), text, font=f,
                   fill=INK3 if row["mute"] or not live else INK2 if silent else INK, anchor="lm")
            if tag:
                d.text((cx + cw, cy + box / 2), tag, font=self.f_row2, fill=RED if recording else INK2, anchor="rm")
        y = y0 + 24 + per * rh + 10
        k = ph[2]
        if k == "drums":
            b = int((t - ph[0]) // P.BEAT) % 8 + 1
            txt = f"the drums alone  ·  pass {ph[3]}  ·  beat {b} of 8" + ("  ·  REC off" if ph[3] == 5 else "")
        elif k == "countin":
            txt = f"count-in  ·  {4 - int((t - ph[0]) // P.BEAT)}  ·  track {ph[3]}"
        elif k in ("take", "playing"):
            b = int((t - ph[-1]) // P.BEAT) % 16 + 1
            txt = (f"recording track {ph[3]}" if k == "take" else "playing part 00") + f"  ·  beat {b} of 16"
        else:
            txt = "stopped"
        d.text((x0 + (tw / 2 if cols > 1 else 0), y), txt, font=self.f_status, fill=INK2,
               anchor="mt" if cols > 1 else "lt")

    def frame(self, i):
        ms = int(round(i * 1000 / FPS))
        t = ms / 1000
        im = self.base.copy()
        scr = Image.open(self.work / f"frames/f{i:05d}.png").convert("RGB")
        # the panel: the screen over its bezel, the lights, what is pressed, the knobs
        n = round(SCREEN[2] * PS)
        im.paste(scr.resize((n, n), Image.LANCZOS), (PX + round(SCREEN[0] * PS), PY + round(SCREEN[1] * PS)))
        lit, white, black = self.leds[i]
        held = {c for a, b, c, _ in self.press if a <= ms < b}
        layer = self.empty.copy()
        for b in BTNS:
            layer.alpha_composite(*button_sprite(b, "lit" if b in lit else "", b in held))
        for kind, s, lst in (("w", white, WHITE), ("b", black, BLACK)):
            for k in range(len(lst)):
                layer.alpha_composite(*key_sprite(kind, k, {"#": "lit", "+": "dim"}.get(s[k], ""), f"{kind}{k}" in held))
        for k in KNOBS:
            n = sum(s for tt, e, s in self.turns if e == k and tt <= ms)
            active = any(e == k and tt <= ms < tt + 350 for tt, e, s in self.turns)
            layer.alpha_composite(*knob_sprite(k, (n * 18) % 360, active))
        im.paste(layer, (PX, PY), layer)
        d = ImageDraw.Draw(im)
        self.table(d, t, ms)
        # the caption, fading in over a quarter second; what is pressed
        ci = max([k for k in range(len(C)) if C[k][0] <= t + 1e-6], default=0)
        cap = self.caption(ci)
        a = min(1.0, (t - C[ci][0]) / 0.25) if ci else 1.0
        if a < 1.0:
            cap = cap.copy()
            cap.putalpha(cap.getchannel("A").point(lambda v: int(v * a)))
        im.paste(cap, LAY["cap"][:2], cap)
        chip = self.chip(ms)
        if chip:
            x, y, h, _ = LAY["chip"]
            f = self.f_chip
            room = (W - 2 * 60 if x is None else PX + round(1000 * PS) - x) - 36 - h * 0.45
            while f.getlength(chip) > room and f.size > 14:
                f = font("SemiBold", f.size - 1)
            cw = f.getlength(chip) + 36 + h * 0.45   # (room for the round end)
            x = (W - cw) / 2 if x is None else x
            d.rounded_rectangle([x, y, x + cw, y + h], radius=h / 2, fill=(38, 40, 44))
            d.ellipse([x + 14, y + h / 2 - 7, x + 28, y + h / 2 + 7], fill=LIT)
            d.text((x + 36, y + h / 2), chip, font=f, fill=INK, anchor="lm")
        if t > FADE[0]:                          # the end: to black
            g = max(0.0, 1.0 - (t - FADE[0]) / (FADE[1] - FADE[0]))
            im = Image.eval(im, lambda v: int(v * g))
        return im


V = None


def _frame_bytes(i):
    return V.frame(i).tobytes()


def sound(work, out):
    """the run's sound: faded over FADE (0 to -60 dB, then nothing), its peak raised to -1 dBFS"""
    w = wave.open(str(work / "frames/video.wav"))
    rate, n = w.getframerate(), w.getnframes()
    x = np.frombuffer(w.readframes(n), dtype=np.int16).reshape(-1, 2).astype(np.float32)
    t = np.arange(n) / rate
    p = np.clip((t - FADE[0]) / (FADE[1] - FADE[0]), 0.0, 1.0)
    x *= np.where(p >= 1.0, 0.0, 10.0 ** (-3.0 * p))[:, None]
    peak = float(np.abs(x).max()) or 1.0
    y = np.clip(np.round(x * (10.0 ** (-1.0 / 20.0) * 32767.0 / peak)), -32768, 32767).astype(np.int16)
    o = wave.open(str(out), "wb")
    o.setnchannels(2)
    o.setsampwidth(2)
    o.setframerate(rate)
    o.writeframes(y.tobytes())
    o.close()
    print(f"sound: its peak {20 * math.log10(peak / 32767):.1f} dBFS raised to -1 dBFS")


def main():
    global V
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--tall", action="store_true", help="1080 x 1920, for shorts")
    ap.add_argument("--work", type=Path)
    ap.add_argument("--out", type=Path)
    ap.add_argument("--no-build", action="store_true", help="the host simulator already in the work directory")
    ap.add_argument("--no-run", action="store_true", help="draw from the last run's frames")
    ap.add_argument("--still", type=float, nargs="+")
    a = ap.parse_args()
    layout = "tall" if a.tall else "wide"
    use(layout)
    work = (a.work or ROOT / ("app/build/video-tall" if a.tall else "app/build/video")).resolve()
    work.mkdir(parents=True, exist_ok=True)
    out = (a.out or work / f"sm87-session{'' if layout == 'wide' else '-' + layout}.mp4").resolve()
    if not a.no_run:
        if not a.no_build:
            build_host(work)
        run_host(work)
    V = Video(work)
    if a.still:
        for s in a.still:
            p = work / f"still-{layout}-{s:g}.png"
            V.frame(int(round(s * FPS))).save(p)
            print(p)
        return
    sound(work, work / "sound.wav")
    ff = subprocess.Popen(["ffmpeg", "-loglevel", "error", "-y", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}",
                           "-framerate", str(FPS), "-i", "-", "-i", str(work / "sound.wav"), "-c:v", "libx264",
                           "-preset", "medium", "-crf", "16", "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "256k",
                           "-ar", "48000", "-shortest", "-movflags", "+faststart", str(out)], stdin=subprocess.PIPE)
    with multiprocessing.get_context("fork").Pool() as pool:
        for i, b in enumerate(pool.imap(_frame_bytes, range(NF), chunksize=8)):
            ff.stdin.write(b)
            if i % 600 == 0:
                print(f"frame {i} of {NF}", flush=True)
    ff.stdin.close()
    if ff.wait():
        raise SystemExit("ffmpeg failed")
    print(out)


if __name__ == "__main__":
    main()
