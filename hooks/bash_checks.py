#!/usr/bin/env python3
import json
import re
import shlex
import subprocess
import sys
from pathlib import Path

ZSH_MODIFIER = re.compile(r"(?<![\\{])\$[A-Za-z_]\w*:[a-zA-Z]")
HEREDOC = re.compile(
    r"<<-?[ \t]*(['\"]?)(\w+)\1([^\n]*)\n(.*?)\n[ \t]*\2[ \t]*(?=\n|\)|$)", re.DOTALL
)
HEREDOC_MARK = re.compile(r"HEREDOC(\d+)X")
CAT_HEREDOC = re.compile(r"\$\(\s*cat\s*<<\s*HEREDOC(\d+)X\s*\)")
ASSIGNMENT = re.compile(r"[A-Za-z_]\w*=")
SEPARATORS = set("();|&\n")
REDIRECTS = set("<>&")
GIT_VALUE_OPTIONS = {"-C", "-c", "--git-dir", "--work-tree", "--namespace", "--config-env"}
COMMIT_SHORT_VALUES = "mFCct"
COMMIT_LONG_VALUES = {
    "--message", "--file", "--reuse-message", "--reedit-message", "--fixup", "--squash",
    "--author", "--date", "--template", "--trailer", "--cleanup", "--pathspec-from-file",
}
PUSH_LONG_VALUES = {"--push-option", "--repo", "--receive-pack", "--exec"}
FORCE_FLAGS = {"-f", "--force", "--force-with-lease", "--force-if-includes"}
LOOP_KEYWORDS = {"for", "while", "until"}
BODY_KEYWORDS = {"do", "then", "else", "{"}


def is_antigravity(payload):
    return "toolCall" in payload


def tool_args(payload):
    if is_antigravity(payload):
        return (payload.get("toolCall") or {}).get("args") or {}
    return payload.get("tool_input") or {}


def deny(reasons, payload=None):
    if payload is not None and is_antigravity(payload):
        if reasons:
            print(json.dumps({"decision": "deny", "reason": " ".join(reasons)}))
        else:
            print(json.dumps({"decision": "allow"}))
        return
    if reasons:
        print(json.dumps({"hookSpecificOutput": {
            "hookEventName": "PreToolUse",
            "permissionDecision": "deny",
            "permissionDecisionReason": " ".join(reasons),
        }}))


def parse(command):
    bodies = []

    def hold(match):
        bodies.append(match[4])
        return f"<< HEREDOC{len(bodies) - 1}X{match[3]}"

    lexer = shlex.shlex(
        HEREDOC.sub(hold, command.replace("\\\n", " ")),
        posix=True,
        punctuation_chars="();<>|&\n",
    )
    lexer.whitespace = " \t\r"
    lexer.whitespace_split = True
    lexer.commenters = ""
    try:
        tokens = list(lexer)
    except ValueError:
        return []
    simple = [([], None)]
    index = 0
    while index < len(tokens):
        token = tokens[index]
        if token and set(token) <= SEPARATORS:
            simple.append(([], None))
        elif token and set(token) <= REDIRECTS:
            target = tokens[index + 1] if index + 1 < len(tokens) else ""
            mark = HEREDOC_MARK.fullmatch(target)
            if token == "<<" and mark:
                simple[-1] = (simple[-1][0], bodies[int(mark[1])])
            index += 1
        else:
            simple[-1][0].append(CAT_HEREDOC.sub(lambda mark: bodies[int(mark[1])], token))
        index += 1
    return simple


def command_text(payload):
    args = tool_args(payload)
    key = "CommandLine" if is_antigravity(payload) else "command"
    return args.get(key) or ""


def commands(payload):
    command = command_text(payload)
    cwd = Path(payload.get("cwd") or ".")
    simple = parse(command)
    found = []
    for words, stdin in simple:
        while words and ASSIGNMENT.match(words[0]):
            words = words[1:]
        if not words:
            continue
        if words[0] == "cd" and len(words) == 2:
            cwd = cwd / Path(words[1]).expanduser()
            continue
        found.append((words, stdin, cwd))
    return found


def git(words, cwd):
    if Path(words[0]).name != "git":
        return None
    index = 1
    while index < len(words) and words[index].startswith("-"):
        if words[index] == "-C" and index + 1 < len(words):
            cwd = cwd / Path(words[index + 1]).expanduser()
        index += 2 if words[index] in GIT_VALUE_OPTIONS else 1
    if index >= len(words):
        return None
    return words[index], words[index + 1:], cwd


def options(args, short_values, long_values):
    flags, values, positionals = [], [], []
    index = 0
    while index < len(args):
        arg = args[index]
        if arg == "--":
            positionals += args[index + 1:]
            break
        if arg.startswith("--"):
            name, equals, value = arg.partition("=")
            flags.append(name)
            if name in long_values:
                if not equals and index + 1 < len(args):
                    index += 1
                    value = args[index]
                values.append((name, value))
        elif arg.startswith("-") and len(arg) > 1:
            for position, letter in enumerate(arg[1:], 1):
                flags.append("-" + letter)
                if letter in short_values:
                    value = arg[position + 1:]
                    if not value and index + 1 < len(args):
                        index += 1
                        value = args[index]
                    values.append(("-" + letter, value))
                    break
        else:
            positionals.append(arg)
        index += 1
    return flags, values, positionals


def git_output(cwd, *args):
    if not cwd.is_dir():
        return ""
    result = subprocess.run(["git", "-C", str(cwd), *args], capture_output=True, text=True, check=False)
    return result.stdout.strip() if result.returncode == 0 else ""


def forced_default_branch(args, cwd):
    flags, _, positionals = options(args, "o", PUSH_LONG_VALUES)
    forced = bool(FORCE_FLAGS & set(flags))
    if not forced and not any(spec.startswith("+") for spec in positionals[1:]):
        return None
    remote = positionals[0] if positionals else "origin"
    remote_head = git_output(cwd, "symbolic-ref", "--quiet", "--short", f"refs/remotes/{remote}/HEAD")
    defaults = {"main", "master", remote_head.partition("/")[2]} - {""}
    targets = []
    for spec in positionals[1:]:
        if forced or spec.startswith("+"):
            targets.append(spec.lstrip("+").rpartition(":")[2].removeprefix("refs/heads/"))
    if forced and len(positionals) < 2:
        targets.append("HEAD")
    if forced and {"--all", "--mirror"} & set(flags):
        targets += sorted(defaults)
    if "HEAD" in targets:
        targets.append(git_output(cwd, "branch", "--show-current"))
    return next((target for target in targets if target in defaults), None)


def git_problems(words, cwd):
    parsed = git(words, cwd)
    if parsed is None:
        return []
    subcommand, args, cwd = parsed
    reasons = []
    if subcommand == "worktree" and args[:1] == ["add"]:
        reasons.append(
            "Create worktrees with `git -C <main checkout> cow-worktree add -b <branch> <path> <remote>/<base>`, not `git worktree add`."
        )
    if "--no-verify" in args:
        reasons.append("`--no-verify` skips the repository's hooks. Fix what the hook reports and run the command without it.")
    if subcommand == "add":
        flags, _, positionals = options(args, "", set())
        if {"-A", "--all"} & set(flags) or {".", "./"} & set(positionals):
            reasons.append("Stage by path with `git add -- <paths>` or `git commit -- <paths>`, not `git add -A` or `git add .`.")
    if subcommand == "commit":
        flags, _, _ = options(args, COMMIT_SHORT_VALUES, COMMIT_LONG_VALUES)
        if {"-a", "--all"} & set(flags):
            reasons.append("Stage by path with `git commit -- <paths>`, not `git commit -a`.")
        if "-n" in flags:
            reasons.append("`git commit -n` skips the repository's hooks. Fix what the hook reports and commit without it.")
    if subcommand == "push":
        branch = forced_default_branch(args, cwd)
        if branch:
            reasons.append(
                f"Force-pushing the default branch `{branch}` rewrites shared history. Push a new commit on top, or force-push a task branch with `--force-with-lease`."
            )
    return reasons


def without_quoted_heredocs(command):
    return HEREDOC.sub(lambda match: "" if match[1] else match[0], command)


def command_head(words):
    index = 0
    while index < len(words) and words[index] in BODY_KEYWORDS:
        index += 1
    return words[index:]


def bare_du(found):
    return any(head and head[0] == "du" for head in (command_head(words) for words, _, _ in found))


def timing_loop(found):
    loops = any(words[0] in LOOP_KEYWORDS for words, _, _ in found)
    if not loops:
        return False
    heads = [command_head(words) for words, _, _ in found]
    return any(head and Path(head[0]).name == "time" and len(head) > 1 for head in heads)


def foreground_wait_loop(found, payload):
    args = tool_args(payload)
    if args.get("IsDaemon") if is_antigravity(payload) else args.get("run_in_background"):
        return False
    heads = [words[:2] for words, _, _ in found]
    loops = any(head[0] in LOOP_KEYWORDS for head in heads)
    sleeps = any(head[0] == "sleep" or head[1:] == ["sleep"] and head[0] in BODY_KEYWORDS for head in heads)
    return loops and sleeps


def main():
    payload = json.load(sys.stdin)
    command = command_text(payload)
    found = commands(payload)
    reasons = []
    if ZSH_MODIFIER.search(without_quoted_heredocs(command)):
        reasons.append("zsh reads $var:x as a history modifier. Write ${var}:path instead.")
    if foreground_wait_loop(found, payload):
        reasons.append(
            "A foreground wait loop holds the shell until the 600 s Bash timeout. Run it with `run_in_background: true` or the Monitor tool. A background task notifies you when it exits, so read its output then instead of polling it."
        )
    if bare_du(found):
        reasons.append(
            "Use `dua aggregate <path>` (or `dua <path>`) instead of `du` for parallel disk sizing. Use `/usr/bin/du` when POSIX `du` flags are required."
        )
    if timing_loop(found):
        reasons.append(
            "Use `hyperfine --warmup 1 --runs <n> '<cmd>'` instead of a manual `time` loop."
        )
    for words, _, cwd in found:
        reasons += git_problems(words, cwd)
    deny(reasons, payload)


if __name__ == "__main__":
    main()
