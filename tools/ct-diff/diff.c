/* Copyright (c) 2026, The Veylorah Project
 *
 * Differential test of two builds of the release Rust library (libveylorah_rust.a): calls
 * the exported C functions on inputs generated from fixed seeds, and writes every return
 * code and every output byte to one file per function. Two builds that behave the same
 * write the same files; run.sh builds this program against each and compares the files
 * byte for byte.
 *
 * Inputs: for each function, first the edge values (see edge_init: 0, 1, 2, l-1, l, l+1,
 * 2^252, p-1, p, p+1, 2^255, all-0xff and their neighbours; l the Ed25519 group order, p =
 * 2^255-19), then random values from a per-function seed (splitmix64). Point inputs mix
 * valid points (k*G on Ed25519 from ed25519_points.h; the hash initialisation points of
 * Helios and Selene) with random bytes, which are mostly not points or not canonical.
 *
 * Outputs written per call: the return code (4 bytes, little endian), then the output
 * buffers, which are filled with 0xa5 before the call so that what a function leaves
 * untouched is compared too. Opaque objects (the blinded blinds) cannot be read through the
 * C interface: for those only the return code and whether an object came back are written.
 *
 * The blinders take an Ed25519 scalar as raw bytes; the wallet only passes them what a
 * getter returned, which is canonical. Older builds (every curve25519-dalek 4 build among
 * them) did not check it: given a non-canonical one (l itself: non-zero bytes, zero modulo
 * l; or one with the top bit set) they panicked inside the scalar multiplication or the
 * divisor and, as a panic cannot leave an `extern "C"` function, the process aborted. Builds
 * with the check in fcmp_pp_rust (blind_input_scalar) reject such a scalar (-2). So that any
 * two builds can be compared, the blinders get only scalars below l here: an input at or
 * above l has its top four bits cleared. run.sh calls each blinder on l, l with the top bit
 * set and all-0xff in both builds, with `diff --abort INPUT BLINDER`, and reports a return
 * or a panic for each. fuzz.c calls every function on unfiltered input.
 *
 * usage: diff OUT_DIR [N] [FUNCTION ...]
 *        diff --abort l|l_top|ff BLINDER   call one blinder with that scalar, print its return
 *   N         random inputs per function after the edge values (default 1000000)
 *   FUNCTION  run only these (names as printed); default all
 * Prints one line per function: name, number of calls.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fcmp++.h"
#include "veylorah_pq.h"
#include "veylorah_pq_wallet.h"

#include "ed25519_points.h"

/* --- random numbers ------------------------------------------------------------------ */

static uint64_t rng;

static uint64_t next(void)
{
  uint64_t z = (rng += 0x9e3779b97f4a7c15ull);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
  return z ^ (z >> 31);
}

static void fill(uint8_t *p, size_t n)
{
  while (n >= 8)
  {
    uint64_t v = next();
    memcpy(p, &v, 8);
    p += 8;
    n -= 8;
  }
  if (n)
  {
    uint64_t v = next();
    memcpy(p, &v, n);
  }
}

/* --- edge values --------------------------------------------------------------------- */

#define MAX_EDGE 64
static uint8_t edge[MAX_EDGE][32];
static size_t n_edge;

static const uint8_t L[32] = {0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7,
                              0xa2, 0xde, 0xf9, 0xde, 0x14, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
                              0, 0, 0, 0x10};

static void add_small(uint8_t v[32], int d)
{
  int carry = d;
  for (size_t i = 0; i < 32 && carry != 0; ++i)
  {
    int x = v[i] + carry;
    v[i] = (uint8_t)x;
    carry = x >> 8; /* arithmetic: -1 when borrowing */
  }
}

static void edge_add(const uint8_t v[32])
{
  if (n_edge < MAX_EDGE)
    memcpy(edge[n_edge++], v, 32);
}

static void edge_around(const uint8_t v[32])
{
  for (int d = -1; d <= 1; ++d)
  {
    uint8_t w[32];
    memcpy(w, v, 32);
    add_small(w, d);
    edge_add(w);
  }
}

static void edge_init(void)
{
  uint8_t v[32];
  memset(v, 0, 32);
  edge_add(v); /* 0 */
  v[0] = 1;
  edge_add(v); /* 1 */
  v[0] = 2;
  edge_add(v); /* 2 */
  edge_around(L); /* l-1, l, l+1 */
  memcpy(v, L, 32);
  v[31] |= 0x80;
  edge_add(v); /* l with the top bit set */
  memset(v, 0, 32);
  v[31] = 0x10;
  edge_around(v); /* 2^252 - 1, 2^252, 2^252 + 1 */
  memset(v, 0xff, 32);
  v[31] = 0x7f;
  v[0] = 0xed;
  edge_around(v); /* p - 1, p, p + 1 */
  memset(v, 0xff, 32);
  v[31] = 0x7f;
  edge_add(v); /* 2^255 - 1 */
  memset(v, 0, 32);
  v[31] = 0x80;
  edge_around(v); /* 2^255 - 1 again, 2^255, 2^255 + 1 */
  memset(v, 0xff, 32);
  edge_add(v); /* 2^256 - 1 */
  memset(v, 0xff, 32);
  v[31] = 0xff;
  v[0] = 0xec;
  edge_add(v); /* p - 1 with the top bit set */
  memset(v, 0x55, 32);
  edge_add(v);
  memset(v, 0xaa, 32);
  edge_add(v);
  memcpy(v, ed25519_points[0], 32);
  edge_add(v); /* the Ed25519 base point's encoding */
  memset(v, 0, 32);
  v[0] = 1;
  v[31] = 0x80;
  edge_add(v); /* identity with the sign bit set: non-canonical */
}

/* --- output -------------------------------------------------------------------------- */

static FILE *out;
static unsigned long calls;

static void put(const void *p, size_t n)
{
  if (fwrite(p, 1, n, out) != n)
  {
    perror("write");
    exit(2);
  }
}

static void put_status(int32_t s)
{
  uint8_t b[4] = {(uint8_t)s, (uint8_t)(s >> 8), (uint8_t)(s >> 16), (uint8_t)(s >> 24)};
  put(b, 4);
  ++calls;
}

#define POISON(x) memset(&(x), 0xa5, sizeof(x))

/* 32 input bytes for call k: an edge value first, random after. */
static void input32(unsigned long k, uint8_t v[32])
{
  if (k < n_edge)
    memcpy(v, edge[k], 32);
  else
    fill(v, 32);
}

/* A Selene scalar for building inputs: canonical (below 2^252) and fixed by the generator. */
static struct SeleneScalar some_selene_scalar(void)
{
  uint8_t b[32];
  struct SeleneScalar s;
  fill(b, 32);
  b[31] &= 0x0f;
  if (selene_scalar_from_bytes(b, &s) != 0)
    memset(&s, 0, sizeof s);
  return s;
}

static struct HeliosPoint some_helios_point(void)
{
  for (int tries = 0; tries < 64; ++tries)
  {
    uint8_t b[32];
    struct HeliosPoint p;
    fill(b, 32);
    if (helios_point_from_bytes(b, &p) == 0)
      return p;
  }
  return helios_hash_init_point();
}

static struct SelenePoint some_selene_point(void)
{
  for (int tries = 0; tries < 64; ++tries)
  {
    uint8_t b[32];
    struct SelenePoint p;
    fill(b, 32);
    if (selene_point_from_bytes(b, &p) == 0)
      return p;
  }
  return selene_hash_init_point();
}

static struct HeliosScalar some_helios_scalar(void)
{
  struct HeliosScalar s;
  if (selene_point_to_helios_scalar(some_selene_point(), &s) != 0)
    memset(&s, 0, sizeof s);
  return s;
}

/* --- functions ----------------------------------------------------------------------- */

static void f_selene_scalar_bytes(unsigned long k)
{
  uint8_t in[32], back[32];
  struct SeleneScalar s;
  input32(k, in);
  POISON(s);
  POISON(back);
  int32_t st = selene_scalar_from_bytes(in, &s);
  put_status(st);
  put(&s, sizeof s);
  if (st == 0)
    selene_scalar_to_bytes(&s, back);
  put(back, sizeof back);
}

static void f_helios_point_bytes(unsigned long k)
{
  uint8_t in[32], back[32];
  struct HeliosPoint p;
  input32(k, in);
  POISON(p);
  POISON(back);
  int32_t st = helios_point_from_bytes(in, &p);
  put_status(st);
  put(&p, sizeof p);
  if (st == 0)
    helios_point_to_bytes(&p, back);
  put(back, sizeof back);
}

static void f_selene_point_bytes(unsigned long k)
{
  uint8_t in[32], back[32];
  struct SelenePoint p;
  input32(k, in);
  POISON(p);
  POISON(back);
  int32_t st = selene_point_from_bytes(in, &p);
  put_status(st);
  put(&p, sizeof p);
  if (st == 0)
    selene_point_to_bytes(&p, back);
  put(back, sizeof back);
}

static void f_helios_point_to_selene_scalar(unsigned long k)
{
  uint8_t in[32], bytes[32];
  struct HeliosPoint p;
  struct SeleneScalar s;
  input32(k, in);
  if (helios_point_from_bytes(in, &p) != 0)
    p = (k & 1) ? helios_hash_init_point() : some_helios_point();
  POISON(s);
  POISON(bytes);
  int32_t st = helios_point_to_selene_scalar(p, &s);
  put_status(st);
  put(&s, sizeof s);
  if (st == 0)
    selene_scalar_to_bytes(&s, bytes);
  put(bytes, sizeof bytes);
}

static void f_selene_point_to_helios_scalar(unsigned long k)
{
  uint8_t in[32], bytes[32];
  struct SelenePoint p;
  struct HeliosScalar s;
  input32(k, in);
  if (selene_point_from_bytes(in, &p) != 0)
    p = (k & 1) ? selene_hash_init_point() : some_selene_point();
  POISON(s);
  POISON(bytes);
  int32_t st = selene_point_to_helios_scalar(p, &s);
  put_status(st);
  put(&s, sizeof s);
  if (st == 0)
    helios_scalar_to_bytes(&s, bytes);
  put(bytes, sizeof bytes);
}

/* A rerandomised output: valid points most of the time, scalars mostly canonical. */
static void record(unsigned long k, struct FcmpRerandomizedOutputCompressed *r)
{
  uint8_t *b = (uint8_t *)r;
  for (size_t i = 0; i < 4; ++i)
  {
    unsigned m = (unsigned)(next() & 7);
    if (k < n_edge || m < 6)
      memcpy(b + 32 * i, ed25519_points[next() & 255], 32);
    else if (m == 6)
      fill(b + 32 * i, 32);
    else
    {
      memset(b + 32 * i, 0, 32);
      b[32 * i] = 1; /* identity */
    }
  }
  for (size_t i = 0; i < 4; ++i)
  {
    uint8_t *s = b + 32 * (4 + i);
    if (k < n_edge)
    {
      memcpy(s, edge[(k + i) % n_edge], 32);
      continue;
    }
    unsigned m = (unsigned)(next() & 7);
    fill(s, 32);
    if (m < 5)
      s[31] &= 0x0f;
    else if (m == 6)
      memcpy(s, edge[next() % n_edge], 32);
    else if (m == 7)
      memset(s, 0, 32);
  }
}

#define GETTER(name)                                                             \
  static void f_##name(unsigned long k)                                          \
  {                                                                              \
    struct FcmpRerandomizedOutputCompressed r;                                   \
    struct SeleneScalar s;                                                       \
    record(k, &r);                                                               \
    POISON(s);                                                                   \
    put_status(name(&r, &s));                                                    \
    put(&s, sizeof s);                                                           \
  }
GETTER(o_blind)
GETTER(i_blind)
GETTER(i_blind_blind)
GETTER(c_blind)

/* v < l, as little-endian numbers */
static int below_l(const uint8_t v[32])
{
  for (int i = 31; i >= 0; --i)
    if (v[i] != L[i])
      return v[i] < L[i];
  return 0;
}

#define BLINDER(name, type, destroy)                                             \
  static void f_##name(unsigned long k)                                          \
  {                                                                              \
    uint8_t in[32];                                                              \
    struct SeleneScalar s;                                                       \
    struct type *o = NULL;                                                       \
    input32(k, in);                                                              \
    if (!below_l(in))                                                            \
      in[31] &= 0x0f; /* see the note at the top */                              \
    memcpy(&s, in, 32);                                                          \
    int32_t st = name(&s, &o);                                                   \
    put_status(st);                                                              \
    uint8_t got = o != NULL;                                                     \
    put(&got, 1);                                                                \
    if (o)                                                                       \
      destroy(o);                                                                \
  }
BLINDER(blind_o_blind, BlindedOBlindUnsafe, destroy_blinded_o_blind)
BLINDER(blind_i_blind, BlindedIBlindUnsafe, destroy_blinded_i_blind)
BLINDER(blind_i_blind_blind, BlindedIBlindBlindUnsafe, destroy_blinded_i_blind_blind)
BLINDER(blind_c_blind, BlindedCBlindUnsafe, destroy_blinded_c_blind)

static void f_hash_grow_selene(unsigned long k)
{
  struct SeleneScalar children[4];
  size_t n = 1 + (size_t)(next() & 3);
  for (size_t i = 0; i < n; ++i)
    children[i] = some_selene_scalar();
  struct SeleneScalar existing = (k & 1) ? some_selene_scalar() : selene_zero_scalar();
  struct SelenePoint h = (k % 3 == 0) ? selene_hash_init_point() : some_selene_point();
  uintptr_t offset = (uintptr_t)(next() % 8);
  struct SeleneScalarSlice slice = {children, n};
  struct SelenePoint result;
  uint8_t bytes[32];
  POISON(result);
  POISON(bytes);
  int32_t st = hash_grow_selene(h, offset, existing, slice, &result);
  put_status(st);
  put(&result, sizeof result);
  if (st == 0)
    selene_point_to_bytes(&result, bytes);
  put(bytes, sizeof bytes);
}

static void f_hash_grow_helios(unsigned long k)
{
  struct HeliosScalar children[4];
  size_t n = 1 + (size_t)(next() & 3);
  for (size_t i = 0; i < n; ++i)
    children[i] = some_helios_scalar();
  struct HeliosScalar existing = (k & 1) ? some_helios_scalar() : helios_zero_scalar();
  struct HeliosPoint h = (k % 3 == 0) ? helios_hash_init_point() : some_helios_point();
  uintptr_t offset = (uintptr_t)(next() % 8);
  struct HeliosScalarSlice slice = {children, n};
  struct HeliosPoint result;
  uint8_t bytes[32];
  POISON(result);
  POISON(bytes);
  int32_t st = hash_grow_helios(h, offset, existing, slice, &result);
  put_status(st);
  put(&result, sizeof result);
  if (st == 0)
    helios_point_to_bytes(&result, bytes);
  put(bytes, sizeof bytes);
}

/* Proof sizes for every (inputs, layers) in 1..1000 x 1..1000 (calls in that order). */
static void f_proof_sizes(unsigned long k)
{
  uintptr_t n = 1 + (uintptr_t)(k / 1000 % 1000), l = 1 + (uintptr_t)(k % 1000);
  uint64_t a = membership_proof_size(n, l), b = fcmp_pp_proof_size(n, l);
  put_status(0);
  put(&a, 8);
  put(&b, 8);
}

static const uint8_t NET[VEY_PQ_NETWORK_TAG_LEN] = {'V', 'E', 'Y', 'T', 'E', 'S', 'T', '1'};

static void f_pq_tree_parent(unsigned long k)
{
  uint8_t a[32], b[32], o[32];
  input32(k, a);
  input32(k >= n_edge ? k : (k + 1) % n_edge, b);
  if (k >= n_edge && (next() & 1))
  {
    for (int i = 7; i < 32; i += 8) /* four little-endian u64 limbs, made small (canonical) */
      a[i] &= 0x7f, b[i] &= 0x7f;
  }
  POISON(o);
  put_status(vey_pq_tree_parent(a, b, o));
  put(o, 32);
}

static void f_pq_note_leaf(unsigned long k)
{
  uint8_t a[32], o[32];
  input32(k, a);
  if (k >= n_edge && (next() & 1))
    for (int i = 7; i < 32; i += 8)
      a[i] &= 0x7f;
  uint64_t amount = k < n_edge ? (uint64_t)k - 1 : next();
  POISON(o);
  put_status(vey_pq_note_leaf(a, amount, o));
  put(o, 32);
}

static void f_pq_withdrawal_context(unsigned long k)
{
  uint8_t desc[VEY_PQ_WITHDRAWAL_LEN + 8], o[VEY_PQ_CONTEXT_LEN];
  fill(desc, sizeof desc);
  uint8_t profile = (k % 5 == 4) ? (uint8_t)next() : (k & 1 ? VEY_PQ_PROFILE_A8 : VEY_PQ_PROFILE_A9);
  size_t len = (k % 7 == 6) ? (size_t)(next() % sizeof desc) : VEY_PQ_WITHDRAWAL_LEN;
  POISON(o);
  put_status(vey_pq_withdrawal_context(profile, NET, desc, len, o));
  put(o, sizeof o);
}

static void f_pq_wallet_address(unsigned long k)
{
  uint8_t seed[32], o[VEY_PQ_ADDRESS_LEN];
  input32(k, seed);
  POISON(o);
  put_status(vey_pq_wallet_address(seed, o));
  put(o, sizeof o);
}

static void f_pq_wallet_deposit(unsigned long k)
{
  uint8_t seed[32], nonce[32], opening[32];
  input32(k, seed);
  uint64_t counter = k < n_edge ? (uint64_t)k * 0x0123456789abcdefull : next();
  POISON(nonce);
  POISON(opening);
  put_status(vey_pq_wallet_deposit(seed, counter, nonce, opening));
  put(nonce, 32);
  put(opening, 32);
}

static void f_pq_wallet_tag(unsigned long k)
{
  uint8_t seed[32], leaf[32], tag[32];
  input32(k, seed);
  fill(leaf, 32);
  if (next() & 1)
    for (int i = 7; i < 32; i += 8)
      leaf[i] &= 0x7f;
  POISON(tag);
  put_status(vey_pq_wallet_tag(seed, leaf, tag));
  put(tag, 32);
}

/* Random packets: the X25519 and ML-KEM decapsulation run, then the packet is refused. */
static void f_pq_wallet_receive(unsigned long k)
{
  uint8_t seed[32], magic[16], packet[VEY_PQ_PACKET_LEN], commitment[32], nonce[32];
  uint64_t amount;
  input32(k, seed);
  fill(magic, sizeof magic);
  fill(packet, sizeof packet);
  fill(commitment, sizeof commitment);
  POISON(nonce);
  POISON(amount);
  put_status(vey_pq_wallet_receive(seed, magic, packet, commitment, nonce, &amount));
  put(nonce, 32);
  put(&amount, 8);
}

static void f_pq_wallet_root(unsigned long k)
{
  uint8_t leaves[32 * 9], root[32];
  uint64_t count = k % 10;
  fill(leaves, sizeof leaves);
  if (k & 1)
    for (size_t i = 7; i < sizeof leaves; i += 8)
      leaves[i] &= 0x7f;
  POISON(root);
  put_status(vey_pq_wallet_root(count ? leaves : NULL, count, root));
  put(root, 32);
}

static const struct
{
  const char *name;
  void (*fn)(unsigned long);
  int fixed; /* number of calls fixed by the function, not by N */
} functions[] = {
  {"selene_scalar_from_to_bytes", f_selene_scalar_bytes, 0},
  {"helios_point_from_to_bytes", f_helios_point_bytes, 0},
  {"selene_point_from_to_bytes", f_selene_point_bytes, 0},
  {"helios_point_to_selene_scalar", f_helios_point_to_selene_scalar, 0},
  {"selene_point_to_helios_scalar", f_selene_point_to_helios_scalar, 0},
  {"o_blind", f_o_blind, 0},
  {"i_blind", f_i_blind, 0},
  {"i_blind_blind", f_i_blind_blind, 0},
  {"c_blind", f_c_blind, 0},
  {"blind_o_blind", f_blind_o_blind, 0},
  {"blind_i_blind", f_blind_i_blind, 0},
  {"blind_i_blind_blind", f_blind_i_blind_blind, 0},
  {"blind_c_blind", f_blind_c_blind, 0},
  {"hash_grow_selene", f_hash_grow_selene, 0},
  {"hash_grow_helios", f_hash_grow_helios, 0},
  {"proof_sizes", f_proof_sizes, 1000000},
  {"pq_tree_parent", f_pq_tree_parent, 0},
  {"pq_note_leaf", f_pq_note_leaf, 0},
  {"pq_withdrawal_context", f_pq_withdrawal_context, 0},
  {"pq_wallet_address", f_pq_wallet_address, 0},
  {"pq_wallet_deposit", f_pq_wallet_deposit, 0},
  {"pq_wallet_tag", f_pq_wallet_tag, 0},
  {"pq_wallet_receive", f_pq_wallet_receive, 0},
  {"pq_wallet_root", f_pq_wallet_root, 0},
};

int main(int argc, char **argv)
{
  if (argc < 2)
  {
    fprintf(stderr, "usage: diff OUT_DIR [N] [FUNCTION ...]\n");
    return 64;
  }
  if (strcmp(argv[1], "--abort") == 0 && argc > 3)
  {
    struct SeleneScalar s;
    uint8_t v[32];
    memcpy(v, L, 32);
    if (strcmp(argv[2], "l_top") == 0)
      v[31] |= 0x80;
    else if (strcmp(argv[2], "ff") == 0)
      memset(v, 0xff, 32);
    memcpy(&s, v, 32);
    argv[2] = argv[3];
    void *o = NULL;
    int st = strcmp(argv[2], "blind_o_blind") == 0 ? blind_o_blind(&s, (struct BlindedOBlindUnsafe **)&o)
           : strcmp(argv[2], "blind_i_blind") == 0 ? blind_i_blind(&s, (struct BlindedIBlindUnsafe **)&o)
           : strcmp(argv[2], "blind_i_blind_blind") == 0 ? blind_i_blind_blind(&s, (struct BlindedIBlindBlindUnsafe **)&o)
           : blind_c_blind(&s, (struct BlindedCBlindUnsafe **)&o);
    printf("returned %d\n", st);
    return 0;
  }
  unsigned long n = argc > 2 ? strtoul(argv[2], NULL, 10) : 1000000;
  edge_init();
  for (size_t f = 0; f < sizeof functions / sizeof functions[0]; ++f)
  {
    int wanted = argc <= 3;
    for (int a = 3; a < argc; ++a)
      wanted |= strcmp(argv[a], functions[f].name) == 0;
    if (!wanted)
      continue;
    char path[4096];
    snprintf(path, sizeof path, "%s/%s.bin", argv[1], functions[f].name);
    out = fopen(path, "wb");
    if (!out)
    {
      perror(path);
      return 2;
    }
    /* a seed per function, the same in every build */
    rng = 0x5665796c6f726168ull ^ ((uint64_t)(f + 1) * 0x100000001b3ull);
    calls = 0;
    unsigned long total = functions[f].fixed ? (unsigned long)functions[f].fixed : n_edge + n;
    int trace = getenv("CT_DIFF_TRACE") != NULL;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (unsigned long k = 0; k < total; ++k)
    {
      if (trace)
        fprintf(stderr, "%s %lu\n", functions[f].name, k);
      functions[f].fn(k);
    }
    fclose(out);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("%-32s %lu\n", functions[f].name, calls);
    fprintf(stderr, "%-32s %.1f s\n", functions[f].name,
            (double)(t1.tv_sec - t0.tv_sec) + 1e-9 * (double)(t1.tv_nsec - t0.tv_nsec));
    fflush(stdout);
  }
  return 0;
}
