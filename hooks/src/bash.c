#include "hook.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const COMMIT_LONG_VALUES[] = {
    "--message", "--file", "--reuse-message", "--reedit-message", "--fixup", "--squash",
    "--author", "--date", "--template", "--trailer", "--cleanup", "--pathspec-from-file",
};
const size_t COMMIT_LONG_VALUES_LEN = sizeof(COMMIT_LONG_VALUES) / sizeof(COMMIT_LONG_VALUES[0]);

static bool is_loop_kw(const char *s) {
    return strcmp(s, "for") == 0 || strcmp(s, "while") == 0 || strcmp(s, "until") == 0;
}

static bool is_body_kw(const char *s) {
    return strcmp(s, "do") == 0 || strcmp(s, "then") == 0 ||
           strcmp(s, "else") == 0 || strcmp(s, "{") == 0;
}

static size_t head_offset(const StrVec *words) {
    size_t i = 0;
    while (i < words->len && is_body_kw(words->items[i])) {
        i++;
    }
    return i;
}

static bool has_zsh_modifier(const char *s) {
    for (size_t i = 0; s[i]; i++) {
        if (s[i] != '$') continue;
        if (i > 0 && (s[i - 1] == '\\' || s[i - 1] == '{')) continue;
        size_t j = i + 1;
        if (!isalpha((unsigned char)s[j]) && s[j] != '_') continue;
        j++;
        while (isalnum((unsigned char)s[j]) || s[j] == '_') j++;
        if (s[j] == ':' && isalpha((unsigned char)s[j + 1])) {
            return true;
        }
    }
    return false;
}

static double parse_sleep_seconds(const StrVec *w, size_t off) {
    if (off + 1 >= w->len) return -1.0;
    double total = 0.0;
    bool parsed = false;
    for (size_t i = off + 1; i < w->len; i++) {
        const char *arg = w->items[i];
        if (strcmp(arg, "--") == 0) continue;
        char *end = NULL;
        double val = strtod(arg, &end);
        if (end == arg || val < 0.0) return -1.0;
        double mult = 1.0;
        if (*end == 's' && end[1] == '\0') mult = 1.0;
        else if (*end == 'm' && end[1] == '\0') mult = 60.0;
        else if (*end == 'h' && end[1] == '\0') mult = 3600.0;
        else if (*end == 'd' && end[1] == '\0') mult = 86400.0;
        else if (*end != '\0') return -1.0;
        total += val * mult;
        parsed = true;
    }
    return parsed ? total : -1.0;
}

static void check_foreground_sleep(const CmdVec *cmds, const JsonVal *root, StrVec *reasons) {
    const JsonVal *args = tool_args(root);
    bool bg = is_antigravity(root)
        ? json_bool(json_get(args, "IsDaemon"))
        : json_bool(json_get(args, "run_in_background"));
    if (bg) return;
    bool loops = false;
    bool sleeps = false;
    bool long_sleep = false;
    for (size_t i = 0; i < cmds->len; i++) {
        const StrVec *w = &cmds->items[i].words;
        if (w->len == 0) continue;
        if (is_loop_kw(w->items[0])) loops = true;
        size_t off = head_offset(w);
        if (off < w->len && strcmp(path_base(w->items[off]), "sleep") == 0) {
            sleeps = true;
            if (parse_sleep_seconds(w, off) >= 5.0) long_sleep = true;
        }
    }
    if (loops && sleeps) {
        sv_push_dup(
            reasons,
            "A foreground wait loop holds the shell until the 600 s Bash timeout. Run it with `run_in_background: true` or the Monitor tool. A background task notifies you when it exits, so read its output then instead of polling it."
        );
    } else if (long_sleep) {
        sv_push_dup(
            reasons,
            "A foreground sleep of 5 s or longer stalls the shell. Wait for a background task notification, or run the command with `run_in_background: true`."
        );
    }
}

static bool bare_du(const CmdVec *cmds) {
    for (size_t i = 0; i < cmds->len; i++) {
        const StrVec *w = &cmds->items[i].words;
        size_t off = head_offset(w);
        if (off < w->len && strcmp(w->items[off], "du") == 0) {
            return true;
        }
    }
    return false;
}

static bool bare_find(const CmdVec *cmds) {
    for (size_t i = 0; i < cmds->len; i++) {
        const StrVec *w = &cmds->items[i].words;
        size_t off = head_offset(w);
        if (off < w->len && strcmp(w->items[off], "find") == 0) {
            return true;
        }
    }
    return false;
}

static bool timing_loop(const CmdVec *cmds) {
    bool loops = false;
    for (size_t i = 0; i < cmds->len; i++) {
        const StrVec *w = &cmds->items[i].words;
        if (w->len > 0 && is_loop_kw(w->items[0])) {
            loops = true;
            break;
        }
    }
    if (!loops) return false;
    for (size_t i = 0; i < cmds->len; i++) {
        const StrVec *w = &cmds->items[i].words;
        size_t off = head_offset(w);
        if (off + 1 < w->len && strcmp(path_base(w->items[off]), "time") == 0) {
            return true;
        }
    }
    return false;
}

static const char *const COPY_TOOLS[] = {"cp", "mv", "install", "ln", "rsync"};
static const char *const REMOVE_TOOLS[] = {"rm", "touch", "truncate", "unlink"};
static const char *const SCRIPT_RUNNERS[] = {"python", "node", "ruby", "perl", "bun", "deno"};
static const char *const WRITE_CALLS[] = {
    "write_text(", "write_bytes(", "writeFileSync(", "appendFileSync(", "File.write(",
    "shutil.copy", "shutil.move", "os.remove(", ".unlink(", "os.rename(",
};

static bool in_list(const char *s, const char *const *list, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (strcmp(s, list[i]) == 0) return true;
    }
    return false;
}

static bool is_runner(const char *head) {
    for (size_t i = 0; i < sizeof(SCRIPT_RUNNERS) / sizeof(SCRIPT_RUNNERS[0]); i++) {
        if (strncmp(head, SCRIPT_RUNNERS[i], strlen(SCRIPT_RUNNERS[i])) == 0) return true;
    }
    return false;
}

static bool is_flag(const char *s) {
    return s[0] == '-' && s[1] != '\0';
}

static void note_target(const char *cwd, const char *raw, bool must_exist, StrVec *tops) {
    if (!raw || !*raw || strchr(raw, '$') || strchr(raw, '`')) return;
    if (strchr(cwd, '$') || strchr(cwd, '`')) return;
    char *path = resolve_path(cwd, raw);
    if (must_exist && !is_regular_file(path)) return;
    char *top = NULL;
    if (main_checkout_target(path, &top) && !sv_has(tops, top)) {
        sv_push(tops, top);
    }
}

static bool in_place_flag(const StrVec *w, size_t start, const char *stops) {
    for (size_t i = start; i < w->len; i++) {
        const char *a = w->items[i];
        if (strcmp(a, "--") == 0) break;
        if (strncmp(a, "--in-place", 10) == 0) return true;
        if (a[0] != '-' || a[1] == '-') continue;
        for (const char *c = a + 1; *c && !strchr(stops, *c); c++) {
            if (*c == 'i') return true;
        }
    }
    return false;
}

static bool opens_for_write(const char *s) {
    for (const char *p = strstr(s, "open("); p; p = strstr(p + 5, "open(")) {
        for (const char *q = p + 5; *q && *q != ')' && *q != '\n'; q++) {
            if ((*q == '\'' || *q == '"') && strchr("wax", q[1]) && q[1]) return true;
            if ((*q == '\'' || *q == '"') && q[1] == 'r' && q[2] == '+') return true;
        }
    }
    for (size_t i = 0; i < sizeof(WRITE_CALLS) / sizeof(WRITE_CALLS[0]); i++) {
        if (strstr(s, WRITE_CALLS[i])) return true;
    }
    return false;
}

static void script_targets(const Command *cmd, size_t off, StrVec *tops) {
    const StrVec *w = &cmd->words;
    const char *script = NULL;
    for (size_t i = off + 1; i + 1 < w->len; i++) {
        if (strcmp(w->items[i], "-c") == 0 || strcmp(w->items[i], "-e") == 0) {
            script = w->items[i + 1];
            break;
        }
    }
    if (!script) script = cmd->stdin_text;
    if (!script || !opens_for_write(script)) return;
    note_target(cmd->cwd, "-", false, tops);
    for (const char *p = script; *p; p++) {
        if ((*p != '\'' && *p != '"') || (p[1] != '/' && !(p[1] == '~' && p[2] == '/'))) continue;
        const char *end = p + 1;
        while (*end && *end != *p && *end != '\n') end++;
        if (*end != *p) continue;
        char *lit = xstrndup(p + 1, (size_t)(end - p - 1));
        note_target(cmd->cwd, lit, false, tops);
        p = end;
    }
}

static void main_checkout_writes(const CmdVec *cmds, StrVec *reasons) {
    StrVec tops;
    sv_init(&tops);
    for (size_t i = 0; i < cmds->len; i++) {
        const Command *cmd = &cmds->items[i];
        const StrVec *w = &cmd->words;
        for (size_t r = 0; r < cmd->redirects.len; r++) {
            note_target(cmd->cwd, cmd->redirects.items[r], false, &tops);
        }
        size_t off = head_offset(w);
        if (off >= w->len) continue;
        const char *head = path_base(w->items[off]);
        bool sed = strcmp(head, "sed") == 0 || strcmp(head, "gsed") == 0;
        bool perl = strcmp(head, "perl") == 0;
        if (sed || perl) {
            if (in_place_flag(w, off + 1, sed ? "" : "eEMmIxlCd0")) {
                for (size_t j = off + 1; j < w->len; j++) {
                    if (!is_flag(w->items[j])) note_target(cmd->cwd, w->items[j], true, &tops);
                }
                continue;
            }
        }
        if (strcmp(head, "tee") == 0 || in_list(head, REMOVE_TOOLS, sizeof(REMOVE_TOOLS) / sizeof(REMOVE_TOOLS[0]))) {
            for (size_t j = off + 1; j < w->len; j++) {
                if (!is_flag(w->items[j])) note_target(cmd->cwd, w->items[j], false, &tops);
            }
        } else if (in_list(head, COPY_TOOLS, sizeof(COPY_TOOLS) / sizeof(COPY_TOOLS[0]))) {
            for (size_t j = w->len; j > off + 1; j--) {
                if (!is_flag(w->items[j - 1])) {
                    note_target(cmd->cwd, w->items[j - 1], false, &tops);
                    break;
                }
            }
        } else if (is_runner(head)) {
            script_targets(cmd, off, &tops);
        }
    }
    for (size_t t = 0; t < tops.len; t++) {
        main_checkout_reasons(tops.items[t], reasons);
    }
}

static bool has_unmerged_commits(const char *cwd, const char *branch) {
    int rc = 1;
    const char *head_args[] = {"rev-parse", "--abbrev-ref", "origin/HEAD", NULL};
    char *base = run_git_output(cwd, head_args, &rc);
    if (rc != 0 || !*base) base = xstrdup("origin/main");
    const char *cherry_args[] = {"cherry", base, branch, NULL};
    char *out = run_git_output(cwd, cherry_args, &rc);
    return rc != 0 || out[0] == '+' || strstr(out, "\n+") != NULL;
}

static void check_discarding_git(const char *sub, const char *const *args, size_t argc, const char *cwd, StrVec *reasons) {
    ParsedOpts opts;
    parse_options(args, argc, "", NULL, 0, &opts);
    bool dot = sv_has(&opts.positionals, ".") || sv_has(&opts.positionals, "./");
    if (strcmp(sub, "reset") == 0 && sv_has(&opts.flags, "--hard")) {
        sv_push_dup(reasons, "`git reset --hard` discards uncommitted work. Commit or stash it first, or ask the user to run it.");
    }
    if (strcmp(sub, "clean") == 0 && (sv_has(&opts.flags, "-f") || sv_has(&opts.flags, "--force"))) {
        sv_push_dup(reasons, "`git clean -f` deletes untracked files for good. List them with `git clean -n` and ask the user to run it.");
    }
    if (dot && (strcmp(sub, "checkout") == 0 ||
                (strcmp(sub, "restore") == 0 && (!sv_has(&opts.flags, "--staged") || sv_has(&opts.flags, "--worktree"))))) {
        sv_push_dup(reasons, "Checking out or restoring `.` discards every uncommitted change. Name the files to restore, or ask the user to run it.");
    }
    bool force_delete = sv_has(&opts.flags, "-D") ||
        ((sv_has(&opts.flags, "-d") || sv_has(&opts.flags, "--delete")) &&
         (sv_has(&opts.flags, "-f") || sv_has(&opts.flags, "--force")));
    if (strcmp(sub, "branch") == 0 && force_delete) {
        for (size_t i = 0; i < opts.positionals.len; i++) {
            if (has_unmerged_commits(cwd, opts.positionals.items[i])) {
                sv_push_dup(reasons, "`git branch -D` would delete commits that `git cherry` does not find on the remote's base branch. Push or merge them first, or ask the user to delete the branch.");
                break;
            }
        }
    }
}

static void check_git_command(const Command *cmd, StrVec *reasons) {
    const char *sub = NULL;
    const char *const *args = NULL;
    size_t argc = 0;
    char *cwd = NULL;
    if (!parse_git_command(cmd, &sub, &args, &argc, &cwd)) {
        return;
    }
    check_discarding_git(sub, args, argc, cwd, reasons);
    if (strcmp(sub, "worktree") == 0 && argc >= 1 && strcmp(args[0], "add") == 0) {
        sv_push_dup(
            reasons,
            "Create worktrees with `git -C <main checkout> cow-worktree add -b <branch> <path> <remote>/<base>`, not `git worktree add`."
        );
    }
    for (size_t i = 0; i < argc; i++) {
        if (strcmp(args[i], "--no-verify") == 0) {
            sv_push_dup(
                reasons,
                "`--no-verify` skips the repository's hooks. Fix what the hook reports and run the command without it."
            );
            break;
        }
    }
    if (strcmp(sub, "add") == 0) {
        ParsedOpts opts;
        parse_options(args, argc, "", NULL, 0, &opts);
        if (sv_has(&opts.flags, "-A") || sv_has(&opts.flags, "--all") ||
            sv_has(&opts.positionals, ".") || sv_has(&opts.positionals, "./")) {
            sv_push_dup(
                reasons,
                "Stage by path with `git add -- <paths>` or `git commit -- <paths>`, not `git add -A` or `git add .`."
            );
        }
    }
    if (strcmp(sub, "commit") == 0) {
        ParsedOpts opts;
        parse_options(args, argc, "mFCct", COMMIT_LONG_VALUES, COMMIT_LONG_VALUES_LEN, &opts);
        if (sv_has(&opts.flags, "-a") || sv_has(&opts.flags, "--all")) {
            sv_push_dup(
                reasons,
                "Stage by path with `git commit -- <paths>`, not `git commit -a`."
            );
        }
        if (sv_has(&opts.flags, "-n")) {
            sv_push_dup(
                reasons,
                "`git commit -n` skips the repository's hooks. Fix what the hook reports and commit without it."
            );
        }
    }
}

void run_bash_checks(const JsonVal *root, const CmdVec *cmds, StrVec *reasons) {
    char *unquoted = without_quoted_heredocs(command_text(root));
    if (has_zsh_modifier(unquoted)) {
        sv_push_dup(reasons, "zsh reads $var:x as a history modifier. Write ${var}:path instead.");
    }
    check_foreground_sleep(cmds, root, reasons);
    if (bare_du(cmds)) {
        sv_push_dup(
            reasons,
            "Use `dua aggregate <path>` (or `dua <path>`) instead of `du` for parallel disk sizing. Use `/usr/bin/du` when POSIX `du` flags are required."
        );
    }
    if (bare_find(cmds)) {
        sv_push_dup(
            reasons,
            "Use `fd` instead of `find` for parallel file search. Use `/usr/bin/find` when POSIX `find` flags such as `-exec`, `-mtime`, `-size`, or `-delete` are required."
        );
    }
    if (timing_loop(cmds)) {
        sv_push_dup(
            reasons,
            "Use `hyperfine --warmup 1 --runs <n> '<cmd>'` instead of a manual `time` loop."
        );
    }
    for (size_t i = 0; i < cmds->len; i++) {
        check_git_command(&cmds->items[i], reasons);
    }
    main_checkout_writes(cmds, reasons);
}
