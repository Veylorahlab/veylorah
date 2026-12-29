// Copyright (c) 2026, The Veylorah Project
//
// Kit part 1: the constraints against changed witnesses.
//
//   kit_trace_mutation        every cell of real witnesses changed, four ways: is it noticed?
//   kit_second_witness        pairs of cells changed together so that every constraint still
//                             holds: is there a second witness for the same statement?
//   kit_constraint_removal    for every constraint: would the kit notice if it were missing?
//                             And a real variant with one constraint removed, caught.
//   kit_mutated_proofs        changed witnesses proven with the real prover and checked by
//                             the real verifier.
use super::*;
use p3_air::AirBuilder;
use std::collections::{BTreeMap, BTreeSet, HashMap};
use std::sync::atomic::{AtomicUsize, Ordering};

// ------------------------------------------------------------------------------------------
// The payment constraints with one constraint left out (test builds only)
// ------------------------------------------------------------------------------------------

/// Builder wrapper that numbers every assertion and drops the one numbered `skip`.
pub(crate) struct Skip<'b, B: AirBuilder> {
    inner: &'b mut B,
    n: usize,
    skip: Option<usize>,
}
impl<B: AirBuilder> AirBuilder for Skip<'_, B> {
    type F = B::F;
    type Expr = B::Expr;
    type Var = B::Var;
    type PreprocessedWindow = B::PreprocessedWindow;
    type MainWindow = B::MainWindow;
    type PublicVar = B::PublicVar;
    type PeriodicVar = B::PeriodicVar;
    fn main(&self) -> Self::MainWindow {
        self.inner.main()
    }
    fn preprocessed(&self) -> &Self::PreprocessedWindow {
        self.inner.preprocessed()
    }
    fn is_first_row(&self) -> Self::Expr {
        self.inner.is_first_row()
    }
    fn is_last_row(&self) -> Self::Expr {
        self.inner.is_last_row()
    }
    fn is_transition(&self) -> Self::Expr {
        self.inner.is_transition()
    }
    fn is_transition_window(&self, size: usize) -> Self::Expr {
        self.inner.is_transition_window(size)
    }
    fn assert_zero<I: Into<Self::Expr>>(&mut self, x: I) {
        let i = self.n;
        self.n += 1;
        if Some(i) != self.skip {
            self.inner.assert_zero(x)
        }
    }
    fn public_values(&self) -> &[Self::PublicVar] {
        self.inner.public_values()
    }
    fn periodic_values(&self) -> &[Self::PeriodicVar] {
        self.inner.periodic_values()
    }
}

/// The payment AIR, unchanged, except that constraint number `skip` is not asserted.
/// `skip: None` is the AIR itself (used to count constraints).
pub(crate) struct Weakened {
    pay: Pay,
    skip: Option<usize>,
    seen: AtomicUsize,
}
impl Weakened {
    pub(crate) fn without(k: usize) -> Self {
        Self { pay: Pay::new(), skip: Some(k), seen: AtomicUsize::new(0) }
    }
    pub(crate) fn counting() -> Self {
        Self { pay: Pay::new(), skip: None, seen: AtomicUsize::new(0) }
    }
    pub(crate) fn counted(&self) -> usize {
        self.seen.load(Ordering::Relaxed)
    }
}
impl BaseAir<F> for Weakened {
    fn width(&self) -> usize {
        BaseAir::<F>::width(&self.pay)
    }
    fn num_public_values(&self) -> usize {
        BaseAir::<F>::num_public_values(&self.pay)
    }
    fn num_periodic_columns(&self) -> usize {
        BaseAir::<F>::num_periodic_columns(&self.pay)
    }
    fn periodic_columns(&self) -> Cow<'_, [Vec<F>]> {
        BaseAir::<F>::periodic_columns(&self.pay)
    }
    fn main_next_row_columns(&self) -> Vec<usize> {
        BaseAir::<F>::main_next_row_columns(&self.pay)
    }
}
impl<B: AirBuilder<F = F>> Air<B> for Weakened {
    fn eval(&self, b: &mut B) {
        let mut s = Skip { inner: b, n: 0, skip: self.skip };
        self.pay.eval(&mut s);
        self.seen.store(s.n, Ordering::Relaxed);
    }
}

// ------------------------------------------------------------------------------------------
// Constraint values on a window (not only pass/fail), for the second-witness search
// ------------------------------------------------------------------------------------------

/// Builder that records the value of every assertion instead of checking it.
struct Record<'b, 'a> {
    inner: &'b DebugConstraintBuilder<'a, F>,
    vals: Vec<F>,
}
impl<'a> AirBuilder for Record<'_, 'a> {
    type F = F;
    type Expr = F;
    type Var = F;
    type PreprocessedWindow = <DebugConstraintBuilder<'a, F> as AirBuilder>::PreprocessedWindow;
    type MainWindow = <DebugConstraintBuilder<'a, F> as AirBuilder>::MainWindow;
    type PublicVar = F;
    type PeriodicVar = F;
    fn main(&self) -> Self::MainWindow {
        self.inner.main()
    }
    fn preprocessed(&self) -> &Self::PreprocessedWindow {
        self.inner.preprocessed()
    }
    fn is_first_row(&self) -> F {
        self.inner.is_first_row()
    }
    fn is_last_row(&self) -> F {
        self.inner.is_last_row()
    }
    fn is_transition(&self) -> F {
        self.inner.is_transition()
    }
    fn assert_zero<I: Into<F>>(&mut self, x: I) {
        self.vals.push(x.into())
    }
    fn public_values(&self) -> &[F] {
        self.inner.public_values()
    }
    fn periodic_values(&self) -> &[F] {
        self.inner.periodic_values()
    }
}

pub(crate) struct Values {
    air: Pay,
    periodic: Vec<Vec<F>>,
}
impl Values {
    pub(crate) fn new() -> Self {
        let air = Pay::new();
        let periodic = (0..N).map(|r| air.periodic_values(r)).collect();
        Self { air, periodic }
    }
    /// Value of every constraint on window r (rows r, r+1 mod N).
    pub(crate) fn window(&self, t: &[F], public: &[F], r: usize) -> Vec<F> {
        let r = r % N;
        let n = (r + 1) % N;
        let pair = ViewPair::new(
            RowMajorMatrixView::new_row(&t[r * W..(r + 1) * W]),
            RowMajorMatrixView::new_row(&t[n * W..(n + 1) * W]),
        );
        let empty: [F; 0] = [];
        let prep = ViewPair::new(RowMajorMatrixView::new(&empty[..], 0), RowMajorMatrixView::new(&empty[..], 0));
        let b = DebugConstraintBuilder::new(
            r,
            pair,
            prep,
            public,
            F::from_bool(r == 0),
            F::from_bool(r == N - 1),
            F::from_bool(r != N - 1),
            &self.periodic[r],
        );
        let mut rec = Record { inner: &b, vals: Vec::with_capacity(512) };
        self.air.eval(&mut rec);
        rec.vals
    }
    /// The non-zero constraints of the windows that a change of cells in `rows` can touch,
    /// as (window, constraint) pairs.
    pub(crate) fn failing(&self, t: &[F], public: &[F], rows: &[usize]) -> Vec<(usize, usize)> {
        let mut ws: BTreeSet<usize> = BTreeSet::new();
        for &r in rows {
            ws.insert((r + N - 1) % N);
            ws.insert(r % N);
        }
        let mut out = vec![];
        for w in ws {
            for (c, v) in self.window(t, public, w).into_iter().enumerate() {
                if v != F::ZERO {
                    out.push((w, c));
                }
            }
        }
        out
    }
}

pub(crate) fn witnesses() -> Vec<(&'static str, Witness)> {
    let net = *b"VEYMAIN1";
    vec![
        ("two-inputs", witness(&Scenario::two_inputs(Profile::A8, net), Tamper::None)),
        ("one-input", witness(&Scenario::one_input(Profile::A8, net), Tamper::None)),
        ("big-amounts", witness(&Scenario::big(Profile::A8, net), Tamper::None)),
    ]
}

pub(crate) fn deltas(rng: &mut Rng) -> [(&'static str, F); 4] {
    [("+1", F::ONE), ("-1", F::NEG_ONE), ("+2^16", F::from_u64(1 << 16)), ("random", rng.nonzero_field())]
}

/// Result of changing one cell: which of the four changes were noticed, and by which
/// (window, constraint) pairs.
pub(crate) struct CellResult {
    pub caught: [bool; 4],
    pub sets: [Vec<(usize, usize)>; 4],
}

pub(crate) fn mutate_cell(v: &Values, w: &Witness, t: &mut [F], r: usize, c: usize, ds: &[(&str, F); 4]) -> CellResult {
    let mut caught = [false; 4];
    let mut sets: [Vec<(usize, usize)>; 4] = Default::default();
    let orig = t[r * W + c];
    for (i, (_, d)) in ds.iter().enumerate() {
        t[r * W + c] = orig + *d;
        sets[i] = v.failing(t, &w.public, &[r]);
        caught[i] = !sets[i].is_empty();
    }
    t[r * W + c] = orig;
    CellResult { caught, sets }
}

/// Row ranges of a sorted list of rows, as "a-b,c,d-e".
fn ranges(rows: &[usize]) -> String {
    let mut out = vec![];
    let mut i = 0;
    while i < rows.len() {
        let s = rows[i];
        let mut e = s;
        while i + 1 < rows.len() && rows[i + 1] == e + 1 {
            i += 1;
            e = rows[i];
        }
        out.push(if s == e { format!("{s}") } else { format!("{s}-{e}") });
        i += 1;
    }
    out.join(",")
}

/// Class of a row for the reviewed list: `row_class`, which names the slot (hash0..hash3 for
/// the two inputs and the two outputs, amount0..amount3), the kind of permutation (owner,
/// link, opening, leaf, path, root, tag; the 31 path levels share one name) and the row in
/// the slot.
pub(crate) fn class_key(r: usize) -> String {
    row_class(r)
}

/// Free cells and partly noticed cells of one witness, one line per (row class, column).
fn class_lines(name: &str, s: &Sweep) -> BTreeSet<String> {
    let mut out = BTreeSet::new();
    for (c, rows) in &s.free {
        for &r in rows {
            out.insert(format!("{name} free {} col {c}", class_key(r)));
        }
    }
    for (r, c, which) in &s.partial {
        out.insert(format!("{name} partly {} col {c} missed {which}", class_key(*r)));
    }
    out
}

fn baseline_path() -> PathBuf {
    PathBuf::from(env!("CARGO_MANIFEST_DIR")).join("../../../contrib/pq-soundness/expected-free-cells.txt")
}

fn read_baseline() -> BTreeSet<String> {
    std::fs::read_to_string(baseline_path())
        .unwrap_or_default()
        .lines()
        .filter(|l| !l.starts_with('#') && !l.trim().is_empty())
        .map(|l| l.trim().to_string())
        .collect()
}

/// Runs the cell mutation over one witness with a given checker AIR (the real one or a
/// weakened one). Returns (mutations, caught, free cells per column, partial cells).
pub(crate) struct Sweep {
    pub mutations: usize,
    pub caught: usize,
    pub free: BTreeMap<usize, Vec<usize>>,
    pub partial: Vec<(usize, usize, String)>,
    /// For each constraint, the number of mutations it alone noticed.
    pub sole: HashMap<usize, usize>,
    /// For each constraint, the number of mutations it noticed at all.
    pub any: HashMap<usize, usize>,
    pub signatures: HashMap<Vec<(usize, usize)>, Vec<(usize, usize)>>,
}

pub(crate) fn sweep(v: &Values, w: &Witness, rows: impl Iterator<Item = usize>, skip: Option<usize>, seed: u64) -> Sweep {
    let mut rng = Rng::new(seed);
    let mut t = w.trace.values.clone();
    let mut s = Sweep {
        mutations: 0,
        caught: 0,
        free: BTreeMap::new(),
        partial: vec![],
        sole: HashMap::new(),
        any: HashMap::new(),
        signatures: HashMap::new(),
    };
    for r in rows {
        for c in 0..W {
            let ds = deltas(&mut rng);
            let mut res = mutate_cell(v, w, &mut t, r, c, &ds);
            if let Some(k) = skip {
                for i in 0..4 {
                    res.sets[i].retain(|&(_, cc)| cc != k);
                    res.caught[i] = !res.sets[i].is_empty();
                }
            }
            s.mutations += 4;
            let n = res.caught.iter().filter(|&&x| x).count();
            s.caught += n;
            for set in &res.sets {
                let distinct: BTreeSet<usize> = set.iter().map(|&(_, c)| c).collect();
                for &k in &distinct {
                    *s.any.entry(k).or_default() += 1;
                }
                if distinct.len() == 1 {
                    *s.sole.entry(*distinct.iter().next().unwrap()).or_default() += 1;
                }
            }
            if n == 0 {
                s.free.entry(c).or_default().push(r);
            } else if n < 4 {
                let which: Vec<&str> = (0..4).filter(|&i| !res.caught[i]).map(|i| ds[i].0).collect();
                s.partial.push((r, c, which.join(" ")));
            }
            if n == 4 {
                s.signatures.entry(res.sets[3].clone()).or_default().push((r, c));
            }
        }
    }
    s
}

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_trace_mutation() {
    let v = Values::new();
    let baseline = read_baseline();
    let mut lines: Vec<String> = vec![];
    let (mut total, mut caught, mut free_cells, mut partial_cells) = (0, 0, 0, 0);
    for (name, w) in witnesses() {
        // Every cell of every row, in both modes: it takes minutes.
        let s = sweep(&v, &w, 0..N, None, 7);
        total += s.mutations;
        caught += s.caught;
        let nfree: usize = s.free.values().map(|r| r.len()).sum();
        free_cells += nfree;
        partial_cells += s.partial.len();
        println!(
            "{name}: {} mutations of {} cells, {} noticed, {} missed; {nfree} cells free under all four changes, {} noticed only for some changes",
            s.mutations,
            N * W,
            s.caught,
            s.mutations - s.caught,
            s.partial.len()
        );
        for (c, rows) in &s.free {
            println!("  free: {name} col {c}: rows {}", ranges(rows));
        }
        for (r, c, which) in &s.partial {
            println!("  partly: {name} row {r} ({}) col {c}: missed {which}", row_class(*r));
        }
        lines.extend(class_lines(name, &s));
        // Per class of row: how many cells are free.
        let mut by_class: BTreeMap<String, usize> = BTreeMap::new();
        for (c, rows) in &s.free {
            for &r in rows {
                let _ = c;
                *by_class.entry(row_class(r).split(".r").next().unwrap().to_string()).or_default() += 1;
            }
        }
        for (k, n) in by_class {
            record("trace-mutation-free-by-class.txt", &format!("{name} {k} {n}"));
        }
    }
    std::fs::write(out_dir().join("free-cells.txt"), lines.join("\n") + "\n").unwrap();
    if std::env::var("PQKIT_WRITE_BASELINE").is_ok() {
        let head: String = std::fs::read_to_string(baseline_path())
            .unwrap_or_default()
            .lines()
            .take_while(|l| l.starts_with('#') || l.trim().is_empty())
            .map(|l| format!("{l}\n"))
            .collect();
        std::fs::write(baseline_path(), head + &lines.join("\n") + "\n").unwrap();
    }
    count("trace_mutations", total);
    count("trace_mutations_caught", caught);
    count("trace_mutations_missed", total - caught);
    count("free_cells", free_cells);
    count("partial_cells", partial_cells);
    let now: BTreeSet<String> = lines.iter().cloned().collect();
    let new: Vec<&String> = now.difference(&baseline).collect();
    let gone: Vec<&String> = baseline.difference(&now).collect();
    for l in &new {
        println!("KIT-MISSED not in contrib/pq-soundness/expected-free-cells.txt: {l}");
    }
    for l in &gone {
        println!("note: expected free but now constrained: {l}");
    }
    println!(
        "KIT-RESULT {total} mutations of 3 witnesses x {} cells: {caught} noticed, {} missed ({free_cells} free cells, {partial_cells} partly noticed); {} not in the reviewed list",
        N * W,
        total - caught,
        new.len()
    );
    assert!(new.is_empty(), "cells that no constraint notices and that are not in the reviewed list");
}

// ------------------------------------------------------------------------------------------
// Second witness for the same statement
// ------------------------------------------------------------------------------------------

/// Polynomial helpers over the base field, for degrees below 8.
mod poly {
    use super::*;
    pub(crate) fn trim(mut p: Vec<F>) -> Vec<F> {
        while p.last() == Some(&F::ZERO) {
            p.pop();
        }
        p
    }
    /// Coefficients of the polynomial through (x_i, y_i), x_i = 0..n.
    pub(crate) fn interpolate(ys: &[F]) -> Vec<F> {
        let n = ys.len();
        let mut out = vec![F::ZERO; n];
        for i in 0..n {
            // basis polynomial for x = i
            let mut basis = vec![F::ONE];
            let mut denom = F::ONE;
            for j in 0..n {
                if i == j {
                    continue;
                }
                let xj = F::from_usize(j);
                let mut next = vec![F::ZERO; basis.len() + 1];
                for (k, b) in basis.iter().enumerate() {
                    next[k + 1] += *b;
                    next[k] -= *b * xj;
                }
                basis = next;
                denom *= F::from_usize(i) - xj;
            }
            let s = ys[i] * denom.inverse();
            for (k, b) in basis.iter().enumerate() {
                out[k] += *b * s;
            }
        }
        trim(out)
    }
    pub(crate) fn rem(a: &[F], m: &[F]) -> Vec<F> {
        let mut a = a.to_vec();
        let lead = m.last().unwrap().inverse();
        while a.len() >= m.len() {
            let q = *a.last().unwrap() * lead;
            let off = a.len() - m.len();
            for (i, c) in m.iter().enumerate() {
                a[off + i] -= q * *c;
            }
            a.pop();
            a = trim(a);
            if a.len() < m.len() {
                break;
            }
        }
        trim(a)
    }
    pub(crate) fn mul_mod(a: &[F], b: &[F], m: &[F]) -> Vec<F> {
        if a.is_empty() || b.is_empty() {
            return vec![];
        }
        let mut out = vec![F::ZERO; a.len() + b.len() - 1];
        for (i, x) in a.iter().enumerate() {
            for (j, y) in b.iter().enumerate() {
                out[i + j] += *x * *y;
            }
        }
        rem(&trim(out), m)
    }
    pub(crate) fn pow_mod(base: &[F], mut e: u64, m: &[F]) -> Vec<F> {
        let mut r = vec![F::ONE];
        let mut b = rem(base, m);
        while e > 0 {
            if e & 1 == 1 {
                r = mul_mod(&r, &b, m);
            }
            b = mul_mod(&b, &b, m);
            e >>= 1;
        }
        r
    }
    pub(crate) fn gcd(a: &[F], b: &[F]) -> Vec<F> {
        let (mut a, mut b) = (trim(a.to_vec()), trim(b.to_vec()));
        while !b.is_empty() {
            let r = rem(&a, &b);
            a = b;
            b = r;
        }
        if let Some(&l) = a.last() {
            let li = l.inverse();
            a.iter_mut().for_each(|x| *x *= li);
        }
        a
    }
    pub(crate) fn sub(a: &[F], b: &[F]) -> Vec<F> {
        let mut out = vec![F::ZERO; a.len().max(b.len())];
        for (i, x) in a.iter().enumerate() {
            out[i] += *x;
        }
        for (i, x) in b.iter().enumerate() {
            out[i] -= *x;
        }
        trim(out)
    }
    /// All roots in the field of a non-zero polynomial of small degree.
    pub(crate) fn roots(p: &[F], rng: &mut Rng) -> Vec<F> {
        let p = trim(p.to_vec());
        if p.len() <= 1 {
            return vec![];
        }
        // g = gcd(p, X^q - X): the product of (X - r) over the roots r.
        let x = vec![F::ZERO, F::ONE];
        let xq = pow_mod(&x, F::ORDER_U64, &p);
        let g = gcd(&p, &sub(&xq, &x));
        split(&g, rng)
    }
    fn split(g: &[F], rng: &mut Rng) -> Vec<F> {
        match g.len() {
            0 | 1 => vec![],
            2 => vec![-g[0] * g[1].inverse()],
            _ => {
                for _ in 0..64 {
                    let a = rng.field();
                    let h = pow_mod(&[a, F::ONE], (F::ORDER_U64 - 1) / 2, g);
                    let d = gcd(g, &sub(&h, &[F::ONE]));
                    if d.len() > 1 && d.len() < g.len() {
                        let other = div_exact(g, &d);
                        let mut r = split(&d, rng);
                        r.extend(split(&other, rng));
                        return r;
                    }
                }
                vec![]
            }
        }
    }
    fn div_exact(a: &[F], b: &[F]) -> Vec<F> {
        let mut a = a.to_vec();
        let mut q = vec![F::ZERO; a.len() - b.len() + 1];
        let lead = b.last().unwrap().inverse();
        for i in (0..q.len()).rev() {
            let c = a[i + b.len() - 1] * lead;
            q[i] = c;
            for (j, x) in b.iter().enumerate() {
                a[i + j] -= c * *x;
            }
        }
        trim(q)
    }
}

/// Degree bound used when reading a constraint as a polynomial in one changed cell. The
/// payment constraints have degree at most 4 in the trace cells (checked below).
const DEG: usize = 6;

/// Tries to find a value for cell b that, with cell a changed by `da`, makes every
/// constraint of the touched windows vanish again. Returns the change of b if one exists.
fn solve_pair(v: &Values, w: &Witness, t: &mut [F], a: (usize, usize), b: (usize, usize), da: F, rng: &mut Rng) -> Option<F> {
    let ia = a.0 * W + a.1;
    let ib = b.0 * W + b.1;
    let (oa, ob) = (t[ia], t[ib]);
    t[ia] = oa + da;
    let rows = [a.0, b.0];
    // Constraint values as functions of the change x of b, at x = 0..DEG.
    let mut samples: Vec<Vec<(usize, usize, F)>> = vec![];
    for x in 0..=DEG {
        t[ib] = ob + F::from_usize(x);
        let mut row = vec![];
        let mut ws: BTreeSet<usize> = BTreeSet::new();
        for &r in &rows {
            ws.insert((r + N - 1) % N);
            ws.insert(r % N);
        }
        for wdw in ws {
            for (c, val) in v.window(t, &w.public, wdw).into_iter().enumerate() {
                row.push((wdw, c, val));
            }
        }
        samples.push(row);
    }
    t[ib] = ob;
    let mut result = None;
    // Find a constraint that is a non-constant polynomial in x; its roots are the only
    // candidates.
    let n = samples[0].len();
    let mut cand: Option<Vec<F>> = None;
    for k in 0..n {
        let ys: Vec<F> = samples.iter().map(|s| s[k].2).collect();
        if ys.iter().all(|y| *y == F::ZERO) {
            continue;
        }
        let p = poly::interpolate(&ys);
        if p.len() <= 1 {
            // A non-zero constant: no change of b repairs this constraint.
            cand = Some(vec![]);
            break;
        }
        let rs = poly::roots(&p, rng);
        cand = Some(match cand {
            None => rs,
            Some(prev) => prev.into_iter().filter(|r| rs.contains(r)).collect(),
        });
        if cand.as_ref().unwrap().is_empty() {
            break;
        }
    }
    if let Some(rs) = cand {
        for x in rs {
            if x == F::ZERO {
                continue;
            }
            t[ib] = ob + x;
            if v.failing(t, &w.public, &rows).is_empty() {
                result = Some(x);
                break;
            }
        }
    }
    t[ia] = oa;
    t[ib] = ob;
    result
}

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_second_witness() {
    let v = Values::new();
    let mut rng = Rng::new(99);
    let (mut pairs, mut found_total, mut groups_total) = (0usize, 0usize, 0usize);
    let mut found_lines = vec![];
    for (name, w) in witnesses() {
        // Rows to search: every row in full mode; in quick mode one full slot of every kind
        // (rows of the first hash slots, the amount slots, the root and tag rows, padding).
        let rows: Vec<usize> = if full() {
            (0..N).filter(|&r| mine(r)).collect()
        } else {
            let mut rs: BTreeSet<usize> = BTreeSet::new();
            let mut seen: BTreeSet<String> = BTreeSet::new();
            for r in 0..N {
                let cls = row_class(r);
                let key = cls.split(".r").next().unwrap().replace(|c: char| c.is_ascii_digit(), "");
                if seen.insert(format!("{key}{}", r % 12)) {
                    rs.insert(r);
                }
            }
            rs.into_iter().collect()
        };
        let s = sweep(&v, &w, rows.iter().copied(), None, 11);
        let free: BTreeSet<(usize, usize)> = s.free.iter().flat_map(|(c, rs)| rs.iter().map(move |&r| (r, *c))).collect();
        // Two cells can only make up for each other if they break the same constraints on
        // the same windows; group them by that signature (for the random change).
        let mut t = w.trace.values.clone();
        let mut found = 0;
        for (_sig, cells) in s.signatures.iter() {
            let cells: Vec<&(usize, usize)> = cells.iter().filter(|c| !free.contains(c)).collect();
            if cells.len() < 2 {
                continue;
            }
            groups_total += 1;
            // Large groups (the twelve state cells of a hash row break the same twelve
            // constraints) are searched completely in full mode and sampled in quick mode.
            let limit = if full() { usize::MAX } else { 24 };
            let mut tried = 0;
            'outer: for i in 0..cells.len() {
                for j in 0..cells.len() {
                    if i == j {
                        continue;
                    }
                    if tried >= limit {
                        break 'outer;
                    }
                    tried += 1;
                    pairs += 1;
                    for da in [F::ONE, F::NEG_ONE, rng.nonzero_field()] {
                        if let Some(db) = solve_pair(&v, &w, &mut t, *cells[i], *cells[j], da, &mut rng) {
                            found += 1;
                            let l = format!(
                                "{name}: row {} ({}) col {} by {da} with row {} ({}) col {} by {db}",
                                cells[i].0,
                                row_class(cells[i].0),
                                cells[i].1,
                                cells[j].0,
                                row_class(cells[j].0),
                                cells[j].1
                            );
                            println!("KIT-MISSED second witness: {l}");
                            found_lines.push(l);
                            break;
                        }
                    }
                }
            }
        }
        println!("{name}: {} rows searched, {} signature groups, {found} second witnesses", rows.len(), s.signatures.len());
        found_total += found;
    }
    std::fs::write(out_dir().join("second-witnesses.txt"), found_lines.join("\n") + "\n").unwrap();
    count("second_witness_pairs", pairs);
    count("second_witness_found", found_total);
    println!(
        "KIT-RESULT {pairs} pairs of constrained cells tried in {groups_total} groups: {found_total} second witnesses (free cells excluded, see kit_trace_mutation)"
    );
    assert_eq!(found_total, 0, "two cells can be changed together without any constraint noticing");
}

/// Local uniqueness of the witness: for a block of consecutive rows, the derivative of every
/// constraint of the windows touching the block with respect to every cell of the block
/// (exact, by interpolation: the constraints have degree at most 3 in the cells). A non-zero
/// combination of changes of constrained cells that every derivative misses is a direction in
/// which the witness may move without any constraint noticing to first order; each one found
/// is then tried exactly. Returns (constrained cells, rank, directions, exact second witnesses).
pub(crate) fn jacobian_block(v: &Values, w: &Witness, start: usize, len: usize, free: &BTreeSet<(usize, usize)>, rng: &mut Rng) -> (usize, usize, usize, Vec<String>) {
    let mut t = w.trace.values.clone();
    let windows: Vec<usize> = (0..=len).map(|i| (start + N - 1 + i) % N).collect();
    let base: Vec<Vec<F>> = windows.iter().map(|&wd| v.window(&t, &w.public, wd)).collect();
    let ncons = base[0].len();
    let height = windows.len() * ncons;
    // Inverse Vandermonde matrix for the points 0..5: coefficients = vinv * values.
    let vinv: Vec<Vec<F>> = (0..6)
        .map(|i| {
            let mut e = vec![F::ZERO; 6];
            e[i] = F::ONE;
            let mut p = poly::interpolate(&e);
            p.resize(6, F::ZERO);
            p
        })
        .collect(); // vinv[i][j]: coefficient j of the basis polynomial of point i
    let mut cells = vec![];
    let mut cols: Vec<Vec<F>> = vec![];
    for r in start..start + len {
        let r = r % N;
        for c in 0..W {
            if free.contains(&(r, c)) {
                continue;
            }
            // the two windows that contain row r
            let mut col = vec![F::ZERO; height];
            let orig = t[r * W + c];
            for (wi, &wd) in windows.iter().enumerate() {
                if wd != (r + N - 1) % N && wd != r {
                    continue;
                }
                let mut ys: Vec<Vec<F>> = vec![base[wi].clone()];
                for d in 1..=5u64 {
                    t[r * W + c] = orig + F::from_u64(d);
                    ys.push(v.window(&t, &w.public, wd));
                }
                t[r * W + c] = orig;
                for k in 0..ncons {
                    let coef = |j: usize| -> F { (0..6).map(|i| ys[i][k] * vinv[i][j]).sum() };
                    assert!(coef(4) == F::ZERO && coef(5) == F::ZERO, "constraint {k} has degree above 3 in cell ({r}, {c})");
                    col[wi * ncons + k] = coef(1);
                }
            }
            cells.push((r, c));
            cols.push(col);
        }
    }
    // Column elimination that keeps track of combinations, to read off dependencies.
    let n = cols.len();
    let mut basis: Vec<(usize, Vec<F>, Vec<F>)> = vec![]; // (pivot, reduced column, combination)
    let mut directions = vec![];
    for i in 0..n {
        let mut col = cols[i].clone();
        let mut comb = vec![F::ZERO; n];
        comb[i] = F::ONE;
        for (p, bcol, bcomb) in &basis {
            let f = col[*p];
            if f != F::ZERO {
                for k in 0..height {
                    col[k] -= f * bcol[k];
                }
                for k in 0..n {
                    comb[k] -= f * bcomb[k];
                }
            }
        }
        match col.iter().position(|x| *x != F::ZERO) {
            Some(p) => {
                let inv = col[p].inverse();
                col.iter_mut().for_each(|x| *x *= inv);
                comb.iter_mut().for_each(|x| *x *= inv);
                basis.push((p, col, comb));
            }
            None => directions.push(comb),
        }
    }
    let rank = basis.len();
    let mut exact = vec![];
    for dir in &directions {
        let which: Vec<String> = cells.iter().enumerate().filter(|(k, _)| dir[*k] != F::ZERO).map(|(_, (r, c))| format!("({r},{c})")).collect();
        record("local-uniqueness.txt", &format!("  direction over cells {}", which.join(" ")));
        let tt = rng.nonzero_field();
        let mut t2 = w.trace.values.clone();
        let mut touched = vec![];
        for (k, &(r, c)) in cells.iter().enumerate() {
            if dir[k] != F::ZERO {
                t2[r * W + c] += tt * dir[k];
                touched.push(r);
            }
        }
        if v.failing(&t2, &w.public, &touched).is_empty() {
            let which: Vec<String> = cells.iter().enumerate().filter(|(k, _)| dir[*k] != F::ZERO).map(|(_, (r, c))| format!("({r},{c})")).collect();
            exact.push(which.join(" "));
        }
    }
    (n, rank, directions.len(), exact)
}

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_local_uniqueness() {
    let v = Values::new();
    let mut rng = Rng::new(123);
    let (mut blocks, mut dirs_total, mut exact_total, mut cells_total) = (0usize, 0usize, 0usize, 0usize);
    let mut lines = vec![];
    for (name, w) in witnesses() {
        let s = sweep(&v, &w, 0..N, None, 7);
        let free: BTreeSet<(usize, usize)> = s.free.iter().flat_map(|(c, rs)| rs.iter().map(move |&r| (r, *c))).collect();
        // Blocks of two rows at every row (full) or at every 9th row (quick), and in full
        // mode also every whole 12-row slot.
        let mut plan: Vec<(usize, usize)> = (0..N).step_by(if full() { 1 } else { 9 }).map(|r| (r, 2)).collect();
        if full() {
            plan.extend((0..N / 12).map(|k| (12 * k, 12)));
        }
        for (unit, (start, len)) in plan.into_iter().enumerate() {
            if !mine(unit) {
                continue;
            }
            let (n, rank, d, exact) = jacobian_block(&v, &w, start, len, &free, &mut rng);
            blocks += 1;
            cells_total += n;
            dirs_total += d;
            if d > 0 {
                record("local-uniqueness.txt", &format!("{name} rows {start}+{len}: {n} constrained cells, rank {rank}, {d} first-order directions, {} exact", exact.len()));
            }
            for e in exact {
                let l = format!("{name} rows {start}+{len}: cells {e} move together");
                println!("KIT-MISSED second witness: {l}");
                lines.push(l);
                exact_total += 1;
            }
        }
    }
    count("local_uniqueness_blocks", blocks);
    count("local_uniqueness_directions", dirs_total);
    count("local_uniqueness_second_witnesses", exact_total);
    println!(
        "KIT-RESULT {blocks} blocks of rows ({cells_total} constrained cells): {dirs_total} first-order free directions, {exact_total} exact second witnesses"
    );
    assert_eq!(exact_total, 0, "a combination of constrained cells moves without any constraint noticing");
}

// ------------------------------------------------------------------------------------------
// Constraint removal
// ------------------------------------------------------------------------------------------

/// The constraints whose removal the cell mutation would show (some single change is
/// noticed by that constraint alone), and those it would not.
#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_constraint_removal() {
    let v = Values::new();
    let probe = witness(&Scenario::two_inputs(Profile::A8, *b"VEYMAIN1"), Tamper::None);
    let ncons = {
        let wk = Weakened::counting();
        let c = Checker::new(wk);
        let _ = c.window(&probe.trace.values, &probe.public, 0);
        c.air.counted()
    };
    // Same numbering through the counting wrapper and through the debug builder.
    assert_eq!(v.window(&probe.trace.values, &probe.public, 0).len(), ncons);
    let mut sole: HashMap<usize, usize> = HashMap::new();
    let mut any: HashMap<usize, usize> = HashMap::new();
    for (_, w) in witnesses() {
        let s = sweep(&v, &w, 0..N, None, 7);
        for (k, n) in s.sole {
            *sole.entry(k).or_default() += n;
        }
        for (k, n) in s.any {
            *any.entry(k).or_default() += n;
        }
    }
    let mut shown = vec![];
    let mut redundant = vec![];
    let mut never = vec![];
    for k in 0..ncons {
        match (sole.get(&k).copied().unwrap_or(0), any.get(&k).copied().unwrap_or(0)) {
            (s, _) if s > 0 => shown.push(k),
            (0, a) if a > 0 => redundant.push(k),
            _ => never.push(k),
        }
    }
    let mut lines = vec![format!("# {ncons} constraints per row")];
    for k in &redundant {
        lines.push(format!("constraint {k}: noticed {} single changes, always together with another constraint", any[k]));
    }
    for k in &never {
        lines.push(format!("constraint {k}: noticed no single change of these witnesses"));
    }
    std::fs::write(out_dir().join("constraint-removal.txt"), lines.join("\n") + "\n").unwrap();
    println!(
        "{ncons} constraints: removal of {} would show as a missed mutation; {} only ever fail together with another; {} fail on no single change",
        shown.len(),
        redundant.len(),
        never.len()
    );

    // The control: real variants with one constraint removed. For each, the cell mutation
    // with the variant must report cells that the reviewed list does not have, and for the
    // first, a payment that the variant accepts and the real verifier refuses is proven.
    let baseline = read_baseline();
    let controls: Vec<usize> = if full() { shown.clone() } else { shown.iter().copied().step_by(shown.len().div_ceil(8).max(1)).collect() };
    let mut caught_controls = 0;
    for &k in &controls {
        let mut new_lines = 0;
        for (name, w) in witnesses() {
            let s = sweep(&v, &w, 0..N, Some(k), 7);
            new_lines += class_lines(name, &s).difference(&baseline).count();
        }
        if new_lines > 0 {
            caught_controls += 1;
        } else {
            println!("KIT-MISSED removing constraint {k} is not shown by the cell mutation");
        }
        record("constraint-removal-controls.txt", &format!("constraint {k}: {new_lines} new free or partly noticed cell lines"));
    }
    count("constraints", ncons);
    count("constraint_removal_shown", shown.len());
    count("constraint_removal_controls", controls.len());
    count("constraint_removal_controls_caught", caught_controls);

    // Removals that the forgery suite shows: a forged witness that breaks exactly one
    // constraint is accepted by the variant without that constraint. The first such case is
    // made into a real proof: the variant's own verifier accepts it, the real one refuses it.
    let mut by_forgery: BTreeMap<usize, Vec<&'static str>> = BTreeMap::new();
    let mut demo: Option<(&'static str, Witness, usize)> = None;
    for case in super::forgery::cases() {
        let w = witness(&(case.scenario)(Profile::A8), case.tamper);
        let fails = super::forgery::all_failures(&w.trace.values, &w.public);
        if fails.len() == 1 {
            let k = *fails.iter().next().unwrap();
            by_forgery.entry(k).or_default().push(case.id);
            if demo.is_none() {
                demo = Some((case.id, w, k));
            }
        }
    }
    for (k, ids) in &by_forgery {
        record("constraint-removal.txt", &format!("constraint {k}: its removal lets forgery {ids:?} through"));
    }
    let forged = if let Some((id, w, k)) = demo {
        let weak = Weakened::without(k);
        assert!(Checker::new(Weakened::without(k)).first_failure(&w.trace.values, &w.public).is_none());
        let raw = prove_unchecked(Profile::A8, &weak, w.trace.clone(), &w.public).expect("variant proves");
        let frame = frame_of(&w, &raw);
        let proof = decode_frame(&frame);
        let (config, _) = configured(&Pay::new(), Profile::A8);
        let variant_accepts = p3_uni_stark::verify(&config, &weak, &proof, &w.public).is_ok();
        let real = verify_frame(Profile::A8, b"VEYMAIN1", &frame);
        corpus_case("forgery", &format!("removed-constraint-{k}-{id}"), Profile::A8, b"VEYMAIN1", &frame);
        println!("{id} with constraint {k} removed: the variant's verifier accepts: {variant_accepts}; the real verifier: {real:?}");
        assert!(variant_accepts, "the variant should accept its own forgery");
        assert!(real.is_err(), "the real verifier accepted {id}");
        format!("{id} proven under the variant without constraint {k}: accepted by the variant, refused by the real verifier")
    } else {
        "no forgery breaks a single constraint".to_string()
    };
    let detected: BTreeSet<usize> = shown.iter().copied().chain(by_forgery.keys().copied()).collect();
    count("constraint_removal_shown_by_forgery", by_forgery.len());
    count("constraint_removal_detected", detected.len());
    println!(
        "KIT-RESULT {ncons} constraints; removing one is shown for {} of them ({} by a missed cell change, {} by a forgery getting through); {caught_controls}/{} variants built and caught; {forged}",
        detected.len(),
        shown.len(),
        by_forgery.len(),
        controls.len()
    );
    assert_eq!(caught_controls, controls.len());
}

// ------------------------------------------------------------------------------------------
// Changed witnesses as real proofs
// ------------------------------------------------------------------------------------------

#[test]
#[ignore = "soundness kit; run by contrib/pq-soundness/run-all.sh"]
fn kit_mutated_proofs() {
    assert!(!cfg!(debug_assertions), "run in release: a debug build checks the constraints before proving");
    let v = Values::new();
    let mut rng = Rng::new(5);
    let (mut rejected, mut accepted_bad, mut free_ok, mut free_bad, mut unit) = (0, 0, 0, 0, 0usize);
    // Cells to change. Quick: six columns of A8, one constrained cell each, and one free cell.
    // Full: A8, every column, one cell of each kind of row (hash, amount, padding), free and
    // constrained; A9 (four times slower to prove), one constrained cell of every column.
    let profiles: &[Profile] = if full() { &[Profile::A8, Profile::A9] } else { &[Profile::A8] };
    let mut jobs: Vec<(Profile, usize, usize, F, bool)> = vec![];
    let mut wits = vec![];
    for &profile in profiles {
        let w = witness(&Scenario::two_inputs(profile, *b"VEYMAIN1"), Tamper::None);
        let s = sweep(&v, &w, 0..N, None, 7);
        let free: BTreeSet<(usize, usize)> = s.free.iter().flat_map(|(c, rs)| rs.iter().map(move |&r| (r, *c))).collect();
        let mut picks: Vec<(usize, usize)> = vec![];
        if full() {
            for c in 0..W {
                let mut seen: BTreeSet<String> = BTreeSet::new();
                for r in 0..N {
                    let kind = row_class(r).split('.').next().unwrap().replace(|ch: char| ch.is_ascii_digit(), "");
                    let is_free = free.contains(&(r, c));
                    if profile == Profile::A9 && (is_free || !seen.is_empty()) {
                        continue;
                    }
                    if seen.insert(format!("{kind}{is_free}")) {
                        picks.push((r, c));
                    }
                }
            }
        } else {
            let cols = [0usize, 4, 12, 24, 28, 33];
            picks = cols
                .iter()
                .enumerate()
                .filter_map(|(i, &c)| (0..N).map(|r| (r + 60 * i + 7) % N).find(|&r| !free.contains(&(r, c))).map(|r| (r, c)))
                .collect();
            picks.extend(free.iter().next().copied());
        }
        for (r, c) in picks {
            unit += 1;
            if mine(unit) {
                jobs.push((profile, r, c, rng.nonzero_field(), free.contains(&(r, c))));
            }
        }
        wits.push((profile, w));
    }
    let results = super::forgery::par_map(&jobs, |&(profile, r, c, d, _)| {
        let w = &wits.iter().find(|x| x.0 == profile).unwrap().1;
        let mut t = w.trace.clone();
        t.values[r * W + c] += d;
        prove_unchecked(profile, &Pay::new(), t, &w.public).map(|raw| {
            let frame = frame_of(w, &raw);
            (verify_frame(profile, b"VEYMAIN1", &frame), frame)
        })
    });
    for (&(profile, r, c, _, is_free), res) in jobs.iter().zip(results) {
        let Some((res, frame)) = res else {
            // The prover refused: the change cannot even be made into a proof.
            rejected += 1;
            record("mutated-proofs.txt", &format!("{profile:?} row {r} ({}) col {c} free={is_free} -> prover refused", row_class(r)));
            continue;
        };
        match (is_free, res.is_ok()) {
            (false, false) => rejected += 1,
            (false, true) => {
                accepted_bad += 1;
                println!("KIT-MISSED changed witness row {r} ({}) col {c} gives an accepted proof", row_class(r));
            }
            (true, true) => free_ok += 1,
            (true, false) => {
                free_bad += 1;
                println!("note: free cell row {r} col {c} changed, proof refused ({res:?})");
            }
        }
        if !is_free {
            corpus_case("mutated-witness", &format!("{}-r{r}-c{c}", profile as u8), profile, b"VEYMAIN1", &frame);
        }
        record("mutated-proofs.txt", &format!("{profile:?} row {r} ({}) col {c} free={is_free} -> {res:?}", row_class(r)));
    }
    count("mutated_proofs_rejected", rejected);
    count("mutated_proofs_accepted", accepted_bad);
    count("free_cell_proofs_accepted", free_ok);
    println!(
        "KIT-RESULT {} changed witnesses proven: {rejected} refused, {accepted_bad} accepted; {free_ok} changes of free cells give valid proofs of the same statement as expected, {free_bad} do not",
        rejected + accepted_bad + free_ok + free_bad
    );
    assert_eq!(accepted_bad, 0);
}

