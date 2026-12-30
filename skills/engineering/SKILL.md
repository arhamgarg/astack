---
name: engineering
description: Use before the first edit to any file in a repository, even a one-line fix or a change made while answering a question, and before debugging or testing code there, including as a subagent that edits files.
---

# Engineering

## Working principles

Build complex things as simply as possible. In every problem, look for complexity to remove before adding any.

A small change touches one file and fewer than 50 lines. A small Standard-risk change starts no reviewer or diagnosis subagent unless the project requires a review.

1. **Start with the goal.** On a long or multi-step task, restate the goal, the problem behind it, and your assumptions in your thinking before the first tool call, and again after an interruption or a new instruction. Say so if a simpler approach exists. Before a non-trivial plan, make the strongest evidence-based case against it and push back if it holds. Weigh the cost to the user, the next developer, and the next agent.
2. **Debug from a counterexample.** State the violated property and reproduce the bug with a failing behaviour check or a model trace tied to the code. Test falsifiable hypotheses, most likely first. After a restart, suspect stale persisted state first. A fix needs an unbroken causal chain from trigger to symptom, each link cited as `path:line`. When an approach fails twice, find the root cause before trying a third. If two diagnoses leave the cause unknown, give the [reviewer model](../review/SKILL.md) a read-only diagnosis job at high effort, with no forked context: the symptom, both attempts and their evidence, and the code paths, asking for a root-cause hypothesis and the check that confirms it. You keep the fix. If that fails too, stop and report.
3. **Keep it simple.** Write the least code that solves the problem clearly. Before locking a new or refactored module interface, sketch at least two distinct designs. Compare them on interface size and locality, then pick the deeper one. No unrequested features and no abstraction for single-use code: duplicate a few lines until the pattern is proven. Every new option has a current caller and a documented default. A recurring workaround, growing special cases, type escape hatches, or callers that must know internal rules mean the design is wrong, so rework it. Validate a value once, at the boundary that owns it, and trust its type after that. Don't write a check or fallback that costs more than the case it guards, and guard an unlikely edge case only after reporting its failure mode, likelihood, and cost as a decision.
4. **Change only what the request needs.** Every changed line traces to the request or to a standing rule. Match the existing style and leave nearby code alone. Remove only what your change orphaned. When unsure, keep it and ask. Mention dead code you find, and delete it only when asked.
5. **Fail loudly.** No fallback that hides invalid state. Fail explicitly and keep the original error and its context. Catch an exception only to recover, add context, or translate it at a system boundary. Exit codes, statuses, and return values say what actually happened.
6. **Replace, don't shadow.** Migrate every caller and remove the old path in the same change. Keep backward compatibility only for a consumer that needs it.
7. **Define done first.** Turn each task into a goal you can verify and name the check that proves it. State the invariants, preconditions, and postconditions before implementation. Name the evidence that establishes each property and its limits. For a refactor, confirm the tests pass before and after. Loop until the check passes. For a repetitive edit or analysis, write a script you can rerun, do one unit by hand first, and run the script everywhere only once it reproduces that unit exactly. When the user corrects a mistake, add a check (a type, lint, test, or script) that catches it, and its error names the supported path. Add instruction text only when no check can express the rule. Time costs something, so take the shortest path to a verified result and run independent checks in parallel.

## Standing rules

- No comments. Source files have no comments or docstrings in any language. The only `#` or `//` lines are shebangs and tool pragmas (`noqa`, `type: ignore`, `isort`, `pragma`, `fmt`). Put what a comment would say in a name, a type, a test, or the PR description, and put user-facing help in the framework's help argument. Remove every comment in a file you edit.
- No new Markdown files. Put what a new document would say in a name, a type, a test, a lint rule, CLI help, or the commit message or PR body, or edit the existing document it belongs in. Only `AGENTS.md`, `SKILL.md`, `README.md`, and files in temporary directories may be created.
- For Python, use Astral's tools only: `uv`, `ruff`, and `ty`. Report `ty` gaps rather than switching type checkers.
- Reach for the standard library and existing dependencies first. Add a maintained library only when it meets the requirements, security included, and reduces the total work once integration and maintenance count. Prefer its extension points to a fork. When API behaviour is unclear, read the official docs or the installed source for the pinned version, cite the file and line or the versioned docs URL for each claim, and never upgrade to match a newer example.
- For performance, first measure where the workload spends its time and change the part that costs most. Look for an algorithmic change (a closed form, an incremental update, a lower complexity class) before tuning code. Use `hyperfine` for CLI timing comparisons. A performance claim needs before and after numbers with the run count, the spread, the limiting resource, and proof the measured work actually ran.
- Keep source files at or under 500 lines unless the project sets its own limit. Tests, docs, and config are exempt. Never leave a file over the limit or grow one that already is. Split it first, in its own commit.
- Start every task that edits a code repository in a new linked worktree at `<parent of main checkout>/.worktrees/<repository name>/<branch with / as ->` from the remote's base branch (`git -C <main checkout> cow-worktree add -b <branch> <path> <remote>/<base>`), unless the environment already made one for the task. In a repository with a `.direct-main` file at its root, edit and commit directly on `main` with no worktree, branch, or pull request. When the user names a branch to commit on, work where that branch is checked out, or add a worktree for it (`git -C <main checkout> cow-worktree add <path> <branch>`) when none has it. Otherwise never edit files in the main checkout or reuse another task's worktree. Report the worktree path and branch in the final response.
- Before the final response, remove each worktree and local branch the task created, except an open PR's, when the worktree is clean and every commit reaches the base branch or a pushed branch, directly or as the same patch (`git cherry <that branch> <task branch>` prints no `+` line). Report each one you keep and why.

## Writing about code

These rules add to the [`unslop`](../unslop/SKILL.md) skill for text about code.

- Write the real symbol, file, flag, or command, not a synonym or a description, and put it in code font.
- A commit message is one subject line with no body. Add a trailer only when the project requires one.
- A PR description is a briefing a reviewer reads in under a minute. Link logs, SHA lists, and metric tables the reader can open instead of pasting them.
- A count or tree is true at the commit that adds it and comes with the command that regenerates it.

## Testing

- State the contract first, then choose evidence using the escalation ladder in the [`verify`](../verify/SKILL.md) skill when it applies. A failing example test is not required before every implementation. For a bug fix, capture a counterexample before changing behaviour and confirm the fix removes it. Build one behaviour end to end before starting the next.
- Keep behaviour tests for regressions, integration, and model-to-code agreement. Prefer property-based tests over example lists when a general rule defines the behaviour. Use them when proof costs more than it resolves, and report the property as tested, not proved. For end-to-end tests, choose a realistic (medium-to-hard) scenario that exercises the risk, never the simplest one. When testing a unit alone, list every way it can fail before writing the code.
- When a change has a UI, run its browser tests, and when the host allows browser use, open it and try to break it: empty input, double submit, refresh mid-action.
- Test behaviour, not implementation: assert what a caller observes through the public interface, so a refactor that keeps behaviour keeps every test passing. Write or keep a test only when it pins behaviour no other test pins, either a realistic regression or an acceptance criterion. No tautological or change-detector tests. Add a regression test for a bug fix only when the behaviour tests have a real gap. Skip new examples that only repeat a machine-checked property when current evidence also establishes model-to-code agreement. Delete an existing test only with evidence that its protection is gone, duplicated, or ineffective. A proof of a separate model alone does not establish duplication.
- Never edit an expected output to make a test pass. Inspect the stored artifacts when you change the state they capture.
- End every end-to-end run with a repeatable artifact, the command and its output, that proves each acceptance criterion.

## Verification

The project `AGENTS.md` names the setup command, the fast gate, the full gate, the QA gate, and which changes need QA. Without a project `AGENTS.md`, take them, and any risk rules and domain checklists, from configuration and CI. If CI runs the full gate, the full gate means that CI check passing on the pushed head. A host step that runs `/verify` before a commit means the project's fast gate, not the formal [`verify`](../verify/SKILL.md) skill.

| Change | Verification |
|---|---|
| Documentation only | `git diff --check`, and every command, link, and claim checked. Add the fast gate if instructions, examples, config, CI, or executable docs changed. |
| Standard code | The narrowest relevant property check, proof, or behaviour test while editing, then the fast gate. Add the full gate only when it is required. |
| High or Critical risk, as the [review skill](../review/SKILL.md) defines it | An end-to-end test of the risk and the fast gate. Add the full gate only when it is required. For Critical logic, also apply `verify` and retain one independent review. |
| Changes the project sends to QA | All of the above plus the QA gate. Open and inspect the generated artifacts. |
| External-service behaviour | Every local check. |

The full gate is required when the project's `AGENTS.md`, a merge check, or the user demands it for that change, or when the fast gate and affected tests can't cover what changed. Run it once, on the finished change, and name the reason. While editing, run only the tests for the code you touched.

An interrupted, skipped, stale, or partial run is not a pass. Fix the failures your change caused and run again. Show evidence before you blame infrastructure. A remote result doesn't replace inspecting artifacts, and a local pass doesn't excuse a failing required remote check, except under the approval-evidence bootstrap in the [`ship`](../ship/SKILL.md) skill's step 9. Repeat or widen tests only when new changes, failures, or open questions call for it. Send long output to a file and read it with `rg` or `tail`, never whole.
