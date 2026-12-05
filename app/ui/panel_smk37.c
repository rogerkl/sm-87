/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Roger Klaveness */
/* SM-87 on the M-VAVE SMK-37 Pro (fm1.toml board = "smk37", or FM1B_BOARD=smk37 FM1B_MODEL=pro: PLAT_SMK37; app.c
 * includes this before input()). fm1-base puts the FM-1's 14 buttons on the SMK's own (plat.h: SCALE is SEL, CHORD
 * ENV, NOTE REPEAT LFO, PARA EDIT, GLOBE GLO, PATCH HOME, BT SAVE, SEQ PLAY and SEQ REC PLAY and REC). The rest is here:
 *   - the eight knobs as the FM-1's panel lies, its MASTER and the three by it on the left, K1..K4 on the right: K1
 *     MASTER, K2 SELECT, K3 PRESET, K4 ALGO, K5..K8 the FM-1's K1..K4 (fm1.toml app_smk_8enc: fm1-base's roles are the
 *     knobs themselves; SMK_KNOB)
 *   - the 37 keys, C3..C6 (key 5 is the FM-1's F3, the same notes), play the sampler at their velocity (plat_key_vel,
 *     through VELOCITY's curve); a key struck again while down plays its note again. On the drum page the middle 27 do
 *     as the FM-1's (the white keys the pads, the black keys nothing) and the outer ten nothing
 *   - the 16 pads (pad p is the FM-1's white key WHITE[p]; 0..7 the top row): on the SEQ page the MMT-8's track
 *     buttons with nothing held (the top row tracks 1-8: by itself a track on or off, REC + it the track to record, in
 *     a function the function's track; the bottom row's first the drums' mute), on the drum page the HR-16's pads (1-8
 *     the top row), and elsewhere they play the drums at their velocity (key_down, KEY_PAD); lit green as the track
 *     buttons, amber as the drums (smk_pad_lights)
 *   - the wheels: pitch bend and the mod wheel (controller 1) on the keys' channel, as a keyboard's on MIDI in: the
 *     sampler, MIDI out, a take
 *   - the faders, each once it has met the value it sets (so none jumps): the sampler's bus, the drums', the effect's
 *     return, MASTER
 *   - the TRS jack: MIDI OUT, everything that goes out over USB (it has no MIDI IN) */

#ifndef APP_SMK_8ENC
#error "the SMK-37's knobs are SM-87's own: fm1.toml app_smk_8enc = true"
#endif
/* the knob each of SM-87's roles turns on (EN_*: with APP_SMK_8ENC fm1-base's role n is the knob Kn+1, and EN_SELECT,
 * EN_ALGO and EN_PRESET are its EN_K6..EN_K8; EN_K5 is MASTER here) */
static const uint8_t SMK_KNOB[NE] = {
    [EN_K1] = 4, [EN_K2] = 5, [EN_K3] = 6, [EN_K4] = 7,      /* K5..K8 */
    [EN_K5] = 0, [EN_SELECT] = 1, [EN_PRESET] = 2, [EN_ALGO] = 3,
};
#define SMK_MASTER_DETENT 96u              /* of 4096 a detent, as fm1-base's MASTER knob (device/smk37_master.h) */

static uint64_t smk_keys_held;   /* the keys and pads held at the last look */
static uint32_t smk_pads_held;

/* one key or pad: i its slot (ui.key_note), k27 the FM-1 key it is (-1 none), was/is held, struck (a press, or a
 * strike again while down, since the last look) */
static void smk_key(uint32_t i, int32_t k27, int was, int is, int struck, uint32_t note, uint32_t v, uint32_t btn,
                    int tracks, uint32_t how)
{
    if (was && (struck || !is))
        key_up(i, k27);                      /* let go, or struck again: the note it played ends */
    if (struck || (is && !was)) {
        key_down(i, k27, note, v, btn, tracks, how);
        top_seen = (uint8_t)v;               /* (VELOCITY's last played) */
        if (ui.page == PG_TOPKEYS)
            ui.redraw = 1;
        if (!is)
            key_up(i, k27);                  /* (struck and let go between two looks) */
    }
}

/* the wheels: sent as they move */
static int32_t smk_bend, smk_mod;
static void smk_wheels(void)
{
    int32_t b = plat_wheel(PLAT_WHEEL_PITCH), m = plat_wheel(PLAT_WHEEL_MOD);
    uint32_t ch = s7_keys_channel();
    if (b != smk_bend) {
        uint32_t v = (uint32_t)(b + 8192);
        ev_push(0xE0u | ch, v & 0x7Fu, v >> 7 & 0x7Fu);
        smk_bend = b;
    }
    if (m != smk_mod) {
        ev_push(0xB0u | ch, 1u, (uint32_t)m & 0x7Fu);
        smk_mod = m;
    }
}

/* the faders, soft takeover: one sets its value only once it has met it (crossed it, or stood on it); one changed
 * elsewhere (a knob) is met again first */
typedef struct {
    int16_t last;                 /* its position at the last look (-1: none yet) */
    int8_t side;                  /* where it stood from the value: -1 under, 1 over, 0 on it */
    uint8_t met;
    uint16_t set_to;              /* the value it set last */
} smk_fader_t;
static smk_fader_t smk_fd[4] = {{-1, 0, 0, 0}, {-1, 0, 0, 0}, {-1, 0, 0, 0}, {-1, 0, 0, 0}};

/* fader i over a value now cur, of 0..top: the value it sets, -1 none (not moved, or not met yet); *at where it
 * stands, of 0..top, when it moved (else -1) */
static int32_t smk_fader(uint32_t i, uint32_t cur, uint32_t top, int32_t *at)
{
    smk_fader_t *d = &smk_fd[i];
    int32_t f = plat_fader((int)i), t = (f * (int32_t)top + 63) / 127, side;
    *at = -1;
    if (d->met && cur != d->set_to)
        d->met = 0;
    if (f == d->last)
        return -1;
    side = t < (int32_t)cur ? -1 : t > (int32_t)cur ? 1 : 0;
    if (!d->met && (side == 0 || (d->last >= 0 && d->side && side != d->side)))
        d->met = 1;
    d->side = (int8_t)side;
    *at = d->last >= 0 ? t : -1;          /* (the first look: where it rests, nothing said) */
    d->last = (int16_t)f;
    if (!d->met)
        return -1;
    d->set_to = (uint16_t)t;
    return t;
}

/* a fader moved: "SAMPLER LEVEL" / "50", or, not met yet, "FADER 23 TO 99" (bring it to the value to take it) */
static void smk_fader_say(const char *what, int32_t v, int32_t at, uint32_t cur, uint32_t top)
{
    char t[LCD_ROWBUF], a[12] = "FADER ", b[12] = "", n[4];
    if (v >= 0) {
        fmt_uint(n, (uint32_t)v * 99u / top, 1, ' ');
        ed_lr(t, "", n);
    } else {
        fmt_uint(n, (uint32_t)at * 99u / top, 1, ' ');
        str_cat(a, n);
        str_cat(b, "TO ");
        fmt_uint(n, cur * 99u / top, 1, ' ');
        str_cat(b, n);
        ed_lr(t, a, b);
    }
    app_say(what, t);
}

static void smk_faders(void)
{
    static const char *const NAME[4] = {"SAMPLER LEVEL", "DRUMS LEVEL", "FX RETURN", "MASTER"};
    uint32_t i, s;
    for (i = 0; i < 4u; i++) {
        uint32_t top = i == 3u ? 127u : 99u, cur;
        int32_t v, at;
#if !SM87_FX
        if (i == 2u)
            continue;                        /* (no effect built in: the third does nothing) */
#endif
        cur = i == 0u ? 99u - set.s7_cut : i == 1u ? set.drum_level : i == 2u ? set.fx_ret
                                                                                : (plat_master() * 127u + 2048u) / 4096u;
        v = smk_fader(i, cur, top, &at);
        if (at < 0)
            continue;
        smk_fader_say(NAME[i], v, at, cur, top);
        if (v < 0 || (uint32_t)v == cur)
            continue;
        if (i == 0u) {                       /* the sampler's bus: under every slot's level */
            set.s7_cut = (uint8_t)(99 - v);
            for (s = 0; s < S7_SLOTS; s++)
                mix_apply(s);
        } else if (i == 1u) {
            set.drum_level = (uint8_t)v;
            mix_apply(0);                    /* (the drums' bus with it) */
        } else if (i == 2u) {
#if SM87_FX
            uint32_t f = plat_lock();
            set.fx_ret = (uint8_t)v;
            fx_apply();
            plat_unlock(f);
#endif
        } else {
            plat_master_set((uint32_t)v * 4096u / 127u);   /* (MASTER: the platform keeps it, as K1's) */
            continue;
        }
        set_dirty = 1;
        ui.redraw = 1;
    }
}

/* K1: MASTER, said as its fader says it ("MASTER" / 0..99); the platform keeps it, as the fader's
 * (patches/fm1-base-smk-master-save.patch) */
static void smk_master_turn(int32_t e)
{
    int32_t m = (int32_t)plat_master() + e * (int32_t)SMK_MASTER_DETENT;
    uint32_t c;
    char t[LCD_ROWBUF], n[4];
    m = m < 0 ? 0 : m > 4096 ? 4096 : m;
    plat_master_set((uint32_t)m);
    c = ((uint32_t)m * 127u + 2048u) / 4096u;   /* (the fader's 0..127) */
    fmt_uint(n, c * 99u / 127u, 1, ' ');
    ed_lr(t, "", n);
    app_say("MASTER", t);
}

/* the keys, the pads, the wheels and the faders, every frame: the pads held as the FM-1's white keys (bit k: key k),
 * for the lights, where they are drums (on the SEQ page, as the track buttons, they show the tracks) */
static uint32_t smk_input(uint32_t btn, int tracks)
{
    uint64_t now = plat_keys37(), hit = plat_keys37_pressed() | plat_keys37_retrig(), bit;
    uint32_t pads = plat_pads(), phit = plat_pads_pressed(), k, white = 0;
    for (k = 0; k < NKEYS37; k++) {          /* key 0 is C3 (MIDI 48) */
        int32_t k27 = k >= 5u && k < 5u + NKEYS ? (int32_t)k - 5 : -1;
        bit = (uint64_t)1 << k;
        smk_key(k, k27, (smk_keys_held & bit) != 0, (now & bit) != 0, (hit & bit) != 0,
                (uint32_t)(48 + (int32_t)k + 12 * set.octave), (uint32_t)plat_key_vel((int)k), btn, tracks, KEY_SMK);
    }
    for (k = 0; k < NPADS; k++) {
        uint32_t b = 1u << k;
        smk_key(NKEYS37 + k, WHITE[k], (smk_pads_held & b) != 0, (pads & b) != 0, (phit & b) != 0,
                (uint32_t)(53 + (int32_t)WHITE[k] + 12 * set.octave), (uint32_t)plat_pad_vel((int)k), btn, tracks,
                KEY_PAD);
        if (pads & b)
            white |= 1u << WHITE[k];
    }
    smk_keys_held = now;
    smk_pads_held = pads;
    smk_wheels();
    smk_faders();
    return ui.page != PG_SEQ ? white : 0u;
}

/* the pads as drums away from the drum page: lit as they sound, dim with a sound, dark without (as there, without the
 * pads a function has chosen) */
static void smk_drum_lights(uint32_t *lit, uint32_t *dim)
{
    uint32_t i;
    for (i = 0; i < HR_PADS; i++) {
        if (dr_lit_now >> i & 1u)
            *lit |= 1u << WHITE[i];
        else if (hr_pad[i].sound != HR_NO_SOUND)
            *dim |= 1u << WHITE[i];
    }
}

/* the pads lit as the FM-1's white keys' LEDs (lit, dim: bit k key k): green as the track buttons (the SEQ page),
 * amber as the drums (everywhere else); written as they change */
static uint32_t smk_pad_shown[NPADS];
static uint8_t smk_pads_drawn;
static void smk_pad_lights(uint32_t lit, uint32_t dim)
{
    uint32_t p, on = ui.page == PG_SEQ ? 0x00A030u : 0xA04800u, low = ui.page == PG_SEQ ? 0x001806u : 0x180A00u;
    for (p = 0; p < NPADS; p++) {
        uint32_t b = 1u << WHITE[p], c = lit & b ? on : dim & b ? low : 0u;
        if (c != smk_pad_shown[p] || !smk_pads_drawn) {
            plat_pad_rgb((int)p, c);
            smk_pad_shown[p] = c;
        }
    }
    smk_pads_drawn = 1;
}

/* at the start: the TRS jack sends; the wheels and faders as they stand are where they rest (nothing sent) */
static void smk_start(void)
{
    plat_trs_out(1);
    smk_bend = plat_wheel(PLAT_WHEEL_PITCH);
    smk_mod = plat_wheel(PLAT_WHEEL_MOD);
}
