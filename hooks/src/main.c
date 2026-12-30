#include "hook.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

const char *path_base(const char *p) {
    const char *slash = strrchr(p, '/');
    return slash ? slash + 1 : p;
}

char *expand_home(const char *p) {
    if (p[0] == '~' && (p[1] == '/' || p[1] == '\0')) {
        const char *home = getenv("HOME");
        if (home) {
            StrBuf sb;
            sb_init(&sb);
            sb_push_str(&sb, home);
            sb_push_str(&sb, p + 1);
            return sb_take(&sb);
        }
    }
    return xstrdup(p);
}

char *path_join(const char *base, const char *rel) {
    if (rel[0] == '/') return xstrdup(rel);
    size_t blen = strlen(base);
    StrBuf sb;
    sb_init(&sb);
    sb_push_mem(&sb, base, blen);
    if (blen > 0 && base[blen - 1] != '/') {
        sb_push_char(&sb, '/');
    }
    sb_push_str(&sb, rel);
    return sb_take(&sb);
}

char *parent_dir(const char *p) {
    size_t len = strlen(p);
    while (len > 1 && p[len - 1] == '/') len--;
    while (len > 1 && p[len - 1] != '/') len--;
    while (len > 1 && p[len - 1] == '/') len--;
    if (len == 0) return xstrdup("/");
    return xstrndup(p, len);
}

static char *normalize_lexical(const char *p) {
    StrVec parts;
    sv_init(&parts);
    bool abs = p[0] == '/';
    const char *cur = p;
    while (*cur) {
        while (*cur == '/') cur++;
        if (!*cur) break;
        const char *end = cur;
        while (*end && *end != '/') end++;
        size_t len = (size_t)(end - cur);
        if (len == 1 && cur[0] == '.') {
        } else if (len == 2 && cur[0] == '.' && cur[1] == '.') {
            if (parts.len > 0 && strcmp(parts.items[parts.len - 1], "..") != 0) {
                parts.len--;
            } else if (!abs) {
                sv_push_dup(&parts, "..");
            }
        } else {
            sv_push(&parts, xstrndup(cur, len));
        }
        cur = end;
    }
    StrBuf sb;
    sb_init(&sb);
    if (abs) sb_push_char(&sb, '/');
    for (size_t i = 0; i < parts.len; i++) {
        if (i > 0) sb_push_char(&sb, '/');
        sb_push_str(&sb, parts.items[i]);
    }
    if (sb.len == 0) sb_push_str(&sb, abs ? "/" : ".");
    return sb_take(&sb);
}

char *resolve_path(const char *cwd, const char *raw) {
    char *exp = expand_home(raw);
    char *joined = path_join(cwd, exp);
    if (joined[0] != '/') {
        char buf[PATH_MAX];
        if (getcwd(buf, sizeof(buf))) {
            joined = path_join(buf, joined);
        }
    }
    char *norm = normalize_lexical(joined);
    char resolved[PATH_MAX];
    if (realpath(norm, resolved)) {
        return xstrdup(resolved);
    }
    StrVec tail;
    sv_init(&tail);
    char *probe = norm;
    while (strcmp(probe, "/") != 0) {
        const char *b = path_base(probe);
        sv_push_dup(&tail, b);
        probe = parent_dir(probe);
        if (realpath(probe, resolved)) {
            char *acc = xstrdup(resolved);
            for (size_t i = tail.len; i > 0; i--) {
                acc = path_join(acc, tail.items[i - 1]);
            }
            return acc;
        }
    }
    return norm;
}

bool is_regular_file(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

bool is_directory(const char *p) {
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

char *read_file_text(const char *p) {
    if (!is_regular_file(p)) return NULL;
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    StrBuf sb;
    sb_init(&sb);
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        sb_push_mem(&sb, buf, n);
    }
    fclose(f);
    return sb_take(&sb);
}

char *read_all_stdin(void) {
    StrBuf sb;
    sb_init(&sb);
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), stdin)) > 0) {
        sb_push_mem(&sb, buf, n);
    }
    return sb_take(&sb);
}

char *find_repo_root(const char *start_dir, bool *is_main_checkout) {
    char *dir = resolve_path(".", start_dir);
    while (!is_directory(dir) && strcmp(dir, "/") != 0) {
        dir = parent_dir(dir);
    }
    if (!is_directory(dir)) return NULL;
    for (;;) {
        char *dotgit = path_join(dir, ".git");
        struct stat st;
        if (lstat(dotgit, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                if (is_main_checkout) *is_main_checkout = true;
                return dir;
            }
            if (S_ISREG(st.st_mode)) {
                if (is_main_checkout) {
                    char *content = read_file_text(dotgit);
                    *is_main_checkout = !(content && strstr(content, "/worktrees/") != NULL);
                }
                return dir;
            }
        }
        if (strcmp(dir, "/") == 0) break;
        dir = parent_dir(dir);
    }
    return NULL;
}

char *run_git_output(const char *cwd, const char *const *args, int *exit_code) {
    if (exit_code) *exit_code = -1;
    if (!is_directory(cwd)) return xstrdup("");
    int pipefd[2];
    if (pipe(pipefd) != 0) return xstrdup("");
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return xstrdup("");
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        close(pipefd[1]);
        FILE *devnull = fopen("/dev/null", "wb");
        if (devnull) {
            dup2(fileno(devnull), STDERR_FILENO);
            fclose(devnull);
        }
        size_t n = 0;
        while (args[n]) n++;
        char **argv = malloc((n + 4) * sizeof(char *));
        argv[0] = "git";
        argv[1] = "-C";
        argv[2] = (char *)cwd;
        for (size_t i = 0; i < n; i++) argv[3 + i] = (char *)args[i];
        argv[3 + n] = NULL;
        execvp("git", argv);
        _exit(127);
    }
    close(pipefd[1]);
    StrBuf sb;
    sb_init(&sb);
    char buf[1024];
    ssize_t r;
    while ((r = read(pipefd[0], buf, sizeof(buf))) > 0) {
        sb_push_mem(&sb, buf, (size_t)r);
    }
    close(pipefd[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    if (exit_code) *exit_code = code;
    if (code != 0) return xstrdup("");
    char *out = sb_take(&sb);
    size_t len = strlen(out);
    while (len > 0 && (out[len - 1] == '\n' || out[len - 1] == '\r' || out[len - 1] == ' ')) {
        out[--len] = '\0';
    }
    return out;
}

void run_edit_checks(const JsonVal *root, StrVec *reasons) {
    const JsonVal *args = tool_args(root);
    const char *raw = NULL;
    if (is_antigravity(root)) {
        raw = json_str(json_get(args, "Path"));
        if (!raw || !*raw) raw = json_str(json_get(args, "TargetFile"));
        if (!raw || !*raw) raw = json_str(json_get(args, "AbsolutePath"));
    } else {
        raw = json_str(json_get(args, "file_path"));
        if (!raw || !*raw) raw = json_str(json_get(args, "notebook_path"));
    }
    if (!raw || !*raw) return;

    const char *cwd_s = json_str(json_get(root, "cwd"));
    const char *cwd = (cwd_s && *cwd_s) ? cwd_s : ".";
    char *path = resolve_path(cwd, raw);

    char *top = NULL;
    if (main_checkout_target(path, &top)) {
        main_checkout_reasons(top, reasons);
    }
}

static bool is_temporary(const char *path) {
    return strncmp(path, "/tmp/", 5) == 0 ||
           strncmp(path, "/private/tmp/", 13) == 0 ||
           strncmp(path, "/private/var/folders/", 21) == 0;
}

bool main_checkout_target(const char *path, char **top_out) {
    if (is_temporary(path)) return false;
    bool is_main = false;
    char *top = find_repo_root(parent_dir(path), &is_main);
    if (!top || !is_main) return false;
    if (!is_regular_file(path_join(top, "AGENTS.md"))) return false;
    if (is_regular_file(path_join(top, ".direct-main"))) return false;
    int rc = 1;
    const char *ignore_args[] = {"check-ignore", "--quiet", "--", path, NULL};
    run_git_output(top, ignore_args, &rc);
    if (rc == 0) return false;
    *top_out = top;
    return true;
}

void main_checkout_reasons(const char *top, StrVec *reasons) {
    char *par = parent_dir(top);
    const char *name = path_base(top);
    StrBuf r1;
    sb_init(&r1);
    sb_push_str(&r1, top);
    sb_push_str(&r1, " is the main checkout of a repository with an AGENTS.md, and its tracked files change only through a linked worktree.");
    sv_push(reasons, sb_take(&r1));

    StrBuf r2;
    sb_init(&r2);
    sb_push_str(&r2, "Create one with `git -C ");
    sb_push_str(&r2, top);
    sb_push_str(&r2, " cow-worktree add -b <branch> ");
    sb_push_str(&r2, par);
    sb_push_str(&r2, "/.worktrees/");
    sb_push_str(&r2, name);
    sb_push_str(&r2, "/<branch with / as -> <remote>/<base>` and edit there.");
    sv_push(reasons, sb_take(&r2));
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: guard <bash|bash-only|publish|edit>\n");
        return 2;
    }
    char *input = read_all_stdin();
    JsonVal *root = json_parse(input);
    if (!root) {
        fprintf(stderr, "guard: invalid JSON on stdin\n");
        return 1;
    }
    StrVec reasons;
    sv_init(&reasons);
    const char *mode = argv[1];
    if (strcmp(mode, "edit") == 0) {
        run_edit_checks(root, &reasons);
    } else if (strcmp(mode, "bash") == 0) {
        CmdVec cmds;
        extract_commands(root, &cmds);
        run_bash_checks(root, &cmds, &reasons);
        run_publish_checks(root, &cmds, &reasons);
    } else if (strcmp(mode, "bash-only") == 0) {
        CmdVec cmds;
        extract_commands(root, &cmds);
        run_bash_checks(root, &cmds, &reasons);
    } else if (strcmp(mode, "publish") == 0) {
        CmdVec cmds;
        extract_commands(root, &cmds);
        run_publish_checks(root, &cmds, &reasons);
    } else {
        fprintf(stderr, "guard: unknown mode %s\n", mode);
        return 2;
    }
    write_decision(&reasons, root);
    return 0;
}
