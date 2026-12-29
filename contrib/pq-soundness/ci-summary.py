#!/usr/bin/env python3
# Copyright (c) 2026, The Veylorah Project
#
# One table of every job of .github/workflows/pq-soundness.yml.
#
#   contrib/pq-soundness/ci-summary.py ARTIFACTS_DIR OUT_DIR
#
# Reads each job's steps.tsv, the KIT-COUNT lines of its logs and the fuzz summaries; writes
# OUT_DIR/summary.md and OUT_DIR/counts.json. Exit status 1 if any step or fuzz run failed.
import json
import os
import re
import sys


def main():
    art, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    rows, counts, fuzz, failed = [], {}, [], 0
    for job in sorted(os.listdir(art)):
        d = os.path.join(art, job)
        tsv = os.path.join(d, "steps.tsv")
        if os.path.exists(tsv):
            for line in open(tsv, encoding="utf-8", errors="replace"):
                f = line.rstrip("\n").split("\t")
                if len(f) < 5 or f[1] == "SKIP" and f[4] == "left out by SKIP":
                    continue
                rows.append((job, *f))
                failed += f[1] == "FAIL"
        for root, _, files in os.walk(d):
            for name in files:
                if not name.endswith(".log"):
                    continue
                for line in open(os.path.join(root, name), encoding="utf-8", errors="replace"):
                    m = re.match(r"KIT-COUNT (\S+) (\S+)", line)
                    if m:
                        key = m.group(1)
                        try:
                            val = float(m.group(2))
                        except ValueError:
                            continue
                        # counts of shards add up; levels (bits) are the same in every job
                        if key.startswith(("a8_", "a9_")):
                            counts[key] = val
                        else:
                            counts[key] = counts.get(key, 0) + val
            if os.path.basename(root) == "logs" and "summary.txt" in files:
                for line in list(open(os.path.join(root, "summary.txt")))[1:]:
                    f = line.split()
                    if len(f) == 5:
                        fuzz.append((job, *f))
                        failed += f[4] != "PASS"
    smoke = os.environ.get("SMOKE") == "1"
    md = ["# Post-quantum soundness kit, complete runs", ""]
    if smoke:
        md += ["**Smoke run (quick mode, short fuzzing): not a result.**", ""]
    if os.environ.get("RUN_URL"):
        md += [f"Run: {os.environ['RUN_URL']}", ""]
    md += ["| job | step | result | seconds | detail |", "|---|---|---|---:|---|"]
    for job, name, res, secs, _desc, detail in rows:
        md.append(f"| {job} | {name} | {res} | {secs} | {detail.replace('|', '/')} |")
    md += ["", "| fuzz job | target | executions | seconds | crashes | result |", "|---|---|---:|---:|---:|---|"]
    tot = 0
    for job, t, ex, sec, cr, res in fuzz:
        md.append(f"| {job} | {t} | {ex} | {sec} | {cr} | {res} |")
        tot += int(ex) if ex.isdigit() else 0
    md += ["", f"Fuzz executions in total: {tot}", "", "| count | value |", "|---|---:|"]
    for k in sorted(counts):
        v = counts[k]
        md.append(f"| {k} | {v:g} |")
    md += ["", f"**{'FAIL' if failed else 'PASS'}**: {failed} failed step(s) or fuzz run(s).",
           "", "A PASS means these checks found no hole. It does not prove there is none."]
    open(os.path.join(out, "summary.md"), "w").write("\n".join(md) + "\n")
    json.dump({"counts": counts, "fuzz_executions": tot, "failed": failed}, open(os.path.join(out, "counts.json"), "w"), indent=1)
    print("\n".join(md))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
