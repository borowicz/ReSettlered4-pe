/* Standalone regression tests for the production JSON parser. */
#define S4R_RECOMP_H
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *s;
    size_t len, cap;
} Buf;

typedef enum { J_NULL, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ } JType;
typedef struct Json {
    JType type;
    double num;
    bool b;
    char *str;
    struct Json **items;
    char **keys;
    size_t n, cap;
} Json;

void *xcalloc(size_t n, size_t m)
{
    void *p = calloc(n ? n : 1, m ? m : 1);
    if (!p)
        abort();
    return p;
}

void *xrealloc(void *old, size_t size)
{
    void *p = realloc(old, size ? size : 1);
    if (!p)
        abort();
    return p;
}

void buf_addn(Buf *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 16;
        while (cap < b->len + n + 1)
            cap *= 2;
        b->s = xrealloc(b->s, cap);
        b->cap = cap;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}

void buf_free(Buf *b)
{
    free(b->s);
    b->s = NULL;
    b->len = b->cap = 0;
}

_Noreturn void rc_fatal(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    abort();
}

void json_free(Json *j);
#include "../recomp/json.c"

static void check(bool ok, const char *message)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", message);
        exit(1);
    }
}

static void reject_n(const char *text, size_t len, const char *message)
{
    char err[160] = {0};
    Json *j = json_parse_n(text, len, err, sizeof err);
    if (j)
        json_free(j);
    check(j == NULL, message);
    check(err[0] != 0, "parser reports a useful error");
}

static void reject(const char *text, const char *message)
{
    reject_n(text, strlen(text), message);
}

static void test_valid_values(void)
{
    const char input[] = "{\"enabled\":true,\"nothing\":null,\"count\":-1.25e2,\"name\":\"line\\nnext\"}";
    char err[160] = {0};
    Json *j = json_parse_n(input, sizeof input - 1, err, sizeof err);
    check(j && j->type == J_OBJ, "parse valid JSON object");
    const Json *enabled = json_get(j, "enabled");
    const Json *nothing = json_get(j, "nothing");
    const Json *count = json_get(j, "count");
    const Json *name = json_get(j, "name");
    check(enabled && enabled->type == J_BOOL && enabled->b, "parse boolean");
    check(nothing && nothing->type == J_NULL, "parse null");
    check(count && count->type == J_NUM && count->num == -125.0, "parse strict exponent number");
    check(name && name->type == J_STR && strcmp(name->str, "line\nnext") == 0,
          "decode standard string escapes");
    json_free(j);
}

static void test_unicode(void)
{
    const char input[] = "{\"rocket\":\"\\uD83D\\uDE80\",\"accent\":\"\\u00E9\",\"slash\":\"\\/\"}";
    char err[160] = {0};
    Json *j = json_parse(input, err, sizeof err);
    check(j != NULL, "parse valid Unicode escapes");
    const Json *rocket = json_get(j, "rocket");
    const Json *accent = json_get(j, "accent");
    const Json *slash = json_get(j, "slash");
    check(rocket && strcmp(rocket->str, "\xF0\x9F\x9A\x80") == 0,
          "combine UTF-16 surrogate pair");
    check(accent && strcmp(accent->str, "\xC3\xA9") == 0,
          "encode BMP Unicode escape");
    check(slash && strcmp(slash->str, "/") == 0, "decode escaped slash");
    json_free(j);

    const char raw_utf8[] = {'"', 'c', 'a', 'f', (char)0xc3, (char)0xa9, '"'};
    j = json_parse_n(raw_utf8, sizeof raw_utf8, err, sizeof err);
    check(j && j->type == J_STR && strcmp(j->str, "caf\xC3\xA9") == 0,
          "accept valid raw UTF-8 without a terminator");
    json_free(j);
}

static void test_rejections(void)
{
    reject("\"\\u12\"", "reject truncated Unicode escape");
    reject("\"\\uG000\"", "reject non-hex Unicode escape");
    reject("\"\\uD800\"", "reject unpaired high surrogate");
    reject("\"\\uDC00\"", "reject unpaired low surrogate");
    reject("\"\\q\"", "reject unknown string escape");
    reject("[01]", "reject leading zero in number");
    reject("[1.]", "reject fraction without digits");
    reject("[1e]", "reject exponent without digits");
    reject("[+1]", "reject leading plus");
    reject("[NaN]", "reject NaN");
    reject("[Infinity]", "reject Infinity");
    reject("[truex]", "reject literal suffix");
    reject("{\"a\":1,}", "reject trailing object comma");
    reject("[1,]", "reject trailing array comma");
    reject("{\"a\" 1}", "reject missing colon");
    reject("{} trailing", "reject trailing root data");
    reject("1e9999", "reject overflowing number");
    reject("\"\\u0000\"", "reject embedded NUL in C-string representation");

    const char control[] = {'"', 'a', 1, '"'};
    reject_n(control, sizeof control, "reject unescaped control character");

    const char invalid_utf8[] = {'"', (char)0xc0, (char)0x80, '"'};
    reject_n(invalid_utf8, sizeof invalid_utf8, "reject invalid UTF-8");

    const char embedded_nul[] = {'{', '}', 0, 'x'};
    reject_n(embedded_nul, sizeof embedded_nul, "reject embedded NUL and hidden trailing bytes");

    reject("", "reject empty document");
    reject("   ", "reject whitespace-only document");
}

static void test_limits(void)
{
    char deep[160];
    size_t deep_len = 0;
    for (int i = 0; i < 66; i++)
        deep[deep_len++] = '[';
    deep[deep_len++] = '0';
    for (int i = 0; i < 66; i++)
        deep[deep_len++] = ']';
    reject_n(deep, deep_len, "enforce maximum nesting depth");

    const size_t string_size = 1024u * 1024u + 2u;
    char *long_string = malloc(string_size);
    check(long_string != NULL, "allocate oversized string fixture");
    long_string[0] = '"';
    memset(long_string + 1, 'a', string_size - 2);
    long_string[string_size - 1] = '"';
    reject_n(long_string, string_size, "enforce maximum decoded string length");
    free(long_string);

    const size_t nodes = 100001;
    char *many_values = malloc(nodes * 2 + 2);
    check(many_values != NULL, "allocate oversized node fixture");
    size_t pos = 0;
    many_values[pos++] = '[';
    for (size_t i = 0; i < nodes; i++) {
        if (i)
            many_values[pos++] = ',';
        many_values[pos++] = '0';
    }
    many_values[pos++] = ']';
    reject_n(many_values, pos, "enforce maximum JSON node count");
    free(many_values);

    char *too_large = malloc(8u * 1024u * 1024u + 1u);
    check(too_large != NULL, "allocate oversized document fixture");
    memset(too_large, ' ', 8u * 1024u * 1024u + 1u);
    reject_n(too_large, 8u * 1024u * 1024u + 1u, "enforce maximum input size");
    free(too_large);
}

int main(void)
{
    test_valid_values();
    test_unicode();
    test_rejections();
    test_limits();
    puts("PASS: JSON parser tests");
    return 0;
}
