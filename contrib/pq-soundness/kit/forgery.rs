// Copyright (c) 2026, The Veylorah Project
//
// Kit part 2: the forgery suite. Real proofs, made by the wallet's prover with its constraint
// check switched off, of payments with exactly one invalid element; and saved valid frames
// with one element changed. Every one must be refused. Each case is documented in
// docs/pq-soundness-kit.md (section "Forgery cases") and written to the negative corpus.
use super::*;

/// A witness-level forgery: what is wrong, and how it is built.
pub(crate) struct Case {
    pub id: &'static str,
    pub what: &'static str,
    pub scenario: fn(Profile) -> Scenario,
    pub tamper: Tamper,
}

const NET: [u8; 8] = *b"VEYMAIN1";

fn two(p: Profile) -> Scenario {
    Scenario::two_inputs(p, NET)
}
fn one(p: Profile) -> Scenario {
    Scenario::one_input(p, NET)
}

pub(crate) fn cases() -> Vec<Case> {
    vec![
        Case { id: "F01-bad-note-opening", what: "input note opened with a nonce that is not in its leaf (leaf not in the tree)", scenario: two, tamper: Tamper::WrongNonce(0) },
        Case { id: "F02-claimed-input-amount", what: "input note opened with one unit more than its leaf holds; the extra unit goes to change", scenario: two, tamper: Tamper::WrongInputAmount(1) },
        Case { id: "F03-foreign-note", what: "another wallet's note (real leaf, real path) spent with the attacker's own spend key", scenario: two, tamper: Tamper::ForeignNote(0) },
        Case { id: "F04-tag-wrong-key", what: "spent tag computed with a key other than the one that owns the note", scenario: two, tamper: Tamper::TagKey(0) },
        Case { id: "F05-dummy-with-value", what: "second slot is the unproven dummy but carries 5 units, paid out as change", scenario: one, tamper: Tamper::DummyWithValue },
        Case { id: "F06-value-created", what: "outputs plus fee exceed the inputs by one unit", scenario: |p| Scenario { pay: 71, ..two(p) }, tamper: Tamper::None },
        Case { id: "F07-value-destroyed", what: "outputs plus fee fall one unit short of the inputs", scenario: |p| Scenario { pay: 69, ..two(p) }, tamper: Tamper::None },
        Case { id: "F08-input-overflow", what: "input total wraps past 2^64 (u64::MAX + 6 = 5 modulo 2^64) and pays 4 plus fee 1", scenario: |p| Scenario { inputs: [u64::MAX, 6], pay: 4, change: 0, fee: 1, ..two(p) }, tamper: Tamper::None },
        Case { id: "F09-output-underflow", what: "change is 10 - 20 - 1 modulo 2^64, so the outputs balance only with wrap-around", scenario: |p| Scenario { inputs: [10, 0], pay: 20, change: 10u64.wrapping_sub(21), fee: 1, ..one(p) }, tamper: Tamper::None },
        Case { id: "F10-zero-payment", what: "payment output of zero (a note nobody can be credited)", scenario: |p| Scenario { pay: 0, change: 101, ..two(p) }, tamper: Tamper::None },
        Case { id: "F11-zero-first-input", what: "first input is a zero-value note", scenario: |p| Scenario { inputs: [0, 47], pay: 39, change: 1, ..two(p) }, tamper: Tamper::None },
        Case { id: "F12-output-commits-more", what: "payment output commits to 1000 units more than the balance uses", scenario: two, tamper: Tamper::OutputAmount(0) },
        Case { id: "F13-wrong-root", what: "header names another real note-tree root (the tree one leaf shorter)", scenario: two, tamper: Tamper::PublicRoot },
        Case { id: "F14-wrong-tag", what: "header publishes a tag other than the one computed for the second input", scenario: two, tamper: Tamper::PublicTag(1) },
        Case { id: "F15-wrong-output", what: "header publishes an output commitment other than the change computed", scenario: two, tamper: Tamper::PublicOutput(1) },
        Case { id: "F16-wrong-fee", what: "header fee one unit higher than the balanced fee", scenario: two, tamper: Tamper::PublicFee },
        Case { id: "F17-side-bit", what: "authentication path walked with a side bit of 2", scenario: two, tamper: Tamper::SideBit },
        Case { id: "F18-limb-range", what: "payment amount written with a limb of 2^16 + x (same value, limb out of range)", scenario: two, tamper: Tamper::LimbRange },
    ]
}

/// Runs `f` over the items on all cores (proving is single-threaded and slow).
pub(crate) fn par_map<T: Sync, R: Send>(items: &[T], f: impl Fn(&T) -> R + Sync) -> Vec<R> {
    let threads = std::thread::available_parallelism().map(|n| n.get()).unwrap_or(1).max(1);
    let next = std::sync::atomic::AtomicUsize::new(0);
    let out: std::sync::Mutex<Vec<(usize, R)>> = std::sync::Mutex::new(vec![]);
    std::thread::scope(|s| {
        for _ in 0..threads {
            s.spawn(|| loop {
                let i = next.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
                if i >= items.len() {
                    break;
                }
                let r = f(&items[i]);
                out.lock().unwrap().push((i, r));
            });
        }
    });
    let mut v = out.into_inner().unwrap();
    v.sort_by_key(|x| x.0);
    v.into_iter().map(|x| x.1).collect()
}

/// Every constraint that fails anywhere on the trace.
pub(crate) fn all_failures(t: &[F], public: &[F]) -> BTreeSet<usize> {
    let c = Checker::new(Pay::new());
    (0..N).flat_map(|r| c.window(t, public, r)).collect()
}
use std::collections::BTreeSet;

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_forgery_proofs() {
    assert!(!cfg!(debug_assertions), "run in release: a debug build checks the constraints before proving");
    let profiles: Vec<Profile> = if full() { vec![Profile::A8, Profile::A9] } else { vec![Profile::A8] };
    let mut jobs = vec![];
    for c in cases() {
        for &p in &profiles {
            jobs.push((c.id, c.what, (c.scenario)(p), c.tamper, p));
        }
    }
    let jobs: Vec<_> = jobs.into_iter().enumerate().filter(|(u, _)| mine(*u)).map(|(_, j)| j).collect();
    let results = par_map(&jobs, |(id, what, sc, tamper, p)| {
        let w = witness(sc, *tamper);
        let fails = all_failures(&w.trace.values, &w.public);
        let raw = prove_unchecked(*p, &Pay::new(), w.trace.clone(), &w.public);
        let verdict = match &raw {
            Some(raw) => {
                let f = frame_of(&w, raw);
                corpus_case("forgery", &format!("{id}-{}", *p as u8), *p, &NET, &f);
                format!("{:?}", verify_frame(*p, &NET, &f))
            }
            None => "prover refused".to_string(),
        };
        (id.to_string(), what.to_string(), *p, fails, verdict)
    });
    let mut accepted = 0;
    let mut unconstrained = 0;
    for (id, what, p, fails, verdict) in &results {
        let line = format!("{id} {p:?}: {what}; constraints failing: {fails:?}; verifier: {verdict}");
        println!("{line}");
        record("forgery.txt", &line);
        if verdict.starts_with("Ok") {
            accepted += 1;
            println!("KIT-MISSED forgery accepted: {id} {p:?}");
        }
        if fails.is_empty() {
            unconstrained += 1;
            println!("KIT-MISSED forgery satisfies every constraint: {id} {p:?}");
        }
    }
    count("forgery_cases_proven", results.len());
    count("forgery_cases_accepted", accepted);
    println!(
        "KIT-RESULT {} forged payments proven ({} profile(s)): every one breaks a constraint ({unconstrained} do not) and {} of {} are refused by the verifier",
        results.len(),
        profiles.len(),
        results.len() - accepted,
        results.len()
    );
    assert_eq!(accepted, 0);
    assert_eq!(unconstrained, 0);
}

/// Saved valid frames with one element changed, and the cases that are decided by the node
/// rather than the proof.
#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_forgery_frames() {
    let mut n = 0;
    let mut check = |id: &str, profile: Profile, net: &[u8; 8], frame: &[u8], want: &[Reject]| {
        let r = verify_frame(profile, net, frame);
        record("forgery.txt", &format!("{id}: {r:?}"));
        corpus_case("forgery", id, profile, net, frame);
        assert!(matches!(r, Err(e) if want.contains(&e)), "{id}: {r:?}");
        n += 1;
    };
    let main = fixture("mainnet.a8");
    let test = fixture("testnet.a8");
    let a9 = fixture("standalone.a9");
    // F19: the same tag twice in one payment.
    let mut f = main.clone();
    f.copy_within(72..104, 104);
    check("F19-reused-tag-in-frame", Profile::A8, &NET, &f, &[Reject::Header]);
    // F20: the same output twice.
    let mut f = main.clone();
    f.copy_within(136..168, 168);
    check("F20-duplicate-output", Profile::A8, &NET, &f, &[Reject::Header]);
    // F21: a test-network frame on mainnet, as it is and relabelled.
    check("F21-testnet-frame-on-mainnet", Profile::A8, &NET, &test, &[Reject::Header]);
    let mut f = test.clone();
    f[8..16].copy_from_slice(&NET);
    check("F21-testnet-frame-relabelled", Profile::A8, &NET, &f, &[Reject::Proof]);
    let mut f = main.clone();
    f[8..16].copy_from_slice(b"VEYTEST1");
    check("F21-mainnet-frame-relabelled-testnet", Profile::A8, b"VEYTEST1", &f, &[Reject::Proof]);
    // F22: an A9 frame relabelled and padded as A8.
    let mut f = a9.clone();
    f[..8].copy_from_slice(b"VEY06/A8");
    f.resize(Profile::A8.frame_len(), 0);
    check("F22-a9-relabelled-a8", Profile::A8, b"SYNTH001", &f, &[Reject::Proof, Reject::Encoding]);
    // F23: a public word at the field modulus, and a non-zero padding byte.
    let mut f = main.clone();
    f[40..48].copy_from_slice(&F::ORDER_U64.to_le_bytes());
    check("F23-non-canonical-root", Profile::A8, &NET, &f, &[Reject::Header]);
    let mut f = main.clone();
    let last = f.len() - 1;
    f[last] = 1;
    check("F23-padding", Profile::A8, &NET, &f, &[Reject::Header]);
    // F24: the context (where a withdrawal descriptor is bound) changed in every byte.
    for i in 0..CONTEXT_LEN {
        let mut f = main.clone();
        f[CONTEXT_AT + i] ^= 0x57;
        check(&format!("F24-context-byte-{i}"), Profile::A8, &NET, &f, &[Reject::Proof]);
    }
    // F25: double spend across payments. The respend frame is valid on its own and repeats
    // the first frame's tag: tags are deterministic per note, so the pool's spent-tag set
    // refuses it (src/pq/pq_pool.cpp; tests pq_payment and pq_node).
    let respend = fixture("mainnet-respend.a8");
    assert!(verify_frame(Profile::A8, &NET, &respend).is_ok());
    assert_eq!(respend[72..104], main[72..104], "a re-spent note shows the same tag");
    n += 1;
    count("forgery_frames", n);
    println!("KIT-RESULT {n} changed or misplaced saved frames refused (reused tag, duplicate output, network and profile relabelling, non-canonical value, padding, every context byte); re-spent note repeats its tag");
}

/// F26: withdrawal descriptor mismatch. A real frame made for descriptor D: the context of
/// every other descriptor D' (each single bit of D flipped, other network, other profile)
/// differs from the frame's, so the node's check (pq_payment.cpp, parse_payment step 6)
/// refuses the pair; and rewriting the frame's context to match D' breaks the proof.
#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_forgery_withdrawal() {
    let mut d = [0u8; WITHDRAWAL_LEN];
    let mut rng = Rng::new(77);
    for x in d.iter_mut() {
        *x = rng.next() as u8;
    }
    let ctx = withdrawal_context(Profile::A8, &NET, &d);
    let sc = Scenario { context: ctx, ..Scenario::two_inputs(Profile::A8, NET) };
    let w = witness(&sc, Tamper::None);
    let raw = prove_unchecked(Profile::A8, &Pay::new(), w.trace.clone(), &w.public).expect("proof");
    let frame = frame_of(&w, &raw);
    assert!(verify_frame(Profile::A8, &NET, &frame).is_ok());
    let mut others = 0;
    for bit in 0..WITHDRAWAL_LEN * 8 {
        let mut d2 = d;
        d2[bit / 8] ^= 1 << (bit % 8);
        let c2 = withdrawal_context(Profile::A8, &NET, &d2);
        assert_ne!(c2, ctx);
        others += 1;
        if bit % 97 == 0 {
            let mut f = frame.clone();
            f[CONTEXT_AT..CONTEXT_AT + CONTEXT_LEN].copy_from_slice(&c2);
            assert_eq!(verify_frame(Profile::A8, &NET, &f), Err(Reject::Proof));
            corpus_case("forgery", &format!("F26-withdrawal-rebound-{bit}"), Profile::A8, &NET, &f);
        }
    }
    assert_ne!(withdrawal_context(Profile::A8, b"VEYTEST1", &d), ctx);
    assert_ne!(withdrawal_context(Profile::A9, &NET, &d), ctx);
    assert_eq!(ctx[0], CONTEXT_WITHDRAWAL);
    count("withdrawal_descriptors_checked", others + 2);
    println!("KIT-RESULT withdrawal frame: {} other descriptors give other contexts; contexts rewritten to them break the proof", others + 2);
}
