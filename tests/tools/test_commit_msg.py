"""The rules of a commit message (tools/check_commit_msg.sh): what the commit-msg hook and CI let through, and what they refuse."""

import os
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SCRIPT = os.path.join(ROOT, "tools", "check_commit_msg.sh")


def check(message):
    """The exit code of the check of a message given as text, and what it said"""
    done = subprocess.run(["bash", SCRIPT, "--text", message], capture_output=True, text=True)
    return done.returncode, done.stderr


class CommitMessageRules(unittest.TestCase):
    def test_subjects_that_are_let_through(self):
        for subject in [
            "feat(router): add a cancel check",
            "fix(mvt): initialise every field the reader fills",
            "perf(router)!: keep the A* state in flat arrays",
            "refactor(a/b.c_d-e): move it",
            "test(mvt): compare the decoder with the old one",
            "chore(ci): install clang-format from PyPI",
            "style(format): a blank line between function definitions",
            "docs: describe the data pack",
            "docs(places): the index format",
            'Revert "feat(router): add a cancel check"',
            "Merge branch 'main' into feature",
            "fixup! fix(mvt): initialise every field",
        ]:
            with self.subTest(subject=subject):
                code, err = check(subject)
                self.assertEqual(code, 0, err)

    def test_subjects_that_are_refused(self):
        for subject, why in [
            ("style: a blank line between definitions", "only docs may leave the scope out"),
            ("feat: add a thing", "only docs may leave the scope out"),
            ("add a thing", "no type"),
            ("feature(router): add a thing", "not a type"),
            ("fix(Router): add a thing", "capital letter in the scope"),
            ("fix(router) add a thing", "no colon"),
            ("fix(router):", "no description"),
            ("fix(): add a thing", "empty scope"),
            ("ci(build): add a job", "ci is not a type"),
            ("", "empty"),
        ]:
            with self.subTest(subject=subject, why=why):
                code, _ = check(subject)
                self.assertNotEqual(code, 0)

    def test_the_body_is_checked_too(self):
        code, err = check("fix(mvt): a thing\n\nThe body says it in English.")
        self.assertEqual(code, 0, err)
        code, err = check("fix(mvt): a thing\n\n\u4e2d\u6587")
        self.assertNotEqual(code, 0)
        self.assertIn("ASCII", err)
        code, err = check("fix(mvt): a thing\n\nChange-Id: I0123456789abcdef")
        self.assertNotEqual(code, 0)
        self.assertIn("Change-Id", err)

    def test_comment_lines_do_not_count(self):
        # git's own template lines start with #, and the subject is the first line that is not one
        code, err = check("# Please enter the commit message\n\nfix(mvt): a thing\n# \u4e2d\u6587 in a comment")
        self.assertEqual(code, 0, err)

    def test_a_message_file_and_a_range(self):
        with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
            f.write("style: no scope\n")
        try:
            done = subprocess.run(["bash", SCRIPT, f.name], capture_output=True, text=True)
            self.assertNotEqual(done.returncode, 0)
        finally:
            os.unlink(f.name)
        # a range git cannot resolve is an error, not a pass
        done = subprocess.run(["bash", SCRIPT, "--range", "no-such-ref..HEAD"], capture_output=True, text=True, cwd=ROOT)
        self.assertNotEqual(done.returncode, 0)


if __name__ == "__main__":
    unittest.main()
