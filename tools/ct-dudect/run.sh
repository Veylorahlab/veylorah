#!/bin/sh
# Copyright (c) 2026, The Veylorah Project
#
# Timing-leakage test (dudect) of the four FCMP++ blinding getters, and on request the four
# blinders; see dudect_test.c.
#
# usage: tools/ct-dudect/run.sh LIBRARY [MEASUREMENTS] [WORK_DIR]
#
#   LIBRARY       the static library, for example src/veylorah_rust/target/release/libveylorah_rust.a
#   MEASUREMENTS  per getter (default 10000000)
#
#   CT_GETTERS    getters to run (default: all four); blinders (blind_o_blind,
#                 blind_i_blind, blind_i_blind_blind, blind_c_blind) may be named too, at
#                 about 20 ms a measurement (for example MEASUREMENTS 30000)
#   CT_FIXED      the fixed secret of class 0: one (default) or max
#
# The two positive controls run first and must show leakage, or the script fails. Then each
# getter; the script fails if any getter's largest |t| reaches 4.5. Pinned to one processor
# when taskset is available.
set -eu

lib=$(cd "$(dirname "${1:?usage: run.sh LIBRARY [MEASUREMENTS] [WORK_DIR]}")" && pwd)/$(basename "$1")
m=${2:-10000000}
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
work=${3:-$(mktemp -d)}
mkdir -p "$work"
[ -f "$lib" ] || { echo "no such library: $lib" >&2; exit 64; }

${CC:-cc} -std=gnu11 -O2 -Wall -Wextra -I "$root/src/fcmp_pp/fcmp_pp_rust" -I "$here" \
  "$here/dudect_test.c" "$lib" -lpthread -ldl -lm -o "$work/dudect_test"
sha256sum "$lib"
pin=""
command -v taskset >/dev/null && pin="taskset -c ${CT_CPU:-0}"

for control in control control_small; do
  if $pin "$work/dudect_test" "$control" 4000000 > "$work/$control.log"; then
    echo "positive control $control NOT caught: the test does not work" >&2
    tail -3 "$work/$control.log" >&2
    exit 3
  fi
  grep "^RESULT" "$work/$control.log"
done

failed=0
for g in ${CT_GETTERS:-o_blind i_blind i_blind_blind c_blind}; do
  if $pin "$work/dudect_test" "$g" "$m" "${CT_FIXED:-one}" > "$work/$g.log"; then :; else failed=1; fi
  grep "^RESULT" "$work/$g.log" || { tail -3 "$work/$g.log"; failed=1; }
done
[ "$failed" -eq 0 ] && echo "PASSED: no getter shows timing leakage (max |t| < 4.5)" || echo "FAILED"
exit "$failed"
