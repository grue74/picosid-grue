#!/bin/sh
# Renders the ablation set: every switch alone, for every dump, per profile.
#   ./ablate.sh   (writes out/ablation/<profile>/<variant>/<tune>.wav)
cd "$(dirname "$0")"
R=./build/refrender.exe
for prof in "6581R4AR 3488 grue:r4ar3488" "6581 average (16 chips):avg16"; do
    name=${prof%%:*}; tag=${prof#*:}
    while read -r var flags; do
        mkdir -p "out/ablation/$tag/$var"
        for d in out/dumps/*.dump; do
            t=$(basename "$d" .dump)
            [ -f "out/ablation/$tag/$var/$t.wav" ] && continue   # already rendered
            $R $flags "$d" "out/ablation/$tag/$var/$t.wav" 6581 "$name" >/dev/null || echo "FAIL $tag $var $t"
        done
    done <<VARS
ref
nosumspread --no-summer-spread
nomixspread --no-mixer-spread
noload --no-opamp-load
fastsolve --fast-solve
div2 --filter-div 2
div4 --filter-div 4
table4k --table-step 16
table1k --table-step 64
table256 --table-step 256
floatspread --float-spread
cheap --float-spread --fast-solve --no-opamp-load --table-step 64
cheap_div2 --float-spread --fast-solve --no-opamp-load --table-step 64 --filter-div 2
VARS
done
