# XMRig and RandomX v2 (`rx/2`) on this testnet: use fast mode, or the patched XMRig for light mode

From hard fork v17 (testnet height 120) blocks use RandomX v2 (`rx/2`).

- **XMRig 6.26.0 in fast mode** (2 GB dataset, the default when it can allocate it) computes `rx/2` exactly like the node.
- **XMRig 6.26.0 in light mode** (`--randomx-mode=light`, or the automatic fallback when the dataset cannot be allocated) computes **wrong** `rx/2` hashes. `rx/0` is unaffected. Every share from v17 is then rejected ("Invalid share") and the pool drops the miner.
- Cause: XMRig's x86 JIT always emitted the RandomX v1 `sshash_init` block in light mode. RandomX v2 mixes the read registers into `ma` before the swap; XMRig's fast mode and its ARM64/RISC-V JITs already did this.
- Fix: `0001-RandomX-x86-JIT-apply-the-RandomX-v2-prefetch-tweak-.patch` (in this folder; apply to XMRig 6.26.0 with `git am`). With it, 20 of 20 light-mode `rx/2` hashes equal the node's (`contrib/veylorah/xmrig-rx2-light/evidence/compare-20.txt` in the source tree). The patch has not been reviewed or accepted by the XMRig project.

Rule for testers: mine `rx/2` with XMRig in **fast mode**, or with the **patched** XMRig if you need light mode. The built-in miner (`--start-mining`) is always correct.
