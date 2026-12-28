/* Copyright (c) 2026, The Veylorah Project
 *
 * Timing-leakage test (dudect) of the four FCMP++ blinding getters in the release Rust
 * library: o_blind, i_blind, i_blind_blind, c_blind; and of the four blinders, which take
 * what a getter returned: blind_o_blind, blind_i_blind, blind_i_blind_blind, blind_c_blind.
 *
 * dudect.h is the single-header dudect of Reparaz, Balasch and Verbauwhede ("dude, is my
 * code constant time?", DATE 2017), vendored unchanged from github.com/oreparaz/dudect at
 * commit dc269651fb2567e46755cfb2a13d3875592968b5; see LICENSE in this directory.
 *
 * Two classes of input, interleaved at random: class 0 a fixed secret, class 1 a fresh
 * random secret for every call. The execution time of each call is measured with the time
 * stamp counter and the two classes are compared with Welch's t-test (raw, cropped at 100
 * percentiles, and second order: dudect's own set of tests). The verdict here is stricter
 * than dudect's own (|t| > 10): the test fails if the largest |t| over all of them reaches
 * 4.5 at the end of the run.
 *
 * The record passed to a getter is built as tools/ct-release/harness.c builds it: four
 * public points (the Ed25519 base point) and four secret blinds under the harness's
 * assumption (below 2**252, lowest bit set). The secret under test is written into all four
 * blind slots, so every getter reads it whichever slot it uses. A blinder is passed the
 * secret itself, under the same assumption. A blinder call takes about 20 ms, so its
 * measurements are taken in batches of 2,000 instead of 100,000 and a run of a few tens of
 * thousands of measurements is the practical length (dudect draws no conclusion before
 * 10,000 of each class).
 *
 * usage: dudect_test GETTER|BLINDER|control|control_small [MEASUREMENTS] [FIXED]
 *   MEASUREMENTS  total number of measurements (default 10000000)
 *   FIXED         the fixed secret of class 0: "one" (default, the scalar 1) or "max"
 *                 (2**252 - 1)
 *   control       an early-exit comparison of the secret with the fixed value: must fail
 *   control_small o_blind plus eight volatile stores when one secret bit is set: must fail
 *
 * Exit status: 0 no leakage evidence (max |t| < 4.5), 1 leakage evidence, 64 usage.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fcmp++.h"

#define DUDECT_IMPLEMENTATION
#include "dudect.h"

#define CHUNK 32
#define BATCH 100000
#define BATCH_BLINDER 2000
#define T_LIMIT 4.5

typedef int (*getter_fn)(const struct FcmpRerandomizedOutputCompressed *, struct SeleneScalar *);
typedef int (*blinder_fn)(const struct SeleneScalar *);

static getter_fn getter;
static blinder_fn blinder;
static int is_control; /* 1: early-exit compare, 2: o_blind plus a small secret branch */
static volatile unsigned control_sink;
static uint8_t fixed_secret[CHUNK];
static struct FcmpRerandomizedOutputCompressed record;

static void assume(uint8_t s[CHUNK])
{
  s[31] &= 0x0f;
  s[0] |= 0x01;
}

/* Positive control: returns at the first byte that differs from the fixed secret. Class 0
 * runs the whole loop, class 1 almost always stops at the first byte. */
__attribute__((noinline)) static uint8_t leaky_compare(const uint8_t *s)
{
  const volatile uint8_t *f = fixed_secret;
  for (size_t i = 0; i < CHUNK; ++i)
    if (s[i] != f[i])
      return 0;
  return 1;
}

/* The blinders, each with its object freed again: the call under test is the blinder. */
#define BLINDER(name, type, destroy)                                             \
  static int call_##name(const struct SeleneScalar *s)                           \
  {                                                                              \
    struct type *o = NULL;                                                       \
    int status = name(s, &o);                                                    \
    if (o)                                                                       \
      destroy(o);                                                                \
    return status;                                                               \
  }
BLINDER(blind_o_blind, BlindedOBlindUnsafe, destroy_blinded_o_blind)
BLINDER(blind_i_blind, BlindedIBlindUnsafe, destroy_blinded_i_blind)
BLINDER(blind_i_blind_blind, BlindedIBlindBlindUnsafe, destroy_blinded_i_blind_blind)
BLINDER(blind_c_blind, BlindedCBlindUnsafe, destroy_blinded_c_blind)

uint8_t do_one_computation(uint8_t *data)
{
  if (is_control == 1)
    return leaky_compare(data);
  if (blinder)
  {
    struct SeleneScalar s;
    memcpy(&s, data, CHUNK);
    return (uint8_t)blinder(&s);
  }
  /* Second control: the getter's own work, then a handful of extra stores when one secret
   * bit is set (never for the fixed secret, half the time for random ones). Shows that a
   * leak of a few dozen cycles stands out from the getter's own spread. */
  if (is_control == 2 && (data[1] & 1))
    for (int i = 0; i < 8; ++i)
      control_sink = (unsigned)i;
  uint8_t *bytes = (uint8_t *)&record;
  for (size_t i = 4; i < 8; ++i)
    memcpy(bytes + 32 * i, data, CHUNK);
  struct SeleneScalar out;
  int status = getter(&record, &out);
  return (uint8_t)(((const uint8_t *)&out)[0] ^ (uint8_t)status);
}

void prepare_inputs(dudect_config_t *c, uint8_t *input_data, uint8_t *classes)
{
  randombytes(input_data, c->number_measurements * c->chunk_size);
  randombytes(classes, c->number_measurements);
  for (size_t i = 0; i < c->number_measurements; ++i)
  {
    uint8_t *s = input_data + i * c->chunk_size;
    classes[i] &= 1;
    if (classes[i] == 0)
      memcpy(s, fixed_secret, CHUNK);
    assume(s);
  }
}

int main(int argc, char **argv)
{
  const char *which = argc > 1 ? argv[1] : "";
  double total = argc > 2 ? strtod(argv[2], NULL) : 1e7;
  const char *fixed = argc > 3 ? argv[3] : "one";

  if (strcmp(which, "o_blind") == 0)
    getter = o_blind;
  else if (strcmp(which, "i_blind") == 0)
    getter = i_blind;
  else if (strcmp(which, "i_blind_blind") == 0)
    getter = i_blind_blind;
  else if (strcmp(which, "c_blind") == 0)
    getter = c_blind;
  else if (strcmp(which, "blind_o_blind") == 0)
    blinder = call_blind_o_blind;
  else if (strcmp(which, "blind_i_blind") == 0)
    blinder = call_blind_i_blind;
  else if (strcmp(which, "blind_i_blind_blind") == 0)
    blinder = call_blind_i_blind_blind;
  else if (strcmp(which, "blind_c_blind") == 0)
    blinder = call_blind_c_blind;
  else if (strcmp(which, "control") == 0)
    is_control = 1;
  else if (strcmp(which, "control_small") == 0)
  {
    is_control = 2;
    getter = o_blind;
  }
  else
  {
    fprintf(stderr, "usage: dudect_test o_blind|i_blind|i_blind_blind|c_blind|blind_o_blind|blind_i_blind|"
                    "blind_i_blind_blind|blind_c_blind|control|control_small [MEASUREMENTS] [one|max]\n");
    return 64;
  }

  memset(fixed_secret, 0, CHUNK);
  if (strcmp(fixed, "max") == 0)
    memset(fixed_secret, 0xff, CHUNK);
  else if (strcmp(fixed, "one") != 0)
  {
    fprintf(stderr, "fixed secret must be one or max\n");
    return 64;
  }
  assume(fixed_secret);

  uint8_t *bytes = (uint8_t *)&record;
  for (size_t i = 0; i < 4; ++i)
  {
    memset(bytes + 32 * i, 0x66, 32);
    bytes[32 * i] = 0x58;
  }

  /* The record is valid: a call with the fixed secret must succeed. */
  if (blinder)
  {
    struct SeleneScalar s;
    memcpy(&s, fixed_secret, CHUNK);
    if (blinder(&s) != 0)
    {
      fprintf(stderr, "%s rejected the fixed secret\n", which);
      return 2;
    }
  }
  else if (is_control != 1)
  {
    struct SeleneScalar out;
    for (size_t i = 4; i < 8; ++i)
      memcpy(bytes + 32 * i, fixed_secret, CHUNK);
    if (getter(&record, &out) != 0)
    {
      fprintf(stderr, "%s rejected the record\n", which);
      return 2;
    }
  }

  dudect_config_t config = {.chunk_size = CHUNK, .number_measurements = blinder ? BATCH_BLINDER : BATCH};
  dudect_ctx_t ctx;
  dudect_init(&ctx, &config);

  printf("%s: fixed secret %s, %.0f measurements, batches of %zu\n", which, fixed, total,
         config.number_measurements);
  fflush(stdout);
  double max_t = 0, n = 0;
  for (;;)
  {
    dudect_main(&ctx);
    fflush(stdout);
    ttest_ctx_t *t = max_test(&ctx);
    if (t->n[0] > DUDECT_ENOUGH_MEASUREMENTS)
    {
      max_t = fabs(t_compute(t));
      n = ctx.ttest_ctxs[0]->n[0] + ctx.ttest_ctxs[0]->n[1];
    }
    if (n >= total)
      break;
    /* a control only has to show the leak */
    if (is_control && max_t >= 50 && n >= 1e6)
      break;
  }
  dudect_free(&ctx);

  int leak = max_t >= T_LIMIT;
  printf("RESULT %s: max |t| = %.2f after %.0f measurements: %s\n", which, max_t, n,
         leak ? "LEAKAGE EVIDENCE" : "no leakage evidence");
  return leak;
}
