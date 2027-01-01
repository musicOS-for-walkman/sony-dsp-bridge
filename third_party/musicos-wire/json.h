/* wire/json.h - the tiny JSON codec the control plane needs (ADR-0098 D3).
 *
 * Scope: just enough to build `{"id":1,"method":"volume.set","params":{...}}`
 * and to parse the same shapes back, on a Cortex-A7 with 256 KiB message
 * limit.  No DOM, no allocation per value: the writer appends into a caller
 * buffer, the parser walks the input in place and hands out borrows.
 *
 * The parser is strict about structure (balanced braces, valid escapes,
 * numbers) but deliberately shallow: unknown keys are skipped, and it caps
 * nesting so a hostile line cannot blow the stack.
 */
#ifndef PLAYER_CORE_JSON_H
#define PLAYER_CORE_JSON_H

#include <stddef.h>
#include <stdint.h>

#define JSON_MAX_DEPTH 16

/* ---- writer ---------------------------------------------------------- */

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    int depth;
    int need_comma[JSON_MAX_DEPTH];
    int failed;
} JsonWriter;

void json_init(JsonWriter *w, char *buf, size_t cap);
/* Start/end an object or array.  `key` may be NULL (array element / root). */
void json_obj_open(JsonWriter *w, const char *key);
void json_obj_close(JsonWriter *w);
void json_arr_open(JsonWriter *w, const char *key);
void json_arr_close(JsonWriter *w);
void json_str(JsonWriter *w, const char *key, const char *val);
void json_int(JsonWriter *w, const char *key, long long val);
void json_num(JsonWriter *w, const char *key, double val);
void json_bool(JsonWriter *w, const char *key, int val);
void json_null(JsonWriter *w, const char *key);
/* Raw pre-encoded JSON value (used to nest an already built object). */
void json_raw(JsonWriter *w, const char *key, const char *raw);
/* NUL-terminate and return the buffer; NULL when anything overflowed. */
const char *json_done(JsonWriter *w);

/* ---- parser ---------------------------------------------------------- */

typedef enum {
    JSON_NULL = 0,
    JSON_BOOL,
    JSON_NUM,
    JSON_STR,
    JSON_OBJ,
    JSON_ARR,
} JsonType;

typedef struct JsonVal JsonVal;
struct JsonVal {
    JsonType type;
    /* Scalars.  `str`/`len` are borrowed from the input buffer. */
    const char *str;
    size_t len;
    double num;
    int bval;
    /* Containers: linked children; `next` walks siblings. */
    JsonVal *child;
    JsonVal *next;
    const char *key;    /* object member name: borrowed raw slice (escaped) */
    size_t key_len;     /* length of that raw slice */
};

/* Parse one document.  `arena` backs the node allocation (callers pass a
 * fixed array or a malloc'ed block); nodes are never freed individually.
 * Returns NULL on syntax error or when the arena is exhausted. */
JsonVal *json_parse(const char *text, size_t len, JsonVal *arena, size_t cap);

/* Object member lookup (NULL when absent or not an object). */
const JsonVal *json_get(const JsonVal *obj, const char *key);
/* Convenience getters with defaults; they accept any compatible type. */
long long json_int_or(const JsonVal *v, long long dflt);
double json_num_or(const JsonVal *v, double dflt);
/* Borrow the string value (not NUL-terminated); copies up to cap-1 into out
 * and returns 1 when present and a string. */
int json_str_to(const JsonVal *v, char *out, size_t cap);

/* Copy the raw session_generation object embedded in a response/event line
 * into `out` (empty when absent). */
void json_session_extract(const char *line, char *out, size_t cap);
/* Build request params with the session_generation object injected; returns a
 * heap string, or NULL when no injection is needed. */
char *json_session_merge(const char *params_json, const char *sg);
char *json_string_merge(const char *params_json, const char *key,
                        const char *value);

#endif /* PLAYER_CORE_JSON_H */
