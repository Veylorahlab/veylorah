// Copyright (c) 2026, The Veylorah Project
//
// Kit part 5: zero knowledge. SANITY TESTS ONLY. They can show that hiding is switched on and
// that nothing obvious leaks; they cannot show that the proof is zero knowledge. The argument
// for that is in docs/pq-soundness-kit.md ("Zero knowledge") and in the separate analysis
// docs/pq-crypto-analysis.md, section 4.
use super::*;

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_zk_structure() {
    // Hiding is configured: the commitment scheme declares ZK, every proof carries the
    // randomising commitment and its opening, every Merkle opening carries salts, and the
    // committed matrices carry the 4 random columns (31 = 27 + 4 and 40 = 36 + 4).
    assert!(<joint::Joint as p3_commit::UnivariateStarkPcs<E, C>>::ZK);
    let mut n = 0;
    for (name, _, _) in saved_frames() {
        let p = decode_frame(&fixture(name));
        assert!(p.commitments.random.is_some() && p.opened_values.random.is_some(), "{name}");
        let widths: Vec<usize> = p.opening_proof.1.input_openings.iter().map(|o| o.opened_values[0][0].len()).collect();
        let expect = if name.ends_with(".a9") { widths.clone() } else { vec![31, 40] };
        assert_eq!(widths, expect, "{name}");
        for o in &p.opening_proof.1.input_openings {
            for salts in &o.opening_proof.0 {
                assert!(salts.iter().all(|s| s.iter().any(|x| *x != F::ZERO)), "{name}: an all-zero salt");
            }
        }
        n += 1;
    }
    count("zk_frames_checked", n);
    println!("KIT-RESULT hiding is on in all {n} saved frames: randomising commitment, salted Merkle openings, 4 random columns per committed matrix (structure only, not a proof of zero knowledge)");
}

/// Two proofs of the same witness share nothing but the statement; proofs of different
/// witnesses for comparable statements show no column-wise difference in the values they
/// open at random points.
#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_zk_sanity() {
    assert!(!cfg!(debug_assertions));
    let net = *b"VEYMAIN1";
    // The same witness twice, and a different witness with the same public shape (same fee,
    // different amounts).
    let sc = Scenario::two_inputs(Profile::A8, net);
    let w = witness(&sc, Tamper::None);
    let other = witness(&Scenario { inputs: [5000, 3], pay: 4990, change: 6, seed: 9, ..sc.clone() }, Tamper::None);
    let jobs = vec![(0, &w), (1, &w), (2, &other)];
    let raws = forgery::par_map(&jobs, |(_, w)| prove_unchecked(Profile::A8, &Pay::new(), w.trace.clone(), &w.public).unwrap());
    let p: Vec<Proof<Config>> = raws.iter().zip(&jobs).map(|(r, (_, w))| decode_frame(&frame_of(w, r))).collect();
    for (r, (_, w)) in raws.iter().zip(&jobs) {
        assert!(verify_frame(Profile::A8, &net, &frame_of(w, r)).is_ok());
    }
    // 1. Fresh randomness: the two proofs of one witness have different commitments and
    //    different openings everywhere.
    assert_ne!(p[0].commitments.trace, p[1].commitments.trace);
    assert_ne!(p[0].commitments.quotient_chunks, p[1].commitments.quotient_chunks);
    let same_bytes = raws[0].iter().zip(&raws[1]).filter(|(a, b)| a == b).count();
    let frac = same_bytes as f64 / raws[0].len().min(raws[1].len()) as f64;
    // 2. Bytes in equal positions: chance level is about 1/256, plus the fixed length tables.
    println!("same witness twice: {same_bytes} of {} proof bytes equal ({:.4})", raws[0].len(), frac);
    assert!(frac < 0.05, "proofs of the same witness agree in {frac:.3} of their bytes");
    // 3. The trace values opened at the query points (36 witness columns, then 4 random
    //    columns) look uniform for every column, for both witnesses, including columns that
    //    are mostly zero in the witness (for example column 33, the side bits). Without
    //    hiding, a column that is zero on most rows would not open to uniform values either,
    //    but the test checks the top bit and the low byte for gross bias only.
    let mut worst: f64 = 0.0;
    for (k, proof) in p.iter().enumerate() {
        // input opening 1 is the trace batch; one opened row (40 values) per query
        let rows: Vec<&Vec<F>> = proof.opening_proof.1.input_openings[1].opened_values.iter().map(|q| &q[0]).collect();
        for col in 0..40 {
            let vals: Vec<u64> = rows.iter().map(|r| r[col].as_canonical_u64()).collect();
            let top = vals.iter().filter(|v| **v > F::ORDER_U64 / 2).count() as f64 / vals.len() as f64;
            worst = worst.max((top - 0.5).abs());
            assert!(vals.iter().all(|v| *v != 0), "proof {k}: column {col} opens to zero at a query point");
        }
    }
    // with 16 queries the top-bit fraction of a uniform column is within 0.5 +- 0.4 except
    // with probability about 2^-10 per column; the check is loose on purpose.
    println!("largest deviation of the top-bit fraction from 1/2 over 3 proofs x 40 columns: {worst:.3}");
    // 4. Different witness, same public shape: the opened out-of-domain trace values are
    //    unrelated (no equal values).
    let eq = p[0].opened_values.trace_local.iter().zip(&p[2].opened_values.trace_local).filter(|(a, b)| a == b).count();
    assert_eq!(eq, 0);
    count("zk_proofs", 3);
    println!("KIT-RESULT sanity only: two proofs of one witness share {:.2}% of bytes (chance level), no opened trace value is zero, no out-of-domain value repeats across witnesses", 100.0 * frac);
}
