#!/usr/bin/env python3
"""Sum gcov line coverage of src/ over every test binary. Used by run-tests.sh.

    python3 tools/coverage.py <build-dir>

A line counts as covered if any test ran it. Needs only gcov, which comes with g++.
"""
import collections
import glob
import gzip
import json
import os
import subprocess
import sys
import tempfile


def main():
    hits = collections.defaultdict(lambda: collections.defaultdict(int))
    root = os.path.abspath(sys.argv[1])
    for gcda in glob.glob(os.path.join(root, "**", "*.gcda"), recursive=True):
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["gcov", "--json-format", gcda], cwd=tmp, check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            for name in glob.glob(os.path.join(tmp, "*.gcov.json.gz")):
                with gzip.open(name, "rt") as f:
                    data = json.load(f)
                for entry in data["files"]:
                    path = os.path.normpath(entry["file"])
                    if not path.startswith("src/"):
                        continue
                    for line in entry["lines"]:
                        hits[path][line["line_number"]] += line["count"]
    if not hits:
        print("no coverage data under %s" % root, file=sys.stderr)
        return 1
    total = covered = 0
    for path in sorted(hits):
        lines = hits[path]
        c = sum(1 for n in lines.values() if n)
        missing = sorted(n for n, k in lines.items() if not k)
        total, covered = total + len(lines), covered + c
        shown = " ".join(map(str, missing[:14])) + (" ..." if len(missing) > 14 else "")
        print("  %5.1f%%  %4d/%-4d  %-22s %s" % (100.0 * c / len(lines), c, len(lines), path, shown))
    print("  %5.1f%%  %4d/%-4d  total" % (100.0 * covered / total, covered, total))
    return 0


if __name__ == "__main__":
    sys.exit(main())
