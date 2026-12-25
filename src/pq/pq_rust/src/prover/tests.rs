// Copyright (c) 2026, The Veylorah Project
//
// Tests of the wallet's half. One proof takes a while, so the proving tests share a frame.
use super::*;

const NET: &[u8; 8] = b"SYNTH001";

fn seed(x: u8) -> [u8; 32] {
    [x; 32]
}

#[test]
fn keys_are_deterministic_and_distinct() {
    let a = Keys::from_seed(&seed(1));
    assert_eq!(a.address(), Keys::from_seed(&seed(1)).address());
    assert_ne!(a.address(), Keys::from_seed(&seed(2)).address());
    assert_ne!(a.deposit_nonce(0), a.deposit_nonce(1));
    assert!(is_canonical(&a.deposit_nonce(0)));
}

#[test]
fn note_round_trip_and_rejections() {
    let a = Keys::from_seed(&seed(1));
    let b = Keys::from_seed(&seed(2));
    let magic = *b"VEY06/A8SYNTH001";
    let nonce = a.deposit_nonce(7);
    let leaf = note_leaf(&a.opening(&nonce).unwrap(), 1234).unwrap();
    let packet = seal(&magic, &a.address(), &nonce, 1234, &leaf).unwrap();
    assert_eq!(a.receive(&magic, &packet, &leaf), Some((nonce, 1234)));
    // another wallet, another network, another commitment
    assert_eq!(b.receive(&magic, &packet, &leaf), None);
    assert_eq!(a.receive(b"VEY06/A8VEYTEST1", &packet, &leaf), None);
    let other = note_leaf(&a.opening(&nonce).unwrap(), 1235).unwrap();
    assert_eq!(a.receive(&magic, &packet, &other), None);
    // every part of the packet is authenticated
    for at in [0, 1087, 1088, 1119, 1120, 1131, 1132, 1171, 1172, 1187] {
        let mut bad = packet;
        bad[at] ^= 1;
        assert_eq!(a.receive(&magic, &bad, &leaf), None, "byte {at}");
    }
    // a packet that decrypts but describes a different note than the commitment is refused:
    // encrypt amount 1 under the commitment of amount 1234
    let liar = seal(&magic, &a.address(), &nonce, 1, &leaf).unwrap();
    assert_eq!(a.receive(&magic, &liar, &leaf), None);
    // a zero amount is never credited
    let zero_leaf = note_leaf(&a.opening(&nonce).unwrap(), 0).unwrap();
    let zero = seal(&magic, &a.address(), &nonce, 0, &zero_leaf).unwrap();
    assert_eq!(a.receive(&magic, &zero, &zero_leaf), None);
}

#[test]
fn tree_matches_the_chain_hash() {
    let a = Keys::from_seed(&seed(1));
    let leaves: Vec<Digest> = (0..5u64)
        .map(|i| note_leaf(&a.opening(&a.deposit_nonce(i)).unwrap(), 10 + i).unwrap())
        .collect();
    let t = Tree::new(&leaves).unwrap();
    // recompute the path of every leaf with the public parent function
    for (i, leaf) in leaves.iter().enumerate() {
        let mut cur = *leaf;
        for (r, sib) in t.path(i as u64).into_iter().enumerate() {
            let sib = field_to_digest(&sib);
            cur = if (i >> r) & 1 == 1 {
                tree_parent(&sib, &cur).unwrap()
            } else {
                tree_parent(&cur, &sib).unwrap()
            };
        }
        assert_eq!(cur, t.root());
    }
    assert_ne!(Tree::new(&leaves[..4]).unwrap().root(), t.root());
}

#[test]
fn refuses_bad_requests_before_proving() {
    let a = Keys::from_seed(&seed(1));
    let n0 = a.deposit_nonce(0);
    let leaves = vec![note_leaf(&a.opening(&n0).unwrap(), 100).unwrap()];
    let input = Input { index: 0, nonce: n0, amount: 100 };
    let ctx = [0u8; CONTEXT_LEN];
    let to = a.address();
    let go = |ins: &[Input], pay, change, fee| {
        build_payment(Profile::A8, NET, &a, &leaves, ins, &to, pay, change, fee, &ctx).err()
    };
    assert_eq!(go(&[input], 50, 40, 9), Some(WalletError::Balance));
    assert_eq!(go(&[input], 0, 90, 10), Some(WalletError::Balance));
    assert_eq!(go(&[input], u64::MAX, 1, 1), Some(WalletError::Balance));
    assert_eq!(go(&[], 50, 40, 10), Some(WalletError::Argument));
    // wrong amount, wrong position, somebody else's note
    assert_eq!(go(&[Input { amount: 101, ..input }], 51, 40, 10), Some(WalletError::Note));
    assert_eq!(go(&[Input { index: 1, ..input }], 50, 40, 10), Some(WalletError::Note));
    let b = Keys::from_seed(&seed(2));
    assert_eq!(
        build_payment(Profile::A8, NET, &b, &leaves, &[input], &to, 50, 40, 10, &ctx).err(),
        Some(WalletError::Note)
    );
    assert_eq!(go(&[input, input], 150, 40, 10), Some(WalletError::Note));
    let mut bad_to = to;
    bad_to[..8].copy_from_slice(&u64::MAX.to_le_bytes());
    assert_eq!(
        build_payment(Profile::A8, NET, &a, &leaves, &[input], &bad_to, 50, 40, 10, &ctx).err(),
        Some(WalletError::Address)
    );
}

// The whole wallet path, twice: a one-input payment from a deposit, then a two-input
// payment that spends the change of the first together with a second deposit and carries a
// withdrawal context. Prints time and peak memory.
#[test]
fn prove_send_receive_and_spend_on() {
    let a = Keys::from_seed(&seed(1));
    let b = Keys::from_seed(&seed(2));
    let n0 = a.deposit_nonce(0);
    let n1 = a.deposit_nonce(1);
    let mut leaves = vec![
        note_leaf(&a.opening(&n0).unwrap(), 1000).unwrap(),
        note_leaf(&a.opening(&n1).unwrap(), 500).unwrap(),
    ];
    let mut ctx = [9u8; CONTEXT_LEN];
    let start = std::time::Instant::now();
    let first = build_payment(
        Profile::A8,
        NET,
        &a,
        &leaves,
        &[Input { index: 0, nonce: n0, amount: 1000 }],
        &b.address(),
        600,
        390,
        10,
        &ctx,
    )
    .unwrap();
    println!("first proof: {:.1} s, peak RSS {} MiB", start.elapsed().as_secs_f64(), peak_rss_mib());
    let p = verify_frame(Profile::A8, NET, &first.frame).unwrap();
    assert_eq!((p.fee, p.tags, p.outputs), (10, first.tags, first.outputs));
    assert_eq!(first.tags[0], a.tag(&leaves[0]).unwrap());
    assert_eq!(first.frame.len(), 49152);
    assert_eq!(&first.frame[CONTEXT_AT..CONTEXT_AT + CONTEXT_LEN], &ctx);

    // the proof covers the context: any other context fails
    let mut moved = first.frame.clone();
    moved[CONTEXT_AT] ^= 1;
    assert_eq!(verify_frame(Profile::A8, NET, &moved), Err(Reject::Proof));
    moved = first.frame.clone();
    moved[CONTEXT_AT + CONTEXT_LEN - 1] ^= 0x80;
    assert_eq!(verify_frame(Profile::A8, NET, &moved), Err(Reject::Proof));

    // receiver and sender each open their own note and nobody else's
    let magic: [u8; 16] = first.frame[..16].try_into().unwrap();
    let pk = |f: &[u8], k: usize| -> [u8; PACKET_LEN] {
        f[PACKET_AT[k]..PACKET_AT[k] + PACKET_LEN].try_into().unwrap()
    };
    let (_, got) = b.receive(&magic, &pk(&first.frame, 0), &first.outputs[0]).unwrap();
    assert_eq!(got, 600);
    assert!(a.receive(&magic, &pk(&first.frame, 0), &first.outputs[0]).is_none());
    assert!(b.receive(&magic, &pk(&first.frame, 1), &first.outputs[1]).is_none());
    let (change_nonce, change) = a.receive(&magic, &pk(&first.frame, 1), &first.outputs[1]).unwrap();
    assert_eq!(change, 390);
    // the packets are not interchangeable
    assert!(b.receive(&magic, &pk(&first.frame, 0), &first.outputs[1]).is_none());

    // the chain appends both outputs; spend the change with the second deposit
    leaves.extend(first.outputs);
    let descriptor = [7u8; WITHDRAWAL_LEN];
    ctx = withdrawal_context(Profile::A8, NET, &descriptor);
    let second = build_payment(
        Profile::A8,
        NET,
        &a,
        &leaves,
        &[
            Input { index: 3, nonce: change_nonce, amount: 390 },
            Input { index: 1, nonce: n1, amount: 500 },
        ],
        &a.address(),
        1,
        0,
        889,
        &ctx,
    )
    .unwrap();
    println!("second proof done at {:.1} s, peak RSS {} MiB", start.elapsed().as_secs_f64(), peak_rss_mib());
    let p = verify_frame(Profile::A8, NET, &second.frame).unwrap();
    assert_eq!(p.fee, 889);
    assert_eq!(p.root, Tree::new(&leaves).unwrap().root());
    assert_eq!(second.frame[CONTEXT_AT], CONTEXT_WITHDRAWAL);
    // a different descriptor would need a different context, which the proof refuses
    let mut other = descriptor;
    other[0] ^= 1;
    let mut redirected = second.frame.clone();
    redirected[CONTEXT_AT..CONTEXT_AT + CONTEXT_LEN]
        .copy_from_slice(&withdrawal_context(Profile::A8, NET, &other));
    assert_eq!(verify_frame(Profile::A8, NET, &redirected), Err(Reject::Proof));
    // the zero change note is appended by the chain but can never be credited
    assert!(a.receive(&magic, &pk(&second.frame, 1), &second.outputs[1]).is_none());
    let (_, one) = a.receive(&magic, &pk(&second.frame, 0), &second.outputs[0]).unwrap();
    assert_eq!(one, 1);
}

fn peak_rss_mib() -> u64 {
    std::fs::read_to_string("/proc/self/status")
        .ok()
        .and_then(|s| {
            s.lines()
                .find(|l| l.starts_with("VmHWM:"))
                .and_then(|l| l.split_whitespace().nth(1)?.parse::<u64>().ok())
        })
        .map_or(0, |kb| kb / 1024)
}
