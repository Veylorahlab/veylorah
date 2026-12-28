#!/bin/sh
# Copyright (c) 2026, The Veylorah Project
#
# Constant-time test of the release Rust library under Valgrind memcheck (see ctime_test.c
# and classify.py).
#
# usage: tools/ct-valgrind/run.sh LIBRARY [N] [WORK_DIR]
#
#   LIBRARY   the static library, for example src/veylorah_rust/target/release/libveylorah_rust.a
#             (cargo build --release --locked in src/veylorah_rust)
#   N         random secrets per entry, on top of the 12 edge values (default 1000)
#
#   CT_ENTRIES  entries to run (default: all ten, as named in ctime_test.c)
#   CT_JOBS     entries run at the same time (default 2)
#
# First the positive control: a function that branches on a secret bit and indexes a table
# with a secret byte must be reported and classified as a leak, or the test is not working
# and the script fails. Then each entry, under memcheck, and its reports are classified.
# Exit status 0 only if the control was caught and no entry has a site classified LEAK.
set -eu

lib=$(cd "$(dirname "${1:?usage: run.sh LIBRARY [N] [WORK_DIR]}")" && pwd)/$(basename "$1")
n=${2:-1000}
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
work=${3:-$(mktemp -d)}
mkdir -p "$work"
[ -f "$lib" ] || { echo "no such library: $lib" >&2; exit 64; }
command -v valgrind >/dev/null || { echo "valgrind is not installed" >&2; exit 64; }
entries=${CT_ENTRIES:-"o_blind i_blind i_blind_blind c_blind selene_scalar_from_bytes selene_scalar_to_bytes blind_o_blind blind_i_blind blind_i_blind_blind blind_c_blind"}

# Not position independent, so that memcheck's addresses are the file's (classify.py). -O1
# keeps the control's branch a branch. The library is linked as built.
${CC:-cc} -std=c11 -O1 -g -no-pie -fno-pie -Wall -Wextra -I "$root/src/fcmp_pp/fcmp_pp_rust" \
  "$here/ctime_test.c" "$lib" -lpthread -ldl -lm -o "$work/ctime_test"
sha256sum "$lib"

vg="valgrind --tool=memcheck --error-exitcode=1 --track-origins=yes --num-callers=30 --error-limit=no"
classify="python3 -I $here/classify.py $work/ctime_test"

echo "== positive control"
if $vg "$work/ctime_test" control 100 > "$work/control.out" 2> "$work/control.vg"; then status=0; else status=$?; fi
cat "$work/control.out"
if $classify "$work/control.vg" > "$work/control.cls"; then cstatus=0; else cstatus=$?; fi
cat "$work/control.cls"
if [ "$status" -ne 1 ] || [ "$cstatus" -ne 1 ] || ! grep -q "^LEAK: 2 site" "$work/control.cls"; then
  echo "positive control NOT caught (valgrind $status, classify $cstatus): the test does not work" >&2
  exit 3
fi
echo "positive control caught: both its secret branch and its secret table index are LEAK"

echo "== entries, 12 edge values + $n random secrets each"
export vg classify work n
echo "$entries" | tr ' ' '\n' | grep . | xargs -P "${CT_JOBS:-2}" -I{} sh -c '
  e={}
  $vg "$work/ctime_test" "$e" "$n" > "$work/$e.out" 2> "$work/$e.vg" || true
  $classify "$work/$e.vg" > "$work/$e.cls" || true
'
failed=0
for e in $entries; do
  echo "-- $e"
  sed -n 2p "$work/$e.out" | sed 's/^/   /'
  tail -1 "$work/$e.cls" | sed 's/^/   /'
  if ! grep -q "results ok$" "$work/$e.out" || grep -q "^LEAK" "$work/$e.cls"; then
    failed=1
  fi
  # Sites other than overflow-check guards, in full.
  sed -n '/^LEAK\|^decision/,/^guard/p' "$work/$e.cls" | grep -v "^guard\|^summary" | sed 's/^/   /'
  # Guards, by function.
  awk '/^guard/{g=1;next} /^summary/{g=0} g && /^  0x/{sub(/^ *0x[0-9a-f]+ +[0-9]+ report\(s\) +/,""); print}' "$work/$e.cls" |
    sort | uniq -c | sed 's/^/   guard sites in /'
done
if [ "$failed" -ne 0 ]; then
  echo "FAILED: a secret-dependent branch or address that is neither a guard nor a listed decision (or a wrong result)"
  exit 1
fi
echo "PASSED: every report is an overflow/panic guard or a listed decision"
