#!/bin/sh
# Copyright (c) 2026, The Veylorah Project
#
# Constant-time check of the release Rust library through its exported C functions.
#
# usage: tools/ct-release/run.sh native|check LIBRARY [WORK_DIR]
#
#   LIBRARY   the static library a build of the node made, for example
#             build/src/fcmp_pp/fcmp_pp_rust/libfcmp_pp_rust.a. It must be an x86_64
#             Linux release build; the checker cannot analyse anything else here.
#   native    link the harness as an ordinary program and call every entry once. Shows
#             that the entries reach the library. Needs only a C compiler.
#   check     link the harness as a static, non-relocatable program and run BINSEC's
#             constant-time analysis from each entry. Needs `binsec` (0.8 or later) on
#             PATH. Exit status: 0 if every entry was analysed and found secure, 1 if any
#             entry leaks, 2 if none leaks but at least one could not be decided.
#
# What "secure" covers: no branch, memory address, division operand taken from the bytes
# of ct_secret on any path from the entry to its end, in the machine code of the library
# as linked, under two stated assumptions: every secret scalar is below 2**252 with its
# lowest bit set (harness.c), and Scalar::reduce returns such a scalar unchanged (the model
# below). What it does not cover: functions without an entry in harness.c (proving, in
# particular, which draws randomness from the operating system and is far beyond what
# the checker explores), other targets, and anything about the processor itself.
set -eu

mode=${1:?usage: run.sh native|check LIBRARY [WORK_DIR]}
lib=$(cd "$(dirname "${2:?library}")" && pwd)/$(basename "$2")
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
work=${3:-$(mktemp -d)}
mkdir -p "$work"
[ -f "$lib" ] || { echo "no such library: $lib" >&2; exit 64; }

include="-I $root/src/fcmp_pp/fcmp_pp_rust"
# harness.c supplies memcpy and friends itself and they must stay loops.
cflags="-std=c11 -O1 -Wall -Wextra -fno-builtin -fno-tree-loop-distribute-patterns"
libs="-lpthread -ldl -lm"

case $mode in
native)
  ${CC:-cc} $cflags -DCT_NATIVE $include "$here/harness.c" "$lib" $libs -o "$work/harness-native"
  "$work/harness-native"
  ;;
check)
  command -v binsec >/dev/null || { echo "binsec is not installed" >&2; exit 64; }
  # Static and not position independent: the checker needs absolute addresses.
  ${CC:-cc} $cflags -static -no-pie -fno-pie $include "$here/harness.c" "$lib" $libs -o "$work/harness"
  # Every allocated data section with an ordinary name, in file order.
  sections=$(readelf -S -W "$work/harness" | sed -n 's/^ *\[ *[0-9]*\] \(\.[A-Za-z0-9_.]*\) *\(PROGBITS\|NOBITS\|INIT_ARRAY\|FINI_ARRAY\) .* \(A\|WA\|AM\|AMS\) .*$/\1/p' | tr '\n' ' ' | sed 's/ $//; s/ /, /g')
  [ -n "$sections" ] || { echo "no data sections found in the harness" >&2; exit 64; }
  echo "sections loaded: $sections"
  # Scalar::reduce, called by the check that a secret scalar is canonical. Its result is
  # compared with its input and the outcome is branched on; the solver cannot settle that
  # comparison through the multiplications inside reduce in any useful time. Every scalar
  # the harness passes is below 2**252, under the group order, so reduce returns its input
  # unchanged: the model below lets reduce run (its own instructions are still checked) and
  # then writes its input to its output, which is the value it returned anyway.
  nm "$work/harness" > "$work/symbols.raw"
  nm -C "$work/harness" > "$work/symbols.demangled"
  reduce_sym=$(paste -d '\t' "$work/symbols.raw" "$work/symbols.demangled" |
    awk -F '\t' '$2 ~ / [Tt] <curve25519_dalek::scalar::Scalar>::reduce$/ { split($1, f, " "); print f[1], f[3]; exit }')
  if [ -n "$reduce_sym" ]; then
    reduce_addr=0x${reduce_sym%% *}
    reduce_name=${reduce_sym#* }
    echo "Scalar::reduce at $reduce_addr ($reduce_name): modelled"
    cat > "$work/reduce.model" <<EOF
ct_reduce_out<64> := 0
ct_reduce_in<64> := 0
hook $reduce_addr with
  ct_reduce_out := rdi
  ct_reduce_in := rsi
end
hook <$reduce_name> return with
  @[ct_reduce_out, 32] := @[ct_reduce_in, 32]
end
EOF
  else
    echo "Scalar::reduce is not a function of its own in this build: not modelled"
    echo "# Scalar::reduce: inlined in this build, not modelled" > "$work/reduce.model"
  fi
  entries=$(sed -n 's/^void \(checkct_[a-z_]*\)(void)$/\1/p; s/^BLIND_GETTER(\([a-z_]*\))$/checkct_\1/p; s/^BLIND_BLINDER(\([a-z_]*\),.*$/checkct_\1/p' "$here/harness.c")
  # CT_ONLY: a space-separated list of entries to analyse instead of all of them.
  if [ -n "${CT_ONLY:-}" ]; then
    for want in $CT_ONLY; do
      echo "$entries" | grep -qx "$want" || { echo "no such entry: $want" >&2; exit 64; }
    done
    entries=$CT_ONLY
  fi
  leaks=0
  unknown=0
  for entry in $entries; do
    script=$work/$entry.binsec
    sed "s/@ENTRY@/$entry/; s/@SECTIONS@/$sections/" "$here/entry.binsec" |
      sed "/^@REDUCE_MODEL@\$/{
r $work/reduce.model
d
}" > "$script"
    log=$work/$entry.log
    if timeout "${CT_TIMEOUT:-3600}" binsec -sse -checkct -sse-script "$script" -sse-depth "${CT_DEPTH:-100000000}" \
        "$work/harness" > "$log" 2>&1; then status=0; else status=$?; fi
    # BINSEC reports "secure" for a script it could not parse, having run nothing. A verdict
    # only counts if the analysis ran: no fatal error and at least one instruction visited.
    if grep -q "sse:fatal\|Fatal error" "$log"; then
      echo "undecided $entry (the analysis did not run; binsec exit status $status)"
      grep "fatal\|rror" "$log" | head -5 | sed 's/^/          /'
      unknown=1
    elif grep -q "Program status is : secure" "$log" &&
        grep -q "visited instructions (unrolled) *[1-9]" "$log"; then
      echo "secure    $entry"
    elif grep -q "Program status is : insecure" "$log"; then
      echo "INSECURE  $entry"
      grep -i "leak" "$log" | head -5
      leaks=1
    else
      echo "undecided $entry (binsec exit status $status)"
      grep -A6 "Exploration is incomplete\|rror" "$log" | head -12 | sed 's/^/          /'
      tail -3 "$log" | sed 's/^/          /'
      unknown=1
    fi
  done
  [ "$leaks" -eq 0 ] || exit 1
  [ "$unknown" -eq 0 ] || exit 2
  ;;
*)
  echo "usage: run.sh native|check LIBRARY [WORK_DIR]" >&2
  exit 64
  ;;
esac
