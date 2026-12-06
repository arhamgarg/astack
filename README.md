# astack

The agent instructions, skills and hooks I use every day.

## Instructions

[`AGENTS.md`](AGENTS.md) holds the rules for every session: communication, safety, and when to load `unslop`, `engineering`, `instructions`, and `design`.

## Skills

| Skill | Say | What it does |
|---|---|---|
| [`ship`](skills/ship/SKILL.md) | "ship the next issue" | Takes a GitHub issue to a merged PR: branch, fix, checks, independent review, merge, and cleanup. |
| [`review`](skills/review/SKILL.md) | "review this PR" | Reviews a PR, branch, commit, or diff for bugs and merge safety, ranked by risk. |
| [`audit`](skills/audit/SKILL.md) | "audit this" | Finds tech debt and architecture problems with `path:line` evidence, and files issues when asked. |
| [`verify`](skills/verify/SKILL.md) | "prove this invariant" | Checks a property with contracts, property tests, model checking, or a Lean proof. |
| [`guardrails`](skills/guardrails/SKILL.md) | "add guardrails to this repo" | Copies eleven mechanical checks into a repo, such as no comments, Markdown that may only shrink, reviewed suppressions, and Conventional Commits subjects, and sets up ruff API bans and import layer contracts. |
| [`design`](skills/design/SKILL.md) | "design a page" | Ranks the user, the host and the project's design system above its reference, builds small changes itself or hands a new page to a builder, and checks the result against hard rules for contrast, keyboard use and motion. |
| [`engineering`](skills/engineering/SKILL.md) | (automatic) | Working rules for code: the simplest fix, no comments, behaviour tests, and the checks each change needs. |
| [`unslop`](skills/unslop/SKILL.md) | (automatic) | Rules for plain prose: no AI vocabulary, no dashes, and one idea per sentence. |
| [`instructions`](skills/instructions/SKILL.md) | (automatic) | Rules for writing and pruning `AGENTS.md` and `SKILL.md` files. |

Some skills call others. Install the ones they need too:

- `ship` uses `review`, `audit`, and `engineering`.
- `audit` uses `review`.
- `review` uses `verify`.
- `engineering` uses `review`, `verify`, `ship`, and `unslop`.

## Hooks

| Hook | Runs on | What it does |
|---|---|---|
| [`bash_checks.py`](hooks/bash_checks.py) | every Bash command | Refuses zsh's `$var:x` history modifier, `git add -A`, `git add .`, `git commit -a`, `--no-verify`, `git commit -n`, `git worktree add` (use `git cow-worktree add`), and a force push to the default branch. |
| [`publish_checks.py`](hooks/publish_checks.py) | every Bash command, and the T3 PR and issue tools | Reads the text of `git commit`, of `gh pr` and `gh issue` create, edit, comment, and review, and of the T3 tools' `title`, `body`, and `comment` fields. Refuses en and em dashes and machine-local paths such as `/Users/`, `/tmp/`, and `.worktrees/` everywhere. In a repository with an `AGENTS.md` at its root, it also refuses a commit subject or PR title that is not Conventional Commits, and a PR body without the `ship` sections in order. |
| [`edit_checks.py`](hooks/edit_checks.py) | every Edit, Write, MultiEdit, and NotebookEdit call | Refuses an edit to a file that git does not ignore in the main checkout of a repository with an `AGENTS.md` at its root, and names the `git cow-worktree add` command for a linked worktree. Repositories without an `AGENTS.md`, ignored files, and paths outside any repository are allowed. |

## Install

```bash
git clone https://github.com/arhamgarg/astack
cp -R astack/skills/* ~/.claude/skills/
cp astack/AGENTS.md ~/.claude/CLAUDE.md
cp -R astack/skills/* ~/.codex/skills/
cp astack/AGENTS.md ~/.codex/AGENTS.md
```

To install the hooks, copy them and register each one in `~/.claude/settings.json`. `publish_checks.py` and `edit_checks.py` import `bash_checks.py`, so keep all three in one folder:

```bash
mkdir -p ~/.claude/hooks
cp astack/hooks/*.py ~/.claude/hooks/
```

```json
{
  "hooks": {
    "PreToolUse": [
      {
        "matcher": "Bash",
        "hooks": [
          { "type": "command", "command": "python3 $HOME/.claude/hooks/bash_checks.py", "timeout": 10 },
          { "type": "command", "command": "python3 $HOME/.claude/hooks/publish_checks.py", "timeout": 10 }
        ]
      },
      {
        "matcher": "mcp__t3-code__(pull_request_create|pull_request_update|pull_request_respond|create_issue|comment_on_issue)",
        "hooks": [{ "type": "command", "command": "python3 $HOME/.claude/hooks/publish_checks.py", "timeout": 10 }]
      },
      {
        "matcher": "Edit|Write|MultiEdit|NotebookEdit",
        "hooks": [{ "type": "command", "command": "python3 $HOME/.claude/hooks/edit_checks.py", "timeout": 10 }]
      }
    ]
  }
}
```

## Requirements

- An authenticated [GitHub CLI](https://cli.github.com) (`gh`) for `ship`, and for `audit` when it files issues.
- Subagents for `design`, and for the reviewer that `ship` starts.
- `uv`, `ruff`, and `ty` for Python work under `engineering`.
- [`git-cow-worktree`](https://github.com/josharian/git-cow-worktree) on `PATH` for the worktrees `engineering` creates (`go install github.com/josharian/git-cow-worktree@latest`).
- Lean 4 or Dafny for proofs in `verify`, when a property needs one.
- Python 3.11 or later for the `guardrails` checks and the hooks in [`hooks/`](hooks), and gitleaks 8.30.1 or later for the secret scan in `guardrails`.

## Make them yours

These are starting points. Edit them. Put personal settings in your project's `AGENTS.md`, which overrides the global one, so you can update the skills without losing them.

Run `python3 check.py` before committing. [`check.py`](check.py) flags dashes, broken relative links, `SKILL.md` frontmatter whose name differs from its directory, and descriptions containing `: `, which strict YAML rejects. It also runs [`hooks/test_hooks.py`](hooks/test_hooks.py), which feeds each hook allowed and denied inputs against temporary git repositories.

## License

[AGPL-3.0](LICENSE)
