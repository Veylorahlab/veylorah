#!/bin/sh
# Copyright (c) 2026, The Veylorah Project
#
# Byte-for-byte differential test of two builds of the release Rust library (see diff.c).
#
# usage: tools/ct-diff/run.sh LIBRARY_A LIBRARY_B WORK_DIR [N] [N_BLINDERS]
#
#   LIBRARY_A, LIBRARY_B  two libveylorah_rust.a (cargo build --release --locked in
#                         src/veylorah_rust of each tree)
#   N                     random inputs per function after the edge values (default 1000000)
#   N_BLINDERS            the same for the four blinders, about 20 ms a call (default 20000)
#
# Both programs are built from this tree's diff.c and headers. Every output file is
# compared with sha256sum and cmp. The blinders are also called on three non-canonical
# scalars in both builds: a build either rejects them (returns -2) or, before the fix in the
# FFI layer, aborts with a panic. Exit status 0 if every file is identical and, for each of
# those calls, both builds do the same or one rejects where the other aborts.
set -eu

a=$(cd "$(dirname "${1:?library A}")" && pwd)/$(basename "$1")
b=$(cd "$(dirname "${2:?library B}")" && pwd)/$(basename "$2")
work=${3:?work dir}
n=${4:-1000000}
nb=${5:-20000}
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
mkdir -p "$work/a" "$work/b"

cflags="-std=gnu11 -O2 -Wall -Wextra -I $root/src/fcmp_pp/fcmp_pp_rust -I $root/src/pq/pq_rust -I $here"
${CC:-cc} $cflags "$here/diff.c" "$a" -lpthread -ldl -lm -o "$work/diff-a"
${CC:-cc} $cflags "$here/diff.c" "$b" -lpthread -ldl -lm -o "$work/diff-b"
sha256sum "$a" "$b"

blinders="blind_o_blind blind_i_blind blind_i_blind_blind blind_c_blind"
others="selene_scalar_from_to_bytes helios_point_from_to_bytes selene_point_from_to_bytes
  helios_point_to_selene_scalar selene_point_to_helios_scalar o_blind i_blind i_blind_blind c_blind
  hash_grow_selene hash_grow_helios proof_sizes pq_tree_parent pq_note_leaf pq_withdrawal_context
  pq_wallet_address pq_wallet_deposit pq_wallet_tag pq_wallet_receive pq_wallet_root"

for side in a b; do
  ( "$work/diff-$side" "$work/$side" "$n" $others > "$work/$side.calls" 2> "$work/$side.time"
    "$work/diff-$side" "$work/$side" "$nb" $blinders >> "$work/$side.calls" 2>> "$work/$side.time" ) &
done
wait
cmp "$work/a.calls" "$work/b.calls" || { echo "the two runs made different numbers of calls" >&2; exit 1; }

failed=0
printf '%-32s %10s  %-64s %s\n' function calls "sha256 (both)" result
while read -r f count; do
  ha=$(sha256sum < "$work/a/$f.bin" | cut -d' ' -f1)
  hb=$(sha256sum < "$work/b/$f.bin" | cut -d' ' -f1)
  if cmp -s "$work/a/$f.bin" "$work/b/$f.bin" && [ "$ha" = "$hb" ]; then
    printf '%-32s %10s  %s identical (%s bytes)\n' "$f" "$count" "$ha" "$(wc -c < "$work/a/$f.bin")"
  else
    printf '%-32s %10s  DIFFERENT: %s vs %s\n' "$f" "$count" "$ha" "$hb"
    cmp "$work/a/$f.bin" "$work/b/$f.bin" | head -1 || true
    failed=1
  fi
done < "$work/a.calls"

echo "blinders given a non-canonical scalar (-2: rejected):"
for v in l l_top ff; do
  for f in $blinders; do
    ra=$( ("$work/diff-a" --abort "$v" "$f" 2>&1) 2>/dev/null | grep -o "returned -*[0-9]*\|panicked at [^ ]*" | head -1 || true)
    rb=$( ("$work/diff-b" --abort "$v" "$f" 2>&1) 2>/dev/null | grep -o "returned -*[0-9]*\|panicked at [^ ]*" | head -1 || true)
    # the crate's path differs between the trees: keep the crate's directory onwards
    ra=$(echo "$ra" | sed 's|panicked at .*/crypto/|panic in crypto/|; s|:$||')
    rb=$(echo "$rb" | sed 's|panicked at .*/crypto/|panic in crypto/|; s|:$||')
    if [ "$ra" = "$rb" ]; then
      same=same
    elif [ "$ra" = "returned -2" ] && [ "${rb#panic}" != "$rb" ]; then
      same="rejected in A, abort in B"
    elif [ "$rb" = "returned -2" ] && [ "${ra#panic}" != "$ra" ]; then
      same="rejected in B, abort in A"
    else
      same=DIFFERENT
      failed=1
    fi
    printf '  %-6s %-20s A: %-40s B: %-40s %s\n' "$v" "$f" "${ra:-none}" "${rb:-none}" "$same"
  done
done
[ "$failed" -eq 0 ] && echo "PASSED: every output identical" || echo "FAILED"
exit "$failed"
