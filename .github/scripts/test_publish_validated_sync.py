import os
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import publish_validated_sync as sync


def check(name, conclusion="success", sha="a" * 40, app=15368, id=1):
    return {"name": name, "conclusion": conclusion,
            "status": "completed" if conclusion else "in_progress",
            "head_sha": sha, "app": {"id": app}, "id": id}


class Checks(unittest.TestCase):
    def setUp(self):
        self.sha = "a" * 40
        self.checks = [check(n) for n in sync.REQUIRED]

    def assess(self, checks):
        return sync.check_state([{"check_runs": checks}], self.sha)

    def test_all_six_real_successes(self):
        self.assertEqual(self.assess(self.checks), ([], []))

    def test_missing_wrong_sha_wrong_app_and_running(self):
        checks = self.checks[:2] + [
            check(sync.REQUIRED[2], sha="b" * 40),
            check(sync.REQUIRED[3], app=123),
            check(sync.REQUIRED[4], conclusion=None),
        ]
        self.assertEqual(self.assess(checks), (list(sync.REQUIRED[2:]), []))

    def test_neutral_skipped_and_failure_are_not_success(self):
        checks = [check(n, c) for n,c in zip(sync.REQUIRED, ["success","failure","skipped","neutral","cancelled","success"])]
        self.assertEqual(self.assess(checks), ([], list(sync.REQUIRED[1:5])))

    def test_newest_check_wins(self):
        self.assertEqual(self.assess(self.checks + [check(sync.REQUIRED[0], "failure", id=2)]),
                         ([], [sync.REQUIRED[0]]))


class Candidate(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.oldcwd = os.getcwd()
        self.addCleanup(os.chdir, self.oldcwd)
        os.chdir(self.temp.name)
        self.git("init", "-q", "-b", "fork")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.com")
        Path("base").write_text("base")
        self.git("add", ".")
        self.git("commit", "-qm", "base")
        self.root = self.git("rev-parse", "HEAD")
        self.git("switch", "-qc", "upstream")
        Path("upstream").write_text("upstream")
        self.git("add", ".")
        self.git("commit", "-qm", "upstream")
        self.source = self.git("rev-parse", "HEAD")
        self.git("switch", "-q", "fork")
        Path("fork").write_text("fork")
        self.git("add", ".")
        self.git("commit", "-qm", "fork")
        self.base = self.git("rev-parse", "HEAD")
        self.git("merge", "--no-ff", "-qm", "merge upstream", "upstream")
        self.candidate = self.git("rev-parse", "HEAD")

    def git(self, *args):
        return subprocess.check_output(["git", *args], text=True).strip()

    def test_equivalent_candidate_accepts_different_commit_timestamp(self):
        tree = self.git("rev-parse", "HEAD^{tree}")
        other = self.git("commit-tree", tree, "-p", self.base, "-p", self.source, "-m", "other")
        self.assertNotEqual(other, self.candidate)
        sync.verify_candidate(other, self.base, self.source, tree)

    def test_wrong_parent_or_tree_rejected(self):
        tree = self.git("rev-parse", "HEAD^{tree}")
        with self.assertRaises(RuntimeError):
            sync.verify_candidate(self.source, self.base, self.source, tree)
        with self.assertRaises(RuntimeError):
            sync.verify_candidate(self.candidate, self.base, self.source, self.git("rev-parse", "fork~1^{tree}"))

    def test_publish_requires_current_base(self):
        with patch.object(sync, "remote_tip", return_value="b"*40), patch.object(sync, "git") as git:
            with self.assertRaises(RuntimeError):
                sync.publish(self.candidate, self.base, "refs/heads/fork")
            git.assert_not_called()

    def test_stage_failure_and_retry_publish_identical_validated_commit(self):
        self.git("init", "--bare", "-q", "remote.git")
        self.git("remote", "add", "origin", str(Path("remote.git").resolve()))
        self.git("push", "-q", "origin", self.base + ":refs/heads/fork")
        ref = f"refs/heads/sync/validated/{self.base}-{self.source}"
        env = {"GH_REPO": "example/test", "FORK_BRANCH": "fork", "SYNC_TOKEN": "dummy"}
        with patch.dict(os.environ, env), patch.object(sync, "wait_for_checks", side_effect=RuntimeError("red")):
            with self.assertRaisesRegex(RuntimeError, "red"):
                sync.main(self.base, self.source)
        self.assertEqual(sync.remote_tip("refs/heads/fork"), self.base)
        self.assertEqual(sync.remote_tip(ref), self.candidate)
        tree = self.git("rev-parse", "HEAD^{tree}")
        other = self.git("commit-tree", tree, "-p", self.base, "-p", self.source, "-m", "retry")
        self.git("reset", "--hard", other)
        with patch.dict(os.environ, env), patch.object(sync, "wait_for_checks") as gate:
            sync.main(self.base, self.source)
            gate.assert_called_once_with("example/test", self.candidate)
        self.assertEqual(sync.remote_tip("refs/heads/fork"), self.candidate)
        self.assertIsNone(sync.remote_tip(ref))

    def test_publish_pushes_exact_candidate_without_force(self):
        with patch.object(sync, "remote_tip", return_value=self.base), patch.object(sync, "git") as git:
            sync.publish(self.candidate, self.base, "refs/heads/fork")
            git.assert_called_once_with("push", "origin", f"{self.candidate}:refs/heads/fork")


if __name__ == "__main__":
    unittest.main()
