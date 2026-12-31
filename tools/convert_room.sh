#!/bin/sh
# Convert one room (RDT + BSS) into build/ds/. Called by build_assets.sh.
# Usage: tools/convert_room.sh <extracted disc dir> ROOM10A0
#        tools/convert_room.sh <disc 2 dir> ROOM10A1 PL1 <out dir> <work dir>  (tools/build_claire.sh)
set -e
DISC="$1"
RDT="$2"                                  # e.g. ROOM10A0 (stage 1, room 0x0A, Leon)
PL="${3:-PL0}"
OUT="${4:-build/ds}"
WORK="${5:-build}"
FILE="$DISC/$PL/RDT/$RDT.RDT"
SR=$(echo "$RDT" | sed 's/^ROOM\(...\).$/\1/')   # 10A
R="room$(echo "$SR" | tr A-F a-f)"        # BSS / background name, e.g. room10a
BSS="$DISC/COMMON/BSS/ROOM$SR.BSS"
LOWER="${R}0"                             # Claire's files are named like Leon's
# Leon's game starts in room 100; its spawn point should be in camera 2
SPAWN_CAM=0
[ "$SR" = 100 ] && SPAWN_CAM=2

if [ "$PL" = PL0 ]; then
    ./tools/bss2ppm "$BSS" "build/bg/$R" 2>/dev/null
    python3 -I tools/bssmask.py "$BSS" "build/mask/$R" > /dev/null
    python3 -I tools/bg2ds.py "build/bg/$R" build/ds/bg --rdt "$FILE" > /dev/null
fi
python3 -I tools/rdt2json.py "$FILE" "$WORK/room/$RDT.json" > /dev/null
python3 -I tools/room2ds.py "$WORK/room/$RDT.json" "$OUT/room/$LOWER.bin" "$SPAWN_CAM" > /dev/null
python3 -I tools/mask2ds.py "$WORK/room/$RDT.json" "build/mask/$R" "$OUT/mask/$R" > /dev/null
python3 -I tools/vab2ds.py "$FILE" "$OUT/sound/$LOWER.bin" --rdt > /dev/null
python3 -I tools/rbj2ds.py "$FILE" "$OUT/room/${LOWER}_rbj.bin" > /dev/null
python3 -I tools/blk2ds.py "$FILE" "$OUT/room/${LOWER}_blk.bin" > /dev/null
python3 -I tools/obj2ds.py "$FILE" "$OUT/room/${LOWER}_obj.bin" > /dev/null
python3 -I tools/resp2ds.py "$FILE" "$OUT/room/${LOWER}_esp.bin" > /dev/null
echo "$RDT ok"
