#!/usr/bin/env python3
"""Extract a finished release archive into a new directory and verify its SHA256SUMS.

usage: verify_package.py ARCHIVE DEST     (prints the extracted package directory)
"""
import hashlib, pathlib, sys, tarfile, zipfile

archive, dest = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
dest.mkdir(parents=True)
if archive.suffix == ".zip":
    with zipfile.ZipFile(archive) as z:
        z.extractall(dest)
else:
    if not hasattr(tarfile, "data_filter"):
        sys.exit("This Python has no tarfile extraction filters; use Python 3.12 or newer")
    with tarfile.open(archive) as t:
        # The "data" filter rejects absolute paths, parent references, links that leave the
        # destination and device files.
        t.extractall(dest, filter="data")
(pkg,) = [p for p in dest.iterdir() if p.is_dir()]
n = 0
for line in (pkg / "SHA256SUMS").read_text().splitlines():
    digest, rel = line.split("  ", 1)
    h = hashlib.sha256((pkg / rel).read_bytes()).hexdigest()
    if h != digest:
        sys.exit("CHECKSUM MISMATCH: " + rel)
    n += 1
print("SHA256SUMS verified for %d files" % n, file=sys.stderr)
print(pkg)
