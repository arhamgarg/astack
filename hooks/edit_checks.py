#!/usr/bin/env python3
import json
import subprocess
import sys
from pathlib import Path

from bash_checks import deny, is_antigravity, tool_args


def git_lines(directory, *args):
    result = subprocess.run(["git", "-C", str(directory), *args], capture_output=True, text=True, check=False)
    return result.stdout.splitlines() if result.returncode == 0 else None


def main():
    payload = json.load(sys.stdin)
    args = tool_args(payload)
    raw = (
        args.get("Path") or args.get("TargetFile") or args.get("AbsolutePath")
        if is_antigravity(payload)
        else args.get("file_path") or args.get("notebook_path")
    )
    if not raw:
        deny([], payload)
        return
    path = (Path(payload.get("cwd") or ".") / Path(raw).expanduser()).resolve()
    directory = next((parent for parent in path.parents if parent.is_dir()), None)
    lines = directory and git_lines(
        directory, "rev-parse", "--path-format=absolute", "--show-toplevel", "--absolute-git-dir", "--git-common-dir"
    )
    if not lines or len(lines) != 3:
        deny([], payload)
        return
    top, git_dir, common_dir = lines
    if git_dir != common_dir or not (Path(top) / "AGENTS.md").is_file():
        deny([], payload)
        return
    if git_lines(top, "check-ignore", "--quiet", "--", str(path)) is not None:
        deny([], payload)
        return
    root = Path(top)
    deny([
        f"{root} is the main checkout of a repository with an AGENTS.md, and its tracked files change only through a linked worktree.",
        f"Create one with `git -C {root} cow-worktree add -b <branch> {root.parent}/.worktrees/{root.name}/<branch with / as -> <remote>/<base>` and edit there.",
    ], payload)


if __name__ == "__main__":
    main()
