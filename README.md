# astack

The agent instructions, skills and hooks I use every day.

## Instructions

[`AGENTS.md`](AGENTS.md) holds the rules for every session: communication, safety, and when to load `unslop`, `engineering`, `instructions`, and `design`.

## Skills

| Skill | Say | What it does |
|---|---|---|
| [`ship`](skills/ship/SKILL.md) | "ship the next issue" | Takes a GitHub issue to a merged PR with review and cleanup. |
| [`review`](skills/review/SKILL.md) | "review this PR" | Reviews a PR, branch, commit, or diff for bugs and merge safety. |
| [`audit`](skills/audit/SKILL.md) | "audit this" | Audits code for tech debt with `path:line` evidence and files issues when asked. |
| [`verify`](skills/verify/SKILL.md) | "prove this invariant" | Proves or checks invariants with contracts, property tests, model checking, or Lean. |
| [`guardrails`](skills/guardrails/SKILL.md) | "add guardrails to this repo" | Installs eleven mechanical repo checks, ruff API bans, and import layer contracts. |
| [`design`](skills/design/SKILL.md) | "design a page" | Designs and checks web UIs and charts for contrast, keyboard use, and motion. |
| [`engineering`](skills/engineering/SKILL.md) | (automatic) | Coding, testing, performance, and verification rules. |
| [`unslop`](skills/unslop/SKILL.md) | (automatic) | Plain technical prose with no AI filler or dashes. |
| [`instructions`](skills/instructions/SKILL.md) | (automatic) | Rules for writing and pruning `AGENTS.md` and `SKILL.md`. |

Some skills call others. Install the ones they need too:

- `ship` uses `review`, `audit`, and `engineering`.
- `audit` uses `review`.
- `review` uses `verify`.
- `engineering` uses `review`, `verify`, `ship`, and `unslop`.

## Hooks

The hooks live in [`hooks/src/`](hooks/src) and compile to a single native binary `hooks/guard` (`cc -O2 -o hooks/guard hooks/src/*.c`).

| Mode | Runs on | What it does |
|---|---|---|
| `guard bash` | Bash commands | Refuses `$var:x` modifiers, foreground wait loops, bare `du` (`dua`), bare `find` (`fd`), `time` loops (`hyperfine`), `git add -A` and `.`, `git commit -a` and `-n`, `--no-verify`, and `git worktree add` (`git cow-worktree add`), plus `publish` checks on `git commit` and `gh`. |
| `guard publish` | T3 PR and issue tools | Refuses en and em dashes and local paths (`/Users/`, `/tmp/`, `.worktrees/`). In repos with `AGENTS.md`, requires Conventional Commits subjects and ordered `ship` PR sections. |
| `guard edit` | File edits | Refuses edits to tracked files in the main checkout of repos with `AGENTS.md`, pointing to `git cow-worktree add`. |

## Install

```bash
git clone https://github.com/arhamgarg/astack
cp -R astack/skills/* ~/.claude/skills/
cp astack/AGENTS.md ~/.claude/CLAUDE.md
cp -R astack/skills/* ~/.codex/skills/
cp astack/AGENTS.md ~/.codex/AGENTS.md
```

To install the hooks, compile `guard` and register it in `~/.claude/settings.json`:

```bash
mkdir -p ~/.claude/hooks
cc -O2 -Wall -Wextra -Werror -o ~/.claude/hooks/guard astack/hooks/src/*.c
```

```json
{
  "hooks": {
    "PreToolUse": [
      {
        "matcher": "Bash",
        "hooks": [
          { "type": "command", "command": "$HOME/.claude/hooks/guard bash", "timeout": 10 }
        ]
      },
      {
        "matcher": "mcp__t3-code__(pull_request_create|pull_request_update|pull_request_respond|create_issue|comment_on_issue)",
        "hooks": [{ "type": "command", "command": "$HOME/.claude/hooks/guard publish", "timeout": 10 }]
      },
      {
        "matcher": "Edit|Write|MultiEdit|NotebookEdit",
        "hooks": [{ "type": "command", "command": "$HOME/.claude/hooks/guard edit", "timeout": 10 }]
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
- A C compiler (`cc`) to build the hooks in [`hooks/src/`](hooks/src), Python 3.11 or later for [`check.py`](check.py) and the `guardrails` checks, and gitleaks 8.30.1 or later for the secret scan in `guardrails`.

## Make them yours

These are starting points. Edit them. Put personal settings in your project's `AGENTS.md`, which overrides the global one, so you can update the skills without losing them.

Run `python3 check.py` before committing. [`check.py`](check.py) flags dashes, broken relative links, `SKILL.md` frontmatter whose name differs from its directory, and descriptions containing `: `, which strict YAML rejects. It also runs [`hooks/test_hooks.py`](hooks/test_hooks.py), which feeds each hook allowed and denied inputs against temporary git repositories.

## License

[AGPL-3.0](LICENSE)
