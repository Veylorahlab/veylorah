//! Constant-time checks for the crypto-bigint 0.5.5 operations that Veylorah's FCMP++ code
//! reaches with secret values (RUSTSEC-2026-0387). The modulus is public; every operand that
//! comes from `PrivateRng` is secret.

use crate::rng::PrivateRng;
use checkct_macros::checkct;
use core::hint::black_box;
use crypto_bigint::{
    Encoding, U256, impl_modulus,
    modular::{
        constant_mod::{Residue, ResidueParams},
        runtime_mod::{DynResidue, DynResidueParams},
    },
};

// 2^255 - 19, the field dalek-ff-group's FieldElement is built on.
impl_modulus!(
    Ed25519Field,
    U256,
    "7fffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffed"
);
type Fe = Residue<Ed25519Field, { U256::LIMBS }>;

fn secret_u256() -> U256 {
    let mut bytes = [0u8; 32];
    PrivateRng.fill_bytes(&mut bytes);
    U256::from_le_bytes(bytes)
}

fn secret_fe() -> Fe {
    Fe::from_montgomery(secret_u256())
}

/// Montgomery multiplication: `mul_wide` + `montgomery_reduction` + `sub_mod_with_carry`.
#[checkct]
pub fn residue_mul() {
    black_box(secret_fe().mul(&secret_fe()));
}

#[checkct]
pub fn residue_square() {
    black_box(secret_fe().square());
}

#[checkct]
pub fn residue_add() {
    black_box(secret_fe().add(&secret_fe()));
}

#[checkct]
pub fn residue_sub() {
    black_box(secret_fe().sub(&secret_fe()));
}

#[checkct]
pub fn residue_neg() {
    black_box(secret_fe().neg());
}

/// Conversion into and out of Montgomery form.
#[checkct]
pub fn residue_new_retrieve() {
    black_box(Fe::new(&secret_u256()).retrieve());
}

#[checkct]
pub fn uint_mul_wide() {
    black_box(secret_u256().mul_wide(&secret_u256()));
}

#[checkct]
pub fn uint_square_wide() {
    black_box(secret_u256().square_wide());
}

#[checkct]
pub fn uint_add_sub_mod() {
    let p = Ed25519Field::MODULUS;
    let (a, b) = (secret_u256(), secret_u256());
    black_box((a.add_mod(&b, &p), a.sub_mod(&b, &p)));
}

/// Runtime-modulus multiplication (public modulus, secret operands).
#[checkct]
pub fn dyn_residue_mul() {
    let params = DynResidueParams::new(&Ed25519Field::MODULUS);
    let a = DynResidue::from_montgomery(secret_u256(), params);
    let b = DynResidue::from_montgomery(secret_u256(), params);
    black_box(a.mul(&b).retrieve());
}

/// Other drivers in this workspace enable `alloc` features, which are unified across the
/// workspace, so a freestanding build needs an allocator. Nothing here allocates.
struct NoAlloc;

unsafe impl core::alloc::GlobalAlloc for NoAlloc {
    unsafe fn alloc(&self, _layout: core::alloc::Layout) -> *mut u8 {
        panic!()
    }
    unsafe fn dealloc(&self, _ptr: *mut u8, _layout: core::alloc::Layout) {}
}

#[global_allocator]
static ALLOCATOR: NoAlloc = NoAlloc;
