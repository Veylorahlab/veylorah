// Copyright (c) 2026, The Veylorah Project
//
// Shared by build.rs and by the unit tests in src/lib.rs.

/// LLVM option that turns conditional moves back into branches on x86.
pub const CMOV_CONVERTER: &str = "x86-cmov-converter";

/// Reads the flags Cargo passes to rustc (CARGO_ENCODED_RUSTFLAGS, separated by 0x1f) as
/// compiler options and reports whether they switch the conversion off.
///
/// Only `-C llvm-args=...` (also `-Cllvm-args=...` and `--codegen llvm-args=...`) is read.
/// The option must be given as `-x86-cmov-converter=false` at least once, and must not be
/// given in any other form anywhere: a second setting could turn it back on. Text that only
/// looks like the option inside some other argument is ignored.
pub fn keeps_selects(encoded_flags: &str) -> bool {
  let args: Vec<&str> = encoded_flags.split('\x1f').filter(|arg| !arg.is_empty()).collect();
  let mut codegen_values: Vec<&str> = vec![];
  let mut i = 0;
  while i < args.len() {
    let arg = args[i];
    if arg == "-C" || arg == "--codegen" {
      if let Some(value) = args.get(i + 1) {
        codegen_values.push(value);
      }
      i += 2;
      continue;
    }
    if let Some(value) = arg.strip_prefix("--codegen=") {
      codegen_values.push(value);
    } else if let Some(value) = arg.strip_prefix("-C") {
      codegen_values.push(value);
    }
    i += 1;
  }

  let mut off = false;
  let mut other = false;
  for value in codegen_values {
    let Some(llvm_args) = value.strip_prefix("llvm-args=") else { continue };
    for llvm_arg in llvm_args.split_whitespace() {
      let option = llvm_arg.trim_start_matches('-');
      let dashes = llvm_arg.len() - option.len();
      let (name, setting) = match option.split_once('=') {
        Some((name, setting)) => (name, Some(setting)),
        None => (option, None),
      };
      if name != CMOV_CONVERTER {
        continue;
      }
      if (dashes == 1 || dashes == 2) && setting == Some("false") {
        off = true;
      } else {
        other = true;
      }
    }
  }
  off && !other
}

#[cfg(test)]
mod tests {
  use super::keeps_selects;

  fn enc(args: &[&str]) -> String {
    args.join("\x1f")
  }

  #[test]
  fn accepts_the_setting() {
    assert!(keeps_selects(&enc(&["-C", "llvm-args=-x86-cmov-converter=false"])));
    assert!(keeps_selects(&enc(&["-Cllvm-args=-x86-cmov-converter=false"])));
    assert!(keeps_selects(&enc(&["--codegen", "llvm-args=--x86-cmov-converter=false"])));
    assert!(keeps_selects(&enc(&["-C", "debuginfo=0", "-C", "llvm-args=-x86-cmov-converter=false"])));
    assert!(keeps_selects(&enc(&["-C", "llvm-args=-x86-cmov-converter=false -some-other-option"])));
  }

  #[test]
  fn rejects_malformed_option_prefixes() {
    for bad in ["llvm-args=x86-cmov-converter=false", "llvm-args=---x86-cmov-converter=false"] {
      assert!(!keeps_selects(&enc(&["-C", bad])));
      assert!(!keeps_selects(&enc(&["-C", "llvm-args=-x86-cmov-converter=false", "-C", bad])));
    }
  }

  #[test]
  fn refuses_when_absent() {
    assert!(!keeps_selects(""));
    assert!(!keeps_selects(&enc(&["-C", "debuginfo=0"])));
    assert!(!keeps_selects(&enc(&["-C", "llvm-args=-some-other-option"])));
  }

  #[test]
  fn ignores_text_that_is_not_the_option() {
    assert!(!keeps_selects(&enc(&["--cfg", "note=\"x86-cmov-converter=false\""])));
    assert!(!keeps_selects(&enc(&["-C", "link-arg=-x86-cmov-converter=false"])));
    assert!(!keeps_selects(&enc(&["llvm-args=-x86-cmov-converter=false"])));
    assert!(!keeps_selects(&enc(&["-C", "llvm-args=-not-x86-cmov-converter=false"])));
    assert!(!keeps_selects(&enc(&["-C", "llvm-args=-x86-cmov-converter-extra=false"])));
  }

  #[test]
  fn refuses_conflicts_in_either_order() {
    let off = "llvm-args=-x86-cmov-converter=false";
    for on in ["llvm-args=-x86-cmov-converter=true", "llvm-args=-x86-cmov-converter", "llvm-args=-x86-cmov-converter=1"] {
      assert!(!keeps_selects(&enc(&["-C", off, "-C", on])));
      assert!(!keeps_selects(&enc(&["-C", on, "-C", off])));
    }
    assert!(!keeps_selects(&enc(&["-C", "llvm-args=-x86-cmov-converter=false -x86-cmov-converter=true"])));
    assert!(!keeps_selects(&enc(&["-C", "llvm-args=-x86-cmov-converter=true -x86-cmov-converter=false"])));
  }
}
