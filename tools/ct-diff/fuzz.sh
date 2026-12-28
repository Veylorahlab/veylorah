#!/bin/sh
# Copyright (c) 2026, The Veylorah Project
#
# Abort test of one build of the release Rust library (see fuzz.c): every exported function
# diff.c compares, on edge values and random bytes, unfiltered.
#
# usage: tools/ct-diff/fuzz.sh LIBRARY WORK_DIR [N] [FUNCTION ...]
#
#   LIBRARY   a libveylorah_rust.a (cargo build --release --locked in src/veylorah_rust)
#   N         random inputs per function after the edge values (default 100000; the
#             blinders get N/50, the two slowest wallet functions N/10)
#
# Exit status 0 if no input ended the process.
set -eu

lib=$(cd "$(dirname "${1:?library}")" && pwd)/$(basename "$1")
work=${2:?work dir}
shift 2
n=${1:-100000}
[ $# -gt 0 ] && shift
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
mkdir -p "$work"

${CC:-cc} -std=gnu11 -O2 -Wall -Wextra -I "$root/src/fcmp_pp/fcmp_pp_rust" -I "$root/src/pq/pq_rust" \
  -I "$here" "$here/fuzz.c" "$lib" -lpthread -ldl -lm -o "$work/fuzz"
sha256sum "$lib"
# the library's panic messages go to stderr; the reports are on stdout
"$work/fuzz" "$n" "$@" 2> "$work/fuzz.stderr"
