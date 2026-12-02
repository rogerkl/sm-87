# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Roger Klaveness
"""The demo video's plan (tools/demo_video/video.py): a recording session on SM-87 as it ships, with the release's
sounds (sm-87-sounds: the HR-16 kit and six samples), what is pressed when, what the table beside the panel shows,
and the captions. Times are in seconds from the video's start; 120 BPM, a beat half a second.

The session, as recorded on an FM-1 on 2026-11-29:
  - set up before the video (SETUP): the MIDIVerb on FX 27 at RET 60, each slot's send and pan, 16 voices for the
    sampler and for the drums, the sampler in MULTI 1-16;
  - the drums: pattern 00 on the ARP page, its quantize set to 1/8, recorded as it loops, a pass each: the closed
    hat (FILL: OCT+ held, the key held for the pass, repeating in eighths), the kick, the snare, PERC 4; a fifth pass
    with REC off, then stop;
  - part 00 on the SEQ page, a take a track: track 1 on P1, then set to channel 3 (the marimba); track 2 on P4, track
    3 on P2, track 4 on P1, track 5 on P5 an octave down; the program chosen with PRESET on HOME;
  - as it plays on, the sampler's MIDI mode (GLO, K2), 8 beats each: OMNI ON, MULTI 1-16 .. 5-20, 29-12 .. 32-15,
    1-16;
  - the drums muted (SEL + the 9th white key), then tracks 1 to 5 (SEL + white keys 1-5), 8 beats each.

What is played is that session's own, from its dumps (the HR-16's, sm87d.syx, and the MMT-8's, sm87.syx): HITS and
TRACKS, every hit and note at its clock and velocity, the light touches included (track 1's two G3s at velocity 25,
track 5's G3 at 1). The keys go down at their clocks; video.py checks every take's events and the pattern's hits."""

FPS = 30
BEAT = 0.5                                       # 120 BPM
TICK = BEAT / 96.0
PASS, ROUND, COUNT_IN = 8 * BEAT, 16 * BEAT, 4 * BEAT   # the pattern, the part, the MMT-8's count-in
HIT_LATE = 0.015                                 # a pad a little after its clock (on the 1/16 grid all the same): the
                                                 # first after PLAY, not with it
NOTE_EARLY = 0.004                               # a key this much before its note's clock, and held this much longer
NOTE_LONGER = 0.003                              # than its length: the keys' way in (a few ms), so the takes come out
                                                 # as the session's dumps have them

# ---- the session's notes (its dumps) ----

# pattern 00: (clock, pad from 0, velocity); 8 beats. Pads: KICK 0, SNARE 1, CLHAT 2, PERC4 15 (white keys 1, 2, 3, 16)
HITS = [(0, 0, 127), (0, 2, 127), (48, 2, 127), (96, 2, 127), (96, 15, 127), (144, 0, 111), (144, 1, 127),
        (144, 2, 127), (192, 2, 127), (240, 2, 127), (288, 0, 127), (288, 2, 127), (288, 15, 63), (336, 2, 127),
        (384, 0, 127), (384, 2, 127), (432, 2, 127), (480, 2, 127), (528, 0, 127), (528, 1, 127), (528, 2, 127),
        (528, 15, 63), (576, 2, 127), (624, 2, 127), (672, 0, 127), (672, 2, 127), (720, 2, 127)]
PASSES = [(2, "CLOSED HAT"), (0, "KICK"), (1, "SNARE"), (15, "PERC 4")]   # (pad, name), in the order recorded
PAD_NAME = {0: "KICK", 1: "SNARE", 2: "CLHAT", 15: "PERC4"}

# part 00, 16 beats: each track's notes (clock, MIDI note, velocity, length in clocks)
TRACKS = {
    1: [(43, 53, 127, 44), (50, 55, 25, 14), (142, 53, 127, 47), (428, 53, 115, 41), (524, 53, 127, 50),
        (576, 61, 127, 38), (624, 53, 127, 44), (669, 61, 127, 41), (722, 53, 127, 39), (811, 53, 127, 44),
        (818, 55, 25, 14), (910, 53, 127, 47), (1196, 53, 115, 41), (1292, 53, 127, 50), (1344, 61, 127, 38),
        (1392, 53, 127, 44), (1437, 61, 127, 41), (1490, 53, 127, 39)],
    2: [(0, 65, 127, 287), (293, 60, 127, 92), (385, 67, 127, 283), (676, 60, 56, 87), (771, 65, 92, 285),
        (1059, 60, 121, 84), (1155, 68, 114, 273)],
    3: [(0, 56, 127, 203), (289, 55, 127, 90), (386, 58, 101, 187), (678, 55, 103, 83), (775, 56, 127, 171),
        (1057, 55, 119, 86), (1152, 60, 127, 260)],
    4: [(0, 72, 127, 219), (288, 70, 125, 92), (384, 73, 127, 173), (672, 75, 113, 41), (768, 72, 127, 262),
        (1056, 70, 127, 92), (1152, 72, 127, 229)],
    5: [(144, 53, 127, 232), (192, 41, 119, 189), (528, 53, 116, 232), (576, 41, 127, 189), (912, 53, 114, 178),
        (960, 41, 111, 189), (1296, 53, 127, 171), (1296, 55, 1, 14), (1344, 41, 114, 163)],
}
# the takes: (track, the program the keys play, the octave)
TAKES = [(1, 1, 0), (2, 4, 0), (3, 2, 0), (4, 1, 0), (5, 5, -1)]
TRACK1_CH = 3                                    # track 1's channel, set after its take
PROGRAMS = {1: "BASS / PIANO", 2: "VIBRAPHONE", 3: "MARIMBA", 4: "SIMPLE PAD", 5: "METALLIC"}   # (6-32: empty)

# the 27 keys from F3 (MIDI 53 at octave 0) as the host names them
KEYS = ["w0", "b0", "w1", "b1", "w2", "b2", "w3", "w4", "b3", "w5", "b4", "w6", "w7", "b5", "w8", "b6", "w9", "b7",
        "w10", "w11", "b8", "w12", "b9", "w13", "w14", "b10", "w15"]
NOTE_NAMES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]


def note_name(n):
    return f"{NOTE_NAMES[n % 12]}{n // 12 - 1}"


# ---- set up before the video (host script lines: stopped, silent) ----
# MULTI 1-16 (GLO's MIDI: K2 from OMNI OFF two on); the MIX's pans (GLO again: K3 the slot, K2 the pan); the VOICES
# (GLO a third time: K1 6 -> 16, the drums' 16 already); FX 27 at RET 60 (FX: K1 from 29, K2 from 99); the slots'
# sends (FX again: K3 the slot, K1 the send); HOME on slot 1
SENDS = [0, 90, 65, 60, 90, 80]
PANS = [0, 0, -20, -15, 15, 20]


def setup():
    L = ["wait 300", "expect drpat 0", "expect drquant 3", "expect tempo 120", "expect program 1",
         "tap GLO", "expect page 11", "turn K2 2 40", "expect s7mode 2", "expect multibase 1",
         "tap GLO", "expect page 12"]
    for s, p in enumerate(PANS):
        if s:
            L.append("turn K3 1 40")
        if p:
            L.append(f"spin K2 {p}")
        L.append(f"expect mixpan{s + 1} {p}")
    L += ["tap GLO", "expect page 13", "spin K1 10", "expect poly 16", "expect drpoly 16",
          "tap FX", "expect page 14", "turn K1 -2 40", "spin K2 -39", "expect fxprog 27", "expect fxret 60",
          "expect fxon 1",
          "tap FX", "expect page 15", "spin K3 -15"]
    for s, v in enumerate(SENDS):
        if s:
            L.append("turn K3 1 40")
        if v:
            L.append(f"spin K1 {v}")
        L.append(f"expect fxsend{s + 1} {v}")
    L += ["tap HOME", "spin SELECT -15", "expect page 0", "expect slot 1", "wait 3000"]   # (all settled)
    return L


# ---- the session ----
# actions: (t, "tap", BUTTON) | (t, "note", KEY, velocity, seconds held, label) | (t, "hold", BUTTON, KEY, seconds,
# label) | (t, "turn", ENCODER, detents, seconds between) | (t, "expect", WHAT, VALUE). Buttons, keys and encoders as
# the host names them (fm1-base host/plat_host.c: w0..w15, b0..b10; SELECT, ALGO, PRESET, K1..K4). A tap is acted on
# as it goes down (PLAY, the pages), REC as it comes up 0.12 s later.
A, C = [], []
PHASES = []        # (from, to, what, ...) for the line under the table: stopped, drums (pass), countin (track), take
                   # (track, the part's start), playing (the part's start)
EVENTS = []        # (t, row, what, value): the table's rows (0 the drums, 1-5 the tracks): rec (1 recording, 0 not),
                   # done, ch, mute; program (the one shown: row None), mode ("OMNI" or the MULTI base, 1..32)


def at(t, *a):
    A.append((round(t, 3),) + a)


def cap(t, title, text):
    C.append((round(t, 3), title, text))


def ev(t, row, what, value):
    EVENTS.append((round(t, 3), row, what, value))


def turn(t, enc, n, gap=0.3):
    at(t, "turn", enc, n, gap)
    return t + gap * (abs(n) - 1)                # (the last detent's time)


INTRO = 5.0
cap(0.0, "A recording session", "SM-87 as it ships: the HR-16 kit and six samples (sm-87-sounds). Set up first: the "
    "MIDIVerb on FX 27 at RET 60, the slots' sends and pans, 16 voices for the sampler and the drums, and "
    "the sampler in MULTI 1-16.")
ev(0.0, None, "program", 1)
ev(0.0, None, "mode", 1)

# the drums: ARP, REC, PLAY; a pass each, then one with REC off; stop
T_ARP = INTRO
at(T_ARP, "tap", "ARP")
at(T_ARP + 0.3, "expect", "page", "10")
turn(T_ARP + 0.6, "K2", -2)                      # the quantize, 1/16 to 1/8: FILL's rate, the hats' eighths (every
at(T_ARP + 1.2, "expect", "drquant", "1")        # hit of the pattern is on one)
at(T_ARP + 1.5, "tap", "REC")
at(T_ARP + 1.8, "expect", "drrec", "1")
D0 = T_ARP + 2.4                                 # PLAY: pass 1 from here
at(D0, "tap", "PLAY")
cap(T_ARP, "Drums: pattern 00", "ARP, the drum machine. K2 sets the quantize to 1/8; REC, then PLAY: the pattern "
    "loops, 8 beats, and the pads played on the white keys go in as it goes round, each on the nearest eighth.")
for i, (pad, name) in enumerate(PASSES):
    t0 = D0 + i * PASS
    if i == 0:                                   # the hat: FILL (OCT+ held), the key held from beat 1 past the last
        at(t0 - 0.315, "hold", "OCT+", f"w{pad}", PASS - 0.2, f"white key {pad + 1}  ·  {PAD_NAME[pad]}", 127,
           0.315 + HIT_LATE)                     # eighth (tick 732), up before the next pass
        at(t0 + PASS - 0.05, "expect", "drhits", str(sum(1 for h in HITS if h[1] == pad)))
    else:
        for tick, p, vel in HITS:
            if p == pad:
                at(t0 + tick * TICK + HIT_LATE, "note", f"w{pad}", vel, 0.08,
                   f"white key {pad + 1}  ·  {PAD_NAME[pad]}")
    ev(t0, 0, "pass", i + 1)
    cap(t0, f"Pass {i + 1}: {name.lower() if name != 'PERC 4' else name}",
        ["FILL: OCT+ held, and white key 3 held from beat 1. The hat repeats on the quantize grid, eighth notes, at "
         "the velocity it was hit at, and every one goes in.",
         "White key 1. Each hit is heard as it's played, and plays back from the next pass.",
         "White key 2.",
         "White key 16, softer the second and third time."][i])
DREC_OFF = D0 + 4 * PASS
at(DREC_OFF + 0.3, "tap", "REC")
at(DREC_OFF + 0.7, "expect", "drrec", "0")
at(DREC_OFF + 0.7, "expect", "drhits", str(len(HITS)))
ev(DREC_OFF + 0.42, 0, "pass", 0)
ev(DREC_OFF + 0.42, 0, "done", 1)
cap(DREC_OFF, "Pattern 00", f"REC off: {len(HITS)} hits in 8 beats, played once more.")
D_STOP = D0 + 5 * PASS - 0.05
at(D_STOP, "tap", "PLAY")
PHASES.append((0.0, D0, "stopped"))
PHASES += [(D0 + i * PASS, D0 + (i + 1) * PASS, "drums", i + 1) for i in range(5)]

# the sequencer: SEQ; a take a track
T_SEQ = D_STOP + 1.05
at(T_SEQ, "tap", "SEQ")
at(T_SEQ + 0.3, "expect", "page", "9")
at(T_SEQ + 0.3, "expect", "part", "0")
at(T_SEQ + 0.3, "expect", "beats", "0")
PHASES.append((D_STOP, T_SEQ + 2.0, "stopped"))


def take(t_play, track, octave):
    """PLAY at t_play: the count-in, then the track's notes from the keys; the take's end (the part's start)"""
    p0 = t_play + COUNT_IN
    for tick, note, vel, dur in TRACKS[track]:
        k = note - 53 - 12 * octave
        at(p0 + tick * TICK - NOTE_EARLY, "note", KEYS[k], vel, dur * TICK + NOTE_LONGER, note_name(note))
    ev(t_play, track, "rec", 1)
    PHASES.append((t_play, p0, "countin", track))
    PHASES.append((p0, p0 + ROUND, "take", track, p0))
    ev(p0 + ROUND, track, "rec", 0)
    ev(p0 + ROUND, track, "done", 1)
    at(p0 + ROUND + 0.4, "expect", f"events{track}", str(len(TRACKS[track])))
    return p0 + ROUND


# track 1, P1: REC arms it (the lowest empty track), PLAY; REC on beat 17 punches out (the part's length: 16)
at(T_SEQ + 1.0, "tap", "REC")
at(T_SEQ + 1.3, "expect", "armed", "1")
at(T_SEQ + 1.3, "expect", "rectrack", "1")
cap(T_SEQ, "The sequencer: part 00", "SEQ, the MMT-8. REC arms track 1, the part's lowest empty one, and PLAY counts "
    "in four beats. The keys play program 1: the double bass up to E3, the grand piano from F3, the keys' lowest.")
t_play = T_SEQ + 2.0
at(t_play, "tap", "PLAY")
at(t_play + 0.3, "expect", "seq", "1")
end = take(t_play, 1, 0)
cap(t_play + COUNT_IN, "Track 1", "The take as played, every note on its clock, the drums beside it. REC on beat "
    "17 punches out: the first take sets the part's length, 16 beats, and it plays on.")
at(end - 0.05, "tap", "REC")
at(end + 0.4, "expect", "beats", "16")
# round 2: REC + white key 1 arms track 1 again, K2 sets its channel: 3 (MULTI 1-16: the marimba)
at(end + 1.5, "hold", "REC", "w0", 0.4, "white key 1  ·  track 1")
at(end + 2.2, "expect", "rectrack", "1")
last = turn(end + 2.5, "K2", TRACK1_CH)
ev(last, 1, "ch", TRACK1_CH)
at(last + 0.3, "expect", "chan1", str(TRACK1_CH))
at(last + 1.2, "tap", "REC")                     # (disarmed: else MIDI ECHO takes PRESET's program changes to
at(last + 1.6, "expect", "armed", "0")           # channel 3, which MULTI ignores)
cap(end + 1.5, "Track 1 on channel 3", "REC + white key 1 arms track 1 again, and K2 sets its channel: 3, which plays "
    "program 3 in MULTI 1-16, the marimba. REC disarms it; the notes stay as played.")
PHASES.append((end, end + ROUND, "playing", end))
stop = end + ROUND - 0.05
at(stop, "tap", "PLAY")

# tracks 2-5: stopped, HOME and PRESET to the program; SEQ, REC + the track's key, PLAY
prog, octv = 1, 0
CAPS = {2: ("Track 2: SIMPLE PAD", "Stopped. On HOME, PRESET chooses the program the keys play: P4. Back on SEQ, "
                                   "REC + white key 2 arms track 2, and PLAY counts in."),
        3: ("Track 3: VIBRAPHONE", "HOME, PRESET to P2; SEQ, REC + white key 3, PLAY."),
        4: ("Track 4: GRAND PIANO", "P1 again, higher up; REC + white key 4."),
        5: ("Track 5: METALLIC", "P5, an octave down (OCT-), REC + white key 5. This time the part plays on after the "
                                 "take.")}
for track, p, o in TAKES[1:]:
    t = stop + 0.6
    PHASES.append((stop, t + 3.8, "stopped"))
    at(t, "tap", "HOME")
    cap(t, *CAPS[track])
    last = turn(t + 0.6, "PRESET", p - prog)
    ev(last, None, "program", p)
    at(last + 0.3, "expect", "program", str(p))
    prog = p
    if o != octv:
        at(t + 1.9, "tap", "OCT-" if o < octv else "OCT+")
        at(t + 2.2, "expect", "octave", str(o))
        octv = o
    at(t + 2.2, "tap", "SEQ")
    at(t + 2.8, "hold", "REC", f"w{track - 1}", 0.4, f"white key {track}  ·  track {track}")
    at(t + 3.5, "expect", "rectrack", str(track))
    t_play = t + 3.8
    at(t_play, "tap", "PLAY")
    at(t_play + 0.3, "expect", "seq", "1")
    end = take(t_play, track, o)
    stop = end - 0.05                            # (the take's end: stopped, but the last, which plays on)
    if track < 5:
        at(stop, "tap", "PLAY")
E = end                                          # the last take's end: the part plays on from here

# the MIDI modes: GLO (MIDI), K2; each 8 beats from E + 4 (the first 8 beats: MULTI 1-16, the whole part)
at(E + 0.3, "tap", "GLO")
at(E + 0.6, "expect", "page", "11")
cap(E, "MIDI modes", "GLO: the sampler's MIDI. In MULTI 1-16 channel n plays program n, so each track plays its "
    "channel's program (the table).")
MODES = [(4, "OMNI"), (8, 1), (12, 2), (16, 3), (20, 4), (24, 5), (28, 29), (32, 30), (36, 31), (40, 32), (44, 1)]
pos = 2                                          # K2's place: 0 OMNI OFF, 1 OMNI ON, 2.. MULTI 1-16 ..
for k, m in MODES:
    to = 1 if m == "OMNI" else m + 1
    d = to - pos
    tb = E + k                                   # the change: E + 4 s, 8 s .. (8 beats each)
    if abs(d) == 1:
        last = turn(tb - 0.1, "K2", d)
    else:                                        # turned fast: 15 ms a detent, the last just before
        last = turn(tb - 0.1 - 0.015 * (abs(d) - 1), "K2", d, 0.015)
    ev(last, None, "mode", m)
    if m == "OMNI":
        at(last + 0.3, "expect", "s7mode", "1")
    else:
        at(last + 0.3, "expect", "s7mode", "2")
        at(last + 0.3, "expect", "multibase", str(m))
        at(last + 0.3, "expect", "progof5", str((m + 3) % 32 + 1))
    pos = to
cap(E + 3.9, "OMNI ON", "K2 one to the left: every channel plays the program shown, P5 METALLIC: all five tracks, and "
    "the drums' notes too.")
cap(E + 7.9, "MULTI 1-16", "K2 back: each track its own program again.")
cap(E + 11.9, "MULTI 2-17 to 5-20", "Each detent moves the 16 channels one program on, so the tracks pass the sounds "
    "along; a track whose channel reaches an empty program goes quiet.")
cap(E + 27.6, "MULTI 29-12 to 32-15", "K2 turned fast to 29-12. Past P32 the channels go round to P1: channel 5, "
    "track 5, plays the bass and piano. Then K2 back to 1-16.")

# the mutes, on SEQ: SEL + the 9th white key (the drums), then white keys 1-5; 8 beats each from E + 48
at(E + 46.0, "tap", "SEQ")
cap(E + 46.0, "Mutes", "SEQ: SEL + a white key mutes a track, the ninth the drums. The drums first, then tracks 1 to "
    "5, 8 beats each.")
for i, (row, key) in enumerate([(0, "w8")] + [(t, f"w{t - 1}") for t in range(1, 6)]):
    tm = E + 48 + 4 * i - 0.25
    at(tm, "hold", "SEL", key, 0.3, "white key 9  ·  the drums" if row == 0 else f"white key {row}  ·  track {row}")
    ev(tm + 0.15, row, "mute", 1)
    if row == 0:
        at(tm + 0.6, "expect", "drmute", "1")
    else:
        at(tm + 0.6, "expect", "mask", str(0xFF & ~((1 << row) - 1)))
SILENT = E + 48 + 4 * 5 - 0.1
PHASES.append((E, SILENT + 2.0, "playing", E))
END = SILENT + 3.0
FADE = (SILENT + 1.0, END)
at(SILENT + 2.0, "tap", "PLAY")
PHASES.append((SILENT + 2.0, END + 1.0, "stopped"))
A.sort(key=lambda a: a[0])
C.sort(key=lambda c: c[0])
EVENTS.sort(key=lambda e: e[0])
PHASES.sort(key=lambda p: p[0])

SUB = "PART 00  ·  PATTERN 00  ·  120 BPM"
