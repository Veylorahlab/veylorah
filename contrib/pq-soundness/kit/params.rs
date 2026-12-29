// Copyright (c) 2026, The Veylorah Project
//
// Kit part 6: the parameters the security level depends on, as the code configures them,
// with the proof library's own calculator figures, written to security-params.json for
// contrib/pq-soundness/security_params.py, which recomputes the level independently.
use super::*;

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_security_params() {
    let air = Pay::new();
    let mut out = vec![];
    for profile in [Profile::A8, Profile::A9] {
        let (_, p) = configured(&air, profile);
        // `configured` returns the parameters with the layout's batched count (111); the
        // conservative count from the library's own model is 143.
        let mut conservative = p.clone();
        conservative.num_batched_functions = 143;
        let calc = |q: &p3_uni_stark::StarkSecurityParams| {
            let c = p3_uni_stark::ConjecturedSecurity::compute_from_params(q, 11).security_bits;
            let pr = p3_uni_stark::ProvenSecurity::compute_from_proof(11, q);
            let l = p3_uni_stark::LegacySecurity::compute_from_params(q, 11).security_bits;
            format!(
                "{{\"conjectured\": {c}, \"proven_unique_decoding\": {}, \"proven_list_decoding\": {}, \"legacy\": {l}}}",
                pr.unique_decoding_bits, pr.list_decoding_bits
            )
        };
        out.push(format!(
            "  \"{}\": {{\"log_blowup\": {}, \"num_queries\": {}, \"query_pow_bits\": {}, \"commit_pow_bits\": {}, \"log_final_poly_len\": {}, \"max_log_arity\": {}, \"field_bits\": {}, \"collision_resistance\": {}, \"num_constraints\": {}, \"max_constraint_degree\": {}, \"num_quotient_chunks\": {}, \"max_combo\": {}, \"degree_bits\": 11, \"trace_rows\": {N}, \"trace_width\": {W}, \"num_batched_layout\": {}, \"num_batched_conservative\": 143, \"extension_degree\": 3, \"base_modulus\": {}, \"digest_bits\": 256, \"calculator_layout\": {}, \"calculator_conservative\": {}}}",
            profile.name(),
            p.fri_log_blowup,
            p.fri_num_queries,
            p.fri_query_proof_of_work_bits,
            p.fri_commit_proof_of_work_bits,
            p.fri_log_final_poly_len,
            p.fri_max_log_arity,
            p.num_modulus_bits,
            p.collision_resistance,
            p.num_constraints,
            p.air_max_constraint_degree,
            p.num_quotient_chunks,
            p.max_combo,
            p.num_batched_functions,
            F::ORDER_U64,
            calc(&p),
            calc(&conservative)
        ));
    }
    let json = format!("{{\n{}\n}}\n", out.join(",\n"));
    std::fs::write(out_dir().join("security-params.json"), &json).unwrap();
    print!("{json}");
    println!("KIT-RESULT parameters and calculator figures written to security-params.json");
}
