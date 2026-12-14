#!/usr/bin/env python3
"""The gate of the coverage of the tests: reads the summary that gcovr wrote (--json-summary) and fails if the lines that the tests run
are fewer than they should be, in all of the code or in one file of it.

    check_coverage.py build/coverage/summary.json

A file with nothing to run (a header of types) has no lines and is left out. The numbers are of lines, not of branches: the branches
are in the report (build/coverage/report/index.html) to look at, not to gate on.
"""
import json
import sys

# the share of the lines of all of the code that the tests must run, and of each file: a file that nothing tests cannot hide in a
# total that is high because the big files are
TOTAL_MIN = 90.0
FILE_MIN = 80.0


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    with open(sys.argv[1]) as f:
        summary = json.load(f)
    files = [f for f in summary["files"] if f["line_total"] > 0]
    total = summary["line_percent"]
    bad = [f for f in files if f["line_percent"] < FILE_MIN]
    width = max(len(f["filename"]) for f in files)
    for f in sorted(files, key=lambda f: f["line_percent"]):
        mark = "  <-- below %.1f%%" % FILE_MIN if f in bad else ""
        print("%-*s %6.1f%%  %5d of %5d lines%s" % (width, f["filename"], f["line_percent"], f["line_covered"], f["line_total"], mark))
    print("%-*s %6.1f%%  %5d of %5d lines" % (width, "all", total, summary["line_covered"], summary["line_total"]))
    ok = True
    if total < TOTAL_MIN:
        print("coverage: %.1f%% of the lines is under the %.1f%% that all of the code needs" % (total, TOTAL_MIN))
        ok = False
    if bad:
        print("coverage: %d file(s) are under the %.1f%% that each file needs" % (len(bad), FILE_MIN))
        ok = False
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
