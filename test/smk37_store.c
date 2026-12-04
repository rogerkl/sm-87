/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Roger Klaveness */
/* SM-87's store on the SMK-37 (app.h with PLAT_SMK37): fm1-base's device/storage.c with SM-87's map, against a
 * simulated NOR flash. The panel's calibration and the samples' directory share PLAT_GLOB's three sectors (the pool):
 *   - an SMK-37 as the build before left it (the panel's A/B pair at 0xEB000, the directory's at 0xE8000, now the
 *     samples'): after the boot the panel and the settings load as they were, the directory none (its samples start
 *     empty), and the first save of the directory takes the third sector
 *   - saves of either, in any order: each loads as last saved, and the pool is never full (-8)
 *   - a power cut at every step of a save of either: the one saved loads as it was or as saved, the other as it was,
 *     and the next saves work
 *   (test/run.sh: cc -DPLAT_SMK37=1 -Iapp -Ifm1-base/include test/smk37_store.c) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t nor[0x100000];
static int fail_after = -1;            /* a power cut: every erase and program after N fails */
static uint32_t ops;
static int st_read(uint32_t off, void *dst, uint32_t n)
{
    memcpy(dst, nor + off, n);
    return 0;
}
static int cut(void)
{
    ops++;
    if (fail_after == 0)
        return 1;
    if (fail_after > 0)
        fail_after--;
    return 0;
}
static int st_erase(uint32_t off)
{
    if (cut())
        return -9;
    memset(nor + off, 0xFF, 4096);
    return 0;
}
static int st_prog(uint32_t off, const void *src, uint32_t n)
{
    const uint8_t *s = src;
    uint32_t i;
    if (cut())
        return -9;
    if ((off & 0xFFu) + n > 256u) {
        printf("FAIL: a program across a page at %#x\n", off);
        exit(1);
    }
    for (i = 0; i < n; i++)
        nor[off + i] &= s[i];
    return 0;
}
#include "app.h"
#if !PLAT_SMK37 || !defined APP_STORE_POOL
#error "smk37_store.c: SM-87's SMK-37 store (cc -DPLAT_SMK37=1)"
#endif
#include "../fm1-base/device/storage.c"

static const uint32_t MAP[OBJ_NOBJ] = APP_STORE_MAP;
static int bad;
static void check(const char *what, int ok)
{
    printf("%-100s %s\n", what, ok ? "ok" : "FAIL");
    bad += !ok;
}

/* a copy as the A/B store wrote it, at off */
static void copy_at(uint32_t off, uint32_t obj, uint32_t slot, uint32_t seq, const uint8_t *p, uint32_t len)
{
    st_hdr_t h;
    memset(nor + off, 0xFF, ST_SECTOR);
    memcpy(nor + off + ST_PAYLOAD_OFF, p, len);
    memset(&h, 0, sizeof h);
    h.magic = ST_MAGIC, h.type = (uint16_t)obj, h.slot = (uint16_t)slot, h.seq = seq, h.len = len;
    h.crc = st_crc32(p, len);
    h.rsv[0] = h.rsv[1] = 0xFFFFFFFFu;
    h.hcrc = st_crc32(&h, sizeof h - 4u);
    memcpy(nor + off, &h, sizeof h);
}
static void fill(uint8_t *p, uint32_t len, uint32_t salt)
{
    for (uint32_t i = 0; i < len; i++)
        p[i] = (uint8_t)(salt * 131u + i * 7u + (i >> 8));
}
static uint8_t want[OBJ_NOBJ][ST_PAYLOAD_MAX];
static int want_len[OBJ_NOBJ];
static int loads_as(uint32_t obj, const uint8_t *p, int len)
{
    static uint8_t got[ST_PAYLOAD_MAX];
    int n = st_load(obj, got, sizeof got);
    return len <= 0 ? n < 0 : n == len && !memcmp(got, p, (size_t)len);
}
static int all_load(void)
{
    for (uint32_t o = 0; o < OBJ_NOBJ; o++)
        if (!loads_as(o, want[o], want_len[o]))
            return 0;
    return 1;
}
static void boot(void)                  /* a start: the pool read afresh */
{
    st_pool_scan = APP_STORE_POOL_OLD;
    st_pool_boot();
}
static uint32_t rnd = 12345u;
static uint32_t next(void) { return rnd = rnd * 1103515245u + 12345u, rnd >> 8; }
static int save(uint32_t obj, uint32_t len, uint32_t salt)   /* st_save's result; want[] follows a save that worked */
{
    static uint8_t p[ST_PAYLOAD_MAX];
    int r;
    fill(p, len, salt);
    r = st_save(obj, p, len);
    if (r == 0) {
        memcpy(want[obj], p, len);
        want_len[obj] = (int)len;
    }
    return r;
}

/* nothing but the store's sectors written (and the build before's directory) */
static int only_store(void)
{
    for (uint32_t a = 0; a < sizeof nor; a += ST_SECTOR)
        if ((a < MAP[OBJ_SETTINGS] || a >= MAP[OBJ_SETTINGS] + 0x2000u) &&
            (a < APP_STORE_POOL_BASE || a >= APP_STORE_POOL_BASE + APP_STORE_POOL_N * ST_SECTOR) &&
            (a < PLAT_DATA_HI - 0x2000u || a >= PLAT_DATA_HI))
            for (uint32_t k = 0; k < ST_SECTOR; k++)
                if (nor[a + k] != 0xFFu)
                    return 0;
    return 1;
}

/* the build before: the settings, the panel's pair (B the newer), the directory's pair in the data area */
static void before(void)
{
    static uint8_t old[ST_PAYLOAD_MAX];
    memset(nor, 0xFF, sizeof nor);
    fill(want[OBJ_SETTINGS], 200, 1), want_len[OBJ_SETTINGS] = 200;
    copy_at(MAP[OBJ_SETTINGS], OBJ_SETTINGS, 0, 7, want[OBJ_SETTINGS], 200);
    fill(old, 96, 2);
    copy_at(PLAT_GLOB, OBJ_PANEL, 0, 3, old, 96);
    fill(want[OBJ_PANEL], 96, 3), want_len[OBJ_PANEL] = 96;
    copy_at(PLAT_GLOB + ST_SECTOR, OBJ_PANEL, 1, 4, want[OBJ_PANEL], 96);
    fill(old, 2000, 4);
    copy_at(PLAT_DATA_HI - 0x2000u, OBJ_SAMPLES, 0, 9, old, 2000);
    copy_at(PLAT_DATA_HI - 0x1000u, OBJ_SAMPLES, 1, 10, old, 2000);
    want_len[OBJ_SAMPLES] = 0;
}

int main(void)
{
    uint32_t i, o, c, total;
    int ok;

    printf("-- the build before's flash\n");
    before();
    boot();
    check("the panel's calibration and the settings load as they were, the directory none", all_load());
    {
        st_hdr_t h;
        check("the first save of the directory: the pool's third sector",
              save(OBJ_SAMPLES, 2000, 5) == 0 && st_pool_find(OBJ_SAMPLES, &h, 0) == 2);
    }
    boot();
    check("all three load after a start", all_load());

    printf("-- saves of either, in any order\n");
    for (i = 0, ok = 1; i < 300u && ok; i++) {
        o = next() % 3u ? OBJ_SAMPLES : OBJ_PANEL;
        ok &= save(o, 1u + next() % ST_PAYLOAD_MAX, i + 10u) == 0 && all_load();
        if (i % 7u == 0u) {
            boot();
            ok &= all_load();
        }
    }
    check("300 saves: each loads as last saved, after starts too, and never a full pool", ok);
    check("nothing written outside the pool's three sectors and the settings' pair", only_store());

    printf("-- a power cut at every step of a save\n");
    for (o = OBJ_PANEL; o <= OBJ_SAMPLES; o++) {
        static uint8_t keep[OBJ_NOBJ][ST_PAYLOAD_MAX], img[sizeof nor];
        static int keep_len[OBJ_NOBJ];
        uint8_t p[ST_PAYLOAD_MAX];
        memcpy(img, nor, sizeof nor);
        memcpy(keep, want, sizeof want);
        memcpy(keep_len, want_len, sizeof want_len);
        fail_after = -1, ops = 0;
        save(o, 3000, 900u + o);
        total = ops;
        for (c = 0, ok = 1; c < total; c++) {
            memcpy(nor, img, sizeof nor);
            memcpy(want, keep, sizeof want);
            memcpy(want_len, keep_len, sizeof want_len);
            fail_after = (int)c;
            save(o, 3000, 900u + o);
            fail_after = -1;
            boot();
            if (!all_load()) {               /* (not as it was: as saved, then) */
                fill(p, 3000, 900u + o);
                memcpy(want[o], p, 3000);
                want_len[o] = 3000;
                ok &= all_load();
            }
            ok &= save(OBJ_PANEL, 50, c) == 0 && save(OBJ_SAMPLES, 1500, c + 1u) == 0 && all_load();
        }
        check(o == OBJ_PANEL ? "the panel's: it loads as it was or as saved, the directory as it was, saves go on"
                             : "the directory's: it loads as it was or as saved, the panel as it was, saves go on",
              ok && total > 2u);
    }
    printf(bad ? "smk37_store: %d FAILED\n" : "smk37_store: all passed\n", bad);
    return bad != 0;
}
