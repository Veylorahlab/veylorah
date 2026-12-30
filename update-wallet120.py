#!/usr/bin/env python3
"""Veylorah website: wallet downloads to VEY Wallet 1.2.0 and the node link to v0.20.0.0.

Check only (changes nothing):  sudo python3 update-wallet120.py --check
Apply:                          sudo python3 update-wallet120.py

Nothing is written unless every change fits. A backup (.before-wallet120) is kept, and the undo command printed.
"""
import os, re, shutil, sys

ROOT = os.environ.get("VEY_WEBROOT", "/home/administrator/veylorah/Veylorah-Mainnet-Candidate/website")
CHECK = "--check" in sys.argv
PAGE = "index.html"
D = "https://github.com/Veylorahlab/vey-wallet-desktop/releases/"
EDITS = [
    (D + "download/v1.1.0/VEY-Wallet-1.1.0-windows-x64.msi", D + "download/v1.2.0/VEY-Wallet-1.2.0-windows-x64.msi"),
    (D + "download/v1.1.0/VEY-Wallet-1.1.0-macos-arm64.dmg", D + "download/v1.2.0/VEY-Wallet-1.2.0-macos-arm64.dmg"),
    (D + "download/v1.1.0/VEY-Wallet-1.1.0-macos-x64.dmg", D + "download/v1.2.0/VEY-Wallet-1.2.0-macos-x64.dmg"),
    (D + "download/v1.1.0/vey-wallet_1.1.0_amd64-linux-x64.deb", D + "download/v1.2.0/vey-wallet_1.2.0_amd64-linux-x64.deb"),
    (D + "latest", D + "tag/v1.2.0"),
]
OPTIONAL = [  # replaced where present, reported either way
    ("/downloads/fcmp-24000/", "https://github.com/Veylorahlab/veylorah/releases/tag/v0.20.0.0"),
    ("v1.1.0", "v1.2.0"),
    ("1.1.0", "1.2.0"),
]
path = os.path.join(ROOT, PAGE)
s = open(path, encoding="utf-8").read()
problems = []
for i, (old, new) in enumerate(EDITS, 1):
    n = s.count(old)
    print(f"  change {i}: {n} place(s)")
    if n < 1:
        problems.append(f"  change {i} not found: {old}")
    s = s.replace(old, new)
for old, new in OPTIONAL:
    n = s.count(old)
    print(f"  optional {old!r}: {n} place(s)")
    s = s.replace(old, new)
for m in re.finditer(r"(?i)android", s):
    print("  Android text near:", re.sub(r"\s+", " ", s[max(0, m.start() - 120):m.start() + 160]))
    break
if problems:
    print("NOTHING CHANGED:\n" + "\n".join(problems)); sys.exit(1)
if CHECK:
    print("CHECK OK. Run again without --check to apply."); sys.exit(0)
shutil.copy2(path, path + ".before-wallet120")
st = os.stat(path)
tmp = path + ".tmp-wallet120"
open(tmp, "w", encoding="utf-8").write(s)
os.chown(tmp, st.st_uid, st.st_gid); os.chmod(tmp, st.st_mode & 0o7777)
os.replace(tmp, path)
print(f"DONE. To undo: sudo cp -p {path}.before-wallet120 {path}")
