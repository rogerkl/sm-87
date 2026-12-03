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
#define APP_TOUCH                        /* velocity and pressure from the keys (lib/touch.h) */
#define APP_SYSEX                        /* SysEx to the computer (sample dumps out) */
#define APP_SYSEX_BYTE                   /* every byte of a SysEx in: sample dumps longer than a frame */
#define APP_WEB_SX_IN 73728u             /* the browser emulator takes a whole dump in one frame: a sample (66,632 bytes),
                                          * an MMT-8's memory (73,442 at most) */
/* USB audio on the computer's or phone's clock: the FM-1 resamples its output to the host's 44.1 or 48 kHz (the host
 * picks) and sends it on a synchronous endpoint (felucca-bsp's FELUCCA_UAC_HOST_CLOCK, read by usb.c after this header;
 * FM1B_UAC_48K, fm1-base's unity.c; 48 kHz on the host's clock is patches/bsp/), not at its crystal's 44,117.6 Hz on
 * an asynchronous one. On an Android phone (checked 2026-12-02) recordings clicked at the crystal's rate, and at the
 * host's 44.1 its own audio path took only 44 frames of each 45-frame packet (a click pair every 10 ms); at 48 kHz,
 * 48 frames every packet, they're clean */
#define FELUCCA_UAC_HOST_CLOCK 1
#define FM1B_UAC_48K 1
/* and a whole block more in hand (fm1-base's FM1B_UAC_DEEP: a 4 KB ring in the pool, 2.9 ms more latency): the ring
 * is filled when a render ends, and without it a render past ~2 ms of its 2.9 (~70 %: full voices) ran it dry. On
 * the host's clock the loop then held the fill at that edge: the step learned the holds as a clock difference, a
 * pitch sawtooth (COASTLINE's longer renders, a held tone, 2026-12-03: 33 cents peak to peak at 3.3 Hz) */
#define FM1B_UAC_DEEP 1

/* the store: the app's objects and their flash offsets (each an A/B pair of sectors). The sample pool is the flash
 * below 0xDC000 (s700/s7mem.h) */
enum { OBJ_SETTINGS, OBJ_PANEL, OBJ_SAMPLES, OBJ_NOBJ };
#define APP_STORE_MAP {0xDC000u, 0xFC000u, 0xDE000u}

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
