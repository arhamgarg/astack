#!/usr/bin/env python3
import json
import re
import sys
from pathlib import Path

from bash_checks import (
    COMMIT_LONG_VALUES,
    COMMIT_SHORT_VALUES,
    commands,
    deny,
    git,
    options,
)

DASH = re.compile("[\u2013\u2014]")
LOCAL_PATH = re.compile(r"(?<![\w.~])(?:/Users/|/home/|/private/|/tmp/|/var/folders/)[^\s`'\")]*|[^\s`'\"(]*\.worktrees/[^\s`'\")]*")
CONVENTIONAL = re.compile(r"[a-z][a-z0-9-]*(?:\([^()\n]+\))?!?: \S.*")
PR_SECTIONS = (
    "Summary", "Acceptance criteria", "Key files", "Risks and limitations",
    "Verification", "External checks", "Independent review",
)
GH_TEXT = {
    ("pr", "create"), ("pr", "edit"), ("pr", "comment"), ("pr", "review"),
    ("issue", "create"), ("issue", "edit"), ("issue", "comment"),
}
GH_LONG_VALUES = {"--title", "--body", "--body-file"}


def read(value, stdin, cwd):
    if value == "-":
        return stdin
    path = cwd / Path(value).expanduser()
    return path.read_text() if path.is_file() else None


def text_problems(text):
    reasons = []
    if DASH.search(text):
        reasons.append("Published text has an en or em dash. Use a comma or a period.")
    local = LOCAL_PATH.search(text)
    if local:
        reasons.append(
            f"Published text names the machine-local path `{local[0]}`. Cite evidence by its command and result."
        )
    return reasons


def subject_problems(kind, subject):
    if CONVENTIONAL.fullmatch(subject):
        return []
    return [f"{kind} `{subject}` is not a Conventional Commits subject. Write `<type>[(scope)][!]: <description>`."]


def section_problems(body):
    headings = [line[3:].strip() for line in body.splitlines() if line.startswith("## ")]
    if [heading for heading in headings if heading in PR_SECTIONS] == list(PR_SECTIONS):
        return []
    order = ", ".join(f"`## {name}`" for name in PR_SECTIONS)
    return [f"A PR body needs these sections once each, in order: {order}."]


def commit_problems(args, stdin, cwd):
    _, values, _ = options(args, COMMIT_SHORT_VALUES, COMMIT_LONG_VALUES)
    parts = []
    for name, value in values:
        if name in ("-m", "--message"):
            parts.append(value)
        elif name in ("-F", "--file"):
            parts.append(read(value, stdin, cwd))
    if not parts or None in parts:
        return []
    message = "\n\n".join(parts)
    return text_problems(message) + subject_problems("Commit subject", message.strip().split("\n", 1)[0])


def gh_problems(words, stdin, cwd):
    if Path(words[0]).name != "gh" or tuple(words[1:3]) not in GH_TEXT:
        return []
    _, values, _ = options(words[3:], "tbF", GH_LONG_VALUES)
    title = body = None
    body_given = False
    for name, value in values:
        if name in ("-t", "--title"):
            title = value
        elif name in ("-b", "--body"):
            body, body_given = value, True
        elif name in ("-F", "--body-file"):
            body, body_given = read(value, stdin, cwd), True
    reasons = text_problems("\n".join(part for part in (title, body) if part))
    if words[1] == "pr" and title is not None:
        reasons += subject_problems("PR title", title)
    action = tuple(words[1:3])
    if action == ("pr", "create") and not body_given:
        reasons += section_problems("")
    elif action in (("pr", "create"), ("pr", "edit")) and body is not None:
        reasons += section_problems(body)
    return reasons


def main():
    reasons = []
    for words, stdin, cwd in commands(json.load(sys.stdin)):
        parsed = git(words, cwd)
        if parsed and parsed[0] == "commit":
            reasons += commit_problems(parsed[1], stdin, parsed[2])
        reasons += gh_problems(words, stdin, cwd)
    deny(reasons)


if __name__ == "__main__":
    main()
