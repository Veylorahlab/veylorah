#![allow(deprecated)]
#![cfg_attr(docsrs, feature(doc_auto_cfg))]
#![no_std] // Prevents writing new code, in what should be a simple wrapper, which requires std
#![doc = include_str!("../README.md")]
#![allow(clippy::redundant_closure_call)]

use core::{
  borrow::Borrow,
  ops::{Deref, Index, Add, AddAssign, Sub, SubAssign, Neg, Mul, MulAssign},
  iter::{Iterator, Sum, Product},
  hash::{Hash, Hasher},
  fmt,
};

use zeroize::Zeroize;
use subtle::{ConstantTimeEq, ConditionallySelectable};

use rand_core::{RngCore, CryptoRngCore};
use digest::{consts::U64, Digest};

use subtle::{Choice, CtOption};

use curve25519_dalek::{
  constants,
  scalar::Scalar as DScalar,
  edwards::{EdwardsPoint as DEdwardsPoint, CompressedEdwardsY},
  ristretto::{RistrettoPoint as DRistrettoPoint, CompressedRistretto},
  traits::Identity,
};

use group::{
  ff::{Field, PrimeField, FieldBits, PrimeFieldBits, FromUniformBytes},
  Group, GroupEncoding,
  prime::PrimeGroup,
};
// curve25519-dalek 5 implements the 0.14 traits. They are only used to read its field constants.
use group_014::ff::PrimeField as DalekPrimeField;

mod field;
pub use field::FieldElement;

mod ciphersuite;
pub use crate::ciphersuite::{Ed25519, Ristretto};

use core::hint::black_box;

fn u8_from_bool(bit_ref: &mut bool) -> u8 {
  let bit_ref = black_box(bit_ref);

  let mut bit = black_box(*bit_ref);
  #[allow(clippy::cast_lossless)]
  let res = black_box(bit as u8);
  bit.zeroize();
  debug_assert!((res | 1) == 1);

  bit_ref.zeroize();
  res
}

// Convert a boolean to a Choice in a *presumably* constant time manner
fn choice(mut value: bool) -> Choice {
  Choice::from(u8_from_bool(&mut value))
}

macro_rules! deref_borrow {
  ($Source: ident, $Target: ident) => {
    impl Deref for $Source {
      type Target = $Target;

      fn deref(&self) -> &Self::Target {
        &self.0
      }
    }

    impl Borrow<$Target> for $Source {
      fn borrow(&self) -> &$Target {
        &self.0
      }
    }

    impl Borrow<$Target> for &$Source {
      fn borrow(&self) -> &$Target {
        &self.0
      }
    }
  };
}

macro_rules! constant_time {
  ($Value: ident, $Inner: ident) => {
    impl ConstantTimeEq for $Value {
      fn ct_eq(&self, other: &Self) -> Choice {
        self.0.ct_eq(&other.0)
      }
    }

    impl ConditionallySelectable for $Value {
      fn conditional_select(a: &Self, b: &Self, choice: Choice) -> Self {
        $Value($Inner::conditional_select(&a.0, &b.0, choice))
      }
    }
  };
}
pub(crate) use constant_time;

macro_rules! math_op {
  (
    $Value: ident,
    $Other: ident,
    $Op: ident,
    $op_fn: ident,
    $Assign: ident,
    $assign_fn: ident,
    $function: expr
  ) => {
    impl $Op<$Other> for $Value {
      type Output = $Value;
      fn $op_fn(self, other: $Other) -> Self::Output {
        Self($function(self.0, other.0))
      }
    }
    impl $Assign<$Other> for $Value {
      fn $assign_fn(&mut self, other: $Other) {
        self.0 = $function(self.0, other.0);
      }
    }
    impl<'a> $Op<&'a $Other> for $Value {
      type Output = $Value;
      fn $op_fn(self, other: &'a $Other) -> Self::Output {
        Self($function(self.0, other.0))
      }
    }
    impl<'a> $Assign<&'a $Other> for $Value {
      fn $assign_fn(&mut self, other: &'a $Other) {
        self.0 = $function(self.0, other.0);
      }
    }
  };
}
pub(crate) use math_op;

macro_rules! math {
  ($Value: ident, $Factor: ident, $add: expr, $sub: expr, $mul: expr) => {
    math_op!($Value, $Value, Add, add, AddAssign, add_assign, $add);
    math_op!($Value, $Value, Sub, sub, SubAssign, sub_assign, $sub);
    math_op!($Value, $Factor, Mul, mul, MulAssign, mul_assign, $mul);
  };
}
pub(crate) use math;

macro_rules! math_neg {
  ($Value: ident, $Factor: ident, $add: expr, $sub: expr, $mul: expr) => {
    math_op!($Value, $Value, Add, add, AddAssign, add_assign, $add);
    math_op!($Value, $Value, Sub, sub, SubAssign, sub_assign, $sub);
    math_op!($Value, $Factor, Mul, mul, MulAssign, mul_assign, $mul);

    impl Neg for $Value {
      type Output = Self;
      fn neg(self) -> Self::Output {
        Self(-self.0)
      }
    }
  };
}

/// An element of the scalar field of Ed25519 (and of Ristretto), the integers modulo the order of
/// the prime-order subgroup.
///
/// A wrapper around curve25519-dalek's `Scalar`. curve25519-dalek 5 implements `ff` 0.14 for its
/// own type, while every crate built on this one uses `ff` 0.13, so the `ff` 0.13 traits are
/// implemented here, with the definitions curve25519-dalek 4.1 used. The inherent functions are
/// curve25519-dalek 4.1's `Scalar` API and return the same values.
#[derive(Clone, Copy, PartialEq, Eq, Hash, Default, Zeroize)]
#[repr(transparent)]
pub struct Scalar(pub DScalar);
deref_borrow!(Scalar, DScalar);
constant_time!(Scalar, DScalar);

impl fmt::Debug for Scalar {
  fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
    fmt::Debug::fmt(&self.0, f)
  }
}

impl Index<usize> for Scalar {
  type Output = u8;
  fn index(&self, index: usize) -> &u8 {
    &self.0.as_bytes()[index]
  }
}

// Every combination of owned and borrowed operands, as curve25519-dalek provides for its `Scalar`
macro_rules! scalar_op {
  ($Op: ident, $op_fn: ident, $Assign: ident, $assign_fn: ident) => {
    impl $Op<Scalar> for Scalar {
      type Output = Scalar;
      fn $op_fn(self, other: Scalar) -> Scalar {
        Scalar($Op::$op_fn(self.0, other.0))
      }
    }
    impl<'a> $Op<&'a Scalar> for Scalar {
      type Output = Scalar;
      fn $op_fn(self, other: &'a Scalar) -> Scalar {
        Scalar($Op::$op_fn(self.0, other.0))
      }
    }
    impl<'a> $Op<Scalar> for &'a Scalar {
      type Output = Scalar;
      fn $op_fn(self, other: Scalar) -> Scalar {
        Scalar($Op::$op_fn(self.0, other.0))
      }
    }
    impl<'a, 'b> $Op<&'b Scalar> for &'a Scalar {
      type Output = Scalar;
      fn $op_fn(self, other: &'b Scalar) -> Scalar {
        Scalar($Op::$op_fn(self.0, other.0))
      }
    }
    impl $Assign<Scalar> for Scalar {
      fn $assign_fn(&mut self, other: Scalar) {
        $Assign::$assign_fn(&mut self.0, other.0);
      }
    }
    impl<'a> $Assign<&'a Scalar> for Scalar {
      fn $assign_fn(&mut self, other: &'a Scalar) {
        $Assign::$assign_fn(&mut self.0, other.0);
      }
    }
  };
}
scalar_op!(Add, add, AddAssign, add_assign);
scalar_op!(Sub, sub, SubAssign, sub_assign);
scalar_op!(Mul, mul, MulAssign, mul_assign);

impl Neg for Scalar {
  type Output = Scalar;
  fn neg(self) -> Scalar {
    Scalar(-self.0)
  }
}
impl<'a> Neg for &'a Scalar {
  type Output = Scalar;
  fn neg(self) -> Scalar {
    Scalar(-self.0)
  }
}

macro_rules! from_uint {
  ($uint: ident) => {
    impl From<$uint> for Scalar {
      fn from(a: $uint) -> Scalar {
        Scalar(DScalar::from(a))
      }
    }
  };
}
from_uint!(u8);
from_uint!(u16);
from_uint!(u32);
from_uint!(u64);
from_uint!(u128);

impl<T: Borrow<Scalar>> Sum<T> for Scalar {
  fn sum<I: Iterator<Item = T>>(iter: I) -> Scalar {
    iter.fold(Scalar::ZERO, |acc, item| acc + item.borrow())
  }
}

impl<T: Borrow<Scalar>> Product<T> for Scalar {
  fn product<I: Iterator<Item = T>>(iter: I) -> Scalar {
    iter.fold(Scalar::ONE, |acc, item| acc * item.borrow())
  }
}

impl Scalar {
  /// The scalar 0.
  pub const ZERO: Scalar = Scalar(DScalar::ZERO);
  /// The scalar 1.
  pub const ONE: Scalar = Scalar(DScalar::ONE);

  /// Construct a `Scalar` by reducing a 256-bit little-endian integer modulo the group order.
  pub fn from_bytes_mod_order(bytes: [u8; 32]) -> Scalar {
    Scalar(DScalar::from_bytes_mod_order(bytes))
  }

  /// Construct a `Scalar` by reducing a 512-bit little-endian integer modulo the group order.
  pub fn from_bytes_mod_order_wide(input: &[u8; 64]) -> Scalar {
    Scalar(DScalar::from_bytes_mod_order_wide(input))
  }

  /// Construct a `Scalar` from its canonical little-endian encoding, if it is canonical.
  pub fn from_canonical_bytes(bytes: [u8; 32]) -> CtOption<Scalar> {
    DScalar::from_canonical_bytes(bytes).map(Scalar)
  }

  /// Sample a uniformly random `Scalar` by reducing 64 bytes from the RNG.
  pub fn random<R: CryptoRngCore + ?Sized>(rng: &mut R) -> Scalar {
    let mut scalar_bytes = [0u8; 64];
    rng.fill_bytes(&mut scalar_bytes);
    let res = Scalar::from_bytes_mod_order_wide(&scalar_bytes);
    scalar_bytes.zeroize();
    res
  }

  /// Hash a slice of bytes into a `Scalar` with a hash function having a 64-byte output.
  pub fn hash_from_bytes<D: Digest<OutputSize = U64> + Default>(input: &[u8]) -> Scalar {
    let mut hash = D::default();
    hash.update(input);
    Scalar::from_hash(hash)
  }

  /// Derive a `Scalar` without bias from a 64-byte digest by wide reduction.
  pub fn from_hash<D: Digest<OutputSize = U64>>(hash: D) -> Scalar {
    let mut output = [0u8; 64];
    output.copy_from_slice(&hash.finalize());
    let res = Scalar::from_bytes_mod_order_wide(&output);
    output.zeroize();
    res
  }

  /// The canonical little-endian encoding of this `Scalar`.
  pub const fn to_bytes(&self) -> [u8; 32] {
    self.0.to_bytes()
  }

  /// A view of the canonical little-endian encoding of this `Scalar`.
  pub const fn as_bytes(&self) -> &[u8; 32] {
    self.0.as_bytes()
  }

  /// The multiplicative inverse of this `Scalar`. The inverse of zero is zero.
  pub fn invert(&self) -> Scalar {
    Scalar(self.0.invert())
  }
}

impl Field for Scalar {
  const ZERO: Scalar = Scalar::ZERO;
  const ONE: Scalar = Scalar::ONE;

  fn random(mut rng: impl RngCore) -> Scalar {
    let mut scalar_bytes = [0u8; 64];
    rng.fill_bytes(&mut scalar_bytes);
    let res = Scalar::from_bytes_mod_order_wide(&scalar_bytes);
    scalar_bytes.zeroize();
    res
  }

  fn square(&self) -> Scalar {
    self * self
  }

  fn double(&self) -> Scalar {
    self + self
  }

  fn invert(&self) -> CtOption<Scalar> {
    CtOption::new(Scalar::invert(self), !self.is_zero())
  }

  fn sqrt_ratio(num: &Scalar, div: &Scalar) -> (Choice, Scalar) {
    group::ff::helpers::sqrt_ratio_generic(num, div)
  }

  fn sqrt(&self) -> CtOption<Scalar> {
    group::ff::helpers::sqrt_tonelli_shanks(
      self,
      [0xcb02_4c63_4b9e_ba7d, 0x029b_df3b_d45e_f39a, 0x0000_0000_0000_0000, 0x0200_0000_0000_0000],
    )
  }
}

impl PrimeField for Scalar {
  type Repr = [u8; 32];

  const MODULUS: &'static str =
    "0x1000000000000000000000000000000014def9dea2f79cd65812631a5cf5d3ed";
  const NUM_BITS: u32 = 253;
  const CAPACITY: u32 = 252;

  const TWO_INV: Scalar = Scalar(<DScalar as DalekPrimeField>::TWO_INV);
  const MULTIPLICATIVE_GENERATOR: Scalar =
    Scalar(<DScalar as DalekPrimeField>::MULTIPLICATIVE_GENERATOR);
  const S: u32 = 2;
  const ROOT_OF_UNITY: Scalar = Scalar(<DScalar as DalekPrimeField>::ROOT_OF_UNITY);
  const ROOT_OF_UNITY_INV: Scalar = Scalar(<DScalar as DalekPrimeField>::ROOT_OF_UNITY_INV);
  const DELTA: Scalar = Scalar(<DScalar as DalekPrimeField>::DELTA);

  fn from_repr(repr: [u8; 32]) -> CtOption<Scalar> {
    Scalar::from_canonical_bytes(repr)
  }

  fn to_repr(&self) -> [u8; 32] {
    self.to_bytes()
  }

  fn is_odd(&self) -> Choice {
    Choice::from(self.as_bytes()[0] & 1)
  }
}

/// The order of the prime-order subgroup, little-endian.
const BASEPOINT_ORDER: [u8; 32] = [
  0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58, 0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10,
];

impl PrimeFieldBits for Scalar {
  type ReprBits = [u8; 32];

  fn to_le_bits(&self) -> FieldBits<Self::ReprBits> {
    self.to_repr().into()
  }

  fn char_le_bits() -> FieldBits<Self::ReprBits> {
    BASEPOINT_ORDER.into()
  }
}

impl FromUniformBytes<64> for Scalar {
  fn from_uniform_bytes(bytes: &[u8; 64]) -> Scalar {
    Scalar::from_bytes_mod_order_wide(bytes)
  }
}

macro_rules! dalek_group {
  (
    $Point: ident,
    $DPoint: ident,
    $torsion_free: expr,

    $Table: ident,

    $DCompressed: ident,

    $BASEPOINT_POINT: ident,
    $BASEPOINT_TABLE: ident
  ) => {
    /// Wrapper around the dalek Point type.
    ///
    /// All operations will be restricted to a prime-order subgroup (equivalent to the group itself
    /// in the case of Ristretto). The exposure of the internal element does allow bypassing this
    /// however, which may lead to undefined/computationally-unsafe behavior, and is entirely at
    /// the user's risk.
    #[derive(Clone, Copy, PartialEq, Eq, Debug, Zeroize)]
    pub struct $Point(pub $DPoint);
    deref_borrow!($Point, $DPoint);
    constant_time!($Point, $DPoint);
    math_neg!($Point, Scalar, $DPoint::add, $DPoint::sub, $DPoint::mul);

    /// The basepoint for this curve.
    pub const $BASEPOINT_POINT: $Point = $Point(constants::$BASEPOINT_POINT);

    impl Sum<$Point> for $Point {
      fn sum<I: Iterator<Item = $Point>>(iter: I) -> $Point {
        Self($DPoint::sum(iter))
      }
    }
    impl<'a> Sum<&'a $Point> for $Point {
      fn sum<I: Iterator<Item = &'a $Point>>(iter: I) -> $Point {
        Self($DPoint::sum(iter))
      }
    }

    impl Group for $Point {
      type Scalar = Scalar;
      fn random(mut rng: impl RngCore) -> Self {
        loop {
          let mut bytes = [0; 32];
          rng.fill_bytes(&mut bytes);
          let Some(point) = Option::<$Point>::from($Point::from_bytes(&bytes)) else {
            continue;
          };
          // Ban identity, per the trait specification
          if !bool::from(point.is_identity()) {
            return point;
          }
        }
      }
      fn identity() -> Self {
        Self($DPoint::identity())
      }
      fn generator() -> Self {
        $BASEPOINT_POINT
      }
      fn is_identity(&self) -> Choice {
        self.0.ct_eq(&$DPoint::identity())
      }
      fn double(&self) -> Self {
        // curve25519-dalek's doubling, which it only exposes through its `group` 0.14 implementation
        Self(group_014::Group::double(&self.0))
      }
    }

    impl GroupEncoding for $Point {
      type Repr = [u8; 32];

      fn from_bytes(bytes: &Self::Repr) -> CtOption<Self> {
        let decompressed = $DCompressed(*bytes).decompress();
        // TODO: Same note on unwrap_or as above
        let point = decompressed.unwrap_or($DPoint::identity());
        CtOption::new(
          $Point(point),
          choice(black_box(decompressed).is_some()) & choice($torsion_free(point)),
        )
      }

      fn from_bytes_unchecked(bytes: &Self::Repr) -> CtOption<Self> {
        $Point::from_bytes(bytes)
      }

      fn to_bytes(&self) -> Self::Repr {
        self.0.compress().to_bytes()
      }
    }

    impl PrimeGroup for $Point {}

    // Support being used as a key in a table
    // While it is expensive as a key, due to the field operations required, there's frequently
    // use cases for public key -> value lookups
    #[allow(unknown_lints, renamed_and_removed_lints)]
    #[allow(clippy::derived_hash_with_manual_eq, clippy::derive_hash_xor_eq)]
    impl Hash for $Point {
      fn hash<H: Hasher>(&self, state: &mut H) {
        self.to_bytes().hash(state);
      }
    }
  };
}

dalek_group!(
  EdwardsPoint,
  DEdwardsPoint,
  |point: DEdwardsPoint| point.is_torsion_free(),
  EdwardsBasepointTable,
  CompressedEdwardsY,
  ED25519_BASEPOINT_POINT,
  ED25519_BASEPOINT_TABLE
);

dalek_group!(
  RistrettoPoint,
  DRistrettoPoint,
  |_| true,
  RistrettoBasepointTable,
  CompressedRistretto,
  RISTRETTO_BASEPOINT_POINT,
  RISTRETTO_BASEPOINT_TABLE
);

#[test]
fn test_ed25519_group() {
  ff_group_tests::group::test_prime_group_bits::<_, EdwardsPoint>(&mut rand_core::OsRng);
}

#[test]
fn test_ristretto_group() {
  ff_group_tests::group::test_prime_group_bits::<_, RistrettoPoint>(&mut rand_core::OsRng);
}
