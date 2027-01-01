#!/bin/sh
# Convert Claire's disc (disc 2) and add it to nitrofiles/, after tools/build_assets.sh made Leon's.
# Only what differs from Leon's files is kept, in nitrofiles/claire/ under the same names (an empty
# file: Leon's room has one, Claire's has none); source/assets.c looks there first while she is played.
# Usage: tools/build_claire.sh <extracted disc 2 dir>
set -e
DISC="$1"
cd "$(dirname "$0")/.."
[ -f "$DISC/SLES_109.72" ] || { echo "$DISC is not Resident Evil 2 (Europe) (Disc 2)"; exit 1; }
[ -d build/ds/room ] || { echo "run tools/build_assets.sh with disc 1 first"; exit 1; }
OUT=build/ds_claire
JOBS=$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)
rm -rf $OUT
mkdir -p $OUT/room $OUT/mask $OUT/sound $OUT/model $OUT/voice $OUT/die build/claire/room build/claire/player
EXE=build/claire/exe.bin
python3 -I tools/exe_disc2.py "$DISC/SLES_109.72" $EXE

# rooms (the pictures are the same, but for what an RDT adds to them)
ls "$DISC/PL1/RDT" | sed -n 's/^\(ROOM...1\)\.RDT$/\1/p' | \
    xargs -P "$JOBS" -I{} tools/convert_room.sh "$DISC" {} PL1 $OUT build/claire
python3 -I tools/lit2ds.py "$DISC/PL1/RDT" $OUT/room > /dev/null

# her model with each weapon (PL01), with the side pack (PL03), in other clothes (PL09); PL05 and
# PL07 are PL01 and PL03 with another picture; Sherry (PL0F)
player() { # PLD PLW name
    python3 -I tools/plw2ds.py "$DISC/PL1/PLD/$1.PLD" "$DISC/PL1/PLD/$2.PLW" build/claire/player "$OUT/model/$3" > /dev/null
}
for f in "$DISC"/PL1/PLD/PL01W*.PLW; do
    [ "$(wc -c < "$f")" -gt 4000 ] || continue # weapons she never has: no moves in it
    w=$(basename "$f" .PLW | sed 's/PL01W//')
    for p in 01 03 09; do
        player PL$p PL01W$w pl${p}_w$(echo $w | tr 'A-Z' 'a-z')
    done
done
player PL0F PL0FW00 pl0f_w00
for p in 01 03 05 07 09 0F; do
    n=pl$(echo $p | tr 'A-Z' 'a-z')
    python3 -I tools/pld2json.py "$DISC/PL1/PLD/PL$p.PLD" "build/claire/player/$n" > /dev/null
    python3 -I tools/model2ds.py "build/claire/player/$n.json" "$DISC/PL1/PLD/PL$p.PLD" "build/claire/player/$n" > /dev/null
    cp "build/claire/player/${n}_tex.bin" $OUT/model/
done
# enemies and characters
python3 -I tools/em2ds.py $EXE "$DISC/PL1/PLD/CDEMD1.EMS" $OUT/model --claire > /dev/null

# her voice (CORE01), Sherry's (CORE0F)
for p in 01 0F; do
    python3 -I tools/vab2ds.py "$DISC/COMMON/SOUND/CORE$p.EDH" $OUT/sound/core$(echo $p | tr 'A-Z' 'a-z').bin \
        --vb "$DISC/COMMON/SOUND/CORE$p.VB" > /dev/null
    python3 -I tools/die2ds.py "$DISC/COMMON/DATA/DIED$p.DIE" $OUT/die/died$(echo $p | tr 'A-Z' 'a-z').bin
done
for s in 1 2 3 4 5 6 7; do
    python3 -I tools/xa2ds.py "$DISC/COMMON/BIN/STAGE$s.BIN" "$DISC/PL1/VOICE/VOICE1$s.XAS.raw2352" $s $OUT/voice > /dev/null
done
python3 -I tools/xa2ds.py --common $EXE "$DISC/PL1/VOICE/VOICE10.XAS.raw2352" $OUT/voice --claire > /dev/null

# the movies, under the names of Leon's. Most share pictures with one of his - her second ending with his
# first one and the other way round -, which are not stored again: hers, name, fps, his, its name
mkdir -p $OUT/movie
LEON=build/disc1/PL0/ZMOVIE
for m in OPN1STC:opn1:15:OPN1STL:opn1 OPN2NDC:opn2:15:OPN2NDRL:opn2r OPN2NDRC:opn2r:15:OPN2NDL:opn2 \
         R108C:r108l:10:R108L:r108l R408:r409:10:R409:r409 R700C:r700l:10:R703L:r703l \
         R703C:r703l:10:R700L:r700l R704C:r704l:10:R704L:r704l; do
    echo "$m" | tr ':' ' ' | while read -r src name fps other base; do
        src="$DISC/PL1/ZMOVIE/$src.STR.raw2352"
        [ -f "$src" ] && echo "$src $OUT/movie/$name.bin $fps $LEON/$other.STR.raw2352 build/ds/movie/$base.bin"
    done
done | xargs -P 4 -n 5 sh -c 'python3 -I tools/str2ds.py "$0" "$1" --fps "$2" --base "$3" "$4" > /dev/null'
src="$DISC/PL1/ZMOVIE/R204C.STR.raw2352"
[ -f "$src" ] && python3 -I tools/str2ds.py "$src" $OUT/movie/r204l.bin --fps 10 > /dev/null

# what is spoken (whisper.cpp, as in build_assets.sh); a movie with the sound of one of Leon's gets its lines
mkdir -p $OUT/subs
python3 -I tools/subs2ds.py $OUT $OUT/subs/subs.txt build/claire/subs_work

python3 -I tools/claire_overlay.py $OUT build/ds nitrofiles/claire
du -sh nitrofiles nitrofiles/claire
