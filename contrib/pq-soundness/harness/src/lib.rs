// Copyright (c) 2026, The Veylorah Project
//
//! Inputs of the soundness kit's fuzz targets and of `pq-verdict`, turned into the arguments
//! of the consensus verifier. The same function turns the same bytes into the same call,
//! so a fuzz corpus can be replayed under other build settings and resource limits.
use veylorah_pq::{Profile, Reject, verify_frame, HEADER_LEN};

/// Mainnet frame (VEYMAIN1, A8) and the experimental A9 frame (SYNTH001) of tests/data/pq.
pub const HONEST_A8: &[u8] = include_bytes!("../../../../tests/data/pq/mainnet.a8");
pub const HONEST_A9: &[u8] = include_bytes!("../../../../tests/data/pq/standalone.a9");
pub const NET_A8: &[u8; 8] = b"VEYMAIN1";
pub const NET_A9: &[u8; 8] = b"SYNTH001";
const NETS: [&[u8; 8]; 3] = [b"VEYMAIN1", b"VEYTEST1", b"SYNTH001"];

/// One call of the verifier.
#[derive(Clone, Debug)]
pub struct Case {
    pub profile: u8,
    pub network: [u8; 8],
    pub frame: Vec<u8>,
}

impl Case {
    /// The verifier's answer: 0 accepted, otherwise the rejection code (6 = internal, a
    /// panic that was caught).
    pub fn verdict(&self) -> i32 {
        match Profile::from_byte(self.profile) {
            None => Reject::Argument as i32,
            Some(p) => match verify_frame(p, &self.network, &self.frame) {
                Ok(_) => 0,
                Err(e) => e as i32,
            },
        }
    }
    /// True if this is one of the two honest frames under its own network and profile:
    /// the only inputs any target may see accepted.
    pub fn is_honest(&self) -> bool {
        (self.profile == 8 && &self.network == NET_A8 && self.frame == HONEST_A8)
            || (self.profile == 9 && &self.network == NET_A9 && self.frame == HONEST_A9)
    }
}

fn honest(a9: bool) -> (u8, [u8; 8], &'static [u8]) {
    if a9 { (9, *NET_A9, HONEST_A9) } else { (8, *NET_A8, HONEST_A8) }
}

fn proof_len(f: &[u8]) -> usize {
    u32::from_le_bytes(f[HEADER_LEN..HEADER_LEN + 4].try_into().unwrap()) as usize
}

/// Kit corpus file: profile byte, 8-byte network tag, frame.
pub fn from_case_file(d: &[u8]) -> Case {
    if d.len() < 9 {
        return Case { profile: 0, network: [0; 8], frame: vec![] };
    }
    Case { profile: d[0], network: d[1..9].try_into().unwrap(), frame: d[9..].to_vec() }
}

/// Target `verify_arbitrary`. Byte 0: bit 0 profile (A8/A9), bits 1-2 network (three tags,
/// or the next 8 bytes), bit 7 "shape": the rest is fitted to the profile's frame length and
/// given the right magic and network tag, so that it reaches the proof decoder.
pub fn from_arbitrary(d: &[u8]) -> Case {
    let Some((&mode, mut rest)) = d.split_first() else {
        return Case { profile: 8, network: *NET_A8, frame: vec![] };
    };
    let profile = if mode & 1 == 1 { 9 } else { 8 };
    let network = match (mode >> 1) & 3 {
        3 if rest.len() >= 8 => {
            let n: [u8; 8] = rest[..8].try_into().unwrap();
            rest = &rest[8..];
            n
        }
        k => *NETS[(k as usize) % 3],
    };
    let mut frame = rest.to_vec();
    if mode & 0x80 != 0 {
        let len = if profile == 9 { 44544 } else { 49152 };
        frame.resize(len, 0);
        frame[..8].copy_from_slice(if profile == 9 { b"VEY06/A9" } else { b"VEY06/A8" });
        frame[8..16].copy_from_slice(&network);
    }
    Case { profile, network, frame }
}

/// Target `verify_mutated`. Byte 0 bit 0 picks the honest frame (A8 mainnet or A9); then
/// edits of 4 bytes each: kind, two position bytes (scaled to the frame, or to the proof
/// for inserts and deletes), value. Kinds: 0 xor (a zero value counts as 1), 1 set byte,
/// 2 insert a byte into the proof (the frame keeps its length), 3 delete a byte of the proof.
/// The length prefix follows inserts and deletes.
pub fn from_edits(d: &[u8]) -> Case {
    let a9 = d.first().is_some_and(|b| b & 1 == 1);
    let (profile, network, h) = honest(a9);
    let mut f = h.to_vec();
    let len = f.len();
    for e in d.get(1..).unwrap_or(&[]).chunks_exact(4).take(64) {
        let pos = u16::from_le_bytes([e[1], e[2]]) as usize;
        let at = pos * len >> 16;
        // An earlier edit may have changed the length prefix; positions follow the prefix only
        // as far as it stays inside the frame.
        let n = proof_len(&f).min(len - HEADER_LEN - 4);
        let pat = HEADER_LEN + 4 + (pos * n.max(1) >> 16);
        match e[0] % 4 {
            0 => f[at] ^= if e[3] == 0 { 1 } else { e[3] },
            1 => f[at] = e[3],
            2 if HEADER_LEN + 4 + n < len => {
                f.insert(pat, e[3]);
                f.truncate(len);
                f[HEADER_LEN..HEADER_LEN + 4].copy_from_slice(&((n + 1) as u32).to_le_bytes());
            }
            3 if n > 0 => {
                f.remove(pat);
                f.push(0);
                f[HEADER_LEN..HEADER_LEN + 4].copy_from_slice(&((n - 1) as u32).to_le_bytes());
            }
            _ => {}
        }
    }
    Case { profile, network, frame: f }
}

/// Target `frame_decode`: the honest mainnet header with these bytes as the proof (cut to
/// what fits), so that every input goes through the proof decoder.
pub fn from_decode(d: &[u8]) -> Case {
    let (profile, network, h) = honest(false);
    let mut f = h[..HEADER_LEN].to_vec();
    f.resize(h.len(), 0);
    let n = d.len().min(h.len() - HEADER_LEN - 4);
    f[HEADER_LEN..HEADER_LEN + 4].copy_from_slice(&(n as u32).to_le_bytes());
    f[HEADER_LEN + 4..HEADER_LEN + 4 + n].copy_from_slice(&d[..n]);
    Case { profile, network, frame: f }
}

/// Parses a kind name used on the command line and in the fuzz targets.
pub fn by_kind(kind: &str, d: &[u8]) -> Case {
    match kind {
        "arbitrary" | "verify_arbitrary" => from_arbitrary(d),
        "mutated" | "verify_mutated" => from_edits(d),
        "decode" | "frame_decode" => from_decode(d),
        _ => from_case_file(d),
    }
}
