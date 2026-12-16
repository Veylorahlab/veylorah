#!/usr/bin/env python3
"""Finish a staged release directory on its native runner: sign (macOS), checksum, archive.

usage: package_release.py --stage DIR --platform NAME --out DIR
  DIR is the staged directory veylorah-v17-24000-<platform>/ produced by stage_release.sh.
Writes <out>/veylorah-v17-24000-<platform>.{zip|tar.gz} and a matching .sha256 file.
"""
import argparse, hashlib, os, pathlib, subprocess, sys, tarfile, zipfile

README = """Veylorah FCMP++ mainnet release ({plat}) -- v17 (FCMP++/Carrot) at block 24000, v18 at block 24720.

Contents
  bin/        veylorahd (node), veylorah-wallet-rpc, veylorah-wallet-cli, veylorah-blockchain-import,
              veylorah-blockchain-export, veylorah_release_check
  tools/      release-check.py and the frozen launch-manifest.json
  SHA256SUMS  checksum of every file in this package (an integrity check only; it does not authenticate
              the publisher, so compare the archive digest with one received from the project team)
  SOURCE-HASH.txt, BUILD-INFO.txt   exact source commit and build record

Everything is statically linked; there is nothing to install.
Verify:   bin/veylorahd --version      (expect v0.19.0.0-beta.3.1-481e65997)
          python3 tools/release-check.py --bin bin
Always create a fresh Veylorah wallet; do not reuse a seed from another chain.
{extra}"""
EXTRA = {
    "windows-x86_64": "Windows 10/11 x86_64. The binaries are not code-signed, so SmartScreen may warn on first run.\n",
    "macos-arm64": ("macOS 11+ on Apple Silicon. The binaries carry an ad-hoc signature only (not notarized). If a browser\n"
                    "download is blocked by Gatekeeper, clear the quarantine flag:  xattr -dr com.apple.quarantine <folder>\n"),
    "macos-x86_64": ("macOS 11+ on Intel. The binaries are not notarized. If a browser download is blocked by Gatekeeper,\n"
                     "clear the quarantine flag:  xattr -dr com.apple.quarantine <folder>\n"),
}


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--stage", required=True)
    ap.add_argument("--platform", required=True)
    ap.add_argument("--out", required=True)
    a = ap.parse_args()
    stage = pathlib.Path(a.stage).resolve()
    name = stage.name
    mac = a.platform.startswith("macos")
    exes = sorted(p for p in (stage / "bin").iterdir() if p.is_file() and not p.name.endswith(".dll"))
    for e in exes:
        e.chmod(0o755)  # artifact transfer drops the executable bit
    if mac:
        for e in exes:
            subprocess.run(["codesign", "--force", "--sign", "-", str(e)], check=True)
            subprocess.run(["codesign", "--verify", "--strict", str(e)], check=True)
            libs = subprocess.run(["otool", "-L", str(e)], check=True, capture_output=True, text=True).stdout.splitlines()[1:]
            bad = [l.strip() for l in libs if not l.strip().startswith(("/usr/lib/", "/System/Library/"))]
            if bad:
                sys.exit("%s links non-system libraries: %s" % (e.name, bad))
        with open(stage / "BUILD-INFO.txt", "a") as f:
            f.write("\nmacOS: executables ad-hoc signed (codesign -s -) on the macOS runner; linked only against /usr/lib and /System/Library.\n")
            f.write("deployment target: macOS 11.0 (depends SDK 12.2)\n")
    (stage / "README.txt").write_text(README.format(plat=a.platform, extra=EXTRA[a.platform]))
    files = sorted(p for p in stage.rglob("*") if p.is_file() and p.name != "SHA256SUMS")
    (stage / "SHA256SUMS").write_text("".join("%s  %s\n" % (sha256(p), p.relative_to(stage).as_posix()) for p in files))
    out = pathlib.Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    allfiles = sorted(p for p in stage.rglob("*") if p.is_file())
    if mac:
        archive = out / (name + ".tar.gz")
        with tarfile.open(archive, "w:gz") as t:
            for p in [stage] + sorted(stage.rglob("*")):
                t.add(p, arcname=p.relative_to(stage.parent).as_posix(), recursive=False)
    else:
        archive = out / (name + ".zip")
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as z:
            for p in allfiles:
                z.write(p, p.relative_to(stage.parent).as_posix())
    digest = sha256(archive)
    (out / (archive.name + ".sha256")).write_text("%s  %s\n" % (digest, archive.name))
    print("%s  %s  (%d bytes)" % (digest, archive.name, archive.stat().st_size))


if __name__ == "__main__":
    main()
