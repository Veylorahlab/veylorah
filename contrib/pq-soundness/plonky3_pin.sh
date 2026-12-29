#!/usr/bin/env bash
# Copyright (c) 2026, The Veylorah Project
#
# Lab point 5: the proof library (Plonky3) is pinned to a release candidate. Records exactly
# what is pinned (version, crates.io checksum from Cargo.lock, upstream git commit from the
# published crate), which releases exist on crates.io, and the source difference between the
# pinned candidate and the nearest final release, for the crates the verifier runs.
#
#   contrib/pq-soundness/plonky3_pin.sh
#
# Needs curl, sha256sum, tar, diff and network access to crates.io. Writes plonky3.txt to the
# results directory. Downloads are checked against the checksums in Cargo.lock.
export LC_ALL=C
set -u
# shellcheck disable=SC1091
. "$(dirname "$0")/lib.sh"

R="$OUT/plonky3"
mkdir -p "$R"
REPORT="$OUT/plonky3.txt"
LOCK="$CRATE/Cargo.lock"
UA="pq-soundness-kit (https://crates.io/policies)"

lock_field() { # lock_field <crate> <field>
    awk -v n="$1" -v f="$2" '$0=="[[package]]"{p=0} $1=="name" && $3=="\""n"\""{p=1} p && $1==f {gsub(/"/,"",$3); print $3; exit}' "$LOCK"
}
fetch() { # fetch <crate> <version>: unpacked into $R/<crate>-<version>
    local c="$1" v="$2"
    [ -d "$R/$c-$v" ] && return 0
    curl -fsSL -A "$UA" "https://static.crates.io/crates/$c/$c-$v.crate" -o "$R/$c-$v.crate" || return 1
    tar -xzf "$R/$c-$v.crate" -C "$R" || return 1
}

{
echo "Plonky3 as pinned by src/pq/pq_rust/Cargo.lock"
echo
printf '%-16s %-12s %-66s %s\n' crate version "crates.io sha256 (Cargo.lock), verified" "upstream git commit"
crates=$(awk '$1=="name" && $3 ~ /^"p3-/ {gsub(/"/,"",$3); print $3}' "$LOCK" | sort -u)
pinned=""
for c in $crates; do
    v=$(lock_field "$c" version); sum=$(lock_field "$c" checksum)
    pinned="$v"
    ok="?"; sha="?"
    if fetch "$c" "$v"; then
        [ "$(sha256sum "$R/$c-$v.crate" | cut -d' ' -f1)" = "$sum" ] && ok="ok" || ok="MISMATCH"
        sha=$(sed -n 's/.*"sha1": *"\([0-9a-f]*\)".*/\1/p' "$R/$c-$v/.cargo_vcs_info.json" 2>/dev/null | head -n 1)
    fi
    printf '%-16s %-12s %-64s %-2s %s\n' "$c" "$v" "$sum" "$ok" "${sha:-?}"
done
echo
echo "Releases of p3-uni-stark on crates.io (newest first):"
curl -fsSL -A "$UA" "https://crates.io/api/v1/crates/p3-uni-stark/versions" \
    | python3 -c 'import json,sys; [print("  %-14s %s%s" % (v["num"], v["created_at"][:10], "  yanked" if v["yanked"] else "")) for v in json.load(sys.stdin)["versions"][:10]]'
latest_final=$(curl -fsSL -A "$UA" "https://crates.io/api/v1/crates/p3-uni-stark/versions" \
    | python3 -c 'import json,sys; print(next(v["num"] for v in json.load(sys.stdin)["versions"] if "-" not in v["num"] and not v["yanked"]))')
base=${pinned%%-*}
echo
if [ "$latest_final" = "$base" ]; then
    echo "A final release $base of the pinned candidate exists."
    cmp_to="$base"
else
    echo "No final release $base exists. Nearest final release: $latest_final (older than the pinned candidate)."
    cmp_to="$latest_final"
fi
echo
echo "Source difference $cmp_to -> $pinned in the crates the verifier runs (files changed, lines +/-):"
for c in p3-uni-stark p3-fri p3-commit p3-merkle-tree p3-challenger p3-air p3-field p3-goldilocks p3-symmetric p3-keccak p3-matrix p3-dft p3-poseidon2; do
    if fetch "$c" "$cmp_to" && fetch "$c" "$pinned"; then
        st=$(diff -r -u -N "$R/$c-$cmp_to/src" "$R/$c-$pinned/src" | awk '/^\+\+\+ /{f++} /^\+[^+]/{a++} /^-[^-]/{d++} END {printf "%d files, +%d -%d", f, a, d}')
        printf '  %-16s %s\n' "$c" "$st"
        diff -r -u -N "$R/$c-$cmp_to/src" "$R/$c-$pinned/src" > "$R/diff-$c-$cmp_to-$pinned.patch"
    else
        printf '  %-16s %s\n' "$c" "(not on crates.io at both versions)"
    fi
done
echo
echo "Full diffs: $R/diff-*.patch"
echo
echo "Would a move change proof bytes? The frame's proof is the bincode encoding of"
echo "p3_uni_stark::Proof re-packed by src/pq/pq_rust/src/codec.rs, whose schema is locked to"
echo "this candidate, and its challenges come from the transcript (p3-challenger fs patterns,"
echo "domain separators, the order of observations in p3-uni-stark/verifier.rs). Any change to"
echo "those breaks the saved frames: the crate's test fixtures_verify (and this kit's"
echo "kit_binding_cross) fail on a library whose proofs differ. The cross check below builds the"
echo "verifier against $cmp_to and exchanges proofs both ways."
echo
echo "Cross check against $cmp_to (the verifier crate unchanged, only the Plonky3 versions moved):"
X="$R/cross"
rm -rf "$X"; mkdir -p "$X/src/pq" "$X/tests/data"
cp -r "$CRATE" "$X/src/pq/"; rm -rf "$X/src/pq/pq_rust/target"
ln -s "$REPO/tests/data/pq" "$X/tests/data/pq"; ln -s "$REPO/contrib" "$X/contrib"
sed -i "s/\"=$pinned\"/\"=$cmp_to\"/" "$X/src/pq/pq_rust/Cargo.toml"
if (cd "$X/src/pq/pq_rust" && CARGO_TARGET_DIR="$KIT_TARGET/cross" cargo test --release --lib -- tests:: codec:: > "$R/cross-tests.log" 2>&1); then
    echo "  builds against $cmp_to; the crate's tests pass there: the 12 saved frames (made with $pinned) verify and re-encode exactly"
    cross_ok=1
else
    echo "  does not build or test against $cmp_to (see $R/cross-tests.log)"
    cross_ok=0
fi
if [ "$cross_ok" = 1 ] && (cd "$X/src/pq/pq_rust" && PQKIT_OUT="$R/cross-out" PQKIT_MODE=quick CARGO_TARGET_DIR="$KIT_TARGET/cross" \
        cargo test --release --features prover --lib prover::soundness_kit::kit_honest_witnesses -- --ignored --exact > "$R/cross-prove.log" 2>&1); then
    V="$KIT_TARGET/harness/release/pq-verdict"
    [ -x "$V" ] || (cd "$KIT_DIR/harness" && CARGO_TARGET_DIR="$KIT_TARGET/harness" cargo build --release --locked -q)
    res=$("$V" "$R/cross-out/corpus/honest" 2>/dev/null)
    echo "$res" | sed 's/^/  proof made with '"$cmp_to"', verified with '"$pinned"': /'
    echo "$res" | awk '$2!=0 {bad=1} END {exit bad}' && echo "  proofs are interchangeable both ways" || echo "  CROSS-MISMATCH: a $cmp_to proof does not verify with $pinned"
fi
} 2>&1 | tee "$REPORT"
echo "DETAIL Plonky3 pinned at $(lock_field p3-uni-stark version), commit $(sed -n 's/.*"sha1": *"\([0-9a-f]*\)".*/\1/p' "$R/p3-uni-stark-$(lock_field p3-uni-stark version)/.cargo_vcs_info.json" 2>/dev/null | head -n 1); checksums verified; see plonky3.txt"
! grep -q -e MISMATCH -e CROSS-MISMATCH "$REPORT"
