// Copyright (c) 2026, The Veylorah Project
//
// Kit part 3: binding. Every public input and every part of a proof changed; all must be
// refused.
//
//   kit_binding_bytes     every byte of every header field (network tag, context, root, tags,
//                         commitments, fee, the encrypted notes), the length prefix, every
//                         proof byte and the padding, of the saved frames
//   kit_binding_words     every 8-byte word of the decoded proof changed by one and encoded
//                         again canonically, so that the change reaches the verifier itself
//   kit_binding_splice    each part of one valid proof replaced by the same part of another
//   kit_binding_cross     every saved frame under every network tag and profile
use super::*;

/// Named byte ranges of a frame.
pub(crate) fn regions(frame: &[u8]) -> Vec<(&'static str, std::ops::Range<usize>)> {
    let n = proof_len(frame);
    vec![
        ("magic", 0..8),
        ("network-tag", 8..16),
        ("context", CONTEXT_AT..CONTEXT_AT + CONTEXT_LEN),
        ("root", 40..72),
        ("tag0", 72..104),
        ("tag1", 104..136),
        ("output0", 136..168),
        ("output1", 168..200),
        ("fee", 200..208),
        ("note-packets", 208..HEADER_LEN),
        ("length-prefix", HEADER_LEN..HEADER_LEN + 4),
        ("proof", HEADER_LEN + 4..HEADER_LEN + 4 + n),
        ("padding", HEADER_LEN + 4 + n..frame.len()),
    ]
}

fn frames_for_mode() -> Vec<(&'static str, Profile, [u8; 8])> {
    let all = saved_frames();
    if full() {
        all
    } else {
        all.into_iter().filter(|(n, _, _)| ["two.a8", "mainnet.a8", "standalone.a9"].contains(n)).collect()
    }
}

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_binding_bytes() {
    let mut total = 0usize;
    let mut accepted = 0usize;
    let mut codes: std::collections::BTreeMap<String, usize> = Default::default();
    let mut unit = 0usize;
    for (name, profile, net) in frames_for_mode() {
        let frame = fixture(name);
        assert!(verify_frame(profile, &net, &frame).is_ok(), "{name} must verify");
        for (region, range) in regions(&frame) {
            unit += 1;
            if !mine(unit) {
                continue;
            }
            // Masks per byte: full mode three (one bit, cycling; all bits; top bit), quick mode
            // one; quick mode takes every byte of the header and a stride of the proof and
            // padding.
            let stride = if full() || !matches!(region, "proof" | "padding" | "note-packets") { 1 } else { 13 };
            let positions: Vec<usize> = range.clone().step_by(stride).collect();
            let items: Vec<(usize, u8)> = positions
                .iter()
                .flat_map(|&at| {
                    let m1 = 1u8 << (at % 8);
                    if full() { vec![(at, m1), (at, 0xFF), (at, 0x80)] } else { vec![(at, m1)] }
                })
                .collect();
            let res = forgery::par_map(&items, |&(at, m)| {
                let mut f = frame.clone();
                f[at] ^= m;
                verify_frame(profile, &net, &f)
            });
            for (k, r) in res.iter().enumerate() {
                total += 1;
                match r {
                    Ok(_) => {
                        accepted += 1;
                        println!("KIT-MISSED {name} {region} byte {} ^ {:#x} accepted", items[k].0, items[k].1);
                    }
                    Err(e) => *codes.entry(format!("{region}:{e:?}")).or_default() += 1,
                }
                if k % 211 == 0 {
                    let mut f = frame.clone();
                    f[items[k].0] ^= items[k].1;
                    corpus_case("binding", &format!("{name}-{region}-{}-{:02x}", items[k].0, items[k].1), profile, &net, &f);
                }
            }
            record("binding-bytes.txt", &format!("{name} {region} {}..{}: {} changes refused", range.start, range.end, res.iter().filter(|r| r.is_err()).count()));
        }
    }
    for (k, v) in &codes {
        record("binding-codes.txt", &format!("{k} {v}"));
    }
    count("binding_byte_changes", total);
    count("binding_byte_accepted", accepted);
    println!("KIT-RESULT {total} byte changes over every field of {} saved frame(s): {} refused, {accepted} accepted", frames_for_mode().len(), total - accepted);
    assert_eq!(accepted, 0);
}

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_binding_words() {
    let (mut total, mut accepted, mut unencodable) = (0usize, 0usize, 0usize);
    let mut by: std::collections::BTreeMap<String, usize> = Default::default();
    let mut unit = 0;
    for (name, profile, net) in frames_for_mode() {
        let frame = fixture(name);
        let proof = decode_frame(&frame);
        let fixed = bincode::serialize(&proof).unwrap();
        let words = fixed.len() / 8;
        let stride = if full() { 1 } else { 7 };
        let idx: Vec<usize> = (0..words).step_by(stride).filter(|_| { unit += 1; mine(unit) }).collect();
        let res = forgery::par_map(&idx, |&i| {
            let mut b = fixed.clone();
            // fixed is a sequence of 8-byte words apart from the option tags; change the
            // word at byte 8*i by one (modulo the field order when it is a field element)
            let at = 8 * i;
            if at + 8 > b.len() {
                return (None, "end");
            }
            let x = u64::from_le_bytes(b[at..at + 8].try_into().unwrap());
            let y = if x < F::ORDER_U64 - 1 { x + 1 } else { 0 };
            b[at..at + 8].copy_from_slice(&y.to_le_bytes());
            let p: Option<Proof<Config>> = quietly(std::panic::AssertUnwindSafe(|| bincode::deserialize::<Proof<Config>>(&b).ok())).ok().flatten();
            let Some(p) = p else { return (None, "does not deserialize") };
            let Some(raw) = encode(&p) else { return (None, "cannot be encoded") };
            let Some(f) = with_proof(&frame, &raw) else { return (None, "does not fit") };
            (Some((verify_frame(profile, &net, &f), f)), "")
        });
        for (k, (r, why)) in res.into_iter().enumerate() {
            match r {
                None => {
                    unencodable += 1;
                    *by.entry(format!("not a proof: {why}")).or_default() += 1;
                }
                Some((Ok(_), _)) => {
                    total += 1;
                    accepted += 1;
                    println!("KIT-MISSED {name}: proof word {} changed by one is accepted", idx[k]);
                }
                Some((Err(e), f)) => {
                    total += 1;
                    *by.entry(format!("{e:?}")).or_default() += 1;
                    if k % 97 == 0 {
                        corpus_case("binding-words", &format!("{name}-w{}", idx[k]), profile, &net, &f);
                    }
                }
            }
        }
    }
    for (k, v) in &by {
        record("binding-words.txt", &format!("{k} {v}"));
    }
    count("binding_word_changes", total);
    count("binding_word_accepted", accepted);
    println!("KIT-RESULT {total} proof words changed by one and re-encoded: {} refused ({:?}), {accepted} accepted; {unencodable} changes are not proofs at all (lengths, tags)", total - accepted, by);
    assert_eq!(accepted, 0);
}

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_binding_splice() {
    // Two valid frames of the same profile: every part of A replaced by B's.
    let pairs = [("mainnet.a8", "two.a8"), ("two.a8", "capacity.a8"), ("mainnet.a8", "mainnet-respend.a8")];
    let mut n = 0;
    for (a, b) in pairs {
        let fa = fixture(a);
        let net = saved_frames().into_iter().find(|x| x.0 == a).unwrap().2;
        let pa = decode_frame(&fa);
        let pb = decode_frame(&fixture(b));
        let mut variants: Vec<(&str, Proof<Config>)> = vec![];
        macro_rules! swap {
            ($name:expr, $($f:tt)+) => {{
                let mut p = clone_proof(&pa);
                let q = clone_proof(&pb);
                p.$($f)+ = q.$($f)+;
                variants.push(($name, p));
            }};
        }
        swap!("trace commitment", commitments.trace);
        swap!("quotient commitment", commitments.quotient_chunks);
        swap!("random commitment", commitments.random);
        swap!("trace openings", opened_values.trace_local);
        swap!("next-row openings", opened_values.trace_next);
        swap!("quotient openings", opened_values.quotient_chunks);
        swap!("random opening", opened_values.random);
        swap!("hiding evaluations", opening_proof.0);
        swap!("FRI commitments", opening_proof.1.commit_phase_commits);
        swap!("FRI input openings", opening_proof.1.input_openings);
        swap!("FRI query openings", opening_proof.1.commit_phase_openings);
        swap!("FRI final polynomial", opening_proof.1.final_poly);
        swap!("query grinding witness", opening_proof.1.query_pow_witness);
        swap!("batch grinding witness", opening_proof.1.batch_pow_witness);
        for (what, p) in variants {
            let Some(raw) = encode(&p) else { continue };
            let Some(f) = with_proof(&fa, &raw) else { continue };
            if f == fa {
                continue; // identical part (e.g. a zero grinding witness)
            }
            let r = verify_frame(Profile::A8, &net, &f);
            record("binding-splice.txt", &format!("{a} with {b}'s {what}: {r:?}"));
            corpus_case("binding-splice", &format!("{a}-{b}-{}", what.replace(' ', "_")), Profile::A8, &net, &f);
            assert!(r.is_err(), "{a} with {b}'s {what} accepted");
            n += 1;
        }
        // And B's whole proof under A's header.
        let f = with_proof(&fa, &codec::encode(&pb)).unwrap();
        assert!(verify_frame(Profile::A8, &net, &f).is_err());
        n += 1;
    }
    count("binding_splices", n);
    println!("KIT-RESULT {n} proofs with one part taken from another valid proof: all refused");
}

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_binding_cross() {
    let nets = [*b"SYNTH001", *b"VEYTEST1", *b"VEYMAIN1"];
    let mut n = 0;
    for (name, profile, own) in saved_frames() {
        let frame = fixture(name);
        for net in nets {
            for p in [Profile::A8, Profile::A9] {
                let r = verify_frame(p, &net, &frame);
                assert_eq!(r.is_ok(), p == profile && net == own, "{name} under {p:?} {}", String::from_utf8_lossy(&net));
                n += 1;
            }
            if net != own {
                let mut f = frame.clone();
                f[8..16].copy_from_slice(&net);
                assert_eq!(verify_frame(profile, &net, &f), Err(Reject::Proof), "{name} relabelled");
                n += 1;
            }
        }
    }
    count("binding_cross", n);
    println!("KIT-RESULT {n} checks of 12 saved frames under every network tag and profile: each verifies only under its own");
}
