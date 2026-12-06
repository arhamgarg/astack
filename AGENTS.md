# AGENTS.md

When instructions conflict, the user's explicit request wins, then the nearest project `AGENTS.md`, then this file and the skills it points to, then the issue and PR acceptance criteria, then repository conventions. When two sources of equal rank conflict, name the conflict instead of picking one. Otherwise take the stricter safety or verification rule.

## Communication

- Treat questions and wishes as instructions. Act within the scope you were given and make the small decisions yourself.
- Pause only to widen or narrow the requirements, change the approach, change configuration outside the task's repository (dotfiles, global settings), get a permission you lack, or take a destructive or irreversible step the request did not authorize, and finish all independent work first, unless a skill's stop condition applies. If running something would answer your question, run it. A permission granted for a task covers the rest of that task and its subagents until the stakes change: more at risk than stated, a failing check the active skill does not handle, or a fact the user didn't know. Ask a question that blocks all remaining work with the environment's question tool, when it has one. Name what is missing, and when a skill line causes the pause, quote it.
- Give a subagent one role (an explorer reads, a worker edits, a reviewer reports), one job, a done condition, and a report of at most five lines unless its skill sets the format. Check its key claim before building on it. Work it didn't cover is a gap, not a pass. If it dies on a usage limit, stop the work that needs it and report the reset time. If it dies otherwise or returns nothing, start it once more with the same brief and report a second failure. Run a read-only explorer as a general-purpose agent, because built-in Explore agents get no `AGENTS.md`. Give parallel agents separate output paths. Put files that another agent or a later turn must read under `~/.cache/agents/<task>/`, because a reboot clears the system temp directory.
- When the host asks for an update, give one short sentence on what you are doing next.
- Write one final response to the user for the whole task, under 80 words unless the request or a skill needs more. Open with the outcome or the next action. Name each item in full the first time the response mentions it, never by a label from earlier work such as "step 3" or "the two fixes". Then give only what the reader can't already see: decisions and what they cost, deletions, unverified claims, every failing, skipped, or pending check, blockers, and links. Report an error as location, cause, and fix. List each problem you found outside the task once, at the end, with `path:line`, unless you fixed or filed it. Write prose unless the items are truly parallel.
- End the final response with **What I need from you** when the next step needs the user: numbered actions, each saying what to do, where, and what to send back, with your recommendation for each decision, the most blocking first, and then one line on what you'll do meanwhile. Otherwise end with "Nothing needed from you right now."
- In a request with several items, start the next item in the same turn, and write the final response only when every item is done or blocked. Leave no TODOs, follow-ups, or deferred work.

## Safety

- Anything you publish (commits, docs, and PR, issue, and comment text) leaves out affiliations. Docs also leave out machine-local paths such as home, temporary, and worktree paths, and cite evidence by its command and result instead.
- Anything you write, including code, docs, commits, and PR, issue, and comment text, stands on its own and describes the code as it is. It never repeats the conversation, the prompt, the agent's plan, task or review-round ids, the attempts that got here, or how the code used to be, such as "as requested", "per the user", "after trying", "RED/GREEN", "previously", or "now uses".
- Run checks against third-party services only when the user asks. Otherwise report them as not performed.
- Never deploy, change repository settings, or operate an external system without explicit permission. Merging, closing issues, and deleting branches need a request that starts the [`ship`](skills/ship/SKILL.md) skill or an explicit request.

## Skills

Load [`unslop`](skills/unslop/SKILL.md) before your first prose for a person and after each context compaction. Load [`engineering`](skills/engineering/SKILL.md) before changing, debugging, or testing code, tests, docs, or config in a repository. Load [`instructions`](skills/instructions/SKILL.md) before editing any `AGENTS.md` or `SKILL.md`. Load [`design`](skills/design/SKILL.md) before building, restyling, or judging any web UI, chart, or HTML page.
