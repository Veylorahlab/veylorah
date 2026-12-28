// Copyright (c) 2026, The Veylorah Project
//
// C interface of the wallet's half. Declarations are in veylorah_pq_wallet.h; keep the two
// in step. Every function returns 0 on success, validates its pointers, never unwinds into
// the caller and writes nothing to its outputs unless it returns 0.
use super::*;
use std::panic::{AssertUnwindSafe, catch_unwind};

/// One note to spend, as laid out for C.
#[repr(C)]
#[derive(Copy, Clone)]
pub struct VeyPqInput {
    /// Position of the note's leaf in the tree.
    pub index: u64,
    /// Amount of the note, atomic units.
    pub amount: u64,
    /// The note's nonce.
    pub nonce: [u8; 32],
}
const _: () = assert!(size_of::<VeyPqInput>() == 48);

fn done(r: Result<Result<(), WalletError>, Box<dyn std::any::Any + Send>>) -> i32 {
    match r {
        Ok(Ok(())) => 0,
        Ok(Err(e)) => e as i32,
        Err(_) => WalletError::Internal as i32,
    }
}
/// SAFETY: `ptr` must be valid for K bytes when it is not null.
unsafe fn arr<'a, const K: usize>(ptr: *const u8) -> Result<&'a [u8; K], WalletError> {
    if ptr.is_null() {
        return Err(WalletError::Argument);
    }
    Ok(unsafe { &*(ptr as *const [u8; K]) })
}
/// SAFETY: `ptr` must be valid for K writable bytes when it is not null.
unsafe fn put<const K: usize>(ptr: *mut u8, v: &[u8; K]) {
    unsafe { ptr.copy_from_nonoverlapping(v.as_ptr(), K) }
}

/// out = the wallet's PQ address for a seed.
///
/// # Safety
/// `seed` must point to 32 bytes and `out` to 1280 bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vey_pq_wallet_address(seed: *const u8, out: *mut u8) -> i32 {
    done(catch_unwind(AssertUnwindSafe(|| {
        let seed = unsafe { arr::<SEED_LEN>(seed) }?;
        if out.is_null() {
            return Err(WalletError::Argument);
        }
        let a = Keys::from_seed(seed).address();
        unsafe { put(out, &a) };
        Ok(())
    })))
}

/// The wallet's deposit number `counter`: the nonce of the note and the opening digest the
/// deposit transaction must carry.
///
/// # Safety
/// `seed`, `nonce` and `opening` must each point to 32 bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vey_pq_wallet_deposit(
    seed: *const u8,
    counter: u64,
    nonce: *mut u8,
    opening: *mut u8,
) -> i32 {
    done(catch_unwind(AssertUnwindSafe(|| {
        let seed = unsafe { arr::<SEED_LEN>(seed) }?;
        if nonce.is_null() || opening.is_null() {
            return Err(WalletError::Argument);
        }
        let keys = Keys::from_seed(seed);
        let n = keys.deposit_nonce(counter);
        let o = keys.opening(&n).ok_or(WalletError::Internal)?;
        unsafe {
            put(nonce, &n);
            put(opening, &o);
        }
        Ok(())
    })))
}

/// tag = the spent tag of the wallet's note with this leaf.
///
/// # Safety
/// `seed`, `leaf` and `tag` must each point to 32 bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vey_pq_wallet_tag(seed: *const u8, leaf: *const u8, tag: *mut u8) -> i32 {
    done(catch_unwind(AssertUnwindSafe(|| {
        let seed = unsafe { arr::<SEED_LEN>(seed) }?;
        let leaf = unsafe { arr::<32>(leaf) }?;
        if tag.is_null() {
            return Err(WalletError::Argument);
        }
        let t = Keys::from_seed(seed).tag(leaf).ok_or(WalletError::Note)?;
        unsafe { put(tag, &t) };
        Ok(())
    })))
}

/// Tries to open one encrypted note of a frame. Succeeds only if the packet decrypts with
/// the wallet's keys and the note it holds is the one the commitment commits to.
///
/// # Safety
/// `seed` must point to 32 bytes, `magic` to the first 16 bytes of the frame, `packet` to
/// 1188 bytes, `commitment` and `nonce` to 32 bytes each and `amount` to a u64.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vey_pq_wallet_receive(
    seed: *const u8,
    magic: *const u8,
    packet: *const u8,
    commitment: *const u8,
    nonce: *mut u8,
    amount: *mut u64,
) -> i32 {
    done(catch_unwind(AssertUnwindSafe(|| {
        let seed = unsafe { arr::<SEED_LEN>(seed) }?;
        let magic = unsafe { arr::<16>(magic) }?;
        let packet = unsafe { arr::<PACKET_LEN>(packet) }?;
        let commitment = unsafe { arr::<32>(commitment) }?;
        if nonce.is_null() || amount.is_null() {
            return Err(WalletError::Argument);
        }
        let (n, a) = Keys::from_seed(seed)
            .receive(magic, packet, commitment)
            .ok_or(WalletError::NotMine)?;
        unsafe {
            put(nonce, &n);
            amount.write(a);
        }
        Ok(())
    })))
}

/// root = the root of the note tree over `count` leaves.
///
/// # Safety
/// `leaves` must point to `count` * 32 bytes (it may be null if `count` is 0) and `root`
/// to 32 bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vey_pq_wallet_root(leaves: *const u8, count: u64, root: *mut u8) -> i32 {
    done(catch_unwind(AssertUnwindSafe(|| {
        let leaves = unsafe { leaf_list(leaves, count) }?;
        if root.is_null() {
            return Err(WalletError::Argument);
        }
        let r = Tree::new(leaves).ok_or(WalletError::Note)?.root();
        unsafe { put(root, &r) };
        Ok(())
    })))
}

/// SAFETY: `leaves` must be valid for `count` * 32 bytes when `count` is not 0.
unsafe fn leaf_list<'a>(leaves: *const u8, count: u64) -> Result<&'a [Digest], WalletError> {
    if count == 0 {
        return Ok(&[]);
    }
    if leaves.is_null() || count > (isize::MAX as u64) / 32 {
        return Err(WalletError::Argument);
    }
    Ok(unsafe { std::slice::from_raw_parts(leaves as *const Digest, count as usize) })
}

/// Builds and proves one payment into `frame`. Takes seconds and a few gigabytes of memory.
/// See `build_payment`. `tags`, if not null, receives the two spent tags (64 bytes).
///
/// # Safety
/// `network` must point to 8 bytes, `seed` to 32, `leaves` to `leaf_count` * 32, `inputs`
/// to `input_count` records, `recipient` to 1280 bytes, `context` to 24 bytes and `frame`
/// to `frame_len` writable bytes, where `frame_len` is the profile's frame length.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vey_pq_wallet_pay(
    profile: u8,
    network: *const u8,
    seed: *const u8,
    leaves: *const u8,
    leaf_count: u64,
    inputs: *const VeyPqInput,
    input_count: usize,
    recipient: *const u8,
    pay: u64,
    change: u64,
    fee: u64,
    context: *const u8,
    frame: *mut u8,
    frame_len: usize,
) -> i32 {
    done(catch_unwind(AssertUnwindSafe(|| {
        let profile = Profile::from_byte(profile).ok_or(WalletError::Argument)?;
        let network = unsafe { arr::<NETWORK_TAG_LEN>(network) }?;
        let seed = unsafe { arr::<SEED_LEN>(seed) }?;
        let leaves = unsafe { leaf_list(leaves, leaf_count) }?;
        let recipient = unsafe { arr::<ADDRESS_LEN>(recipient) }?;
        let context = unsafe { arr::<CONTEXT_LEN>(context) }?;
        if inputs.is_null() || input_count == 0 || input_count > 2 {
            return Err(WalletError::Argument);
        }
        if frame.is_null() || frame_len != profile.frame_len() {
            return Err(WalletError::Argument);
        }
        let raw = unsafe { std::slice::from_raw_parts(inputs, input_count) };
        let ins: Vec<Input> = raw
            .iter()
            .map(|i| Input {
                index: i.index,
                nonce: i.nonce,
                amount: i.amount,
            })
            .collect();
        let keys = Keys::from_seed(seed);
        let built = build_payment(
            profile, network, &keys, leaves, &ins, recipient, pay, change, fee, context,
        )?;
        unsafe { frame.copy_from_nonoverlapping(built.frame.as_ptr(), frame_len) };
        Ok(())
    })))
}
