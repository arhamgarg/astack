from __future__ import annotations

import re
from pathlib import Path

from repo import git, merge_base, run

CONVENTIONAL = re.compile(r"[a-z][a-z0-9-]*(?:\([^()\n]+\))?!?: \S.*")


def check(repo: Path, base: str) -> list[str]:
    span = f"{merge_base(repo, base)}..HEAD"
    log = git(repo, "log", "--no-merges", "--format=%h %s", span)
    return [
        f"{sha}: '{subject}' is not a Conventional Commits subject; "
        "reword it as `<type>[(scope)][!]: <description>`"
        for sha, _, subject in (line.partition(" ") for line in log.splitlines())
        if not CONVENTIONAL.fullmatch(subject)
    ]


if __name__ == "__main__":
    run(
        "commits",
        "Fail when a commit between the merge base and HEAD has a subject that is not "
        "Conventional Commits, `<type>[(scope)][!]: <description>`. Merge commits are allowed.",
        check,
        takes_base=True,
    )
