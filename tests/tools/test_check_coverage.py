"""The gate of the coverage (tools/check_coverage.py): what it lets through and what it refuses, on summaries that are written here."""

import json
import os
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCRIPT = os.path.join(ROOT, "tools", "check_coverage.py")


def entry(name, covered, total):
    return {"filename": name, "line_covered": covered, "line_total": total, "line_percent": 100.0 * covered / total if total else 100.0}


def gate(files):
    """The exit code and the output of the gate for files given as (name, covered, total)"""
    entries = [entry(*f) for f in files]
    covered = sum(e["line_covered"] for e in entries)
    total = sum(e["line_total"] for e in entries)
    summary = {"files": entries, "line_covered": covered, "line_total": total, "line_percent": 100.0 * covered / total}
    with tempfile.NamedTemporaryFile("w", suffix=".json", delete=False) as f:
        json.dump(summary, f)
    try:
        done = subprocess.run([sys.executable, SCRIPT, f.name], capture_output=True, text=True)
    finally:
        os.unlink(f.name)
    return done.returncode, done.stdout


class CoverageGate(unittest.TestCase):
    def test_enough_everywhere_passes(self):
        code, out = gate([("a.cpp", 95, 100), ("b.cpp", 90, 100)])
        self.assertEqual(code, 0, out)
        self.assertIn("all", out)

    def test_the_total_under_ninety_is_refused(self):
        code, out = gate([("a.cpp", 85, 100), ("b.cpp", 90, 100)])  # 87.5% in all, and every file is over 80%
        self.assertEqual(code, 1)
        self.assertIn("under the 90.0% that all of the code needs", out)

    def test_a_file_under_eighty_is_refused_though_the_total_is_high(self):
        code, out = gate([("big.cpp", 990, 1000), ("small.cpp", 3, 10)])  # 99.3% in all
        self.assertEqual(code, 1)
        self.assertIn("small.cpp", out)
        self.assertIn("below 80.0%", out)
        self.assertIn("1 file(s) are under the 80.0% that each file needs", out)
        self.assertNotIn("all of the code needs", out)

    def test_exactly_the_limits_pass(self):
        code, out = gate([("a.cpp", 90, 100), ("b.cpp", 80, 80 * 100 // 80), ("c.cpp", 100, 100)])
        self.assertEqual(code, 0, out)

    def test_a_file_with_no_lines_is_left_out(self):
        code, out = gate([("types.h", 0, 0), ("a.cpp", 95, 100)])
        self.assertEqual(code, 0, out)
        self.assertNotIn("types.h", out)

    def test_it_says_how_it_is_used(self):
        done = subprocess.run([sys.executable, SCRIPT], capture_output=True, text=True)
        self.assertEqual(done.returncode, 2)
        self.assertIn("check_coverage.py", done.stdout)


if __name__ == "__main__":
    unittest.main()
