#include "hook.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_word_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static bool match_heredoc(
    const char *s,
    size_t pos,
    size_t *end_out,
    bool *quoted_out,
    char **rest_out,
    char **body_out
) {
    if (s[pos] != '<' || s[pos + 1] != '<') return false;
    size_t i = pos + 2;
    if (s[i] == '-') i++;
    while (s[i] == ' ' || s[i] == '\t') i++;
    char quote = '\0';
    if (s[i] == '\'' || s[i] == '"') {
        quote = s[i++];
    }
    size_t dstart = i;
    while (is_word_char(s[i])) i++;
    size_t dlen = i - dstart;
    if (dlen == 0) return false;
    if (quote) {
        if (s[i] != quote) return false;
        i++;
    }
    size_t rstart = i;
    while (s[i] && s[i] != '\n') i++;
    if (s[i] != '\n') return false;
    size_t rlen = i - rstart;
    i++;
    size_t bstart = i;
    while (s[i]) {
        size_t lstart = i;
        while (s[i] == ' ' || s[i] == '\t') i++;
        if (strncmp(s + i, s + dstart, dlen) == 0) {
            size_t after = i + dlen;
            while (s[after] == ' ' || s[after] == '\t') after++;
            if (s[after] == '\n' || s[after] == ')' || s[after] == '\0') {
                size_t bend = lstart > bstart ? lstart - 1 : bstart;
                *end_out = after;
                *quoted_out = quote != '\0';
                *rest_out = xstrndup(s + rstart, rlen);
                *body_out = xstrndup(s + bstart, bend - bstart);
                return true;
            }
        }
        while (s[i] && s[i] != '\n') i++;
        if (s[i] == '\n') i++;
    }
    return false;
}

char *without_quoted_heredocs(const char *cmd) {
    StrBuf sb;
    sb_init(&sb);
    size_t i = 0;
    while (cmd[i]) {
        size_t end = 0;
        bool quoted = false;
        char *rest = NULL;
        char *body = NULL;
        if (cmd[i] == '<' && match_heredoc(cmd, i, &end, &quoted, &rest, &body)) {
            if (!quoted) {
                sb_push_mem(&sb, cmd + i, end - i);
            }
            i = end;
        } else {
            sb_push_char(&sb, cmd[i++]);
        }
    }
    return sb_take(&sb);
}

static char *replace_line_continuations(const char *s) {
    StrBuf sb;
    sb_init(&sb);
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '\\' && s[i + 1] == '\n') {
            sb_push_char(&sb, ' ');
            i++;
        } else {
            sb_push_char(&sb, s[i]);
        }
    }
    return sb_take(&sb);
}

static char *substitute_heredocs(const char *cmd, StrVec *bodies) {
    char *flat = replace_line_continuations(cmd);
    StrBuf sb;
    sb_init(&sb);
    size_t i = 0;
    while (flat[i]) {
        size_t end = 0;
        bool quoted = false;
        char *rest = NULL;
        char *body = NULL;
        if (flat[i] == '<' && match_heredoc(flat, i, &end, &quoted, &rest, &body)) {
            size_t idx = bodies->len;
            sv_push(bodies, body);
            char marker[64];
            snprintf(marker, sizeof(marker), "<< HEREDOC%zuX", idx);
            sb_push_str(&sb, marker);
            sb_push_str(&sb, rest);
            i = end;
        } else {
            sb_push_char(&sb, flat[i++]);
        }
    }
    return sb_take(&sb);
}

static bool is_punct(char c) {
    return c == '(' || c == ')' || c == ';' || c == '<' ||
           c == '>' || c == '|' || c == '&' || c == '\n';
}

static bool is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

static bool all_in(const char *s, const char *set) {
    if (!*s) return false;
    for (; *s; s++) {
        if (!strchr(set, *s)) return false;
    }
    return true;
}

static bool shlex_tokenize(const char *s, StrVec *tokens) {
    size_t i = 0;
    while (s[i]) {
        while (is_ws(s[i])) i++;
        if (!s[i]) break;
        if (is_punct(s[i])) {
            size_t start = i;
            while (is_punct(s[i])) i++;
            sv_push(tokens, xstrndup(s + start, i - start));
            continue;
        }
        StrBuf tok;
        sb_init(&tok);
        bool quoted = false;
        while (s[i] && !is_ws(s[i]) && !is_punct(s[i])) {
            char c = s[i++];
            if (c == '\\') {
                quoted = true;
                if (s[i]) sb_push_char(&tok, s[i++]);
            } else if (c == '\'') {
                quoted = true;
                while (s[i] && s[i] != '\'') {
                    sb_push_char(&tok, s[i++]);
                }
                if (s[i] != '\'') return false;
                i++;
            } else if (c == '"') {
                quoted = true;
                while (s[i] && s[i] != '"') {
                    if (s[i] == '\\' && (s[i + 1] == '"' || s[i + 1] == '\\')) {
                        i++;
                        sb_push_char(&tok, s[i++]);
                    } else {
                        sb_push_char(&tok, s[i++]);
                    }
                }
                if (s[i] != '"') return false;
                i++;
            } else {
                sb_push_char(&tok, c);
            }
        }
        char *word = sb_take(&tok);
        bool descriptor = !quoted && (s[i] == '<' || s[i] == '>') && all_in(word, "0123456789");
        if (!descriptor) sv_push(tokens, word);
    }
    return true;
}

static bool parse_heredoc_mark(const char *s, size_t *idx_out) {
    if (strncmp(s, "HEREDOC", 7) != 0) return false;
    const char *p = s + 7;
    if (!isdigit((unsigned char)*p)) return false;
    size_t v = 0;
    while (isdigit((unsigned char)*p)) {
        v = v * 10 + (size_t)(*p - '0');
        p++;
    }
    if (p[0] != 'X' || p[1] != '\0') return false;
    *idx_out = v;
    return true;
}

static char *expand_cat_heredoc(const char *tok, const StrVec *bodies) {
    StrBuf sb;
    sb_init(&sb);
    size_t i = 0;
    while (tok[i]) {
        if (tok[i] == '$' && tok[i + 1] == '(') {
            size_t j = i + 2;
            while (isspace((unsigned char)tok[j])) j++;
            if (strncmp(tok + j, "cat", 3) == 0 &&
                (isspace((unsigned char)tok[j + 3]) || tok[j + 3] == '<')) {
                j += 3;
                while (isspace((unsigned char)tok[j])) j++;
                if (tok[j] == '<' && tok[j + 1] == '<') {
                    j += 2;
                    while (isspace((unsigned char)tok[j])) j++;
                    if (strncmp(tok + j, "HEREDOC", 7) == 0) {
                        j += 7;
                        size_t idx = 0;
                        bool any = false;
                        while (isdigit((unsigned char)tok[j])) {
                            idx = idx * 10 + (size_t)(tok[j] - '0');
                            any = true;
                            j++;
                        }
                        if (any && tok[j] == 'X') {
                            j++;
                            while (isspace((unsigned char)tok[j])) j++;
                            if (tok[j] == ')' && idx < bodies->len) {
                                sb_push_str(&sb, bodies->items[idx]);
                                i = j + 1;
                                continue;
                            }
                        }
                    }
                }
            }
        }
        sb_push_char(&sb, tok[i++]);
    }
    return sb_take(&sb);
}

static bool is_assignment(const char *w) {
    if (!isalpha((unsigned char)w[0]) && w[0] != '_') return false;
    size_t i = 1;
    while (is_word_char(w[i])) i++;
    return w[i] == '=';
}

static void cv_push(CmdVec *cv, Command c) {
    if (cv->len == cv->cap) {
        size_t ncap = cv->cap ? cv->cap * 2 : 8;
        cv->items = realloc(cv->items, ncap * sizeof(Command));
        if (!cv->items) exit(2);
        cv->cap = ncap;
    }
    cv->items[cv->len++] = c;
}

void extract_commands(const JsonVal *root, CmdVec *out) {
    out->items = NULL;
    out->len = 0;
    out->cap = 0;
    const char *cmd = command_text(root);
    const char *cwd_s = json_str(json_get(root, "cwd"));
    char *cwd = xstrdup((cwd_s && *cwd_s) ? cwd_s : ".");

    StrVec bodies;
    sv_init(&bodies);
    char *cleaned = substitute_heredocs(cmd, &bodies);
    StrVec tokens;
    sv_init(&tokens);
    if (!shlex_tokenize(cleaned, &tokens)) {
        return;
    }

    CmdVec raw = {NULL, 0, 0};
    Command cur;
    sv_init(&cur.words);
    sv_init(&cur.redirects);
    cur.stdin_text = NULL;
    cur.cwd = NULL;
    cv_push(&raw, cur);

    size_t idx = 0;
    while (idx < tokens.len) {
        const char *tok = tokens.items[idx];
        if (all_in(tok, "();|&\n")) {
            Command next;
            sv_init(&next.words);
            sv_init(&next.redirects);
            next.stdin_text = NULL;
            next.cwd = NULL;
            cv_push(&raw, next);
        } else if (all_in(tok, "<>&")) {
            const char *target = (idx + 1 < tokens.len) ? tokens.items[idx + 1] : "";
            size_t hidx = 0;
            if (strcmp(tok, "<<") == 0 && parse_heredoc_mark(target, &hidx) && hidx < bodies.len) {
                raw.items[raw.len - 1].stdin_text = bodies.items[hidx];
            } else if (strchr(tok, '>') && !strchr(tok, '<') && strcmp(tok, ">&") != 0 &&
                       target[0] && !all_in(target, "();|&<>\n")) {
                sv_push_dup(&raw.items[raw.len - 1].redirects, target);
            }
            idx++;
        } else {
            sv_push(&raw.items[raw.len - 1].words, expand_cat_heredoc(tok, &bodies));
        }
        idx++;
    }

    for (size_t i = 0; i < raw.len; i++) {
        StrVec *w = &raw.items[i].words;
        size_t off = 0;
        while (off < w->len && is_assignment(w->items[off])) {
            off++;
        }
        if (off >= w->len) continue;
        size_t rem = w->len - off;
        if (strcmp(w->items[off], "cd") == 0 && rem == 2) {
            char *exp = expand_home(w->items[off + 1]);
            cwd = path_join(cwd, exp);
            continue;
        }
        Command c;
        sv_init(&c.words);
        for (size_t j = off; j < w->len; j++) {
            sv_push(&c.words, w->items[j]);
        }
        c.redirects = raw.items[i].redirects;
        c.stdin_text = raw.items[i].stdin_text;
        c.cwd = xstrdup(cwd);
        cv_push(out, c);
    }
}

static bool in_str_list(const char *s, const char *const *list, size_t len) {
    for (size_t i = 0; i < len; i++) {
        if (strcmp(s, list[i]) == 0) return true;
    }
    return false;
}

void parse_options(
    const char *const *args,
    size_t argc,
    const char *short_values,
    const char *const *long_values,
    size_t long_count,
    ParsedOpts *out
) {
    sv_init(&out->flags);
    sv_init(&out->val_names);
    sv_init(&out->val_texts);
    sv_init(&out->positionals);

    size_t i = 0;
    while (i < argc) {
        const char *arg = args[i];
        if (strcmp(arg, "--") == 0) {
            for (size_t j = i + 1; j < argc; j++) {
                sv_push_dup(&out->positionals, args[j]);
            }
            break;
        }
        if (strncmp(arg, "--", 2) == 0) {
            const char *eq = strchr(arg, '=');
            char *name = eq ? xstrndup(arg, (size_t)(eq - arg)) : xstrdup(arg);
            sv_push_dup(&out->flags, name);
            if (in_str_list(name, long_values, long_count)) {
                const char *val = eq ? eq + 1 : "";
                if (!eq && i + 1 < argc) {
                    val = args[++i];
                }
                sv_push_dup(&out->val_names, name);
                sv_push_dup(&out->val_texts, val);
            }
        } else if (arg[0] == '-' && arg[1] != '\0') {
            size_t alen = strlen(arg);
            for (size_t pos = 1; pos < alen; pos++) {
                char flag[3] = {'-', arg[pos], '\0'};
                sv_push_dup(&out->flags, flag);
                if (strchr(short_values, arg[pos])) {
                    const char *val = arg + pos + 1;
                    if (!*val && i + 1 < argc) {
                        val = args[++i];
                    }
                    sv_push_dup(&out->val_names, flag);
                    sv_push_dup(&out->val_texts, val);
                    break;
                }
            }
        } else {
            sv_push_dup(&out->positionals, arg);
        }
        i++;
    }
}

static const char *const GIT_VALUE_OPTIONS[] = {
    "-C", "-c", "--git-dir", "--work-tree", "--namespace", "--config-env"
};

bool parse_git_command(
    const Command *cmd,
    const char **subcommand,
    const char *const **args,
    size_t *argc,
    char **out_cwd
) {
    if (cmd->words.len == 0) return false;
    if (strcmp(path_base(cmd->words.items[0]), "git") != 0) return false;
    char *cwd = xstrdup(cmd->cwd);
    size_t i = 1;
    while (i < cmd->words.len && cmd->words.items[i][0] == '-') {
        const char *opt = cmd->words.items[i];
        if (strcmp(opt, "-C") == 0 && i + 1 < cmd->words.len) {
            char *exp = expand_home(cmd->words.items[i + 1]);
            cwd = path_join(cwd, exp);
        }
        if (in_str_list(opt, GIT_VALUE_OPTIONS, 6)) {
            i += 2;
        } else {
            i += 1;
        }
    }
    if (i >= cmd->words.len) return false;
    *subcommand = cmd->words.items[i];
    *args = (const char *const *)(cmd->words.items + i + 1);
    *argc = cmd->words.len - i - 1;
    *out_cwd = cwd;
    return true;
}
