/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Roger Klaveness */
/* SM-87: the app's half of the contract with fm1-base (device/unity.c, host/plat_host.c) */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "SM-87"
#define APP_TAGLINE "MMT-8 + S700"
#define APP_SPLASH_RGB RGB(120, 200, 60)
#define APP_BLOCK 128u                   /* frames per audio block: 2.9 ms at 44.1 kHz */
#if !PLAT_SMK37
#define APP_TOUCH                        /* velocity and pressure from the keys (lib/touch.h); the SMK-37's keys and pads
                                          * give theirs themselves (plat_key_vel, plat_pad_vel: ui/panel_smk37.c) */
#endif
#define APP_SYSEX                        /* SysEx to the computer (sample dumps out) */
#define APP_SYSEX_BYTE                   /* every byte of a SysEx in: sample dumps longer than a frame */
#define APP_WEB_SX_IN 73728u             /* the browser emulator takes a whole dump in one frame: a sample (66,632 bytes),
                                          * an MMT-8's memory (73,442 at most) */
/* USB audio on the computer's or phone's clock: the FM-1 resamples its output to the host's 44.1 or 48 kHz (the host
 * picks) and sends it on a synchronous endpoint (fm1-base's FM1B_UAC_HOST_CLOCK, unity.c: felucca-bsp's
 * FELUCCA_UAC_HOST_CLOCK; FM1B_UAC_48K; 48 kHz on the host's clock is patches/bsp/), not at its crystal's 44,117.6 Hz
 * on an asynchronous one. On an Android phone (checked 2026-12-02) recordings clicked at the crystal's rate, and at the
 * host's 44.1 its own audio path took only 44 frames of each 45-frame packet (a click pair every 10 ms); at 48 kHz,
 * 48 frames every packet, they're clean */
#define FM1B_UAC_HOST_CLOCK 1
#define FM1B_UAC_48K 1
/* and a whole block more in hand (fm1-base's FM1B_UAC_DEEP: a 4 KB ring in the pool, 2.9 ms more latency): the ring
 * is filled when a render ends, and without it a render past ~2 ms of its 2.9 (~70 %: full voices) ran it dry. On
 * the host's clock the loop then held the fill at that edge: the step learned the holds as a clock difference, a
 * pitch sawtooth (COASTLINE's longer renders, a held tone, 2026-12-03: 33 cents peak to peak at 3.3 Hz) */
#define FM1B_UAC_DEEP 1
/* flash erases in slices (fm1-base's FM1B_ERASE_SLICED, felucca-bsp's sliced erase, as COASTLINE has them): a store or
 * data-area erase in windows of about 1 ms, the sound running between them, where each was one window of 8-17 ms
 * with the sound silenced (a sample dump coming in while playing: a dropout for every one of its up to 12 sectors). A
 * flash part that can't suspend an erase is still waited out in one window, silenced (plat_flash_held counts those) */
#define FM1B_ERASE_SLICED 1
/* and the app's own writes (a sample dump, SAVE) pace the flash's windows (felucca-bsp chip/fm1_flash_api.h): each
 * window (an erase's slice, ~1.03 ms, or a 256-byte page's program, 1.7-1.9 ms on an FM-1 whatever its bytes, the
 * interrupts off) that would run into the next audio block waits, the interrupts on, until that block's render is done
 * (app_flash_wait, app_flash_waited), so a render starts late by at most what a window after one leaves over: clean up
 * to renders of ~1.9 ms of the 2.9. The longest window seen sets the wait (app_flash_window). fm1-base's own writes
 * as they were */
int app_flash_wait(void);
void app_flash_waited(void);
void app_flash_window(int start);
#define FM1_FLASH_ENTER() do {                                                                                        \
        if (app_flash_wait()) {                                                                                       \
            irq_restore(FM1_FLASH_ICFG_READ() | 0x300u);                                                              \
            app_flash_waited();                                                                                       \
            (void)irq_save();                                                                                         \
        }                                                                                                             \
        app_flash_window(1);                                                                                          \
    } while (0)
#define FM1_FLASH_LEAVE() app_flash_window(0)

/* the store: the app's objects and their flash offsets (each an A/B pair of sectors). The sample pool is the flash
 * below 0xDC000 (s700/s7mem.h), the sequencer's PLAT_XDATA1 (app.c) */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_SAMPLES, OBJ_NOBJ };
#if PLAT_SMK37
/* the SMK-37 (fm1.toml board = "smk37"; fm1-base plat.h's windows, felucca-bsp boards/smk37/fm1_flash.h): the store
 * keeps to the pair at PLAT_XDATA1's foot, PLAT_GLOB's three sectors and the data area. The settings at PLAT_XDATA1's
 * foot (the sequencer above them). The panel's calibration and the samples' directory share PLAT_GLOB's three sectors
 * (fm1-base's pooled store, device/storage.c APP_STORE_POOL: a save goes to the sector neither's current copy holds,
 * so a cut one leaves the copy before), and the samples have the whole data area (s700/s7mem.h). The panel's A/B pair
 * there before (0xEB000, 0xEC000) is the pool's first two sectors as it is; the directory's (0xE8000, the data area's
 * top) is now the samples': a build before this one's samples start empty. The windows are ours while the owner tag
 * (0xAF000) says SM87: another firmware's, or the stock firmware's, are cleared at the first start */
#define APP_STORE_MAP {PLAT_XDATA1_LO, PLAT_GLOB, PLAT_GLOB}   /* (the pooled ones' entries unused) */
#define APP_STORE_POOL
#define APP_STORE_POOL_BASE PLAT_GLOB
#define APP_STORE_POOL_N 3u
#define APP_STORE_POOL_OLD 3u
#define APP_STORE_POOL_OBJ0 OBJ_PANEL
#define APP_STORE_POOL_OBJN 2u            /* OBJ_PANEL, OBJ_SAMPLES */
#define APP_DATA_FAMILY "SM87"
#else
#define APP_STORE_MAP {0xDC000u, 0xFC000u, 0xDE000u}
#endif

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
int app_sysex(const uint8_t *p, uint32_t n);
void app_sysex_byte(uint8_t b);

#define APP_HOST_EXPECT
int app_expect(const char *what, int *got);
