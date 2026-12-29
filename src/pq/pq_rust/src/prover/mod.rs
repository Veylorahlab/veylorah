// Copyright (c) 2026, The Veylorah Project
//
//! The wallet's half of post-quantum (experimental, testnet only) payments: keys, encrypted
//! notes, witness building and the prover.
//!
//! This is the Python model of VEY Lab 06 R5 (model.py) and the prover of its Rust program
//! (src/main.rs, src/payment.rs `trace`, src/joint.rs) brought into the crate behind the
//! `prover` feature. The verifier does not depend on any of it. A frame made here is
//! checked with the consensus verifier (`verify_frame`) before it is returned, so a frame
//! that leaves this module is one the network accepts or it does not leave.
//!
//! Not constant time. The witness is secret, and this code makes no attempt to hide it
//! from an observer of timing or memory on the machine that proves.
use crate::air::{Slot, constants, partial_word, slot};
use crate::*;
use aes_gcm::{
    Aes256Gcm, Nonce,
    aead::{Aead, KeyInit, Payload},
};
use hkdf::Hkdf;
use ml_kem::{
    EncodedSizeUser, KemCore, MlKem768, MlKem768Params,
    kem::{Decapsulate, DecapsulationKey, Encapsulate, EncapsulationKey},
};
use p3_field::Field;
use p3_uni_stark::prove;
use rand_core::{OsRng, RngCore};
use sha3::{
    Shake256,
    digest::{ExtendableOutput, Update, XofReader},
};
use x25519_dalek::{PublicKey as XPublic, StaticSecret as XSecret};
use zeroize::Zeroize;

pub mod ffi;
mod joint;
#[cfg(test)]
mod tests;
// The post-quantum soundness kit (docs/pq-soundness-kit.md): tests only, all #[ignore]d,
// run by contrib/pq-soundness/run-all.sh.
#[cfg(test)]
#[path = "../../../../../contrib/pq-soundness/kit/mod.rs"]
mod soundness_kit;

type ProverConfig = StarkConfig<joint::Joint, E, C>;

/// Length of the wallet seed all PQ keys are derived from.
pub const SEED_LEN: usize = 32;
/// ML-KEM-768 encapsulation key.
pub const KEM_PUBLIC_LEN: usize = 1184;
/// ML-KEM-768 ciphertext.
pub const KEM_CIPHERTEXT_LEN: usize = 1088;
/// A PQ address: owner digest, recovery digest, ML-KEM-768 key, X25519 key.
pub const ADDRESS_LEN: usize = 32 + 32 + KEM_PUBLIC_LEN + 32;
/// One encrypted note: ML-KEM ciphertext, ephemeral X25519 key, IV, 40 encrypted bytes, tag.
pub const PACKET_LEN: usize = 1188;
const PACKET_HEAD: usize = KEM_CIPHERTEXT_LEN + 32 + 12;
/// Offsets of the two packets in a frame.
pub const PACKET_AT: [usize; 2] = [208, 1396];
const TREE_DEPTH: usize = 32;

/// Why a payment could not be built.
#[derive(Copy, Clone, Debug, PartialEq, Eq)]
#[repr(i32)]
pub enum WalletError {
    /// A pointer was null, a length wrong, or the profile unknown.
    Argument = 1,
    /// Amounts do not balance, overflow, or the first input or the payment is zero.
    Balance = 16,
    /// An input is not a note of this wallet at the given position of the tree.
    Note = 17,
    /// The recipient address is malformed.
    Address = 18,
    /// The proof does not fit the frame.
    Oversize = 19,
    /// Proving failed, or the finished frame did not pass the consensus verifier.
    Prove = 20,
    /// The packet is not for this wallet, or does not open the commitment.
    NotMine = 21,
    /// Internal failure (a panic was caught).
    Internal = 6,
}

fn derive(seed: &[u8; SEED_LEN], label: &[u8], index: u64, out: &mut [u8]) {
    let mut x = Shake256::default();
    x.update(b"VEYPQ/wallet/v1");
    x.update(seed);
    x.update(&[label.len() as u8]);
    x.update(label);
    x.update(&index.to_le_bytes());
    x.finalize_xof().read(out);
}

// Four field elements from 64 bytes: each is 16 bytes reduced modulo the field order, so
// the bias is below 2^-63.
fn scalar_from(bytes: &[u8; 64]) -> [F; 4] {
    from_fn(|i| {
        let x = u128::from_le_bytes(bytes[16 * i..16 * i + 16].try_into().unwrap());
        F::from_u64((x % F::ORDER_U64 as u128) as u64)
    })
}
fn derive_scalar(seed: &[u8; SEED_LEN], label: &[u8], index: u64) -> [F; 4] {
    let mut b = [0u8; 64];
    derive(seed, label, index, &mut b);
    let s = scalar_from(&b);
    b.zeroize();
    s
}
fn random_scalar() -> [F; 4] {
    let mut b = [0u8; 64];
    OsRng.fill_bytes(&mut b);
    let s = scalar_from(&b);
    b.zeroize();
    s
}
const ZERO: [F; 4] = [F::ZERO; 4];
fn limbs(x: u64) -> [u64; 4] {
    from_fn(|i| x >> (16 * i) & 65535)
}
fn limbs_f(x: u64) -> [F; 4] {
    limbs(x).map(F::from_u64)
}

/// The keys of a wallet. All of them come from the seed; there is one address per seed.
pub struct Keys {
    spend: [F; 4],
    owner: [F; 4],
    recovery: [F; 4],
    kem: DecapsulationKey<MlKem768Params>,
    kem_public: [u8; KEM_PUBLIC_LEN],
    x: XSecret,
    x_public: [u8; 32],
    seed: [u8; SEED_LEN],
}
impl Drop for Keys {
    fn drop(&mut self) {
        self.seed.zeroize();
        self.spend = ZERO;
    }
}

impl Keys {
    pub fn from_seed(seed: &[u8; SEED_LEN]) -> Self {
        let spend = derive_scalar(seed, b"spend", 0);
        let recover = derive_scalar(seed, b"recover", 0);
        let mut k = [0u8; 64];
        derive(seed, b"ml-kem-768", 0, &mut k);
        let d: [u8; 32] = k[..32].try_into().unwrap();
        let z: [u8; 32] = k[32..].try_into().unwrap();
        let (kem, ek) = MlKem768::generate_deterministic(&d.into(), &z.into());
        k.zeroize();
        let mut xs = [0u8; 32];
        derive(seed, b"x25519", 0, &mut xs);
        let x = XSecret::from(xs);
        xs.zeroize();
        let x_public = XPublic::from(&x).to_bytes();
        Self {
            owner: hash(spend, ZERO, 1),
            recovery: hash(recover, ZERO, 7),
            spend,
            kem,
            kem_public: ek.as_bytes().as_slice().try_into().unwrap(),
            x,
            x_public,
            seed: *seed,
        }
    }

    pub fn address(&self) -> [u8; ADDRESS_LEN] {
        let mut a = [0u8; ADDRESS_LEN];
        a[..32].copy_from_slice(&field_to_digest(&self.owner));
        a[32..64].copy_from_slice(&field_to_digest(&self.recovery));
        a[64..64 + KEM_PUBLIC_LEN].copy_from_slice(&self.kem_public);
        a[64 + KEM_PUBLIC_LEN..].copy_from_slice(&self.x_public);
        a
    }

    /// The nonce of this wallet's deposit number `counter`. Deposits carry no encrypted
    /// note, so their nonces are derived, and a wallet finds its deposits again by trying
    /// counters.
    pub fn deposit_nonce(&self, counter: u64) -> Digest {
        field_to_digest(&derive_scalar(&self.seed, b"deposit", counter))
    }

    /// The opening digest a deposit to this wallet carries for a nonce.
    pub fn opening(&self, nonce: &Digest) -> Option<Digest> {
        Some(field_to_digest(&opening(
            self.owner,
            digest_to_field(nonce)?,
            self.recovery,
        )))
    }

    /// The spent tag of one of this wallet's notes.
    pub fn tag(&self, leaf: &Digest) -> Option<Digest> {
        Some(field_to_digest(&hash(
            digest_to_field(leaf)?,
            self.spend,
            5,
        )))
    }

    /// Opens a packet addressed to this wallet. Returns the note's nonce and amount only if
    /// the packet decrypts and the note it describes is the one committed to: a sender can
    /// attach anything to a valid payment, and nothing may be credited on its word.
    pub fn receive(
        &self,
        magic: &[u8; 16],
        packet: &[u8; PACKET_LEN],
        commitment: &Digest,
    ) -> Option<(Digest, u64)> {
        let head = &packet[..PACKET_HEAD];
        let ct: [u8; KEM_CIPHERTEXT_LEN] = head[..KEM_CIPHERTEXT_LEN].try_into().ok()?;
        let mut kem_secret = self.kem.decapsulate(&ct.into()).ok()?;
        let eph: [u8; 32] = head[KEM_CIPHERTEXT_LEN..KEM_CIPHERTEXT_LEN + 32]
            .try_into()
            .ok()?;
        let x_secret = self.x.diffie_hellman(&XPublic::from(eph));
        let (cipher, aad) = note_cipher(
            magic,
            &self.address(),
            head,
            commitment,
            kem_secret.as_slice(),
            x_secret.as_bytes(),
        );
        kem_secret.as_mut_slice().zeroize();
        let plain = cipher
            .decrypt(
                Nonce::from_slice(&head[PACKET_HEAD - 12..]),
                Payload {
                    msg: &packet[PACKET_HEAD..],
                    aad: &aad,
                },
            )
            .ok()?;
        if plain.len() != 40 {
            return None;
        }
        let nonce: Digest = plain[..32].try_into().ok()?;
        let amount = u64::from_le_bytes(plain[32..].try_into().ok()?);
        let leaf = note_leaf(&self.opening(&nonce)?, amount)?;
        // A zero payment cannot be credited.
        (leaf == *commitment && amount != 0).then_some((nonce, amount))
    }
}

fn opening(owner: [F; 4], nonce: [F; 4], recovery: [F; 4]) -> [F; 4] {
    hash(hash(owner, nonce, 2), recovery, 3)
}

// AES-256-GCM keyed as in the lab's model: HKDF-SHA384 over the two shared secrets, salted
// with the SHA3-256 of everything the note is bound to.
fn note_cipher(
    magic: &[u8; 16],
    address: &[u8; ADDRESS_LEN],
    head: &[u8],
    commitment: &Digest,
    kem_secret: &[u8],
    x_secret: &[u8],
) -> (Aes256Gcm, Vec<u8>) {
    let mut aad = Vec::with_capacity(16 + ADDRESS_LEN + PACKET_HEAD + 32);
    aad.extend_from_slice(magic);
    aad.extend_from_slice(address);
    aad.extend_from_slice(head);
    aad.extend_from_slice(commitment);
    let salt = Sha3_256::digest(&aad);
    let mut ikm = [0u8; 64];
    ikm[..32].copy_from_slice(kem_secret);
    ikm[32..].copy_from_slice(x_secret);
    let mut key = [0u8; 32];
    Hkdf::<sha2::Sha384>::new(Some(&salt), &ikm)
        .expand(b"VEY06/note", &mut key)
        .expect("32 bytes is a valid HKDF-SHA384 output length");
    let cipher = Aes256Gcm::new_from_slice(&key).expect("32-byte key");
    ikm.zeroize();
    key.zeroize();
    (cipher, aad)
}

/// Encrypts a note (nonce and amount) to an address. Fresh ephemeral keys every time.
pub fn seal(
    magic: &[u8; 16],
    address: &[u8; ADDRESS_LEN],
    nonce: &Digest,
    amount: u64,
    commitment: &Digest,
) -> Result<[u8; PACKET_LEN], WalletError> {
    let ek_bytes: [u8; KEM_PUBLIC_LEN] = address[64..64 + KEM_PUBLIC_LEN].try_into().unwrap();
    let ek = EncapsulationKey::<MlKem768Params>::from_bytes(&ek_bytes.into());
    // The key must be the canonical encoding of itself (FIPS 203, the modulus check).
    if ek.as_bytes().as_slice() != ek_bytes {
        return Err(WalletError::Address);
    }
    let x_public: [u8; 32] = address[64 + KEM_PUBLIC_LEN..].try_into().unwrap();
    let (ct, mut kem_secret) = ek.encapsulate(&mut OsRng).map_err(|_| WalletError::Address)?;
    // As x25519-dalek's `random_from_rng` (32 bytes from the RNG, clamped when used), which in
    // x25519-dalek 3 takes a rand_core 0.10 generator
    let mut eph_bytes = [0u8; 32];
    OsRng.fill_bytes(&mut eph_bytes);
    let eph = XSecret::from(eph_bytes);
    eph_bytes.zeroize();
    let x_secret = eph.diffie_hellman(&XPublic::from(x_public));
    // An all-zero shared secret means a small-order key was supplied.
    if !x_secret.was_contributory() {
        return Err(WalletError::Address);
    }
    let mut packet = [0u8; PACKET_LEN];
    packet[..KEM_CIPHERTEXT_LEN].copy_from_slice(ct.as_slice());
    packet[KEM_CIPHERTEXT_LEN..KEM_CIPHERTEXT_LEN + 32]
        .copy_from_slice(XPublic::from(&eph).as_bytes());
    OsRng.fill_bytes(&mut packet[PACKET_HEAD - 12..PACKET_HEAD]);
    let (cipher, aad) = note_cipher(
        magic,
        address,
        &packet[..PACKET_HEAD],
        commitment,
        kem_secret.as_slice(),
        x_secret.as_bytes(),
    );
    kem_secret.as_mut_slice().zeroize();
    let mut plain = [0u8; 40];
    plain[..32].copy_from_slice(nonce);
    plain[32..].copy_from_slice(&amount.to_le_bytes());
    let sealed = cipher
        .encrypt(
            Nonce::from_slice(&packet[PACKET_HEAD - 12..PACKET_HEAD]),
            Payload {
                msg: &plain,
                aad: &aad,
            },
        )
        .map_err(|_| WalletError::Internal)?;
    plain.zeroize();
    packet[PACKET_HEAD..].copy_from_slice(&sealed);
    Ok(packet)
}

/// The note tree over a list of leaves, as the chain builds it: the authentication path of
/// one leaf and the root.
pub struct Tree {
    levels: Vec<Vec<[F; 4]>>,
    empty: Vec<[F; 4]>,
}
impl Tree {
    /// `None` if a leaf is not canonical.
    pub fn new(leaves: &[Digest]) -> Option<Self> {
        let mut empty = vec![ZERO];
        for r in 0..TREE_DEPTH {
            empty.push(hash(empty[r], empty[r], 6));
        }
        let mut level: Vec<[F; 4]> = leaves
            .iter()
            .map(|d| digest_to_field(d))
            .collect::<Option<_>>()?;
        let mut levels = Vec::with_capacity(TREE_DEPTH + 1);
        for e in empty.iter().take(TREE_DEPTH) {
            let next = level
                .chunks(2)
                .map(|p| hash(p[0], *p.get(1).unwrap_or(e), 6))
                .collect();
            levels.push(std::mem::replace(&mut level, next));
        }
        levels.push(level);
        Some(Self { levels, empty })
    }
    fn get(&self, r: usize, i: u64) -> [F; 4] {
        self.levels[r]
            .get(i as usize)
            .copied()
            .unwrap_or(self.empty[r])
    }
    pub fn root(&self) -> Digest {
        field_to_digest(&self.get(TREE_DEPTH, 0))
    }
    fn path(&self, i: u64) -> [[F; 4]; TREE_DEPTH] {
        from_fn(|r| self.get(r, (i >> r) ^ 1))
    }
}

/// A note of this wallet to spend: where its leaf is in the tree, and what opens it.
#[derive(Copy, Clone)]
pub struct Input {
    pub index: u64,
    pub nonce: Digest,
    pub amount: u64,
}

// H with the permutation input recorded, as model.py's H(a, b, domain, blocks, side).
fn hash_rec(a: [F; 4], b: [F; 4], domain: u64, side: u64, blocks: &mut Vec<[u64; 13]>) -> [F; 4] {
    let mut row = [0u64; 13];
    for i in 0..4 {
        row[i] = a[i].as_canonical_u64();
        row[4 + i] = b[i].as_canonical_u64();
    }
    row[8] = domain;
    row[12] = side;
    blocks.push(row);
    hash(a, b, domain)
}
fn leaf_rec(
    owner: [F; 4],
    nonce: [F; 4],
    recovery: [F; 4],
    amount: u64,
    blocks: &mut Vec<[u64; 13]>,
) -> [F; 4] {
    let link = hash_rec(owner, nonce, 2, 0, blocks);
    let open = hash_rec(link, recovery, 3, 0, blocks);
    hash_rec(open, limbs_f(amount), 4, 0, blocks)
}

/// A finished payment.
pub struct Built {
    pub frame: Vec<u8>,
    pub tags: [Digest; 2],
    pub outputs: [Digest; 2],
}

/// Builds and proves one payment: spends one or two of the wallet's notes, pays `pay` to
/// `recipient`, returns `change` to the wallet itself and leaves `fee` as the public fee.
///
/// `leaves` is every leaf of the note tree, in order, up to the end of a recent block; the
/// proof is made against the root of exactly that list. `context` is the frame's 24-byte
/// transaction context: random for a plain payment (with a first byte other than
/// `CONTEXT_WITHDRAWAL`), or the context that names a withdrawal descriptor.
pub fn build_payment(
    profile: Profile,
    network: &[u8; NETWORK_TAG_LEN],
    keys: &Keys,
    leaves: &[Digest],
    inputs: &[Input],
    recipient: &[u8; ADDRESS_LEN],
    pay: u64,
    change: u64,
    fee: u64,
    context: &[u8; CONTEXT_LEN],
) -> Result<Built, WalletError> {
    if inputs.is_empty() || inputs.len() > 2 {
        return Err(WalletError::Argument);
    }
    let in_amounts = [inputs[0].amount, inputs.get(1).map_or(0, |i| i.amount)];
    let total_in = in_amounts[0]
        .checked_add(in_amounts[1])
        .ok_or(WalletError::Balance)?;
    let total_out = pay
        .checked_add(change)
        .and_then(|x| x.checked_add(fee))
        .ok_or(WalletError::Balance)?;
    if in_amounts[0] == 0 || pay == 0 || total_in != total_out {
        return Err(WalletError::Balance);
    }
    if inputs.len() == 2 && (in_amounts[1] == 0 || inputs[0].index == inputs[1].index) {
        return Err(WalletError::Note);
    }
    let to_owner = digest_to_field(&recipient[..32]).ok_or(WalletError::Address)?;
    let to_recovery = digest_to_field(&recipient[32..64]).ok_or(WalletError::Address)?;
    let tree = Tree::new(leaves).ok_or(WalletError::Note)?;
    let root = tree.root();

    let mut blocks: Vec<[u64; 13]> = Vec::with_capacity(80);
    let mut tags = [[0u8; 32]; 2];
    for slot_index in 0..2 {
        // The second slot may be empty: a zero-valued note with keys nobody holds, whose
        // tag is still published and spent, and whose path is not checked by the proof.
        let (spend, nonce, recovery, amount, index, real) = match inputs.get(slot_index) {
            Some(i) => (
                keys.spend,
                digest_to_field(&i.nonce).ok_or(WalletError::Note)?,
                keys.recovery,
                i.amount,
                i.index,
                true,
            ),
            None => (
                random_scalar(),
                random_scalar(),
                hash(random_scalar(), ZERO, 7),
                0,
                1,
                false,
            ),
        };
        let owner = hash_rec(spend, ZERO, 1, 0, &mut blocks);
        let leaf = leaf_rec(owner, nonce, recovery, amount, &mut blocks);
        if real && leaves.get(index as usize) != Some(&field_to_digest(&leaf)) {
            return Err(WalletError::Note);
        }
        let mut cur = leaf;
        for (r, sib) in tree.path(index).into_iter().enumerate() {
            cur = if (index >> r) & 1 == 1 {
                hash_rec(sib, cur, 6, 1, &mut blocks)
            } else {
                hash_rec(cur, sib, 6, 0, &mut blocks)
            };
        }
        if real && field_to_digest(&cur) != root {
            return Err(WalletError::Note);
        }
        tags[slot_index] = field_to_digest(&hash_rec(leaf, spend, 5, 0, &mut blocks));
    }

    let mut magic = [0u8; 16];
    magic[..8].copy_from_slice(profile.magic());
    magic[8..].copy_from_slice(network);
    let own = keys.address();
    let mut outputs = [[0u8; 32]; 2];
    let mut packets = [[0u8; PACKET_LEN]; 2];
    for (k, (address, owner, recovery, amount)) in [
        (recipient, to_owner, to_recovery, pay),
        (&own, keys.owner, keys.recovery, change),
    ]
    .into_iter()
    .enumerate()
    {
        let nonce = random_scalar();
        let leaf = field_to_digest(&leaf_rec(owner, nonce, recovery, amount, &mut blocks));
        packets[k] = seal(&magic, address, &field_to_digest(&nonce), amount, &leaf)?;
        outputs[k] = leaf;
    }
    if tags[0] == tags[1] || outputs[0] == outputs[1] {
        return Err(WalletError::Note);
    }
    assert_eq!(blocks.len(), 80);

    let mut frame = vec![0u8; profile.frame_len()];
    frame[..16].copy_from_slice(&magic);
    frame[CONTEXT_AT..CONTEXT_AT + CONTEXT_LEN].copy_from_slice(context);
    frame[40..72].copy_from_slice(&root);
    frame[72..104].copy_from_slice(&tags[0]);
    frame[104..136].copy_from_slice(&tags[1]);
    frame[136..168].copy_from_slice(&outputs[0]);
    frame[168..200].copy_from_slice(&outputs[1]);
    frame[200..208].copy_from_slice(&fee.to_le_bytes());
    frame[PACKET_AT[0]..PACKET_AT[0] + PACKET_LEN].copy_from_slice(&packets[0]);
    frame[PACKET_AT[1]..PACKET_AT[1] + PACKET_LEN].copy_from_slice(&packets[1]);

    // The 32 public values, as the verifier derives them from the header.
    let mut public = [F::ZERO; PUBLIC];
    for (i, c) in frame[40..200].chunks_exact(8).enumerate() {
        public[i] = F::from_u64(u64::from_le_bytes(c.try_into().unwrap()));
    }
    for (i, l) in limbs(fee).into_iter().enumerate() {
        public[20 + i] = F::from_u64(l);
    }
    for (i, c) in Sha3_256::digest(&frame[..HEADER_LEN])
        .chunks_exact(4)
        .enumerate()
    {
        public[24 + i] = F::from_u32(u32::from_le_bytes(c.try_into().unwrap()));
    }

    let amounts = [in_amounts[0], in_amounts[1], pay, change];
    let raw = prove_payment(profile, &public, &amounts, &blocks)?;
    if raw.is_empty() || raw.len() > profile.frame_len() - (HEADER_LEN + 4) {
        return Err(WalletError::Oversize);
    }
    frame[HEADER_LEN..HEADER_LEN + 4].copy_from_slice(&(raw.len() as u32).to_le_bytes());
    frame[HEADER_LEN + 4..HEADER_LEN + 4 + raw.len()].copy_from_slice(&raw);

    // The consensus verifier has the last word.
    match verify_frame(profile, network, &frame) {
        Ok(p) if p.root == root && p.tags == tags && p.outputs == outputs && p.fee == fee => {}
        _ => return Err(WalletError::Prove),
    }
    Ok(Built {
        frame,
        tags,
        outputs,
    })
}

// The lab's prover: trace, constraint check, proof, canonical compact encoding.
fn prove_payment(
    profile: Profile,
    public: &[F; PUBLIC],
    amounts: &[u64; 4],
    blocks: &[[u64; 13]],
) -> Result<Vec<u8>, WalletError> {
    let air = Pay::new();
    // The generators of a proving configuration are seeded by the operating system. The
    // verifier's fixed-seed configuration must never be used here.
    let (pcs, challenger, _) = scheme(&air, profile, rand::make_rng(), rand::make_rng());
    let config: ProverConfig = StarkConfig::new(joint::Joint::new(pcs), challenger);
    let w = trace(amounts, blocks);
    // A witness that does not satisfy the constraints stops here, before a proof is made.
    p3_air::check_constraints(&air, &w, public);
    let proof = prove(&config, &air, w, public).map_err(|_| WalletError::Prove)?;
    if proof.degree_bits != 11 || proof.ood_pow_witness != F::ZERO {
        return Err(WalletError::Prove);
    }
    // The proof is the same serde structure whichever adapter type the configuration
    // names, so it is carried over to the verifier's type through its fixed encoding.
    let fixed = bincode::serialize(&proof).map_err(|_| WalletError::Prove)?;
    let proof: Proof<Config> = bincode::deserialize(&fixed).map_err(|_| WalletError::Prove)?;
    Ok(codec::encode(&proof))
}

// VEY Lab 06 R5, src/payment.rs `trace`, unchanged apart from taking the amounts and the
// recorded permutation inputs as two arguments.
fn trace(amounts: &[u64; 4], blocks: &[[u64; 13]]) -> RowMajorMatrix<F> {
    assert_eq!(blocks.len(), 80);
    let mut data = Vec::with_capacity(N * W);
    let mut total = 0u64;
    let mut reg = [F::ZERO; 4];
    let mut second = F::ZERO;
    for k in 0..84 {
        let mut a = [F::ZERO; W];
        a[24..28].copy_from_slice(&reg);
        a[28..32].copy_from_slice(&limbs(total).map(F::from_u64));
        a[32] = second;
        match slot(k) {
            Slot::Amount(s) => {
                let amount = amounts[s];
                let new = if s < 2 {
                    total.wrapping_add(amount)
                } else {
                    total.wrapping_sub(amount)
                };
                let sum = F::from_u64(limbs(amount).iter().sum());
                a[..4].copy_from_slice(
                    &blocks[if s < 2 { s * 37 + 3 } else { 76 + (s - 2) * 3 }][..4]
                        .try_into()
                        .map(|x: [u64; 4]| x.map(F::from_u64))
                        .unwrap(),
                );
                a[4..8].copy_from_slice(&limbs(amount).map(F::from_u64));
                a[32..36].copy_from_slice(&limbs(new).map(F::from_u64));
                for r in 0..12 {
                    a[8..24].fill(F::ZERO);
                    if r < 8 {
                        let x = if r < 4 {
                            limbs(amount)[r]
                        } else {
                            limbs(new)[r - 4]
                        };
                        for i in 0..16 {
                            a[8 + i] = F::from_u64(x >> i & 1)
                        }
                    }
                    if r == 11 {
                        let mut carry = 0;
                        for i in 0..4 {
                            carry = (limbs(if s < 2 { total } else { new })[i]
                                + limbs(amount)[i]
                                + carry)
                                >> 16;
                            a[8 + i] = F::from_u64(carry);
                        }
                        a[12] = sum.try_inverse().unwrap_or(F::ZERO);
                    }
                    data.extend(a);
                }
                total = new;
                if s == 1 {
                    second = sum;
                }
            }
            Slot::Hash(s, j) => {
                let idx = if s < 2 {
                    s * 37 + j
                } else {
                    74 + (s - 2) * 3 + j - 1
                };
                let mut state: [F; 12] = from_fn(|i| F::from_u64(blocks[idx][i]));
                if j == 0 {
                    reg.copy_from_slice(&state[..4])
                }
                if j == 36 {
                    reg.copy_from_slice(&state[..4])
                }
                a[24..28].copy_from_slice(&reg);
                a[33] = F::from_u64(blocks[idx][12]);
                for r in 0..12 {
                    a[..12].copy_from_slice(&state);
                    let c = constants(r);
                    let mut next = state;
                    match r {
                        4..=6 => {
                            for j in 0..if r == 4 { 8 } else { 7 } {
                                let x = next[0] + c[j];
                                a[12 + j] = x.cube();
                                next[0] = x.exp_const_u64::<7>();
                                if j < 7 {
                                    a[partial_word(j)] = next[0]
                                }
                                L::internal_linear_layer(&mut next);
                            }
                        }
                        11 => (),
                        _ => {
                            if r == 0 {
                                L::external_linear_layer(&mut next);
                            }
                            for i in 0..12 {
                                let x = next[i] + c[i];
                                a[12 + i] = x.cube();
                                next[i] = x.exp_const_u64::<7>()
                            }
                            L::external_linear_layer(&mut next)
                        }
                    }
                    data.extend(a);
                    state = next;
                }
            }
            Slot::Pad => {
                for _ in 0..32 {
                    data.extend(a)
                }
            }
        }
    }
    while data.len() < N * W {
        let mut row = [F::ZERO; W];
        row[24..28].copy_from_slice(&reg);
        row[28..32].copy_from_slice(&limbs(total).map(F::from_u64));
        row[32] = second;
        data.extend(row)
    }
    RowMajorMatrix::new(data, W)
}
