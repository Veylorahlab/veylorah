# Quantum-recoverable outputs for existing coins: design note

Status: **design only. Nothing in this note is implemented**, on any network. It was
asked for as a test-network feature (a "recovery deposit" that moves old outputs into the
post-quantum pool with a hash-based proof of ownership set up in advance). Working through
it showed that the minimal form of that idea is either unsound or no different from an
ordinary deposit, so no code was written. This note records why, what a sound version
needs, and what could be built first.

Nothing here should be described as proven secure against quantum computers. The wording
to use is "post-quantum (experimental, testnet only)".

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

## What a sound version needs

The useful property is recovery of outputs whose owner did **nothing** in advance. That is
possible in principle for Carrot outputs, because of how their keys are made: the secrets
behind an address are derived from the wallet's master secret by hashing, and the one-time
key, the amount blinding factor and the key image all follow from those secrets and public
data. A quantum attacker learns discrete logarithms, not hash preimages; they can compute
*a* signing key for an output, but not the master secret it was derived from.

A recovery proof would therefore be a hash-based zero-knowledge proof of this statement:

> I know a master secret from which the Carrot derivation yields the account keys, and
> from those and this transaction's public data the one-time key of this output, the
> amount `a` with its blinding factor matching this commitment, and this key image.

with the amount and the key image as public values. Then:

- ownership rests on the hash derivation;
- the amount is right because the blinding factor is derived, not chosen: the prover shows
  the commitment is the derived one, which pins `a` even though the commitment alone no
  longer binds;
- single use works through the real key image, which the chain already tracks: it must be
  unused, and it is marked used.

What this costs:

1. **Elliptic-curve arithmetic inside a hash-based proof.** The statement contains scalar
   multiplications on Ed25519 and the key-image map, over a field that is not the proof
   system's own. That is a large circuit and a research task in itself: design, size and
   proving time are unknown.
2. **Only Carrot outputs.** Outputs from before v17 use the older derivation. The same idea
   applies in outline, with different hashes, and would need its own statement.
3. **Privacy at recovery.** The output, its amount and its key image become public when it
   is recovered.
4. **A switch.** Recovery is only meaningful once ordinary spends are no longer trusted. That
   needs a fork that stops accepting elliptic-curve spends, or accepts them only together
   with such a proof. Deciding when is governance, not code.
5. **Lost preimages.** Wallets restored from keys rather than from a seed may not hold the
   master secret, and cannot recover.

## What could be built first

In order, each useful on its own:

1. **Wallet: keep the master secret recoverable.** Make sure every testnet wallet can
   produce the derivation inputs the statement above needs, and add a test that the
   derivation in the wallet matches the one a proof would use. No consensus change.
2. **A registered vault (test network only), if a stepping stone is wanted.** A
   transaction of the deposit kind whose marker carries a hash lock instead of a note
   opening: the amount leaves the transparent side at once and sits in a public vault
   balance; a later transaction that reveals the preimage turns it into a pool note. This
   is sound for the same reason deposits are (the amount is debited by the fee rule when
   it is registered) and it exercises the hash-lock plumbing, but as said above it adds
   nothing to protection that a deposit does not give. Estimated at the size of the
   deposit work: marker, two consensus rules, a table, block-template and pool handling,
   wallet commands, tests, and the same mainnet guards.
3. **The derivation proof**, as a lab first: statement, circuit size, proving time, then
   a verifier, in the way the payment proof was developed.
4. **The switch**, last.

## What remains, as a list

- Decide whether step 2 is wanted at all, given that it protects nothing a deposit does not.
- Specify the Carrot derivation statement exactly (which hashes, which public inputs) and
  have it reviewed against the Carrot specification.
- A lab for the derivation proof.
- The equivalent for pre-v17 outputs, or a decision that they must be moved in time.
- Rules and timing for stopping elliptic-curve spends.
- Wallet support, and tests on regtest of the kind `tests/pq/regtest-e2e.py` gives deposits
  and payments.
