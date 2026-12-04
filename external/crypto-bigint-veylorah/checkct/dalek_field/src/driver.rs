//! Constant-time checks for dalek-ff-group 0.5.0 `FieldElement`, built on the in-tree
//! crypto-bigint. ec-divisors uses these operations when it converts a point derived from the
//! wallet's private blinding scalar into coordinates (`DivisorCurve::to_xy`).

use crate::rng::PrivateRng;
use checkct_macros::checkct;
use core::hint::black_box;
use dalek_ff_group::FieldElement;
use ff::{Field, PrimeField};

fn secret() -> FieldElement {
    FieldElement::random(PrivateRng)
}

#[checkct]
pub fn fe_random() {
    black_box(secret());
}

/// The `edwards_y * edwards_y` step in `to_xy`.
#[checkct]
pub fn fe_mul() {
    black_box(secret() * secret());
}

#[checkct]
pub fn fe_square() {
    black_box(secret().square());
}

#[checkct]
pub fn fe_add_sub_neg() {
    let (a, b) = (secret(), secret());
    black_box((a + b, a - b, -a));
}

/// Fixed-window exponentiation used by `invert`.
#[checkct]
pub fn fe_invert() {
    black_box(secret().invert().unwrap_or(FieldElement::ZERO));
}

/// `to_xy` recovers the x coordinate with a square root.
#[checkct]
pub fn fe_sqrt() {
    black_box(secret().sqrt().unwrap_or(FieldElement::ZERO));
}

#[checkct]
pub fn fe_to_repr_is_odd() {
    let a = secret();
    black_box((a.to_repr(), a.is_odd()));
}

/// dalek-ff-group enables `alloc` in its dependencies, so a freestanding build needs an
/// allocator. Field arithmetic never allocates; any allocation ends the analysed path.
struct NoAlloc;

unsafe impl core::alloc::GlobalAlloc for NoAlloc {
    unsafe fn alloc(&self, _layout: core::alloc::Layout) -> *mut u8 {
        panic!()
    }
    unsafe fn dealloc(&self, _ptr: *mut u8, _layout: core::alloc::Layout) {}
}

#[global_allocator]
static ALLOCATOR: NoAlloc = NoAlloc;
