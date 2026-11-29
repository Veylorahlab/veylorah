#!/usr/bin/env python3
"""Veylorah rebrand: rename Monero names to Veylorah in a scripted, reviewable way.

usage:
  rebrand.py report [--root DIR] [--list F] count every remaining occurrence by class
  rebrand.py apply --owner-approved [--root DIR]
                                            FULL rename of internal identifiers, log-category macros,
                                            namespaces (Monero:: wallet API), CMake names, comments, tests,
                                            utilities and paths. Owner-approved on 25 Nov 2026 and run on
                                            privacy-merge after the multisig and wallet-inputs merges.

The rules are deterministic and idempotent, so another branch (for example `multisig`) can run the
same script before merging instead of resolving thousands of textual conflicts by hand.

Mapping (case kept): bitmonero -> veylorah, monero -> veylorah, Monero -> Veylorah, MONERO -> VEYLORAH
(so monerod -> veylorahd, MONERO_DEFAULT_LOG_CATEGORY -> VEYLORAH_DEFAULT_LOG_CATEGORY, Monero:: -> Veylorah::).

Nothing inside a protected span is changed. Exception classes:
  A  copyright / licence notice (BSD-3 requires them to stay)
  B  external third-party name we do not own (crate, submodule API, device protocol, URL, domain, citation,
     upstream provenance)
  C  consensus / cryptographic byte string (domain separator, transcript label, hash-to-point seed,
     Blake2b personalisation, mnemonic word list); changing it changes consensus, proofs or seeds
  D  compatibility with data written by live v0.18 wallets (file magics, cache magic) and the explicit
     one-release legacy fallbacks (lines marked VEYLORAH-COMPAT)
  E  recorded evidence (historical program output; rewriting it would falsify it) and this tool's own
     rule list. The reports (FCMP-REPORT.md, VEYLORAH-FCMP-STATUS.md, MULTISIG-STATUS.md) are classified
     span by span like any other file.
  I  not protected: `apply` renames it. After the full rename `report` must show I = 0.
"""
import os, re, subprocess, sys

# ---- whole files that are never rewritten (path regex, class, reason) ----
FILE_RULES = [
    (r"^LICENSE$", "A", "licence text"),
    (r"(^|/)Cargo\.lock$", "B", "pinned dependency lock (crate names and hashes)"),
    (r"^src/device_trezor/trezor/protob/", "B", "Trezor firmware protocol definitions"),
    (r"^utils/gpg_keys/", "B", "third-party release-signing keys, named after their owners"),
    (r"^contrib/depends/patches/", "B", "patches against third-party packages"),
    (r"^external/(supercop|monero-oxide[\w.-]*|randomx|gtest|mx25519|rapidjson)/", "B", "third-party submodule / vendored crate (incl. the pinned external/monero-oxide-veylorah)"),
    (r"(^|/)evidence/", "E", "recorded test output"),
    (r"^docs/veylorah/DECISION-FULL-REWARD-ZONE-V17\.md$", "B", "compares with the upstream Monero project's parameters and cites its documents"),
    (r"^contrib/veylorah/rebrand/", "E", "this tool and its rule list"),
]

# ---- protected spans (regex, class, reason); optional path scope ----
SPAN_RULES = [
    # A
    (r"(?i)^.*copyright.*$", "A", "copyright line", None),
    (r"Veylorah is derived from the Monero source code", "A", "licence attribution", None),
    (r"(?i)created by monero contributor|monero research labs?|current maintainer(?:/user)? in monero\.cc project",
     "A", "authorship / credit notice", None),
    # C  -- consensus / crypto byte strings: must stay byte-identical
    (r"Monero Generator T|Monero FCMP\+\+ Generator [UV]", "C", "FCMP++ generator hash-to-point seed", None),
    (r'personal="Monero"', "C", "Blake2b personalisation used by hash-to-point", None),
    (r'CARROT_PERSONAL_STRING\[\] = "Monero"', "C", "Carrot Blake2b personalisation", None),
    (r"MoneroMessageSignature", "C", "message-signing hash domain (signatures from live wallets must verify)", None),
    (r'^\s*"monero",\s*$', "C", "Esperanto seed word list entry", r"^src/mnemonics/esperanto\.h$"),
    # D  -- compatibility with live v0.18 wallet data, and one-release legacy fallbacks
    (r"^.*VEYLORAH-COMPAT.*$", "D", "explicit legacy fallback (one release)", None),
    (r'"Monero (?:output export|key image export|unsigned tx set|signed tx set|multisig unsigned tx set|multisig export)',
     "D", "wallet file magic shared with v0.18 wallets", None),
    (r"MoneroAsciiDataV1", "D", "wallet ASCII export magic shared with v0.18 wallets", None),
    (r"monero wallet cache", "D", "wallet cache magic shared with v0.18 wallets", None),
    # B  -- external names
    (r"(?:https?|git|ftp)://[^\s)\"'<>\]`]*", "B", "URL of an external resource", None),
    (r"[\w.+-]+@[\w-]*monero[\w.-]*", "B", "external e-mail / OpenAlias name", None),
    (r"\b[\w.-]*monero[\w-]*\.(?:org|net|com|io|se|fr|de|co|ch|li|ae)\b", "B", "third-party DNS name", None),
    (r"#monero[\w-]*", "B", "external IRC channel", None),
    (r"\bmonero[-_](?:oxide(?:-veylorah)?|fcmp[-_]plus[-_]plus(?:[-_]generators)?|ed25519|io|primitives|generators)(?![\w-])",
     "B", "external Rust crate (monero-oxide, pinned; vendored as external/monero-oxide-veylorah)", None),
    (r"\bmoneromooo(?:-monero)?\b|\bmoneroexamples\b", "B", "a person's / third party's handle", None),
    (r"\b(?:My|Open)Monero\b|\bmonero-(?:gui|java|lws|pool)\b|[Mm]oneropedia|\bMonero-announce\b|monerolink\.pdf",
     "B", "third-party product, project, binary, list or document", None),
    (r"\bmonero-[\w.-]*v0\.1\d[\w.-]*\.(?:tar\.bz2|zip|dmg|exe)\b", "B", "upstream release file name", None),
    (r"\b[\w-]*monero[\w-]*\.(?:i2p|onion)\b|\b[\w-]*\.monero[\w-]*\.i2p\b", "B", "external hidden-service address", None),
    (r"\bCapability_Monero\b", "B", "Trezor protocol capability name", None),
    (r"\bmonero_crypto_\w*|\bmonero-crypto(?:-intree)?\b|\bMONERO_CRYPTO_\w+|monero/crypto(?:\.h|/[\w.-]+)?",
     "B", "supercop submodule API (functions, symbols, target, include path)", None),
    (r"\b(?:Debug)?Monero[A-Z]\w*|messages(?:::|-|\.)monero\b|\b(?:set_)?monero_version\b",
     "B", "Trezor protocol message / field name", r"^(src/device_trezor/|tests/trezor/|cmake/CheckTrezor\.cmake$)"),
    (r"does not support Monero", "B", "Trezor firmware coin-app name", r"^src/device_trezor/"),
    (r"Monero (?:Ledger )?[Aa]pp\b", "B", "Ledger device application name", None),
    (r"Monero is more than just a technology|\"Monero is more t\"", "B", "quoted example whose bytes are shown as a hex dump", r"^docs/PORTABLE_STORAGE\.md$"),
    (r"\bMoneroPulse\b", "B", "name of the upstream DNS service", None),
    (r"Exploring the Monero Peer-to-Peer Network|Monero-Documents|MoneroScaling\d+|Monero Research Lab",
     "B", "citation of an external document", None),
    (r"(?:upstream|Upstream) Monero|Monero(?:'s)? (?:final|beta)\b|Monero \\?`?v0\.\d+[\w.\-]*`?",
     "B", "upstream provenance (names the project this code derives from)", None),
]
SPAN_RULES = [(re.compile(rx, re.M), c, why, re.compile(sc) if sc else None) for rx, c, why, sc in SPAN_RULES]
FILE_RULES = [(re.compile(rx), c, why) for rx, c, why in FILE_RULES]
WORD = re.compile(r"(?i)bitmonero|monero")

def mapped(m):
    w = m.group(0)
    if w.isupper(): return "VEYLORAH"
    if w[0].isupper() or w.startswith("bitM"): return "Veylorah"
    return "veylorah"

def file_rule(path):
    for rx, c, why in FILE_RULES:
        if rx.search(path): return c, why
    return None

def protected_spans(path, text):
    spans = []
    for rx, c, why, scope in SPAN_RULES:
        if scope and not scope.search(path): continue
        for m in rx.finditer(text):
            if WORD.search(m.group(0)): spans.append((m.start(), m.end(), c, why))
    return spans

def classify(path, text):
    """yield (offset, word, class, reason) for each Monero occurrence; class None = unprotected"""
    fr = file_rule(path)
    spans = protected_spans(path, text) if not fr else []
    spans.sort()
    import bisect
    keys = [s for s, _, _, _ in spans]
    for m in WORD.finditer(text):
        if fr: yield m.start(), m.group(0), fr[0], fr[1]; continue
        hit = None
        # spans starting at or before the match; protected spans are short, so scan back a little
        j = bisect.bisect_right(keys, m.start()) - 1
        best = None
        for s, e, c, why in spans[max(0, j - 64):j + 1]:
            if s <= m.start() and m.end() <= e and (best is None or "ACDEB".index(c) < "ACDEB".index(best[0])):
                best = (c, why)
        hit = best
        yield m.start(), m.group(0), (hit[0] if hit else None), (hit[1] if hit else "")

def rewrite(path, text):
    out, last = [], 0
    for off, word, c, _ in classify(path, text):
        if c is None:
            out.append(text[last:off]); out.append(mapped(WORD.match(text, off))); last = off + len(word)
    out.append(text[last:]); return "".join(out)

def tracked(root):
    out = subprocess.run(["git", "-C", root, "ls-files", "-z"], capture_output=True, check=True).stdout
    return [p for p in out.decode().split("\0") if p and os.path.isfile(os.path.join(root, p))]

def read_text(root, p):
    b = open(os.path.join(root, p), "rb").read()
    if b"\0" in b: return None
    try: return b.decode("utf-8")
    except UnicodeDecodeError: return None

def new_path(p):
    if file_rule(p): return p
    return WORD.sub(mapped, p)

def apply(root):
    changed = 0
    for p in tracked(root):
        t = read_text(root, p)
        if t is None or not WORD.search(t): continue
        n = rewrite(p, t)
        if n != t:
            with open(os.path.join(root, p), "w", encoding="utf-8", newline="") as f: f.write(n)
            changed += 1
    moved = 0
    for p in tracked(root):
        q = new_path(p)
        if q != p:
            os.makedirs(os.path.dirname(os.path.join(root, q)) or root, exist_ok=True)
            subprocess.run(["git", "-C", root, "mv", p, q], check=True); moved += 1
            print(f"git mv {p} -> {q}")
    print(f"rewrote {changed} files, renamed {moved} paths")

def report(root, listfile):
    counts, rows = {}, []
    for p in tracked(root):
        if WORD.search(p):
            fr = file_rule(p); c = fr[0] if fr else None
            counts[c] = counts.get(c, 0) + 1
            rows.append(f"{c or 'I'}\t{p}\t(path)\t{fr[1] if fr else ''}")
        t = read_text(root, p)
        if t is None or not WORD.search(t): continue
        lines = t.split("\n"); starts = [0]
        for ln in lines[:-1]: starts.append(starts[-1] + len(ln) + 1)
        import bisect
        for off, word, c, why in classify(p, t):
            counts[c] = counts.get(c, 0) + 1
            i = bisect.bisect_right(starts, off) - 1
            lit = c is None and p.startswith(("src/", "contrib/epee/")) and re.search(r'"[^"]*' + re.escape(word) + r'[^"]*"', lines[i])
            rows.append(f"{c or ('I-literal' if lit else 'I')}\t{p}:{i + 1}\t{why}\t{lines[i].strip()[:160]}")
            if lit: counts['I-literal'] = counts.get('I-literal', 0) + 1
    if listfile:
        open(listfile, "w").write("\n".join(sorted(rows)) + "\n")
    total = sum(counts.values())
    print(f"remaining occurrences of monero/Monero/MONERO (case-insensitive, incl. paths): {total}")
    for c in ("A", "B", "C", "D", "E", None):
        print(f"  {c or 'I (not renamed)'}: {counts.get(c, 0)}")
    print(f"    of which inside string literals in src/ or epee: {counts.get('I-literal', 0)}")
    return 0

if __name__ == "__main__":
    args = sys.argv[1:]
    root = os.getcwd(); listfile = None
    if "--root" in args: root = args[args.index("--root") + 1]
    if "--list" in args: listfile = args[args.index("--list") + 1]
    if not args or args[0] not in ("apply", "report"): print(__doc__); sys.exit(2)
    if args[0] == "apply" and "--owner-approved" not in args:
        print("refused: the full internal rename needs the owner's approval (--owner-approved)"); sys.exit(2)
    sys.exit(apply(root) if args[0] == "apply" else report(root, listfile))
