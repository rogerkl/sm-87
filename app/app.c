/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Roger Klaveness */
/* SM-87: an MMT-8 style sequencer, an Akai S700 / X7000 style sampler and an HR-16 style drum machine on the M-VAVE
 * FM-1. The app's glue: the sound (app_render), MIDI in, the panel and the screen. Part of fm1-base's unity build
 * (device/unity.c, host/plat_host.c), after the platform: gfx.c and announce.c are in scope. The sampler (s700/), the
 * sequencer (mmt8/) and the drums (hr16/) are compiled apart, at -O2. */
#include <stddef.h>
#include "fastmath.h"
#include "s700/s7.h"
#include "s700/s7mem.h"
#include "s700/sds.h"
#include "mmt8/seq.h"
#include "mmt8/player.h"
#include "mmt8/mmtdump.h"
#include "hr16/hr.h"
#include "hr16/hrdump.h"
#include "config.h"
/* the FM-1's K1..K4 as the screen names them: on the SMK-37 its K5..K8 (input(): SMK_KNOB) */
#if PLAT_SMK37
#define KN1 "K5"
#define KN2 "K6"
#define KN3 "K7"
#define KN4 "K8"
#else
#define KN1 "K1"
#define KN2 "K2"
#define KN3 "K3"
#define KN4 "K4"
#endif
/* k is one of K1..K4 (the SMK-37's EN_K1 is 0: no "k >= EN_K1") */
#define IS_K1_4(k) ((uint32_t)(k) - (uint32_t)EN_K1 <= (uint32_t)(EN_K4 - EN_K1))
#if SM87_FX
#include "fx/fx.h"
static void fx_apply(void);       /* (the FX pages') */
#endif
#include "ui/lcd.c"
#include "ui/pages_s700.c"

#ifdef PLAT_HOST
#define SM_FS 44100.0f            /* the simulator's rate */
#else
#define SM_FS 44117.647f          /* the FM-1's: 24 MHz / 544 (felucca-bsp fm1_audio.h) */
#endif

/* ------------------------------------------------------------------------------------------------ settings --- */
#define SET_MAGIC 0x37384D53u     /* "SM87" */
typedef struct {                  /* a pad as the settings keep it: hr16/hr.h hr_pad_t but its FINE (pad_fine) */
    uint8_t sound;
    int8_t tune;
    uint8_t level;
    int8_t pan;
    uint8_t note, group, poly, send;
} set_pad_t;
typedef struct {
    uint32_t magic;
    uint8_t s7_channel;           /* the sampler's MIDI channel, 0..15 (the X7000 received on 1) */
    uint8_t bend_range;           /* semitones (PWRNGE) */
    int8_t octave;                /* the keys: -2 .. +2 */
    uint8_t clock_in;             /* the sequencer's clock: 0 its own, 1 MIDI's */
    uint8_t clock_out_off;        /* MIDI clock out off (on unless) */
    uint8_t s7_mode;              /* the sampler's MIDI mode: S7_OMNI_OFF, S7_OMNI_ON, S7_MULTI (s700/s7.h) */
    uint16_t dr_kit_tag;          /* the kit the pads were saved with (hr_kit_tag; 0: before it was kept) */
    /* the drums' (a settings object saved before them is shorter: these take their defaults) */
    uint8_t dr_channel;           /* their MIDI channel, 0..15 (10: 9) */
    uint8_t dr_quant, dr_swing;   /* recording's quantize (hr16/hr.h HR_GRID's index) and swing, clocks (the HR-16's;
                                   * before, a percentage, 50..75: taken as clocks as it loads) */
    uint8_t dr_kit_n;             /* the kit's sounds when the pads were saved (hr_pads_rekit) */
    set_pad_t pads[HR_PADS];      /* their global set-up (hr16/hr.h hr_std), FINE apart (pad_fine) */
    /* the mix (the MIX page; an object saved before it: each slot at full, in the middle, as the S700 is) */
    uint8_t mix_level[S7_SLOTS];  /* each slot's, 0..99 (99: as it is) */
    int8_t mix_pan[S7_SLOTS];     /* -50 (left) .. 50 */
    uint8_t drum_level;           /* the drums' bus, 0..99 */
    uint8_t s7_poly;              /* the sampler's voices, S7_POLY_STD (6, the S700's) .. S7_VOICES (0, before it was
                                   * kept: 6) */
    uint8_t dr_prog;              /* a program change on the drums' channel chooses their pattern (the HR-16's MIDI
                                   * PROGRAM CHANGE; off, as its default) */
    uint8_t s7_cut;               /* the SMK-37's: the sampler's bus below full, 99 - its level (its first fader; 0 full,
                                   * a spare byte before). The FM-1 neither sets nor reads it */
    /* the MMT-8's LOOP and CLICK (the SEQ page's LOOP/CLICK; an object saved before them: their defaults) */
    uint8_t loop;                 /* LOOP_OFF, LOOP_PARTS (parts go round, songs stop at their end), LOOP_ALL */
    uint8_t countin;              /* the count-in before a take, beats: 0 (none) .. 99 */
    uint8_t click_q;              /* the click's value: 1/2 .. 1/64 (seq_edit.c GRID's index; 1: 1/4) */
    uint8_t click_when;           /* the click: bit 0 while recording, bit 1 while playing (1: recording only) */
    /* the MMT-8's MIDI FILTER (an object saved before it: its defaults) */
    uint8_t rec_filter;           /* what a take records besides notes: SQP_REC_* (all but aftertouch) */
    uint8_t rec_ch;               /* from which channel: 0 all, 1..16 */
    uint8_t multi_base;           /* MULTI: the program channel 1 plays, 0..31 (each channel after it the next; 0 in an
                                   * object saved before it) */
    uint8_t vel_curve;            /* the SMK-37's VELOCITY (plat_vel_curve: 0 its factory curves, 1 softer, 2 harder, 3
                                   * fixed; a spare byte before). The FM-1 neither sets nor reads it */
    /* the effect (FX, SM87_FX; kept in a build without it too; an object saved before it: its defaults) */
    uint8_t fx_prog;              /* the MIDIVerb's program: 0..62 (its 1..63) */
    uint8_t fx_ret;               /* its return into the mix, 0..99 */
    uint8_t fx_ch;                /* a program change on this channel chooses its program: 0 none, 1..16 */
    uint8_t fx_on;
    uint8_t mix_send[S7_SLOTS];   /* each slot's send to it, 0..99 (the pads': hr_pad_t send) */
    /* the pads' FINE and HR-16 sounds, and MANUAL VOICE/TUNE/MIX (an object saved before them: 0, off) */
    int8_t pad_fine[HR_PADS];     /* sixteenths of a semitone, -16..16 */
    uint8_t pad_hr16[HR_PADS];    /* the HR-16 sound each came as + 1 (hr_pad_t hr16) */
    uint8_t dr_manual;            /* the HR-16's MANUAL VOICE/TUNE/MIX: every pattern the global set-up (hr_manual) */
    /* the drums' voices, the second core and the top keys (an object saved before them: 0, their defaults) */
    uint8_t dr_voices;            /* HR_VOICES_MIN..S7_DRUM_VOICES (0: S7_DRUM_VOICES, the HR-16's 16) */
    uint8_t cpu2_off;             /* 2ND CORE OFF: one core from the next start (on: the odd voices on the second) */
    uint8_t top_vel;              /* TOP KEYS (C#5..G5): 0 SENSED (the probe's velocity), 1..127 FIXED at that, the
                                   * probe off (was a reserved byte, 0) */
} settings_t;
#define SET_V1_LEN 12u            /* (to the drums') */
#define SET_V2_LEN offsetof(settings_t, mix_level)   /* (to the mix) */
#define SET_V3_LEN offsetof(settings_t, loop)        /* (to the loop and click) */
#define SET_V4_LEN offsetof(settings_t, rec_filter)  /* (to the MIDI filter) */
#define SET_V5_LEN offsetof(settings_t, fx_prog)     /* (to the effect) */
#define SET_V6_LEN offsetof(settings_t, pad_fine)    /* (to the pads' FINE) */
enum { LOOP_OFF, LOOP_PARTS, LOOP_ALL, LOOP_N };
#define CLICK_QS 10u
static void seq_settings_apply(void);   /* LOOP, CLICK and MIDI FILTER into the sequencer (ui/seq_edit.c) */
#define MIX_PAN_MAX 50
static settings_t set;
static uint8_t set_dirty;

static void drums_defaults(void)
{
    uint32_t i;
    set.dr_channel = 9;
    set.dr_quant = 3;             /* 1/16 */
    set.dr_swing = 0;
    for (i = 0; i < HR_PADS; i++) {
        hr_pad_default(i);
        hr_std[i] = hr_pad[i];
    }
}

static void mix_defaults(void)
{
    uint32_t i;
    for (i = 0; i < S7_SLOTS; i++) {
        set.mix_level[i] = 99;
        set.mix_pan[i] = 0;
    }
    set.drum_level = 99;
}

/* LOOP PARTS (parts go round, as they always did; songs end), the MMT-8's click: 1/4, while recording, a count-in
 * of 4 */
static void loop_click_defaults(void)
{
    set.loop = LOOP_PARTS;
    set.countin = 4;
    set.click_q = 1;
    set.click_when = 1;
}

/* the effect: 2.0 M Wm (a medium room, two seconds, warm), at full, no channel; no slot sends to it */
static void fx_defaults(void)
{
    uint32_t i;
    set.fx_prog = 28;
    set.fx_ret = 99;
    set.fx_ch = 0;
    set.fx_on = 1;
    for (i = 0; i < S7_SLOTS; i++)
        set.mix_send[i] = 0;
}

/* the MMT-8's MIDI FILTER: all but aftertouch, every channel */
static void filter_defaults(void)
{
    set.rec_filter = SQP_REC_BEND | SQP_REC_CTRL | SQP_REC_PROG;
    set.rec_ch = 0;
}

static void settings_defaults(void)
{
    set.magic = SET_MAGIC;
    set.dr_kit_tag = (uint16_t)hr_kit_tag();
    set.s7_channel = 0;
    set.bend_range = 2;
    set.octave = 0;
    set.clock_in = 0;
    set.clock_out_off = 0;
    set.s7_mode = S7_OMNI_OFF;
    set.multi_base = 0;
    set.s7_poly = S7_POLY_STD;
    set.dr_prog = 0;
    set.dr_manual = 0;
    hr_manual = 0;
    set.dr_voices = S7_DRUM_VOICES;
    set.cpu2_off = 0;
    set.top_vel = 0;
    set.s7_cut = 0;
    set.vel_curve = 0;
    loop_click_defaults();
    filter_defaults();
    fx_defaults();
    drums_defaults();
    mix_defaults();
}

static void pad_from_set(hr_pad_t *p, const set_pad_t *q, int8_t fine, uint8_t hr16)
{
    p->sound = q->sound, p->tune = q->tune, p->level = q->level, p->pan = q->pan;
    p->note = q->note, p->group = q->group, p->poly = q->poly, p->send = q->send;
    p->fine = fine;
    p->hr16 = hr16;
}

/* the settings as they load: what an older (shorter) object lacks, the defaults (the drums', the mix); the pads as
 * the kit is now */
static void settings_load(void)
{
    int n = plat_store_load(OBJ_SETTINGS, &set, sizeof set);
    uint32_t i, bad = 0;
    if (n < (int)SET_V1_LEN || set.magic != SET_MAGIC || set.s7_channel > 15u || set.bend_range > 12u ||
        set.octave < -2 || set.octave > 2 || set.s7_mode > S7_MULTI) {
        settings_defaults();
        return;
    }
    if (set.s7_poly < S7_POLY_STD || set.s7_poly > S7_VOICES)
        set.s7_poly = S7_POLY_STD;
    if (set.dr_prog > 1u)
        set.dr_prog = 0;
    if (n < (int)sizeof set || set.dr_manual > 1u)
        set.dr_manual = 0;
    hr_manual = set.dr_manual;
    if (n < (int)sizeof set || set.dr_voices < HR_VOICES_MIN || set.dr_voices > S7_DRUM_VOICES)
        set.dr_voices = S7_DRUM_VOICES;
    if (n < (int)sizeof set || set.cpu2_off > 1u)
        set.cpu2_off = 0;
    if (n < (int)sizeof set || set.top_vel > 127u)
        set.top_vel = 0;
    if (set.s7_cut > 99u)
        set.s7_cut = 0;
    if (set.vel_curve > 3u)
        set.vel_curve = 0;
    if (n < (int)SET_V4_LEN || set.loop >= LOOP_N || set.countin > 99u || set.click_q >= CLICK_QS ||
        set.click_when > 3u)
        loop_click_defaults();
    if (n < (int)SET_V5_LEN || set.rec_filter > 15u || set.rec_ch > 16u)
        filter_defaults();
    if (n < (int)SET_V5_LEN || set.multi_base >= S7_PROGRAMS)
        set.multi_base = 0;
    {
        uint32_t bad_fx = n < (int)SET_V6_LEN || set.fx_prog > 62u || set.fx_ret > 99u || set.fx_ch > 16u ||
                          set.fx_on > 1u;
        for (i = 0; i < S7_SLOTS; i++)
            bad_fx |= set.mix_send[i] > 99u;
        if (bad_fx)
            fx_defaults();
    }
    if (n < (int)SET_V2_LEN || set.dr_channel > 15u || set.dr_quant >= HR_GRIDS) {
        drums_defaults();
        mix_defaults();
        return;
    }
    {   /* the swing in clocks (one saved as a percentage, 50..75: those clocks at its quantize), at most its grid's */
        uint32_t g = HR_GRID[set.dr_quant];
        if (set.dr_swing >= 50u)
            set.dr_swing = (uint8_t)((((uint32_t)set.dr_swing - 50u) * 2u * g + 50u) / 100u);
        if (set.dr_swing > hr_swing_max(g))
            set.dr_swing = (uint8_t)hr_swing_max(g);
    }
    if (hr_kit_same(set.dr_kit_tag)) {
        for (i = 0; i < HR_PADS; i++)
            pad_from_set(&hr_std[i], &set.pads[i], n < (int)sizeof set ? 0 : set.pad_fine[i],
                         n < (int)sizeof set ? 0u : set.pad_hr16[i]);   /* (rekit: in range) */
        hr_pads_rekit(set.dr_kit_n);
        for (i = 0; i < HR_PADS; i++)
            hr_pad[i] = hr_std[i];
    } else {
        for (i = 0; i < HR_PADS; i++) {   /* another kit: its pads' set-up */
            hr_pad_default(i);
            hr_std[i] = hr_pad[i];
        }
    }
    for (i = 0; i < S7_SLOTS; i++)
        bad |= set.mix_level[i] > 99u || set.mix_pan[i] > MIX_PAN_MAX || set.mix_pan[i] < -MIX_PAN_MAX;
    if (n < (int)SET_V3_LEN || bad || set.drum_level > 99u)
        mix_defaults();
}

/* the mix into the sound: a slot's level (squared: a fader's), its pan (a balance: in the middle both at full) */
static float dr_gain = 1.0f;      /* the drums' bus */
static float mix_gain(uint32_t level)
{
    float g = (float)level / 99.0f;
    return g * g;
}
static void mix_apply(uint32_t slot)
{
#if PLAT_SMK37   /* (the sampler's bus, its first fader: each slot's level under it, its send too) */
    float g = mix_gain(set.mix_level[slot]) * mix_gain(99u - set.s7_cut);
#else
    float g = mix_gain(set.mix_level[slot]);
#endif
    float p = (float)set.mix_pan[slot] / (float)MIX_PAN_MAX;
    uint32_t f = plat_lock();
    s7_mix(slot, p > 0.0f ? g * (1.0f - p) : g, p < 0.0f ? g * (1.0f + p) : g);
    s7_send(slot, g * mix_gain(set.mix_send[slot]));   /* (after its level, before its pan: a mixer's aux send) */
    dr_gain = mix_gain(set.drum_level);
    plat_unlock(f);
}

static int settings_save(void)
{
    uint32_t i;
    for (i = 0; i < HR_PADS; i++) {
        const hr_pad_t *p = &hr_std[i];
        set_pad_t *q = &set.pads[i];
        q->sound = p->sound, q->tune = p->tune, q->level = p->level, q->pan = p->pan;
        q->note = p->note, q->group = p->group, q->poly = p->poly, q->send = p->send;
        set.pad_fine[i] = p->fine;
        set.pad_hr16[i] = p->hr16;
    }
    set.dr_kit_n = (uint8_t)hr_kit_sounds();
    set.dr_kit_tag = (uint16_t)hr_kit_tag();
    return plat_store_save(OBJ_SETTINGS, &set, sizeof set);
}

/* the sample dumps' staging: one taken while the last is written to the flash (s700/sds.h) */
static uint8_t stage[SDS_BUFS][S7_PACKED(S7_MAXWORDS)] __attribute__((section(".pool")));

/* -------------------------------------------------------------------------- events: main loop -> audio --- */
/* the panel plays the sampler from the main loop; the voices live in the audio interrupt. A ring of MIDI-like
 * messages (status | d1 << 8 | d2 << 16) between them, one writer and one reader */
#define EVQ 64u
#define EV_INTERNAL (1u << 24)    /* heard here only: not recorded, not out over MIDI (STEP EDIT's hit shown) */
#define EV_PROG(p) (1u << 25 | (uint32_t)(p) << 26)   /* the keys' note on, MULTI: the sampler plays program p (0..31)
                                                      * on channel 1, a program none of the 16 channels plays */
#define EV_DRUMS (1u << 31)       /* a drum pad's note (the drum page's, the SMK-37's pads anywhere): the drums alone, not
                                   * the sampler whatever its MIDI mode (OMNI ON hears the drums' channel too), while it
                                   * stays on their channel (MIDI ECHO may move it: then as any note). Recorded as any */
static volatile uint32_t evq[EVQ];
static volatile uint32_t evq_w, evq_r;

static void ev_push(uint32_t st, uint32_t d1, uint32_t d2)
{
    uint32_t w = evq_w;
    if (w - evq_r >= EVQ)
        return;                   /* full: dropped (64 in under 3 ms: not from hands) */
    evq[w % EVQ] = st | d1 << 8 | d2 << 16;
    evq_w = w + 1u;
}

/* MULTI: the channel (0..15; 16 and on: none) that plays a program, channel 1 the first (multi_base) */
static uint32_t multi_chan(uint32_t prog)
{
    return (prog % S7_PROGRAMS + S7_PROGRAMS - set.multi_base) % S7_PROGRAMS;
}

static int32_t keys_prog = -1;    /* the keys' note on being played, EV_PROG's program (else -1; audio interrupt) */
static uint8_t keys_drums;        /* a drum pad's note being played (EV_DRUMS; audio interrupt) */

/* one message to the sampler, on a channel its MIDI mode hears (audio interrupt). A program change chooses the
 * program (in MULTI on the basic channel only: the program the keys play; the channels' programs are theirs) */
static void s7_message(uint32_t st, uint32_t d1, uint32_t d2)
{
    uint32_t ch = st & 0x0Fu;
    switch (st & 0xF0u) {
    case 0x90u:
        if (keys_prog >= 0)
            s7_note_on_prog(ch, (uint32_t)keys_prog, d1, d2);
        else
            s7_note_on(ch, d1, d2);   /* velocity 0: a note off at 64 */
        break;
    case 0x80u:
        s7_note_off(ch, d1, d2);
        break;
    case 0xB0u:
        if (d1 == 1u)
            s7_modwheel(ch, d2);
        else if (d1 == 120u)
            s7_kill();
        else if (d1 == 123u)
            s7_channel_off(ch);
        break;
    case 0xC0u:
        if (set.s7_mode != S7_MULTI || ch == set.s7_channel)
            s7_program(d1);
        break;
    case 0xD0u:
        s7_pressure(ch, d1);
        break;
    case 0xE0u:
        s7_bend(ch, (int32_t)(d1 | d2 << 7) - 8192);
        break;
    default:
        break;
    }
}

/* what the sampler hears, for the strips: "CH 1", "OMNI", "MULTI" */
static void s7_chan_text(char *t)
{
    t[0] = 0;
    if (set.s7_mode == S7_MULTI) {
        str_cat(t, "MULTI");
    } else if (set.s7_mode == S7_OMNI_ON) {
        str_cat(t, "OMNI");
    } else {
        str_cat(t, "CH ");
        fmt_uint(t + 3, set.s7_channel + 1u, 0, ' ');
    }
}

/* the keys play the program shown (PRESET), on the sampler's basic channel; in MULTI on the channel that plays it,
 * so a take from them plays back as it was heard (3-18 and P6: channel 4). With none of the 16 playing it (one of the
 * 16 before the first: 3-18 and P1, which MIDI has no channel for, 31), on channel 1, the first's, the program given
 * with each note (EV_PROG): heard as shown, but a take of it plays back as the first */
static uint32_t s7_keys_channel(void)
{
    uint32_t c = multi_chan(s7_current_program());
    return set.s7_mode != S7_MULTI ? set.s7_channel : c < S7_CHANNELS ? c : 0u;
}

static uint32_t s7_keys_ev(void)  /* what goes with the keys' note on: EV_PROG, or nothing */
{
    uint32_t p = s7_current_program();
    return set.s7_mode == S7_MULTI && multi_chan(p) >= S7_CHANNELS ? EV_PROG(p) : 0u;
}

/* MULTI's first program: the programs channels 1-16 play, from b (the program the keys play not moved) */
static void multi_set(uint32_t b)
{
    uint32_t f;
    set.multi_base = (uint8_t)(b % S7_PROGRAMS);
    f = plat_lock();
    s7_multi_base(set.multi_base);
    plat_unlock(f);
}

static volatile uint32_t midi_in_count, midi_in_last;
/* the channel lights over the tracks (ch_lights): a bit a channel, set as a message on it comes in or is played (in
 * the audio interrupt only; the main loop takes them under the lock) */
static volatile uint16_t ch_seen;
#define CH_SEEN(st) (ch_seen = (uint16_t)(ch_seen | 1u << ((st) & 0x0Fu)))

/* one message to the drums (audio interrupt): a note plays the pads on it (its off: nothing, they play out) */
static void hr_message(uint32_t st, uint32_t d1, uint32_t d2)
{
    if ((st & 0xF0u) == 0x90u && d2)
        hr_note(d1, d2);
    else if ((st & 0xF0u) == 0xB0u && d1 == 120u)
        hr_kill();
    else if ((st & 0xF0u) == 0xC0u && set.dr_prog)
        hrp_program(d1);          /* (the sequencer's, MIDI in's: a part's track can choose the drums) */
}

/* ------------------------------------------------------------------------------------------ the routing --- */
/* everything played, by the sequencer, the keys or MIDI in, goes here: the sampler on its channel (OMNI ON, MULTI:
 * every channel), the drums on theirs (in MULTI channel 10 is both), and out over USB (to (TO_USB): where it may go;
 * MIDI in does not go back where it came from) */
static void play_out(uint32_t st, uint32_t d1, uint32_t d2, uint32_t to)
{
    if (st < 0xF0u) {
        CH_SEEN(st);
        if ((set.s7_mode != S7_OMNI_OFF || (st & 0x0Fu) == set.s7_channel) &&
            !(keys_drums && (st & 0x0Fu) == set.dr_channel))
            s7_message(st, d1, d2);
        if ((st & 0x0Fu) == set.dr_channel)
            hr_message(st, d1, d2);
#if SM87_FX
        if ((st & 0xF0u) == 0xC0u && set.fx_ch && (st & 0x0Fu) == set.fx_ch - 1u)
            fx_program(d1);       /* the effect's channel: as the MIDIVerb's, 0..62 its programs 1..63 */
#endif
        if (to) {
            uint32_t len = (st & 0xE0u) == 0xC0u ? 2u : 3u;
            plat_midi_send((st >> 4) | st << 8 | d1 << 16 | (len == 3u ? d2 << 24 : 0u), to);
        }
    } else if (st == 0xF2u && to) {          /* song position: system common, 3 bytes */
        plat_midi_send(0x03u | st << 8 | d1 << 16 | d2 << 24, to);
    }
}

/* the sequencer's (mmt8/player.h) */
void sqp_emit(uint32_t st, uint32_t d1, uint32_t d2) { play_out(st, d1, d2, TO_USB); }
void sqp_midi_rt(uint32_t b) { plat_midi_send(0x0Fu | b << 8, TO_USB); }

/* the drums' (hr16/hr.h): a pattern's hit sounds its pad, and goes out on its note (off a 32nd later) */
#define HR_OFF_TICKS 12u
void hr_emit(uint32_t pad, uint32_t vel)
{
    uint32_t ch = set.dr_channel, note = hr_pad[pad].note;
    hr_hit(pad, vel);
    CH_SEEN(ch);
    plat_midi_send(0x09u | (0x90u | ch) << 8 | note << 16 | vel << 24, TO_USB);
    sqp_off_after(HR_OFF_TICKS, 0x80u | ch, note);
}

/* each tick of the clock: the drums; recording, the click (LOOP/CLICK's record click, at its value) on their own
 * clocks, unless the sequencer clicks now (its record click in a take, else its play click) */
void sqp_on_tick(void)
{
    uint32_t seq_clicks = sqp.state == SQP_PLAYING &&
                          (sqp.take_state == SQP_TAKE_RUNNING ? sqp.click_rec : sqp.click_play);
    hrp_tick();
    if (hrp_recording() && sqp.click_rec && sqp.click_grid && hrp.at % sqp.click_grid == 0u && !seq_clicks)
        sqp_click(hrp.at % (4u * SQ_PPQN) == 0u);
}

/* the click: a short blip, higher on the bar's first beat */
static float click_env, click_ph, click_inc;
static uint32_t click_count;     /* clicks so far (the host's checks) */
void sqp_click(int accent)
{
    click_count++;
    click_env = 1.0f;
    click_ph = 0.0f;
    click_inc = (accent ? 2000.0f : 1400.0f) / SM_FS;
}

static void click_render(float *l, float *r, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n && click_env > 1e-3f; i++) {
        float v = 900.0f * click_env * fm_sin_turns(click_ph);
        l[i] += v;
        r[i] += v;
        click_ph += click_inc;
        if (click_ph >= 1.0f)
            click_ph -= 1.0f;
        click_env *= 0.9985f;               /* ~15 ms */
    }
}

/* something played in (MIDI in, or the keys on the sampler's channel): into a take that runs, and through (the
 * MMT-8's MIDI ECHO: to the record track's channel while one is ready, unless it is UNCHANGED) */
static void played_in(uint32_t st, uint32_t d1, uint32_t d2, uint32_t to)
{
    if (st >= 0xF0u)
        return;
    sqp_input(st, d1, d2);
    if ((st & 0xF0u) == 0x90u && d2 && (st & 0x0Fu) == set.dr_channel && (hrp.step || hrp_recording())) {
        int32_t pad = hr_pad_of(d1);   /* the drums recording, or STEP EDIT: into the pattern */
        if (pad >= 0 && hrp.step)
            hrp_step_in((uint32_t)pad, d2);
        else if (pad >= 0)
            hrp_record((uint32_t)pad, d2);
    }
    if ((st & 0xE0u) == 0x80u && (st & 0x0Fu) == set.dr_channel && hr_pad_of(d1) >= 0)   /* FILL: held, let go */
        hrp_fill_pad((uint32_t)hr_pad_of(d1), d2, (st & 0xF0u) == 0x90u && d2);
    if (sqp.rec_armed || sqp.take_state == SQP_TAKE_RUNNING) {
        uint32_t ch = sq.part[sqp.part].chan[sqp.rec_track];
        if (ch) {
            st = (st & 0xF0u) | (ch - 1u);
            keys_prog = -1;       /* (the keys too: that channel's program) */
        }
    }
    play_out(st, d1, d2, to);
}

static uint32_t frames_now;       /* frames rendered: MIDI clock in's time */

static void midi_in(void)         /* audio interrupt: the packets that came in */
{
    uint32_t pkt;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, d1 = (pkt >> 16) & 0x7Fu, d2 = pkt >> 24 & 0x7Fu;
        if (st < 0xF0u) {
            CH_SEEN(st);          /* (the channel it came on; MIDI ECHO's, if another, as it is played) */
            played_in(st, d1, d2, TO_USB & ~plat_midi_in_from());
            midi_in_count++;
            midi_in_last = st;
        } else if (st == 0xF8u || st == 0xFAu || st == 0xFBu || st == 0xFCu || st == 0xF2u) {
            sqp_rt_in(st, d1 | d2 << 7, frames_now);   /* MIDI clock in (when the sequencer follows it) */
        }
    }
}

/* ------------------------------------------------------------------------------------------------- sound --- */
static float mixl[APP_BLOCK], mixr[APP_BLOCK], drl[APP_BLOCK], drr[APP_BLOCK];
#if SM87_FX
static float fxs[APP_BLOCK], fxd[APP_BLOCK];   /* the effect's send: the sampler's slots', the drums' pads' */
#define FX_SEND(b) (b)
#else
#define FX_SEND(b) 0
#endif
static float gain_now;

/* the second core's share of a stretch: the odd voices, the sampler's and the drums', into its own buffers (c2[0..2]
 * the sampler's left, right and send, c2[3..5] the drums'), added to the mix once it is done. arg: the stretch's
 * first frame, and its frames << 16 */
static float c2[6][APP_BLOCK];
static void c2_job(uint32_t arg)
{
    uint32_t at = arg & 0xFFFFu, n = arg >> 16, b, k;
    for (b = 0; b < 6u; b++)
        for (k = 0; k < n; k++)
            c2[b][at + k] = 0.0f;
    s7_render(c2[0] + at, c2[1] + at, FX_SEND(c2[2] + at), n, 1, 2);
    hr_render(c2[3] + at, c2[4] + at, FX_SEND(c2[5] + at), n, 1, 2);
}

/* the render's longest block since the strip last looked, in % of a block's time (cpu_peak_held) */
static volatile uint32_t cpu_peak;
static volatile uint32_t rend_n, rend_t0;   /* renders done, the last one's start (plat_ticks24): the flash's windows
                                             * wait for the next (app_flash_wait) */
#define TICKS_A_FRAME 544u        /* plat_ticks24's in a frame of the FM-1's 44,117.6 Hz (24 MHz / 544) */

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i, done = 0, t0 = plat_ticks24();
    /* a voice at its loudest (LEVEL 99, velocity 127) peaks at -6 dBFS: room for a few at once */
    float gain = (float)master_q12 / 4096.0f * (8388607.0f * 0.5f / 2048.0f);
    while (evq_r != evq_w) {                 /* the keys: the sampler's channel, or (the pads) the drums' */
        uint32_t e = evq[evq_r % EVQ];
        keys_prog = e & EV_PROG(0) ? (int32_t)(e >> 26 & 31u) : -1;
        keys_drums = (uint8_t)(e >> 31);
        if (e & EV_INTERNAL)
            play_out(e & 0xFFu, e >> 8 & 0xFFu, e >> 16 & 0xFFu, 0);
        else
            played_in(e & 0xFFu, e >> 8 & 0xFFu, e >> 16 & 0xFFu, TO_USB);
        keys_prog = -1;
        keys_drums = 0;
        evq_r = evq_r + 1u;
    }
    midi_in();
    for (i = 0; i < n; i++)
        mixl[i] = mixr[i] = drl[i] = drr[i] = 0.0f;
#if SM87_FX
    for (i = 0; i < n; i++)
        fxs[i] = fxd[i] = 0.0f;
#endif
    /* in stretches to the sequencer's next tick, so its events land on their frame */
    while (done < n) {
        uint32_t seg = sqp_frames_to_tick();
        if (seg > n - done)
            seg = n - done;
        if (seg) {
            /* the odd voices on the second core while this one plays the even ones (the sequencer's events, between
             * the stretches, on this one only: no voice changes while both render) */
            uint32_t arg = done | seg << 16, step = plat_cpu2_run(c2_job, arg) ? 2u : 1u;
            s7_render(mixl + done, mixr + done, FX_SEND(fxs + done), seg, 0, step);
            hr_render(drl + done, drr + done, FX_SEND(fxd + done), seg, 0, step);
            click_render(mixl + done, mixr + done, seg);
            if (step == 2u) {
                if (plat_cpu2_wait() < 0)
                    c2_job(arg);  /* (it was given up, the job dropped: here) */
                for (i = done; i < done + seg; i++) {
                    mixl[i] += c2[0][i];
                    mixr[i] += c2[1][i];
                    drl[i] += c2[3][i];
                    drr[i] += c2[4][i];
#if SM87_FX
                    fxs[i] += c2[2][i];
                    fxd[i] += c2[5][i];
#endif
                }
            }
        }
        done += seg;
        sqp_advance(seg);
    }
#if SM87_FX
    for (i = 0; i < n; i++)       /* the drums' sends after their bus, as their level: the drum machine's own */
        fxs[i] += fxd[i] * dr_gain;
    fx_render(fxs, mixl, mixr, n);   /* its return, into the mix */
#endif
    for (i = 0; i < n; i++) {     /* the sampler's slots as the mix puts them, the drums' pads panned, their bus */
        float l, r;
        gain_now += (gain - gain_now) * 0.004f;   /* MASTER glides: no zipper */
        l = (mixl[i] + drl[i] * dr_gain) * gain_now;
        r = (mixr[i] + drr[i] * dr_gain) * gain_now;
        lr[2 * i] = l > 8388607.0f ? 8388607 : l < -8388607.0f ? -8388607 : (int32_t)l;
        lr[2 * i + 1] = r > 8388607.0f ? 8388607 : r < -8388607.0f ? -8388607 : (int32_t)r;
    }
    frames_now += n;
    {   /* its time, in % of the block's (the platform's own work around it apart) */
        uint32_t pct = (plat_ticks24() - t0) * 100u / (n * TICKS_A_FRAME);
        if (pct > cpu_peak)
            cpu_peak = pct;
    }
    rend_t0 = t0;
    rend_n++;
}

/* the flash's windows paced by the render (app.h FM1_FLASH_ENTER, from COASTLINE): a window of the app's own writes
 * that would run into the next block (the last render's start + a block, less the longest window seen and a margin)
 * waits for that block's render first */
#define BLOCK_US (APP_BLOCK * 1000000u / 44118u)
#define FLW_GUESS 2100u           /* (the longest window before one is measured: a page's program, 1.7 to 1.9 ms on an
                                   * FM-1 whatever its bytes; an erase's slice 1.03) */
#define FLW_MARGIN 100u
static uint8_t flash_pace;        /* an app write under way (main loop, interrupts on): dumps_flush, the autosave, SAVE */
static uint32_t flw_t, flw_est = FLW_GUESS;   /* (a window's start; the longest seen) */

int app_flash_wait(void)          /* (interrupts off, before a window) 1: wait for the render first */
{
    uint32_t since;
    if (!flash_pace || !rend_n)
        return 0;
    since = (plat_ticks24() - rend_t0) / PLAT_TICKS_PER_US;
    if (since >= 2u * BLOCK_US)   /* (no render lately: none to wait for) */
        return 0;
    return since + flw_est + FLW_MARGIN > BLOCK_US;
}

void app_flash_waited(void)       /* (interrupts on) until the next render is done, two blocks at most */
{
    uint32_t k = rend_n, t = plat_ticks24();
    while (rend_n == k && plat_ticks24() - t < 2u * BLOCK_US * PLAT_TICKS_PER_US)
        ;
}

void app_flash_window(int start)  /* (interrupts off) a window's length: the longest, for the waits */
{
    uint32_t us;
    if (start) {
        flw_t = plat_ticks24();
        return;
    }
    us = (plat_ticks24() - flw_t) / PLAT_TICKS_PER_US;
    if (flash_pace && us > flw_est)
        flw_est = us < BLOCK_US ? us : BLOCK_US;
}

/* the strip's peak: the render's longest block of about the last 2 s, held (the main loop). The host's: the load it
 * says (its time is the computer's, not the FM-1's) */
static uint32_t cpu_peak_held(void)
{
#ifdef PLAT_HOST
    return plat_cpu_pct();
#else
    static uint32_t held, at;
    uint32_t p = cpu_peak, now = plat_ms();
    cpu_peak = 0;
    if (p >= held || now - at >= 2000u) {
        held = p;
        at = now;
    }
    return held;
#endif
}

void app_panic(void)
{
    s7_kill();
    hr_kill();
}

/* ------------------------------------------------------------------------------------ the sequencer's memory --- */
/* the arena changes inside plat_lock, the player's places found again before the unlock (mmt8/seq.h) */
static uint32_t sq_lock_flags;
void sq_lock(void) { sq_lock_flags = plat_lock(); }
void sq_unlock(void)
{
    sqp_resync();
    hrp_resync();
    plat_unlock(sq_lock_flags);
}

/* a track being made (a take, an edit), one at a time (mmt8/seq.h SQ_SCRATCH) */
static uint8_t sq_scratch[SQ_SCRATCH] __attribute__((section(".pool")));
static uint8_t sq_dirty;

/* The memory in the flash: XDATA1 (0xE5000, 23 sectors). The update loader reads the last 256 bytes of every sector
 * there (plat.h), so each sector holds 3,840 bytes and keeps those erased. A header (magic, length, a checksum),
 * then the tables and the arena's used bytes. One copy: written only when stopped (SAVE). On the SMK-37 its XDATA1
 * (0xA1000..0xBAFFF) above the settings' pair (app.h), less the owner tag's sector (PLAT_OWNER, the platform's): 23
 * sectors too, the loader's rule the same there */
#if PLAT_SMK37
#define SQS_BASE (PLAT_XDATA1_LO + 0x2000u)
#define SQS_SECTORS ((PLAT_XDATA1_HI - SQS_BASE) / 4096u - 1u)
_Static_assert(PLAT_OWNER > SQS_BASE && PLAT_OWNER < PLAT_XDATA1_HI, "the owner tag's sector is inside the memory's");
static uint32_t sqs_off(uint32_t k)   /* the memory's sector k: the owner tag's stepped over */
{
    uint32_t off = SQS_BASE + k * 4096u;
    return off >= PLAT_OWNER ? off + 4096u : off;
}
#else
#define SQS_BASE PLAT_XDATA1_LO
#define SQS_SECTORS ((PLAT_XDATA1_HI - PLAT_XDATA1_LO) / 4096u)
static uint32_t sqs_off(uint32_t k) { return SQS_BASE + k * 4096u; }
#endif
#define SQS_PER 0xF00u
#define SQS_MAGIC 0x56535153u     /* "SQSV" */
#define SQS_TABLES sq_image_tables(SQ_VERSION)   /* (sq up to its arena) */

static uint32_t sqs_sum(const uint8_t *p, uint32_t n, uint32_t h)
{
    uint32_t i;
    for (i = 0; i < n; i++)
        h = (h ^ p[i]) * 16777619u;   /* FNV-1a */
    return h;
}

static const uint8_t *sqs_byte_at(uint32_t i)   /* byte i of the saved image (after the header), in place */
{
    const uint8_t *sec = plat_data(sqs_off(i / SQS_PER));
    return sec ? sec + i % SQS_PER : 0;
}

static int sq_save(void)
{
    static uint8_t sec[4096];
    uint32_t total = SQS_TABLES + sq.used, hdr[3], k, at = 0;
    const uint8_t *src = (const uint8_t *)&sq;
    hdr[0] = SQS_MAGIC;
    hdr[1] = total;
    hdr[2] = sqs_sum(sq.arena, sq.used, sqs_sum(src, SQS_TABLES, 2166136261u));
    if ((total + sizeof hdr + SQS_PER - 1u) / SQS_PER > SQS_SECTORS)
        return -1;
    /* the image: the header, the tables, the arena's used bytes; 3,840 of them a sector */
    for (k = 0; at < total + sizeof hdr; k++) {
        uint32_t i;
        for (i = 0; i < 4096u; i++)
            sec[i] = 0xFFu;
        for (i = 0; i < SQS_PER && at < total + sizeof hdr; i++, at++) {
            uint32_t j = at;
            if (j < sizeof hdr)
                sec[i] = ((const uint8_t *)hdr)[j];
            else if ((j -= sizeof hdr) < SQS_TABLES)
                sec[i] = src[j];
            else
                sec[i] = sq.arena[j - SQS_TABLES];
        }
        if (plat_data_erase(sqs_off(k)) != 0 || plat_data_write(sqs_off(k), sec, 4096u) != 0)
            return -1;
    }
    sq_dirty = 0;
    return 0;
}

static void sq_load(void)
{
    uint32_t hdr[3], i, total, tables;
    uint8_t *dst = (uint8_t *)&sq;
    const uint8_t *b;
    for (i = 0; i < sizeof hdr; i++) {
        if (!(b = sqs_byte_at(i)))
            goto empty;
        ((uint8_t *)hdr)[i] = *b;
    }
    total = hdr[1];
    if (hdr[0] != SQS_MAGIC || !(b = sqs_byte_at(sizeof hdr + 4u)) || !sqs_byte_at(sizeof hdr + 5u))
        goto empty;
    /* the tables as long as the image's version has them (sq.version, after sq.magic): an older one's upgraded */
    tables = sq_image_tables(b[0] | (uint32_t)sqs_byte_at(sizeof hdr + 5u)[0] << 8);
    if (!tables || total < tables || total - tables > SQ_ARENA)
        goto empty;
    for (i = 0; i < total; i++) {
        uint32_t j = i;
        b = sqs_byte_at(i + sizeof hdr);
        if (j < tables)
            dst[j] = *b;
        else
            sq.arena[j - tables] = *b;
    }
    if (sqs_sum(sq.arena, total - tables, sqs_sum(dst, tables, 2166136261u)) != hdr[2])
        goto empty;
    if (sq.used != total - tables || sq_image_upgrade(sq_scratch) != 0 || !sq_valid())
        goto empty;
    return;
empty:
    sq_clear();
}

/* the drums' recording: its hits into the pattern (or out of it, held to erase); STEP EDIT's pads at its place */
static void dr_step_add(uint32_t pad, uint32_t vel);
static void hr_service(void)
{
    hr_rec_t r;
    int full = 0;
    while (hrp_take(&r)) {
        if (r.kind == HR_REC_STEP) {
            dr_step_add(r.pad, r.vel);
            continue;
        }
        if (r.pattern >= SQ_PATTERNS)
            continue;             /* (none: nothing to record into) */
        if (r.kind == HR_REC_ERASE) {
            full |= hr_remove(r.pattern, r.tick, r.pad, sq_scratch) != 0;
        } else {
            if (!sq.pattern[r.pattern].beats)   /* (its length now its own: the default it played at) */
                sq.pattern[r.pattern].beats = HR_DEFAULT_BEATS;
            full |= hr_add(r.pattern, r.tick, r.pad, r.vel, sq_scratch) != 0;
        }
        sq_dirty = 1;
    }
    if (full)
        app_say("MEMORY FULL", "");
    if (sqp.state == SQP_STOPPED && !sqp.aux && hr_snd.p != hrp.pattern) {
        uint32_t f = plat_lock();     /* stopped: the pads have the sounds of the pattern chosen */
        hr_sounds_apply(hrp.pattern);
        plat_unlock(f);
    }
}

/* a take done: made into its track (the sorting outside the lock, the move inside) */
static void take_service(void)
{
    char t[LCD_ROWBUF] = "TRACK ", n[4];
    int r;
    if (sqp.take_nothing) {                  /* stopped in the count-in, or nothing played into an empty part */
        uint32_t f = plat_lock();
        sqp.take_nothing = 0;
        plat_unlock(f);
        app_say("NOTHING RECORDED", "PLAY FROM BEAT 1");
    }
    if (sqp.take_state != SQP_TAKE_DONE)
        return;
    r = sq_commit(sqp.take_part, sqp.take_track, sqp_take, sqp.take_n, sqp.take_beats, sq_scratch);
    {
        uint32_t f = plat_lock();
        sqp.take_state = SQP_TAKE_NONE;
        plat_unlock(f);
    }
    fmt_uint(n, sqp.take_track + 1u, 1, ' ');
    str_cat(t, n);
    app_say(r == 0 ? (sqp.take_full ? "TAKE CUT SHORT" : "RECORDED") : "MEMORY FULL", t);
    sq_dirty = 1;
}

void app_init(void)
{
    hr_kit_bank(s7mem_bank(), s7mem_bank_emu());   /* (a kit built in with the samples: before the pads load) */
    settings_load();
    hrp.quant = set.dr_quant;
    hrp.swing = set.dr_swing;
    s7_init(SM_FS);
    s7_bend_range(set.bend_range);
    s7_midi_mode(set.s7_mode);
    multi_set(set.multi_base);
    s7_poly(set.s7_poly);
    hr_voices(set.dr_voices);
    {
        uint32_t i;
        for (i = 0; i < S7_SLOTS; i++)
            mix_apply(i);
    }
    s7mem_init();
#if SM87_FX
    fx_init(SM_FS);
    fx_program(set.fx_prog);
    fx_apply();
#endif
    sds_init(stage[0], stage[1]);
    sq_load();
    hr_sounds_apply(hrp.pattern);
    sqp_init(SM_FS);
    sqp.clock_in = set.clock_in ? 1u : 0u;
    sqp.clock_out = set.clock_out_off ? 0u : 1u;
    seq_settings_apply();
    sqp_select_part(0);
    /* the second core: the one time it may start (before the audio). It renders the odd voices (app_render); on a
     * unit where it fails (misreads, faults, a late job) it is given up and this one does it all (fm1.toml
     * cpu2_fallback), one core until the FM-1 is switched off */
    if (!set.cpu2_off)
        (void)plat_cpu2_set(1);
}

/* ------------------------------------------------------------------------------------------- the S700's MIDI --- */
/* the FM-1 answers as an X7000 with 16 slots (s700/sds.h): sample dumps in (byte by byte, the USB interrupt) and out,
 * the parameters (SPRM) and the overall settings (OVS) both ways, on the sampler's channel */
static uint32_t sx_last_ms;       /* the last SysEx of ours: an automatic save waits for quiet */
static const uint8_t OVS_OMNI[3] = {0, 128, 64};   /* OVS's OMNION for S7_OMNI_OFF, S7_OMNI_ON, S7_MULTI */
static uint8_t sx_autosave;       /* parameters came over MIDI: saved once it is quiet */
static int32_t dump_request = -1; /* RSD: the slot to send, from the main loop */
static void say_slot(const char *a, const char *b, uint32_t slot);

static md_rx_t mdrx;              /* an MMT-8 dump coming in (mmt8/mmtdump.h) */
static md_rx_t hdrx = {.prefix = HD_PRE, .plen = HD_PREFIX};   /* an HR-16's (hr16/hrdump.h), packed the same */
static uint8_t hd_requested;      /* an HR-16's request for our dump: sent from the main loop, when stopped */
static uint8_t *md_take(uint32_t *max);

void app_sysex_byte(uint8_t b)
{
    sds_rx_byte(b);
    md_rx_byte(&mdrx, b, md_take);
    md_rx_byte(&hdrx, b, md_take);
}

/* the slot a dump was last said RECEIVED for, and when: its parameters just after (as Axs7 sends them) said with it */
static uint32_t rx_said_slot = 0xFFu, rx_said_ms;
/* a slot's last dump cut short on the way (sds_expected): the words that came and those it should have brought (0:
 * not cut), said again when the slot's parameters come after it (Axs7 sends them once the dump has gone out at MIDI's
 * speed, seconds later) */
static uint16_t cut_got[S7_SLOTS], cut_want[S7_SLOTS];
static uint32_t dump_cuts;        /* (the host's checks) */
static void say_cut(uint32_t slot);

/* s7mem's writes with the flash's windows paced (app_flash_wait): the sound plays on while a sample goes in */
static int sample_write(uint32_t slot, const uint8_t *packed, uint32_t words)
{
    int r;
    flash_pace = 1;
    r = s7mem_write(slot, packed, words);
    flash_pace = 0;
    return r;
}

static int samples_save(void)
{
    int r;
    flash_pace = 1;
    r = s7mem_save();
    flash_pace = 0;
    return r;
}

/* the dumps received, into the flash, in the order they came (before any SPRM after them is taken) */
static void dumps_flush(void)
{
    for (;;) {
        sds_dump_t *d = 0;
        uint32_t i, len;
        int r;
        for (i = 0; i < SDS_BUFS; i++)
            if (sds_buf[i].state == SDS_READY && (!d || sds_buf[i].seq - d->seq > 0x80000000u))
                d = &sds_buf[i];
        if (!d)
            return;
        len = sds_length(d);
        if (d->slot >= S7_SLOTS) {
            say_slot("NO SUCH SLOT", "", d->slot);
        } else if ((r = sample_write(d->slot, d->data, len)) != 0) {
            say_slot(r == -1 ? "MEMORY FULL" : "WRITE FAILED", "SLOT ", d->slot);
        } else {
            uint32_t f = plat_lock(), want = sds_expected(d);
            sds_apply(d, s7_slot[d->slot].p);
            plat_unlock(f);
            sx_autosave = 1;
            cut_got[d->slot] = (uint16_t)d->words;
            cut_want[d->slot] = (uint16_t)(d->words < want ? want : 0u);
            if (cut_want[d->slot]) {   /* bytes lost on the way: what came is kept (its loop turns early), and said */
                dump_cuts++;
                rx_said_slot = 0xFFu;
                say_cut(d->slot);
            } else {
                say_slot("RECEIVED", "SLOT ", d->slot);
                rx_said_slot = d->slot;
                rx_said_ms = plat_ms();
            }
        }
        d->state = SDS_FREE;
        sx_last_ms = plat_ms();
    }
}

/* a dump going out (RSD), a few blocks a frame: the UI keeps going, and the computer reads as it comes */
#define TX_BLOCKS_A_FRAME 16u
static struct {
    uint8_t on, slot;
    sds_tx_t t;
    uint32_t next, blocks;
} tx;

static void dump_send(uint32_t slot)
{
    uint8_t h[SDS_HEADER];
    if (tx.on || plat_sysex_begin() != 0)
        return;
    tx.blocks = sds_tx_header(&tx.t, &s7_slot[slot], slot, h);
    tx.next = 0;
    tx.slot = (uint8_t)slot;
    tx.on = plat_sysex_put(h, SDS_HEADER) == 0;
    if (tx.on)
        s7mem_hold(slot);         /* (its sectors kept as they are till it has gone: a dump in for it goes elsewhere) */
    else
        (void)plat_sysex_end();
}

static void dump_send_service(void)
{
    uint8_t blk[SDS_BLOCK], f7 = 0xF7;
    uint32_t k;
    if (!tx.on)
        return;
    for (k = 0; k < TX_BLOCKS_A_FRAME && tx.next < tx.blocks; k++, tx.next++) {
        sds_tx_block(&tx.t, tx.next, blk);
        if (plat_sysex_put(blk, SDS_BLOCK) != 0) {   /* nobody reading: the frame is cut, given up */
            (void)plat_sysex_end();
            tx.on = 0;
            s7mem_hold(S7_SLOTS);
            app_say("SEND CUT SHORT", "");
            return;
        }
    }
    if (tx.next == tx.blocks) {
        (void)plat_sysex_put(&f7, 1);
        (void)plat_sysex_end();
        tx.on = 0;
        s7mem_hold(S7_SLOTS);
        say_slot("SENT", "SLOT ", tx.slot);
    }
    sx_last_ms = plat_ms();
}

int app_sysex(const uint8_t *p, uint32_t n)
{
    uint32_t ch = set.s7_channel;
    dumps_flush();
    if (n >= 5u && p[0] == 0x00u && p[1] == 0x00u && p[2] == 0x0Eu && p[3] == HD_ID) {   /* the HR-16's */
        static const uint8_t ANSWER[8] = {0xF0, 0x00, 0x00, 0x0E, HD_ID, HD_CMD_TEST, 0x01, 0xF7};
        if (p[4] == HD_CMD_REQUEST)
            hd_requested = 1;
        else if (p[4] == HD_CMD_TEST && n >= 6u && p[5] == 0x00u)   /* the MIDI test: answered */
            (void)plat_sysex_send(ANSWER, sizeof ANSWER);
        return 1;                            /* (a dump comes by the byte path) */
    }
    if (n >= 1u && p[0] == 0x7Eu) {          /* the sample dump's: a request, the handshake, a dump (byte path) */
        if (n >= 3u && p[1] == 0x00u)        /* RSD: F0 7E 00 nn 00 F7 */
            dump_request = p[2] < S7_SLOTS ? (int32_t)p[2] : -1;
        return 1;
    }
    if (n < 6u || p[0] != 0x47u || p[1] != ch || p[3] != AKAI_ID)
        return 0;                            /* not Akai's, or not our channel */
    sx_last_ms = plat_ms();
    switch (p[2]) {
    case 0x01: {                             /* ROVS: the overall settings */
        uint8_t o[OVS_LEN];
        s7_ovs_t v = {(uint8_t)ch, 3, (uint8_t)ch, OVS_OMNI[set.s7_mode], set.bend_range, 0, 5, 127};
        ovs_build(o, ch, &v);
        (void)plat_sysex_send(o, OVS_LEN);
        app_say("MIDI SETTINGS", "SENT");
        break;
    }
    case 0x04:                               /* RSPRM: a slot's parameters */
        if (p[4] < S7_SLOTS) {
            static uint8_t o[SPRM_LEN];
            sprm_build(o, ch, p[4], s7_slot[p[4]].p);
            (void)plat_sysex_send(o, SPRM_LEN);
            say_slot("PARAMETERS SENT", "SLOT ", p[4]);
        }
        break;
    case 0x05:
    case 0x06:                               /* SECRE / SECRD: sample dumps taken or not */
        sds_enabled = p[2] == 0x05u;
        break;
    case 0x08: {                             /* OVS: the channel, the MIDI mode, the pitch wheel's range */
        s7_ovs_t v = {(uint8_t)ch, 3, (uint8_t)ch, OVS_OMNI[set.s7_mode], set.bend_range, 0, 5, 127};
        if (ovs_parse(p, n, &v) == 0 && v.channel < 16u && v.bend_range <= 12u) {
            uint32_t m, f;
            for (m = 0; m <= S7_MULTI && OVS_OMNI[m] != v.omni; m++)
                ;
            set.s7_channel = v.channel;
            set.bend_range = v.bend_range;
            f = plat_lock();
            s7_bend_range(v.bend_range);
            if (m <= S7_MULTI && m != set.s7_mode) {   /* (another value: the mode kept) */
                set.s7_mode = (uint8_t)m;
                s7_all_off();
                s7_midi_mode(m);
            }
            plat_unlock(f);
            set_dirty = 1;
            app_say("MIDI SETTINGS", "RECEIVED");
        }
        break;
    }
    case 0x0A: {                             /* SPRM: a slot's parameters */
        int32_t slot = sprm_check(p, n, ch);
        if (slot >= 0) {
            uint32_t f = plat_lock();
            sprm_take(p, s7_slot[slot].p);
            plat_unlock(f);
            s7mem_touch();
            sx_autosave = 1;
            if (cut_want[slot]) {   /* after a dump cut short: that again, not "PARAMETERS IN" */
                say_cut((uint32_t)slot);
                cut_want[slot] = 0;
            } else if ((uint32_t)slot == rx_said_slot && plat_ms() - rx_said_ms < 1300u) {   /* its dump's, just said */
                char t[LCD_ROWBUF] = "SLOT ", k[4];
                fmt_uint(k, (uint32_t)slot + 1u, 2, '0');
                str_cat(t, k);
                str_cat(t, " + PARAMS");
                app_say("RECEIVED", t);
            } else {
                say_slot("PARAMETERS IN", "SLOT ", (uint32_t)slot);
            }
            rx_said_slot = 0xFFu;
        }
        break;
    }
    default:
        break;
    }
    return 1;
}

static void acks_service(void);

/* the main loop's part of the S700's MIDI: the ACKS owed, dumps into the flash, a dump out, the save once the transfer
 * is over */
static void s700_midi_service(void)
{
    acks_service();
    dumps_flush();
    if (dump_request >= 0 && !tx.on) {
        uint32_t slot = (uint32_t)dump_request;
        dump_request = -1;
        dump_send(slot);
        sx_last_ms = plat_ms();
    }
    dump_send_service();
    if (sx_autosave && plat_ms() - sx_last_ms > 3000u && !sds_rx_progress()) {
        sx_autosave = 0;
        if (samples_save() != 0)
            app_say("SAVE", "FAILED");
    }
}

/* ------------------------------------------------------------------------------ the MMT-8's and HR-16's MIDI --- */
/* their memory dumps (mmt8/mmtdump.h, hr16/hrdump.h), in and out over USB, in the sample dumps' staging buffers
 * (98 KB, lent while neither holds a dump): an MMT-8's coming in replaces the sequencer's parts and songs, an
 * HR-16's its drum patterns; MIDI DUMP (ALGO on the SEQ page, and on the drum page) sends ours, as does an HR-16's
 * request */
static uint8_t *md_take(uint32_t *max)    /* the USB interrupt: the buffers, when free */
{
    if (!sds_hold())
        return 0;
    *max = MD_MAX;
    return &stage[0][0];
}

static struct {
    uint8_t on;
    uint32_t n, k, m;             /* the dump's bytes; the MIDI bytes sent, of m */
    const char *busy, *done;      /* what the LCD says meanwhile, and after */
} mdtx;

/* the ACKS a dump coming in is owed (sds.h sds_acks), out as the USB ring has room: a sender that waits for each
 * (closed loop) gets it within a frame, one that doesn't counts them. Not while a dump of ours streams out (the ring
 * is its own then); more than a dump's worth behind (nobody reading), given up */
static uint32_t acks_sent;
static void acks_service(void)
{
    static const uint8_t ACKS[4] = {0xF0, 0x7E, 0x7F, 0xF7};
    uint32_t owed = sds_acks - acks_sent;
    if (owed > 2u * 547u) {
        acks_sent = sds_acks;
        return;
    }
    for (; owed && !tx.on && !mdtx.on && plat_sysex_room() >= 6u; owed--) {   /* (two packets of three bytes) */
        if (plat_sysex_send(ACKS, sizeof ACKS) != 0)
            break;
        acks_sent++;
    }
}

#define MD_TX_A_FRAME 2048u       /* MIDI bytes a frame */

/* the staging buffers for a dump going out: 1 held (0: one is sending or coming in, said) */
static int dump_hold(void)
{
    uint32_t f;
    int ok;
    if (mdtx.on || tx.on) {
        app_say("SENDING ALREADY", "");
        return 0;
    }
    f = plat_lock();
    ok = mdrx.st != MD_RX_DATA && mdrx.st != MD_RX_DONE && hdrx.st != MD_RX_DATA && hdrx.st != MD_RX_DONE &&
         sds_hold();
    plat_unlock(f);
    if (!ok)
        app_say("BUSY", "A DUMP COMING IN");
    return ok;
}

/* a dump made in the buffers (n bytes; -1 too big) out: its prefix now, its bytes packed a frame at a time */
static void dump_go(const uint8_t *pre, uint32_t npre, int32_t n, const char *what)
{
    static char busy[LCD_COLS + 1], done[LCD_COLS + 1];
    if (n < 0) {
        sds_release();
        busy[0] = 0;
        str_cat(busy, "FOR AN ");
        str_cat(busy, what);
        app_say("TOO BIG", busy);
        return;
    }
    if (plat_sysex_begin() != 0 || plat_sysex_put(pre, npre) != 0) {
        (void)plat_sysex_end();
        sds_release();
        app_say("USB NOT READY", "");
        return;
    }
    busy[0] = done[0] = 0;
    str_cat(busy, "SENDING ");
    str_cat(busy, what);
    str_cat(done, what);
    str_cat(done, " DUMP SENT");
    mdtx.on = 1;
    mdtx.n = (uint32_t)n;
    mdtx.k = 0;
    mdtx.m = md_packed_len((uint32_t)n);
    mdtx.busy = busy;
    mdtx.done = done;
}

/* MIDI DUMP: ours, as an MMT-8's, out over USB */
static void md_send(void)
{
    static const uint8_t PRE[MD_PREFIX] = {0xF0, 0x00, 0x00, 0x0E, 0x00};
    if (dump_hold())
        dump_go(PRE, MD_PREFIX, md_export(&stage[0][0], MD_MAX), "MMT-8");
}

/* MIDI DUMP on the drum page, or an HR-16's request: the drum patterns, as an HR-16's dump */
static void hd_send(void)
{
    hd_settings_t s;
    s.quant = set.dr_quant;
    s.swing = set.dr_swing;
    s.channel = set.dr_channel;
    s.tempo = sqp.tempo;
    s.prog = set.dr_prog;
    s.manual = set.dr_manual;
    if (dump_hold())
        dump_go(HD_PRE, HD_PREFIX, hd_export(&stage[0][0], HD_MAX, &s), "HR-16");
}

static void md_send_service(void)
{
    uint8_t chunk[256], f7 = 0xF7;
    uint32_t sent = 0;
    if (!mdtx.on)
        return;
    while (sent < MD_TX_A_FRAME && mdtx.k < mdtx.m) {
        uint32_t c = 0;
        while (c < sizeof chunk && mdtx.k < mdtx.m)
            chunk[c++] = md_packed_byte(&stage[0][0], mdtx.n, mdtx.k++);
        if (plat_sysex_put(chunk, c) != 0) {   /* nobody reading: given up */
            (void)plat_sysex_end();
            mdtx.on = 0;
            sds_release();
            app_say("SEND CUT SHORT", "");
            return;
        }
        sent += c;
    }
    if (mdtx.k == mdtx.m) {
        char t[LCD_ROWBUF] = "", n[8];
        (void)plat_sysex_put(&f7, 1);
        (void)plat_sysex_end();
        mdtx.on = 0;
        sds_release();
        fmt_uint(n, mdtx.n, 0, ' ');
        str_cat(t, n);
        str_cat(t, " BYTES");
        app_say(mdtx.done, t);
    }
}

/* ------------------------------------------------------------------------------------------------------ UI --- */
#include "ui/pages_seq.c"
#include "ui/pages_drum.c"
#define PG_SEQ PG_N               /* the sequencer's page, after the sampler's */
#define PG_DRUM (PG_N + 1u)       /* the drums' */
#define PG_MIDI (PG_N + 2u)       /* GLO: MIDI, the S700's (its basic channel, OMNI OFF / ON / MULTI, the bend's range) and
                                   * the drums' channel */

static const char *const S7_MODE_TXT[2] = {"OFF", "ON"};

/* "CH  OMNI BEND DR" / "01  OFF    2 10"; in MULTI the programs channels 1-16 play: "CH  MULTI BND DR" /
 * "01  1-16   2 10" */
static void page_midi(void)
{
    char t[LCD_ROWBUF], n[8], m[4];
    uint32_t i;
    for (i = 0; i < LCD_COLS; i++)
        t[i] = ' ';
    t[LCD_COLS] = 0;
    fmt_uint(n, set.s7_channel + 1u, 2, '0');
    t[0] = n[0], t[1] = n[1];
    if (set.s7_mode == S7_MULTI) {
        fmt_uint(n, set.multi_base + 1u, 0, ' ');
        str_cat(n, "-");
        fmt_uint(m, (set.multi_base + 15u) % S7_PROGRAMS + 1u, 0, ' ');
        str_cat(n, m);
    } else {
        n[0] = 0;
        str_cat(n, S7_MODE_TXT[set.s7_mode & 1u]);
    }
    for (i = 0; n[i]; i++)
        t[4 + i] = n[i];
    fmt_uint(n, set.bend_range, 2, ' ');
    t[10] = n[0], t[11] = n[1];
    fmt_uint(n, set.dr_channel + 1u, 2, '0');
    t[14] = n[0], t[15] = n[1];
    lcd_row(0, set.s7_mode == S7_MULTI ? "CH  MULTI BND DR" : "CH  OMNI BEND DR");
    lcd_row(1, t);
}

#define PG_MIX (PG_N + 3u)        /* GLO again: the mix, each slot's level and pan, the drums' bus */

#define PG_VOICES (PG_N + 4u)     /* GLO a third time: the sampler's voices */

#if SM87_FX
#define PG_FX (PG_N + 5u)         /* FX: the effect, the MIDIVerb (its program, return, channel, on) */
#define PG_FX_SLOTS (PG_N + 6u)   /* FX again: each slot's send to it */
#define PG_FX_PADS (PG_N + 7u)    /* FX a third time: each pad's */
#define IS_FX_PAGE(pg) ((pg) == PG_FX || (pg) == PG_FX_SLOTS || (pg) == PG_FX_PADS)
static uint8_t fx_pad;            /* the pad PG_FX_PADS shows */

/* "FX 29   2.0 M Wm" (the program and its name, as the program chart has it) / "RET 99 CH --  ON" */
static void page_fx(void)
{
    char t[LCD_ROWBUF], r[LCD_ROWBUF], n[8];
    uint32_t p = fx_program_now();
    t[0] = 0;
    str_cat(t, "FX ");
    fmt_uint(n, p + 1u, 2, '0');
    str_cat(t, n);
    ed_lr(r, t, fx_name(p));
    lcd_row(0, r);
    t[0] = 0;
    str_cat(t, "RET ");
    fmt_uint(n, set.fx_ret, 2, ' ');
    str_cat(t, n);
    str_cat(t, " CH ");
    if (set.fx_ch) {
        fmt_uint(n, set.fx_ch, 2, '0');
        str_cat(t, n);
    } else {
        str_cat(t, "--");
    }
    ed_lr(r, t, set.fx_on ? "ON" : "OFF");
    lcd_row(1, r);
}

/* the effect on, at its return: only while on and something is sent to it (a slot's send or a pad's above 0); else
 * not run at all, and no time taken (as it comes on again its memory is cleared). Inside plat_lock */
static void fx_apply(void)
{
    uint32_t i, any = 0;
    for (i = 0; i < S7_SLOTS; i++)
        any |= set.mix_send[i];
    for (i = 0; i < HR_PADS; i++)
        any |= hr_std[i].send;
    fx_set(set.fx_ret, set.fx_on && any);
}

/* K1 the program, K2 the return, K3 the channel whose program changes choose it (none, 1..16), K4 on or off */
static void fx_turn(uint32_t k, int32_t e)
{
    uint32_t f;
    if (k == EN_K1)
        set.fx_prog = (uint8_t)clamp((int32_t)fx_program_now() + e, 0, (int32_t)FX_PROGS - 1);
    else if (k == EN_K2)
        set.fx_ret = (uint8_t)clamp((int32_t)set.fx_ret + e, 0, 99);
    else if (k == EN_K3)
        set.fx_ch = (uint8_t)clamp((int32_t)set.fx_ch + e, 0, 16);
    else if (k == EN_K4)
        set.fx_on = e > 0;
    else
        return;
    f = plat_lock();
    if (k == EN_K1)
        fx_program(set.fx_prog);
    fx_apply();
    plat_unlock(f);
    set_dirty = 1;
}

/* "SND     SLOT" / "40       01": K1 the slot's send (after its level), K3 the slot (as SELECT) */
static void page_fx_slots(uint32_t slot)
{
    char t[LCD_ROWBUF], n[4];
    uint32_t i;
    for (i = 0; i < LCD_COLS; i++)
        t[i] = ' ';
    t[LCD_COLS] = 0;
    fmt_uint(n, set.mix_send[slot], 2, ' ');
    t[0] = n[0], t[1] = n[1];
    fmt_uint(n, slot + 1u, 2, '0');
    t[9] = n[0], t[10] = n[1];
    lcd_row(0, "SND     SLOT");
    lcd_row(1, t);
}

/* "SND    PAD" / "40     01 KICK": K1 the pad's send (after its level; the global set-up's), K3 the pad (as
 * SELECT) */
static void page_fx_pads(uint32_t pad)
{
    char t[LCD_ROWBUF], n[4];
    const char *nm = hr_pad_name(pad);
    uint32_t i;
    for (i = 0; i < LCD_COLS; i++)
        t[i] = ' ';
    t[LCD_COLS] = 0;
    fmt_uint(n, hr_std[pad].send, 2, ' ');
    t[0] = n[0], t[1] = n[1];
    fmt_uint(n, pad + 1u, 2, '0');
    t[7] = n[0], t[8] = n[1];
    for (i = 0; nm[i] && 10u + i < LCD_COLS; i++)
        t[10u + i] = nm[i];
    lcd_row(0, "SND    PAD");
    lcd_row(1, t);
}

/* PG_FX_SLOTS (slot: the slot shown, as the sampler's pages share it) or PG_FX_PADS */
static void fx_sends_turn(uint32_t page, uint32_t k, int32_t e, uint8_t *slot)
{
    if (page == PG_FX_SLOTS) {
        uint32_t s = *slot;
        if (k == EN_K1) {
            uint32_t f;
            set.mix_send[s] = (uint8_t)clamp((int32_t)set.mix_send[s] + e, 0, 99);
            mix_apply(s);
            f = plat_lock();
            fx_apply();
            plat_unlock(f);
            set_dirty = 1;
        } else if (k == EN_K3 || k == EN_SELECT) {
            *slot = (uint8_t)clamp((int32_t)s + e, 0, S7_SLOTS - 1);
        }
    } else {
        if (k == EN_K1) {
            uint32_t f = plat_lock(), v = (uint32_t)clamp((int32_t)hr_std[fx_pad].send + e, 0, 99);
            hr_std[fx_pad].send = (uint8_t)v;   /* (the pads as they play take it too: a pattern's own sounds keep
                                                  * none of their own) */
            hr_pad[fx_pad].send = (uint8_t)v;
            fx_apply();
            plat_unlock(f);
            set_dirty = 1;
        } else if (k == EN_K3 || k == EN_SELECT) {
            fx_pad = (uint8_t)clamp((int32_t)fx_pad + e, 0, HR_PADS - 1);
        }
    }
}
#else
#define IS_FX_PAGE(pg) 0
#endif

/* "SAMPLER     3/ 6" and "DRUMS       2/16": the voices sounding now (a sampler's note may take several, a sample
 * each) of those each may play. K1 sets the sampler's, K2 the drums' */
static void voices_row(uint32_t row, const char *what, uint32_t playing, uint32_t most)
{
    char t[LCD_ROWBUF], n[8], m[4];
    fmt_uint(n, playing, 2, ' ');
    str_cat(n, "/");
    fmt_uint(m, most, 2, ' ');
    str_cat(n, m);
    ed_lr(t, what, n);
    lcd_row(row, t);
}
static void page_voices(void)
{
    voices_row(0, "SAMPLER", s7_voices_active(), s7_poly_now());
    voices_row(1, "DRUMS", hr_voices_active(), hr_voices_now());
}

/* K1: the voices a sampler's note may take, 6 (as the S700) to 16; K2: a drum's, 8 to 16 (as the HR-16). More cost
 * the audio interrupt more: the strip's CPU says what is left */
static void voices_turn(uint32_t k, int32_t e)
{
    uint32_t f, v;
    if (k == EN_K1) {
        v = (uint32_t)clamp((int32_t)set.s7_poly + e, (int32_t)S7_POLY_STD, (int32_t)S7_VOICES);
        if (v == set.s7_poly)
            return;
        set.s7_poly = (uint8_t)v;
        f = plat_lock();
        s7_poly(v);
        plat_unlock(f);
        set_dirty = 1;
    } else if (k == EN_K2) {
        v = (uint32_t)clamp((int32_t)set.dr_voices + e, (int32_t)HR_VOICES_MIN, (int32_t)S7_DRUM_VOICES);
        if (v == set.dr_voices)
            return;
        set.dr_voices = (uint8_t)v;
        f = plat_lock();
        hr_voices(v);
        plat_unlock(f);
        set_dirty = 1;
    }
}

#define PG_CORE (PG_N + 8u)       /* GLO a fourth time: the second core */

/* "2ND CORE      ON" and what it does now: "RUNNING" (the odd voices on it), "ONE CORE" (off), "ON AT NEXT START",
 * or why it was given up ("OFF: MISREAD": one core until the FM-1 is switched off) */
static void page_core(void)
{
    static const char *const why[] = {"",           "OFF: MISREAD", "OFF: TOO LATE",
                                      "OFF: BARRED", "OFF: FAULT",   "OFF: NO ANSWER"};   /* (plat_cpu2_gave_up) */
    char t[LCD_ROWBUF];
    int g = plat_cpu2_gave_up();
    ed_lr(t, "2ND CORE", set.cpu2_off ? "OFF" : "ON");
    lcd_row(0, t);
    lcd_row(1, plat_cpu2_on()             ? "RUNNING"
               : g > 0 && g <= 5          ? why[g]
               : set.cpu2_off             ? "ONE CORE"
                                          : "ON AT NEXT START");
}

/* K1: on (right) or off (left). Off at once (between two renders: no job outstanding), on from the next start (the
 * one time it may start) */
static void core_turn(uint32_t k, int32_t e)
{
    uint32_t off = e < 0, f;
    if (k != EN_K1 || !e || off == set.cpu2_off)
        return;
    set.cpu2_off = (uint8_t)off;
    if (off && plat_cpu2_on()) {
        f = plat_lock();
        (void)plat_cpu2_set(0);
        plat_unlock(f);
    }
    set_dirty = 1;
}

#define PG_TOPKEYS (PG_N + 9u)    /* GLO a fifth time: the top keys (the SMK-37: VELOCITY) */
static uint8_t top_seen;          /* the velocity the last top key played at (the SMK-37: any key or pad; 0: none yet) */
#if PLAT_SMK37
/* "VELOCITY FACTORY" and "LAST PLAYED   87": the keys' and pads' velocity through the SMK-37's own curves (measured
 * in its factory, kept in its flash), softer or harder ones, or every press at 100; under it the velocity the last
 * key or pad played at */
static const char *const VEL_CURVE[4] = {"FACTORY", "SOFTER", "HARDER", "FIXED"};
static void page_topkeys(void)
{
    char t[LCD_ROWBUF], n[4] = "--";
    ed_lr(t, "VELOCITY", VEL_CURVE[set.vel_curve & 3u]);
    lcd_row(0, t);
    if (top_seen)
        fmt_uint(n, top_seen, 1, ' ');
    ed_lr(t, "LAST PLAYED", n);
    lcd_row(1, t);
}

static void topkeys_apply(void) { plat_vel_curve((int)set.vel_curve); }

/* K1: FACTORY, SOFTER, HARDER, FIXED */
static void topkeys_turn(uint32_t k, int32_t e)
{
    uint32_t v;
    if (k != EN_K1 || !e)
        return;
    v = (uint32_t)clamp((int32_t)set.vel_curve + e, 0, 3);
    if (v == set.vel_curve)
        return;
    set.vel_curve = (uint8_t)v;
    topkeys_apply();
    set_dirty = 1;
}
#else
#define TOP_VEL_STD 100u          /* FIXED's velocity until it is set (fm1-base's, a key with no reading) */
#define TOP_KEY 20u               /* the first of the top seven, C#5: no converter (lib/touch.h) */
static uint8_t top_fixed = TOP_VEL_STD;   /* FIXED's velocity, kept while SENSED (until the FM-1 is switched off) */

/* "TOP KEYS  SENSED" (each press at the velocity the probe reads, through the keys' LED line: their LEDs glow faintly)
 * or "TOP KEYS   FIXED" (the probe off, each press at FIXED's velocity), and under it the velocity the last top key
 * played at, or FIXED's */
static void page_topkeys(void)
{
    char t[LCD_ROWBUF], n[4] = "--";
    ed_lr(t, "TOP KEYS", set.top_vel ? "FIXED" : "SENSED");
    lcd_row(0, t);
    if (set.top_vel || top_seen)
        fmt_uint(n, set.top_vel ? set.top_vel : top_seen, 1, ' ');
    ed_lr(t, set.top_vel ? "VELOCITY" : "LAST PLAYED", n);
    lcd_row(1, t);
}

/* SENSED or FIXED into the keys: the probe on or off (fm1-base lib/touch.h touch_probe, patches/) */
static void topkeys_apply(void)
{
    if (set.top_vel)
        top_fixed = set.top_vel;
    touch_probe(!set.top_vel);
}

/* K1: SENSED (left) or FIXED (right); K2: FIXED's velocity, 1..127 */
static void topkeys_turn(uint32_t k, int32_t e)
{
    uint32_t v;
    if (k == EN_K1 && e) {
        v = e < 0 ? 0u : top_fixed;
        if (v == set.top_vel)
            return;
        set.top_vel = (uint8_t)v;
        topkeys_apply();
        set_dirty = 1;
    } else if (k == EN_K2 && set.top_vel) {
        v = (uint32_t)clamp((int32_t)set.top_vel + e, 1, 127);
        if (v == set.top_vel)
            return;
        set.top_vel = top_fixed = (uint8_t)v;
        set_dirty = 1;
    }
}
#endif

/* CLEAR (EDIT's last page): "CLEAR    SLOT 05" / what it holds, "BUILT-IN SAMPLE", "SAMPLE       48K" (the flash it
 * takes) or "TEST TONE" (nothing to clear). Its name is on the strip under */
static void page_clear(uint32_t slot)
{
    char t[LCD_ROWBUF], n[12] = "SLOT ", m[4];
    fmt_uint(m, slot + 1u, 2, '0');
    str_cat(n, m);
    ed_lr(t, "CLEAR", n);
    lcd_row(0, t);
    if (s7mem_is_rom(slot)) {
        lcd_row(1, "BUILT-IN SAMPLE");
    } else if (s7mem_has_sample(slot)) {
        fmt_uint(n, S7M_SECTORS_FOR(s7_slot[slot].words) * (S7M_SECTOR / 1024u), 0, ' ');
        str_cat(n, "K");
        ed_lr(t, "SAMPLE", n);
        lcd_row(1, t);
    } else {
        lcd_row(1, "TEST TONE");
    }
}

/* REC on CLEAR: the slot's sample gone, a built-in one or one received (its flash free for the next), as an X7000's
 * empty slot: the test tone, its parameters as the sampler starts them, in no program. SAVE keeps it, or a dump
 * received after it (until then a power cycle brings the sample back; a dump into its flash saves the slots first,
 * s7mem_write). Not while the slot goes out as a dump: the dump reads it */
static void slot_clear(uint32_t slot)
{
    if (tx.on) {
        app_say("BUSY", "SENDING A DUMP");
        return;
    }
    if (!s7mem_has_sample(slot)) {
        say_slot("NOTHING TO CLEAR", "SLOT ", slot);
        return;
    }
    s7mem_clear(slot);
    cut_want[slot] = 0;
    say_slot("CLEARED", "SLOT ", slot);
}

/* "LEV PAN SLOT DRM" / "99  L20  01  99" */
static void page_mix(uint32_t slot)
{
    char t[LCD_ROWBUF], n[4];
    uint32_t i;
    int32_t p = set.mix_pan[slot];
    for (i = 0; i < LCD_COLS; i++)
        t[i] = ' ';
    t[LCD_COLS] = 0;
    fmt_uint(n, set.mix_level[slot], 2, ' ');
    t[0] = n[0], t[1] = n[1];
    if (p) {                      /* "L20", "R50", the middle " C" */
        t[4] = p < 0 ? 'L' : 'R';
        fmt_uint(n, (uint32_t)(p < 0 ? -p : p), 2, '0');
        t[5] = n[0], t[6] = n[1];
    } else {
        t[5] = 'C';
    }
    fmt_uint(n, slot + 1u, 2, '0');
    t[9] = n[0], t[10] = n[1];
    fmt_uint(n, set.drum_level, 2, ' ');
    t[13] = n[0], t[14] = n[1];
    lcd_row(0, "LEV PAN SLOT DRM");
    lcd_row(1, t);
}

/* K1 the slot's level, K2 its pan, K3 the slot (as SELECT), K4 the drums' bus */
static void mix_turn(uint32_t k, int32_t e, uint8_t *slot)
{
    uint32_t s = *slot;
    if (k == EN_K1)
        set.mix_level[s] = (uint8_t)clamp((int32_t)set.mix_level[s] + e, 0, 99);
    else if (k == EN_K2)
        set.mix_pan[s] = (int8_t)clamp(set.mix_pan[s] + e, -MIX_PAN_MAX, MIX_PAN_MAX);
    else if (k == EN_K3) {
        *slot = (uint8_t)clamp((int32_t)s + e, 0, S7_SLOTS - 1);
        return;
    } else if (k == EN_K4)
        set.drum_level = (uint8_t)clamp((int32_t)set.drum_level + e, 0, 99);
    else
        return;
    mix_apply(s);
    set_dirty = 1;
}

/* K1 the sampler's channel, K2 its mode: OMNI OFF, ON, then MULTI from P1 (1-16), P2 (2-17) .. P32; K3 the bend's
 * range, K4 the drums' channel */
static void midi_turn(uint32_t k, int32_t e)
{
    uint32_t f;
    if (k == EN_K1) {
        set.s7_channel = (uint8_t)clamp((int32_t)set.s7_channel + e, 0, 15);
    } else if (k == EN_K2) {
        int32_t at = set.s7_mode == S7_MULTI ? (int32_t)(S7_MULTI + set.multi_base) : (int32_t)set.s7_mode;
        int32_t to = clamp(at + e, S7_OMNI_OFF, (int32_t)(S7_MULTI + S7_PROGRAMS - 1u));
        uint32_t m = to < S7_MULTI ? (uint32_t)to : S7_MULTI;
        if (to == at)
            return;
        if (m != set.s7_mode) {
            set.s7_mode = (uint8_t)m;
            f = plat_lock();
            s7_all_off();         /* (a note held stays where it was: let go) */
            s7_midi_mode(m);
            plat_unlock(f);
        }
        if (m == S7_MULTI)
            multi_set((uint32_t)(to - S7_MULTI));
    } else if (k == EN_K3) {
        set.bend_range = (uint8_t)clamp((int32_t)set.bend_range + e, 0, 12);
        f = plat_lock();
        s7_bend_range(set.bend_range);
        plat_unlock(f);
    } else if (k == EN_K4) {
        set.dr_channel = (uint8_t)clamp((int32_t)set.dr_channel + e, 0, 15);
    } else {
        return;
    }
    set_dirty = 1;
}

/* an HR-16's dump in: the drums stopped, their patterns replaced, its swing and quantize the recording's */
static void hd_service(void)
{
    hd_report_t r;
    char t[LCD_ROWBUF] = "", n[8];
    uint32_t f;
    if (hdrx.over || hdrx.n < HD_HDR) {
        app_say("HR-16 DUMP", hdrx.over ? "NOT TAKEN" : "TOO SHORT");
        return;
    }
    f = plat_lock();
    sqp_stop();
    hrp.rec = 0;
    hrp.next = 0xFFu;
    plat_unlock(f);
    (void)hd_import(&stage[0][0], hdrx.n, sq_scratch, &r);
    if (r.quant >= 0)
        set.dr_quant = (uint8_t)r.quant;
    if (r.swing >= 0)             /* (at most its quantize's: its 1/6 is our 1/8) */
        set.dr_swing = (uint8_t)((uint32_t)r.swing > hr_swing_max(HR_GRID[set.dr_quant])
                                     ? hr_swing_max(HR_GRID[set.dr_quant])
                                     : (uint32_t)r.swing);
    if (r.prog >= 0)
        set.dr_prog = (uint8_t)r.prog;
    if (r.manual >= 0)
        set.dr_manual = (uint8_t)r.manual;
    f = plat_lock();
    hr_manual = set.dr_manual;
    hrp.quant = set.dr_quant;
    hrp.swing = set.dr_swing;
    hr_sounds_apply(hrp.pattern);   /* (the pads: the chosen pattern's sounds, as they came) */
    plat_unlock(f);
    dr.beats = (uint16_t)hr_beats(hrp.pattern);
    set_dirty = 1;
    sq_dirty = 1;
    if (r.lost && !r.cut && !r.bad) {   /* the sequencer's memory full: from this pattern on not taken */
        fmt_uint(n, (uint32_t)r.first_lost, 2, '0');
        str_cat(t, "FROM PATT ");
        str_cat(t, n);
        app_say("MEMORY FULL", t);
        return;
    }
    fmt_uint(n, r.patterns, 0, ' ');
    str_cat(t, n);
    str_cat(t, " PATTERNS");
    /* bytes lost on the way, or a pattern not readable: what came is taken, and said */
    app_say(r.cut ? "DUMP CUT SHORT" : r.bad ? "DUMP DAMAGED" : r.songs ? "SONGS NOT TAKEN" : "HR-16 DUMP IN", t);
}

/* a dump in: the sequencer stopped, its memory replaced */
static void md_service(void)
{
    if (mdrx.st == MD_RX_DONE) {
        md_report_t r;
        uint32_t f;
        if (mdrx.over || mdrx.n < MD_HDR) {
            app_say("MMT-8 DUMP", mdrx.over ? "NOT TAKEN" : "TOO SHORT");
        } else {
            char t[LCD_ROWBUF] = "", n[8];
            f = plat_lock();
            sqp_stop();
            plat_unlock(f);
            (void)md_import(&stage[0][0], mdrx.n, sq_scratch, &r);
            f = plat_lock();
            if (sqp.song_mode)
                sqp_select_song(0);
            else
                sqp_select_part(0);
            plat_unlock(f);
            seq_last_part = 0;
            seq_song_step = 0;
            ed_load();
            sq_dirty = 1;
            if (r.full && !r.cut && !r.bad && r.first_lost >= 0) {   /* the sequencer full: from this part on not taken */
                fmt_uint(n, (uint32_t)r.first_lost, 2, '0');
                str_cat(t, "FROM PART ");
                str_cat(t, n);
                app_say("MEMORY FULL", t);
            } else {              /* what was taken; above it, why not all (bytes lost on the way first: send again) */
                fmt_uint(n, r.parts, 0, ' ');
                str_cat(t, n);
                str_cat(t, " PTS ");
                fmt_uint(n, r.songs, 0, ' ');
                str_cat(t, n);
                str_cat(t, " SONGS");
                app_say(r.cut ? "DUMP CUT SHORT" : r.bad ? "DUMP DAMAGED" : r.full ? "MEMORY FULL" : "MMT-8 DUMP IN", t);
            }
        }
        sds_release();
        mdrx.st = MD_RX_IDLE;
    }
    if (hdrx.st == MD_RX_DONE) {
        hd_service();
        sds_release();
        hdrx.st = MD_RX_IDLE;
    }
    if (hd_requested) {           /* (as the HR-16: not while playing) */
        hd_requested = 0;
        if (sqp.state == SQP_STOPPED && !sqp.aux && !mdtx.on)
            hd_send();
    }
    md_send_service();
}


#if PLAT_SMK37
#define UI_KEYS (NKEYS37 + NPADS) /* the SMK-37's 37 keys, then its 16 pads (ui/panel_smk37.c) */
#else
#define UI_KEYS NKEYS
#endif
static struct {
    uint32_t keys, btn;           /* held at the last input (the SMK-37's keys: the pads as the white keys they are) */
    uint8_t key_note[UI_KEYS];    /* the note each held key plays (the octave may change while held); 0xFF none,
                                   * 0xFE a pad held to erase */
    uint8_t key_ch[UI_KEYS];      /* its channel, KEY_DRUMS with it for a drum pad's (EV_DRUMS) */
    char msg[2][LCD_COLS + 1];    /* a message over the page for a moment */
    uint32_t msg_until;
    uint8_t redraw;
    uint8_t page;                 /* PG_* (ui/pages_s700.c), PG_SEQ */
    uint8_t slot;                 /* the slot the sampler's pages edit, 0..15 */
    uint8_t rec_used;             /* REC held: a track key chose the track (its release does not arm) */
    uint8_t rec_manual;           /* the record track chosen (REC + its key): kept until another part */
    uint8_t rec_none;             /* none chosen: REC + the armed track's key again (the MMT-8's), until REC + a key */
} ui;

void app_say(const char *a, const char *b)
{
    uint32_t i;
    for (i = 0; i < LCD_COLS && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < LCD_COLS && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1300u;
    ui.redraw = 1;
    if (ann_on()) {
        char t[40] = "";
        str_cat(t, ui.msg[0]);
        str_cat(t, " ");
        str_cat(t, ui.msg[1]);
        ann_say(t, 0, ANN_NOW);
    }
}

static int unsaved(void) { return set_dirty || s7mem_dirty() || sq_dirty; }

static void save_all(void)
{
    int ok = 1;
    if (sqp.state != SQP_STOPPED && sq_dirty) {
        app_say("STOP FIRST", "");          /* the sequencer's memory holds still while it's written: playing, a take
                                             * records into it (the sound itself plays on through a save: app.h
                                             * FM1B_ERASE_SLICED) */
        return;
    }
    flash_pace = 1;                         /* (its windows paced: app_flash_wait) */
    if (set_dirty) {
        if (settings_save() == 0)
            set_dirty = 0;
        else
            ok = 0;
    }
    if (s7mem_dirty() && s7mem_save() != 0)
        ok = 0;
    if (sq_dirty && sq_save() != 0)
        ok = 0;
    flash_pace = 0;
    app_say(ok ? "SAVED" : "SAVE", ok ? "" : "FAILED");
}

static void program_step(int32_t d)
{
    int32_t p = (int32_t)s7_current_program() + d;
    p = p < 0 ? 0 : p > 31 ? 31 : p;
    ev_push(0xC0u | set.s7_channel, (uint32_t)p, 0);
    ui.redraw = 1;
}

/* the transport, any page: PLAY plays from the top or stops, SEL + PLAY continues; REC (released without a track
 * key) arms recording, or punches out a take that runs. Armed, as the MMT-8: on the part's lowest empty track,
 * unless one was chosen (REC + its key); a part with all eight recorded, none (choose one) */
static void transport_button(uint32_t k, uint32_t btn)
{
    const char *say = 0;
    uint32_t f = plat_lock();
    if (k == B_PLAY) {
        if (sqp.state != SQP_STOPPED || sqp.aux) {
            sqp_stop();           /* (a part queued goes; a drum pattern queued too) */
            hrp.next = 0xFFu;
        }
        else if (ui.page == PG_DRUM) {      /* the drums alone (SEL: on from their beat); STEP EDIT left */
            if (dr.fn == DF_STEP)
                dr.fn = DF_PLAY;
            sqp_aux_play((int)(btn >> B_SEL & 1u));
        }
        else if (btn >> B_SEL & 1u)
            sqp_continue();
        else
            sqp_play();
    } else if (k == B_REC && ui.page == PG_DRUM) {
        dr_rec_arm();
    } else if (k == B_REC) {
        if (sqp.take_state == SQP_TAKE_RUNNING) {
            sqp_punch();
        } else if (sqp.rec_armed) {
            sqp.rec_armed = 0;
        } else if (sqp.song_mode) {
            say = "RECORD A PART";        /* (the MMT-8 records parts; a song plays them) */
        } else {
            uint32_t used = sq_part_used(sqp.part), t = 0;
            if (!ui.rec_manual) {
                while (t < SQ_TRACKS && (used >> t & 1u))
                    t++;
                if (t < SQ_TRACKS)
                    sqp.rec_track = (uint8_t)t;
            }
            if (ui.rec_manual && ui.rec_none)
                say = "NO TRACK CHOSEN";  /* (the MMT-8's RECORD stays dark) */
            else if (t < SQ_TRACKS)
                sqp.rec_armed = 1;
            else
                say = "NO EMPTY TRACK";
        }
    }
    plat_unlock(f);
    if (say)
        app_say(say, say[0] == 'R' ? "SEQ: PART MODE" : "REC + KEY: TRACK");
    ui.redraw = 1;
}

/* a track key on the sequencer's page: SEL held, its mute (and the song step's); REC held, the record track (the
 * armed one again: none, as the MMT-8's, until REC + a key chooses one) */
static void track_key(uint32_t t, uint32_t btn)
{
    uint32_t f;
    if (btn >> B_REC & 1u) {
        f = plat_lock();
        if (sqp.rec_armed && sqp.rec_track == t && sqp.take_state != SQP_TAKE_RUNNING) {
            sqp.rec_armed = 0;
            ui.rec_none = 1;
        } else {
            sqp.rec_track = (uint8_t)t;
            sqp.rec_armed = 1;
            ui.rec_none = 0;
        }
        plat_unlock(f);
        ui.rec_used = 1;
        ui.rec_manual = 1;
    } else {
        f = plat_lock();
        sqp.mask ^= (uint8_t)(1u << t);
        plat_unlock(f);
        if (sqp.song_mode && sqp.state == SQP_STOPPED && seq_song_step < sq_song_steps(sqp.song)) {
            uint8_t part, mask;
            sq_song_step(sqp.song, seq_song_step, &part, &mask);
            (void)sq_song_set(sqp.song, seq_song_step, part, sqp.mask, sq_scratch);
            sq_dirty = 1;
        }
    }
    ui.redraw = 1;
}

/* the sequencer's encoders */
/* SELECT on the SEQ page: the place, as the MMT-8's FF/RW. A part by beats (SEL: by four); a song by steps (stopped:
 * the step shown and edited, up to its END, and SEL + PLAY plays from its start), SEL by beats over them. Not while
 * recording, nor following MIDI clock (its song position sets the place) */
/* past a part's end into the part queued (sqp_locate): the rest of the turn dropped, SELECT not moving the place until
 * it has rested this long */
#define LOCATE_REST_MS 300u
static uint8_t locate_held;
static uint32_t locate_ms;

static void seq_locate(int32_t e, int sel)
{
    uint32_t f, n = sq_song_steps(sqp.song), was;
    int32_t moved;
    if (locate_held && plat_ms() - locate_ms < LOCATE_REST_MS) {
        locate_ms = plat_ms();    /* (still turning: held) */
        return;
    }
    locate_held = 0;
    if (sqp.song_mode && sqp.state == SQP_STOPPED && !sel) {
        int32_t st = (int32_t)seq_song_step + e;
        seq_song_step = (uint32_t)(st < 0 ? 0 : st > (int32_t)n ? (int32_t)n : st);
        f = plat_lock();
        sqp_to_step(seq_song_step);
        plat_unlock(f);
        return;
    }
    if (sqp.state == SQP_COUNTIN || sqp.take_state == SQP_TAKE_RUNNING || hrp_recording()) {
        app_say("RECORDING", "STOP FIRST");
        return;
    }
    if (sqp.clock_in) {
        app_say("CLOCK: MIDI", "IT SETS THE BEAT");
        return;
    }
    if (!sqp.song_mode && !sq.part[sqp.part].beats) {
        app_say("EMPTY PART", "NO BEATS YET");
        return;
    }
    f = plat_lock();
    if (sqp.song_mode) {
        (void)sqp_locate(sel ? 0 : e, sel ? e : 0);
    } else {
        was = sqp.part;
        moved = sqp_locate(0, e * (sel ? 4 : 1));
        if (moved)
            hrp_shift(moved);     /* (the drums' own loop: as far, so they stay with the part) */
        if (sqp.part != was) {    /* into the part queued: the scroll stops there */
            locate_held = 1;
            locate_ms = plat_ms();
        }
    }
    plat_unlock(f);
    if (sqp.song_mode && sqp.state == SQP_STOPPED)
        seq_song_step = sqp.step;
}

static void seq_turn(uint32_t enc, int32_t e, uint32_t btn)
{
    uint32_t f;
    if (enc == EN_PRESET && !sqp.song_mode && sqp.state != SQP_STOPPED && !sq.part[sqp.part].beats &&
        (sqp.take_state == SQP_TAKE_RUNNING || sqp.rec_armed)) {
        app_say("FIRST TAKE", "REC SETS LENGTH");   /* (an empty part's first take: open-ended until stopped) */
        return;
    }
    if (enc == EN_PRESET) {                  /* the part (queued while playing), or the song */
        int32_t v = (int32_t)(sqp.song_mode ? sqp.song : sqp.next_part != 0xFFu ? sqp.next_part : sqp.part) + e;
        v = v < 0 ? 0 : v > 99 ? 99 : v;
        f = plat_lock();
        if (sqp.song_mode)
            sqp_select_song((uint32_t)v);
        else
            sqp_select_part((uint32_t)v);
        plat_unlock(f);
        if (!sqp.song_mode) {
            seq_last_part = (uint8_t)v;
            ui.rec_manual = ui.rec_none = 0;   /* another part: its lowest empty track again */
        }
        seq_song_step = 0;
    } else if (enc == EN_K1) {               /* the tempo (a song keeps its own) */
        f = plat_lock();
        sqp_set_tempo((uint32_t)((int32_t)sqp.tempo + e));
        plat_unlock(f);
        if (sqp.song_mode) {
            sq.song[sqp.song].tempo = (uint8_t)sqp.tempo;
            sq_dirty = 1;
        }
    } else if (enc == EN_K4 && !sqp.song_mode) {   /* the drums' pattern with the part: none, 00..99 */
        dr_pattern_turn(e);
    } else if (enc == EN_K4) {               /* the song step's drum pattern: none, 00..99 */
        seq_step_drums(e, KN3 " ADDS A STEP");
    } else if (enc == EN_K2 && !sqp.rec_armed && sqp.take_state != SQP_TAKE_RUNNING) {
        /* (none armed: the record track is the one last recorded, not shown; its channel is what it plays on, so
         * turning it would move a track playing to another channel's sound) */
        if (sqp.song_mode)
            app_say("RECORD A PART", "SEQ: PART MODE");
        else
            app_say("NO TRACK ARMED", "REC, THEN " KN2);
        return;
    } else if (enc == EN_K2) {               /* the armed track's channel: UNCHANGED, 1..16 (MIDI ECHO's) */
        int32_t c = (int32_t)sq.part[sqp.part].chan[sqp.rec_track] + e;
        sq.part[sqp.part].chan[sqp.rec_track] = (uint8_t)(c < 0 ? 0 : c > 16 ? 16 : c);
        sq_dirty = 1;
    } else if (enc == EN_SELECT) {           /* the place (a song stopped: the step to edit too) */
        seq_locate(e, (int)(btn >> B_SEL & 1u));
    } else if (sqp.song_mode && sqp.state == SQP_STOPPED && enc == EN_K3) {       /* the step's part; past 99: END */
        uint32_t n = sq_song_steps(sqp.song);
        uint8_t part = 100, mask = sqp.mask;
        int32_t v;
        if (seq_song_step < n)
            sq_song_step(sqp.song, seq_song_step, &part, &mask);
        v = seq_song_step < n ? (int32_t)part + e : (int32_t)seq_last_part;   /* at the END: the last part, appended */
        v = v < 0 ? 0 : v > 100 ? 100 : v;
        if (sq_song_set(sqp.song, seq_song_step, v == 100 ? 0xFFu : (uint8_t)v, mask, sq_scratch) != 0)
            app_say("MEMORY FULL", "");
        sq_dirty = 1;
    }
    ui.redraw = 1;
}

/* what a key does (KEY_FM1, the FM-1's: all of it): the track buttons on the SEQ page with SEL or REC or a function
 * (tracks), the drum pads on the drum page, else the sampler. On the SMK-37 its keys (KEY_SMK) play the sampler and
 * only the drum page gives the middle 27 their part; its pads (KEY_PAD, pad p white key WHITE[p]) play the sampler
 * nowhere: on the SEQ page they are the MMT-8's track buttons with nothing held (the first eight; the ninth the
 * drums' mute by itself), on the drum page the HR-16's pads, and elsewhere they play the drums as a MIDI keyboard
 * would (the drum page's pads without its functions) */
enum { KEY_FM1, KEY_SMK, KEY_PAD };

/* key i's channel as an event's, a drum pad's with EV_DRUMS */
#define KEY_DRUMS 0x80u
static uint32_t key_ev(uint32_t i)
{
    return (ui.key_ch[i] & 0x0Fu) | (ui.key_ch[i] & KEY_DRUMS ? EV_DRUMS : 0u);
}

/* key i pressed (its note and channel kept in ui.key_note/key_ch [i]): as FM-1 key k (0 = F3; -1: none of the 27),
 * playing note at v */
static void key_down(uint32_t i, int32_t k, uint32_t note, uint32_t v, uint32_t btn, int tracks, uint32_t how)
{
    uint32_t ev = 0;
    ui.key_note[i] = 0xFFu;
    if (how == KEY_PAD && ui.page == PG_SEQ)
        tracks = 1;                          /* (the SMK-37's pads: the track buttons with nothing held) */
    if (how != KEY_SMK && tracks && k >= 0 && (key_track((uint32_t)k) >= 0 || !ed.fn || how == KEY_PAD)) {
        /* the eight track buttons (a function's: the other keys play, the other pads nothing) */
        if (key_track((uint32_t)k) >= 0 && ed.fn)
            ed_track((uint32_t)key_track((uint32_t)k));
        else if (key_track((uint32_t)k) >= 0)
            track_key((uint32_t)key_track((uint32_t)k), btn);
        else if ((uint32_t)k == WHITE[SQ_TRACKS] && !ed.fn &&
                 ((btn >> B_SEL & 1u) || (how == KEY_PAD && !(btn >> B_REC & 1u))))
            hrp.mute = (uint8_t)!hrp.mute;   /* the ninth: the drums with the parts (a pad: by itself) */
        ui.redraw = 1;
        return;
    }
    if (ui.page == PG_DRUM) {                /* the white keys: the pads; the black ones nothing */
        int32_t pad = k >= 0 ? key_pad((uint32_t)k) : -1;
        uint32_t f;
        if (pad < 0)
            return;
        if ((btn >> B_SEL & 1u) && hrp.rec) {   /* SEL + a pad, recording: its hits out as they come */
            f = plat_lock();
            hrp.erase |= (uint16_t)(1u << pad);
            plat_unlock(f);
            ui.key_note[i] = 0xFEu;
            ui.redraw = 1;
            return;
        }
        dr_pad_key((uint32_t)pad);
        note = hr_pad[pad].note;
        ui.key_ch[i] = (uint8_t)(set.dr_channel | KEY_DRUMS);
        ui.redraw = 1;
    } else if (how == KEY_PAD) {             /* the SMK-37's pads elsewhere: the drums */
        int32_t pad = key_pad((uint32_t)k);
        if (pad < 0)
            return;
        note = hr_pad[pad].note;
        ui.key_ch[i] = (uint8_t)(set.dr_channel | KEY_DRUMS);
    } else {
        ui.key_ch[i] = (uint8_t)s7_keys_channel();
        ev = s7_keys_ev();
    }
    ui.key_note[i] = (uint8_t)note;
    ev_push(key_ev(i) | ev | 0x90u, note, v ? v : 1u);
}

/* key i let go (k as key_down's) */
static void key_up(uint32_t i, int32_t k)
{
    if (ui.key_note[i] == 0xFEu) {
        uint32_t f = plat_lock();
        hrp.erase &= (uint16_t)~(1u << key_pad((uint32_t)k));
        plat_unlock(f);
    } else if (ui.key_note[i] != 0xFFu) {
        ev_push(key_ev(i) | 0x80u, ui.key_note[i], 64u);
    }
    ui.key_note[i] = 0xFFu;
}

#if PLAT_SMK37
#include "ui/panel_smk37.c"
#endif

static void input(void)
{
    uint32_t keys, btn = plat_buttons(), k, lit_keys, dim_keys = 0, lit_btn;
    int32_t e;
    int tracks = ui.page == PG_SEQ && (ed.fn || (btn & (1u << B_SEL | 1u << B_REC)));
    hrp.fill = (uint8_t)(ui.page == PG_DRUM && (btn >> B_OCTUP & 1u));   /* the HR-16's FILL, before the pads below */
#if PLAT_SMK37
    dr_lights_take();
    keys = smk_input(btn, tracks);           /* the keys, the pads, the wheels and the faders */
#else
    touch_poll();
    keys = touch_keys();
    dr_lights_take();
    for (k = 0; k < NKEYS; k++) {            /* key 0 is F3 (MIDI 53) */
        uint32_t bit = 1u << k;
        if ((keys & bit) && !(ui.keys & bit)) {
            uint32_t v = touch_vel(k);
            if (k >= TOP_KEY) {              /* the top keys: SENSED (the probe's) or FIXED */
                if (set.top_vel)
                    v = set.top_vel;
                top_seen = (uint8_t)v;
                if (ui.page == PG_TOPKEYS)
                    ui.redraw = 1;
            }
            key_down(k, (int32_t)k, (uint32_t)(53 + (int32_t)k + 12 * set.octave), v, btn, tracks, KEY_FM1);
        } else if (!(keys & bit) && (ui.keys & bit)) {
            key_up(k, (int32_t)k);
        }
    }
#endif
    for (k = 0; k < NB; k++) {
        uint32_t bit = 1u << k;
        if (k == B_REC && !(btn & bit) && (ui.btn & bit)) {   /* REC released */
            if (!ui.rec_used)
                transport_button(B_REC, btn);
            ui.rec_used = 0;
        }
        if (!(btn & bit) || (ui.btn & bit))
            continue;
        if ((k == B_OCTDN || k == B_OCTUP) && ui.page != PG_DRUM) {   /* (the pads have no octave: OCT+ is FILL) */
            int32_t o = set.octave + (k == B_OCTUP ? 1 : -1);
            if (o >= -2 && o <= 2) {
                set.octave = (int8_t)o;
                set_dirty = 1;
                ui.redraw = 1;
            }
        } else if (k == B_SAVE) {
            save_all();
        } else if (k == B_PLAY) {
            transport_button(k, btn);
        } else if (k == B_REC && ui.page == PG_SEQ && ed.fn) {   /* a function's page: REC does it */
            ed_rec(btn);
            ui.rec_used = 1;
            ui.redraw = 1;
        } else if (k == B_REC && ui.page == PG_DRUM && dr.fn) {
            dr_rec(btn);
            ui.rec_used = 1;
            ui.redraw = 1;
        } else if (k == B_REC && ui.page == PG_CLEAR) {
            slot_clear(ui.slot);
            ui.rec_used = 1;
            ui.redraw = 1;
        } else if (k == B_ARP) {             /* the drums (from a function of theirs: back to the pattern) */
            if (ui.page == PG_DRUM)
                dr.fn = DF_PLAY;
            ui.page = PG_DRUM;
            ui.redraw = 1;
        } else if (k == B_SEQ) {             /* the sequencer; again: PART or SONG (from a function: back to it) */
            if (ui.page != PG_SEQ || ed.fn) {
                ed.fn = F_PLAY;
            } else if (sqp.state == SQP_STOPPED) {
                uint32_t f = plat_lock();
                sqp.song_mode = (uint8_t)!sqp.song_mode;
                if (sqp.song_mode) {
                    seq_last_part = sqp.part;
                    sqp_select_song(sqp.song);
                } else {
                    sqp.mask = 0xFFu;
                    sqp_select_part(seq_last_part);
                }
                plat_unlock(f);
                seq_song_step = 0;
            }
            ui.page = PG_SEQ;
            ui.redraw = 1;
        } else if (k == B_EDIT) {            /* EDIT: the points, the loop, the tuning, the keys, CLEAR, round */
            ui.page = ui.page >= PG_POINTS && ui.page < PG_KEYS ? (uint8_t)(ui.page + 1u)
                      : ui.page == PG_KEYS                    ? (uint8_t)PG_CLEAR
                                                              : (uint8_t)PG_POINTS;
            ui.redraw = 1;
        } else if (k == B_ENV) {             /* ENV: the S700's OUT, then its velocity amounts */
            ui.page = ui.page == PG_OUT1 ? PG_OUT2 : PG_OUT1;
            ui.redraw = 1;
        } else if (k == B_LFO) {
            ui.page = PG_LFO;
            ui.redraw = 1;
        } else if (k == B_GLO) {             /* GLO: MIDI, again the MIX, the VOICES, the 2ND CORE, the TOP KEYS, round */
            ui.page = ui.page == PG_MIDI     ? PG_MIX
                      : ui.page == PG_MIX    ? PG_VOICES
                      : ui.page == PG_VOICES ? PG_CORE
                      : ui.page == PG_CORE   ? PG_TOPKEYS
                                             : PG_MIDI;
            ui.redraw = 1;
        } else if (k == B_HOME) {
            ui.page = PG_HOME;
            ui.redraw = 1;
#if SM87_FX
        } else if (k == B_FX) {              /* FX: the effect, again each slot's send, each pad's, round */
            ui.page = ui.page == PG_FX ? PG_FX_SLOTS : ui.page == PG_FX_SLOTS ? PG_FX_PADS : PG_FX;
            ui.redraw = 1;
#endif
        }
    }
    if (btn != ui.btn)
        ui.redraw = 1;
    for (k = 0; k < NE; k++) {
#if PLAT_SMK37
        if ((e = plat_enc((int)SMK_KNOB[k])) == 0)
            continue;
        if (k == EN_K5) {                    /* K1: MASTER */
            smk_master_turn(e);
            continue;
        }
#else
        if ((e = plat_enc((int)k)) == 0)
            continue;
#endif
        if (ui.page == PG_DRUM) {
            if (k == EN_ALGO) {              /* the HR-16's functions */
                uint32_t was = dr.fn;
                dr_algo(e);
                if (dr.fn != was && ann_on())
                    ann_say(dr.fn ? DF_TXT[dr.fn] : "PATTERN", 0, ANN_NOW);
            } else {
                dr_turn(k, e, btn);
            }
            ui.redraw = 1;
        } else if (ui.page == PG_SEQ) {
            if (k == EN_ALGO) {              /* the MMT-8's functions */
                uint32_t was = ed.fn;
                ed_algo(e);
                if (ed.fn != was && ann_on())
                    ann_say(ed.fn ? F_TXT[ed.fn] : sqp.song_mode ? "SONG" : "PART", 0, ANN_NOW);
            } else if (ed.fn && k != EN_PRESET) {
                ed_turn(k, e, btn);
            } else {
                seq_turn(k, e, btn);
                if (ed.fn)
                    ed_load();               /* another part (or song) */
            }
            ui.redraw = 1;
        } else if (k == EN_PRESET) {
            program_step(e);
        } else if (ui.page == PG_MIDI) {
            midi_turn(k, e);
            ui.redraw = 1;
        } else if (ui.page == PG_MIX && k != EN_SELECT) {   /* (SELECT: the slot, as on the sampler's pages) */
            mix_turn(k, e, &ui.slot);
            ui.redraw = 1;
        } else if (ui.page == PG_VOICES && k != EN_SELECT) {
            voices_turn(k, e);
            ui.redraw = 1;
        } else if (ui.page == PG_CORE && k != EN_SELECT) {
            core_turn(k, e);
            ui.redraw = 1;
        } else if (ui.page == PG_TOPKEYS && k != EN_SELECT) {
            topkeys_turn(k, e);
            ui.redraw = 1;
#if SM87_FX
        } else if (ui.page == PG_FX && k != EN_SELECT) {
            fx_turn(k, e);
            ui.redraw = 1;
        } else if (ui.page == PG_FX_SLOTS || ui.page == PG_FX_PADS) {   /* (SELECT too: the slot, the pad) */
            fx_sends_turn(ui.page, k, e, &ui.slot);
            ui.redraw = 1;
#endif
        } else if (k == EN_SELECT) {         /* SELECT: the slot the sampler's pages edit */
            int32_t sl = (int32_t)ui.slot + e;
            ui.slot = (uint8_t)(sl < 0 ? 0 : sl > 15 ? 15 : sl);
            ui.redraw = 1;
        } else if (IS_K1_4(k) && ui.page != PG_HOME &&
                   page_s700_turn(ui.page, ui.slot, s7_current_program(), k - EN_K1, e)) {
            ui.redraw = 1;
        }
    }
    ui.keys = keys;
    ui.btn = btn;
    /* the lights: the held, SAVE while something is not saved, the transport, the page's button */
    lit_btn = btn | (unsaved() ? 1u << B_SAVE : 0u) | (sqp.rec_armed || hrp.rec ? 1u << B_REC : 0u);
    lit_btn |= ui.page == PG_SEQ                                                                    ? 1u << B_SEQ
               : ui.page == PG_DRUM                                                                 ? 1u << B_ARP
               : ui.page == PG_MIDI || ui.page == PG_MIX || ui.page == PG_VOICES || ui.page == PG_CORE ||
                         ui.page == PG_TOPKEYS
                     ? 1u << B_GLO
                     : 0u;
    lit_btn |= IS_FX_PAGE(ui.page) ? 1u << B_FX : 0u;
    if (sqp.state != SQP_STOPPED || sqp.aux)
        lit_btn |= LED_PLAY_GREEN;
    lit_keys = keys;
    if (tracks || (PLAT_SMK37 && ui.page == PG_SEQ)) {   /* (the SMK-37's pads: the track buttons there always) */
        lit_keys = ed.fn ? keys & ~track_key_bits() : 0u;
        seq_track_lights(&lit_keys, &dim_keys);
        if (!ed.fn && (btn >> B_SEL & 1u) && !hrp.mute)
            lit_keys |= 1u << WHITE[SQ_TRACKS];   /* the ninth: the drums on */
#if PLAT_SMK37
        if (!ed.fn && hrp.mute)              /* (its pad: lit with the drums on, dim muted) */
            dim_keys |= 1u << WHITE[SQ_TRACKS];
        else if (!ed.fn)
            lit_keys |= 1u << WHITE[SQ_TRACKS];
#endif
    } else if (ui.page == PG_DRUM) {
        dr_key_lights(&lit_keys, &dim_keys);
#if PLAT_SMK37
    } else {                                 /* the SMK-37's pads elsewhere: the drums, as they sound */
        smk_drum_lights(&lit_keys, &dim_keys);
#endif
    }
    plat_play_red(sqp.state == SQP_COUNTIN || sqp.take_state == SQP_TAKE_RUNNING || hrp_recording());
#if PLAT_SMK37
    smk_pad_lights(lit_keys, dim_keys);      /* (no key lights: the pads show the white keys') */
#endif
    plat_lights(lit_btn, lit_keys, 0, dim_keys, 1);
}

void app_input_only(void) { input(); }

static void say_slot(const char *a, const char *b, uint32_t slot)
{
    char t[LCD_ROWBUF] = "", n[4];
    str_cat(t, b);
    fmt_uint(n, slot + 1u, 2, '0');
    str_cat(t, n);
    app_say(a, t);
}

/* a sample dump cut short: "DUMP CUT SHORT" / "S10 21000/28752", the words that came of those it should have brought;
 * longer than a message, as it means sending it again */
static void say_cut(uint32_t slot)
{
    char t[LCD_ROWBUF] = "S", n[8];
    fmt_uint(n, slot + 1u, 2, '0');
    str_cat(t, n);
    str_cat(t, " ");
    fmt_uint(n, cut_got[slot], 0, ' ');
    str_cat(t, n);
    str_cat(t, "/");
    fmt_uint(n, cut_want[slot], 0, ' ');
    str_cat(t, n);
    app_say("DUMP CUT SHORT", t);
    ui.msg_until = plat_ms() + 4000u;
}

/* the page under the panel: what the sampler holds */
static void draw_status(void)
{
    char t[32];
    uint32_t i, used = 0, fr = s7mem_free_sectors();
    for (i = 0; i < S7_SLOTS; i++)
        used += (uint32_t)s7mem_has_sample(i);
    cv_begin(240, STATUS_H, C_BLACK);
    cv_text(8, 4, &FONT_XS, "SAMPLES", C_GRAY);
    fmt_uint(t, used, 0, ' ');
    str_cat(t, "/16");
    cv_text(70, 4, &FONT_XS, t, C_HI);
    cv_text(120, 4, &FONT_XS, "FREE", C_GRAY);
    fmt_uint(t, fr * 4u, 0, ' ');
    str_cat(t, "K");
    cv_text(160, 4, &FONT_XS, t, C_HI);
    cv_text(8, 22, &FONT_XS, "MIDI", C_GRAY);
    s7_chan_text(t);
    cv_text(70, 22, &FONT_XS, t, C_HI);
    cv_text(120, 22, &FONT_XS, "CPU", C_GRAY);
    {   /* the load now / the peak of the last seconds */
        char p[12];
        fmt_uint(t, plat_cpu_pct(), 0, ' ');
        str_cat(t, "/");
        fmt_uint(p, cpu_peak_held(), 0, ' ');
        str_cat(t, p);
        str_cat(t, "%");
    }
    cv_text(160, 22, &FONT_XS, t, C_HI);
    /* what the sampler's pages edit: the slot (SELECT), its sample, the program (PRESET) */
    cv_text(8, 40, &FONT_XS, "SLOT", C_GRAY);
    fmt_uint(t, ui.slot + 1u, 2, '0');
    cv_text(70, 40, &FONT_XS, t, C_HI);
    cv_text(120, 40, &FONT_XS, "PROGRAM", C_GRAY);
    fmt_uint(t, s7_current_program() + 1u, 2, '0');
    cv_text(190, 40, &FONT_XS, t, C_HI);
    {
        const char *nm = s7mem_name(ui.slot) ? s7mem_name(ui.slot) : s7mem_has_sample(ui.slot) ? "SAMPLE" : "TEST TONE";
        for (i = 0; nm[i] && i < 28u; i++)  /* (a built-in sample's name: its file's) */
            t[i] = nm[i];
        t[i] = 0;
    }
    cv_text(8, 58, &FONT_XS, t, C_HI);
    if (!s7_slot_in_program(&s7_slot[ui.slot], s7_current_program()))
        cv_text(190, 58, &FONT_XS, "OUT", C_GRAY);
    cv_blit(0, LCD_Y + LCD_H + 10);
}

/* the 16 channel lights, between the LCD and the strip: two over each track (channels 1 and 2 over track 1 .. 15 and
 * 16 over track 8; on the drum page over the first eight pads), each flashing as a message on its channel comes in
 * (MIDI in, the keys) or is played (the sequencer, the drums, MIDI ECHO). Drawn when one changes */
#define CH_FLASH_MS 100u
#define CH_LIGHTS_Y (LCD_Y + LCD_H + 2)
static uint16_t ch_shown;         /* the channels lit on the screen */

static void ch_lights(uint32_t now, int redraw)
{
    static uint32_t until[16];
    uint32_t f = plat_lock(), seen = ch_seen, lit = 0, i;
    ch_seen = 0;
    plat_unlock(f);
    for (i = 0; i < 16u; i++) {
        if (seen >> i & 1u)
            until[i] = now + CH_FLASH_MS;
        if ((int32_t)(until[i] - now) > 0)
            lit |= 1u << i;
    }
    if (lit == ch_shown && !redraw)
        return;
    ch_shown = (uint16_t)lit;
    cv_begin(240, 8, C_BLACK);
    for (i = 0; i < 16u; i++) {   /* round, 5 pixels: over a track's box (6 + 29 a track, 26 wide) a quarter in */
        int32_t x = 6 + (int32_t)(i / 2u) * 29 + (i & 1u ? 17 : 4);
        uint16_t c = lit >> i & 1u ? RGB(240, 60, 40) : RGB(64, 44, 44);
        cv_rect(x + 1, 2, 3, 5, c);
        cv_rect(x, 3, 5, 3, c);
    }
    cv_blit(0, CH_LIGHTS_Y);
}

static void page_home(void)
{
    char t[LCD_ROWBUF], n[8];
    uint32_t prog = s7_current_program(), i, nslots = 0;
    for (i = 0; i < S7_SLOTS; i++)
        nslots += (uint32_t)s7_slot_in_program(&s7_slot[i], prog);
    t[0] = 0;
    str_cat(t, "PROGRAM ");
    fmt_uint(n, prog + 1u, 2, '0');
    str_cat(t, n);
    str_cat(t, " OCT");
    fmt_signed(n, set.octave, 2);
    str_cat(t, n);
    lcd_row(0, t);
    t[0] = 0;
    str_cat(t, "SMP ");
    fmt_uint(n, nslots, 2, '0');
    str_cat(t, n);
    str_cat(t, "  VOICES ");
    fmt_uint(n, s7_voices_active(), 1, ' ');
    str_cat(t, n);
    lcd_row(1, t);
}

void app_ui_init(void)
{
#if PLAT_SMK37
    smk_start();
#else
    touch_on(1);
#endif
    topkeys_apply();
    lcd_fill(0, 0, 240, 240, C_BLACK);
    lcd_clear();
    ui.redraw = 1;
}

/* a transfer's progress on a row: "BYTES 41256  86%", the share once the whole is known */
static void progress_row(char *t, const char *unit, uint32_t n, uint32_t whole)
{
    char k[8];
    t[0] = 0;
    str_cat(t, unit);
    fmt_uint(k, n, 5, ' ');
    str_cat(t, k);
    if (whole) {
        fmt_uint(k, n >= whole ? 100u : n * 100u / whole, 4, ' ');
        str_cat(t, k);
        str_cat(t, "%");
    }
}

void app_frame(void)
{
    static uint32_t last_status, last_panel;
    const sds_dump_t *sd;
    uint32_t now = plat_ms();
    int32_t cursor = -1;
    hrp.step = (uint8_t)(ui.page == PG_DRUM && dr.fn == DF_STEP);   /* (the pads go to its place) */
    input();
    {   /* a song stopped (PLAY, or its end): the step shown is where it stopped, and SEL + PLAY goes on from there */
        static uint8_t song_ran;
        if (song_ran && sqp.state == SQP_STOPPED && sqp.song_mode)
            seq_song_step = sqp.step;
        song_ran = (uint8_t)(sqp.state != SQP_STOPPED && sqp.song_mode);
    }
    s700_midi_service();
    md_service();
    take_service();
    hr_service();
    sd = sds_rx_dump();           /* (once: the USB interrupt may finish it meanwhile) */
    if (mdrx.st == MD_RX_DATA || hdrx.st == MD_RX_DATA || mdtx.on) {   /* an MMT-8 or HR-16 dump in or out */
        char t[LCD_ROWBUF];
        if (mdtx.on) {
            lcd_row(0, mdtx.busy);
            progress_row(t, "BYTES ", mdtx.k * 7u / 8u, mdtx.n);
        } else if (mdrx.st == MD_RX_DATA) {   /* (its whole known once its header has come) */
            uint32_t got = mdrx.n;
            lcd_row(0, "MMT-8 DUMP IN");
            progress_row(t, "BYTES ", got, md_want(mdrx.buf, got));
        } else {
            uint32_t got = hdrx.n;
            lcd_row(0, "HR-16 DUMP IN");
            progress_row(t, "BYTES ", got, hd_want(hdrx.buf, got));
        }
        lcd_row(1, t);
    } else if (sd || tx.on) {   /* a sample dump in or out: its slot, its words so far */
        const sds_dump_t *d = sd;
        char t[LCD_ROWBUF] = "", k[4];
        str_cat(t, d ? "DUMP IN  SLOT " : "DUMP OUT SLOT ");
        fmt_uint(k, (d ? d->slot : tx.slot) + 1u, 2, '0');
        str_cat(t, k);
        lcd_row(0, t);
        if (d)
            progress_row(t, "WORDS ", d->words, d->total);
        else
            progress_row(t, "WORDS ", tx.next * SDS_WORDS_PER_BLOCK < tx.t.n ? tx.next * SDS_WORDS_PER_BLOCK : tx.t.n,
                         tx.t.n);
        lcd_row(1, t);
    } else if (now < ui.msg_until) {
        lcd_row(0, ui.msg[0]);
        lcd_row(1, ui.msg[1]);
    } else if (ui.page == PG_SEQ) {
        seq_draw(ui.btn >> B_SEL & 1u);
        cursor = ed_cursor_row();
    } else if (ui.page == PG_DRUM) {
        dr_draw((int)(ui.btn >> B_SEL & 1u));
    } else if (ui.page == PG_MIDI) {
        page_midi();
    } else if (ui.page == PG_MIX) {
        page_mix(ui.slot);
    } else if (ui.page == PG_VOICES) {
        page_voices();
    } else if (ui.page == PG_CORE) {
        page_core();
    } else if (ui.page == PG_TOPKEYS) {
        page_topkeys();
#if SM87_FX
    } else if (ui.page == PG_FX) {
        page_fx();
    } else if (ui.page == PG_FX_SLOTS) {
        page_fx_slots(ui.slot);
    } else if (ui.page == PG_FX_PADS) {
        page_fx_pads(fx_pad);
#endif
    } else if (ui.page == PG_HOME) {
        page_home();
    } else if (ui.page == PG_CLEAR) {
        page_clear(ui.slot);
    } else {
        page_s700_draw(ui.page, ui.slot, s7_current_program());
    }
    lcd_cursor(cursor, ed.cur);
    lcd_draw(ui.redraw);
    if (ui.redraw || now - last_status >= (ui.page == PG_DRUM ? 50u : 250u)) {   /* (the pads light as they sound) */
        int panel = ui.redraw || now - last_panel >= 250u;   /* (under the strip: four times a second) */
        last_status = now;
        if (panel)
            last_panel = now;
        if (ui.page == PG_SEQ) {
            seq_status();
            seq_panel();          /* (under it: the part playing and the next) */
        } else if (ui.page == PG_DRUM) {
            dr_status();
            if (panel)
                dr_panel();       /* (the pattern playing and the next) */
        } else {
            draw_status();
            panel_off();
        }
    }
    ch_lights(now, ui.redraw);
    ui.redraw = 0;
    ann_tick(now);
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "program"))
        *got = (int)s7_current_program() + 1;
    else if (!strcmp(what, "voices"))
        *got = (int)s7_voices_active();
    else if (!strcmp(what, "poly"))         /* the voices a note may take (the GLO page's VOICES) */
        *got = (int)s7_poly_now();
    else if (!strcmp(what, "drpoly"))       /* the drums' (VOICES' K2) */
        *got = (int)hr_voices_now();
    else if (!strcmp(what, "cpu2"))         /* the second core takes the odd voices */
        *got = plat_cpu2_on();
    else if (!strcmp(what, "cpu2off"))      /* 2ND CORE OFF, as kept */
        *got = (int)set.cpu2_off;
    else if (!strcmp(what, "topvel"))       /* TOP KEYS: 0 SENSED, else FIXED's velocity, as kept */
        *got = (int)set.top_vel;
    else if (!strcmp(what, "velcurve"))     /* the SMK-37's VELOCITY: 0 FACTORY .. 3 FIXED */
        *got = (int)set.vel_curve;
    else if (!strcmp(what, "s7bus"))        /* the SMK-37's sampler bus (its first fader), 0..99 */
        *got = 99 - (int)set.s7_cut;
#if PLAT_SMK37
    else if (!strncmp(what, "padrgb", 6))   /* padrgbN: pad N's light (0..15), 0xRRGGBB as written */
        *got = (int)smk_pad_shown[atoi(what + 6) & 15];
    else if (!strcmp(what, "masterq"))      /* MASTER, 0..4096 (its fader's) */
        *got = (int)plat_master();
#endif
    else if (!strcmp(what, "topseen"))      /* the velocity the last top key played at */
        *got = (int)top_seen;
    else if (!strncmp(what, "mixlev", 6))   /* mixlevN: slot N's level in the mix */
        *got = set.mix_level[(atoi(what + 6) - 1) & 15];
    else if (!strncmp(what, "mixpan", 6))   /* mixpanN: its pan, -50..50 */
        *got = set.mix_pan[(atoi(what + 6) - 1) & 15];
    else if (!strcmp(what, "drumlev"))      /* the drums' bus */
        *got = set.drum_level;
    else if (!strcmp(what, "s7mode"))       /* the sampler's MIDI mode: 0 OMNI OFF, 1 OMNI ON, 2 MULTI */
        *got = set.s7_mode;
    else if (!strcmp(what, "s7ch"))         /* its basic channel, 1..16 */
        *got = set.s7_channel + 1;
    else if (!strcmp(what, "bendrange"))
        *got = set.bend_range;
    else if (!strcmp(what, "multibase"))    /* MULTI: the program channel 1 plays, 1..32 */
        *got = set.multi_base + 1;
    else if (!strcmp(what, "keych"))        /* the channel the keys play it on, 1..16 */
        *got = (int)s7_keys_channel() + 1;
    else if (!strncmp(what, "progof", 6))   /* progofN: the program channel N plays, 1..32 */
        *got = (int)s7_program_of((uint32_t)atoi(what + 6) - 1u) + 1;
    else if (!strcmp(what, "drbeat"))       /* the drums' own loop: the beat it is at (from 1) */
        *got = hrp.tick / SQ_PPQN + 1;
    else if (!strcmp(what, "seqstep"))      /* the song's step playing, or to go on from (from 1) */
        *got = sqp.step + 1;
    else if (!strcmp(what, "drpat"))        /* the drums: their own pattern, -1 none (--) */
        *got = hrp.pattern >= SQ_PATTERNS ? -1 : hrp.pattern;
    else if (!strcmp(what, "dumpcut"))      /* sample dumps cut short on the way (DUMP CUT SHORT) */
        *got = (int)dump_cuts;
#if SM87_FX
    else if (!strcmp(what, "fxprog"))       /* the effect's program, 1..63 (the one coming in, in a change) */
        *got = (int)fx_program_now() + 1;
    else if (!strcmp(what, "fxret"))
        *got = set.fx_ret;
    else if (!strcmp(what, "fxch"))         /* its program changes' channel, 0 none */
        *got = set.fx_ch;
    else if (!strcmp(what, "fxon"))
        *got = set.fx_on;
    else if (!strncmp(what, "fxsend", 6))   /* fxsendN: slot N's send */
        *got = set.mix_send[(atoi(what + 6) - 1) & 15];
    else if (!strncmp(what, "padsend", 7))  /* padsendN: pad N's (the global set-up's) */
        *got = hr_std[(atoi(what + 7) - 1) & 15].send;
#endif
    else if (!strcmp(what, "lcdcur"))       /* the LCD's cursor as last drawn: 1 shown, 0 not (or none) */
        *got = lcd_blink;
    else if (!strcmp(what, "chlights"))     /* the channel lights lit: bit 0 channel 1 */
        *got = ch_shown;
    else if (!strcmp(what, "recfilter"))    /* MIDI FILTER: what a take records besides notes (SQP_REC_*) */
        *got = sqp.rec_filter;
    else if (!strcmp(what, "recch"))        /* and its channel: 0 all */
        *got = sqp.rec_ch;
    else if (!strcmp(what, "loop"))         /* LOOP: 0 off, 1 parts, 2 all */
        *got = set.loop;
    else if (!strcmp(what, "loopsong"))     /* a song goes round */
        *got = sqp.loop_song;
    else if (!strcmp(what, "looppart"))     /* a part goes round */
        *got = sqp.loop_part;
    else if (!strcmp(what, "countin"))      /* the count-in's beats */
        *got = sqp.countin_beats;
    else if (!strcmp(what, "clickgrid"))    /* the click's value, clocks (96: a beat) */
        *got = sqp.click_grid;
    else if (!strcmp(what, "clickwhen"))    /* 1 recording, 2 playing, 3 both, 0 never */
        *got = sqp.click_rec | sqp.click_play << 1;
    else if (!strcmp(what, "clicks"))       /* clicks so far */
        *got = (int)click_count;
    else if (!strcmp(what, "drprog"))       /* program change chooses the drums' pattern: 1 on */
        *got = set.dr_prog;
    else if (!strcmp(what, "drnext"))       /* the one queued (-1 none; 100: none, --, queued) */
        *got = hrp.next == 0xFFu ? -1 : hrp.next;
    else if (!strcmp(what, "drplaying"))    /* the pattern sounding (a song step's), -1 none */
        *got = hrp.playing == 0xFFu ? -1 : hrp.playing;
    else if (!strcmp(what, "drhits"))       /* the hits in their pattern */
        *got = (int)hr_hits(hrp.pattern);
    else if (!strncmp(what, "drhit", 5) && what[5] >= '0' && what[5] <= '9')   /* drhitN: their pattern's hit N's
                                                                                 * clock (from 1; -1 none) */
        *got = hr_hit_at(hrp.pattern, (uint32_t)atoi(what + 5) - 1u)
                   ? (int)hr_hit_tick(hr_hit_at(hrp.pattern, (uint32_t)atoi(what + 5) - 1u))
                   : -1;
    else if (!strncmp(what, "drhvel", 6))   /* drhvelN: their pattern's hit N's velocity (from 1; -1 none) */
        *got = hr_hit_at(hrp.pattern, (uint32_t)atoi(what + 6) - 1u)
                   ? hr_hit_at(hrp.pattern, (uint32_t)atoi(what + 6) - 1u)[3]
                   : -1;
    else if (!strncmp(what, "drhpad", 6))   /* drhpadN: its pad (from 1; -1 none) */
        *got = hr_hit_at(hrp.pattern, (uint32_t)atoi(what + 6) - 1u)
                   ? hr_hit_at(hrp.pattern, (uint32_t)atoi(what + 6) - 1u)[2] + 1
                   : -1;
    else if (!strncmp(what, "drbeats", 7) && what[7])   /* drbeatsN: pattern N's length */
        *got = (int)hr_beats((uint32_t)atoi(what + 7) % SQ_PATTERNS);
    else if (!strcmp(what, "hr16hdr"))      /* an HR-16's dump header kept */
        *got = hd_has_header();
    else if (!strncmp(what, "drhits", 6))   /* drhitsN: pattern N's */
        *got = (int)hr_hits((uint32_t)atoi(what + 6) % SQ_PATTERNS);
    else if (!strcmp(what, "drbeats"))
        *got = (int)hr_beats(hrp.pattern);
    else if (!strcmp(what, "drrec"))        /* recording armed */
        *got = hrp.rec;
    else if (!strcmp(what, "drrecording"))  /* hits going in now */
        *got = hrp_recording();
    else if (!strcmp(what, "drvoices"))
        *got = (int)hr_voices_active();
    else if (!strcmp(what, "drmute"))
        *got = hrp.mute;
    else if (!strcmp(what, "drch"))         /* the drums' channel, 1..16 */
        *got = set.dr_channel + 1;
    else if (!strcmp(what, "drquant"))      /* HR_GRID's index */
        *got = hrp.quant;
    else if (!strcmp(what, "drswing"))
        *got = hrp.swing;
    else if (!strcmp(what, "drfn"))         /* the drums' function shown: 0 none, 1 STEP EDIT .. 8 MIDI DUMP */
        *got = dr.fn;
    else if (!strcmp(what, "drpad"))        /* the pad a function has (from 1; 17: the whole pattern) */
        *got = dr.pad + 1;
    else if (!strcmp(what, "drfill"))       /* FILL held */
        *got = hrp.fill;
    else if (!strcmp(what, "droff"))        /* OFFSET: its clocks */
        *got = dr.off;
    else if (!strcmp(what, "drstep"))       /* STEP EDIT: the place, clocks */
        *got = dr.st;
    else if (!strncmp(what, "drstep", 6)) { /* drstepn: its hits; drstepi: the one shown (from 1); drsteppad,
                                             * drstepvel: its pad (from 1), velocity (0: none) */
        uint32_t nh;
        const uint8_t *h = dr_step_hit(&nh);
        if (!strcmp(what, "drstepn"))
            *got = (int)nh;
        else if (!strcmp(what, "drstepi"))
            *got = h ? dr.hi + 1 : 0;
        else if (!strcmp(what, "drsteppad"))
            *got = h ? h[2] + 1 : 0;
        else if (!strcmp(what, "drstepvel"))
            *got = h ? h[3] : 0;
        else
            return 0;
    }
    else if (!strcmp(what, "aux"))          /* the drums running alone */
        *got = sqp.aux;
    else if (!strcmp(what, "kit"))          /* the kit's sounds built in */
        *got = (int)hr_kit_sounds();
    else if (!strncmp(what, "padsnd", 6))   /* padsndN: pad N's sound (-1 none) */
        *got = hr_pad[(atoi(what + 6) - 1) & 15].sound == HR_NO_SOUND ? -1 : hr_pad[(atoi(what + 6) - 1) & 15].sound;
    else if (!strncmp(what, "padnote", 7))
        *got = hr_pad[(atoi(what + 7) - 1) & 15].note;
    else if (!strncmp(what, "padtune", 7))
        *got = hr_pad[(atoi(what + 7) - 1) & 15].tune;
    else if (!strncmp(what, "padfine", 7))
        *got = hr_pad[(atoi(what + 7) - 1) & 15].fine;
    else if (!strncmp(what, "padhr16", 7))  /* padhr16N: the HR-16 sound pad N came as (-1 none) */
        *got = (int)hr_pad[(atoi(what + 7) - 1) & 15].hr16 - 1;
    else if (!strcmp(what, "drmanual"))
        *got = set.dr_manual;
    else if (!strncmp(what, "padlevel", 8))
        *got = hr_pad[(atoi(what + 8) - 1) & 15].level;
    else if (!strncmp(what, "padpan", 6))
        *got = hr_pad[(atoi(what + 6) - 1) & 15].pan;
    else if (!strncmp(what, "stdsnd", 6))   /* stdsndN: pad N's sound in the global set-up (-1 none) */
        *got = hr_std[(atoi(what + 6) - 1) & 15].sound == HR_NO_SOUND ? -1 : hr_std[(atoi(what + 6) - 1) & 15].sound;
    else if (!strcmp(what, "drsndp"))       /* the pattern the pads have the sounds of (-1 none) */
        *got = hr_snd.p >= SQ_PATTERNS ? -1 : hr_snd.p;
    else if (!strcmp(what, "drown"))        /* they are its own */
        *got = hr_snd.own;
    else if (!strcmp(what, "dredited"))     /* its own edited, not stored */
        *got = hr_snd.edited;
    else if (!strncmp(what, "patown", 6))   /* patownN: pattern N keeps its own sounds */
        *got = hr_sounds_own((uint32_t)atoi(what + 6) % SQ_PATTERNS);
    else if (!strncmp(what, "stepdr", 6))   /* stepdrN: the song's step N's drum pattern (-1 none) */
        *got = sq_song_drums(sqp.song, (uint32_t)atoi(what + 6) - 1u) == SQ_NO_DRUMS
                   ? -1
                   : (int)sq_song_drums(sqp.song, (uint32_t)atoi(what + 6) - 1u);
    else if (!strcmp(what, "octave"))
        *got = set.octave;
    else if (!strcmp(what, "free"))
        *got = (int)s7mem_free_sectors();
    else if (!strncmp(what, "words", 5))    /* wordsN: slot N's words (1..16), 0 for the test tone */
        *got = s7mem_has_sample((uint32_t)atoi(what + 5) - 1u) ? (int)s7_slot[(atoi(what + 5) - 1) % 16].words : 0;
    else if (!strncmp(what, "end", 3))      /* endN: slot N's END + 1 */
        *got = (int)s7_word(s7_slot[(atoi(what + 3) - 1) % 16].p, S7_P_SEND);
    else if (!strncmp(what, "mode", 4))     /* modeN: slot N's scan mode */
        *got = s7_slot[(atoi(what + 4) - 1) % 16].p[S7_P_RPMODE];
    else if (!strncmp(what, "root", 4))     /* rootN */
        *got = s7_slot[(atoi(what + 4) - 1) % 16].p[S7_P_RECNP];
    else if (!strncmp(what, "filter", 6))   /* filterN */
        *got = s7_slot[(atoi(what + 6) - 1) % 16].p[S7_P_FLTFRQ];
    else if (!strncmp(what, "keyh", 4))     /* keyhN: slot N's high key in the program */
        *got = s7_slot[(atoi(what + 4) - 1) % 16].p[S7_P_KEYH(s7_current_program())];
    else if (!strncmp(what, "keyl", 4))     /* keylN: its low key */
        *got = s7_slot[(atoi(what + 4) - 1) % 16].p[S7_P_KEYL(s7_current_program())];
    else if (!strncmp(what, "inprog", 6))   /* inprogN: slot N plays in the program */
        *got = s7_slot_in_program(&s7_slot[(atoi(what + 6) - 1) % 16], s7_current_program());
    else if (!strcmp(what, "page"))
        *got = ui.page;
    else if (!strcmp(what, "slot"))
        *got = ui.slot + 1;
    else if (!strncmp(what, "rom", 3))      /* romN: slot N plays a built-in sample */
        *got = s7mem_is_rom((uint32_t)atoi(what + 3) - 1u);
    else if (!strcmp(what, "unsaved"))
        *got = unsaved();
    else if (!strcmp(what, "seq"))          /* the transport: 0 stopped, 1 count-in, 2 playing */
        *got = sqp.state;
    else if (!strcmp(what, "part"))
        *got = sqp.part;
    else if (!strcmp(what, "beat"))
        *got = (int)sqp_beat();
    else if (!strcmp(what, "beats"))        /* the part's length */
        *got = sq.part[sqp.part].beats;
    else if (!strcmp(what, "tracks"))       /* the part's tracks with data, a bit each */
        *got = (int)sq_part_used(sqp.part);
    else if (!strcmp(what, "mask"))
        *got = sqp.mask;
    else if (!strcmp(what, "armed"))
        *got = sqp.rec_armed;
    else if (!strcmp(what, "rectrack"))
        *got = sqp.rec_track + 1;
    else if (!strcmp(what, "take"))
        *got = sqp.take_state;
    else if (!strcmp(what, "tempo"))
        *got = sqp.tempo;
    else if (!strcmp(what, "steps"))
        *got = (int)sq_song_steps(sqp.song);
    else if (!strcmp(what, "songmode"))
        *got = sqp.song_mode;
    else if (!strcmp(what, "nextpart"))     /* the part queued for the end of the one playing, -1 none */
        *got = sqp.next_part == 0xFFu ? -1 : (int)sqp.next_part;
    else if (!strcmp(what, "fn"))           /* the MMT-8 function shown (ALGO): 0 none, 1 LENGTH .. 9 EDIT */
        *got = ed.fn;
    else if (!strcmp(what, "sel"))          /* the tracks it takes, a bit each */
        *got = ed.sel;
    else if (!strcmp(what, "evi"))          /* EDIT: the event shown (from 1; past the last: the count + 1) */
        *got = ed.ev + 1;
    else if (!strcmp(what, "evn"))          /* EDIT: the track's events */
        *got = (int)sq_events(sqp.part, ed.trk);
    else if (!strncmp(what, "ev", 2) && strncmp(what, "events", 6) && sq_event(sqp.part, ed.trk, ed.ev)) {   /* evkey, evvel, evtick, evdur, evst */
        const uint8_t *e = sq_event(sqp.part, ed.trk, ed.ev);
        if (!strcmp(what, "evkey"))
            *got = e[3];
        else if (!strcmp(what, "evvel"))
            *got = e[4];
        else if (!strcmp(what, "evtick"))
            *got = (int)sq_ev_tick(e);
        else if (!strcmp(what, "evdur"))
            *got = sq_ev_len(e) == SQ_NOTE_LEN ? (int)sq_ev_dur(e) : -1;
        else if (!strcmp(what, "evst"))
            *got = e[2];
        else
            return 0;
    } else if (!strcmp(what, "clockin"))   /* the clock: 0 its own, 1 MIDI's */
        *got = sqp.clock_in;
    else if (!strcmp(what, "clockout"))
        *got = sqp.clock_out;
    else if (!strcmp(what, "exttempo"))     /* MIDI clock in's tempo */
        *got = sqp.ext_tempo;
    else if (!strcmp(what, "mmt8hdr"))      /* an MMT-8's dump header kept */
        *got = md_has_header();
    else if (!strncmp(what, "off", 3))    /* offN: track N's song offset (SONG QUANTIZE), clocks */
        *got = sq.offset[(atoi(what + 3) - 1) & 7];
    else if (!strcmp(what, "songstep"))     /* the step the song pages show (from 1) */
        *got = (int)seq_song_step + 1;
    else if (!strncmp(what, "chan", 4))     /* chanN: track N's channel in the part (0 UNCHANGED) */
        *got = sq.part[sqp.part].chan[(atoi(what + 4) - 1) & 7];
    else if (!strncmp(what, "beats", 5))    /* beatsN: part N's length (N as the LCD shows it, 00..99) */
        *got = sq.part[atoi(what + 5) % SQ_PARTS].beats;
    else if (!strncmp(what, "used", 4))     /* usedN: part N's tracks with data */
        *got = (int)sq_part_used((uint32_t)atoi(what + 4) % SQ_PARTS);
    else if (!strcmp(what, "sqbytes"))      /* the memory's image as SAVE writes it: its header, tables, arena */
        *got = (int)(12u + SQS_TABLES + sq.used);
    else if (!strncmp(what, "events", 6))   /* eventsN: track N's events in the part */
        *got = (int)sq_events(sqp.part, (uint32_t)(atoi(what + 6) - 1) & 7u);
    else if (!strncmp(what, "step", 4))     /* stepN: the song's step N's part (from 1) */
        *got = atoi(what + 4) - 1 < (int)sq_song_steps(sqp.song)
                   ? sq_data(SQ_SONG(sqp.song))[SQ_STEP * (uint32_t)(atoi(what + 4) - 1)]
                   : -1;
    else if (!strncmp(what, "name", 4))     /* nameN: the part's name, its character N (from 1) */
        *got = sq.part[sqp.part].name[(atoi(what + 4) - 1) % SQ_NAME];
    else
        return 0;
    return 1;
}
#endif
