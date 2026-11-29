#!/bin/bash
# run_xmrig.sh XMRIG_BIN MODE(light|fast) TAG [extra xmrig args]
BIN=$1; MODE=$2; TAG=$3; shift 3
SEED=23b3d324b6e2f23541d3d6af0686acfaff7bb44ac98442d5f8ccd17952746ebc
BLOB=1112e29f99d806ddddc0226e0a20340d95e3494ca41deb71926713985a709c514253edf3e51c5700000000e6735a28a50df6b8bd8be71d19396b9fa2e6327dd427454cc1c4dde2371805f401
PORT=$((49880 + RANDOM % 100)); OUT=sub-$TAG.jsonl; rm -f $OUT
SEED=${SEED_OVERRIDE:-$SEED}; ALGO=${ALGO:-rx/2}; HEIGHT=${HEIGHT:-120}
python3 -I stubpoolN.py $PORT $BLOB $SEED $ALGO $HEIGHT $OUT & SP=$!
sleep 1
timeout 600 $BIN -o 127.0.0.1:$PORT -u x -p x --algo $ALGO --randomx-mode=$MODE -t 1 --no-color --donate-level 0 --randomx-no-numa --log-file xmrig-$TAG.log "$@" > /dev/null 2>&1 & XP=$!
for _ in $(seq 1 590); do [ -s "$OUT" ] && [ "$(wc -l < "$OUT")" -ge "${NSUB:-3}" ] && break; sleep 1; done
kill $XP 2>/dev/null; wait $SP 2>/dev/null; kill $SP 2>/dev/null
cat $OUT
