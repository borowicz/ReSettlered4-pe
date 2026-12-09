/* GOG's offline installer unpacked without running it (inno.h). The installer
 * is Inno Setup 5.6.2 (u) with its data appended. Its file list puts every
 * game file into {tmp} as parts named after their MD5; GOG's script calls in
 * each entry, before_install('md5', 'path', parts) and after_install('md5',
 * packed size, size), name the file and its parts, each part a zlib stream
 * the installer stores as is. Layout and evidence: docs/game-notes.md, GOG
 * offline installer. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../third_party/lzma/LzmaDec.h"
#include "../third_party/tinf/tinf.h"
#include "inno.h"

#define SETUP_DATA_VERSION "Inno Setup Setup Data (5.6.2) (u)"
#define DATA_ENTRY_SIZE 74
/* data entry flags */
#define CALL_FILTER 0x10
#define CHUNK_ENCRYPTED 0x40
#define CHUNK_COMPRESSED 0x80
/* Resource caps for untrusted installer metadata. Fuzz builds override these
 * with smaller values to keep each mutation bounded. */
#ifndef MAX_PART
#define MAX_PART (256u << 20)
#endif
#ifndef INNO_MAX_ENTRIES
#define INNO_MAX_ENTRIES 100000u
#endif
#ifndef INNO_MAX_GAME_FILES
#define INNO_MAX_GAME_FILES 32768u
#endif
#ifndef INNO_MAX_FUZZ_INPUT
#define INNO_MAX_FUZZ_INPUT (4u << 20)
#endif
#ifndef INNO_MAX_HEADER_STORED
#define INNO_MAX_HEADER_STORED (64u << 20)
#endif
#ifndef INNO_MAX_HEADER_DECOMPRESSED
#define INNO_MAX_HEADER_DECOMPRESSED (128u << 20)
#endif
#ifndef INNO_MAX_TOTAL_HEADER_DECOMPRESSED
#define INNO_MAX_TOTAL_HEADER_DECOMPRESSED (256u << 20)
#endif
#ifndef INNO_MAX_TOTAL_GAME_BYTES
#define INNO_MAX_TOTAL_GAME_BYTES (16ull << 30)
#endif
#ifndef INNO_MAX_STRING
#define INNO_MAX_STRING (1u << 20)
#endif

typedef struct {
    SDL_IOStream *f;
    uint64_t size;
    char *err;
    size_t errlen;
} Setup;

static bool fail(Setup *s, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (s->err && s->errlen)
        vsnprintf(s->err, s->errlen, fmt, ap);
    va_end(ap);
    return false;
}

static uint16_t le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t le64(const uint8_t *p)
{
    return le32(p) | (uint64_t)le32(p + 4) << 32;
}

static bool read_at(Setup *s, uint64_t off, void *buf, size_t n)
{
    if (!s->f || (!buf && n) || off > (uint64_t)INT64_MAX ||
        off > s->size || (uint64_t)n > s->size - off)
        return fail(s, "the installer read is outside the input (%zu bytes at %llu)", n,
                    (unsigned long long)off);
    if (SDL_SeekIO(s->f, (Sint64)off, SDL_IO_SEEK_SET) < 0 ||
        SDL_ReadIO(s->f, buf, n) != n)
        return fail(s, "the installer ends early (%zu bytes at %llu)", n, (unsigned long long)off);
    return true;
}

/* ---- MD5 (RFC 1321), the hash GOG's script gives every file and part ---- */

typedef struct {
    uint32_t h[4];
    uint64_t len;
    uint8_t buf[64];
} Md5;

static const uint32_t md5_k[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};
static const uint8_t md5_r[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};

static void md5_block(uint32_t h[4], const uint8_t *p)
{
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 64; i++) {
        uint32_t f;
        int g;
        switch (i / 16) {
        case 0: f = (b & c) | (~b & d), g = i; break;
        case 1: f = (d & b) | (~d & c), g = (5 * i + 1) % 16; break;
        case 2: f = b ^ c ^ d, g = (3 * i + 5) % 16; break;
        default: f = c ^ (b | ~d), g = 7 * i % 16; break;
        }
        uint32_t t = a + f + md5_k[i] + le32(p + 4 * g);
        int r = md5_r[i / 16 * 4 + i % 4];
        a = d, d = c, c = b, b += t << r | t >> (32 - r);
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d;
}

static void md5_init(Md5 *m)
{
    *m = (Md5){{0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476}, 0, {0}};
}

static void md5_update(Md5 *m, const uint8_t *p, size_t n)
{
    size_t have = m->len % 64;
    m->len += n;
    if (have) {
        size_t k = SDL_min(n, 64 - have);
        memcpy(m->buf + have, p, k);
        p += k, n -= k;
        if (have + k < 64)
            return;
        md5_block(m->h, m->buf);
    }
    for (; n >= 64; p += 64, n -= 64)
        md5_block(m->h, p);
    memcpy(m->buf, p, n);
}

static void md5_hex(Md5 *m, char out[33])
{
    uint64_t bits = m->len * 8;
    uint8_t pad[72] = {0x80};
    size_t n = 64 - (m->len + 8) % 64;
    for (int i = 0; i < 8; i++)
        pad[n + (size_t)i] = (uint8_t)(bits >> (8 * i));
    md5_update(m, pad, n + 8);
    for (int i = 0; i < 16; i++)
        snprintf(out + 2 * i, 3, "%02x", (unsigned)(m->h[i / 4] >> (8 * (i % 4))) & 0xff);
}

/* ---- the loader's offset table ---- */

static bool rva_offset(const uint8_t *sec, unsigned nsec, uint32_t rva,
                        uint32_t *off, uint32_t *available)
{
    for (unsigned i = 0; i < nsec; i++, sec += 40) {
        uint32_t va = le32(sec + 12);
        uint32_t virtual_size = le32(sec + 8);
        uint32_t raw_size = le32(sec + 16);
        uint32_t span = SDL_max(virtual_size, raw_size);
        if (rva < va || rva - va >= span)
            continue;

        uint32_t delta = rva - va;
        uint32_t raw = le32(sec + 20);
        /* An RVA in the virtual-only tail has no corresponding file bytes. */
        if (delta >= raw_size || delta > UINT32_MAX - raw)
            return false;
        *off = raw + delta;
        if (available)
            *available = raw_size - delta;
        return true;
    }
    return false;
}

/* The resource directory is relative to base and must stay within its declared
 * IMAGE_DATA_DIRECTORY size, not merely somewhere else in the PE file. */
static bool resource_entry(Setup *s, uint32_t base, uint32_t resource_size,
                           uint32_t dir, int id, uint32_t *to)
{
    uint8_t d[16], e[8];
    if (dir > resource_size || resource_size - dir < sizeof d)
        return fail(s, "the installer's resource directory entry is out of bounds");

    uint64_t directory = (uint64_t)base + dir;
    if (!read_at(s, directory, d, sizeof d))
        return false;
    unsigned n = (unsigned)le16(d + 12) + le16(d + 14);
    size_t available = resource_size - dir - sizeof d;
    if (n > available / sizeof e)
        return fail(s, "the installer's resource directory has an invalid entry count");

    for (unsigned i = 0; i < n; i++) {
        uint64_t entry = directory + sizeof d + (uint64_t)sizeof e * i;
        if (!read_at(s, entry, e, sizeof e))
            return false;
        uint32_t name = le32(e);
        if (id < 0 || (!(name & 0x80000000u) && name == (uint32_t)id)) {
            *to = le32(e + 4);
            return true;
        }
    }
    return false;
}

/* Resource 11111 (RT_RCDATA) of the loader says where the setup headers and the data start. */
static bool find_offsets(Setup *s, uint32_t *headers, uint32_t *data)
{
    uint8_t h[4096];
    if (!read_at(s, 0, h, sizeof h))
        return false;
    uint32_t pe = le32(h + 0x3c);
    if (h[0] != 'M' || h[1] != 'Z' || pe > sizeof h - 24 ||
        memcmp(h + pe, "PE\0\0", 4))
        return fail(s, "the file is not a Windows program");

    unsigned nsec = le16(h + pe + 6), optsz = le16(h + pe + 20);
    size_t opt_off = (size_t)pe + 24u;
    if (optsz < 96u + 3u * 8u || opt_off > sizeof h ||
        optsz > sizeof h - opt_off || le16(h + opt_off) != 0x10b ||
        le32(h + opt_off + 92) < 3u)
        return fail(s, "the file is not a 32-bit Windows program");
    size_t sec_off = opt_off + optsz;
    if (sec_off > sizeof h || nsec > (sizeof h - sec_off) / 40u)
        return fail(s, "the installer's PE section table is out of bounds");

    const uint8_t *opt = h + opt_off, *sec = h + sec_off;
    uint32_t base, resource_available, at, off, data_available;
    uint32_t resource_rva = le32(opt + 96 + 2 * 8);
    uint32_t resource_size = le32(opt + 96 + 2 * 8 + 4);
    uint8_t e[16], t[44];
    if (!resource_size ||
        !rva_offset(sec, nsec, resource_rva, &base, &resource_available) ||
        resource_size > resource_available ||
        !resource_entry(s, base, resource_size, 0, 10, &at) ||
        !(at >> 31) ||
        !resource_entry(s, base, resource_size, at & 0x7fffffff, 11111, &at) ||
        !(at >> 31) ||
        !resource_entry(s, base, resource_size, at & 0x7fffffff, -1, &at) ||
        (at >> 31))
        return fail(s, "the file is no Inno Setup installer: it has no offset table (resource 11111)");

    if (at > resource_size || resource_size - at < sizeof e)
        return fail(s, "the installer's resource data entry is out of bounds");
    uint64_t resource_data = (uint64_t)base + at;
    if (!read_at(s, resource_data, e, sizeof e) ||
        le32(e + 4) < sizeof t ||
        !rva_offset(sec, nsec, le32(e), &off, &data_available) ||
        le32(e + 4) > data_available ||
        !read_at(s, off, t, sizeof t))
        return fail(s, "the file is no Inno Setup installer: it has no offset table (resource 11111)");
    static const uint8_t magic[12] = {'r', 'D', 'l', 'P', 't', 'S', 0xcd, 0xe6, 0xd7, 0x7b, 0x0b, 0x2a};
    if (memcmp(t, magic, sizeof magic) || tinf_crc32(t, 40) != le32(t + 40))
        return fail(s, "the installer's offset table is not that of Inno Setup 5.1.5 or later");
    *headers = le32(t + 32);
    *data = le32(t + 36);
    return true;
}

/* ---- the setup headers ---- */

static void *lzma_alloc(ISzAllocPtr p, size_t n)
{
    (void)p;
    return malloc(n);
}

static void lzma_free(ISzAllocPtr p, void *a)
{
    (void)p;
    free(a);
}

static const ISzAlloc lzma_allocator = {lzma_alloc, lzma_free};

/* One header block from *off on: pieces of up to 4096 bytes, each after its CRC-32,
 * together an LZMA stream with its 5 bytes of properties first. */
static uint8_t *read_block(Setup *s, uint64_t *off, size_t *size)
{
    uint8_t h[9];
    if (!read_at(s, *off, h, sizeof h))
        return NULL;
    uint32_t stored = le32(h + 4);
    if (h[8] > 1 || tinf_crc32(h + 4, 5) != le32(h) ||
        stored > INNO_MAX_HEADER_STORED) {
        fail(s, "a header block of the installer is damaged");
        return NULL;
    }
    uint8_t *raw = malloc(stored + 1u), *out = NULL;
    if (!raw) {
        fail(s, "out of memory");
        goto bad;
    }
    if (!read_at(s, *off + sizeof h, raw, stored))
        goto bad;
    *off += sizeof h + stored;
    size_t n = 0;
    for (size_t i = 0; i < stored;) {
        size_t piece = stored - i < 4 ? 0 : SDL_min((size_t)4096, stored - i - 4);
        if (!piece || tinf_crc32(raw + i + 4, (unsigned)piece) != le32(raw + i)) {
            fail(s, "a header block of the installer fails its checksum");
            goto bad;
        }
        memmove(raw + n, raw + i + 4, piece);
        n += piece, i += 4 + piece;
    }
    if (!h[8]) {
        *size = n;
        return raw;
    }
    CLzmaDec dec;
    LzmaDec_Construct(&dec);
    CLzmaProps properties;
    if (n < LZMA_PROPS_SIZE ||
        LzmaProps_Decode(&properties, raw, LZMA_PROPS_SIZE) != SZ_OK ||
        properties.dicSize > INNO_MAX_HEADER_DECOMPRESSED) {
        fail(s, "a header block of the installer has invalid or oversized LZMA properties");
        goto bad;
    }
    if (LzmaDec_Allocate(&dec, raw, LZMA_PROPS_SIZE, &lzma_allocator) != SZ_OK) {
        LzmaDec_Free(&dec, &lzma_allocator);
        fail(s, "a header block of the installer has no valid LZMA properties");
        goto bad;
    }
    LzmaDec_Init(&dec);
    size_t cap = 1u << 20, len = 0, in = LZMA_PROPS_SIZE;
    for (;;) {
        if (len == cap || !out) {
            cap = out ? cap * 2 : cap;
            uint8_t *more = cap <= INNO_MAX_HEADER_DECOMPRESSED ? realloc(out, cap) : NULL;
            if (!more) {
                LzmaDec_Free(&dec, &lzma_allocator);
                fail(s, "a header block of the installer does not fit into memory");
                goto bad;
            }
            out = more;
        }
        SizeT dl = cap - len, sl = n - in;
        ELzmaStatus st;
        SRes r = LzmaDec_DecodeToBuf(&dec, out + len, &dl, raw + in, &sl, LZMA_FINISH_ANY, &st);
        if (r != SZ_OK || dl > cap - len || sl > n - in) {
            LzmaDec_Free(&dec, &lzma_allocator);
            fail(s, "a header block of the installer does not unpack (LZMA error %d)", (int)r);
            goto bad;
        }
        bool full = dl == cap - len;
        bool progressed = dl != 0 || sl != 0;
        len += dl;
        in += sl;
        if (st == LZMA_STATUS_FINISHED_WITH_MARK ||
            (!full && st == LZMA_STATUS_MAYBE_FINISHED_WITHOUT_MARK)) {
            if (in != n) {
                LzmaDec_Free(&dec, &lzma_allocator);
                fail(s, "a header block of the installer has trailing data after LZMA");
                goto bad;
            }
            break;
        }
        if (!full || !progressed) {
            LzmaDec_Free(&dec, &lzma_allocator);
            fail(s, "a header block of the installer has a truncated or stalled LZMA stream");
            goto bad;
        }
    }
    LzmaDec_Free(&dec, &lzma_allocator);
    free(raw);
    *size = len;
    return out;
bad:
    free(raw);
    free(out);
    return NULL;
}

typedef struct {
    const uint8_t *p, *end;
    bool bad;
} Reader;

static const uint8_t *take(Reader *r, size_t n)
{
    if ((size_t)(r->end - r->p) < n) {
        r->bad = true;
        r->p = r->end;
        return NULL;
    }
    const uint8_t *q = r->p;
    r->p += n;
    return q;
}

static uint32_t u32(Reader *r)
{
    const uint8_t *q = take(r, 4);
    return q ? le32(q) : 0;
}

/* a length, then that many bytes */
static const uint8_t *string(Reader *r, size_t *n)
{
    *n = u32(r);
    return take(r, *n);
}

static void skip_strings(Reader *r, int k)
{
    size_t n;
    while (k-- > 0)
        string(r, &n);
}

/* the next string, UTF-16 as the Unicode installer writes it, in UTF-8 */
static char *utf8_string(Reader *r)
{
    size_t n = 0;
    const uint8_t *p = string(r, &n);
    if (!p || (n & 1u) || n > INNO_MAX_STRING) {
        r->bad = true;
        return NULL;
    }

    /* Three UTF-8 bytes per UTF-16 code unit is a conservative upper bound. */
    size_t capacity = (n / 2u) * 3u + 1u;
    char *s = malloc(capacity);
    if (!s)
        return NULL;
    char *o = s;

    for (size_t i = 0; i < n; i += 2) {
        uint32_t codepoint = le16(p + i);
        if (!codepoint) {
            r->bad = true;      /* the public representation is NUL-terminated */
            free(s);
            return NULL;
        }
        if (codepoint >= 0xd800 && codepoint <= 0xdbff) {
            if (i + 3 >= n) {
                r->bad = true;
                free(s);
                return NULL;
            }
            uint32_t low = le16(p + i + 2);
            if (low < 0xdc00 || low > 0xdfff) {
                r->bad = true;
                free(s);
                return NULL;
            }
            codepoint = 0x10000 + ((codepoint - 0xd800) << 10) + (low - 0xdc00);
            i += 2;
        } else if (codepoint >= 0xdc00 && codepoint <= 0xdfff) {
            r->bad = true;
            free(s);
            return NULL;
        }

        if (codepoint < 0x80) {
            *o++ = (char)codepoint;
        } else if (codepoint < 0x800) {
            *o++ = (char)(0xc0 | (codepoint >> 6));
            *o++ = (char)(0x80 | (codepoint & 0x3f));
        } else if (codepoint < 0x10000) {
            *o++ = (char)(0xe0 | (codepoint >> 12));
            *o++ = (char)(0x80 | ((codepoint >> 6) & 0x3f));
            *o++ = (char)(0x80 | (codepoint & 0x3f));
        } else {
            *o++ = (char)(0xf0 | (codepoint >> 18));
            *o++ = (char)(0x80 | ((codepoint >> 12) & 0x3f));
            *o++ = (char)(0x80 | ((codepoint >> 6) & 0x3f));
            *o++ = (char)(0x80 | (codepoint & 0x3f));
        }
    }
    *o = 0;
    return s;
}

/* ---- GOG's script calls ---- */

#define ARG_LEN 1024

/* The arguments of the Pascal call name('text', 12, ...) in s: quoted ones
 * without the quotes and with '' as a quote. How many, 0 if s is no such call. */
static int call_args(const char *s, const char *name, char args[][ARG_LEN], int max)
{
    if (!s || !name || !args || max <= 0)
        return 0;
    size_t k = strlen(name);
    while (*s == ' ')
        s++;
    if (strncmp(s, name, k) || s[k] != '(')
        return 0;
    s += k + 1;
    for (int n = 0; n < max;) {
        while (*s == ' ')
            s++;
        char *o = args[n], *end = o + ARG_LEN - 1;
        bool truncated = false;
        if (*s == '\'') {
            for (s++;; s++) {
                if (!*s)
                    return 0;
                if (*s == '\'' && *++s != '\'')
                    break;
                if (o < end)
                    *o++ = *s;
                else
                    truncated = true;
            }
        } else {
            for (; *s && *s != ',' && *s != ')' && *s != ' '; s++) {
                if (o < end)
                    *o++ = *s;
                else
                    truncated = true;
            }
        }
        if (truncated)
            return 0;
        *o = 0;
        n++;
        while (*s == ' ')
            s++;
        if (*s == ')')
            return n;
        if (*s++ != ',')
            return 0;
    }
    return 0;
}

/* check_if_install('en-US#pl-PL#', ...) limits a file to languages. The GOG copy
 * installs English (docs/game-notes.md), so a file for other languages only is left out. */
static bool for_english(const char *check)
{
    char a[3][ARG_LEN];
    if (call_args(check, "check_if_install", a, 3) < 1 || !a[0][0])
        return true;
    for (const char *t = a[0]; *t;) {
        size_t n = strcspn(t, "#");
        if (n == 5 && !strncmp(t, "en-US", 5))
            return true;
        t += n + (t[n] == '#');
    }
    return false;
}

#ifdef _WIN32
static unsigned char ascii_upper(unsigned char c)
{
    return c >= 'a' && c <= 'z' ? (unsigned char)(c - ('a' - 'A')) : c;
}

static bool ascii_name_is(const char *name, size_t length, const char *reserved)
{
    size_t expected = strlen(reserved);
    if (length != expected)
        return false;
    for (size_t i = 0; i < length; i++)
        if (ascii_upper((unsigned char)name[i]) != (unsigned char)reserved[i])
            return false;
    return true;
}

/* Win32 resolves DOS device names even when they appear below a directory.
 * Reject those aliases, trailing dots/spaces and characters Win32 cannot name. */
static bool windows_safe_component(const char *name, size_t length)
{
    if (!length || name[length - 1] == '.' || name[length - 1] == ' ')
        return false;
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == '<' || c == '>' || c == '"' ||
            c == '|' || c == '?' || c == '*')
            return false;
    }

    size_t base = 0;
    while (base < length && name[base] != '.')
        base++;
    while (base && name[base - 1] == ' ')
        base--;

    if (ascii_name_is(name, base, "CON") || ascii_name_is(name, base, "PRN") ||
        ascii_name_is(name, base, "AUX") || ascii_name_is(name, base, "NUL") ||
        ascii_name_is(name, base, "CONIN$") || ascii_name_is(name, base, "CONOUT$") ||
        ascii_name_is(name, base, "CLOCK$"))
        return false;
    bool com_or_lpt = ascii_name_is(name, 3, "COM") ||
                      ascii_name_is(name, 3, "LPT");
    if (base == 4 && com_or_lpt && name[3] >= '1' && name[3] <= '9')
        return false;
    /* Windows also reserves COM/LPT with superscript 1, 2 and 3. */
    if (base == 5 && com_or_lpt && name[3] == (char)0xc2 &&
        ((unsigned char)name[4] == 0xb9 || (unsigned char)name[4] == 0xb2 ||
         (unsigned char)name[4] == 0xb3))
        return false;
    return true;
}
#endif

/* A relative path below the game folder, with / separators. */
static bool safe_path(char *p)
{
    for (char *c = p; *c; c++)
        if (*c == '\\')
            *c = '/';
    size_t length = strlen(p);
    if (!length || p[0] == '/' || p[length - 1] == '/' ||
        strchr(p, ':') || length >= ARG_LEN)
        return false;
    for (const char *c = p; *c;) {
        size_t n = strcspn(c, "/");
        if (n == 0 || (n == 1 && c[0] == '.') || (n == 2 && c[0] == '.' && c[1] == '.'))
            return false;
#ifdef _WIN32
        if (!windows_safe_component(c, n))
            return false;
#endif
        c += n + (c[n] == '/');
    }
    return true;
}

#ifdef INNO_TESTING
bool inno_test_safe_path(const char *path)
{
    if (!path)
        return false;
    size_t length = strlen(path);
    if (length >= ARG_LEN)
        return false;
    char copy[ARG_LEN];
    memcpy(copy, path, length + 1);
    return safe_path(copy);
}
#endif

typedef struct {
    char *check, *after, *before;
    uint32_t location;
} FileEntry;

typedef struct {
    uint32_t slice0, slice1, flags;
    uint64_t chunk, offset, size;   /* chunk: where in the installer */
} DataEntry;

typedef struct {
    uint32_t location;
    uint64_t packed, size;
    char md5[33];
} Part;

typedef struct {
    char path[ARG_LEN], md5[33];
    int first, nparts, have;
    bool english;
} GameFile;

typedef struct {
    uint8_t *b1, *b2, *packed, *part;
    FileEntry *files;
    uint32_t nfiles;
    DataEntry *data;
    uint32_t ndata;
    Part *parts;
    int nparts;
    GameFile *game;
    int ngame;
} Unpack;

static bool read_headers(Setup *s, Unpack *u)
{
    uint32_t headers, data_start;
    char version[65] = {0};
    if (!find_offsets(s, &headers, &data_start) || !read_at(s, headers, version, 64))
        return false;
    if (strcmp(version, SETUP_DATA_VERSION))
        return fail(s, "the installer's setup data is \"%s\"; ReSettlered IV reads \"%s\", the one of GOG's "
                       "installer for version 2.50.1516", version, SETUP_DATA_VERSION);
    uint64_t off = headers + 64u;
    size_t n1, n2;
    if (!(u->b1 = read_block(s, &off, &n1)) ||
        !(u->b2 = read_block(s, &off, &n2)))
        return false;
    if (n1 > INNO_MAX_TOTAL_HEADER_DECOMPRESSED ||
        n2 > INNO_MAX_TOTAL_HEADER_DECOMPRESSED - n1)
        return fail(s, "the installer's combined setup headers exceed the memory limit");

    /* The entry layouts of 5.6.2 (u), field by field in docs/game-notes.md). */
    Reader r = {u->b1, u->b1 + n1, false};
    skip_strings(&r, 30 + 4);
    uint32_t count[16];
    for (int i = 0; i < 16; i++)
        count[i] = u32(&r);
    take(&r, 87);
    const uint8_t *flags = take(&r, 6);
    if (r.bad)
        return fail(s, "the installer's setup header does not read as Inno Setup 5.6.2 (u)");
    for (size_t i = 0; i < SDL_arraysize(count); i++)
        if (count[i] > INNO_MAX_ENTRIES)
            return fail(s, "the installer's setup header declares too many entries");
    if (count[7] > INNO_MAX_GAME_FILES)
        return fail(s, "the installer's file list is too large");
    if (flags[4] & 0x10)
        return fail(s, "the installer is encrypted");
    for (uint32_t i = 0; i < count[0] && !r.bad; i++)
        skip_strings(&r, 10), take(&r, 4 + 16 + 1);
    for (uint32_t i = 0; i < count[1] && !r.bad; i++)
        skip_strings(&r, 2), take(&r, 4);
    for (uint32_t i = 0; i < count[2] && !r.bad; i++)
        skip_strings(&r, 1);
    for (uint32_t i = 0; i < count[3] && !r.bad; i++)
        skip_strings(&r, 4), take(&r, 20 + 1 + 1 + 8);
    for (uint32_t i = 0; i < count[4] && !r.bad; i++)
        skip_strings(&r, 5), take(&r, 8 + 4 + 1 + 20 + 1 + 8);
    for (uint32_t i = 0; i < count[5] && !r.bad; i++)
        skip_strings(&r, 6), take(&r, 4 + 1 + 20 + 1);
    for (uint32_t i = 0; i < count[6] && !r.bad; i++)
        skip_strings(&r, 7), take(&r, 4 + 20 + 2 + 1);
    u->nfiles = count[7];
    if (!(u->files = calloc(u->nfiles + 1u, sizeof *u->files)))
        return fail(s, "out of memory");
    for (uint32_t i = 0; i < u->nfiles && !r.bad; i++) {
        FileEntry *f = &u->files[i];
        skip_strings(&r, 7);
        f->check = utf8_string(&r);
        f->after = utf8_string(&r);
        f->before = utf8_string(&r);
        take(&r, 20);
        f->location = u32(&r);
        take(&r, 4 + 8 + 2 + 4 + 1);
        if (!f->check || !f->after || !f->before)
            return fail(s, "out of memory");
    }
    if (r.bad)
        return fail(s, "the installer's file list does not read as Inno Setup 5.6.2 (u)");

    u->ndata = count[8];
    if (n2 != (size_t)u->ndata * DATA_ENTRY_SIZE)
        return fail(s, "the installer's data list has %zu bytes for %u entries, not %d each", n2, u->ndata,
                    DATA_ENTRY_SIZE);
    if (!(u->data = calloc(u->ndata + 1u, sizeof *u->data)))
        return fail(s, "out of memory");
    for (uint32_t i = 0; i < u->ndata; i++) {
        const uint8_t *p = u->b2 + (size_t)i * DATA_ENTRY_SIZE;
        u->data[i] = (DataEntry){le32(p), le32(p + 4), le16(p + 72), (uint64_t)data_start + le32(p + 8),
                                 le64(p + 12), le64(p + 20)};
    }
    return true;
}

static bool parse_decimal(const char *text, uint64_t max, uint64_t *value)
{
    if (!text || !*text || !value)
        return false;
    uint64_t result = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p < '0' || *p > '9')
            return false;
        uint64_t digit = (uint64_t)(*p - '0');
        if (digit > max || result > (max - digit) / 10u)
            return false;
        result = result * 10u + digit;
    }
    *value = result;
    return true;
}

static bool parse_md5(const char *text, char out[33])
{
    if (!text || strlen(text) != 32)
        return false;
    for (size_t i = 0; i < 32; i++) {
        unsigned char c = (unsigned char)text[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F')))
            return false;
        out[i] = (char)(c >= 'A' && c <= 'F' ? c + ('a' - 'A') : c);
    }
    out[32] = 0;
    return true;
}

/* GOG's game files and their parts from the script calls, in the file list's order */
static bool find_game_files(Setup *s, Unpack *u)
{
    u->parts = calloc((size_t)u->nfiles + 1u, sizeof *u->parts);
    u->game = calloc((size_t)u->nfiles + 1u, sizeof *u->game);
    if (!u->parts || !u->game)
        return fail(s, "out of memory");

    char a[4][ARG_LEN];
    GameFile *cur = NULL;
    for (uint32_t i = 0; i < u->nfiles; i++) {
        FileEntry *f = &u->files[i];
        int n = call_args(f->before, "before_install", a, 4);
        if (n) {
            uint64_t part_count;
            char md5[33];
            if (cur && cur->have != cur->nparts)
                return fail(s, "%s has %d of its %d parts in the installer",
                            cur->path, cur->have, cur->nparts);
            if (n < 3 || u->ngame >= (int)u->nfiles ||
                !parse_md5(a[0], md5) ||
                !parse_decimal(a[2], u->nfiles - u->nparts, &part_count) ||
                !part_count || !safe_path(a[1]))
                return fail(s, "unexpected GOG file entry in the installer: %s", f->before);

            cur = &u->game[u->ngame++];
            size_t path_len = strlen(a[1]);
            if (path_len >= sizeof cur->path)
                return fail(s, "a game path in the installer is too long");
            memcpy(cur->path, a[1], path_len + 1);
            memcpy(cur->md5, md5, sizeof cur->md5);
            cur->nparts = (int)part_count;
            cur->first = u->nparts;
            cur->english = for_english(f->check);
        } else if (call_args(f->before, "before_install_dependency", a, 4)) {
            cur = NULL;         /* a redistributable (DirectX and the like), not the game */
        }

        n = call_args(f->after, "after_install", a, 4);
        if (n) {
            char md5[33];
            uint64_t packed, unpacked;
            if (!cur || cur->have == cur->nparts || n < 3 ||
                !parse_md5(a[0], md5) ||
                !parse_decimal(a[1], MAX_PART, &packed) || !packed ||
                !parse_decimal(a[2], MAX_PART, &unpacked) || !unpacked ||
                f->location >= u->ndata || u->nparts >= (int)u->nfiles)
                return fail(s, "unexpected GOG file part in the installer: %s", f->after);

            Part *p = &u->parts[u->nparts++];
            p->location = f->location;
            p->packed = packed;
            p->size = unpacked;
            memcpy(p->md5, md5, sizeof p->md5);
            cur->have++;
        }
    }

    if (cur && cur->have != cur->nparts)
        return fail(s, "%s has %d of its %d parts in the installer",
                    cur->path, cur->have, cur->nparts);
    if (!u->ngame)
        return fail(s, "the installer names no game files the way GOG's installers do");

    for (int i = 0; i < u->ngame; i++)
        for (int j = 0; j < i; j++)
            if (u->game[i].english && u->game[j].english &&
                !SDL_strcasecmp(u->game[i].path, u->game[j].path))
                return fail(s, "the installer has %s twice", u->game[i].path);
    return true;
}

/* one part into u->part, checked against its MD5 */
static bool read_part(Setup *s, Unpack *u, const GameFile *g, const Part *p)
{
    const DataEntry *d = &u->data[p->location];
    if (d->slice0 || d->slice1)
        return fail(s, "%s lies in a second file of the installer (a .bin), which ReSettlered IV does not read yet",
                    g->path);
    if (d->flags & (CHUNK_ENCRYPTED | CHUNK_COMPRESSED | CALL_FILTER))
        return fail(s, "%s is packed in the installer in a way ReSettlered IV does not read yet (flags %#x)",
                    g->path, (unsigned)d->flags);
    if (d->size != p->packed || p->packed > MAX_PART || p->size > MAX_PART)
        return fail(s, "the installer's sizes of %s do not match", g->path);
    uint8_t magic[4];
    if (!read_at(s, d->chunk, magic, sizeof magic))
        return false;
    if (memcmp(magic, "zlb\x1a", 4))
        return fail(s, "the installer's data for %s does not start where its list says", g->path);
    if (d->chunk > UINT64_MAX - 4u ||
        d->offset > UINT64_MAX - (d->chunk + 4u))
        return fail(s, "the data offset of %s overflows", g->path);
    uint64_t packed_offset = d->chunk + 4u + d->offset;
    if (!read_at(s, packed_offset, u->packed, (size_t)p->packed))
        return false;
    unsigned int len = (unsigned int)p->size;
    if (tinf_zlib_uncompress(u->part, &len, u->packed, (unsigned int)p->packed) != TINF_OK || len != p->size)
        return fail(s, "a part of %s does not inflate", g->path);
    Md5 m;
    char md5[33];
    md5_init(&m);
    md5_update(&m, u->part, len);
    md5_hex(&m, md5);
    if (strcmp(md5, p->md5))
        return fail(s, "a part of %s is damaged (MD5 %s, not %s)", g->path, md5, p->md5);
    return true;
}

static bool write_file(Setup *s, Unpack *u, const GameFile *g, const char *dest, uint64_t *done, uint64_t total,
                       InnoProgress progress)
{
    char out[3072], dir[3072];
    int out_len = snprintf(out, sizeof out, "%s/%s", dest, g->path);
    if (out_len < 0 || (size_t)out_len >= sizeof out)
        return fail(s, "the output path for %s is too long", g->path);
    int dir_len = snprintf(dir, sizeof dir, "%s", out);
    if (dir_len < 0 || (size_t)dir_len >= sizeof dir)
        return fail(s, "the output directory for %s is too long", g->path);
    char *last_separator = strrchr(dir, '/');
    if (!last_separator)
        return fail(s, "the output path for %s is invalid", g->path);
    *last_separator = 0;
    if (!SDL_CreateDirectory(dir))
        return fail(s, "cannot create %s: %s", dir, SDL_GetError());
    SDL_IOStream *o = SDL_IOFromFile(out, "wb");
    if (!o)
        return fail(s, "cannot write %s: %s", out, SDL_GetError());
    Md5 whole;
    md5_init(&whole);
    for (int i = 0; i < g->nparts; i++) {
        const Part *p = &u->parts[g->first + i];
        bool ok = read_part(s, u, g, p);
        if (ok && SDL_WriteIO(o, u->part, (size_t)p->size) != p->size)
            ok = fail(s, "cannot write %s: %s", out, SDL_GetError());
        if (!ok) {
            SDL_CloseIO(o);
            return false;
        }
        md5_update(&whole, u->part, (size_t)p->size);
        *done += p->size;
        if (progress)
            progress(*done, total);
    }
    if (!SDL_CloseIO(o))
        return fail(s, "cannot write %s: %s", out, SDL_GetError());
    char md5[33];
    md5_hex(&whole, md5);
    if (strcmp(md5, g->md5))
        return fail(s, "%s is damaged (MD5 %s, not %s)", g->path, md5, g->md5);
    return true;
}

static bool unpack(Setup *s, Unpack *u, const char *dest, InnoProgress progress)
{
    if (!read_headers(s, u) || !find_game_files(s, u))
        return false;
    uint64_t total = 0, done = 0, packed = 0, size = 0;
    for (int i = 0; i < u->ngame; i++) {
        if (!u->game[i].english)
            continue;
        for (int k = 0; k < u->game[i].nparts; k++) {
            const Part *p = &u->parts[u->game[i].first + k];
            if (total > INNO_MAX_TOTAL_GAME_BYTES ||
                p->size > INNO_MAX_TOTAL_GAME_BYTES - total)
                return fail(s, "the installer's total game data exceeds the extraction limit");
            total += p->size;
            packed = SDL_max(packed, p->packed);
            size = SDL_max(size, p->size);
        }
    }
    if (packed > MAX_PART || size > MAX_PART || !(u->packed = malloc(packed + 1)) || !(u->part = malloc(size + 1)))
        return fail(s, "out of memory for parts of %llu bytes", (unsigned long long)size);
    for (int i = 0; i < u->ngame; i++)
        if (u->game[i].english && !write_file(s, u, &u->game[i], dest, &done, total, progress))
            return false;
    return true;
}

static void unpack_free(Unpack *u)
{
    for (uint32_t i = 0; u->files && i < u->nfiles; i++) {
        free(u->files[i].check);
        free(u->files[i].after);
        free(u->files[i].before);
    }
    free(u->files);
    free(u->data);
    free(u->parts);
    free(u->game);
    free(u->b1);
    free(u->b2);
    free(u->packed);
    free(u->part);
}

bool inno_unpack(const char *setup, const char *dest, InnoProgress progress, char *err, size_t errlen)
{
    Setup s = {.f = SDL_IOFromFile(setup, "rb"), .err = err, .errlen = errlen};
    if (!s.f)
        return fail(&s, "cannot open %s: %s", setup, SDL_GetError());
    Sint64 input_size = SDL_GetIOSize(s.f);
    if (input_size < 0) {
        SDL_CloseIO(s.f);
        s.f = NULL;
        return fail(&s, "cannot determine installer size: %s", SDL_GetError());
    }
    s.size = (uint64_t)input_size;
    Unpack u = {0};
    bool ok = unpack(&s, &u, dest, progress);
    SDL_CloseIO(s.f);
    unpack_free(&u);
    return ok;
}

#ifdef INNO_FUZZING
/* Parse the same PE/resources/headers/GOG records and inflate each selected
 * data part, but never create files or touch an external destination. The
 * memory stream borrows the libFuzzer input for this synchronous call. */
bool inno_fuzz_parse_bytes(const uint8_t *bytes, size_t length)
{
    if ((!bytes && length) || length > INNO_MAX_FUZZ_INPUT)
        return false;
    static const uint8_t empty_input = 0;
    if (!bytes)
        bytes = &empty_input;

    SDL_IOStream *stream = SDL_IOFromConstMem(bytes, length);
    if (!stream)
        return false;

    char err[160] = {0};
    Setup setup = {.f = stream, .size = length, .err = err, .errlen = sizeof err};
    Unpack unpacked = {0};
    bool ok = read_headers(&setup, &unpacked) &&
              find_game_files(&setup, &unpacked);

    uint64_t max_packed = 0, max_part = 0, total_expanded = 0;
    if (ok) {
        for (int i = 0; i < unpacked.ngame && ok; i++) {
            const GameFile *game = &unpacked.game[i];
            if (!game->english)
                continue;
            for (int k = 0; k < game->nparts; k++) {
                const Part *part = &unpacked.parts[game->first + k];
                if (!part->packed || !part->size ||
                    part->packed > MAX_PART || part->size > MAX_PART ||
                    total_expanded > INNO_MAX_TOTAL_GAME_BYTES ||
                    part->size > INNO_MAX_TOTAL_GAME_BYTES - total_expanded) {
                    ok = false;
                    break;
                }
                total_expanded += part->size;
                if (part->packed > max_packed)
                    max_packed = part->packed;
                if (part->size > max_part)
                    max_part = part->size;
            }
        }
    }

    if (ok) {
        unpacked.packed = malloc((size_t)max_packed + 1u);
        unpacked.part = malloc((size_t)max_part + 1u);
        if (!unpacked.packed || !unpacked.part)
            ok = false;
    }

    if (ok) {
        for (int i = 0; i < unpacked.ngame && ok; i++) {
            const GameFile *game = &unpacked.game[i];
            if (!game->english)
                continue;

            Md5 whole;
            md5_init(&whole);
            for (int k = 0; k < game->nparts; k++) {
                const Part *part = &unpacked.parts[game->first + k];
                if (!read_part(&setup, &unpacked, game, part)) {
                    ok = false;
                    break;
                }
                md5_update(&whole, unpacked.part, (size_t)part->size);
            }
            if (ok) {
                char actual[33];
                md5_hex(&whole, actual);
                if (strcmp(actual, game->md5))
                    ok = false;
            }
        }
    }

    SDL_CloseIO(stream);
    unpack_free(&unpacked);
    return ok;
}
#endif
