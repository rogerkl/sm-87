/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Roger Klaveness */
/* SM-87: the HR-16. An Alesis HR-16 style drum machine (its user manual: documentation/manuals.md), cut down to what
 * the FM-1 holds:
 *   - 16 pads, each playing one sound at its own tuning, level and pan, on its own MIDI note; the hats choke each
 *     other (a group), the crash rings over itself (two voices); 16 voices, as the HR-16's;
 *   - the sounds: the kit the samples built in bring (s700/s7bank.h; tools/mkrom.py --kit, Axs7), a release
 *     package's the HR-16's own (resources/kit), or any of the sampler's 16 slots. The FM-1's firmware has no kit
 *     of its own; the host simulator and the browser emulator, without a slot, have the release package's built in
 *     (made a header by tools/mkkit.py as they are built). They are the sampler's format (12-bit words, packed, at
 *     one of its rates) and play on its voices (s700/s7.h s7_drum_start), without its filter;
 *   - 100 patterns of up to 682 beats, in the sequencer's memory (mmt8/seq.h): recorded as they loop, each hit
 *     quantized (1/4 .. 1/64, or off) and swung (the HR-16's clocks late, as its quantize allows) as it goes in,
 *     the HR-16's way;
 *   - no songs of its own: a step of an MMT-8 song chooses the pattern that plays with it.
 *
 * The kit grows by a longer list: a pad keeps its sound by number, so new sounds go at the list's end. */
#pragma once
#include <stdint.h>
#include "../s700/s7.h"
#include "../mmt8/seq.h"

#define HR_PADS 16u
#define HR_DEFAULT_BEATS 8u       /* an empty pattern's length, the HR-16's */
#define HR_NO_SOUND 0xFFu
#define HR_TUNE_MAX 24            /* semitones either way */
#define HR_FINE_MAX 16            /* sixteenths of a semitone either way (the sampler's FINE) */
#define HR_PAN_MAX 3              /* the HR-16's seven places: <3 .. <> .. 3> */
#define HR_NAME 6u                /* a sound's or a pad's name, at most */

typedef struct {
    uint8_t sound;                /* the kit's 0..n-1, then the sampler's slots (n + 0..15); HR_NO_SOUND: none */
    int8_t tune;                  /* semitones */
    uint8_t level;                /* 0..99 */
    int8_t pan;                   /* -3 (left) .. 3 (right) */
    uint8_t note;                 /* its MIDI note, in and out on the drum channel */
    uint8_t group;                /* 0, or a group: a hit cuts the others of its group (the hats) */
    uint8_t poly;                 /* its voices at once: 1 (a hit cuts the last), 2 (the HR-16's crash) */
    uint8_t send;                 /* to the effect, 0..99 (SM87_FX; the global set-up's: a pattern's own sounds keep
                                   * none of their own) */
    int8_t fine;                  /* its tuning's sixteenths of a semitone, -16..16 (the sampler's FINE; an HR-16's
                                   * step is 9) */
    uint8_t hr16;                 /* the HR-16 sound it came as + 1 (an HR-16 dump's, sent back as it was); 0 none: a
                                   * sound chosen here */
} hr_pad_t;
#define HR_HR16_SOUNDS 49u        /* an HR-16's sounds (hr16/hrdump.h HD_SOUNDS) */

/* ---- the kit and the pads (hrkit.c) ---- */
typedef struct {                  /* a sound built in (the build's hr_kit.h) */
    const uint8_t *data;          /* packed 12-bit words (s7.h) */
    uint16_t words;
    uint8_t rate;                 /* its rate code (RECBW) */
    uint8_t vel;                  /* velocity's say in its level, 0..99 (VELLDN) */
    const char *name;
} hr_kit_sound_t;
typedef struct {                  /* a pad as the kit sets it up */
    const char *name;
    hr_pad_t pad;
} hr_kit_pad_t;

extern hr_pad_t hr_pad[HR_PADS]; /* the pads as they play now: the global set-up, the pattern's own sounds over it */
extern hr_pad_t hr_std[HR_PADS]; /* the global set-up (the app's settings keep it): the pads' MIDI, and the sounds
                                  * of a pattern without its own */
extern volatile uint32_t hr_lit;  /* the pads hit since the main loop last took them, a bit each */

uint32_t hr_kit_sounds(void);     /* the kit's sounds (0: a build without one) */
uint32_t hr_sounds(void);         /* the sounds a pad can have: the kit's, then the 16 slots */
void hr_sound_name(uint32_t sound, char *b);   /* "KICK", "SLOT01", "-----" (HR_NAME + 1 bytes) */
const char *hr_pad_name(uint32_t pad);         /* the kit's name for it, else "PAD 07" */
void hr_pad_default(uint32_t pad);             /* the pad now as the kit sets it up (then hr_pad_changed) */
uint32_t hr_kit_pad_sound(uint32_t pad);       /* the sound the kit's set-up gives the pad (HR_NO_SOUND: none) */
/* the global set-up saved when the kit had kit_n sounds, as the kit is now: the slots renumbered after it, a sound
 * gone none */
void hr_pads_rekit(uint32_t kit_n);

/* ---- a pattern's own sounds (the HR-16's VOICE, TUNE and MIX stored with a pattern): each pad's sound, tuning,
 * level and pan, in the sequencer's memory (SQ_PSND: 4 bytes a pad; then the 16 pads' FINE if one isn't 0, then
 * their HR-16 sounds, hr16, if one has one). The pads take the sounds of the pattern that plays (the player, as it
 * changes) or is chosen (the app, stopped): its own, else (none, or hr_manual) the global set-up's. An edit of a
 * pattern's own is the pads' until stored (another pattern taken: gone, as the HR-16's); of the global set-up's, the
 * set-up's. The kit's sounds are kept by number, the slots as slots: a kit grown leaves them as they were */
typedef struct {
    uint8_t p;                    /* the pattern the pads have the sounds of (HR_NONE: none, the global set-up's; 0xFF:
                                   * none yet) */
    uint8_t own;                  /* its own (else the global set-up's) */
    uint8_t edited;               /* its own changed on the pads, not stored */
} hr_snd_t;
extern volatile hr_snd_t hr_snd;
/* the HR-16's MANUAL VOICE/TUNE/MIX: on, every pattern plays the global set-up, its own sounds kept but not played
 * (fixed sounds, as an HR-16's); set by the app (then hr_sounds_apply) */
extern volatile uint8_t hr_manual;
int hr_sounds_own(uint32_t p);    /* the pattern keeps sounds of its own */
void hr_sounds_apply(uint32_t p); /* the pads take the pattern's sounds (the audio interrupt, or under plat_lock) */
/* a pad changed on the pads (sound, MIDI or both; the main loop, under plat_lock): its MIDI the global set-up's;
 * its sound the set-up's too unless the pads have a pattern's own (an edit of those: hr_snd.edited) */
void hr_pad_changed(uint32_t pad);
/* the pads' sounds kept with the pattern (sq_replace: -1 no room), or its own let go (then hr_sounds_apply, if the
 * pads have its sounds); a copy of a's (its own, or none) for b (hr_copy, b without hits) */
int hr_sounds_store(uint32_t p);
int hr_sounds_drop(uint32_t p);
int hr_sounds_copy(uint32_t a, uint32_t b);
/* pattern p's own sounds made of pads' (sound, tuning and its FINE, level, pan; -1 no room: as it was), the pads
 * not changed;
 * the sounds p plays (its own, else the global set-up's) as pads, the rest of each the global set-up's */
int hr_sounds_put(uint32_t p, const hr_pad_t *pads);
void hr_sounds_get(uint32_t p, hr_pad_t *pads);
/* for tests: another kit than the one built in */
void hr_kit_use(const hr_kit_sound_t *s, uint32_t n, const hr_kit_pad_t *pads, uint32_t np);
/* the kit the samples built in bring (s700/s7bank.h): it replaces the one built in (the host simulator's and the
 * browser emulator's), its sounds and its pads' set-up; samples built in without one, none, as on the FM-1, unless
 * keep (app/rom/emu_bank.h's: samples for the host and the emulator alone, the kit built in staying). At boot, before
 * the settings load */
struct s7_bank_s;
void hr_kit_bank(const struct s7_bank_s *b, int keep);
/* the kit in use, as the settings keep it with the pads (16 bits): the one built in's (its CRC folded; none, the
 * FM-1's and the unit tests': HR_KIT_BUILT_IN), else a bank's kit's (its CRC folded); hr_kit_same(saved): the pads
 * were saved with this kit (0: saved before the settings kept it, then HR_KIT_BUILT_IN), else they are the kit's
 * set-up again */
#define HR_KIT_BUILT_IN 0xFFFFu
uint32_t hr_kit_tag(void);
int hr_kit_same(uint32_t saved);

/* the audio interrupt */
void hr_hit(uint32_t pad, uint32_t vel);    /* a pad sounds */
void hr_note(uint32_t note, uint32_t vel);  /* a note on the drum channel: every pad on it sounds */
int32_t hr_pad_of(uint32_t note);           /* the first pad on a note, -1 none */
void hr_kill(void);
/* adds the drums, left and right, and the send (s: 0 none): their voices first, first + step, ... (s7_render) */
void hr_render(float *l, float *r, float *s, uint32_t n, uint32_t first, uint32_t step);
uint32_t hr_voices_active(void);
/* the voices a hit may take, HR_VOICES_MIN..S7_DRUM_VOICES (the HR-16's 16). Fewer than playing: those over it cut
 * (gone in about 20 ms), a new hit takes one of the rest. Main loop (a lock) or the audio interrupt */
#define HR_VOICES_MIN 8u
void hr_voices(uint32_t n);
uint32_t hr_voices_now(void);

/* ---- the patterns (hrpat.c): in the sequencer's memory, changed from the main loop ---- */
#define HR_GRIDS 9u
extern const uint8_t HR_GRID[HR_GRIDS];       /* quantize: 1/4 .. 1/64 in clocks, then off (1) */
extern const char *const HR_GRID_TXT[HR_GRIDS];
uint32_t hr_beats(uint32_t p);    /* its length: its own, else HR_DEFAULT_BEATS (HR_NONE too) */
uint32_t hr_hits(uint32_t p);     /* (HR_NONE: 0) */
static inline uint32_t hr_hit_tick(const uint8_t *h) { return h[0] | (uint32_t)h[1] << 8; }
const uint8_t *hr_hit_at(uint32_t p, uint32_t i);   /* hit i: tick (2), pad, velocity; 0 past the last */
/* a hit at tick (one of the pad's there already: its velocity replaced); -1 no room. scratch: SQ_SCRATCH bytes */
int hr_add(uint32_t p, uint32_t tick, uint32_t pad, uint32_t vel, uint8_t *scratch);
int hr_remove(uint32_t p, uint32_t tick, uint32_t pad, uint8_t *scratch);   /* that hit out (none: 0 too) */
int hr_erase(uint32_t p, uint32_t pad, uint8_t *scratch);   /* the pad's hits; HR_PADS: all, the length too */
int hr_set_length(uint32_t p, uint32_t beats, uint8_t *scratch);   /* 1..682: hits past the end go */
/* COPY: a's hits after b's, b as long as both (b without hits: a copy of a, its sounds too; a = b: twice as long).
 * SQ_E_* */
int hr_copy(uint32_t a, uint32_t b, uint8_t *scratch);
/* COPY a pad's hits (the HR-16's): pad pa's in pattern a merged onto pad pb of pattern b (a may be b), b's length
 * kept (a's hits past its end not copied), a hit pb has at a clock taking the copied one's velocity; pb keeps its
 * sound. 0, SQ_E_NONE (pa has no hits there), SQ_E_ROOM */
int hr_copy_pad(uint32_t a, uint32_t pa, uint32_t b, uint32_t pb, uint8_t *scratch);
/* the HR-16's swing: the clocks every second step of the grid comes late, 0 .. hr_swing_max(grid) (its manual's
 * table: 1/8 16, 1/12 12, 1/16 8, 1/24 6, 1/32 4, 1/48 2, 1/64 1; 1/4 and off none); as a percentage, tenths (the
 * second step's place in the pair: 500 none, 667 at 1/16's 8) */
uint32_t hr_swing_max(uint32_t grid);
uint32_t hr_swing_pct10(uint32_t grid, uint32_t swing);
/* where a hit played at tick goes: the nearest place on the grid (clocks), every second one swung (that late) */
uint32_t hr_quantize(uint32_t tick, uint32_t grid, uint32_t swing);
/* STEP EDIT (the HR-16's): the places it stops at, each step of the grid (swung) and each hit; after the pattern's
 * end round to its start (and back). The hits at a place: how many, the first's index */
uint32_t hr_step_next(uint32_t p, uint32_t tick, uint32_t grid, uint32_t swing);
uint32_t hr_step_prev(uint32_t p, uint32_t tick, uint32_t grid, uint32_t swing);
uint32_t hr_hits_at(uint32_t p, uint32_t tick, uint32_t *first);
/* a hit moved to another place or pad, its velocity kept (that pad's hit there replaced). -1 no room */
int hr_move(uint32_t p, uint32_t tick, uint32_t pad, uint32_t to_tick, uint32_t to_pad, uint8_t *scratch);
/* OFFSET (the HR-16's): the pad's hits (HR_PADS: every pad's) moved by clocks (384ths: + later), past the end round
 * to the start and before the start to the end. -1: too long for the scratch */
int hr_offset(uint32_t p, uint32_t pad, int32_t clocks, uint8_t *scratch);

/* ---- the player (audio interrupt, sqp_on_tick) ----
 * With the sequencer playing a song: each step's pattern, from the step's start (none: quiet). Else its own loop:
 * the pattern chosen, over and over, the next one queued for its end; with the sequencer's part (unless muted), or
 * alone (sqp.aux: PLAY on the drum page). Its own may be none (HR_NONE, "--", as a song step without drums): quiet,
 * its loop the part's beside one (a pattern chosen starts with the part's next round), else a beat */
#define HR_NONE SQ_PATTERNS       /* the drums' own pattern: none (also the pads' sounds of none: hr_snd.p) */
typedef struct {
    uint8_t pattern;              /* its own (PRESET on its page), HR_NONE none */
    uint8_t next;                 /* queued for the pattern's end (HR_NONE: none), 0xFF nothing queued */
    uint8_t mute;                 /* not with the sequencer's parts */
    uint8_t rec;                  /* record: hits played go into its own pattern while it loops */
    uint8_t quant, swing;         /* the recording's: HR_GRID's index, clocks (hr_swing_max) */
    uint8_t playing;              /* the pattern sounding (a song step's, or its own), 0xFF none */
    uint16_t tick;                /* its own loop's next clock */
    uint16_t at;                  /* the clock playing (shown) */
    uint16_t erase;               /* the pads held to erase while recording (the HR-16's ERASE + a pad), a bit each */
    uint8_t step;                 /* STEP EDIT shown: a pad played goes to its place (hrp_step_in), not recorded */
    uint8_t fill;                 /* FILL held: a pad pressed repeats at the quantize rate while held (hrp_fill_pad) */
} hrp_t;
extern volatile hrp_t hrp;
void hrp_tick(void);              /* a tick of the clock (sqp_on_tick) */
uint32_t hrp_ticks(void);         /* its own loop's length, clocks (its pattern's; none's: the part's, or a beat) */
void hrp_resync(void);            /* the patterns changed (sq_unlock) */
void hrp_shift(int32_t ticks);    /* its own loop moved that many clocks (the sequencer's part located: sqp_locate) */
int hrp_recording(void);          /* hits played go in now */
void hrp_record(uint32_t pad, uint32_t vel);   /* a pad played (on the drum channel): into the pattern, if recording */
/* what the recording did, for the main loop to put in the pattern (hrp_take, then hr_add or hr_remove); in STEP
 * EDIT a pad played, for it to put at the place shown */
enum { HR_REC_ADD, HR_REC_ERASE, HR_REC_STEP };
typedef struct {
    uint16_t tick;
    uint8_t pattern, pad, vel, kind;
} hr_rec_t;
int hrp_take(hr_rec_t *r);
void hrp_step_in(uint32_t pad, uint32_t vel);
/* FILL (the HR-16's): a pad pressed (on) with hrp.fill set, or let go: while the clock runs it repeats on each step
 * of the quantize grid (off: 1/32) after the one it was played on, at its first velocity; recorded when recording */
void hrp_fill_pad(uint32_t pad, uint32_t vel, int on);
/* a program change on the drums' channel, as the HR-16's MIDI PROGRAM CHANGE (the app's switch: on): program 0..99
 * the pattern, 100..127 patterns 00..27. As PRESET on the drum page: stopped, chosen at once; playing, queued for the
 * pattern's end (one that comes as the pattern starts over: at once, so a part's program change on its first clock
 * changes the drums on that downbeat). Not while recording (the HR-16: no other pattern), nor while a song plays (its
 * steps choose) */
void hrp_program(uint32_t prog);
void hr_emit(uint32_t pad, uint32_t vel);   /* the app's: a pattern's hit (the pad, and MIDI out) */
