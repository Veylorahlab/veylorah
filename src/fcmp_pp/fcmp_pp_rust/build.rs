// Build guard from RUSTSEC-2026-0620 (curve25519-dalek 4.1.3, AVX-512 backend).
//
// In 4.1.3 that backend was only compiled by a nightly/dev compiler. The tree now uses
// curve25519-dalek 5.1.1, where the advisory is fixed, and keeps the guard: the CMake build
// refuses a nightly/dev compiler, and this script enforces the same rule for every route,
// including a direct `cargo build` in this directory. A nightly/dev compiler is accepted only
// when the serial backend is forced with `--cfg curve25519_dalek_backend="serial"` (the
// sanitizer build).
//
// Second guard: on x86 a release build must keep constant-time selections as conditional
// moves (see .cargo/config.toml). RUSTFLAGS or CARGO_ENCODED_RUSTFLAGS from the environment
// replace the flags in that file, so the flag is checked here for every route.
use std::{env, fs, path::Path, process::Command};

include!("build_flags.rs");

fn main() {
  println!("cargo:rerun-if-changed=build.rs");
  println!("cargo:rerun-if-changed=build_flags.rs");
  println!("cargo:rerun-if-env-changed=RUSTC");
  println!("cargo:rerun-if-env-changed=RUSTFLAGS");
  println!("cargo:rerun-if-env-changed=CARGO_ENCODED_RUSTFLAGS");
  println!("cargo:rerun-if-changed=.cargo/config.toml");

  let x86 = env::var("CARGO_CFG_TARGET_ARCH").map(|v| v == "x86_64" || v == "x86").unwrap_or(false);
  let release = env::var("PROFILE").map(|v| v == "release").unwrap_or(false);
  let flags = env::var("CARGO_ENCODED_RUSTFLAGS").unwrap_or_default();
  if x86 && release && !keeps_selects(&flags) {
    panic!(
      "This release build would not keep constant-time selections branch-free. Build without \
       RUSTFLAGS/CARGO_ENCODED_RUSTFLAGS in the environment, or include \
       '-C llvm-args=-{CMOV_CONVERTER}=false' in them and nothing that turns it back on. \
       See .cargo/config.toml."
    );
  }

  let rustc = env::var("RUSTC").unwrap_or_else(|_| "rustc".to_string());
  let output = Command::new(&rustc)
    .arg("-vV")
    .output()
    .unwrap_or_else(|e| panic!("cannot run the Rust compiler '{rustc}': {e}"));
  let text = String::from_utf8_lossy(&output.stdout);
  let version = text.lines().find_map(|line| line.strip_prefix("release: ")).unwrap_or("").trim();

  let unstable = version.is_empty() || version.contains("nightly") || version.contains("dev");
  let serial_backend =
    env::var("CARGO_CFG_CURVE25519_DALEK_BACKEND").map(|v| v == "serial").unwrap_or(false);

  if unstable && !serial_backend {
    panic!(
      "Veylorah must be built with a stable Rust compiler (found release '{version}'). \
       A nightly/dev compiler is only allowed with \
       RUSTFLAGS='--cfg curve25519_dalek_backend=\"serial\"'. See RUSTSEC-2026-0620."
    );
  }

  // Record what this build of the library actually used. The packaging scripts copy this file
  // into the package's build information, so the flags are reported from the build itself.
  let shown: Vec<&str> = flags.split('\x1f').filter(|f| !f.is_empty()).collect();
  let selects = if !x86 {
    "not applicable (not an x86 target)"
  } else if keeps_selects(&flags) {
    "kept as conditional moves"
  } else {
    "NOT enforced (not a release profile)"
  };
  let record = format!(
    "profile: {}\ntarget: {}\nrustc release: {}\nrustflags: {}\nconstant-time selections: {}\n",
    env::var("PROFILE").unwrap_or_default(),
    env::var("TARGET").unwrap_or_default(),
    version,
    if shown.is_empty() { "(none)".to_string() } else { shown.join(" ") },
    selects,
  );
  let out_dir = env::var("OUT_DIR").expect("OUT_DIR is set for build scripts");
  fs::write(Path::new(&out_dir).join("veylorah-rust-build-record.txt"), record)
    .expect("cannot write the build record");
}
