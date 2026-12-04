//! Constant-time checks for helioselene's field (most FCMP++ proof arithmetic). Its own reduction
//! code calls crypto-bigint primitives (`mul_wide`, `square_wide`, `mac`, `sbb`) and converts
//! `overflowing_add` / `overflowing_sub` carries from `bool`, the pattern fixed upstream in
//! crypto-bigint 0.7.6.

use crate::rng::PrivateRng;
use checkct_macros::checkct;
use core::hint::black_box;
use ff::{Field, PrimeField};
use helioselene::HelioseleneField;

fn secret() -> HelioseleneField {
    HelioseleneField::random(PrivateRng)
}

#[checkct]
pub fn hs_random() {
    black_box(secret());
}

#[checkct]
pub fn hs_mul() {
    black_box(secret() * secret());
}

#[checkct]
pub fn hs_square() {
    black_box(secret().square());
}

#[checkct]
pub fn hs_add_sub_neg() {
    let (a, b) = (secret(), secret());
    black_box((a + b, a - b, -a));
}

#[checkct]
pub fn hs_invert() {
    black_box(secret().invert().unwrap_or(HelioseleneField::ZERO));
}

#[checkct]
pub fn hs_sqrt() {
    black_box(secret().sqrt().unwrap_or(HelioseleneField::ZERO));
}

#[checkct]
pub fn hs_to_repr() {
    black_box(secret().to_repr());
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
