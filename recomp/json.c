/* Bounded JSON parser for launcher metadata and local game-manager data. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "recomp.h"

#define JSON_MAX_INPUT_BYTES  (8u * 1024u * 1024u)
#define JSON_MAX_STRING_BYTES (1u * 1024u * 1024u)
#define JSON_MAX_NODES        100000u
#define JSON_MAX_DEPTH        64u

typedef struct {
    const char *p;
    const char *end;
    char *err;
    size_t errsz;
    size_t nodes;
    bool failed;
} Parser;

static void set_error(char *err, size_t errsz, const char *message)
{
    if (err && errsz)
        snprintf(err, errsz, "%s", message);
}

static void fail(Parser *ps, const char *what)
{
    if (!ps->failed && ps->err && ps->errsz) {
        size_t left = (size_t)(ps->end - ps->p);
        int excerpt = (int)(left < 20 ? left : 20);
        snprintf(ps->err, ps->errsz, "%s near '%.*s'", what, excerpt, ps->p);
    }
    ps->failed = true;
}

static void skip_ws(Parser *ps)
{
    while (ps->p < ps->end &&
           (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\n' || *ps->p == '\r'))
        ps->p++;
}

static bool append_string_bytes(Parser *ps, Buf *b, const char *s, size_t n)
{
    if (n > JSON_MAX_STRING_BYTES - b->len) {
        fail(ps, "JSON string is too long");
        return false;
    }
    buf_addn(b, s, n);
    return true;
}

static bool put_utf8(Parser *ps, Buf *b, unsigned c)
{
    char s[4];
    size_t n;
    if (!c) {
        fail(ps, "NUL in JSON string is unsupported");
        return false;
    }
    if (c <= 0x7f) {
        s[0] = (char)c;
        n = 1;
    } else if (c <= 0x7ff) {
        s[0] = (char)(0xc0 | (c >> 6));
        s[1] = (char)(0x80 | (c & 0x3f));
        n = 2;
    } else if (c <= 0xffff) {
        s[0] = (char)(0xe0 | (c >> 12));
        s[1] = (char)(0x80 | ((c >> 6) & 0x3f));
        s[2] = (char)(0x80 | (c & 0x3f));
        n = 3;
    } else if (c <= 0x10ffff) {
        s[0] = (char)(0xf0 | (c >> 18));
        s[1] = (char)(0x80 | ((c >> 12) & 0x3f));
        s[2] = (char)(0x80 | ((c >> 6) & 0x3f));
        s[3] = (char)(0x80 | (c & 0x3f));
        n = 4;
    } else {
        fail(ps, "invalid Unicode code point");
        return false;
    }
    return append_string_bytes(ps, b, s, n);
}

static int hex_value(unsigned char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static bool parse_hex4(Parser *ps, unsigned *value)
{
    if ((size_t)(ps->end - ps->p) < 4) {
        fail(ps, "incomplete Unicode escape");
        return false;
    }
    unsigned v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_value((unsigned char)ps->p[i]);
        if (h < 0) {
            fail(ps, "invalid Unicode escape");
            return false;
        }
        v = (v << 4) | (unsigned)h;
    }
    ps->p += 4;
    *value = v;
    return true;
}

/* Return the length of one valid UTF-8 scalar at p, or zero if malformed. */
static size_t utf8_sequence_length(const Parser *ps)
{
    size_t left = (size_t)(ps->end - ps->p);
    if (!left)
        return 0;
    const unsigned char *s = (const unsigned char *)ps->p;
    unsigned char c = s[0];
    if (c < 0x80)
        return 1;

    size_t n;
    unsigned char second_min = 0x80, second_max = 0xbf;
    if (c >= 0xc2 && c <= 0xdf) {
        n = 2;
    } else if (c >= 0xe0 && c <= 0xef) {
        n = 3;
        if (c == 0xe0)
            second_min = 0xa0;
        else if (c == 0xed)
            second_max = 0x9f; /* UTF-16 surrogate range is not scalar UTF-8. */
    } else if (c >= 0xf0 && c <= 0xf4) {
        n = 4;
        if (c == 0xf0)
            second_min = 0x90;
        else if (c == 0xf4)
            second_max = 0x8f; /* Unicode ends at U+10FFFF. */
    } else {
        return 0;
    }
    if (left < n || s[1] < second_min || s[1] > second_max)
        return 0;
    for (size_t i = 2; i < n; i++)
        if (s[i] < 0x80 || s[i] > 0xbf)
            return 0;
    return n;
}

static char *parse_string(Parser *ps)
{
    Buf b = {0};
    buf_addn(&b, "", 0);
    if (ps->p >= ps->end || *ps->p != '"') {
        fail(ps, "expected a string");
        buf_free(&b);
        return NULL;
    }
    ps->p++;

    while (ps->p < ps->end && *ps->p != '"') {
        unsigned char c = (unsigned char)*ps->p;
        if (c == '\\') {
            ps->p++;
            if (ps->p >= ps->end) {
                fail(ps, "incomplete string escape");
                goto bad;
            }
            char escape = *ps->p++;
            switch (escape) {
            case '"': case '\\': case '/':
                if (!append_string_bytes(ps, &b, &escape, 1))
                    goto bad;
                break;
            case 'b': if (!append_string_bytes(ps, &b, "\b", 1)) goto bad; break;
            case 'f': if (!append_string_bytes(ps, &b, "\f", 1)) goto bad; break;
            case 'n': if (!append_string_bytes(ps, &b, "\n", 1)) goto bad; break;
            case 'r': if (!append_string_bytes(ps, &b, "\r", 1)) goto bad; break;
            case 't': if (!append_string_bytes(ps, &b, "\t", 1)) goto bad; break;
            case 'u': {
                unsigned codepoint;
                if (!parse_hex4(ps, &codepoint))
                    goto bad;
                if (codepoint >= 0xd800 && codepoint <= 0xdbff) {
                    if ((size_t)(ps->end - ps->p) < 2 ||
                        ps->p[0] != '\\' || ps->p[1] != 'u') {
                        fail(ps, "high surrogate without low surrogate");
                        goto bad;
                    }
                    ps->p += 2;
                    unsigned low;
                    if (!parse_hex4(ps, &low))
                        goto bad;
                    if (low < 0xdc00 || low > 0xdfff) {
                        fail(ps, "invalid low surrogate");
                        goto bad;
                    }
                    codepoint = 0x10000 + ((codepoint - 0xd800) << 10) +
                                (low - 0xdc00);
                } else if (codepoint >= 0xdc00 && codepoint <= 0xdfff) {
                    fail(ps, "unpaired low surrogate");
                    goto bad;
                }
                if (!put_utf8(ps, &b, codepoint))
                    goto bad;
                break;
            }
            default:
                fail(ps, "invalid string escape");
                goto bad;
            }
        } else {
            if (c < 0x20) {
                fail(ps, "unescaped control character in string");
                goto bad;
            }
            size_t n = utf8_sequence_length(ps);
            if (!n) {
                fail(ps, "invalid UTF-8 in string");
                goto bad;
            }
            if (!append_string_bytes(ps, &b, ps->p, n))
                goto bad;
            ps->p += n;
        }
    }

    if (ps->p >= ps->end) {
        fail(ps, "unterminated string");
        goto bad;
    }
    ps->p++;
    return b.s;

bad:
    buf_free(&b);
    return NULL;
}

static Json *parse_value(Parser *ps, unsigned depth);

static void add_item(Json *j, char *key, Json *value)
{
    if (j->n == j->cap) {
        size_t cap = j->cap ? j->cap * 2 : 8;
        j->items = xrealloc(j->items, cap * sizeof *j->items);
        if (j->type == J_OBJ)
            j->keys = xrealloc(j->keys, cap * sizeof *j->keys);
        j->cap = cap;
    }
    j->items[j->n] = value;
    if (j->type == J_OBJ)
        j->keys[j->n] = key;
    j->n++;
}

static Json *parse_number(Parser *ps, Json *j)
{
    const char *start = ps->p;
    if (ps->p < ps->end && *ps->p == '-')
        ps->p++;

    if (ps->p >= ps->end) {
        fail(ps, "incomplete number");
        return NULL;
    }
    if (*ps->p == '0') {
        ps->p++;
    } else if (*ps->p >= '1' && *ps->p <= '9') {
        do {
            ps->p++;
        } while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9');
    } else {
        fail(ps, "invalid number");
        return NULL;
    }

    if (ps->p < ps->end && *ps->p == '.') {
        ps->p++;
        if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') {
            fail(ps, "fraction requires a digit");
            return NULL;
        }
        while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9')
            ps->p++;
    }

    if (ps->p < ps->end && (*ps->p == 'e' || *ps->p == 'E')) {
        ps->p++;
        if (ps->p < ps->end && (*ps->p == '+' || *ps->p == '-'))
            ps->p++;
        if (ps->p >= ps->end || *ps->p < '0' || *ps->p > '9') {
            fail(ps, "exponent requires a digit");
            return NULL;
        }
        while (ps->p < ps->end && *ps->p >= '0' && *ps->p <= '9')
            ps->p++;
    }

    char *end;
    errno = 0;
    double number = strtod(start, &end);
    if (errno == ERANGE || end != ps->p) {
        fail(ps, "number is out of range or invalid");
        return NULL;
    }
    j->type = J_NUM;
    j->num = number;
    return j;
}

static Json *parse_value(Parser *ps, unsigned depth)
{
    skip_ws(ps);
    if (ps->p >= ps->end) {
        fail(ps, "expected a JSON value");
        return NULL;
    }
    if (ps->nodes >= JSON_MAX_NODES) {
        fail(ps, "JSON document has too many values");
        return NULL;
    }

    Json *j = xcalloc(1, sizeof *j);
    ps->nodes++;
    char c = *ps->p;

    if (c == '{' || c == '[') {
        if (depth >= JSON_MAX_DEPTH) {
            fail(ps, "JSON nesting is too deep");
            json_free(j);
            return NULL;
        }
        j->type = c == '{' ? J_OBJ : J_ARR;
        char close = c == '{' ? '}' : ']';
        ps->p++;
        skip_ws(ps);
        if (ps->p < ps->end && *ps->p == close) {
            ps->p++;
            return j;
        }

        for (;;) {
            char *key = NULL;
            if (j->type == J_OBJ) {
                skip_ws(ps);
                if (ps->p >= ps->end || *ps->p != '"') {
                    fail(ps, "expected an object key");
                    goto bad;
                }
                key = parse_string(ps);
                if (!key)
                    goto bad;
                skip_ws(ps);
                if (ps->p >= ps->end || *ps->p != ':') {
                    free(key);
                    fail(ps, "expected ':' after object key");
                    goto bad;
                }
                ps->p++;
            }

            Json *value = parse_value(ps, depth + 1);
            if (!value) {
                free(key);
                goto bad;
            }
            add_item(j, key, value);
            skip_ws(ps);
            if (ps->p < ps->end && *ps->p == ',') {
                ps->p++;
                continue;
            }
            if (ps->p < ps->end && *ps->p == close) {
                ps->p++;
                return j;
            }
            fail(ps, "expected ',' or closing bracket");
            goto bad;
        }
    }

    if (c == '"') {
        j->type = J_STR;
        j->str = parse_string(ps);
        if (!j->str)
            goto bad;
        return j;
    }
    if (c == 't' && (size_t)(ps->end - ps->p) >= 4 &&
        !memcmp(ps->p, "true", 4)) {
        j->type = J_BOOL;
        j->b = true;
        ps->p += 4;
        return j;
    }
    if (c == 'f' && (size_t)(ps->end - ps->p) >= 5 &&
        !memcmp(ps->p, "false", 5)) {
        j->type = J_BOOL;
        j->b = false;
        ps->p += 5;
        return j;
    }
    if (c == 'n' && (size_t)(ps->end - ps->p) >= 4 &&
        !memcmp(ps->p, "null", 4)) {
        ps->p += 4;
        return j;
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        if (!parse_number(ps, j))
            goto bad;
        return j;
    }

    fail(ps, "unexpected character");
bad:
    json_free(j);
    return NULL;
}

Json *json_parse_n(const char *text, size_t len, char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = 0;
    if (!text) {
        set_error(err, errsz, "missing JSON input");
        return NULL;
    }
    if (len > JSON_MAX_INPUT_BYTES) {
        set_error(err, errsz, "JSON document exceeds the input limit");
        return NULL;
    }

    char *copy = malloc(len + 1);
    if (!copy) {
        set_error(err, errsz, "cannot allocate JSON input buffer");
        return NULL;
    }
    memcpy(copy, text, len);
    copy[len] = 0;

    Parser ps = {copy, copy + len, err, errsz, 0, false};
    Json *j = parse_value(&ps, 0);
    if (j) {
        skip_ws(&ps);
        if (ps.p != ps.end)
            fail(&ps, "trailing data after JSON value");
    }
    if (ps.failed) {
        json_free(j);
        j = NULL;
    }
    free(copy);
    return j;
}

Json *json_parse(const char *text, char *err, size_t errsz)
{
    if (err && errsz)
        err[0] = 0;
    if (!text) {
        set_error(err, errsz, "missing JSON input");
        return NULL;
    }
    size_t len = 0;
    while (len <= JSON_MAX_INPUT_BYTES && text[len])
        len++;
    if (len > JSON_MAX_INPUT_BYTES) {
        set_error(err, errsz, "JSON document exceeds the input limit");
        return NULL;
    }
    return json_parse_n(text, len, err, errsz);
}

const Json *json_get(const Json *obj, const char *key)
{
    if (!obj || obj->type != J_OBJ)
        return NULL;
    for (size_t i = 0; i < obj->n; i++)
        if (!strcmp(obj->keys[i], key))
            return obj->items[i];
    return NULL;
}

void json_free(Json *j)
{
    if (!j)
        return;
    for (size_t i = 0; i < j->n; i++) {
        json_free(j->items[i]);
        if (j->keys)
            free(j->keys[i]);
    }
    free(j->items);
    free(j->keys);
    free(j->str);
    free(j);
}

int64_t json_int(const Json *j)
{
    if (!j)
        rc_fatal("config: missing number");
    if (j->type == J_STR) {
        char *end;
        long long v = strtoll(j->str, &end, 0);
        if (*end || end == j->str)
            rc_fatal("config: '%s' is not a number", j->str);
        return v;
    }
    if (j->type == J_NUM)
        return (int64_t)j->num;
    rc_fatal("config: expected a number");
}
