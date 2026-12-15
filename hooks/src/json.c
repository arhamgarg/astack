#include "hook.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void sb_init(StrBuf *sb) {
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

static void sb_grow(StrBuf *sb, size_t need) {
    if (sb->len + need + 1 <= sb->cap) {
        return;
    }
    size_t ncap = sb->cap ? sb->cap * 2 : 64;
    while (ncap < sb->len + need + 1) {
        ncap *= 2;
    }
    sb->data = realloc(sb->data, ncap);
    if (!sb->data) {
        exit(2);
    }
    sb->cap = ncap;
}

void sb_push_char(StrBuf *sb, char c) {
    sb_grow(sb, 1);
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
}

void sb_push_mem(StrBuf *sb, const char *s, size_t n) {
    sb_grow(sb, n);
    if (n > 0) {
        memcpy(sb->data + sb->len, s, n);
        sb->len += n;
    }
    sb->data[sb->len] = '\0';
}

void sb_push_str(StrBuf *sb, const char *s) {
    sb_push_mem(sb, s, strlen(s));
}

char *sb_take(StrBuf *sb) {
    if (!sb->data) {
        return xstrdup("");
    }
    return sb->data;
}

void sv_init(StrVec *sv) {
    sv->items = NULL;
    sv->len = 0;
    sv->cap = 0;
}

void sv_push(StrVec *sv, char *s) {
    if (sv->len == sv->cap) {
        size_t ncap = sv->cap ? sv->cap * 2 : 8;
        sv->items = realloc(sv->items, ncap * sizeof(char *));
        if (!sv->items) {
            exit(2);
        }
        sv->cap = ncap;
    }
    sv->items[sv->len++] = s;
}

void sv_push_dup(StrVec *sv, const char *s) {
    sv_push(sv, xstrdup(s));
}

bool sv_has(const StrVec *sv, const char *s) {
    for (size_t i = 0; i < sv->len; i++) {
        if (strcmp(sv->items[i], s) == 0) {
            return true;
        }
    }
    return false;
}

char *xstrdup(const char *s) {
    size_t n = strlen(s);
    char *r = malloc(n + 1);
    if (!r) {
        exit(2);
    }
    memcpy(r, s, n + 1);
    return r;
}

char *xstrndup(const char *s, size_t n) {
    char *r = malloc(n + 1);
    if (!r) {
        exit(2);
    }
    memcpy(r, s, n);
    r[n] = '\0';
    return r;
}

typedef struct {
    const char *s;
    size_t pos;
} JParser;

static void j_skip(JParser *p) {
    while (p->s[p->pos] == ' ' || p->s[p->pos] == '\t' ||
           p->s[p->pos] == '\n' || p->s[p->pos] == '\r') {
        p->pos++;
    }
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool parse_u4(JParser *p, unsigned int *out) {
    unsigned int v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_val(p->s[p->pos]);
        if (h < 0) return false;
        v = (v << 4) | (unsigned int)h;
        p->pos++;
    }
    *out = v;
    return true;
}

static void push_utf8(StrBuf *sb, unsigned int cp) {
    if (cp < 0x80) {
        sb_push_char(sb, (char)cp);
    } else if (cp < 0x800) {
        sb_push_char(sb, (char)(0xC0 | (cp >> 6)));
        sb_push_char(sb, (char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        sb_push_char(sb, (char)(0xE0 | (cp >> 12)));
        sb_push_char(sb, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sb_push_char(sb, (char)(0x80 | (cp & 0x3F)));
    } else {
        sb_push_char(sb, (char)(0xF0 | (cp >> 18)));
        sb_push_char(sb, (char)(0x80 | ((cp >> 12) & 0x3F)));
        sb_push_char(sb, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sb_push_char(sb, (char)(0x80 | (cp & 0x3F)));
    }
}

static char *j_parse_string(JParser *p, size_t *out_len) {
    if (p->s[p->pos] != '"') return NULL;
    p->pos++;
    StrBuf sb;
    sb_init(&sb);
    while (p->s[p->pos] && p->s[p->pos] != '"') {
        char c = p->s[p->pos++];
        if (c == '\\') {
            char e = p->s[p->pos++];
            switch (e) {
                case '"': sb_push_char(&sb, '"'); break;
                case '\\': sb_push_char(&sb, '\\'); break;
                case '/': sb_push_char(&sb, '/'); break;
                case 'b': sb_push_char(&sb, '\b'); break;
                case 'f': sb_push_char(&sb, '\f'); break;
                case 'n': sb_push_char(&sb, '\n'); break;
                case 'r': sb_push_char(&sb, '\r'); break;
                case 't': sb_push_char(&sb, '\t'); break;
                case 'u': {
                    unsigned int cp = 0;
                    if (!parse_u4(p, &cp)) return NULL;
                    if (cp >= 0xD800 && cp <= 0xDBFF &&
                        p->s[p->pos] == '\\' && p->s[p->pos + 1] == 'u') {
                        size_t save = p->pos;
                        p->pos += 2;
                        unsigned int lo = 0;
                        if (parse_u4(p, &lo) && lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                        } else {
                            p->pos = save;
                        }
                    }
                    push_utf8(&sb, cp);
                    break;
                }
                default: return NULL;
            }
        } else {
            sb_push_char(&sb, c);
        }
    }
    if (p->s[p->pos] != '"') return NULL;
    p->pos++;
    if (out_len) *out_len = sb.len;
    return sb_take(&sb);
}

static JsonVal *j_alloc(JsonKind kind) {
    JsonVal *v = calloc(1, sizeof(JsonVal));
    if (!v) exit(2);
    v->kind = kind;
    return v;
}

static JsonVal *j_parse_val(JParser *p);

static JsonVal *j_parse_arr(JParser *p) {
    p->pos++;
    JsonVal *v = j_alloc(JSON_ARR);
    size_t cap = 0;
    j_skip(p);
    if (p->s[p->pos] == ']') {
        p->pos++;
        return v;
    }
    while (p->s[p->pos]) {
        JsonVal *elem = j_parse_val(p);
        if (!elem) return NULL;
        if (v->alen == cap) {
            cap = cap ? cap * 2 : 8;
            v->arr = realloc(v->arr, cap * sizeof(JsonVal *));
        }
        v->arr[v->alen++] = elem;
        j_skip(p);
        if (p->s[p->pos] == ',') {
            p->pos++;
            j_skip(p);
        } else if (p->s[p->pos] == ']') {
            p->pos++;
            return v;
        } else {
            return NULL;
        }
    }
    return NULL;
}

static JsonVal *j_parse_obj(JParser *p) {
    p->pos++;
    JsonVal *v = j_alloc(JSON_OBJ);
    size_t cap = 0;
    j_skip(p);
    if (p->s[p->pos] == '}') {
        p->pos++;
        return v;
    }
    while (p->s[p->pos]) {
        char *key = j_parse_string(p, NULL);
        if (!key) return NULL;
        j_skip(p);
        if (p->s[p->pos] != ':') return NULL;
        p->pos++;
        JsonVal *val = j_parse_val(p);
        if (!val) return NULL;
        if (v->olen == cap) {
            cap = cap ? cap * 2 : 8;
            v->obj = realloc(v->obj, cap * sizeof(JsonPair));
        }
        v->obj[v->olen].key = key;
        v->obj[v->olen].val = val;
        v->olen++;
        j_skip(p);
        if (p->s[p->pos] == ',') {
            p->pos++;
            j_skip(p);
        } else if (p->s[p->pos] == '}') {
            p->pos++;
            return v;
        } else {
            return NULL;
        }
    }
    return NULL;
}

static JsonVal *j_parse_val(JParser *p) {
    j_skip(p);
    char c = p->s[p->pos];
    if (c == '"') {
        JsonVal *v = j_alloc(JSON_STR);
        v->sval = j_parse_string(p, &v->slen);
        return v->sval ? v : NULL;
    }
    if (c == '{') return j_parse_obj(p);
    if (c == '[') return j_parse_arr(p);
    if (strncmp(p->s + p->pos, "true", 4) == 0) {
        p->pos += 4;
        JsonVal *v = j_alloc(JSON_BOOL);
        v->bval = true;
        return v;
    }
    if (strncmp(p->s + p->pos, "false", 5) == 0) {
        p->pos += 5;
        JsonVal *v = j_alloc(JSON_BOOL);
        v->bval = false;
        return v;
    }
    if (strncmp(p->s + p->pos, "null", 4) == 0) {
        p->pos += 4;
        return j_alloc(JSON_NULL);
    }
    if (c == '-' || isdigit((unsigned char)c)) {
        size_t start = p->pos;
        if (p->s[p->pos] == '-') p->pos++;
        while (isdigit((unsigned char)p->s[p->pos])) p->pos++;
        if (p->s[p->pos] == '.') {
            p->pos++;
            while (isdigit((unsigned char)p->s[p->pos])) p->pos++;
        }
        if (p->s[p->pos] == 'e' || p->s[p->pos] == 'E') {
            p->pos++;
            if (p->s[p->pos] == '+' || p->s[p->pos] == '-') p->pos++;
            while (isdigit((unsigned char)p->s[p->pos])) p->pos++;
        }
        JsonVal *v = j_alloc(JSON_NUM);
        v->sval = xstrndup(p->s + start, p->pos - start);
        return v;
    }
    return NULL;
}

JsonVal *json_parse(const char *text) {
    JParser p = {text, 0};
    return j_parse_val(&p);
}

const JsonVal *json_get(const JsonVal *obj, const char *key) {
    if (!obj || obj->kind != JSON_OBJ) return NULL;
    for (size_t i = 0; i < obj->olen; i++) {
        if (strcmp(obj->obj[i].key, key) == 0) {
            return obj->obj[i].val;
        }
    }
    return NULL;
}

const char *json_str(const JsonVal *v) {
    return (v && v->kind == JSON_STR) ? v->sval : NULL;
}

bool json_bool(const JsonVal *v) {
    return v && v->kind == JSON_BOOL && v->bval;
}

bool is_antigravity(const JsonVal *root) {
    return json_get(root, "toolCall") != NULL;
}

const JsonVal *tool_args(const JsonVal *root) {
    if (is_antigravity(root)) {
        return json_get(json_get(root, "toolCall"), "args");
    }
    return json_get(root, "tool_input");
}

const char *command_text(const JsonVal *root) {
    const JsonVal *args = tool_args(root);
    const char *s = json_str(json_get(args, is_antigravity(root) ? "CommandLine" : "command"));
    return s ? s : "";
}

static void print_json_escaped(const char *s) {
    putchar('"');
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        switch (c) {
            case '"': fputs("\\\"", stdout); break;
            case '\\': fputs("\\\\", stdout); break;
            case '\b': fputs("\\b", stdout); break;
            case '\f': fputs("\\f", stdout); break;
            case '\n': fputs("\\n", stdout); break;
            case '\r': fputs("\\r", stdout); break;
            case '\t': fputs("\\t", stdout); break;
            default:
                if (c < 0x20) {
                    printf("\\u%04x", c);
                } else {
                    putchar(c);
                }
        }
    }
    putchar('"');
}

void write_decision(const StrVec *reasons, const JsonVal *root) {
    StrBuf joined;
    sb_init(&joined);
    for (size_t i = 0; i < reasons->len; i++) {
        if (i > 0) sb_push_char(&joined, ' ');
        sb_push_str(&joined, reasons->items[i]);
    }
    char *reason_text = sb_take(&joined);
    if (is_antigravity(root)) {
        if (reasons->len > 0) {
            fputs("{\"decision\": \"deny\", \"reason\": ", stdout);
            print_json_escaped(reason_text);
            fputs("}\n", stdout);
        } else {
            fputs("{\"decision\": \"allow\"}\n", stdout);
        }
        return;
    }
    if (reasons->len > 0) {
        fputs("{\"hookSpecificOutput\": {\"hookEventName\": \"PreToolUse\", \"permissionDecision\": \"deny\", \"permissionDecisionReason\": ", stdout);
        print_json_escaped(reason_text);
        fputs("}}\n", stdout);
    }
}
