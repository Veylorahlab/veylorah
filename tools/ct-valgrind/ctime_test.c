/* Copyright (c) 2026, The Veylorah Project
 *
 * Constant-time test of the release Rust library under Valgrind (memcheck), in the style of
 * ctgrind and libsecp256k1's ctime_tests.
 *
 * The secret bytes handed to the library are marked undefined before each call. Memcheck
 * then reports every conditional jump, and every memory address, that depends on them: the
 * same property the BINSEC check in tools/ct-release proves, tested here on many concrete
 * secrets instead of proven for all of them. Outputs are marked defined again before they
 * are checked, so that the checks in this file are not reported.
 *
 * Entries: the ten entries of tools/ct-release/harness.c, with the same inputs and the same
 * assumption on every secret scalar (below 2**252, lowest bit set; see secret_scalar_bytes
 * there). Each entry is run on the edge values below and on N random secrets.
 *
 * Memcheck reports every conditional jump on a secret-derived value, also one whose
 * direction is fixed: an overflow check that would abort, or the library's rejection of a
 * secret it cannot accept, which the assumption rules out. classify.py sorts the reports
 * from the machine code; this program only counts them.
 *
 * Built against the static library the node links (src/veylorah_rust, cargo build
 * --release --locked). Run by run.sh, which also runs the positive control.
 *
 * usage: ctime_test all|ENTRY|control [N] [SEED]
 *   all      every entry, N random secrets each (default 1000)
 *   ENTRY    one entry, by its harness name without "checkct_" (for example o_blind)
 *   control  a function that branches on its secret: memcheck must report it
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <valgrind/memcheck.h>

#include "fcmp++.h"

#define SECRET(p, n) VALGRIND_MAKE_MEM_UNDEFINED((p), (n))
#define PUBLIC(p, n) VALGRIND_MAKE_MEM_DEFINED((p), (n))

/* --- secrets ------------------------------------------------------------------------- */

static uint64_t rng_state;

static uint64_t rng_next(void)
{
  /* splitmix64: reproducible from the seed printed at the start */
  uint64_t z = (rng_state += 0x9e3779b97f4a7c15ull);
  z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
  z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
  return z ^ (z >> 31);
}

/* The harness's assumption on a secret scalar: top four bits of the last byte clear (below
 * 2**252, so below the group order and the field orders), lowest bit set (never zero). */
static void assume(uint8_t s[32])
{
  s[31] &= 0x0f;
  s[0] |= 0x01;
}

#define N_EDGE 12

/* Edge values, each already within the assumption. */
static void edge_secret(size_t k, uint8_t s[32])
{
  memset(s, 0, 32);
  switch (k)
  {
  case 0: /* 1, the smallest */
    s[0] = 1;
    break;
  case 1: /* 2**252 - 1, the largest */
    memset(s, 0xff, 32);
    break;
  case 2: /* 2**251 + 1 */
    s[31] = 0x08;
    break;
  case 3: /* 2**128 + 1 */
    s[16] = 0x01;
    break;
  case 4: /* 2**64 - 1 */
    memset(s, 0xff, 8);
    break;
  case 5: /* alternating bits */
    memset(s, 0x55, 32);
    break;
  case 6:
    memset(s, 0xaa, 32);
    break;
  case 7: /* every 64-bit limb all ones except the lowest bit, top limb short */
    memset(s, 0xff, 32);
    s[8] = s[16] = s[24] = 0xfe;
    break;
  case 8: /* only the lowest and highest permitted bit */
    s[31] = 0x08;
    break;
  case 9: /* the bytes harness.c uses natively */
    for (size_t i = 0; i < 32; ++i)
      s[i] = (uint8_t)(i * 37 + 11);
    break;
  case 10: /* 2**251 - 1 */
    memset(s, 0xff, 31);
    s[31] = 0x07;
    break;
  default: /* 3 */
    s[0] = 3;
    break;
  }
  assume(s);
}

static void random_secret(uint8_t s[32])
{
  for (size_t i = 0; i < 32; i += 8)
  {
    uint64_t v = rng_next();
    memcpy(s + i, &v, 8);
  }
  assume(s);
}

/* --- entries ------------------------------------------------------------------------- */

/* Every entry takes 4 secret scalars (32 bytes each, only the getters use all four) and
 * returns 0 if the library returned success and its output is as expected. */
typedef int (*entry_fn)(const uint8_t secret[4][32]);

static int e_selene_scalar_from_bytes(const uint8_t secret[4][32])
{
  uint8_t bytes[32];
  struct SeleneScalar s;
  memcpy(bytes, secret[0], 32);
  SECRET(bytes, 32);
  int status = selene_scalar_from_bytes(bytes, &s);
  PUBLIC(&status, sizeof status);
  PUBLIC(&s, sizeof s);
  return status;
}

static int e_selene_scalar_to_bytes(const uint8_t secret[4][32])
{
  uint8_t bytes[32], out[32];
  struct SeleneScalar s;
  memcpy(bytes, secret[0], 32);
  SECRET(bytes, 32);
  int status = selene_scalar_from_bytes(bytes, &s);
  selene_scalar_to_bytes(&s, out);
  PUBLIC(&status, sizeof status);
  PUBLIC(out, sizeof out);
  /* the round trip gives the canonical bytes back */
  return status != 0 || memcmp(out, secret[0], 32) != 0;
}

/* A rerandomised output as harness.c builds it: four public points (the Ed25519 base point)
 * and the four secret blinds. */
static void rerandomized_output(struct FcmpRerandomizedOutputCompressed *r, const uint8_t secret[4][32])
{
  uint8_t *bytes = (uint8_t *)r;
  for (size_t i = 0; i < 4; ++i)
  {
    memset(bytes + 32 * i, 0x66, 32);
    bytes[32 * i] = 0x58;
  }
  for (size_t i = 0; i < 4; ++i)
    memcpy(bytes + (4 + i) * 32, secret[i], 32);
  SECRET(bytes + 4 * 32, 4 * 32);
}

#define GETTER(name)                                                              \
  static int e_##name(const uint8_t secret[4][32])                                \
  {                                                                               \
    struct FcmpRerandomizedOutputCompressed r;                                    \
    struct SeleneScalar s;                                                        \
    memset(&s, 0, sizeof s);                                                      \
    rerandomized_output(&r, secret);                                              \
    int status = name(&r, &s);                                                    \
    PUBLIC(&status, sizeof status);                                               \
    PUBLIC(&s, sizeof s);                                                         \
    uint8_t nz = 0;                                                               \
    for (size_t i = 0; i < sizeof s; ++i)                                         \
      nz |= ((const uint8_t *)&s)[i];                                             \
    return status != 0 || nz == 0;                                                \
  }
GETTER(o_blind)
GETTER(i_blind)
GETTER(i_blind_blind)
GETTER(c_blind)

#define BLINDER(name, type)                                                       \
  static int e_##name(const uint8_t secret[4][32])                                \
  {                                                                               \
    struct SeleneScalar s;                                                        \
    struct type *out = NULL;                                                      \
    memcpy(&s, secret[0], 32);                                                    \
    SECRET(&s, sizeof s);                                                         \
    int status = name(&s, &out);                                                  \
    PUBLIC(&status, sizeof status);                                               \
    PUBLIC(&out, sizeof out);                                                     \
    if (status == 0 && out)                                                       \
      destroy_##name(out);                                                        \
    return status != 0 || out == NULL;                                            \
  }
#define destroy_blind_o_blind destroy_blinded_o_blind
#define destroy_blind_i_blind destroy_blinded_i_blind
#define destroy_blind_i_blind_blind destroy_blinded_i_blind_blind
#define destroy_blind_c_blind destroy_blinded_c_blind
BLINDER(blind_o_blind, BlindedOBlindUnsafe)
BLINDER(blind_i_blind, BlindedIBlindUnsafe)
BLINDER(blind_i_blind_blind, BlindedIBlindBlindUnsafe)
BLINDER(blind_c_blind, BlindedCBlindUnsafe)

/* Positive control: branches on a secret bit (a conditional volatile store cannot be made
 * branch-free) and indexes a table with a secret byte. */
static volatile uint8_t control_table[256];
static volatile int control_sink;
__attribute__((noinline)) static int leaky(const uint8_t s[32])
{
  if (s[5] & 0x10)
    control_sink = 1;
  return control_table[s[9]];
}

static int e_control(const uint8_t secret[4][32])
{
  uint8_t bytes[32];
  memcpy(bytes, secret[0], 32);
  SECRET(bytes, 32);
  int r = leaky(bytes);
  PUBLIC(&r, sizeof r);
  return r < 0;
}

static const struct
{
  const char *name;
  entry_fn fn;
} entries[] = {
  {"selene_scalar_from_bytes", e_selene_scalar_from_bytes},
  {"selene_scalar_to_bytes", e_selene_scalar_to_bytes},
  {"o_blind", e_o_blind},
  {"i_blind", e_i_blind},
  {"i_blind_blind", e_i_blind_blind},
  {"c_blind", e_c_blind},
  {"blind_o_blind", e_blind_o_blind},
  {"blind_i_blind", e_blind_i_blind},
  {"blind_i_blind_blind", e_blind_i_blind_blind},
  {"blind_c_blind", e_blind_c_blind},
};
#define N_ENTRIES (sizeof entries / sizeof entries[0])

static int run(const char *name, entry_fn fn, unsigned long n, unsigned long *failures)
{
  uint8_t secret[4][32];
  unsigned long bad = 0, calls = 0;
  unsigned before = VALGRIND_COUNT_ERRORS;
  for (unsigned long k = 0; k < N_EDGE + n; ++k)
  {
    for (size_t j = 0; j < 4; ++j)
    {
      if (k < N_EDGE)
        edge_secret((k + j) % N_EDGE, secret[j]);
      else
        random_secret(secret[j]);
    }
    bad += fn((const uint8_t(*)[32])secret) != 0;
    ++calls;
  }
  unsigned errors = VALGRIND_COUNT_ERRORS - before;
  printf("%-26s calls %6lu  memcheck errors %8u  results %s\n", name, calls, errors,
         bad == 0 ? "ok" : "WRONG");
  *failures += bad;
  return errors != 0;
}

int main(int argc, char **argv)
{
  const char *which = argc > 1 ? argv[1] : "all";
  unsigned long n = argc > 2 ? strtoul(argv[2], NULL, 10) : 1000;
  rng_state = argc > 3 ? strtoull(argv[3], NULL, 0) : 0x5665796c6f726168ull;
  unsigned long failures = 0;
  int flagged = 0;

  printf("secrets per entry: %d edge values + %lu random (seed 0x%llx)\n", N_EDGE, n,
         (unsigned long long)rng_state);
  if (!RUNNING_ON_VALGRIND)
    printf("warning: not running under valgrind; only the results are checked\n");

  if (strcmp(which, "control") == 0)
  {
    flagged = run("control (must be flagged)", e_control, n, &failures);
    if (RUNNING_ON_VALGRIND && !flagged)
    {
      printf("control: NOT flagged; the test does not work\n");
      return 3;
    }
    return flagged ? 1 : 0;
  }

  int found = 0;
  for (size_t i = 0; i < N_ENTRIES; ++i)
  {
    if (strcmp(which, "all") != 0 && strcmp(which, entries[i].name) != 0)
      continue;
    found = 1;
    flagged |= run(entries[i].name, entries[i].fn, n, &failures);
  }
  if (!found)
  {
    fprintf(stderr, "no such entry: %s\n", which);
    return 64;
  }
  return failures != 0 ? 2 : flagged;
}
