# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Roger Klaveness
# An FM-1 host script as the SMK-37 plays it (test/run.sh: awk -f test/smk37.awk SCRIPT): the SMK's pads are the
# FM-1's white keys as the track buttons (app/ui/panel_smk37.c), so a white key pressed while SEL or REC is held, or
# while a function is chosen (expect fn N, N not 0), is that pad; elsewhere the white keys stay keys (the SMK's keys
# play the sampler, and the drum page's middle 27 are its pads, as the FM-1's). And the sample memory is the SMK's
# 40 sectors where the FM-1 has 73: "expect free N" is N - 33. The knobs lie as the FM-1's panel (app/ui/panel_smk37.c
# SMK_KNOB): SELECT is K2, PRESET K3, ALGO K4, the FM-1's K1..K4 are K5..K8.
BEGIN { KNOB["SELECT"] = "K2"; KNOB["PRESET"] = "K3"; KNOB["ALGO"] = "K4"
        KNOB["K1"] = "K5"; KNOB["K2"] = "K6"; KNOB["K3"] = "K7"; KNOB["K4"] = "K8" }
/^(turn|spin) / && ($2 in KNOB) { $2 = KNOB[$2] }
/^press (SEL|REC)( |$)/ { held[$2] = 1 }
/^release (SEL|REC)( |$)/ { held[$2] = 0 }
/^expect fn / { fn = $3 + 0 }
/^expect free [0-9]+$/ { print "expect free " ($3 - 33); next }
(held["SEL"] || held["REC"] || fn) && /^key w[0-9]+ (down|up)( |$)/ {
    p = substr($2, 2)
    print "pad " p " " $3 ($4 != "" ? " " $4 : "")
    next
}
(held["SEL"] || held["REC"] || fn) && /^tapkey w[0-9]+( |$)/ {
    p = substr($2, 2)
    print "pad " p " down" ($3 != "" ? " " $3 : "")   # (as tapkey: down 60 ms, then 30 more)
    print "wait 58"
    print "pad " p " up"
    print "wait 28"
    next
}
{ print }
