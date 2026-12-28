// Copyright (c) 2026, The Veylorah Project
//
// The exported C functions given input a well-behaved caller never passes: each must return
// its error value, not panic. This crate is built with panic = "abort", so a panic here ends
// the test program instead of failing one test.

use super::*;

use rand_core::RngCore;

// The Ed25519 group order l, little-endian.
const L: [u8; 32] = [
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
];

fn add_small(mut v: [u8; 32], d: i32) -> [u8; 32] {
    let mut carry = d;
    for b in v.iter_mut() {
        if carry == 0 {
            break;
        }
        let x = i32::from(*b) + carry;
        *b = x as u8;
        carry = x >> 8;
    }
    v
}

// 32-byte values no getter returns: l and above, and any with the top bit set.
fn non_canonical() -> Vec<[u8; 32]> {
    let mut v = vec![L, add_small(L, 1), add_small(L, 2), [0xff; 32]];
    let mut l_top = L;
    l_top[31] |= 0x80;
    v.push(l_top);
    let mut p = [0xff; 32]; // 2^255 - 19
    p[31] = 0x7f;
    p[0] = 0xed;
    v.push(p);
    let mut top = [0; 32]; // 2^255, 2^255 + 1
    top[31] = 0x80;
    v.push(top);
    v.push(add_small(top, 1));
    let mut one_top = [0; 32]; // 1 with the top bit set
    one_top[0] = 1;
    one_top[31] = 0x80;
    v.push(one_top);
    // 2l, and l times a few small numbers that still fit in 255 bits
    let mut two_l = [0u8; 32];
    let mut carry = 0u16;
    for i in 0..32 {
        let x = 2 * u16::from(L[i]) + carry;
        two_l[i] = x as u8;
        carry = x >> 8;
    }
    v.push(two_l);
    for _ in 0..64 {
        let mut r = [0u8; 32];
        OsRng.fill_bytes(&mut r);
        r[31] |= 0x30; // at least 2^252 + 2^253, above l
        v.push(r);
    }
    v
}

type Blinder = unsafe fn(*const Scalar) -> (c_int, bool);

unsafe fn call_o(s: *const Scalar) -> (c_int, bool) {
    let mut o = core::ptr::null_mut();
    let r = blind_o_blind(s, &mut o);
    let got = !o.is_null();
    if got {
        destroy_blinded_o_blind(o);
    }
    (r, got)
}
unsafe fn call_i(s: *const Scalar) -> (c_int, bool) {
    let mut o = core::ptr::null_mut();
    let r = blind_i_blind(s, &mut o);
    let got = !o.is_null();
    if got {
        destroy_blinded_i_blind(o);
    }
    (r, got)
}
unsafe fn call_i_blind(s: *const Scalar) -> (c_int, bool) {
    let mut o = core::ptr::null_mut();
    let r = blind_i_blind_blind(s, &mut o);
    let got = !o.is_null();
    if got {
        destroy_blinded_i_blind_blind(o);
    }
    (r, got)
}
unsafe fn call_c(s: *const Scalar) -> (c_int, bool) {
    let mut o = core::ptr::null_mut();
    let r = blind_c_blind(s, &mut o);
    let got = !o.is_null();
    if got {
        destroy_blinded_c_blind(o);
    }
    (r, got)
}

const BLINDERS: [(&str, Blinder); 4] = [
    ("blind_o_blind", call_o),
    ("blind_i_blind", call_i),
    ("blind_i_blind_blind", call_i_blind),
    ("blind_c_blind", call_c),
];

#[test]
fn blinders_reject_non_canonical_scalars() {
    let bad = non_canonical();
    for (name, f) in BLINDERS {
        for b in &bad {
            // As C passes it: 32 bytes behind a `struct SeleneScalar *`.
            let r = unsafe { f(b.as_ptr().cast::<Scalar>()) };
            assert_eq!(r, (-2, false), "{name} given {}", hex(b));
        }
    }
}

#[test]
fn blinders_reject_zero_and_null() {
    for (name, f) in BLINDERS {
        let zero = [0u8; 32];
        assert_eq!(unsafe { f(zero.as_ptr().cast::<Scalar>()) }, (-2, false), "{name} given 0");
        assert_eq!(unsafe { f(core::ptr::null()) }, (-1, false), "{name} given null");
    }
}

#[test]
fn blinders_reject_null_output() {
    let s = Scalar::ONE;
    unsafe {
        assert_eq!(blind_o_blind(&s, core::ptr::null_mut()), -1);
        assert_eq!(blind_i_blind(&s, core::ptr::null_mut()), -1);
        assert_eq!(blind_i_blind_blind(&s, core::ptr::null_mut()), -1);
        assert_eq!(blind_c_blind(&s, core::ptr::null_mut()), -1);
    }
}

#[test]
fn blinders_accept_canonical_scalars() {
    let mut ok = vec![Scalar::ONE, -Scalar::ONE, Scalar::from(2u64), Scalar::from(252u64)];
    ok.push(Scalar::from_repr(add_small(L, -2)).unwrap()); // l - 2
    for _ in 0..4 {
        ok.push(Scalar::random(&mut OsRng));
    }
    for (name, f) in BLINDERS {
        for s in &ok {
            let bytes = s.to_repr();
            assert_eq!(unsafe { f(bytes.as_ptr().cast::<Scalar>()) }, (0, true), "{name} given {}", hex(&bytes));
        }
    }
}

#[test]
fn blind_input_scalar_keeps_canonical_and_zeroes_the_rest() {
    for _ in 0..256 {
        let s = Scalar::random(&mut OsRng);
        let bytes = s.to_repr();
        let got = unsafe { blind_input_scalar(bytes.as_ptr().cast::<Scalar>()) }.unwrap();
        assert_eq!(got.to_repr(), bytes);
    }
    for b in non_canonical() {
        let got = unsafe { blind_input_scalar(b.as_ptr().cast::<Scalar>()) }.unwrap();
        assert_eq!(got.to_repr(), [0; 32], "{}", hex(&b));
    }
    assert!(unsafe { blind_input_scalar(core::ptr::null()) }.is_none());
}

#[test]
fn proof_sizes_reject_out_of_range_arguments() {
    let max = PROOF_SIZE_MAX_ARGUMENT;
    let bad = [0, max + 1, max * 2, usize::MAX / 2, usize::MAX - 1, usize::MAX];
    let good = [1, 2, 128, max];
    for &a in &bad {
        for &b in bad.iter().chain(good.iter()) {
            assert_eq!(membership_proof_size(a, b), 0, "({a}, {b})");
            assert_eq!(membership_proof_size(b, a), 0, "({b}, {a})");
            assert_eq!(fcmp_pp_proof_size(a, b), 0, "({a}, {b})");
            assert_eq!(fcmp_pp_proof_size(b, a), 0, "({b}, {a})");
        }
    }
}

// Every pair of arguments in range computes a size without overflowing: 1..=64, every power
// of two up to the limit and its neighbours, each against each. The arithmetic only grows
// with either argument, so the largest values are the ones that matter. Run under the test
// profile, which has overflow checks on as the release profile does.
#[test]
fn proof_sizes_in_range_do_not_overflow() {
    let max = PROOF_SIZE_MAX_ARGUMENT;
    let mut values: Vec<usize> = (1..=64).collect();
    let mut p = 64;
    while p <= max {
        values.extend([p - 1, p, p + 1]);
        p *= 2;
    }
    values.retain(|&v| (1..=max).contains(&v));
    values.sort_unstable();
    values.dedup();
    for &a in &values {
        for &b in &values {
            let m = membership_proof_size(a, b);
            let f = fcmp_pp_proof_size(a, b);
            assert!(m > 0 && f > m, "({a}, {b}): {m} {f}");
            assert_eq!(m, Fcmp::<Curves>::proof_size(a, b));
            assert_eq!(f, FcmpPlusPlus::proof_size(a, b));
        }
    }
}

fn hex(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect()
}
