#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Roger Klaveness
# SM-87's host tests: the C unit tests, then the app's scripts in fm1-base's host simulator.
#   test/run.sh            (from the repository's root; Python with Pillow and numpy: .venv, or PYTHON=...)
# Axs7's test fixtures (its web/test/fixtures: a real X7000's dumps and disk images) come from an Axs7 checkout beside
# this one, ../Axs7SdsW, or AXS7=...
set -e
cd "$(dirname "$0")/.."
PY="${PYTHON:-$(pwd)/.venv/bin/python}"
CC="${CC:-cc}"
FIXTURES="${AXS7:-../Axs7SdsW}/web/test/fixtures"
if [ ! -d "$FIXTURES" ]; then
    echo "no $FIXTURES: Axs7's test fixtures (clone github.com/rogerkl/Axs7 there, or set AXS7)"
    exit 1
fi
mkdir -p build/test
CFLAGS="-O2 -ffp-contract=off -std=c99 -Wall -Wextra -Wno-unused-function -Iapp/s700 -Iapp/mmt8 -Iapp/hr16 -Ifm1-base/include"
for t in test/*_test.c; do
    n=$(basename "$t" .c)
    extra=""
    [ -f "test/$n.deps" ] && extra=$(cat "test/$n.deps")
    $CC $CFLAGS -o "build/test/$n" "$t" app/s700/s7engine.c $extra -lm
    "build/test/$n" "$FIXTURES"
done
"$PY" -I test/gen_sysex_test.py
# the TRS jack's parser as SM-87's firmware builds it (fm1-base device/midi_uart.c, with patches/fm1-base-trs-sysex.patch):
# its SysEx to the app too, every byte and the frames
(cd fm1-base && $CC -O2 -w -DAPP_SYSEX_BYTE -DAPP_SYSEX -Ibsp/chip -Ibsp/boards/fm1 -Idevice -o ../build/test/trs_test \
    tests/trs_test.c)
build/test/trs_test >build/test/trs_test.log || { cat build/test/trs_test.log; exit 1; }
tail -1 build/test/trs_test.log
# SM-87's store on the SMK-37 (app.h): fm1-base's device/storage.c with its map, the panel's calibration and the
# samples' directory sharing three sectors (the pool), from the build before's flash, with power cuts
$CC -O2 -std=c99 -Wall -Wextra -Werror -Wno-unused-function -DPLAT_SMK37=1 -Iapp -Ifm1-base/include \
    -o build/test/smk37_store test/smk37_store.c
build/test/smk37_store >build/test/smk37_store.log || { cat build/test/smk37_store.log; exit 1; }
tail -1 build/test/smk37_store.log
# samples put into a package: tools/mkrom.py against fm1pkg_make.py's packages, then web/sm87bank.js against mkrom.py's
"$PY" -I test/bank_test.py build/test/bank
# the sounds from an Axs7 memory file (tools/frommemory.py), as mkrom.py --samples takes them
"$PY" -I test/frommemory_test.py
if command -v node >/dev/null; then
    node test/bank_js_test.mjs build/test/bank
    node test/sm87emu_test.mjs build/test/bank
fi
# the scripts expect the X7000's empty memory: the host build's samples built in (app/rom/emu_bank.h, tools/mkrom.py
# --emu) are set aside meanwhile, and put back however this ends. (The drum kit, resources/kit, is the build's: always
# in)
ROM=app/rom/emu_bank.h
if [ -f "$ROM" ]; then
    mv "$ROM" build/test/emu_bank.h.yours
    trap 'mv build/test/emu_bank.h.yours "$ROM"' EXIT
fi
# the host simulator for the FM-1, or with "smk37" for the SMK-37 Pro (fm1-base's FM1B_BOARD, FM1B_MODEL: fm1.toml
# stays the FM-1's); HOST its program, OUT where its scripts' pictures go
build_host() {
    if [ "$1" = smk37 ]; then
        HOST=app/build/host/sm87-smk37_host OUT=app/build/host/smk37
        set -- env FM1B_BOARD=smk37 FM1B_MODEL=pro
    else
        HOST=app/build/host/sm87_host OUT=app/build/host
        set -- env
    fi
    mkdir -p "$OUT"
    (cd fm1-base && "$@" "$PY" tools/build.py ../app --host >../build/test/host_build.log 2>&1) || { cat build/test/host_build.log; exit 1; }
}
run_scripts() {
    for s in "$@"; do
        "$HOST" "$s" "$OUT" | grep -E "FAIL|fail|^host:" || true
        "$HOST" "$s" "$OUT" >/dev/null || { echo "FAILED: $s"; exit 1; }
    done
}
# the FM-1's scripts (fx.txt only with the effect built in: app/config.h SM87_FX)
fm1_scripts() { ls app/tests/*.txt | if grep -q '^#define SM87_FX 0' app/config.h; then grep -v '/fx\.txt$'; else cat; fi; }
# ... as the SMK-37 plays them (test/smk37.awk: its pads for the track buttons, its sample memory), in build/test/smk37/;
# the top keys' (topkeys.txt) are the FM-1's alone
smk_scripts() {
    mkdir -p build/test/smk37/rom
    for s in "$@"; do
        case "$s" in */topkeys.txt) continue ;; esac
        d=build/test/smk37/${s#app/tests/}
        awk -f test/smk37.awk "$s" >"$d"
        echo "$d"
    done
}
build_host
run_scripts $(fm1_scripts)
# samples built in: a disk image and a WAV, from the fixtures, and a kit of the WAV (app/tests/rom/bankkit.txt)
"$PY" -I test/make_test_wav.py build/test/sine440.wav
printf 'sound BEEP sine440.wav vel=20\nsound BOP sine440.wav\npad KICK BEEP note=36\npad HIGH BEEP tune=7 level=50 pan=-2 note=40 group=1 poly=2\n' >build/test/kit.txt
"$PY" -I tools/mkrom.py --emu "$FIXTURES/s700.qd.gz@1" build/test/sine440.wav@2 \
    --kit build/test/kit.txt >/dev/null
build_host
run_scripts app/tests/rom/*.txt
build_host smk37
run_scripts $(smk_scripts app/tests/rom/*.txt)
rm -f "$ROM"
# the SMK-37 Pro: the FM-1's scripts, then its own (app/tests/smk37/: its keys, pads, wheels and faders, VELOCITY)
build_host smk37
run_scripts $(smk_scripts $(fm1_scripts)) app/tests/smk37/*.txt
build_host
# the browser emulator as built (fm1-base tools/build.py ../app --web, with Emscripten), if there is one
if [ -f app/build/emu/app.wasm ]; then
    node test/emu_test.mjs app/build/emu | grep -E "FAIL|passed|failed"
    node test/emu_test.mjs app/build/emu >/dev/null || { echo "FAILED: test/emu_test.mjs"; exit 1; }
    # its Load .fwsc: a package's samples in place of the build's own (the bank tests' packages, above)
    node test/emu_bank_test.mjs app/build/emu build/test/bank | grep -E "FAIL|passed|failed"
    node test/emu_bank_test.mjs app/build/emu build/test/bank >/dev/null || { echo "FAILED: test/emu_bank_test.mjs"; exit 1; }
fi
echo "all tests passed"
