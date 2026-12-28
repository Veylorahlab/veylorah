/* Copyright (c) 2026, The Veylorah Project
 *
 * Harness for a constant-time check of the release Rust library itself: the static
 * library the node and the wallets link (libfcmp_pp_rust.a as CMake builds it), entered
 * through its exported C functions.
 *
 * The drivers in external/checkct-0.7 check the arithmetic crates, each compiled on its
 * own. This harness is linked against the finished library instead, so what the checker
 * analyses is the machine code that ships, after link-time optimisation.
 *
 * One entry point per exported function that takes a secret. An entry reads its secret
 * arguments from ct_secret and its public ones from ct_public, calls the library and ends
 * in ct_done. The checker's script (run.sh writes one per entry) declares ct_secret secret
 * and ct_public public, starts at the entry and stops at ct_done.
 *
 * The library allocates. So that the checker does not have to follow the C library's
 * allocator, which is not what is being checked, the harness supplies a trivial one: a
 * static arena that only grows. Addresses it returns do not depend on any data.
 *
 * Built with -DCT_NATIVE the harness is an ordinary program that calls every entry once
 * with fixed bytes: a smoke test that the entries reach the library and return.
 *
 * In the C header every 32-byte scalar is a `struct SeleneScalar`, whichever field it is in.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "fcmp++.h"

#define CT_SECRET_LEN 512
#define CT_PUBLIC_LEN 512

uint8_t ct_secret[CT_SECRET_LEN];
uint8_t ct_public[CT_PUBLIC_LEN];
/* Results are written here so that the calls cannot be optimised away. */
uint8_t ct_out[512];
volatile int ct_status;

__attribute__((noinline)) void ct_done(void)
{
  __asm__ volatile("");
}

/* --- allocator ------------------------------------------------------------------- */

#define CT_ARENA_LEN ((size_t)64 << 20)
static uint8_t ct_arena[CT_ARENA_LEN] __attribute__((aligned(64)));
static size_t ct_arena_used;

static void *ct_alloc(size_t align, size_t size)
{
  size_t at = (ct_arena_used + (align - 1)) & ~(align - 1);
  if (size > CT_ARENA_LEN || at > CT_ARENA_LEN - size)
    return NULL;
  ct_arena_used = at + size;
  return ct_arena + at;
}

void *malloc(size_t size) { return ct_alloc(16, size ? size : 1); }
void free(void *p) { (void)p; }
void *calloc(size_t n, size_t size)
{
  if (size && n > (size_t)-1 / size)
    return NULL;
  void *p = ct_alloc(16, (n * size) != 0 ? n * size : 1);
  if (p)
    memset(p, 0, n * size);
  return p;
}
void *realloc(void *old, size_t size)
{
  /* The old size is not recorded; copying `size` bytes stays inside the arena because the
   * arena only grows and the new block lies after the old one. */
  void *p = ct_alloc(16, size ? size : 1);
  if (p && old)
    memmove(p, old, size);
  return p;
}
void *memalign(size_t align, size_t size) { return ct_alloc(align < 16 ? 16 : align, size ? size : 1); }
void *aligned_alloc(size_t align, size_t size) { return memalign(align, size); }
int posix_memalign(void **out, size_t align, size_t size)
{
  void *p = memalign(align, size);
  if (!p)
    return 12; /* ENOMEM */
  *out = p;
  return 0;
}
size_t malloc_usable_size(void *p) { (void)p; return 0; }

/* --- memory functions -------------------------------------------------------------- */

/* The C library picks its memcpy and friends at start-up, through resolver functions,
 * for the processor it runs on. The checker starts at an entry, so that start-up has not
 * happened and a call through those slots goes nowhere. These plain versions replace
 * them. Their running time depends on the length only. The harness is compiled with
 * -fno-builtin and without loop-pattern replacement so that they stay loops. */
void *memcpy(void *restrict dst, const void *restrict src, size_t n)
{
  unsigned char *d = dst;
  const unsigned char *s = src;
  for (size_t i = 0; i < n; ++i)
    d[i] = s[i];
  return dst;
}
void *memmove(void *dst, const void *src, size_t n)
{
  unsigned char *d = dst;
  const unsigned char *s = src;
  if (d < s)
    for (size_t i = 0; i < n; ++i)
      d[i] = s[i];
  else
    for (size_t i = n; i > 0; --i)
      d[i - 1] = s[i - 1];
  return dst;
}
void *memset(void *dst, int c, size_t n)
{
  unsigned char *d = dst;
  for (size_t i = 0; i < n; ++i)
    d[i] = (unsigned char)c;
  return dst;
}
int memcmp(const void *a, const void *b, size_t n)
{
  const unsigned char *x = a, *y = b;
  int r = 0;
  /* no early exit: the whole length is always read */
  for (size_t i = n; i > 0; --i)
    if (x[i - 1] != y[i - 1])
      r = x[i - 1] < y[i - 1] ? -1 : 1;
  return r;
}
int bcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }

/* --- entries ----------------------------------------------------------------------- */

/* A scalar that is secret: 32 secret bytes, with the top bits cleared so that it is below
 * the field order for every value of the rest (the parse must not reject on secret data),
 * and the lowest bit set so that it is never zero. The library rejects a zero blind
 * (ScalarDecomposition::new returns None and the C function returns an error), which is a
 * branch on whether the blind is zero; that outcome is public through the return value by
 * design, and a wallet's blinds are random and non-zero. With the bit set, every remaining
 * branch must be independent of the 250 other secret bits. */
static void secret_scalar_bytes(uint8_t out[32], size_t at)
{
  memcpy(out, ct_secret + at, 32);
  out[31] &= 0x0f;
  out[0] |= 0x01;
}

void checkct_selene_scalar_from_bytes(void)
{
  uint8_t bytes[32];
  struct SeleneScalar s;
  secret_scalar_bytes(bytes, 0);
  ct_status = selene_scalar_from_bytes(bytes, &s);
  memcpy(ct_out, &s, sizeof s);
  ct_done();
}

void checkct_selene_scalar_to_bytes(void)
{
  uint8_t bytes[32];
  struct SeleneScalar s;
  secret_scalar_bytes(bytes, 0);
  ct_status = selene_scalar_from_bytes(bytes, &s);
  selene_scalar_to_bytes(&s, ct_out);
  ct_done();
}

/* A rerandomised output as the wallet holds it: four public points and four secret
 * blinds. The points are the Ed25519 base point, which is a valid encoding whatever the
 * public bytes are; the blinds are secret scalars below the group order. */
static void secret_rerandomized_output(struct FcmpRerandomizedOutputCompressed *r)
{
  uint8_t *bytes = (uint8_t *)r;
  for (size_t i = 0; i < 4; ++i)
  {
    memset(bytes + 32 * i, 0x66, 32);
    bytes[32 * i] = 0x58;
  }
  for (size_t i = 0; i < 4; ++i)
    secret_scalar_bytes(bytes + (4 + i) * 32, 32 * i);
}

/* Reading a blind back out of the record. */
#define BLIND_GETTER(name)                                                       \
  void checkct_##name(void)                                                      \
  {                                                                              \
    struct FcmpRerandomizedOutputCompressed r;                                   \
    struct SeleneScalar s;                                                       \
    secret_rerandomized_output(&r);                                              \
    ct_status = name(&r, &s);                                                    \
    memcpy(ct_out, &s, sizeof s);                                                \
    ct_done();                                                                   \
  }
BLIND_GETTER(o_blind)
BLIND_GETTER(i_blind)
BLIND_GETTER(i_blind_blind)
BLIND_GETTER(c_blind)

/* Blinding a secret blind, as the wallet does before proving: the blind is multiplied
 * into a fixed generator, with the divisor for the proof. The blind is given to the entry
 * directly as a secret scalar (32 secret bytes as above: canonical and non-zero), not
 * read out of a record first: reading it out is the getter's entry above, and some
 * getters return the negation of the stored value, whose zero test after the reduction
 * modulo the group order the solver cannot settle. Each entry thus checks one exported
 * function; neither has a branch on the secret, so neither has one in sequence. */
#define BLIND_BLINDER(name, type)                                                \
  void checkct_##name(void)                                                      \
  {                                                                              \
    struct SeleneScalar s;                                                       \
    struct type *out = NULL;                                                     \
    secret_scalar_bytes((uint8_t *)&s, 0);                                       \
    ct_status = name(&s, &out);                                                  \
    memcpy(ct_out, &out, sizeof out);                                            \
    ct_done();                                                                   \
  }
BLIND_BLINDER(blind_o_blind, BlindedOBlindUnsafe)
BLIND_BLINDER(blind_i_blind, BlindedIBlindUnsafe)
BLIND_BLINDER(blind_i_blind_blind, BlindedIBlindBlindUnsafe)
BLIND_BLINDER(blind_c_blind, BlindedCBlindUnsafe)

#ifdef CT_NATIVE
#include <stdio.h>
int main(void)
{
  static void (*const entries[])(void) = {
    checkct_selene_scalar_from_bytes, checkct_selene_scalar_to_bytes,
    checkct_o_blind, checkct_i_blind, checkct_i_blind_blind, checkct_c_blind,
    checkct_blind_o_blind, checkct_blind_i_blind, checkct_blind_i_blind_blind, checkct_blind_c_blind,
  };
  int failed = 0;
  for (size_t i = 0; i < sizeof ct_secret; ++i)
    ct_secret[i] = (uint8_t)(i * 37 + 11);
  for (size_t i = 0; i < sizeof ct_public; ++i)
    ct_public[i] = (uint8_t)(i * 101 + 3);
  for (size_t i = 0; i < sizeof entries / sizeof entries[0]; ++i)
  {
    ct_status = -1;
    memset(ct_out, 0, sizeof ct_out);
    entries[i]();
    int nonzero = 0;
    for (size_t k = 0; k < sizeof ct_out; ++k)
      nonzero |= ct_out[k];
    printf("entry %zu: status %d, output %s\n", i, ct_status, nonzero ? "written" : "EMPTY");
    failed |= ct_status != 0 || !nonzero;
  }
  printf("arena used: %zu bytes\n", ct_arena_used);
  return failed;
}
#else
/* Never run: the checker starts at an entry. The references keep the entries linked in. */
void (*const ct_entries[])(void) = {
  checkct_selene_scalar_from_bytes, checkct_selene_scalar_to_bytes,
  checkct_o_blind, checkct_i_blind, checkct_i_blind_blind, checkct_c_blind,
  checkct_blind_o_blind, checkct_blind_i_blind, checkct_blind_i_blind_blind, checkct_blind_c_blind,
};
int main(void) { return 0; }
#endif
