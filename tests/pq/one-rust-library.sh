#!/bin/sh
# Copyright (c) 2026, The Veylorah Project
#
# Builds the one Rust static library of the tree (src/veylorah_rust: the FCMP++ code and
# the PQ payment verifier) with cargo, links a C program against it and runs it: one call
# into the FCMP++ code, a valid frame, a tampered frame and the verifier's start-up check,
# which fails if a panic inside the library would stop the process instead of rejecting.
#
# usage: tests/pq/one-rust-library.sh WORK_DIR
#   WORK_DIR is where cargo builds (it is created if missing).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
mkdir -p "$1"
build=$(cd "$1" && pwd)

(cd "$root/src/veylorah_rust" && CARGO_TARGET_DIR="$build" cargo build --release --locked --quiet) >&2
lib=$build/release/libveylorah_rust.a

src=$(mktemp --suffix=.c)
bin=$(mktemp)
trap 'rm -f "$src" "$bin"' EXIT
cat > "$src" <<'C'
#include <stdio.h>
#include "fcmp++.h"
#include "veylorah_pq.h"
int main(int argc, char **argv)
{
  static unsigned char frame[VEY_PQ_FRAME_LEN_A8];
  struct SeleneScalar zero = selene_zero_scalar();
  FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
  (void)zero;
  if (!f || fread(frame, 1, sizeof frame, f) != sizeof frame)
    return 2;
  fclose(f);
  int valid = vey_pq_verify(VEY_PQ_PROFILE_A8, (const uint8_t *)"SYNTH001", frame, sizeof frame, NULL);
  frame[300] ^= 1;
  int tampered = vey_pq_verify(VEY_PQ_PROFILE_A8, (const uint8_t *)"SYNTH001", frame, sizeof frame, NULL);
  int selftest = vey_pq_selftest();
  printf("valid=%d tampered=%d selftest=%d\n", valid, tampered, selftest);
  return !(valid == VEY_PQ_OK && tampered == VEY_PQ_REJECT_PROOF && selftest == VEY_PQ_OK);
}
C

${CC:-cc} -std=c11 -Wall -Wextra -Werror -O2 -I "$root/src/fcmp_pp/fcmp_pp_rust" -I "$root/src/pq/pq_rust" \
  "$src" "$lib" -lpthread -ldl -lm -o "$bin"
"$bin" "$root/tests/data/pq/two.a8"
echo "one Rust library: ok"
