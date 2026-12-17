#ifndef ASTACK_HOOK_H
#define ASTACK_HOOK_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

typedef struct {
    char **items;
    size_t len;
    size_t cap;
} StrVec;

typedef enum {
    JSON_NULL,
    JSON_BOOL,
    JSON_NUM,
    JSON_STR,
    JSON_ARR,
    JSON_OBJ
} JsonKind;

typedef struct JsonVal JsonVal;

typedef struct {
    char *key;
    JsonVal *val;
} JsonPair;

struct JsonVal {
    JsonKind kind;
    bool bval;
    char *sval;
    size_t slen;
    JsonVal **arr;
    size_t alen;
    JsonPair *obj;
    size_t olen;
};

typedef struct {
    StrVec words;
    StrVec redirects;
    char *stdin_text;
    char *cwd;
} Command;

typedef struct {
    Command *items;
    size_t len;
    size_t cap;
} CmdVec;

typedef struct {
    StrVec flags;
    StrVec val_names;
    StrVec val_texts;
    StrVec positionals;
} ParsedOpts;

void sb_init(StrBuf *sb);
void sb_push_char(StrBuf *sb, char c);
void sb_push_mem(StrBuf *sb, const char *s, size_t n);
void sb_push_str(StrBuf *sb, const char *s);
char *sb_take(StrBuf *sb);

void sv_init(StrVec *sv);
void sv_push(StrVec *sv, char *s);
void sv_push_dup(StrVec *sv, const char *s);
bool sv_has(const StrVec *sv, const char *s);

char *xstrdup(const char *s);
char *xstrndup(const char *s, size_t n);
const char *path_base(const char *p);
char *expand_home(const char *p);
char *path_join(const char *base, const char *rel);
char *resolve_path(const char *cwd, const char *raw);
bool is_regular_file(const char *p);
bool is_directory(const char *p);
char *read_file_text(const char *p);
char *read_all_stdin(void);
char *find_repo_root(const char *start_dir, bool *is_main_checkout);
char *parent_dir(const char *p);
bool main_checkout_target(const char *path, char **top_out);
void main_checkout_reasons(const char *top, StrVec *reasons);
char *run_git_output(const char *cwd, const char *const *args, int *exit_code);

JsonVal *json_parse(const char *text);
const JsonVal *json_get(const JsonVal *obj, const char *key);
const char *json_str(const JsonVal *v);
bool json_bool(const JsonVal *v);
bool is_antigravity(const JsonVal *root);
const JsonVal *tool_args(const JsonVal *root);
const char *command_text(const JsonVal *root);
void write_decision(const StrVec *reasons, const JsonVal *root);

char *without_quoted_heredocs(const char *cmd);
void extract_commands(const JsonVal *root, CmdVec *out);
void parse_options(
    const char *const *args,
    size_t argc,
    const char *short_values,
    const char *const *long_values,
    size_t long_count,
    ParsedOpts *out
);
bool parse_git_command(
    const Command *cmd,
    const char **subcommand,
    const char *const **args,
    size_t *argc,
    char **out_cwd
);

void run_bash_checks(const JsonVal *root, const CmdVec *cmds, StrVec *reasons);
void run_publish_checks(const JsonVal *root, const CmdVec *cmds, StrVec *reasons);
void run_edit_checks(const JsonVal *root, StrVec *reasons);

extern const char *const COMMIT_LONG_VALUES[];
extern const size_t COMMIT_LONG_VALUES_LEN;

#endif
