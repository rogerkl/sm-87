/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Roger Klaveness */
/* SM-87: the sample memory. Samples live packed (12 bits, two words in three bytes) in the flash, read in place by
 * the engine; their parameters in RAM (s7_slot[].p), kept in a store object with the directory.
 *
 * The pool is the flash from 0x93000 (XDATA0, then the data area) to the store objects at 0xDC000: 73 sectors of
 * 4 KiB, 299,008 bytes, about 199,000 words: six full length samples (32,752 words, 12 sectors each), as many slots
 * as the S700 has, or all 16 slots with shorter ones. A sample takes whole sectors, first fit. Main loop only.
 *
 * On the SMK-37 (PLAT_SMK37) the whole data area, 0xC2000..0xE9FFF (the directory is in PLAT_GLOB's sectors: app.h):
 * 40 sectors, 163,840 bytes, three full length samples and four sectors, or all 16 slots with shorter ones (s7mem.c
 * checks it against plat.h) */
#pragma once
#include <stdint.h>
#include "s7.h"

#if PLAT_SMK37
#define S7M_BASE 0xC2000u
#define S7M_END 0xEA000u
#else
#define S7M_BASE 0x93000u
#define S7M_END 0xDC000u
#endif
#define S7M_SECTOR 4096u
#define S7M_SECTORS ((S7M_END - S7M_BASE) / S7M_SECTOR)
#define S7M_SECTORS_FOR(words) ((S7_PACKED(words) + S7M_SECTOR - 1u) / S7M_SECTOR)

/* samples built into the firmware (the bank at the top of its slot, s7bank.h: tools/mkrom.py puts it into a package):
 * the slots' factory contents, played in place from the firmware's flash. A dump sent to such a slot replaces it */
struct s7_bank_s;
const struct s7_bank_s *s7mem_bank(void);   /* the bank of samples built in (s7bank.h), found at the first call */
/* that bank is app/rom/emu_bank.h's (the host simulator's and the browser emulator's samples, not a package's) */
int s7mem_bank_emu(void);
uint32_t s7mem_rom_count(void);
int s7mem_is_rom(uint32_t slot);  /* the slot plays a built-in sample */
const char *s7mem_name(uint32_t slot);   /* a built-in sample's name, else 0 */

void s7mem_init(void);            /* boot: the directory (or the X7000's empty memory), the slots pointed at */
/* a sample into a slot, written to the flash (erases: the sound stops for a moment). The slot's voices stop first.
 * packed: S7_PACKED(words) bytes. Its parameters are not changed. Sectors the saved directory still points at (a
 * sample cleared or replaced since) are taken only after the directory is saved without them (s7mem_save): a power
 * cut before the next save finds that slot empty, not playing this one. 0 = done, -1 no room, -2 flash failed */
int s7mem_write(uint32_t slot, const uint8_t *packed, uint32_t words);
void s7mem_clear(uint32_t slot);  /* the slot back to the test tone, in no program; its sectors free */
/* the slot's sectors held while a dump of them goes out (S7_SLOTS: let go): not given to another sample meanwhile,
 * a dump in for the slot itself included (it goes elsewhere, or MEMORY FULL) */
void s7mem_hold(uint32_t slot);
uint32_t s7mem_free_sectors(void);
uint32_t s7mem_largest_free(void);   /* sectors in the largest free run: the longest sample that fits now */
uint32_t s7mem_words_in(uint32_t sectors);
int s7mem_has_sample(uint32_t slot);  /* a sample of its own (not the test tone) */
/* the directory and every slot's parameters into the store (a flash write). 0 = saved */
int s7mem_save(void);
void s7mem_touch(void);           /* a parameter changed: SAVE lights */
int s7mem_dirty(void);
