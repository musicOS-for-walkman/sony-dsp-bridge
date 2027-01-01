/* core/json.c - see core/json.h.
 *
 * Allocation-free: the writer appends into a caller buffer, the parser walks
 * the input in place and allocates its nodes from a caller-provided arena.
 * Strings (and object keys) keep a borrowed raw slice; decoding happens on
 * access, so nothing is copied until the caller asks for a value.
 */
#include "json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void json_session_extract(const char *line, char *out, size_t cap) {
    if (!out || cap == 0) return;
    if (!line) return;
    const char *p = strstr(line, "\"session_generation\":");
    const char *b = p ? strchr(p, '{') : NULL;
    const char *e = b ? strchr(b, '}') : NULL;
    if (!b || !e) return;
    size_t n = (size_t)(e - b + 1);
    if (n >= cap) return;
    memcpy(out, b, n);
    out[n] = 0;
}

char *json_session_merge(const char *params_json, const char *sg) {
    if (!sg || !sg[0]) return NULL;
    static unsigned seq;
    char op[48];
    snprintf(op, sizeof(op), "c%ld-%u", (long)getpid(), ++seq);
    int has_sg = params_json && strstr(params_json, "\"session_generation\"");
    int has_op = params_json && strstr(params_json, "\"op_id\"");
    char extra[256] = "";
    size_t el = 0;
    if (!has_sg)
        el += (size_t)snprintf(extra + el, sizeof(extra) - el,
                               "\"session_generation\":%s", sg);
    if (!has_op)
        snprintf(extra + el, sizeof(extra) - el, "%s\"op_id\":\"%s\"",
                 el ? "," : "", op);
    size_t n = params_json ? strlen(params_json) : 0;
    size_t cap = n + strlen(extra) + 64;
    char *out = malloc(cap);
    if (!out) return NULL;
    if (!params_json || !n || !strcmp(params_json, "{}")) {
        snprintf(out, cap, "{%s}", extra);
        return out;
    }
    int strip = n > 2 && params_json[n - 1] == '}';
    snprintf(out, cap, "%.*s%s%s}", (int)(strip ? n - 1 : n), params_json,
             strip && extra[0] ? "," : "", extra);
    return out;
}

char *json_string_merge(const char *params_json, const char *key,
                        const char *value) {
    if (!key || !value) return NULL;
    size_t n = params_json ? strlen(params_json) : 0;
    char *out = malloc(n + strlen(key) + strlen(value) + 48);
    if (!out) return NULL;
    if (!params_json || !n || !strcmp(params_json, "{}")) {
        snprintf(out, n + strlen(key) + strlen(value) + 48,
                 "{\"%s\":\"%s\"}", key, value);
        return out;
    }
    int strip = n > 2 && params_json[n - 1] == '}';
    snprintf(out, n + strlen(key) + strlen(value) + 48,
             "%.*s%s\"%s\":\"%s\"}",
             (int)(strip ? n - 1 : n), params_json, strip ? "," : "", key,
             value);
    return out;
}

/* ---- writer ---------------------------------------------------------- */

static void putc_json(JsonWriter *w, char c) {
    if (w->failed) return;
    if (w->len + 1 >= w->cap) {
        w->failed = 1;
        return;
    }
    w->buf[w->len++] = c;
}

static void puts_json(JsonWriter *w, const char *s) {
    while (s && *s) putc_json(w, *s++);
}

static void put_escaped_char(JsonWriter *w, unsigned char c) {
    switch (c) {
    case '"': puts_json(w, "\\\""); break;
    case '\\': puts_json(w, "\\\\"); break;
    case '\n': puts_json(w, "\\n"); break;
    case '\r': puts_json(w, "\\r"); break;
    case '\t': puts_json(w, "\\t"); break;
    default:
        if (c < 0x20) {
            char esc[8];
            snprintf(esc, sizeof(esc), "\\u%04x", c);
            puts_json(w, esc);
        } else {
            putc_json(w, (char)c);
        }
    }
}

static void separate(JsonWriter *w, const char *key) {
    if (w->depth > 0 && w->need_comma[w->depth - 1]) putc_json(w, ',');
    if (w->depth > 0) w->need_comma[w->depth - 1] = 1;
    if (!key) return;
    putc_json(w, '"');
    for (const char *p = key; *p; p++) put_escaped_char(w, (unsigned char)*p);
    putc_json(w, '"');
    putc_json(w, ':');
}

void json_init(JsonWriter *w, char *buf, size_t cap) {
    if (!w) return;
    w->buf = buf;
    w->cap = buf ? cap : 0;
    w->len = 0;
    w->depth = 0;
    w->failed = !buf || cap == 0;
    memset(w->need_comma, 0, sizeof(w->need_comma));
}

static void open_container(JsonWriter *w, const char *key, char c) {
    separate(w, key);
    putc_json(w, c);
    if (w->depth < JSON_MAX_DEPTH) w->need_comma[w->depth++] = 0;
    else w->failed = 1;
}

static void close_container(JsonWriter *w, char c) {
    if (w->depth <= 0) {
        w->failed = 1;
        return;
    }
    w->depth--;
    putc_json(w, c);
}

void json_obj_open(JsonWriter *w, const char *key) { open_container(w, key, '{'); }
void json_obj_close(JsonWriter *w) { close_container(w, '}'); }
void json_arr_open(JsonWriter *w, const char *key) { open_container(w, key, '['); }
void json_arr_close(JsonWriter *w) { close_container(w, ']'); }

void json_str(JsonWriter *w, const char *key, const char *val) {
    separate(w, key);
    putc_json(w, '"');
    for (const char *p = val ? val : ""; *p; p++)
        put_escaped_char(w, (unsigned char)*p);
    putc_json(w, '"');
}

void json_int(JsonWriter *w, const char *key, long long val) {
    separate(w, key);
    char num[32];
    snprintf(num, sizeof(num), "%lld", val);
    puts_json(w, num);
}

void json_num(JsonWriter *w, const char *key, double val) {
    separate(w, key);
    if (!isfinite(val)) {
        puts_json(w, "null");
        return;
    }
    char num[40];
    snprintf(num, sizeof(num), "%.3f", val);
    char *dot = strchr(num, '.');
    if (dot) {                       /* trim cosmetic trailing zeros */
        char *end = num + strlen(num) - 1;
        while (end > dot && *end == '0') *end-- = 0;
        if (end == dot) *end = 0;
    }
    puts_json(w, num);
}

void json_bool(JsonWriter *w, const char *key, int val) {
    separate(w, key);
    puts_json(w, val ? "true" : "false");
}

void json_null(JsonWriter *w, const char *key) {
    separate(w, key);
    puts_json(w, "null");
}

void json_raw(JsonWriter *w, const char *key, const char *raw) {
    separate(w, key);
    puts_json(w, raw ? raw : "null");
}

const char *json_done(JsonWriter *w) {
    if (!w || w->failed || w->depth != 0) return NULL;
    if (w->len + 1 > w->cap) return NULL;
    w->buf[w->len] = 0;
    return w->buf;
}

/* ---- parser ---------------------------------------------------------- */

typedef struct {
    const char *p;
    const char *end;
    JsonVal *arena;
    size_t cap;
    size_t used;
    int depth;
} Parser;

static void skip_ws(Parser *ps) {
    while (ps->p < ps->end) {
        char c = *ps->p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ps->p++;
        else break;
    }
}

static JsonVal *node_new(Parser *ps) {
    if (ps->used >= ps->cap) return NULL;
    JsonVal *v = &ps->arena[ps->used++];
    memset(v, 0, sizeof(*v));
    return v;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Validate a quoted string at ps->p and leave ps->p just past the quote.
 * With `out`, the decoded text is written there (cap bytes). */
static int parse_string(Parser *ps, char *out, size_t cap) {
    if (ps->p >= ps->end || *ps->p != '"') return 0;
    ps->p++;
    size_t n = 0;
    while (ps->p < ps->end) {
        unsigned char c = (unsigned char)*ps->p++;
        if (c == '"') {
            if (out) out[n < cap ? n : cap - 1] = 0;
            return 1;
        }
        if (c == '\\') {
            if (ps->p >= ps->end) return 0;
            char e = *ps->p++;
            switch (e) {
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            case '/': c = '/'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'u': {
                if (ps->end - ps->p < 4) return 0;
                int v = 0;
                for (int i = 0; i < 4; i++) {
                    int h = hexval(ps->p[i]);
                    if (h < 0) return 0;
                    v = (v << 4) | h;
                }
                ps->p += 4;
                if (v < 0x80) {
                    c = (unsigned char)v;
                } else if (v < 0x800) {
                    if (out && n + 1 < cap) {
                        out[n++] = (char)(0xC0 | (v >> 6));
                        out[n++] = (char)(0x80 | (v & 0x3F));
                    }
                    continue;
                } else {
                    if (out && n + 2 < cap) {
                        out[n++] = (char)(0xE0 | (v >> 12));
                        out[n++] = (char)(0x80 | ((v >> 6) & 0x3F));
                        out[n++] = (char)(0x80 | (v & 0x3F));
                    }
                    continue;
                }
                break;
            }
            default:
                return 0;
            }
        }
        if (out && n + 1 < cap) out[n++] = (char)c;
    }
    return 0;
}

static JsonVal *parse_value(Parser *ps);

static JsonVal *parse_number(Parser *ps) {
    const char *start = ps->p;
    if (ps->p < ps->end && (*ps->p == '-' || *ps->p == '+')) ps->p++;
    int digits = 0;
    while (ps->p < ps->end) {
        char c = *ps->p;
        if (c >= '0' && c <= '9') {
            digits = 1;
        } else if (c != '.' && c != 'e' && c != 'E' && c != '-' && c != '+') {
            break;
        }
        ps->p++;
    }
    if (!digits) return NULL;
    char tmp[48];
    size_t n = (size_t)(ps->p - start);
    if (n == 0 || n >= sizeof(tmp)) return NULL;
    memcpy(tmp, start, n);
    tmp[n] = 0;
    JsonVal *v = node_new(ps);
    if (!v) return NULL;
    v->type = JSON_NUM;
    v->num = strtod(tmp, NULL);
    v->str = start;          /* raw slice: lets callers reject 2.0/2e0 */
    v->len = n;
    return v;
}

static int parse_literal(Parser *ps, const char *lit) {
    size_t n = strlen(lit);
    if ((size_t)(ps->end - ps->p) < n || memcmp(ps->p, lit, n) != 0) return 0;
    ps->p += n;
    return 1;
}

static JsonVal *parse_object(Parser *ps) {
    ps->p++;   /* { */
    JsonVal *obj = node_new(ps);
    if (!obj) return NULL;
    obj->type = JSON_OBJ;
    JsonVal *tail = NULL;
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == '}') {
        ps->p++;
        return obj;
    }
    while (ps->p < ps->end) {
        skip_ws(ps);
        const char *kstart = ps->p;
        if (!parse_string(ps, NULL, 0)) return NULL;
        /* Borrow the raw (still escaped) key slice; json_get decodes it. */
        const char *raw = kstart + 1;
        size_t rawlen = (size_t)(ps->p - kstart) - 2;
        skip_ws(ps);
        if (ps->p >= ps->end || *ps->p != ':') return NULL;
        ps->p++;
        JsonVal *val = parse_value(ps);
        if (!val) return NULL;
        val->key = raw;
        val->key_len = rawlen;
        if (tail) tail->next = val;
        else obj->child = val;
        tail = val;
        skip_ws(ps);
        if (ps->p < ps->end && *ps->p == ',') {
            ps->p++;
            continue;
        }
        if (ps->p < ps->end && *ps->p == '}') {
            ps->p++;
            return obj;
        }
        return NULL;
    }
    return NULL;
}

static JsonVal *parse_array(Parser *ps) {
    ps->p++;   /* [ */
    JsonVal *arr = node_new(ps);
    if (!arr) return NULL;
    arr->type = JSON_ARR;
    JsonVal *tail = NULL;
    skip_ws(ps);
    if (ps->p < ps->end && *ps->p == ']') {
        ps->p++;
        return arr;
    }
    while (ps->p < ps->end) {
        JsonVal *val = parse_value(ps);
        if (!val) return NULL;
        if (tail) tail->next = val;
        else arr->child = val;
        tail = val;
        skip_ws(ps);
        if (ps->p < ps->end && *ps->p == ',') {
            ps->p++;
            continue;
        }
        if (ps->p < ps->end && *ps->p == ']') {
            ps->p++;
            return arr;
        }
        return NULL;
    }
    return NULL;
}

static JsonVal *parse_value(Parser *ps) {
    skip_ws(ps);
    if (ps->p >= ps->end || ps->depth >= JSON_MAX_DEPTH) return NULL;
    char c = *ps->p;
    JsonVal *v = NULL;
    if (c == '{') {
        ps->depth++;
        v = parse_object(ps);
        ps->depth--;
        return v;
    }
    if (c == '[') {
        ps->depth++;
        v = parse_array(ps);
        ps->depth--;
        return v;
    }
    if (c == '"') {
        const char *start = ps->p;
        if (!parse_string(ps, NULL, 0)) return NULL;
        v = node_new(ps);
        if (!v) return NULL;
        v->type = JSON_STR;
        v->str = start + 1;
        v->len = (size_t)(ps->p - start) - 2;
        return v;
    }
    if (c == 't') {
        if (!parse_literal(ps, "true")) return NULL;
        v = node_new(ps);
        if (v) { v->type = JSON_BOOL; v->bval = 1; }
        return v;
    }
    if (c == 'f') {
        if (!parse_literal(ps, "false")) return NULL;
        v = node_new(ps);
        if (v) { v->type = JSON_BOOL; v->bval = 0; }
        return v;
    }
    if (c == 'n') {
        if (!parse_literal(ps, "null")) return NULL;
        v = node_new(ps);
        if (v) v->type = JSON_NULL;
        return v;
    }
    return parse_number(ps);
}

JsonVal *json_parse(const char *text, size_t len, JsonVal *arena, size_t cap) {
    if (!text || !arena || cap == 0) return NULL;
    Parser ps = { .p = text, .end = text + len, .arena = arena, .cap = cap };
    JsonVal *root = parse_value(&ps);
    if (!root) return NULL;
    skip_ws(&ps);
    if (ps.p != ps.end) return NULL;
    return root;
}

/* Decode a raw slice into `out` (returns 0 when it does not fit).
 * \uXXXX is expanded to UTF-8 for the BMP; a lone surrogate becomes U+FFFD
 * (the control plane has no need for astral-plane text). */
static int decode_slice(const char *raw, size_t rawlen, char *out, size_t cap) {
    size_t n = 0;
    for (size_t i = 0; i < rawlen; i++) {
        unsigned char c = (unsigned char)raw[i];
        if (c == '\\' && i + 1 < rawlen) {
            char e = raw[++i];
            switch (e) {
            case '"': c = '"'; break;
            case '\\': c = '\\'; break;
            case '/': c = '/'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'u': {
                if (i + 4 >= rawlen) return 0;
                int v = 0;
                for (int k = 0; k < 4; k++) {
                    int h = hexval(raw[++i]);
                    if (h < 0) return 0;
                    v = (v << 4) | h;
                }
                if (v >= 0xD800 && v <= 0xDFFF) v = 0xFFFD;   /* surrogate */
                if (v < 0x80) {
                    if (n + 1 >= cap) return 0;
                    out[n++] = (char)v;
                } else if (v < 0x800) {
                    if (n + 2 >= cap) return 0;
                    out[n++] = (char)(0xC0 | (v >> 6));
                    out[n++] = (char)(0x80 | (v & 0x3F));
                } else {
                    if (n + 3 >= cap) return 0;
                    out[n++] = (char)(0xE0 | (v >> 12));
                    out[n++] = (char)(0x80 | ((v >> 6) & 0x3F));
                    out[n++] = (char)(0x80 | (v & 0x3F));
                }
                continue;
            }
            default: return 0;   /* invalid escape */
            }
        }
        if (n + 1 >= cap) return 0;
        out[n++] = (char)c;
    }
    out[n] = 0;
    return 1;
}

const JsonVal *json_get(const JsonVal *obj, const char *key) {
    if (!obj || obj->type != JSON_OBJ || !key) return NULL;
    char decoded[128];
    for (const JsonVal *c = obj->child; c; c = c->next) {
        if (!c->key) continue;
        if (c->key_len >= sizeof(decoded)) continue;
        if (!decode_slice(c->key, c->key_len, decoded, sizeof(decoded))) continue;
        if (!strcmp(decoded, key)) return c;
    }
    return NULL;
}

long long json_int_or(const JsonVal *v, long long dflt) {
    if (!v) return dflt;
    if (v->type == JSON_NUM) return (long long)v->num;
    if (v->type == JSON_BOOL) return v->bval;
    return dflt;
}

double json_num_or(const JsonVal *v, double dflt) {
    if (!v) return dflt;
    if (v->type == JSON_NUM) return v->num;
    if (v->type == JSON_BOOL) return v->bval ? 1.0 : 0.0;
    return dflt;
}

int json_str_to(const JsonVal *v, char *out, size_t cap) {
    if (!v || v->type != JSON_STR || !out || cap == 0) return 0;
    return decode_slice(v->str, v->len, out, cap);
}
