#!/bin/sh
# Renders the fixed filter with coarser tables (FPGA block RAM study): 128-, 256- and
# 512-step tables (build-s7/8/9, -DPF_SHIFT=n) against the reference and the board's
# 64-step fixed filter, 4 profiles x the ablation tunes.
#   ./fpgatables.sh   (writes out/fpgatab/<profile>/<variant>/<tune>.wav)
#   python -I screen.py out/fpgatab ref fixed,fx_s7,fx_s8,fx_s9,fa_s6,fa_s7,fa_s8,fa_s9
# fa_*: also the summer and mixer indexed by the average (build-a*, -DPF_AVGIDX=1).
cd "$(dirname "$0")"
for prof in "6581R4AR 3488 grue:r4ar3488" "6581 average (22 chips):avg22" \
            "6581R3 4885 Trurl:r3_4885" "6581 0784 Trurl:t0784"; do
    name=${prof%%:*}; tag=${prof#*:}
    while read -r var exe flags; do
        mkdir -p "out/fpgatab/$tag/$var"
        for d in out/dumps/*.dump; do
            t=$(basename "$d" .dump)
            [ -f "out/fpgatab/$tag/$var/$t.wav" ] && continue
            ./$exe/refrender.exe $flags "$d" "out/fpgatab/$tag/$var/$t.wav" 6581 "$name" >/dev/null \
                || echo "FAIL $tag $var $t"
        done &
    done <<VARS
ref build
fixed build --fixed-filter
fx_s7 build-s7 --fixed-filter
fx_s8 build-s8 --fixed-filter
fx_s9 build-s9 --fixed-filter
fa_s6 build-a6 --fixed-filter
fa_s7 build-a7 --fixed-filter
fa_s8 build-a8 --fixed-filter
fa_s9 build-a9 --fixed-filter
nosumspread build --no-summer-spread
VARS
    wait
done
