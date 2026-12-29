/* Copyright (c) 2026, The Veylorah Project
 *
 * Abort test of the release Rust library's exported C functions (the functions diff.c
 * compares): every function is called on hostile input, and the program reports every
 * input that ends the process instead of returning.
 *
 * Inputs, per function: first the edge values of diff.c (0, 1, 2, l-1, l, l+1, l with the
 * top bit set, 2^252, p-1, p, p+1, 2^255, all-0xff and their neighbours), then random bytes
 * from a fixed seed. Unlike diff.c nothing is filtered: the blinders get every 32-byte
 * value, the getters every 256-byte record, the point and scalar values passed by value
 * get random bytes (not only values the library made), hash_grow gets any offset and up to
 * four children, the proof sizes any two numbers. Pointer arguments always point at buffers
 * of the documented size: a null or short buffer is outside the C interface.
 *
 * Each function runs in a child process. The current input is kept in memory shared with
 * the parent; when the child dies (abort, signal) the parent prints the function, the call
 * number and the input, and starts a new child after that call.
 *
 * usage: fuzz [N] [FUNCTION ...]
 *   N         random inputs per function after the edge values (default 100000)
 *   FUNCTION  run only these (names as printed); default all
 * Prints one line per function: name, calls, inputs that ended the process.
 * Exit status: 0 if no input ended the process, 1 otherwise.
 */
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "fcmp++.h"
#include "veylorah_pq.h"
#include "veylorah_pq_wallet.h"

#include "ed25519_points.h"

/* --- random numbers and edge values (as in diff.c) ------------------------------------ */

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
    carry = x >> 8;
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
  edge_add(v);
  v[0] = 1;
  edge_add(v);
  v[0] = 2;
  edge_add(v);
  edge_around(L);
  memcpy(v, L, 32);
  v[31] |= 0x80;
  edge_add(v);
  memset(v, 0, 32);
  v[31] = 0x10;
  edge_around(v);
  memset(v, 0xff, 32);
  v[31] = 0x7f;
  v[0] = 0xed;
  edge_around(v);
  memset(v, 0xff, 32);
  v[31] = 0x7f;
  edge_add(v);
  memset(v, 0, 32);
  v[31] = 0x80;
  edge_around(v);
  memset(v, 0xff, 32);
  edge_add(v);
  memset(v, 0xff, 32);
  v[31] = 0xff;
  v[0] = 0xec;
  edge_add(v);
  memset(v, 0x55, 32);
  edge_add(v);
  memset(v, 0xaa, 32);
  edge_add(v);
  memcpy(v, ed25519_points[0], 32);
  edge_add(v);
  memset(v, 0, 32);
  v[0] = 1;
  v[31] = 0x80;
  edge_add(v);
}

/* --- the input of the current call, shared with the parent ---------------------------- */

#define MAX_INPUT 2048
struct shared
{
  unsigned long k;
  size_t len;
  uint8_t input[MAX_INPUT];
};
static struct shared *sh;

/* Records the input of the call about to be made (bytes the function reads, by value or
 * through a pointer). */
static void note(const void *p, size_t n)
{
  if (sh->len + n <= MAX_INPUT)
  {
    memcpy(sh->input + sh->len, p, n);
    sh->len += n;
  }
}

/* 32 bytes for call k: an edge value first, then random bytes, an edge value or a mix. */
static void input32(unsigned long k, uint8_t v[32])
{
  if (k < n_edge)
  {
    memcpy(v, edge[k], 32);
    return;
  }
  switch (next() & 3)
  {
  case 0:
    memcpy(v, edge[next() % n_edge], 32);
    break;
  case 1:
    memcpy(v, ed25519_points[next() & 255], 32);
    break;
  default:
    fill(v, 32);
  }
}

static volatile uint64_t sink;

/* --- functions ----------------------------------------------------------------------- */

#define FROM_TO_BYTES(fname, from, to, T)                                        \
  static void fname(unsigned long k)                                             \
  {                                                                              \
    uint8_t in[32], back[32];                                                    \
    T x;                                                                         \
    input32(k, in);                                                              \
    note(in, 32);                                                                \
    if (from(in, &x) == 0)                                                       \
      to(&x, back);                                                              \
    sink += back[0];                                                             \
  }
FROM_TO_BYTES(f_selene_scalar_bytes, selene_scalar_from_bytes, selene_scalar_to_bytes, struct SeleneScalar)
FROM_TO_BYTES(f_selene_point_bytes, selene_point_from_bytes, selene_point_to_bytes, struct SelenePoint)
FROM_TO_BYTES(f_helios_point_bytes, helios_point_from_bytes, helios_point_to_bytes, struct HeliosPoint)

/* fcmp++.h has no helios_scalar_from_bytes: a Helios scalar is the x coordinate of a
 * Selene point. */
static int helios_scalar_from_point_bytes(const uint8_t b[32], struct HeliosScalar *s)
{
  struct SelenePoint p;
  if (selene_point_from_bytes(b, &p) != 0)
    return -1;
  return selene_point_to_helios_scalar(p, s);
}

/* A value passed by value: random bytes, or bytes the library made from 32 input bytes. */
#define RAW(T, x, from)                                                          \
  do                                                                             \
  {                                                                              \
    uint8_t b_[32];                                                              \
    input32(k, b_);                                                              \
    if ((next() & 1) || from(b_, &(x)) != 0)                                     \
      fill((uint8_t *)&(x), sizeof(x));                                          \
  } while (0)

#define TO_BYTES_RAW(fname, to, T, from)                                         \
  static void fname(unsigned long k)                                             \
  {                                                                              \
    T x;                                                                         \
    uint8_t out[32];                                                             \
    RAW(T, x, from);                                                             \
    note(&x, sizeof x);                                                          \
    to(&x, out);                                                                 \
    sink += out[0];                                                              \
  }
TO_BYTES_RAW(f_selene_scalar_to_bytes_raw, selene_scalar_to_bytes, struct SeleneScalar, selene_scalar_from_bytes)
TO_BYTES_RAW(f_helios_scalar_to_bytes_raw, helios_scalar_to_bytes, struct HeliosScalar, helios_scalar_from_point_bytes)
TO_BYTES_RAW(f_selene_point_to_bytes_raw, selene_point_to_bytes, struct SelenePoint, selene_point_from_bytes)
TO_BYTES_RAW(f_helios_point_to_bytes_raw, helios_point_to_bytes, struct HeliosPoint, helios_point_from_bytes)

static void f_helios_point_to_selene_scalar(unsigned long k)
{
  struct HeliosPoint p;
  struct SeleneScalar s;
  RAW(struct HeliosPoint, p, helios_point_from_bytes);
  note(&p, sizeof p);
  sink += (uint64_t)helios_point_to_selene_scalar(p, &s);
}

static void f_selene_point_to_helios_scalar(unsigned long k)
{
  struct SelenePoint p;
  struct HeliosScalar s;
  RAW(struct SelenePoint, p, selene_point_from_bytes);
  note(&p, sizeof p);
  sink += (uint64_t)selene_point_to_helios_scalar(p, &s);
}

/* A rerandomised output record: each of the eight 32-byte fields any input32 value. */
#define GETTER(name)                                                             \
  static void f_##name(unsigned long k)                                          \
  {                                                                              \
    struct FcmpRerandomizedOutputCompressed r;                                   \
    struct SeleneScalar s;                                                       \
    uint8_t *b = (uint8_t *)&r;                                                  \
    for (size_t i = 0; i < 8; ++i)                                               \
      input32(k < n_edge ? (k + i) % n_edge : k, b + 32 * i);                    \
    note(&r, sizeof r);                                                          \
    sink += (uint64_t)name(&r, &s);                                              \
  }
GETTER(o_blind)
GETTER(i_blind)
GETTER(i_blind_blind)
GETTER(c_blind)

#define BLINDER(name, type, destroy)                                             \
  static void f_##name(unsigned long k)                                          \
  {                                                                              \
    struct SeleneScalar s;                                                       \
    struct type *o = NULL;                                                       \
    memset(&s, 0, sizeof s);                                                     \
    input32(k, (uint8_t *)&s);                                                   \
    note(&s, 32);                                                                \
    int32_t st = name(&s, &o);                                                   \
    if (o)                                                                       \
      destroy(o);                                                                \
    sink += (uint64_t)st;                                                        \
  }
BLINDER(blind_o_blind, BlindedOBlindUnsafe, destroy_blinded_o_blind)
BLINDER(blind_i_blind, BlindedIBlindUnsafe, destroy_blinded_i_blind)
BLINDER(blind_i_blind_blind, BlindedIBlindBlindUnsafe, destroy_blinded_i_blind_blind)
BLINDER(blind_c_blind, BlindedCBlindUnsafe, destroy_blinded_c_blind)

static uintptr_t any_size(void)
{
  switch (next() & 7)
  {
  case 0:
    return 0;
  case 1:
    return (uintptr_t)-1 - (next() & 3);
  case 2:
    return (uintptr_t)1 << (next() % (8 * sizeof(uintptr_t)));
  case 3:
    return (uintptr_t)next();
  default:
    return (uintptr_t)(next() % 300);
  }
}

#define HASH_GROW(fname, fn, P, S, Slice, pfrom, sfrom)                          \
  static void fname(unsigned long k)                                             \
  {                                                                              \
    S children[4], existing;                                                     \
    P h, result;                                                                 \
    size_t n = (size_t)(next() % 5);                                             \
    for (size_t i = 0; i < n; ++i)                                               \
      RAW(S, children[i], sfrom);                                                \
    RAW(S, existing, sfrom);                                                     \
    RAW(P, h, pfrom);                                                            \
    uintptr_t offset = any_size();                                               \
    struct Slice slice = {n ? children : NULL, n};                               \
    note(&h, sizeof h);                                                          \
    note(&offset, sizeof offset);                                                \
    note(&existing, sizeof existing);                                            \
    note(&n, sizeof n);                                                          \
    note(children, n * sizeof children[0]);                                      \
    sink += (uint64_t)fn(h, offset, existing, slice, &result);                   \
  }
HASH_GROW(f_hash_grow_selene, hash_grow_selene, struct SelenePoint, struct SeleneScalar,
          SeleneScalarSlice, selene_point_from_bytes, selene_scalar_from_bytes)
HASH_GROW(f_hash_grow_helios, hash_grow_helios, struct HeliosPoint, struct HeliosScalar,
          HeliosScalarSlice, helios_point_from_bytes, helios_scalar_from_point_bytes)

static void f_membership_proof_size(unsigned long k)
{
  (void)k;
  uintptr_t a = any_size(), b = any_size();
  note(&a, sizeof a);
  note(&b, sizeof b);
  sink += membership_proof_size(a, b);
}

static void f_fcmp_pp_proof_size(unsigned long k)
{
  (void)k;
  uintptr_t a = any_size(), b = any_size();
  note(&a, sizeof a);
  note(&b, sizeof b);
  sink += fcmp_pp_proof_size(a, b);
}

static const uint8_t NET[VEY_PQ_NETWORK_TAG_LEN] = {'V', 'E', 'Y', 'T', 'E', 'S', 'T', '1'};

static void f_pq_tree_parent(unsigned long k)
{
  uint8_t a[64], o[32];
  input32(k, a);
  input32(k, a + 32);
  note(a, 64);
  sink += (uint64_t)vey_pq_tree_parent(a, a + 32, o);
}

static void f_pq_note_leaf(unsigned long k)
{
  uint8_t a[40], o[32];
  input32(k, a);
  fill(a + 32, 8);
  uint64_t amount;
  memcpy(&amount, a + 32, 8);
  note(a, 40);
  sink += (uint64_t)vey_pq_note_leaf(a, amount, o);
}

static void f_pq_withdrawal_context(unsigned long k)
{
  uint8_t in[2 + VEY_PQ_WITHDRAWAL_LEN + 64], o[VEY_PQ_CONTEXT_LEN];
  (void)k;
  fill(in, sizeof in);
  uint8_t profile = in[0];
  size_t len = (size_t)(in[1] % 2 ? VEY_PQ_WITHDRAWAL_LEN : next() % (VEY_PQ_WITHDRAWAL_LEN + 64));
  note(in, sizeof in);
  note(&len, sizeof len);
  sink += (uint64_t)vey_pq_withdrawal_context(profile, NET, in + 2, len, o);
}

static void f_pq_wallet_address(unsigned long k)
{
  uint8_t seed[32], o[VEY_PQ_ADDRESS_LEN];
  input32(k, seed);
  note(seed, 32);
  sink += (uint64_t)vey_pq_wallet_address(seed, o);
}

static void f_pq_wallet_deposit(unsigned long k)
{
  uint8_t seed[32], nonce[32], opening[32];
  input32(k, seed);
  uint64_t counter = next();
  note(seed, 32);
  note(&counter, 8);
  sink += (uint64_t)vey_pq_wallet_deposit(seed, counter, nonce, opening);
}

static void f_pq_wallet_tag(unsigned long k)
{
  uint8_t in[64], tag[32];
  input32(k, in);
  input32(k, in + 32);
  note(in, 64);
  sink += (uint64_t)vey_pq_wallet_tag(in, in + 32, tag);
}

static void f_pq_wallet_receive(unsigned long k)
{
  static uint8_t in[32 + 16 + VEY_PQ_PACKET_LEN + 32];
  uint8_t nonce[32];
  uint64_t amount;
  fill(in, sizeof in);
  input32(k, in);
  note(in, sizeof in);
  sink += (uint64_t)vey_pq_wallet_receive(in, in + 32, in + 48, in + 48 + VEY_PQ_PACKET_LEN, nonce, &amount);
}

static void f_pq_wallet_root(unsigned long k)
{
  uint8_t leaves[32 * 9], root[32];
  uint64_t count = k % 10;
  for (size_t i = 0; i < 9; ++i)
    input32(k, leaves + 32 * i);
  note(&count, 8);
  note(leaves, 32 * count);
  sink += (uint64_t)vey_pq_wallet_root(count ? leaves : NULL, count, root);
}

static const struct
{
  const char *name;
  void (*fn)(unsigned long);
  unsigned long scale; /* divides N: the blinders take about 20 ms a call */
} functions[] = {
  {"selene_scalar_from_to_bytes", f_selene_scalar_bytes, 1},
  {"selene_point_from_to_bytes", f_selene_point_bytes, 1},
  {"helios_point_from_to_bytes", f_helios_point_bytes, 1},
  {"selene_scalar_to_bytes_raw", f_selene_scalar_to_bytes_raw, 1},
  {"helios_scalar_to_bytes_raw", f_helios_scalar_to_bytes_raw, 1},
  {"selene_point_to_bytes_raw", f_selene_point_to_bytes_raw, 1},
  {"helios_point_to_bytes_raw", f_helios_point_to_bytes_raw, 1},
  {"helios_point_to_selene_scalar", f_helios_point_to_selene_scalar, 1},
  {"selene_point_to_helios_scalar", f_selene_point_to_helios_scalar, 1},
  {"o_blind", f_o_blind, 1},
  {"i_blind", f_i_blind, 1},
  {"i_blind_blind", f_i_blind_blind, 1},
  {"c_blind", f_c_blind, 1},
  {"blind_o_blind", f_blind_o_blind, 50},
  {"blind_i_blind", f_blind_i_blind, 50},
  {"blind_i_blind_blind", f_blind_i_blind_blind, 50},
  {"blind_c_blind", f_blind_c_blind, 50},
  {"hash_grow_selene", f_hash_grow_selene, 1},
  {"hash_grow_helios", f_hash_grow_helios, 1},
  {"membership_proof_size", f_membership_proof_size, 1},
  {"fcmp_pp_proof_size", f_fcmp_pp_proof_size, 1},
  {"pq_tree_parent", f_pq_tree_parent, 1},
  {"pq_note_leaf", f_pq_note_leaf, 1},
  {"pq_withdrawal_context", f_pq_withdrawal_context, 1},
  {"pq_wallet_address", f_pq_wallet_address, 10},
  {"pq_wallet_deposit", f_pq_wallet_deposit, 1},
  {"pq_wallet_tag", f_pq_wallet_tag, 1},
  {"pq_wallet_receive", f_pq_wallet_receive, 10},
  {"pq_wallet_root", f_pq_wallet_root, 1},
};

#define MAX_REPORTS 8

int main(int argc, char **argv)
{
  unsigned long n = argc > 1 ? strtoul(argv[1], NULL, 10) : 100000;
  sh = mmap(NULL, sizeof *sh, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
  if (sh == MAP_FAILED)
  {
    perror("mmap");
    return 2;
  }
  edge_init();
  int failed = 0;
  for (size_t f = 0; f < sizeof functions / sizeof functions[0]; ++f)
  {
    int wanted = argc <= 2;
    for (int a = 2; a < argc; ++a)
      wanted |= strcmp(argv[a], functions[f].name) == 0;
    if (!wanted)
      continue;
    unsigned long total = n_edge + n / functions[f].scale, start = 0;
    int reports = 0;
    while (start < total)
    {
      fflush(stdout);
      pid_t pid = fork();
      if (pid < 0)
      {
        perror("fork");
        return 2;
      }
      if (pid == 0)
      {
        /* each call draws from its own seed (function, call number), so a new child can
         * start after the call that ended the last one */
        for (unsigned long k = start; k < total; ++k)
        {
          rng = 0x66757a7a5665796cull ^ ((uint64_t)(f + 1) * 0x100000001b3ull) ^
                ((uint64_t)k * 0x9e3779b97f4a7c15ull);
          sh->k = k;
          sh->len = 0;
          functions[f].fn(k);
        }
        _exit(0);
      }
      int status;
      waitpid(pid, &status, 0);
      if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
        break;
      failed = 1;
      ++reports;
      printf("  %s: call %lu ended the process (%s %d); input (%zu bytes):\n    ", functions[f].name,
             sh->k, WIFSIGNALED(status) ? "signal" : "exit",
             WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status), sh->len);
      for (size_t i = 0; i < sh->len; ++i)
        printf("%02x%s", sh->input[i], (i % 32 == 31 && i + 1 < sh->len) ? "\n    " : "");
      printf("\n");
      if (reports >= MAX_REPORTS)
        break;
      start = sh->k + 1;
    }
    printf("%-32s %lu calls, %d input(s) ended the process\n", functions[f].name, total, reports);
  }
  printf(failed ? "FAILED\n" : "PASSED: no input ended the process\n");
  return failed;
}
