//! All Rust code of the tree as one static library.
//!
//! Nothing is defined here. The two crates are named so that they are part of the library;
//! their `#[no_mangle]` functions are the library's C interface.

pub use fcmp_pp_rust;
pub use veylorah_pq;
