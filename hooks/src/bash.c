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

static bool foreground_wait_loop(const CmdVec *cmds, const JsonVal *root) {
    const JsonVal *args = tool_args(root);
    bool bg = is_antigravity(root)
        ? json_bool(json_get(args, "IsDaemon"))
        : json_bool(json_get(args, "run_in_background"));
    if (bg) return false;
    bool loops = false;
    bool sleeps = false;
    for (size_t i = 0; i < cmds->len; i++) {
        const StrVec *w = &cmds->items[i].words;
        if (w->len == 0) continue;
        if (is_loop_kw(w->items[0])) loops = true;
        if (strcmp(w->items[0], "sleep") == 0) sleeps = true;
        if (w->len >= 2 && is_body_kw(w->items[0]) && strcmp(w->items[1], "sleep") == 0) {
            sleeps = true;
        }
    }
    return loops && sleeps;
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

static void check_git_command(const Command *cmd, StrVec *reasons) {
    const char *sub = NULL;
    const char *const *args = NULL;
    size_t argc = 0;
    char *cwd = NULL;
    if (!parse_git_command(cmd, &sub, &args, &argc, &cwd)) {
        return;
    }
    (void)cwd;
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
    if (foreground_wait_loop(cmds, root)) {
        sv_push_dup(
            reasons,
            "A foreground wait loop holds the shell until the 600 s Bash timeout. Run it with `run_in_background: true` or the Monitor tool. A background task notifies you when it exits, so read its output then instead of polling it."
        );
    }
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
}
