from __future__ import annotations

import json
import subprocess
import sys
import tempfile
from pathlib import Path

HOOKS = Path(__file__).resolve().parent
BINARY = HOOKS / "guard"
SOURCES = sorted((HOOKS / "src").glob("*.[ch]"))
FULL_BODY = "\n".join(
    f"## {name}\nText."
    for name in (
        "Summary", "Acceptance criteria", "Key files", "Risks and limitations",
        "Verification", "External checks", "Independent review",
    )
)
HEREDOC_COMMIT = "git commit -m \"$(cat <<'EOF'\nfeat(hooks): refuse bad text\nEOF\n)\" -- hooks/x.py"


def git(directory: Path, *args: str) -> None:
    subprocess.run(
        ["git", "-C", str(directory), "-c", "user.name=test", "-c", "user.email=test@example.invalid",
         "-c", "core.hooksPath=/dev/null", *args],
        check=True, capture_output=True,
    )


def repositories(root: Path, scratch: Path, tmp_scratch: Path) -> dict[str, Path]:
    main = root / "project"
    direct = root / "direct"
    notes = root / "notes"
    for repo in (main, direct, notes):
        repo.mkdir()
        git(repo, "init", "--quiet", "-b", "main")
        git(repo, "commit", "--quiet", "--allow-empty", "-m", "init")
    (main / "AGENTS.md").write_text("# AGENTS.md\n")
    (main / ".gitignore").write_text("scratch.txt\n")
    (direct / "AGENTS.md").write_text("# AGENTS.md\n")
    (direct / ".direct-main").write_text("")
    git(main, "worktree", "add", "--quiet", "-b", "feature", str(root / "linked"))
    git(main, "branch", "merged")
    git(main, "update-ref", "refs/remotes/origin/main", "HEAD")
    (root / "linked" / "feature.txt").write_text("x\n")
    git(root / "linked", "add", "--", "feature.txt")
    git(root / "linked", "commit", "--quiet", "-m", "feature")
    (root / "loose").mkdir()
    for directory in (scratch, tmp_scratch):
        git(root, "clone", "--quiet", str(main), str(directory / "clone"))
        (directory / "clone" / "AGENTS.md").write_text("# AGENTS.md\n")
    tmp_link = tmp_scratch / "link"
    tmp_link.symlink_to(main)
    return {
        "main": main, "direct": direct, "notes": notes, "linked": root / "linked", "loose": root / "loose",
        "clone": scratch / "clone", "tmp_clone": tmp_scratch / "clone", "tmp_link": tmp_link,
    }


def cases(paths: dict[str, Path]) -> list[tuple[str, str, dict, bool]]:
    main, linked, notes = paths["main"], paths["linked"], paths["notes"]

    def bash(command: str, cwd: Path = main) -> dict:
        return {"cwd": str(cwd), "tool_input": {"command": command}}

    def t3(tool: str, cwd: Path = main, **fields: str) -> dict:
        return {"cwd": str(cwd), "tool_name": f"mcp__t3-code__{tool}", "tool_input": fields}

    def edit(path: Path) -> dict:
        return {"cwd": str(main), "tool_input": {"file_path": str(path), "new_string": "x"}}

    def agy(name: str, args: dict, cwd: Path = main) -> dict:
        return {"cwd": str(cwd), "hookEventName": "PreToolUse", "toolCall": {"id": "c1", "name": name, "args": args}}

    wait_loop = "until grep -q done gate.log; do sleep 15; done; tail gate.log"

    return [
        ("bash_checks", "zsh modifier", bash("echo $file:h"), True),
        ("bash_checks", "zsh modifier in git show", bash("git show $H:scripts/gate.py"), True),
        ("bash_checks", "zsh modifier in unquoted heredoc", bash("cat <<EOF\n$file:h\nEOF"), True),
        ("bash_checks", "zsh modifier in quoted heredoc", bash("cat > a.md <<'EOF'\nWrite $var:x as ${var}:x.\nEOF", paths["loose"]), False),
        ("bash_checks", "foreground wait loop", bash(wait_loop), True),
        ("bash_checks", "while sleep loop", bash("while ! curl -s localhost:8000; do echo wait; sleep 2; done"), True),
        ("bash_checks", "for sleep loop", bash("for i in $(seq 1 30); do grep -q done gate.log && break; sleep 10; done"), True),
        ("bash_checks", "background wait loop", {"cwd": str(main), "tool_input": {"command": wait_loop, "run_in_background": True}}, False),
        ("bash_checks", "loop without sleep", bash("while read line; do echo $line; done < a.txt"), False),
        ("bash_checks", "sleep without loop", bash("sleep 2 && curl -s localhost:8000"), False),
        ("bash_checks", "short float sleep", bash("sleep 4.9 && echo ok"), False),
        ("bash_checks", "long standalone sleep", bash("sleep 5 && echo done"), True),
        ("bash_checks", "standalone sleep before tail", bash("sleep 120; tail -5 job.log"), True),
        ("bash_checks", "standalone minute sleep", bash("sleep 1m && echo done"), True),
        ("bash_checks", "standalone bin sleep", bash("/bin/sleep 10"), True),
        ("bash_checks", "summed standalone sleep", bash("sleep 2 3"), True),
        ("bash_checks", "background long sleep", {"cwd": str(main), "tool_input": {"command": "sleep 60; tail -5 job.log", "run_in_background": True}}, False),
        ("bash_checks", "agy long standalone sleep", agy("run_command", {"CommandLine": "sleep 10; cat log"}), True),
        ("bash_checks", "agy daemon long sleep", agy("run_command", {"CommandLine": "sleep 10; cat log", "IsDaemon": True}), False),
        ("bash_checks", "loop words in a quoted heredoc", bash("cat > a.sh <<'EOF'\nuntil x; do sleep 1; done\nEOF", paths["loose"]), False),
        ("bash_checks", "bare du", bash("du -sh ~/.cache"), True),
        ("bash_checks", "du in loop", bash("for d in a b; do du -sh \"$d\"; done"), True),
        ("bash_checks", "dua aggregate", bash("dua aggregate ~/.cache"), False),
        ("bash_checks", "posix du escape hatch", bash("/usr/bin/du -sk ."), False),
        ("bash_checks", "du in quoted heredoc", bash("cat > a.sh <<'EOF'\ndu -sh .\nEOF", paths["loose"]), False),
        ("bash_checks", "bare find", bash("find . -name '*.py'"), True),
        ("bash_checks", "find in loop", bash("for d in a b; do find \"$d\" -type f; done"), True),
        ("bash_checks", "fd command", bash("fd -t f ."), False),
        ("bash_checks", "posix find escape hatch", bash("/usr/bin/find . -mtime +7 -delete"), False),
        ("bash_checks", "find in quoted heredoc", bash("cat > a.sh <<'EOF'\nfind . -type f\nEOF", paths["loose"]), False),
        ("bash_checks", "for time loop", bash("for i in 1 2 3; do /usr/bin/time -p zsh -lic exit; done"), True),
        ("bash_checks", "while time loop", bash("while read cmd; do time $cmd; done < cmds.txt"), True),
        ("bash_checks", "single time command", bash("time uv run pytest"), False),
        ("bash_checks", "hyperfine command", bash("hyperfine --warmup 1 --runs 5 'zsh -lc exit'"), False),
        ("bash_checks", "zsh braces", bash("echo ${file}:h"), False),
        ("bash_checks", "plain worktree add", bash("git -C repo worktree add ../x"), True),
        ("bash_checks", "cow worktree add", bash("git -C repo cow-worktree add -b fix/x ../x origin/main"), False),
        ("bash_checks", "no-verify", bash("git commit --no-verify -m 'fix: x' -- a.py"), True),
        ("bash_checks", "commit -n", bash("git commit -nm 'fix: x'"), True),
        ("bash_checks", "commit by path", bash("git commit -m 'docs: never run git add -A' -- a.py"), False),
        ("bash_checks", "add -A", bash("git status && git add -A"), True),
        ("bash_checks", "add dot", bash("cd sub && git add ."), True),
        ("bash_checks", "commit -am", bash("git commit -am 'fix: x'"), True),
        ("bash_checks", "add by path", bash("git add -- hooks/x.py"), False),
        ("bash_checks", "force push main", bash("git push --force origin main"), False),
        ("bash_checks", "force push current main", bash(f"git -C {main} push -f"), False),
        ("bash_checks", "push main", bash("git push origin main"), False),
        ("publish_checks", "dash in commit", bash("git commit -m 'fix: a \u2014 b'"), True),
        ("publish_checks", "heredoc commit", bash(HEREDOC_COMMIT), False),
        ("publish_checks", "non-Conventional subject", bash("git commit -m 'Fix the bug'"), True),
        ("publish_checks", "cd into home path", bash("cd /Users/me/repo && git commit -m 'fix: x' -- a"), False),
        ("publish_checks", "home path in comment", bash("gh issue comment 3 --body 'see /Users/me/log.txt'"), True),
        ("publish_checks", "worktree path in issue", bash("gh issue create -t 'x' -b 'in ../.worktrees/a/b'"), True),
        ("publish_checks", "command in comment", bash("gh issue comment 3 --body 'python3 check.py exits 0'"), False),
        ("publish_checks", "PR without sections", bash("gh pr create --title 'fix: x' --body '## Summary'"), True),
        ("publish_checks", "PR without body", bash("gh pr create --title 'fix: x' --fill"), True),
        ("publish_checks", "PR title", bash(f"gh pr create -t 'Fix x' -F - <<'EOF'\n{FULL_BODY}\nEOF"), True),
        ("publish_checks", "PR with sections", bash(f"gh pr create -t 'fix: x' -F - <<'EOF'\n{FULL_BODY}\nEOF"), False),
        ("publish_checks", "plain subject with AGENTS.md", bash("git commit -m 'Update WhatsApp bookmarks'"), True),
        ("publish_checks", "plain subject without AGENTS.md", bash("git commit -m 'Update WhatsApp bookmarks'", notes), False),
        ("publish_checks", "plain subject via -C", bash(f"git -C {main} commit -m 'Update WhatsApp bookmarks'", notes), True),
        ("publish_checks", "dash without AGENTS.md", bash("git commit -m 'Update a \u2014 b'", notes), True),
        ("publish_checks", "PR without sections or AGENTS.md", bash("gh pr create --title 'Add x' --body 'Adds x.'", notes), False),
        ("publish_checks", "PR body edit without sections", bash("gh pr edit 3 --body 'Adds x.'"), True),
        ("publish_checks", "T3 PR title", t3("pull_request_create", title="Add x", body=FULL_BODY), True),
        ("publish_checks", "T3 PR without sections", t3("pull_request_create", title="fix: x", body="Adds x."), True),
        ("publish_checks", "T3 PR with sections", t3("pull_request_create", title="fix: x", body=FULL_BODY), False),
        ("publish_checks", "T3 PR without AGENTS.md", t3("pull_request_create", notes, title="Add x", body="Adds x."), False),
        ("publish_checks", "T3 PR home path without AGENTS.md", t3("pull_request_create", notes, title="Add x", body="See /Users/me/x."), True),
        ("publish_checks", "T3 PR body update", t3("pull_request_update", body="Adds x."), True),
        ("publish_checks", "T3 PR title update", t3("pull_request_update", title="fix: x"), False),
        ("publish_checks", "T3 PR plain title update", t3("pull_request_update", title="Fix x"), True),
        ("publish_checks", "T3 PR reply dash", t3("pull_request_respond", body="Done \u2014 thanks."), True),
        ("publish_checks", "T3 PR reply", t3("pull_request_respond", body="Done in the next commit."), False),
        ("publish_checks", "T3 issue", t3("create_issue", title="Login fails", body="Steps below."), False),
        ("publish_checks", "T3 issue worktree path", t3("create_issue", title="x", body="in ../.worktrees/a/b"), True),
        ("publish_checks", "T3 issue comment field", t3("comment_on_issue", comment="see /tmp/log"), True),
        ("bash_checks", "redirect into main checkout", bash("echo x > hooks/x.py"), True),
        ("bash_checks", "append into main checkout", bash("echo x >> AGENTS.md"), True),
        ("bash_checks", "heredoc into main checkout", bash("cat > a.py <<'EOF'\nx = 1\nEOF"), True),
        ("bash_checks", "cd then redirect into main checkout", bash(f"cd {main} && echo x > a.py", paths["loose"]), True),
        ("bash_checks", "redirect to ignored file", bash("echo x > scratch.txt"), False),
        ("bash_checks", "redirect in linked worktree", bash("echo x > a.py", linked), False),
        ("bash_checks", "redirect in direct-main repo", bash("echo x > a.py", paths["direct"]), False),
        ("bash_checks", "redirect outside any repo", bash(f"echo x > {paths['loose']}/a.txt"), False),
        ("bash_checks", "stderr to dev null", bash("ls 2>/dev/null && ls >&2"), False),
        ("bash_checks", "redirect to a variable", bash('echo x > "$out"'), False),
        ("bash_checks", "write after cd to a variable", bash("cd $S && python3 -c \"open('a.py', 'w')\""), False),
        ("bash_checks", "reset hard", bash("git reset --hard origin/main"), True),
        ("bash_checks", "reset hard through -C", bash(f"git -C {main} reset --hard", paths["loose"]), True),
        ("bash_checks", "reset soft", bash("git reset --soft HEAD~1"), False),
        ("bash_checks", "clean force", bash("git clean -fdx"), True),
        ("bash_checks", "clean dry run", bash("git clean -n"), False),
        ("bash_checks", "checkout dot", bash("git checkout -- ."), True),
        ("bash_checks", "checkout a branch", bash("git checkout main"), False),
        ("bash_checks", "restore dot", bash("git restore ."), True),
        ("bash_checks", "restore staged dot", bash("git restore --staged ."), False),
        ("bash_checks", "force delete unmerged branch", bash("git branch -D feature"), True),
        ("bash_checks", "force delete merged branch", bash("git branch -D merged"), False),
        ("bash_checks", "safe delete branch", bash("git branch -d feature"), False),
        ("bash_checks", "sed in place", bash("sed -i '' 's/a/b/' AGENTS.md"), True),
        ("bash_checks", "sed to stdout", bash("sed 's/a/b/' AGENTS.md"), False),
        ("bash_checks", "perl in place", bash("perl -pi -e 's/a/b/' AGENTS.md"), True),
        ("bash_checks", "perl module flag", bash("perl -Mstrict -ne 'print' AGENTS.md"), False),
        ("bash_checks", "tee into main checkout", bash("echo x | tee hooks/x.py"), True),
        ("bash_checks", "cp into main checkout", bash(f"cp {paths['loose']}/a hooks/x.py"), True),
        ("bash_checks", "cp out of main checkout", bash(f"cp AGENTS.md {paths['loose']}/a.md"), False),
        ("bash_checks", "rm in main checkout", bash("rm AGENTS.md"), True),
        ("bash_checks", "redirect into a temporary clone", bash("echo x > a.py", paths["clone"]), False),
        ("bash_checks", "redirect into a /tmp clone", bash("echo x > a.py", paths["tmp_clone"]), False),
        ("bash_checks", "redirect into main checkout beside a temporary path", bash(f"cat {paths['clone']}/AGENTS.md > a.py"), True),
        ("bash_checks", "reset hard in a temporary clone", bash("git reset --hard", paths["clone"]), True),
        ("edit_checks", "temporary clone", edit(paths["clone"] / "a.py"), False),
        ("edit_checks", "/tmp clone", edit(paths["tmp_clone"] / "a.py"), False),
        ("edit_checks", "symlink in /tmp to main checkout", edit(paths["tmp_link"] / "a.py"), True),
        ("bash_checks", "rm outside with stderr discarded", bash(f"rm {paths['loose']}/a 2>/dev/null"), False),
        ("bash_checks", "rm in main checkout with stderr discarded", bash("rm AGENTS.md 2>/dev/null"), True),
        ("bash_checks", "rm single-quoted digit before redirect", bash("rm '2'>/dev/null"), True),
        ("bash_checks", "rm double-quoted digit before redirect", bash('rm "2">/dev/null'), True),
        ("bash_checks", "rm backslash-escaped digit before redirect", bash(r"rm \2>/dev/null"), True),
        ("bash_checks", "stderr redirect into main checkout", bash("ls 2>a.py"), True),
        ("bash_checks", "python heredoc writes", bash("python3 - <<'EOF'\nfrom pathlib import Path\nPath('AGENTS.md').write_text('x')\nEOF"), True),
        ("bash_checks", "python heredoc reads", bash("python3 - <<'EOF'\nprint(open('AGENTS.md').read())\nEOF"), False),
        ("bash_checks", "python -c opens for write", bash("python3 -c \"open('a.py', 'w').write('x')\""), True),
        ("bash_checks", "python writes absolute path from elsewhere", bash(f"python3 -c \"open('{main}/a.py', 'w')\"", paths["loose"]), True),
        ("bash_checks", "python writes in linked worktree", bash("python3 -c \"open('a.py', 'w')\"", linked), False),
        ("edit_checks", "main checkout", edit(main / "hooks" / "x.py"), True),
        ("edit_checks", "linked worktree", edit(linked / "hooks" / "x.py"), False),
        ("edit_checks", "direct-main repo", edit(paths["direct"] / "hooks" / "x.py"), False),
        ("edit_checks", "ignored file", edit(main / "scratch.txt"), False),
        ("edit_checks", "repo without AGENTS.md", edit(paths["notes"] / "note.md"), False),
        ("edit_checks", "outside any repo", edit(paths["loose"] / "plan.md"), False),
        ("bash_checks", "agy add -A", agy("run_command", {"CommandLine": "git add -A"}), True),
        ("bash_checks", "agy for sleep loop", agy("run_command", {"CommandLine": "for i in 1 2; do sleep 5; done"}), True),
        ("bash_checks", "agy daemon wait loop", agy("run_command", {"CommandLine": wait_loop, "IsDaemon": True}), False),
        ("bash_checks", "agy add by path", agy("run_command", {"CommandLine": "git add -- hooks/x.py"}), False),
        ("bash_checks", "agy bare du", agy("run_command", {"CommandLine": "du -sh /tmp"}), True),
        ("bash_checks", "agy bare find", agy("run_command", {"CommandLine": "find . -type f"}), True),
        ("bash_checks", "agy for time loop", agy("run_command", {"CommandLine": "for i in 1 2 3; do time ls; done"}), True),
        ("bash_checks", "merged bash catches commit dash", bash("git commit -m 'fix: a \u2014 b' -- hooks/x.py"), True),
        ("bash_checks", "merged bash catches non-Conventional commit", bash("git commit -m 'Fix the bug' -- hooks/x.py"), True),
        ("bash_checks", "merged bash allows valid commit", bash("git commit -m 'fix: valid subject' -- hooks/x.py"), False),
        ("publish_checks", "agy dash in commit", agy("run_command", {"CommandLine": "git commit -m 'fix: a \u2014 b'"}), True),
        ("publish_checks", "agy T3 PR bad title", agy("call_mcp_tool", {"ServerName": "t3-code", "ToolName": "tool_call", "Arguments": {"name": "pull_request_create", "arguments": {"title": "Add x", "body": FULL_BODY}}}), True),
        ("publish_checks", "agy T3 PR valid", agy("call_mcp_tool", {"ServerName": "t3-code", "ToolName": "tool_call", "Arguments": {"name": "pull_request_create", "arguments": {"title": "fix: x", "body": FULL_BODY}}}), False),
        ("publish_checks", "agy non-publish MCP", agy("call_mcp_tool", {"ServerName": "t3-code", "ToolName": "tool_search", "Arguments": {"query": "pr"}}), False),
        ("edit_checks", "agy main checkout", agy("edit_file", {"Path": str(main / "hooks" / "x.py")}), True),
        ("edit_checks", "agy linked worktree", agy("edit_file", {"Path": str(linked / "hooks" / "x.py")}), False),
    ]


MODES = {"bash_checks": "bash", "publish_checks": "publish", "edit_checks": "edit"}


def ensure_binary() -> None:
    newest = max(src.stat().st_mtime for src in SOURCES)
    if BINARY.is_file() and BINARY.stat().st_mtime >= newest:
        return
    c_files = [str(src) for src in SOURCES if src.suffix == ".c"]
    subprocess.run(
        ["cc", "-O2", "-Wall", "-Wextra", "-Werror", "-o", str(BINARY), *c_files],
        check=True,
    )


def denied(hook: str, payload: dict) -> bool:
    result = subprocess.run(
        [str(BINARY), MODES[hook]],
        input=json.dumps(payload), capture_output=True, text=True, check=True,
    )
    if "toolCall" in payload:
        data = json.loads(result.stdout)
        assert data.get("decision") in ("allow", "deny"), f"invalid agy response: {result.stdout!r}"
        return data["decision"] == "deny"
    return bool(result.stdout) and json.loads(result.stdout)["hookSpecificOutput"]["permissionDecision"] == "deny"


def problems() -> list[str]:
    ensure_binary()
    with (
        tempfile.TemporaryDirectory(dir="/var/tmp") as directory,
        tempfile.TemporaryDirectory() as scratch,
        tempfile.TemporaryDirectory(dir="/tmp") as tmp_scratch,
    ):
        paths = repositories(
            Path(directory).resolve(), Path(scratch).resolve(), Path(tmp_scratch).resolve(),
        )
        return [
            f"hooks/{hook}: {name} should {'deny' if expected else 'allow'}"
            for hook, name, payload, expected in cases(paths)
            if denied(hook, payload) != expected
        ]


if __name__ == "__main__":
    found = problems()
    print("\n".join(found))
    sys.exit(1 if found else 0)
