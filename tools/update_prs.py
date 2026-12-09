#!/usr/bin/env python3
"""Merge main into open pull requests that have fallen behind it.

Run by .github/workflows/update-prs.yml after every push to main, so builders
and the merge queue stop spending turns on stale branches.

Which pull requests it touches:
  - open, not a draft, branch in this repository, targeting main
  - behind main, and the last "Build and test" on the branch was green (so a
    new run is worth its minutes)
  - never PR 18 (the paused Windows/macOS work), see SKIP below

How it updates: GitHub's "update branch" call, which adds a merge commit on
top of the branch. It never rewrites history, so it cannot force-push.
A pull request with a real merge conflict is left alone and listed in the
job summary for a human or builder to fix.

GITHUB_TOKEN pushes do not start workflows, so after each update this script
starts build.yml on the branch by hand. Everything goes through `gh api`.
"""
import json
import os
import subprocess
import sys

SKIP = {18}
REPO = os.environ.get("GITHUB_REPOSITORY", "evepetal/GoBlocks")
TEST_JOB = "Build and test"


def api(path, *args, method="GET"):
    """Call the GitHub REST API; returns (ok, parsed JSON or error text)."""
    cmd = ["gh", "api", "-X", method, path, *args]
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        return False, (p.stdout + p.stderr).strip()
    return True, json.loads(p.stdout) if p.stdout.strip() else {}


def last_test_green(sha):
    ok, data = api(f"repos/{REPO}/commits/{sha}/check-runs?per_page=100")
    if not ok:
        return False
    runs = [r for r in data["check_runs"] if r["name"] == TEST_JOB]
    return bool(runs) and runs[-1]["conclusion"] == "success"


def main():
    dry = "--dry-run" in sys.argv
    ok, prs = api(f"repos/{REPO}/pulls?state=open&base=main&per_page=100")
    if not ok:
        sys.exit(f"cannot list pull requests: {prs}")
    updated, conflicts, skipped = [], [], []
    for pr in prs:
        n, branch = pr["number"], pr["head"]["ref"]
        if n in SKIP or pr["draft"] or pr["head"]["repo"]["full_name"] != REPO:
            continue
        ok, cmp_ = api(f"repos/{REPO}/compare/main...{pr['head']['label'].split(':', 1)[-1]}")
        if not ok or cmp_["behind_by"] == 0:
            continue
        if not last_test_green(pr["head"]["sha"]):
            skipped.append(f"#{n} (last build was not green)")
            continue
        if dry:
            updated.append(f"#{n} (dry run)")
            continue
        ok, out = api(f"repos/{REPO}/pulls/{n}/update-branch", "-f",
                      f"expected_head_sha={pr['head']['sha']}", method="PUT")
        if not ok:
            conflicts.append(f"#{n} {branch}: {out.splitlines()[0] if out else 'refused'}")
            continue
        # The merge commit was pushed by GITHUB_TOKEN, which starts no
        # workflows, so run the build on the branch ourselves.
        api(f"repos/{REPO}/actions/workflows/build.yml/dispatches",
            "-f", f"ref={branch}", method="POST")
        updated.append(f"#{n}")
    lines = ["## Update pull requests",
             "Updated: " + (", ".join(updated) or "none"),
             "Needs a human (conflict or refused): " + ("; ".join(conflicts) or "none"),
             "Skipped: " + ("; ".join(skipped) or "none")]
    print("\n".join(lines))
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a") as f:
            f.write("\n\n".join(lines) + "\n")


main()
