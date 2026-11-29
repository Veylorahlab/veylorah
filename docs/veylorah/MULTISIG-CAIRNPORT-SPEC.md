# Cairnport: multisig payout protocol across the Veylorah FCMP++ fork

Veylorah core team (Oliver Bennett, Eleanor Clarke) — internal engineering. Branch `multisig`. Date: 2026-11-25 (updated: rollback protection, t > 2, wallet-cli).

This document states exactly what Cairnport (Haveno-based) must change. RPC method names, request fields and response fields are the ones Haveno already uses. Only the **number of messages in a payout** changes: one more message.

Scope: 2-of-3 trade escrows (buyer, seller, arbitrator) and 2-of-2 wallets with the cryptonote address format. That covers every existing escrow wallet and any new one created with `prepare/make/exchange_multisig_keys`. Carrot-format multisig accounts are out of scope.

## 1. Timeline

| Period | Software | What Cairnport does |
|---|---|---|
| Before upgrade (live v0.18 network) | current wallet-rpc | Unchanged two-message payout. **Settle every escrow here.** |
| Upgrade window, chain still < v17 | new wallet-rpc from this branch | **New trades paused.** Do not create CLSAG payouts with the new build. In this beta-based tree the pre-fork CLSAG multisig `transfer` fails a sanity check (`selected_transfers invalid size`, see MULTISIG-STATUS.md §4). Escrows not yet settled wait for the fork. |
| From v17 (and v18) | new wallet-rpc | New three-message payout (§3). Escrow wallets created before the fork keep their keys and address. There is no new key exchange. |

Pre-fork escrow wallets that still hold funds at the fork can spend them afterwards. This was tested: the escrows were created and funded before v17 and paid out after v18.

## 2. Once per wallet after upgrading: share announcement round

Every signer's `export_multisig_info` now carries an extra field: its share public keys with proofs of knowledge. A wallet can only sign post-fork after it has imported multisig info from **all n signers at least once**. Until then `transfer` / `sign_multisig` fail with:

`multisig info (with FCMP++ share keys) missing from k signer(s): every signer must export_multisig_info once and every other signer import it`

For 2-of-3 escrows this means the **arbitrator must export at least once** after upgrading, and buyer and seller must import it. The usual Haveno sync below does this as long as the arbitrator's hex is included.

## 3. Post-fork payout (any 2-of-n, three messages)

Notation: P = creator / proposer (seller for a normal payout, buyer for the other direction, arbitrator for disputes); Q = the co-signer.

### Step 0: sync (unchanged)
Every participant runs `refresh`, then `export_multisig_info`; every participant runs `import_multisig_info` with the others' hex. Refresh **before** exporting: outputs that a signer has not yet scanned keep partial key images and cannot be selected.

```json
{"method":"export_multisig_info"}                    -> {"info":"4d6f6e65..."}
{"method":"import_multisig_info","params":{"info":["<hex from Q>","<hex from arbitrator>"]}} -> {"n_outputs":3}
```

### Message 1, P → Q: proposal
P calls `transfer` exactly as Haveno does today (two destinations, `subtract_fee_from_outputs`).

```json
{"method":"transfer","params":{"destinations":[{"address":"<buyer>","amount":3600000000000},
  {"address":"<seller>","amount":400000000000}],"subtract_fee_from_outputs":[0,1],"do_not_relay":true}}
-> {"multisig_txset":"5665796c6f72616820464...","fee":34636800,"amount":..., "tx_hash":"", ...}
```

What changed:
- `multisig_txset` now starts with the bytes `Veylorah FCMP++ multisig tx set\x01` (hex `5665796c6f726168204643...`). It holds the proposal and P's nonce commitments. **Nothing is signed yet.**
- `tx_hash` is empty, because the txid does not exist yet. `fee` and the amounts are final.

### Message 2, Q → P: co-signer verifies and signs
(Amounts and hashes in these examples are illustrative; field names are exact.)
```json
{"method":"describe_transfer","params":{"multisig_txset":"<message 1>"}}
-> {"desc":[{"recipients":[{"address":"<buyer>","amount":3599982681600},{"address":"<seller>","amount":399982681600}],
            "fee":34636800,"amount_in":4000000000000,"amount_out":3999965363200,"change_amount":0,...}],"summary":{...}}
{"method":"sign_multisig","params":{"tx_data_hex":"<message 1>"}}
-> {"tx_data_hex":"<message 2>","tx_hash_list":[]}
```
- `describe_transfer` first checks the proposal against Q's own wallet and fails if anything does not match: inputs, key images, outputs rebuilt with Q's view key, input = output + fee, re-randomizations, and the signable hash. Haveno's existing destination, amount and fee checks stay as they are.
- `sign_multisig` adds Q's commitment and Q's signature share. **`tx_hash_list` is empty** at this point: the transaction is not complete.

### Message 3, P: complete and broadcast
```json
{"method":"sign_multisig","params":{"tx_data_hex":"<message 2>"}}
-> {"tx_data_hex":"<complete set>","tx_hash_list":["927ab328...693d"]}
{"method":"submit_multisig","params":{"tx_data_hex":"<complete set>"}}
-> {"tx_hash_list":["927ab328...693d"]}
```
P's `sign_multisig` verifies Q's share; a bad share is refused and the misbehaving signer is named. P then aggregates, checks the key image, builds the FCMP membership proof and range proofs, and returns the complete set.

`submit_multisig` broadcasts. Any signer can submit a completed set. If Q should broadcast, P sends the complete set back to Q as an optional fourth message. This was tested: co-signer C submitted for a 2-of-3 wallet, and co-signers submitted for 3-of-5.

### Other thresholds (t > 2)
Every `sign_multisig` adds the caller's commitment until t commitments exist. The t-th signer adds its commitment **and** its share. Each earlier signer then adds its share, and the signer that sees t−1 other shares completes.

Example for 3-of-5, tested: P `transfer` → Q1 `sign_multisig` (commitment) → Q2 `sign_multisig` (commitment + share) → Q1 `sign_multisig` (share) → P `sign_multisig` (complete) → anyone `submit_multisig`. `tx_hash_list` is empty until the completing call.

### wallet-cli
`sign_multisig <file>` and `submit_multisig <file>` accept the FCMP++ set; the file holds the raw bytes of the hex above. The file is rewritten in place after each signature. Tested: two signatures, then a co-signer submits. MMS transport does not carry the new set.

### Role mapping in Haveno

| Payout | P (messages 1 and 3) | Q (message 2) |
|---|---|---|
| Normal, seller releases | seller | buyer |
| Buyer-initiated / cancel | buyer | seller |
| Dispute | arbitrator | winning party (or the other trader) |

Today's flow is "creator signs, counter-party signs and submits". The **new** flow is "creator proposes, counter-party signs, **creator completes and submits**". `Trade.java` needs one extra message from Q back to P, and P must handle `sign_multisig` + `submit_multisig` on receiving it.

## 4. Rules Cairnport must follow

1. **A set can be co-signed once.** Each `transfer` result can be co-signed by exactly one co-signer (2-of-n). A third signer gets `Transaction already has commitments from enough signers`. A second `sign_multisig` by the same signer gets `Transaction already signed by this signer`.
2. **P's nonce is single use.** If P calls `sign_multisig` on message 2 a second time, it gets `The nonce this signer committed to for this transaction is not available ...`. To retry for any reason, start again from message 1 with a new `transfer`.
3. **Restoring wallet backups.**
   - The wallet now refuses to reuse a nonce after a restore. It keeps an append-only journal, `<wallet>.fcmp-msig-journal` plus `<data dir>/fcmp-msig-journal/`, and checks the daemon for spent or pending inputs.
   - Never delete those journals, and never restore them from backups; exclude the per-user directory from backups.
   - Broadcast completed payouts promptly.
   - A restored wallet that refuses (`nonce was already used according to the nonce journal` or `already pending in the transaction pool`) must start the payout again from message 1.
   - The signer that holds a stored nonce needs a reachable daemon to sign. In 2-of-n that is the proposer P; the co-signer signs immediately.
4. **Fee-estimate re-creation is harmless.** Haveno's practice of building a "fee estimate" payout with `transfer` creates a proposal that is never sent. It leaves an unused nonce record, which expires after 720 blocks (one day) or as soon as its output is spent. After expiry, a payout still in flight must be re-proposed.
5. **Tx sets are not compatible across versions.** CLSAG sets created before the fork and FCMP++ sets cannot be mixed. A legacy set given to the new `sign_multisig` after the fork is refused.
6. **`make_multisig` needs the caller's own info.** In this tree `make_multisig` expects the caller's own `prepare_multisig` output in `multisig_info`, together with the others'. Otherwise it fails with `The local account's signer key was not found in initial multisig kex messages`. This is upstream beta behaviour and only affects creating **new** escrows. `exchange_multisig_keys` is unchanged (others' info only).

## 5. Error strings to handle

| String (substring) | Meaning / action |
|---|---|
| `Not enough multisig data was found to sign` | Run sync (§3 step 0), then retry from message 1 |
| `multisig info (with FCMP++ share keys) missing` | §2: a signer, usually the arbitrator, has not exported since upgrading |
| `signable transaction hash does not match` / `does not match the local view` / `do not balance` | Tampered or stale proposal: abort and report P |
| `misbehaving signer: <pubkey>` | Invalid share from that signer: abort and report |
| `nonce ... not available` / `already used according to the nonce journal` | Restart from message 1 (nonce consumed, expired, or wallet restored) |
| `already pending in the transaction pool` / `already spent on chain` | An input is already being spent: wait or re-sync, then restart from message 1 |
| `cannot confirm with the daemon` / `nonce journal: ...` | Daemon unreachable, or journal unwritable: fix it, then retry the same message |
| `Failed to parse multisig tx data` | Corrupted, foreign-wallet or tampered set |

— Veylorah core team (Oliver Bennett, Eleanor Clarke) — internal engineering
