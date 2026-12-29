// Copyright (c) 2026, The Veylorah Project
//
// Post-quantum soundness kit: the Rust half. See docs/pq-soundness-kit.md.
//
// This file and the others in this directory are compiled only into the tests of the crate
// in src/pq/pq_rust, with its `prover` feature, through one `#[path]` line in
// src/prover/mod.rs. They are not part of any library or node build. They change nothing in
// the verifier, the constraints or the prover; they call them.
//
// Every test here is #[ignore]d so that the crate's ordinary `cargo test` is unchanged; the
// kit's runner (contrib/pq-soundness/run-all.sh) runs them by name with `--ignored`.
//
// Environment:
//   PQKIT_MODE   quick (default) or full
//   PQKIT_OUT    directory for results and the negative corpus (default: target/pqkit)
//   PQKIT_SHARD  i/n: run only every n-th unit of work starting at i (for CI matrices)
//
// Every test prints lines "KIT-RESULT <text>" (the row of the runner's table) and, where it
// counts things, "KIT-COUNT <name> <number>" (read by the runner and the CI summary).
#![allow(clippy::needless_range_loop)]

use super::*;
use crate::air::Pay;
use p3_air::{Air, BaseAir, DebugConstraintBuilder};
use p3_field::PrimeCharacteristicRing;
use p3_matrix::dense::RowMajorMatrixView;
use p3_matrix::stack::ViewPair;
use std::io::Write as _;
use std::path::PathBuf;

mod binding;
mod forgery;
mod mutation;
mod params;
mod shapes;
mod zk;

// ------------------------------------------------------------------------------------------
// Environment and output
// ------------------------------------------------------------------------------------------

pub(crate) fn full() -> bool {
    std::env::var("PQKIT_MODE").map(|m| m == "full").unwrap_or(false)
}

pub(crate) fn out_dir() -> PathBuf {
    let d = std::env::var("PQKIT_OUT").map(PathBuf::from).unwrap_or_else(|_| {
        PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("target/pqkit")
    });
    std::fs::create_dir_all(&d).unwrap();
    d
}

/// (index, count) of this shard; (0, 1) when not sharded.
pub(crate) fn shard() -> (usize, usize) {
    match std::env::var("PQKIT_SHARD") {
        Ok(s) => {
            let (a, b) = s.split_once('/').expect("PQKIT_SHARD is i/n");
            let (a, b) = (a.parse().unwrap(), b.parse().unwrap());
            assert!(a < b);
            (a, b)
        }
        Err(_) => (0, 1),
    }
}
pub(crate) fn mine(unit: usize) -> bool {
    let (i, n) = shard();
    unit % n == i
}

pub(crate) fn count(name: &str, n: impl std::fmt::Display) {
    println!("KIT-COUNT {name} {n}");
}

/// Appends one line to a results file in the output directory.
pub(crate) fn record(file: &str, line: &str) {
    let mut f = std::fs::OpenOptions::new()
        .create(true)
        .append(true)
        .open(out_dir().join(file))
        .unwrap();
    writeln!(f, "{line}").unwrap();
}

/// The negative corpus: one file per case, `<profile byte> <8-byte network tag> <frame>`,
/// the same format the fuzz target `verify_arbitrary` and the `pq-verdict` tool read. The
/// expected verdict (always a rejection here) goes into the index.
pub(crate) fn corpus_case(set: &str, name: &str, profile: Profile, network: &[u8; 8], frame: &[u8]) {
    let dir = out_dir().join("corpus").join(set);
    std::fs::create_dir_all(&dir).unwrap();
    let mut data = Vec::with_capacity(9 + frame.len());
    data.push(profile as u8);
    data.extend_from_slice(network);
    data.extend_from_slice(frame);
    std::fs::write(dir.join(name), data).unwrap();
}

/// Silences the default panic message while a closure that may panic runs; the panic is
/// still counted by the caller through `catch_unwind`.
pub(crate) fn quietly<T>(f: impl FnOnce() -> T + std::panic::UnwindSafe) -> std::thread::Result<T> {
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());
    let _g = LOCK.lock().unwrap_or_else(|e| e.into_inner());
    let hook = std::panic::take_hook();
    std::panic::set_hook(Box::new(|_| {}));
    let r = std::panic::catch_unwind(f);
    std::panic::set_hook(hook);
    r
}

/// The kit's own deterministic generator (SplitMix64). Nothing secret depends on it.
pub(crate) struct Rng(u64);
impl Rng {
    pub(crate) fn new(seed: u64) -> Self {
        Self(seed ^ 0x9e37_79b9_7f4a_7c15)
    }
    pub(crate) fn next(&mut self) -> u64 {
        self.0 = self.0.wrapping_add(0x9e37_79b9_7f4a_7c15);
        let mut z = self.0;
        z = (z ^ (z >> 30)).wrapping_mul(0xbf58_476d_1ce4_e5b9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94d0_49bb_1331_11eb);
        z ^ (z >> 31)
    }
    pub(crate) fn below(&mut self, n: usize) -> usize {
        (self.next() % n as u64) as usize
    }
    pub(crate) fn field(&mut self) -> F {
        F::from_u64(self.next() % F::ORDER_U64)
    }
    pub(crate) fn nonzero_field(&mut self) -> F {
        loop {
            let x = self.field();
            if x != F::ZERO {
                return x;
            }
        }
    }
    pub(crate) fn digest(&mut self) -> Digest {
        field_to_digest(&from_fn(|_| self.field()))
    }
}

// ------------------------------------------------------------------------------------------
// Fixtures
// ------------------------------------------------------------------------------------------

pub(crate) fn fixture(name: &str) -> Vec<u8> {
    crate::tests::fixture(name)
}

/// Every saved frame, with its profile and the network tag it was made for.
pub(crate) fn saved_frames() -> Vec<(&'static str, Profile, [u8; 8])> {
    let s = *b"SYNTH001";
    vec![
        ("pilot.a8", Profile::A8, s),
        ("two.a8", Profile::A8, s),
        ("padded.a8", Profile::A8, s),
        ("capacity.a8", Profile::A8, s),
        ("chain.a8", Profile::A8, s),
        ("chain-respend.a8", Profile::A8, s),
        ("chain-dupout.a8", Profile::A8, s),
        ("testnet.a8", Profile::A8, *b"VEYTEST1"),
        ("testnet-respend.a8", Profile::A8, *b"VEYTEST1"),
        ("mainnet.a8", Profile::A8, *b"VEYMAIN1"),
        ("mainnet-respend.a8", Profile::A8, *b"VEYMAIN1"),
        ("standalone.a9", Profile::A9, s),
    ]
}

pub(crate) fn proof_len(frame: &[u8]) -> usize {
    u32::from_le_bytes(frame[HEADER_LEN..HEADER_LEN + 4].try_into().unwrap()) as usize
}

pub(crate) fn decode_frame(frame: &[u8]) -> Proof<Config> {
    let n = proof_len(frame);
    codec::decode(&frame[HEADER_LEN + 4..HEADER_LEN + 4 + n]).expect("saved frame decodes")
}

/// A copy of a proof (the proof type has no Clone): through its fixed encoding.
pub(crate) fn clone_proof(p: &Proof<Config>) -> Proof<Config> {
    bincode::deserialize(&bincode::serialize(p).unwrap()).unwrap()
}

/// Puts an encoded proof into a frame whose header (the first HEADER_LEN bytes) is kept.
pub(crate) fn with_proof(frame: &[u8], raw: &[u8]) -> Option<Vec<u8>> {
    if raw.is_empty() || raw.len() > frame.len() - HEADER_LEN - 4 {
        return None;
    }
    let mut f = frame[..HEADER_LEN].to_vec();
    f.resize(frame.len(), 0);
    f[HEADER_LEN..HEADER_LEN + 4].copy_from_slice(&(raw.len() as u32).to_le_bytes());
    f[HEADER_LEN + 4..HEADER_LEN + 4 + raw.len()].copy_from_slice(raw);
    Some(f)
}

/// Encodes a proof struct the way the wallet does. `None` if the wire format cannot carry
/// it (the encoder refuses shapes outside the locked schema, or the byte budget).
pub(crate) fn encode(p: &Proof<Config>) -> Option<Vec<u8>> {
    quietly(std::panic::AssertUnwindSafe(|| codec::encode(p))).ok()
}

// ------------------------------------------------------------------------------------------
// Witnesses: the wallet's construction of a payment, step by step, with places to make it
// wrong on purpose. Kept as close to `build_payment` as possible; `honest_matches_wallet`
// checks that the untampered path gives what the wallet gives.
// ------------------------------------------------------------------------------------------

#[derive(Clone)]
pub(crate) struct Scenario {
    pub profile: Profile,
    pub network: [u8; 8],
    /// Amounts of the two inputs; a zero second amount means "one real input and the
    /// wallet's dummy second slot".
    pub inputs: [u64; 2],
    pub pay: u64,
    pub change: u64,
    pub fee: u64,
    pub context: [u8; CONTEXT_LEN],
    /// Leaves of other people in the tree before the wallet's notes.
    pub others: usize,
    pub seed: u64,
}
impl Scenario {
    pub(crate) fn two_inputs(profile: Profile, network: [u8; 8]) -> Self {
        Self {
            profile,
            network,
            inputs: [61, 47],
            pay: 70,
            change: 31,
            fee: 7,
            context: [3; CONTEXT_LEN],
            others: 3,
            seed: 1,
        }
    }
    pub(crate) fn one_input(profile: Profile, network: [u8; 8]) -> Self {
        Self {
            inputs: [1000, 0],
            pay: 900,
            change: 99,
            fee: 1,
            others: 5,
            seed: 2,
            ..Self::two_inputs(profile, network)
        }
    }
    /// Amounts with every 16-bit limb in use and carries in every limb.
    pub(crate) fn big(profile: Profile, network: [u8; 8]) -> Self {
        let a = 0x7fff_ffff_ffff_ffffu64;
        let b = 0x7fff_0000_ffff_0001u64;
        let fee = 0x0001_0001_0001_ffffu64;
        let pay = 0x8000_0000_0000_ffffu64;
        Self {
            inputs: [a, b],
            pay,
            change: a.wrapping_add(b).wrapping_sub(pay).wrapping_sub(fee),
            fee,
            others: 1,
            seed: 3,
            ..Self::two_inputs(profile, network)
        }
    }
}

/// Ways to make the witness or the statement wrong. Each is one invalid element.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum Tamper {
    None,
    /// The input's note is opened with a nonce that is not the one in its leaf.
    WrongNonce(usize),
    /// The input's note is opened with a different amount than its leaf holds.
    WrongInputAmount(usize),
    /// The spent tag is computed with a different spend key than the one owning the note.
    TagKey(usize),
    /// The note of another wallet, spent with this wallet's key: the leaf is the other
    /// wallet's, the owner digest is hashed from a key that does not own it.
    ForeignNote(usize),
    /// The second slot is a dummy (not in the tree) but carries a non-zero amount.
    DummyWithValue,
    /// The payment output commits to a different amount than the balance uses.
    OutputAmount(usize),
    /// The public header carries a different root / tag / output / fee than the witness.
    PublicRoot,
    PublicTag(usize),
    PublicOutput(usize),
    PublicFee,
    /// The authentication path walks with a side bit that is not 0 or 1.
    SideBit,
    /// An amount limb outside 16 bits (bits of the limb left as for the honest value).
    LimbRange,
}

pub(crate) struct Witness {
    pub trace: RowMajorMatrix<F>,
    pub public: [F; PUBLIC],
    /// The frame without its proof: header filled in, length prefix and proof zero.
    pub header: Vec<u8>,
    pub profile: Profile,
    pub network: [u8; 8],
}

fn seed_bytes(x: u64, who: u8) -> [u8; 32] {
    let mut s = [who; 32];
    s[..8].copy_from_slice(&x.to_le_bytes());
    s
}

/// Builds the witness of a scenario, with one tamper applied. Panics only on a scenario
/// that the wallet itself could not build (a kit bug).
pub(crate) fn witness(sc: &Scenario, tamper: Tamper) -> Witness {
    let mut rng = Rng::new(sc.seed.wrapping_mul(1000) + 17);
    let keys = Keys::from_seed(&seed_bytes(sc.seed, 0xA1));
    let recipient = Keys::from_seed(&seed_bytes(sc.seed, 0xB2));
    let stranger = Keys::from_seed(&seed_bytes(sc.seed, 0xC3));
    let real = if sc.inputs[1] == 0 { 1 } else { 2 };

    // The tree: other leaves, then the wallet's notes (and one of the stranger's).
    let mut leaves: Vec<Digest> = (0..sc.others).map(|_| rng.digest()).collect();
    let mut notes = vec![];
    for (k, &amount) in sc.inputs.iter().take(real).enumerate() {
        let nonce = keys.deposit_nonce(k as u64);
        leaves.push(note_leaf(&keys.opening(&nonce).unwrap(), amount).unwrap());
        notes.push((leaves.len() as u64 - 1, nonce, amount));
    }
    let foreign_nonce = stranger.deposit_nonce(9);
    let foreign_amount = sc.inputs[0];
    leaves.push(note_leaf(&stranger.opening(&foreign_nonce).unwrap(), foreign_amount).unwrap());
    let foreign_index = leaves.len() as u64 - 1;
    leaves.push(rng.digest());
    let tree = Tree::new(&leaves).unwrap();
    let root = tree.root();

    let mut blocks: Vec<[u64; 13]> = Vec::with_capacity(80);
    let mut tags = [[0u8; 32]; 2];
    let mut amounts_in = sc.inputs;
    // Value an input tamper adds on the input side; it goes to the change output so that the
    // amounts still balance and the tampered element is the only invalid one.
    let mut extra_change = 0u64;
    for slot in 0..2 {
        let (mut spend, mut nonce, mut recovery, mut amount, mut index) = if slot < real {
            let (index, nonce, amount) = notes[slot];
            (keys.spend, digest_to_field(&nonce).unwrap(), keys.recovery, amount, index)
        } else {
            let dummy = |rng: &mut Rng| -> [F; 4] { from_fn(|_| rng.field()) };
            (dummy(&mut rng), dummy(&mut rng), hash(dummy(&mut rng), ZERO, 7), 0, 1)
        };
        match tamper {
            Tamper::WrongNonce(s) if s == slot => nonce[0] += F::ONE,
            Tamper::WrongInputAmount(s) if s == slot => {
                amount += 1;
                amounts_in[slot] = amount;
                extra_change += 1;
            }
            Tamper::ForeignNote(s) if s == slot => {
                // The stranger's note: in this model the attacker knows its nonce,
                // recovery digest, amount and owner digest, but not its spend key.
                spend = keys.spend;
                nonce = digest_to_field(&foreign_nonce).unwrap();
                recovery = stranger.recovery;
                amount = foreign_amount;
                index = foreign_index;
                amounts_in[slot] = amount;
            }
            Tamper::DummyWithValue if slot == 1 => {
                amount = 5;
                amounts_in[1] = 5;
                extra_change += 5;
                index = 1;
            }
            _ => {}
        }
        let owner = hash_rec(spend, ZERO, 1, 0, &mut blocks);
        // ForeignNote: the leaf is built over the stranger's owner digest, so it is the
        // stranger's real leaf in the tree, while the owner-hash row above is over the
        // attacker's own key.
        let owner_in_leaf = match tamper {
            Tamper::ForeignNote(s) if s == slot => stranger.owner,
            _ => owner,
        };
        let leaf = leaf_rec(owner_in_leaf, nonce, recovery, amount, &mut blocks);
        let mut cur = leaf;
        for (r, sib) in tree.path(index).into_iter().enumerate() {
            cur = if (index >> r) & 1 == 1 {
                hash_rec(sib, cur, 6, 1, &mut blocks)
            } else {
                hash_rec(cur, sib, 6, 0, &mut blocks)
            };
        }
        let tag_key = match tamper {
            Tamper::TagKey(s) if s == slot => stranger.spend,
            _ => spend,
        };
        tags[slot] = field_to_digest(&hash_rec(leaf, tag_key, 5, 0, &mut blocks));
    }

    let mut magic = [0u8; 16];
    magic[..8].copy_from_slice(sc.profile.magic());
    magic[8..].copy_from_slice(&sc.network);
    let own = keys.address();
    let mut outputs = [[0u8; 32]; 2];
    let mut packets = [[0u8; PACKET_LEN]; 2];
    let mut amounts_out = [sc.pay, sc.change];
    for (k, (address, owner, recovery, amount)) in [
        (recipient.address(), recipient.owner, recipient.recovery, sc.pay),
        (own, keys.owner, keys.recovery, sc.change + extra_change),
    ]
    .into_iter()
    .enumerate()
    {
        let nonce: [F; 4] = from_fn(|_| rng.field());
        // OutputAmount: the commitment is to `amount + 1000`, the balance uses `amount`.
        let committed = match tamper {
            Tamper::OutputAmount(o) if o == k => amount + 1000,
            _ => amount,
        };
        let leaf = field_to_digest(&leaf_rec(owner, nonce, recovery, committed, &mut blocks));
        packets[k] = seal(&magic, &address, &field_to_digest(&nonce), committed, &leaf).unwrap();
        outputs[k] = leaf;
        amounts_out[k] = amount;
    }
    assert_eq!(blocks.len(), 80);

    let mut header = vec![0u8; sc.profile.frame_len()];
    header[..16].copy_from_slice(&magic);
    header[CONTEXT_AT..CONTEXT_AT + CONTEXT_LEN].copy_from_slice(&sc.context);
    let mut h_root = root;
    let mut h_tags = tags;
    let mut h_outputs = outputs;
    let mut h_fee = sc.fee;
    match tamper {
        // Another root that is a real note-tree root: the tree without its last leaf.
        Tamper::PublicRoot => h_root = Tree::new(&leaves[..leaves.len() - 1]).unwrap().root(),
        Tamper::PublicTag(s) => h_tags[s] = rng.digest(),
        Tamper::PublicOutput(o) => h_outputs[o] = rng.digest(),
        Tamper::PublicFee => h_fee += 1,
        _ => {}
    }
    header[40..72].copy_from_slice(&h_root);
    header[72..104].copy_from_slice(&h_tags[0]);
    header[104..136].copy_from_slice(&h_tags[1]);
    header[136..168].copy_from_slice(&h_outputs[0]);
    header[168..200].copy_from_slice(&h_outputs[1]);
    header[200..208].copy_from_slice(&h_fee.to_le_bytes());
    header[PACKET_AT[0]..PACKET_AT[0] + PACKET_LEN].copy_from_slice(&packets[0]);
    header[PACKET_AT[1]..PACKET_AT[1] + PACKET_LEN].copy_from_slice(&packets[1]);
    let public = public_of(&header);

    let amounts = [amounts_in[0], amounts_in[1], amounts_out[0], amounts_out[1]];
    let mut t = trace(&amounts, &blocks);
    match tamper {
        Tamper::SideBit => {
            // First path step of input 0: row 12 * (slot of j=4), column 33.
            let k = (0..76).find(|&k| matches!(crate::air::slot(k), crate::air::Slot::Hash(0, 4))).unwrap();
            for r in 0..12 {
                t.values[(12 * k + r) * W + 33] = F::from_u64(2);
            }
        }
        Tamper::LimbRange => {
            // Amount slot of the payment: limb 0 one 2^16 higher, limb 1 one lower, so the
            // value is the same but limb 0 is out of range. Bits stay the honest ones.
            let k = (0..84).find(|&k| matches!(crate::air::slot(k), crate::air::Slot::Amount(2))).unwrap();
            for r in 0..12 {
                let row = (12 * k + r) * W;
                t.values[row + 4] += F::from_u64(65536);
                t.values[row + 5] -= F::ONE;
            }
        }
        _ => {}
    }
    Witness {
        trace: t,
        public,
        header,
        profile: sc.profile,
        network: sc.network,
    }
}

/// The 32 public values of a header, derived exactly as the verifier derives them.
pub(crate) fn public_of(header: &[u8]) -> [F; PUBLIC] {
    let mut v = [F::ZERO; PUBLIC];
    for (i, c) in header[40..200].chunks_exact(8).enumerate() {
        v[i] = F::from_u64(u64::from_le_bytes(c.try_into().unwrap()));
    }
    for (i, c) in header[200..208].chunks_exact(2).enumerate() {
        v[20 + i] = F::from_u16(u16::from_le_bytes(c.try_into().unwrap()));
    }
    for (i, c) in Sha3_256::digest(&header[..HEADER_LEN]).chunks_exact(4).enumerate() {
        v[24 + i] = F::from_u32(u32::from_le_bytes(c.try_into().unwrap()));
    }
    v
}

/// Proves a trace with the wallet's configuration (operating-system generators) and NO
/// constraint check first, so that an invalid witness reaches the verifier as a real proof.
/// Returns the encoded proof, or `None` if the prover itself refused or panicked.
pub(crate) fn prove_unchecked<A>(profile: Profile, air: &A, trace: RowMajorMatrix<F>, public: &[F; PUBLIC]) -> Option<Vec<u8>>
where
    A: p3_air::Air<p3_air::symbolic::SymbolicAirBuilder<F>>
        + for<'a> p3_air::Air<p3_uni_stark::ProverConstraintFolder<'a, ProverConfig>>
        + for<'a> p3_air::Air<DebugConstraintBuilder<'a, F>>
        + Sync,
{
    let pay = Pay::new();
    let (pcs, challenger, _) = scheme(&pay, profile, rand::make_rng(), rand::make_rng());
    let config: ProverConfig = StarkConfig::new(joint::Joint::new(pcs), challenger);
    let proof = quietly(std::panic::AssertUnwindSafe(|| p3_uni_stark::prove(&config, air, trace, public))).ok()?.ok()?;
    let fixed = bincode::serialize(&proof).ok()?;
    let proof: Proof<Config> = bincode::deserialize(&fixed).ok()?;
    encode(&proof)
}

/// Frame of a witness with a proof made for it (valid or not).
pub(crate) fn frame_of(w: &Witness, raw: &[u8]) -> Vec<u8> {
    with_proof(&w.header, raw).expect("proof fits the frame")
}

// ------------------------------------------------------------------------------------------
// Constraint evaluation on one window of two rows
// ------------------------------------------------------------------------------------------

pub(crate) struct Checker<A> {
    pub air: A,
    periodic: Vec<Vec<F>>,
}
impl<A> Checker<A>
where
    A: BaseAir<F> + for<'a> Air<DebugConstraintBuilder<'a, F>>,
{
    pub(crate) fn new(air: A) -> Self {
        let periodic = (0..N).map(|r| air.periodic_values(r)).collect();
        Self { air, periodic }
    }
    /// Indices of the constraints that fail on the window (row r, row r+1 mod N).
    pub(crate) fn window(&self, t: &[F], public: &[F], r: usize) -> Vec<usize> {
        let r = r % N;
        let n = (r + 1) % N;
        let local = &t[r * W..(r + 1) * W];
        let next = &t[n * W..(n + 1) * W];
        let pair = ViewPair::new(RowMajorMatrixView::new_row(local), RowMajorMatrixView::new_row(next));
        let empty: [F; 0] = [];
        let prep = ViewPair::new(RowMajorMatrixView::new(&empty[..], 0), RowMajorMatrixView::new(&empty[..], 0));
        let mut b = DebugConstraintBuilder::new(
            r,
            pair,
            prep,
            public,
            F::from_bool(r == 0),
            F::from_bool(r == N - 1),
            F::from_bool(r != N - 1),
            &self.periodic[r],
        );
        self.air.eval(&mut b);
        b.failures().iter().map(|f| f.constraint).collect()
    }
    pub(crate) fn window_ok(&self, t: &[F], public: &[F], r: usize) -> bool {
        self.window(t, public, r).is_empty()
    }
    /// First failing (row, constraint) of a whole trace.
    pub(crate) fn first_failure(&self, t: &[F], public: &[F]) -> Option<(usize, usize)> {
        (0..N).find_map(|r| self.window(t, public, r).first().map(|&c| (r, c)))
    }
}

/// A description of trace row `r` for reports: slot kind and row within the slot.
pub(crate) fn row_class(r: usize) -> String {
    let k = r / 12;
    if k >= 84 {
        return "pad".into();
    }
    match crate::air::slot(k) {
        crate::air::Slot::Hash(s, j) => {
            let what = match j {
                0 => "owner".to_string(),
                1 => "link".into(),
                2 => "opening".into(),
                3 => "leaf".into(),
                4..=34 => "path".into(),
                35 => "root".into(),
                36 => "tag".into(),
                _ => format!("j{j}"),
            };
            format!("hash{s}.{what}.r{}", r % 12)
        }
        crate::air::Slot::Amount(s) => format!("amount{s}.r{}", r % 12),
        crate::air::Slot::Pad => "pad".into(),
    }
}

// ------------------------------------------------------------------------------------------
// The kit's own sanity check: the untampered witness is the wallet's.
// ------------------------------------------------------------------------------------------

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_honest_witnesses() {
    let mut proofs = 0;
    for net in [*b"VEYMAIN1", *b"SYNTH001"] {
        for profile in [Profile::A8, Profile::A9] {
            for sc in [Scenario::two_inputs(profile, net), Scenario::one_input(profile, net), Scenario::big(profile, net)] {
                let w = witness(&sc, Tamper::None);
                let checker = Checker::new(Pay::new());
                assert_eq!(checker.first_failure(&w.trace.values, &w.public), None, "honest witness fails the constraints");
                // The wallet's own check panics on a bad witness.
                p3_air::check_constraints(&checker.air, &w.trace, &w.public);
                // Proving is slow; one proof per profile and network is enough here.
                if full() || (sc.seed == 1 && profile == Profile::A8 && net == *b"VEYMAIN1") {
                    let raw = prove_unchecked(profile, &Pay::new(), w.trace.clone(), &w.public).expect("honest proof");
                    let f = frame_of(&w, &raw);
                    let p = verify_frame(profile, &net, &f).expect("honest frame verifies");
                    // Kept as an accepted case: the determinism step and the Plonky3 cross check
                    // replay it.
                    corpus_case("honest", &format!("{}-{}-{}", profile as u8, String::from_utf8_lossy(&net), sc.seed), profile, &net, &f);
                    assert_eq!(p.fee, sc.fee);
                    proofs += 1;
                }
            }
        }
    }
    // The wallet's own path on the same notes gives the same root and tags.
    let sc = Scenario::two_inputs(Profile::A8, *b"VEYMAIN1");
    let w = witness(&sc, Tamper::None);
    let keys = Keys::from_seed(&seed_bytes(sc.seed, 0xA1));
    let leaves_header = parse_public(Profile::A8, b"VEYMAIN1", &{
        let mut f = w.header.clone();
        // a minimal valid length prefix so that parse_public reads the header
        f[HEADER_LEN..HEADER_LEN + 4].copy_from_slice(&1u32.to_le_bytes());
        f[HEADER_LEN + 4] = 1;
        f
    })
    .unwrap();
    for s in 0..2 {
        let nonce = keys.deposit_nonce(s as u64);
        let leaf = note_leaf(&keys.opening(&nonce).unwrap(), sc.inputs[s]).unwrap();
        assert_eq!(keys.tag(&leaf).unwrap(), leaves_header.tags[s], "tag of input {s}");
    }
    count("honest_proofs", proofs);
    println!("KIT-RESULT the kit's witnesses satisfy the constraints and {proofs} honest proofs of them verify");
}
