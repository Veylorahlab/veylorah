// Copyright (c) 2026, The Veylorah Project
//
// Runs the consensus verifier on every file given (directories are walked) and prints one
// line per file, sorted by path: "<path> <verdict>[ h]". Used by
// contrib/pq-soundness/determinism.sh to compare verdicts across builds and limits.
//
//   pq-verdict [--kind case|arbitrary|mutated|decode] [--stack BYTES] [--shuffle SEED]
//              [--panics FILE] PATH...
//
// --stack runs the verifier in a thread with that much stack. --shuffle verifies in a
// pseudo-random order (the output is still sorted). Panics caught by the verifier are
// reported to stderr as "PANIC <file>: <message>" and counted in the last line.
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};

fn walk(p: &Path, out: &mut Vec<PathBuf>) {
    if p.is_dir() {
        let mut v: Vec<_> = std::fs::read_dir(p).unwrap().map(|e| e.unwrap().path()).collect();
        v.sort();
        for e in v {
            walk(&e, out);
        }
    } else if p.is_file() {
        out.push(p.to_path_buf());
    }
}

fn main() {
    let mut kind = "case".to_string();
    let mut stack: Option<usize> = None;
    let mut shuffle: Option<u64> = None;
    let mut paths = vec![];
    let mut args = std::env::args().skip(1);
    while let Some(a) = args.next() {
        match a.as_str() {
            "--kind" => kind = args.next().unwrap(),
            "--stack" => stack = Some(args.next().unwrap().parse().unwrap()),
            "--shuffle" => shuffle = Some(args.next().unwrap().parse().unwrap()),
            _ => paths.push(PathBuf::from(a)),
        }
    }
    let mut files = vec![];
    for p in &paths {
        walk(p, &mut files);
    }
    let run = move || {
        let current: Arc<Mutex<String>> = Arc::new(Mutex::new(String::new()));
        let panics = Arc::new(Mutex::new(0usize));
        {
            let current = current.clone();
            let panics = panics.clone();
            std::panic::set_hook(Box::new(move |info| {
                *panics.lock().unwrap() += 1;
                eprintln!("PANIC {}: {info}", current.lock().unwrap());
            }));
        }
        let mut order: Vec<usize> = (0..files.len()).collect();
        if let Some(mut s) = shuffle {
            for i in (1..order.len()).rev() {
                s ^= s << 13;
                s ^= s >> 7;
                s ^= s << 17;
                order.swap(i, (s % (i as u64 + 1)) as usize);
            }
        }
        let mut verdicts = vec![(0i32, false); files.len()];
        for &i in &order {
            *current.lock().unwrap() = files[i].display().to_string();
            let data = std::fs::read(&files[i]).unwrap();
            let c = pq_kit_harness::by_kind(&kind, &data);
            verdicts[i] = (c.verdict(), c.is_honest());
        }
        let mut accepted = 0;
        for (f, v) in files.iter().zip(&verdicts) {
            // "h" marks one of the two honest frames, the only inputs a fuzz target may see accepted
            println!("{} {}{}", f.display(), v.0, if v.1 { " h" } else { "" });
            if v.0 == 0 {
                accepted += 1;
            }
        }
        let n = *panics.lock().unwrap();
        eprintln!("SUMMARY files={} accepted={accepted} panics={n}", files.len());
    };
    match stack {
        Some(s) => std::thread::Builder::new().stack_size(s).spawn(run).unwrap().join().unwrap(),
        None => run(),
    }
}
