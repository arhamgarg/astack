#!/usr/bin/env python3
import json
import subprocess
import sys
from pathlib import Path

from bash_checks import deny


def git_lines(directory, *args):
    result = subprocess.run(["git", "-C", str(directory), *args], capture_output=True, text=True, check=False)
    return result.stdout.splitlines() if result.returncode == 0 else None


def main():
    payload = json.load(sys.stdin)
    tool_input = payload.get("tool_input") or {}
    raw = tool_input.get("file_path") or tool_input.get("notebook_path")
    if not raw:
        return
    path = (Path(payload.get("cwd") or ".") / Path(raw).expanduser()).resolve()
    directory = next((parent for parent in path.parents if parent.is_dir()), None)
    lines = directory and git_lines(
        directory, "rev-parse", "--path-format=absolute", "--show-toplevel", "--absolute-git-dir", "--git-common-dir"
    )
    if not lines or len(lines) != 3:
        return
    top, git_dir, common_dir = lines
    if git_dir != common_dir or not (Path(top) / "AGENTS.md").is_file():
        return
    if git_lines(top, "check-ignore", "--quiet", "--", str(path)) is not None:
        return
    root = Path(top)
    deny([
        f"{root} is the main checkout of a repository with an AGENTS.md, and its tracked files change only through a linked worktree.",
        f"Create one with `git -C {root} cow-worktree add -b <branch> {root.parent}/.worktrees/{root.name}/<branch with / as -> <remote>/<base>` and edit there.",
    ])


if __name__ == "__main__":
    main()
