// Copyright (c) 2026, The Veylorah Project
//
// Fuzz target: the verifier on arbitrary bytes (optionally fitted to a frame's length, magic and network tag).
// Fails on any panic (libFuzzer's hook aborts even on a panic the verifier would catch, so
// every panic path is reported), on Reject::Internal, and on any accepted input other than
// the honest frame itself.
#![no_main]
use libfuzzer_sys::fuzz_target;

fuzz_target!(|data: &[u8]| {
    let case = pq_kit_harness::from_arbitrary(data);
    let v = case.verdict();
    assert_ne!(v, 6, "verifier reported an internal failure");
    if v == 0 {
        assert!(case.is_honest(), "FORGERY: a changed frame was accepted");
    }
});
