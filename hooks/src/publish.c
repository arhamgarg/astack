#include "hook.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const PR_SECTIONS[] = {
    "Summary", "Acceptance criteria", "Key files", "Risks and limitations",
    "Verification", "External checks", "Independent review",
};
static const size_t PR_SECTIONS_LEN = sizeof(PR_SECTIONS) / sizeof(PR_SECTIONS[0]);

static const char *const GH_LONG_VALUES[] = {"--title", "--body", "--body-file"};

static const char *const T3_PR_CREATE = "mcp__t3-code__pull_request_create";
static const char *const T3_PR_UPDATE = "mcp__t3-code__pull_request_update";

static bool is_t3_text_tool(const char *name) {
    if (!name) return false;
    return strcmp(name, T3_PR_CREATE) == 0 ||
           strcmp(name, T3_PR_UPDATE) == 0 ||
           strcmp(name, "mcp__t3-code__pull_request_respond") == 0 ||
           strcmp(name, "mcp__t3-code__create_issue") == 0 ||
           strcmp(name, "mcp__t3-code__comment_on_issue") == 0;
}

static bool is_gh_text(const char *s1, const char *s2) {
    if (strcmp(s1, "pr") == 0) {
        return strcmp(s2, "create") == 0 || strcmp(s2, "edit") == 0 ||
               strcmp(s2, "comment") == 0 || strcmp(s2, "review") == 0;
    }
    if (strcmp(s1, "issue") == 0) {
        return strcmp(s2, "create") == 0 || strcmp(s2, "edit") == 0 ||
               strcmp(s2, "comment") == 0;
    }
    return false;
}

static bool has_dash(const char *s) {
    for (size_t i = 0; s[i]; i++) {
        if ((unsigned char)s[i] == 0xE2 &&
            (unsigned char)s[i + 1] == 0x80 &&
            ((unsigned char)s[i + 2] == 0x93 || (unsigned char)s[i + 2] == 0x94)) {
            return true;
        }
    }
    return false;
}

static bool is_path_prefix_boundary(char prev) {
    return !isalnum((unsigned char)prev) && prev != '_' && prev != '.' && prev != '~';
}

static bool is_path_stop(char c) {
    return isspace((unsigned char)c) || c == '`' || c == '\'' || c == '"' || c == ')';
}

static bool is_worktree_stop(char c) {
    return isspace((unsigned char)c) || c == '`' || c == '\'' || c == '"' || c == '(';
}

static char *find_local_path(const char *s) {
    static const char *const PREFIXES[] = {
        "/Users/", "/home/", "/private/", "/tmp/", "/var/folders/"
    };
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '/' && (i == 0 || is_path_prefix_boundary(s[i - 1]))) {
            for (size_t p = 0; p < 5; p++) {
                size_t plen = strlen(PREFIXES[p]);
                if (strncmp(s + i, PREFIXES[p], plen) == 0) {
                    size_t end = i + plen;
                    while (s[end] && !is_path_stop(s[end])) end++;
                    return xstrndup(s + i, end - i);
                }
            }
        }
        if (s[i] == '.' && strncmp(s + i, ".worktrees/", 11) == 0) {
            size_t start = i;
            while (start > 0 && !is_worktree_stop(s[start - 1])) start--;
            size_t end = i + 11;
            while (s[end] && !is_path_stop(s[end])) end++;
            return xstrndup(s + start, end - start);
        }
    }
    return NULL;
}

static void check_text_problems(const char *text, StrVec *reasons) {
    if (has_dash(text)) {
        sv_push_dup(reasons, "Published text has an en or em dash. Use a comma or a period.");
    }
    char *local = find_local_path(text);
    if (local) {
        StrBuf msg;
        sb_init(&msg);
        sb_push_str(&msg, "Published text names the machine-local path `");
        sb_push_str(&msg, local);
        sb_push_str(&msg, "`. Cite evidence by its command and result.");
        sv_push(reasons, sb_take(&msg));
    }
}

static bool uses_rules(const char *cwd) {
    char *top = find_repo_root(cwd, NULL);
    if (!top) return false;
    char *agents = path_join(top, "AGENTS.md");
    return is_regular_file(agents);
}

static bool is_conventional_subject(const char *s) {
    if (!s || !(s[0] >= 'a' && s[0] <= 'z')) return false;
    size_t i = 1;
    while ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-') {
        i++;
    }
    if (s[i] == '(') {
        i++;
        size_t start = i;
        while (s[i] && s[i] != ')' && s[i] != '(' && s[i] != '\n') i++;
        if (i == start || s[i] != ')') return false;
        i++;
    }
    if (s[i] == '!') i++;
    if (s[i] != ':' || s[i + 1] != ' ') return false;
    i += 2;
    if (!s[i] || isspace((unsigned char)s[i])) return false;
    while (s[i]) {
        if (s[i] == '\n') return false;
        i++;
    }
    return true;
}

static void check_subject(const char *kind, const char *subject, StrVec *reasons) {
    if (is_conventional_subject(subject)) return;
    StrBuf msg;
    sb_init(&msg);
    sb_push_str(&msg, kind);
    sb_push_str(&msg, " `");
    sb_push_str(&msg, subject);
    sb_push_str(&msg, "` is not a Conventional Commits subject. Write `<type>[(scope)][!]: <description>`.");
    sv_push(reasons, sb_take(&msg));
}

static void check_sections(const char *body, StrVec *reasons) {
    StrVec found;
    sv_init(&found);
    const char *p = body;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= 3 && strncmp(p, "## ", 3) == 0) {
            size_t start = 3;
            size_t end = len;
            while (start < end && isspace((unsigned char)p[start])) start++;
            while (end > start && isspace((unsigned char)p[end - 1])) end--;
            char *heading = xstrndup(p + start, end - start);
            for (size_t k = 0; k < PR_SECTIONS_LEN; k++) {
                if (strcmp(heading, PR_SECTIONS[k]) == 0) {
                    sv_push(&found, heading);
                    break;
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    bool ok = found.len == PR_SECTIONS_LEN;
    for (size_t i = 0; ok && i < PR_SECTIONS_LEN; i++) {
        if (strcmp(found.items[i], PR_SECTIONS[i]) != 0) ok = false;
    }
    if (ok) return;
    StrBuf msg;
    sb_init(&msg);
    sb_push_str(&msg, "A PR body needs these sections once each, in order: ");
    for (size_t i = 0; i < PR_SECTIONS_LEN; i++) {
        if (i > 0) sb_push_str(&msg, ", ");
        sb_push_str(&msg, "`## ");
        sb_push_str(&msg, PR_SECTIONS[i]);
        sb_push_char(&msg, '`');
    }
    sb_push_char(&msg, '.');
    sv_push(reasons, sb_take(&msg));
}

static char *read_arg_value(const char *val, const char *stdin_text, const char *cwd) {
    if (strcmp(val, "-") == 0) {
        return stdin_text ? xstrdup(stdin_text) : NULL;
    }
    char *exp = expand_home(val);
    char *full = path_join(cwd, exp);
    return read_file_text(full);
}

static char *first_stripped_line(const char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    const char *nl = strchr(s, '\n');
    size_t len = nl ? (size_t)(nl - s) : strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) len--;
    return xstrndup(s, len);
}

static void check_commit(const char *const *args, size_t argc, const char *stdin_text, const char *cwd, StrVec *reasons) {
    ParsedOpts opts;
    parse_options(args, argc, "mFCct", COMMIT_LONG_VALUES, COMMIT_LONG_VALUES_LEN, &opts);
    StrVec parts;
    sv_init(&parts);
    for (size_t i = 0; i < opts.val_names.len; i++) {
        const char *name = opts.val_names.items[i];
        const char *val = opts.val_texts.items[i];
        if (strcmp(name, "-m") == 0 || strcmp(name, "--message") == 0) {
            sv_push_dup(&parts, val);
        } else if (strcmp(name, "-F") == 0 || strcmp(name, "--file") == 0) {
            char *txt = read_arg_value(val, stdin_text, cwd);
            if (!txt) return;
            sv_push(&parts, txt);
        }
    }
    if (parts.len == 0) return;
    StrBuf msg;
    sb_init(&msg);
    for (size_t i = 0; i < parts.len; i++) {
        if (i > 0) sb_push_str(&msg, "\n\n");
        sb_push_str(&msg, parts.items[i]);
    }
    char *message = sb_take(&msg);
    check_text_problems(message, reasons);
    if (uses_rules(cwd)) {
        check_subject("Commit subject", first_stripped_line(message), reasons);
    }
}

static void check_gh(const Command *cmd, StrVec *reasons) {
    if (cmd->words.len < 3) return;
    if (strcmp(path_base(cmd->words.items[0]), "gh") != 0) return;
    const char *s1 = cmd->words.items[1];
    const char *s2 = cmd->words.items[2];
    if (!is_gh_text(s1, s2)) return;

    ParsedOpts opts;
    parse_options(
        (const char *const *)(cmd->words.items + 3),
        cmd->words.len - 3,
        "tbF",
        GH_LONG_VALUES,
        3,
        &opts
    );
    char *title = NULL;
    char *body = NULL;
    bool body_given = false;
    for (size_t i = 0; i < opts.val_names.len; i++) {
        const char *name = opts.val_names.items[i];
        const char *val = opts.val_texts.items[i];
        if (strcmp(name, "-t") == 0 || strcmp(name, "--title") == 0) {
            title = xstrdup(val);
        } else if (strcmp(name, "-b") == 0 || strcmp(name, "--body") == 0) {
            body = xstrdup(val);
            body_given = true;
        } else if (strcmp(name, "-F") == 0 || strcmp(name, "--body-file") == 0) {
            body = read_arg_value(val, cmd->stdin_text, cmd->cwd);
            body_given = true;
        }
    }
    StrBuf joined;
    sb_init(&joined);
    if (title && *title) sb_push_str(&joined, title);
    if (body && *body) {
        if (joined.len > 0) sb_push_char(&joined, '\n');
        sb_push_str(&joined, body);
    }
    check_text_problems(sb_take(&joined), reasons);
    if (strcmp(s1, "pr") != 0 || !uses_rules(cmd->cwd)) return;
    if (title != NULL) {
        check_subject("PR title", title, reasons);
    }
    if (strcmp(s2, "create") == 0 && !body_given) {
        check_sections("", reasons);
    } else if ((strcmp(s2, "create") == 0 || strcmp(s2, "edit") == 0) && body != NULL) {
        check_sections(body, reasons);
    }
}

static bool extract_t3_call(const JsonVal *root, char **tool_out, const JsonVal **input_out) {
    if (!is_antigravity(root)) {
        const char *tool = json_str(json_get(root, "tool_name"));
        if (!is_t3_text_tool(tool)) return false;
        *tool_out = xstrdup(tool);
        *input_out = json_get(root, "tool_input");
        return true;
    }
    const JsonVal *call = json_get(root, "toolCall");
    const char *cname = json_str(json_get(call, "name"));
    if (!cname || strcmp(cname, "call_mcp_tool") != 0) return false;
    const JsonVal *args = json_get(call, "args");
    const char *server = json_str(json_get(args, "ServerName"));
    if (!server || strcmp(server, "t3-code") != 0) return false;
    const char *inner_tool = json_str(json_get(args, "ToolName"));
    const JsonVal *inner_args = json_get(args, "Arguments");
    if (!inner_tool) return false;

    const char *name = inner_tool;
    const JsonVal *payload = inner_args;
    if (strcmp(inner_tool, "tool_call") == 0) {
        name = json_str(json_get(inner_args, "name"));
        payload = json_get(inner_args, "arguments");
        if (!name) return false;
    }
    StrBuf full;
    sb_init(&full);
    sb_push_str(&full, "mcp__t3-code__");
    sb_push_str(&full, name);
    char *tool = sb_take(&full);
    if (!is_t3_text_tool(tool)) return false;
    *tool_out = tool;
    *input_out = payload;
    return true;
}

void run_publish_checks(const JsonVal *root, const CmdVec *cmds, StrVec *reasons) {
    char *t3_tool = NULL;
    const JsonVal *t3_input = NULL;
    if (extract_t3_call(root, &t3_tool, &t3_input)) {
        const char *title = json_str(json_get(t3_input, "title"));
        const char *body = json_str(json_get(t3_input, "body"));
        const char *comment = json_str(json_get(t3_input, "comment"));
        StrBuf joined;
        sb_init(&joined);
        if (title) sb_push_str(&joined, title);
        if (body) {
            if (joined.len > 0) sb_push_char(&joined, '\n');
            sb_push_str(&joined, body);
        }
        if (comment) {
            if (joined.len > 0) sb_push_char(&joined, '\n');
            sb_push_str(&joined, comment);
        }
        check_text_problems(sb_take(&joined), reasons);
        const char *cwd_s = json_str(json_get(root, "cwd"));
        const char *cwd = (cwd_s && *cwd_s) ? cwd_s : ".";
        bool is_pr = strcmp(t3_tool, T3_PR_CREATE) == 0 || strcmp(t3_tool, T3_PR_UPDATE) == 0;
        if (!is_pr || !uses_rules(cwd)) return;
        if (title) {
            check_subject("PR title", title, reasons);
        }
        if (strcmp(t3_tool, T3_PR_CREATE) == 0 || body != NULL) {
            check_sections(body ? body : "", reasons);
        }
        return;
    }

    for (size_t i = 0; i < cmds->len; i++) {
        const char *sub = NULL;
        const char *const *args = NULL;
        size_t argc = 0;
        char *cwd = NULL;
        if (parse_git_command(&cmds->items[i], &sub, &args, &argc, &cwd) &&
            strcmp(sub, "commit") == 0) {
            check_commit(args, argc, cmds->items[i].stdin_text, cwd, reasons);
        }
        check_gh(&cmds->items[i], reasons);
    }
}
