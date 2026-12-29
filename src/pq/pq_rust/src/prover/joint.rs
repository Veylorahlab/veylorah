// Copyright (c) 2026, The Veylorah Project
//
//! The complete layout adapter of VEY Lab 06 R5 (src/joint.rs), prover half included, for
//! the wallet. The node's verifier does not use this type: it uses the verifier-only
//! adapter in src/joint.rs, whose `verify` is the same code. Everything below the imports
//! is the lab's text.
//!
//! The quotient and randomizing polynomial are committed at the same transcript boundary
//! and share one root. The trace remains in its own earlier commitment. No other AIR is
//! supported.
use crate::*;
use p3_field::Field;
use p3_matrix::dense::RowMajorMatrix;
use rand::rngs::StdRng;
use p3_commit::{CommitmentOpening, OpenedValues, OpeningRequest, Pcs, UnivariateStarkPcs};
use p3_dft::TwoAdicSubgroupDft;
use p3_matrix::{Matrix, bitrev::BitReversibleMatrix};
use std::sync::Mutex;
type D = <P as Pcs<E, C>>::Domain;
type Root = <P as Pcs<E, C>>::Commitment;
type Data = <P as Pcs<E, C>>::ProverData;
type Row = RowMajorMatrix<F>;
type Claim = CommitmentOpening<E, Root, D>;
const EXT: usize = 3;
const CHUNKS: usize = 8;
const EXTRA: usize = 4;
const SHARED: usize = EXT * (CHUNKS + 1);
const HEIGHT: usize = (N * 2) << LOG_BLOWUP;
pub struct Joint {
    base: P,
    // A handle for the second logical reference. Never cache witness data.
    pending: Mutex<Option<Root>>,
}
impl Clone for Joint {
    fn clone(&self) -> Self {
        Self::new(self.base.clone())
    }
}
impl Joint {
    pub fn new(base: P) -> Self {
        Self {
            base,
            pending: Mutex::new(None),
        }
    }
}
pub enum Store {
    Trace(Data),
    Shared(Data),
    Alias,
}
type Req<'a> = OpeningRequest<'a, Store, E>;

impl Pcs<E, C> for Joint {
    type Domain = D;
    type Commitment = Root;
    type ProverData = Store;
    type Proof = <P as Pcs<E, C>>::Proof;
    type Error = &'static str;
    type ProverError = <P as Pcs<E, C>>::ProverError;
    fn natural_domain_for_degree(&self, n: usize) -> D {
        <P as Pcs<E, C>>::natural_domain_for_degree(&self.base, n)
    }
    fn commit(
        &self,
        e: impl IntoIterator<Item = (D, Row)>,
    ) -> Result<(Root, Store), Self::ProverError> {
        let t: Vec<_> = e.into_iter().collect();
        assert_eq!(t.len(), 1);
        assert_eq!(
            (t[0].0.size(), t[0].1.height(), t[0].1.width()),
            (2 * N, N, W)
        );
        let (root, d) = <P as Pcs<E, C>>::commit(&self.base, t)?;
        Ok((root, Store::Trace(d)))
    }
    fn open(
        &self,
        rounds: Vec<Req<'_>>,
        c: &mut C,
    ) -> Result<(OpenedValues<E>, Self::Proof), Self::ProverError> {
        let [r, t, q]: [Req<'_>; 3] = rounds.try_into().ok().expect("opening layout");
        let (Store::Alias, Store::Trace(td), Store::Shared(qd)) =
            (r.prover_data, t.prover_data, q.prover_data)
        else {
            panic!("role mismatch")
        };
        let z = r.points[0][0];
        assert_eq!(r.points, vec![vec![z]]);
        assert_eq!(q.points, vec![vec![z]; CHUNKS]);
        assert!(t.points.len() == 1 && t.points[0].len() == 2 && t.points[0][0] == z);
        let (open, proof) = <P as Pcs<E, C>>::open(
            &self.base,
            vec![(qd, r.points).into(), (td, t.points).into()],
            c,
        )?;
        let [shared, trace]: [_; 2] = open.try_into().unwrap();
        assert_eq!(
            (shared.len(), shared[0].len(), shared[0][0].len()),
            (1, 1, SHARED)
        );
        let mut cols = shared[0][0].chunks_exact(EXT);
        let rand = vec![vec![cols.next().unwrap().to_vec()]];
        let chunks = cols.map(|part| vec![part.to_vec()]).collect();
        Ok((vec![rand, trace, chunks], proof))
    }
    fn verify(&self, claims: Vec<Claim>, p: &Self::Proof, c: &mut C) -> Result<(), Self::Error> {
        let [mut r, t, q]: [Claim; 3] = claims.try_into().map_err(|_| "role count")?;
        if r.commitment != q.commitment
            || r.matrices.len() != 1
            || t.matrices.len() != 1
            || q.matrices.len() != CHUNKS
        {
            return Err("joint reference or layout");
        }
        let m = &mut r.matrices[0];
        let trace = &t.matrices[0];
        if m.domain.size() != N * 2
            || trace.domain.size() != N * 2
            || m.points.len() != 1
            || m.points[0].values.len() != EXT
            || trace.points.len() != 2
            || trace.points.iter().any(|x| x.values.len() != W)
            || trace.points[0].point != m.points[0].point
        {
            return Err("opening dimensions");
        }
        for sub in q.matrices {
            if sub.domain.size() != N * 2
                || sub.points.len() != 1
                || sub.points[0].point != m.points[0].point
                || sub.points[0].values.len() != EXT
            {
                return Err("chunk claim");
            }
            m.points[0].values.extend_from_slice(&sub.points[0].values);
        }
        <P as Pcs<E, C>>::verify(&self.base, vec![r, t], p, c).map_err(|_| "hiding proof")
    }
}
impl UnivariateStarkPcs<E, C> for Joint {
    const ZK: bool = true;
    type EvaluationsOnDomain<'a> = <P as UnivariateStarkPcs<E, C>>::EvaluationsOnDomain<'a>;
    fn log_max_trace_height(&self) -> usize {
        <P as UnivariateStarkPcs<E, C>>::log_max_trace_height(&self.base)
    }
    fn log_min_trace_height(&self) -> usize {
        <P as UnivariateStarkPcs<E, C>>::log_min_trace_height(&self.base)
    }
    fn get_quotient_ldes(
        &self,
        ev: impl IntoIterator<Item = (D, Row)>,
        k: usize,
    ) -> Result<Vec<Row>, Self::ProverError> {
        assert_eq!(k, CHUNKS);
        // Plonky3 performs the original randomization of each quotient chunk.
        let chunks = <P as UnivariateStarkPcs<E, C>>::get_quotient_ldes(&self.base, ev, k)?;
        assert!(
            chunks.len() == CHUNKS
                && chunks
                    .iter()
                    .all(|m| m.width() == EXT + EXTRA && m.height() == HEIGHT)
        );
        // The new matrix has one complete independent set of four hiding
        // codewords. Draw it alongside the STARK's three randomizer columns
        // on the full extended trace domain. The LDE domain is generator * H,
        // with bit-reversed row ordering, as in TwoAdicFriPcs.
        let mut rng: StdRng = rand::make_rng();
        let rand = Row::rand(&mut rng, N * 2, EXT + EXTRA);
        let ext = Radix2DitParallel::<F>::default()
            .coset_lde_batch(rand, LOG_BLOWUP, F::GENERATOR)
            .bit_reverse_rows()
            .to_row_major_matrix();
        let mut data = Vec::with_capacity(HEIGHT * (SHARED + EXTRA));
        for i in 0..HEIGHT {
            let start = i * (EXT + EXTRA);
            let r = &ext.values[start..start + EXT + EXTRA];
            data.extend_from_slice(&r[..EXT]);
            for chunk in &chunks {
                // All three masked coordinates are retained. Per-matrix auxiliary
                // columns are supplied once for the resulting physical matrix.
                data.extend_from_slice(&chunk.values[start..start + EXT]);
            }
            data.extend_from_slice(&r[EXT..]);
        }
        Ok(vec![Row::new(data, SHARED + EXTRA)])
    }
    fn commit_ldes(&self, v: Vec<Row>) -> Result<(Root, Store), Self::ProverError> {
        assert!(v.len() == 1 && v[0].width() == SHARED + EXTRA && v[0].height() == HEIGHT);
        let (root, d) = <P as UnivariateStarkPcs<E, C>>::commit_ldes(&self.base, v)?;
        let mut pending = self.pending.lock().unwrap();
        assert!(pending.is_none(), "one proof per context");
        *pending = Some(root.clone());
        Ok((root, Store::Shared(d)))
    }
    fn get_opt_randomization_poly_commitment(
        &self,
        domains: impl IntoIterator<Item = D>,
    ) -> Result<Option<(Root, Store)>, Self::ProverError> {
        let ds: Vec<_> = domains.into_iter().collect();
        assert!(ds.len() == 1 && ds[0].size() == N * 2 && ds[0].shift() == F::ONE);
        let root = self
            .pending
            .lock()
            .unwrap()
            .take()
            .expect("missing joint root");
        Ok(Some((root, Store::Alias)))
    }
    fn get_evaluations_on_domain<'a>(
        &self,
        d: &'a Store,
        i: usize,
        domain: D,
    ) -> Self::EvaluationsOnDomain<'a> {
        let Store::Trace(t) = d else {
            panic!("expected trace")
        };
        <P as UnivariateStarkPcs<E, C>>::get_evaluations_on_domain(&self.base, t, i, domain)
    }
    fn open_with_preprocessing(
        &self,
        r: Vec<Req<'_>>,
        c: &mut C,
        index: Option<usize>,
    ) -> Result<(OpenedValues<E>, Self::Proof), Self::ProverError> {
        assert!(index.is_none());
        self.open(r, c)
    }
    fn verify_with_preprocessing(
        &self,
        r: Vec<Claim>,
        p: &Self::Proof,
        c: &mut C,
        index: Option<usize>,
    ) -> Result<(), Self::Error> {
        if index.is_some() {
            return Err("preprocessing disabled");
        }
        self.verify(r, p, c)
    }
    fn build_periodic_lde_table(
        &self,
        cols: &[Vec<F>],
        t: D,
        q: D,
    ) -> p3_commit::PeriodicLdeTable<F> {
        <P as UnivariateStarkPcs<E, C>>::build_periodic_lde_table(&self.base, cols, t, q)
    }
}
