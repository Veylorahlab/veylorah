// Copyright (c) 2026, The Veylorah Project
//
// Kit part 4 (portability): proofs of the wrong shape. The codec carries any shape the
// locked schema can express; the verifier must refuse all of them with an error, not a panic,
// because a panic is caught and reported as Reject::Internal, and the question for consensus
// is whether such an outcome could depend on the machine. Every variant that the wire format
// can carry is checked, and each panic is reported with its message (a "panic path").
use super::*;

type Mutator = (&'static str, fn(&mut Proof<Config>));

fn mutators() -> Vec<Mutator> {
    fn pop<T>(v: &mut Vec<T>) {
        v.pop();
    }
    fn dup<T: Clone>(v: &mut Vec<T>) {
        if let Some(x) = v.last().cloned() {
            v.push(x)
        }
    }
    vec![
        ("random commitment removed", |p| p.commitments.random = None),
        ("trace openings -1", |p| pop(&mut p.opened_values.trace_local)),
        ("trace openings +1", |p| dup(&mut p.opened_values.trace_local)),
        ("next-row openings removed", |p| p.opened_values.trace_next = None),
        ("next-row openings -1", |p| pop(p.opened_values.trace_next.as_mut().unwrap())),
        ("next-row openings +1", |p| dup(p.opened_values.trace_next.as_mut().unwrap())),
        ("quotient chunks -1", |p| pop(&mut p.opened_values.quotient_chunks)),
        ("quotient chunks +1", |p| dup(&mut p.opened_values.quotient_chunks)),
        ("quotient chunk 0 -1", |p| pop(&mut p.opened_values.quotient_chunks[0])),
        ("quotient chunk 7 +1", |p| dup(&mut p.opened_values.quotient_chunks[7])),
        ("quotient chunks emptied", |p| p.opened_values.quotient_chunks.clear()),
        ("random opening removed", |p| p.opened_values.random = None),
        ("random opening -1", |p| pop(p.opened_values.random.as_mut().unwrap())),
        ("random opening +1", |p| dup(p.opened_values.random.as_mut().unwrap())),
        ("hiding evaluations -1", |p| pop(&mut p.opening_proof.0)),
        ("hiding evaluations +1", |p| dup(&mut p.opening_proof.0)),
        ("hiding evaluations emptied", |p| p.opening_proof.0.clear()),
        ("hiding evaluations [0] -1", |p| pop(&mut p.opening_proof.0[0])),
        ("hiding evaluations [0][0] -1", |p| pop(&mut p.opening_proof.0[0][0])),
        ("hiding evaluations [0][0] +1", |p| dup(&mut p.opening_proof.0[0][0])),
        ("hiding evaluations [0][0][0] -1", |p| pop(&mut p.opening_proof.0[0][0][0])),
        ("FRI commitments -1", |p| pop(&mut p.opening_proof.1.commit_phase_commits)),
        ("FRI commitments +1", |p| dup(&mut p.opening_proof.1.commit_phase_commits)),
        ("FRI commitments emptied", |p| p.opening_proof.1.commit_phase_commits.clear()),
        ("commit grinding witnesses +1", |p| p.opening_proof.1.commit_pow_witnesses.push(F::ZERO)),
        ("input openings -1 (queries)", |p| pop(&mut p.opening_proof.1.input_openings)),
        ("input openings +1 (queries)", |p| dup(&mut p.opening_proof.1.input_openings)),
        ("input openings emptied", |p| p.opening_proof.1.input_openings.clear()),
        ("input opening 0: matrices -1", |p| pop(&mut p.opening_proof.1.input_openings[0].opened_values)),
        ("input opening 0: matrices +1", |p| dup(&mut p.opening_proof.1.input_openings[0].opened_values)),
        ("input opening 0: rows of matrix 0 -1", |p| pop(&mut p.opening_proof.1.input_openings[0].opened_values[0])),
        ("input opening 0: rows of matrix 0 +1", |p| dup(&mut p.opening_proof.1.input_openings[0].opened_values[0])),
        ("input opening 0: row values -1", |p| pop(&mut p.opening_proof.1.input_openings[0].opened_values[0][0])),
        ("input opening 0: row values +1", |p| dup(&mut p.opening_proof.1.input_openings[0].opened_values[0][0])),
        ("input opening 1: row values emptied", |p| p.opening_proof.1.input_openings[1].opened_values[0][0].clear()),
        ("input opening 0: salts -1", |p| pop(&mut p.opening_proof.1.input_openings[0].opening_proof.0)),
        ("input opening 0: salts +1", |p| dup(&mut p.opening_proof.1.input_openings[0].opening_proof.0)),
        ("input opening 0: salt 0 -1", |p| pop(&mut p.opening_proof.1.input_openings[0].opening_proof.0[0])),
        ("input opening 0: salt 0 emptied", |p| p.opening_proof.1.input_openings[0].opening_proof.0[0].clear()),
        ("input opening 0: siblings -1", |p| pop(&mut p.opening_proof.1.input_openings[0].opening_proof.1.sibling_hashes)),
        ("input opening 0: siblings +1", |p| dup(&mut p.opening_proof.1.input_openings[0].opening_proof.1.sibling_hashes)),
        ("input opening 0: siblings emptied", |p| p.opening_proof.1.input_openings[0].opening_proof.1.sibling_hashes.clear()),
        ("FRI query steps -1", |p| pop(&mut p.opening_proof.1.commit_phase_openings)),
        ("FRI query steps +1", |p| dup(&mut p.opening_proof.1.commit_phase_openings)),
        ("FRI query steps emptied", |p| p.opening_proof.1.commit_phase_openings.clear()),
        ("FRI step 0: sibling rows -1", |p| pop(&mut p.opening_proof.1.commit_phase_openings[0].sibling_values)),
        ("FRI step 0: sibling rows +1", |p| dup(&mut p.opening_proof.1.commit_phase_openings[0].sibling_values)),
        ("FRI step 0: sibling row 0 -1", |p| pop(&mut p.opening_proof.1.commit_phase_openings[0].sibling_values[0])),
        ("FRI step 0: sibling row 0 +1", |p| dup(&mut p.opening_proof.1.commit_phase_openings[0].sibling_values[0])),
        ("FRI step 0: sibling row 0 emptied", |p| p.opening_proof.1.commit_phase_openings[0].sibling_values[0].clear()),
        ("FRI step 0: salts -1", |p| pop(&mut p.opening_proof.1.commit_phase_openings[0].opening_proof.0)),
        ("FRI step 0: salts +1", |p| dup(&mut p.opening_proof.1.commit_phase_openings[0].opening_proof.0)),
        ("FRI step 0: siblings -1", |p| pop(&mut p.opening_proof.1.commit_phase_openings[0].opening_proof.1.sibling_hashes)),
        ("FRI step 0: siblings +1", |p| dup(&mut p.opening_proof.1.commit_phase_openings[0].opening_proof.1.sibling_hashes)),
        ("FRI step 0: siblings emptied", |p| p.opening_proof.1.commit_phase_openings[0].opening_proof.1.sibling_hashes.clear()),
        ("final polynomial -1", |p| pop(&mut p.opening_proof.1.final_poly)),
        ("final polynomial +1", |p| dup(&mut p.opening_proof.1.final_poly)),
        ("final polynomial halved", |p| p.opening_proof.1.final_poly.truncate(64)),
        ("final polynomial emptied", |p| p.opening_proof.1.final_poly.clear()),
        ("final polynomial doubled", |p| {
            let c = p.opening_proof.1.final_poly.clone();
            p.opening_proof.1.final_poly.extend(c)
        }),
        ("degree bits 10", |p| p.degree_bits = 10),
        ("degree bits 12", |p| p.degree_bits = 12),
        ("degree bits 63", |p| p.degree_bits = 63),
        ("OOD witness 1", |p| p.ood_pow_witness = F::ONE),
    ]
}

/// Surgery on the fixed encoding for the two commitments at its start (a Merkle cap of one
/// digest each): caps of zero and of two digests.
fn cap_variants(proof: &Proof<Config>) -> Vec<(&'static str, Vec<u8>)> {
    let fixed = bincode::serialize(proof).unwrap();
    let mut out = vec![];
    // layout: [len u64][digests...] trace cap, then the same for the quotient cap
    let len0 = u64::from_le_bytes(fixed[..8].try_into().unwrap()) as usize;
    let end0 = 8 + 32 * len0;
    for (name, which_end) in [("trace cap", end0), ("quotient cap", 0)] {
        let (start, end) = if which_end == end0 {
            (0, end0)
        } else {
            let l = u64::from_le_bytes(fixed[end0..end0 + 8].try_into().unwrap()) as usize;
            (end0, end0 + 8 + 32 * l)
        };
        let cap = &fixed[start + 8..end];
        let mut empty = fixed[..start].to_vec();
        empty.extend_from_slice(&0u64.to_le_bytes());
        empty.extend_from_slice(&fixed[end..]);
        out.push((if name == "trace cap" { "trace cap empty" } else { "quotient cap empty" }, empty));
        let mut two = fixed[..start].to_vec();
        two.extend_from_slice(&((cap.len() / 32 * 2) as u64).to_le_bytes());
        two.extend_from_slice(cap);
        two.extend_from_slice(cap);
        two.extend_from_slice(&fixed[end..]);
        out.push((if name == "trace cap" { "trace cap doubled" } else { "quotient cap doubled" }, two));
    }
    out
}

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_proof_shapes() {
    let (mut checked, mut not_carried, mut accepted) = (0, 0, 0);
    let mut panics: Vec<String> = vec![];
    for (name, profile, net) in [("mainnet.a8", Profile::A8, *b"VEYMAIN1"), ("standalone.a9", Profile::A9, *b"SYNTH001")] {
        let frame = fixture(name);
        let proof = decode_frame(&frame);
        let mut raws: Vec<(String, Option<Vec<u8>>)> = vec![];
        for (what, m) in mutators() {
            let mut p = clone_proof(&proof);
            let ok = quietly(std::panic::AssertUnwindSafe(|| m(&mut p))).is_ok();
            raws.push((what.to_string(), if ok { encode(&p) } else { None }));
        }
        for (what, fixed) in cap_variants(&proof) {
            let p: Option<Proof<Config>> = bincode::deserialize(&fixed).ok();
            raws.push((what.to_string(), p.and_then(|p| encode(&p))));
        }
        for (what, raw) in raws {
            let Some(raw) = raw else {
                not_carried += 1;
                record("proof-shapes.txt", &format!("{name} {what}: not expressible in the wire format"));
                continue;
            };
            let Some(f) = with_proof(&frame, &raw) else {
                not_carried += 1;
                continue;
            };
            // Look at the panic, if any, directly as well as through verify_frame.
            let msg = std::sync::Arc::new(std::sync::Mutex::new(None::<String>));
            let m2 = msg.clone();
            let hook = std::panic::take_hook();
            std::panic::set_hook(Box::new(move |info| {
                *m2.lock().unwrap() = Some(format!("{info}"));
            }));
            let r = verify_frame(profile, &net, &f);
            std::panic::set_hook(hook);
            checked += 1;
            corpus_case("shapes", &format!("{name}-{}", what.replace([' ', ':', '[', ']'], "_")), profile, &net, &f);
            record("proof-shapes.txt", &format!("{name} {what}: {r:?}"));
            match r {
                Ok(_) => {
                    accepted += 1;
                    println!("KIT-MISSED {name}: proof with {what} accepted");
                }
                Err(Reject::Internal) => {
                    let m = msg.lock().unwrap().clone().unwrap_or_default();
                    let line = format!("{name}: {what}: {m}");
                    println!("PANIC-PATH {line}");
                    panics.push(line);
                }
                Err(_) => {}
            }
        }
    }
    std::fs::write(out_dir().join("panic-paths.txt"), panics.join("\n") + "\n").unwrap();
    count("shape_variants", checked);
    count("shape_accepted", accepted);
    count("panic_paths", panics.len());
    println!(
        "KIT-RESULT {checked} proofs of the wrong shape: none accepted ({accepted}); {} reach a panic that is caught as Reject::Internal (see panic-paths.txt); {not_carried} shapes the wire format cannot carry",
        panics.len()
    );
    assert_eq!(accepted, 0);
}
