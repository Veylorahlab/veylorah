# Quantum-recoverable outputs for existing coins: design note

Status: **design only, apart from its first prerequisite.** The recovery mechanism itself
(the proof, the verifier, the consensus rule, the cut-off) is not implemented on any
network. What now exists is the account type it needs: the wallet can create and use
**hash-rooted accounts** on the test network and regtest (see "What exists now" below). It was asked for as a test-network feature (a "recovery deposit" that moves
old outputs into the post-quantum pool with a hash-based proof of ownership). Phase 1
showed that the minimal form of that idea is unsound. Phase 2 was asked for a sound design
and to build it only if it could be made sound within the phase. This note gives that
design, what it costs and what it needs. It was **not built**, for three reasons that are
set out below and that no amount of care in this phase would have removed:

1. it needs a new proof statement (BLAKE2b, arithmetic modulo the group order and an
   X25519 ladder inside a hash-based proof), which is a lab of its own, as the payment
   proof was;
2. it can only ever protect outputs of accounts whose keys come from a master secret by
   hashing (see "Which outputs can be recovered at all"). When this note was first written
   the wallet could not create such an account; it now can, on the test network and
   regtest only, and no other wallet or network has them;
3. its single-use rule depends on a cut-off that is a governance decision.

A mechanism that skipped any of these would be unsound, and none was shipped.

Nothing here should be described as proven secure against quantum computers. The wording
to use is "post-quantum (experimental, testnet only)". The security arguments in this note
are design reasoning that has not been reviewed.

## The problem

An existing output is a one-time key and a Pedersen commitment to its amount. Three things
protect it, and all three rest on the hardness of discrete logarithms:

1. only the owner can sign for the one-time key;
2. the key image, which prevents a second spend, is tied to the key by a signature;
3. the commitment binds the amount.

An attacker who can compute discrete logarithms breaks all three: they can sign for any
output whose key they see, produce a key image of their choice, and open a commitment to
any amount. Coins that have been moved into the post-quantum pool
([pq-testnet.md](pq-testnet.md)) are behind hash-based proofs instead. The question is what
can be done for coins that have **not** been moved by the time such an attacker exists.

A recovery path has to let the real owner move such an output into the pool while
ensuring, without relying on discrete logarithms at the time of recovery, that:

- **(ownership)** nobody else can claim it;
- **(amount)** the amount credited is the amount the output held;
- **(single use)** an output that was already spent, openly or privately, cannot also be
  recovered, and cannot be recovered twice.

## Why the minimal version does not work

The minimal idea: when an output is created, a hash commitment `C = H(r, ...)` is published
with it (in the extra field, like the deposit marker). Later the owner reveals `r` in a
recovery deposit, the chain checks the hash, and the pool is credited.

*Ownership* is fine: a hash preimage is not a discrete logarithm.

*Amount* is not. The chain knows the amount only through the Pedersen commitment. Checked at
recovery time, an opening proves nothing, because the commitment no longer binds. So the
amount has to be fixed while commitments still bind, which means either putting the amount
into the hash and **revealing it, with the commitment's opening, when the output is
created**, or proving in zero knowledge that a hash commitment and a Pedersen commitment
hold the same amount, which is a proof about a hash inside an elliptic-curve proof system
(or the reverse) and is not something this tree has.

*Single use* is the real obstacle. FCMP++ hides which output a transaction spends; that is
its purpose. The chain therefore cannot tell whether an output named in a recovery deposit
was spent last year. The only link is the key image, and at recovery time the proof that a
key image belongs to a key is exactly what the attacker, **and the owner**, can forge. An
owner could spend an output privately and then recover it as well, with a made-up key
image: inflation.

Closing that hole needs the output to be unspendable by the ordinary route from the moment
it is registered. An output that cannot be spent by the ordinary route and has a public
amount and a hash lock is not an "old output" any more. It is a vault: value taken out of
the transparent side when it is registered and released into the pool against a preimage.
That is a deposit with a delay, and it protects nobody who has not acted in advance.

So the minimal version protects only coins whose owner has already moved them, and for
those the existing deposit is simpler and has been tested.

## Which outputs can be recovered at all

A recovery proof has to rest on something the attacker cannot compute. The attacker
computes discrete logarithms; what they cannot do is invert a hash. So an output is
recoverable only if its owner holds a secret that is a **hash preimage** of what is public,
not a discrete logarithm of it.

*Accounts with the legacy key layout cannot be recovered.* Their root secret is the spend
key `k_s` itself, and the address shows `K_s = k_s G`. Whoever has the address and can
compute discrete logarithms has `k_s`, and with it the view key `k_v = H(k_s)` and
everything else: there is nothing the owner knows that the attacker does not. This is the
kind of account the wallet creates unless asked for a hash-rooted one. (`wallet2` scans and
spends Carrot outputs with legacy keys; its view-balance secret device is a stub.) An address that was
never shown to anyone is safer in practice, but a rule cannot be built on that.

*Accounts with the Carrot key hierarchy can.* There the keys come from a master secret
`s_m` by hashing (`src/carrot_core/account_secrets.h`):

    k_ps = H_n[s_m]()        s_vb = H_n[s_m]()       k_v  = H_n[s_vb]()
    s_gp = H_32[s_vb]()      K_ps = k_ps T           k_gi = H_n[s_gp](K_ps)
    K_s  = k_gi G + k_ps T

The attacker can find *some* pair `(x, y)` with `K_s = x G + y T`, and so can spend, but
not the pair the hashes give, and not `s_m`.

*Outputs from before the FCMP++/Carrot fork* use the older derivation and belong to
legacy accounts. They are in the first case.

So the first requirement is not a proof at all: **wallets must be able to create
hash-rooted accounts, and coins must sit in outputs of such accounts before the cut-off.**
An owner who does nothing is not protected by any design. What a sound design can offer
over the deposit is that the owner does not have to enter the pool, reveal an amount or do
anything at the time of the cut-off: moving to a new address, once, at leisure, is enough.

## The statement

For an output with one-time address `K_o`, amount commitment `C_a`, ephemeral key `D_e`
and input context `ctx`, all read from the chain, the claimant publishes the amount `a`,
three scalars `x`, `y`, `k_a` and the opening digest of a new pool note, and proves with a
hash-based proof:

> I know `s_m` such that, with the keys derived from it as above,
>
>     s_sr     = k_v * D_e                      (X25519; internal outputs: s_sr = s_vb)
>     s_ctx    = H_32[s_sr](D_e, ctx)
>     x        = k_gi + H_n[s_ctx]("..G..", C_a)      (mod l)
>     y        = k_ps + H_n[s_ctx]("..T..", C_a)      (mod l)
>     k_a      = H_n[s_ctx](a, K_s, type)
>
> (for a subaddress, `k_gi` and `k_ps` are first multiplied by the subaddress scalar,
> which is itself a hash of `s_vb`-derived data and the index).

The chain, outside the proof and with ordinary curve arithmetic on public values, checks

    K_o = x G + y T          C_a = k_a G + a H          L = x Hp(K_o) is unused

marks `L` used in the existing key-image set, and credits the pool with one note of
amount `a` under the published opening, exactly as a deposit does. The opening digest, the
output's position on the chain and the network tag are public values of the proof, so a
proof cannot be replayed for another note, output or network.

The point of the arrangement is that **no elliptic-curve operation needs the secret
inside the proof except one X25519 ladder**. `x`, `y` and `k_a` can be public: the amount
is public anyway, and `x` and `y` are each a secret account key plus a secret per-output
hash, so they give away neither. All Edwards arithmetic and the hash to the curve are done
in the clear by the node.

Why each property holds, and on what:

- **Ownership.** `x` and `y` are fixed by hashes of `s_m` and the output's data. A forger
  without `s_m` has to choose inputs whose hash outputs satisfy `K_o = x G + y T`; knowing
  discrete logarithms turns that into one equation modulo `l` on hash outputs, a preimage
  search. `s_sr` must be bound inside the proof for this to be a plain preimage search: if
  `s_ctx` were a free witness, the equation would split into two independent hash terms
  and a meet-in-the-middle search (about 2^126 classically, fewer with many target outputs
  and with quantum collision search) would apply. Hence the ladder. The same care is needed
  for `K_ps`, which enters the hash for `k_gi`: either it is computed in the proof (one
  fixed-base multiplication on Ed25519, expensive) or the argument that a free `K_ps`
  gives a forger nothing better than a preimage search has to be made and reviewed.
- **Amount.** The blinding factor is not chosen, it is `H_n[s_ctx](a, ...)`. For any other
  amount `a'` the hash gives an unrelated factor, and `C_a = k_a' G + a' H` holds with
  negligible probability, even for someone who can open `C_a` to anything.
- **Single use.** Given `s_m` and the output, `y` is fixed, and then `K_o = x G + y T`
  fixes `x`, so `L` is the one key image an ordinary spend of this output by its owner
  used or would use. An output that was spent has `L` in the set already; one that is
  recovered puts it there.

What single use depends on, and it cannot be designed away: every ordinary spend recorded
before the cut-off was made by someone who could **not** compute discrete logarithms. An
owner who could would be able to spend an output under a different pair `(x', y')`, with a
different key image, and recover it afterwards as well. The same owner could forge
ordinary transactions outright, so this is the assumption the chain already makes; but it
means the cut-off height has to come before such an attacker exists, and ordinary spends of
recoverable outputs must stop being accepted at the cut-off. After it the output can leave
only through the recovery proof.

## What it costs

None of this is measured. These are estimates for planning a lab, from counting the
operations in the statement.

| Part | Count | Trace cells (estimate) |
|---|---|---:|
| BLAKE2b compressions (every Carrot hash is keyed: two compressions each) | 18 for a main address, about 24 for a subaddress | about 58,000 each (96 mixing steps of about 600 bit-level columns): 1.0 to 1.4 million |
| X25519 ladder over a 255-bit field held in 16-bit limbs | 255 steps of about 10 field multiplications | about 400,000 |
| Reduction of 512-bit hash outputs modulo `l`, the two additions, the subaddress product | 6 to 8 | under 20,000 |
| **Total** | | **about 1.5 to 2 million**, in roughly 2^13 rows of 600 columns |

The payment proof's main trace is 1,024 rows of 36 columns, 36,864 cells. This statement
is about fifty times larger.

Consequences:

- **The payment proof's parameters cannot be reused.** With a blow-up of 1,024, as in the
  A8 profile, the extended trace alone would be tens of gigabytes. A blow-up of 8 or 16
  with 35 to 50 queries brings the prover's working set back to roughly that of a payment
  (a few gigabytes, tens of seconds on one core), because the extended trace then has
  about as many cells as a payment's.
- **The proof is large**: each query opens a row of about 600 field elements. An estimate
  is 200 to 400 kB per recovered output, against 49 kB for a payment. That is a block
  weight question, and recoveries would be rare and one per output.
- **A new verifier in the node**, with its own pinned parameters, negative tests and
  review. Verification should stay in the tens of milliseconds.
- **Security level** would be set by the lab. The payment proof's own figures (128
  conjectured, 108 list-decoding bits for A8, with the open points listed in
  [pq-testnet.md](pq-testnet.md)) show what such a claim looks like and how much of it is
  conditional.
- **Privacy at recovery.** The output, its amount and its key image become public.
  If `K_ps` is published rather than computed in the proof, recoveries of one account are
  also linked to each other.

## What exists now: hash-rooted accounts in the wallet

Test network and regtest only (the same gate as the PQ wallet commands: `wallet2` refuses on
any other network). `veylorah-wallet-cli --generate-new-wallet <file> --hash-rooted-account`
creates one; `--restore-deterministic-wallet --hash-rooted-account` restores one from its
seed.

- **Keys.** A random 32-byte master secret `s_m`; from it, with the Carrot functions in
  `src/carrot_core/account_secrets.h`: `k_ps = H_n[s_m]()`, `s_vb = H_n[s_m]()`,
  `k_v = H_n[s_vb]()`, `s_gp = H_32[s_vb]()`, `k_gi = H_n[s_gp](k_ps T)`, and the account
  spend key `K_s = k_gi G + k_ps T`. The main address is `(K_s, k_v G)`. The account keys
  hold `k_gi` as the spend secret and `k_v` as the view secret; `s_m` is kept in the keys
  file (never in a watch-only or background keys file) and `k_ps` is derived from it on
  load. Opening the wallet checks every key and the address against `s_m`.
- **Seed.** The 25-word seed encodes `s_m`. Restored without `--hash-rooted-account` it is a
  different, ordinary wallet; the wallet says so when the account is created.
- **Receiving.** Outputs are found exactly as for any account: the address is an ordinary
  two-key address, and scanning uses `k_v` and the subaddress table built over `K_s`.
- **Subaddresses** use the pre-Carrot derivation over `K_s`:
  `K^j_s = K_s + k^j_subext G` with `k^j_subext = H_n("SubAddr" || k_v || j)`. They are
  still hash-rooted (`k_v` comes from `s_vb`). Carrot-derived subaddresses (`s_ga`,
  `k^j_subscal`) are **not** built, so the statement above has to be written for this
  derivation: for an output to subaddress `j`, `x = k_gi + k^j_subext + k^o_g` and
  `y = k_ps + k^o_t`.
- **Spending.** The FCMP++ spend proof is made with `x` as above and `y = k_ps + k^o_t`
  (the spend device is given `k_ps` as the account's T secret; for every other account it
  is zero). Key images are `x Hp(K_o)`, as for every output.
- **Refused for these accounts**: multisig, spend proofs, reserve proofs, and message
  signatures with the spend key or with a subaddress (all of them prove knowledge of `k`
  with `K = k G`, which `K_s` is not). Signing with the main address's view key works.
- **Not covered**: outputs of the pre-Carrot format sent to such an account (possible only
  during fork version 17, the transition; from version 18 every output is a Carrot output),
  hardware devices, creation through the wallet RPC or the wallet API, internal (Carrot
  view-balance) self-sends, and keeping `s_m`/`k_ps` encrypted in memory between uses the
  way the spend key is.
- **Test.** `tests/pq/regtest-hash-rooted.py BUILD_DIR WORK_DIR` creates such a wallet on a
  regtest chain, receives, spends twice in ordinary transactions, restores from the seed
  and checks the refusals.

Nothing here is a recovery mechanism. It makes one possible later for coins held by these
accounts; it does not protect any coin today.

## What is needed, in order

1. **A decision that this is wanted**, knowing it protects only accounts with the Carrot
   key hierarchy and only outputs received by them before the cut-off.
2. **Wallet support for the Carrot key hierarchy**: creating such accounts, their
   addresses, scanning and spending with them, restoring from `s_m`. This is ordinary
   wallet work with no consensus change, it is useful by itself, and it is the
   prerequisite for everything else. **Done on the test network and regtest** for the
   main address and pre-Carrot-derived subaddresses (above). Remaining: Carrot-derived
   subaddresses if the statement is to use them, the wallet RPC and API, hardware
   devices, and a decision on whether mainnet wallets should offer the account type.
3. **The statement written out exactly** against the Carrot specification: every hash
   with its domain separator and input encoding, main addresses, subaddresses, internal
   and special outputs, coinbase outputs (whose commitments have no secret blinding
   factor and whose amounts are public already).
4. **A lab**, as for the payment proof: a BLAKE2b AIR, the limb arithmetic, the ladder,
   then sizes and times measured, then negative tests.
5. **The verifier and the consensus rule** on the test network: looking the output up,
   the three checks in the clear, the shared key-image set, the pool credit, block
   template and transaction pool handling, persistence, reorganisation, and the same
   mainnet guards as payments and deposits.
6. **The cut-off**: at which height ordinary spends of such outputs stop. Governance.
7. An independent review of the whole, the reasoning in "The statement" first.

Outputs of legacy accounts, including everything received before a wallet moves to a new
account, have exactly two routes: an ordinary spend to a hash-rooted account, or a deposit
into the pool, both before the cut-off.

## The registered vault, again

Phase 1 described a stepping stone: a deposit whose marker carries a hash lock, the amount
leaving the transparent side at once. It is sound, for the same reason deposits are, and
it still protects nothing a deposit does not. It was not built in phase 2 either: with
withdrawals and a wallet for pool notes now in the branch, a deposit to one's own PQ
address is the simpler form of the same thing.

## Summary for whoever decides

- The simple advance-commitment design is unsound and stays unbuilt.
- A sound design exists on paper for accounts whose keys are hash-derived. It needs a
  proof about fifty times the size of the payment proof's statement, a new wallet account
  type, and a cut-off rule.
- For every ordinary wallet there is no sound recovery, by this design or, as far as this
  analysis goes, by any: the secret an owner would prove knowledge of is the one the
  attacker computes from the address. Hash-rooted accounts (test network and regtest only,
  above) are the exception the design needs; they exist now, the proof does not.
- Until all of the above exists, the only protection for coins is to be in the
  post-quantum pool (experimental, testnet only).
