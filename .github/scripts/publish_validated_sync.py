#!/usr/bin/env python3
"""Validate a clean upstream merge on an isolated ref before publishing its exact SHA."""

import json
import os
import subprocess
import sys
import time

REQUIRED = (
    "Audit GitHub Actions", "Trivy security scan", "Analyze (cpp)",
    "Analyze (python)", "Analyze (actions)", "Build custom libtorrent (x64)",
)


def git(*args, env=None):
    return subprocess.check_output(["git", *args], text=True, env=env).strip()


def log(message):
    print(message, file=sys.stderr, flush=True)


def remote_tip(ref):
    result = git("ls-remote", "--heads", "origin", ref)
    return result.split()[0] if result else None


def verify_candidate(candidate, base, source, tree):
    if git("rev-list", "--parents", "-n", "1", candidate).split() != [candidate, base, source]:
        raise RuntimeError("Validation candidate does not have the expected merge parents.")
    if git("rev-parse", f"{candidate}^{{tree}}") != tree:
        raise RuntimeError("Validation candidate differs from the freshly merged tree.")


def check_state(pages, sha):
    latest = {}
    for page in pages:
        for check in page["check_runs"]:
            name = check["name"]
            if (name in REQUIRED and check["head_sha"] == sha
                    and (check.get("app") or {}).get("id") == 15368):
                if name not in latest or check["id"] > latest[name]["id"]:
                    latest[name] = check
    pending, failed = [], []
    for name in REQUIRED:
        result = latest.get(name)
        if not result or result["status"] != "completed":
            pending.append(name)
        elif result["conclusion"] != "success":
            failed.append(name)
    return pending, failed


def wait_for_checks(repo, candidate, timeout=50 * 60, interval=30):
    deadline = time.monotonic() + timeout
    while True:
        raw = subprocess.check_output([
            "gh", "api", "--paginate", "--jq", ".check_runs[]",
            f"repos/{repo}/commits/{candidate}/check-runs?filter=latest&per_page=100",
        ], text=True)
        pending, failed = check_state([{"check_runs": [json.loads(line) for line in raw.splitlines() if line.strip()]}], candidate)
        if failed:
            raise RuntimeError("Validation checks did not pass: " + ", ".join(failed))
        if not pending:
            log("All six required checks succeeded on " + candidate)
            return
        if time.monotonic() >= deadline:
            raise RuntimeError("Timed out waiting for required checks: " + ", ".join(pending))
        log("Waiting for " + ", ".join(pending))
        time.sleep(interval)


def publish(candidate, base, ref):
    if remote_tip(ref) != base:
        raise RuntimeError("The protected branch advanced during validation. Retry from its new tip.")
    # No force: Git independently rejects a concurrent non-fast-forward update.
    git("push", "origin", f"{candidate}:{ref}")


def main(base, source):
    repo = os.environ["GH_REPO"]
    fork_ref = "refs/heads/" + os.environ["FORK_BRANCH"]
    token = os.environ.get("SYNC_TOKEN")
    if not token:
        raise RuntimeError("SYNC_TOKEN is required to trigger real push-event validation checks.")
    candidate = git("rev-parse", "HEAD")
    tree = git("rev-parse", "HEAD^{tree}")
    verify_candidate(candidate, base, source, tree)
    ref = f"refs/heads/sync/validated/{base}-{source}"
    auth = {
        **os.environ,
        "GH_TOKEN": token,
    }
    push_args = [
        "-c", "http.https://github.com/.extraheader=",
        "-c", "credential.helper=",
        "-c", "credential.helper=!gh auth git-credential",
        "push", "origin",
    ]
    existing = remote_tip(ref)
    if existing:
        git("fetch", "--no-tags", "origin", ref)
        candidate = git("rev-parse", "FETCH_HEAD")
        if candidate != existing:
            raise RuntimeError("Validation ref changed during fetch.")
        verify_candidate(candidate, base, source, tree)
        log("Resuming existing validation candidate " + candidate)
    else:
        # A PAT push creates ordinary push workflows; GITHUB_TOKEN pushes do not.
        git(*push_args, f"{candidate}:{ref}", env=auth)
        if remote_tip(ref) != candidate:
            raise RuntimeError("Validation ref does not contain the expected commit.")
        log("Staged " + candidate + " for required checks.")
    wait_for_checks(repo, candidate)
    publish(candidate, base, fork_ref)
    git("reset", "--hard", candidate)
    try:
        # Delete only our exact ref; failure leaves a harmless diagnostic branch.
        git(*push_args, f"--force-with-lease={ref}:{candidate}", f":{ref}", env=auth)
    except subprocess.CalledProcessError:
        log("::warning::Validated merge published; temporary ref cleanup failed.")
    print(candidate)


if __name__ == "__main__":
    try:
        main(*sys.argv[1:])
    except (RuntimeError, subprocess.CalledProcessError) as error:
        log(f"::error::{error}")
        sys.exit(1)
