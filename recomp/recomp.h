/* The recompiler: the game's PE modules to C. */
#ifndef S4R_RECOMP_H
#define S4R_RECOMP_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../common/pe.h"
#include "../common/sha256.h"

/* MinGW's "printf" format checks msvcrt's dialect, which lacks %zu */
#ifdef __MINGW32__
#define FMT_PRINTF(a, b) __attribute__((format(gnu_printf, a, b)))
#else
#define FMT_PRINTF(a, b) __attribute__((format(printf, a, b)))
#endif

/* util.c */

extern void (*rc_fatal_handler)(const char *msg);
_Noreturn void rc_fatal(const char *fmt, ...) FMT_PRINTF(1, 2);
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t m);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);

/* Strings of one generated function; freed together by arena_reset(). */
char *af(const char *fmt, ...) FMT_PRINTF(1, 2);
char *avf(const char *fmt, va_list ap);
char *astrdup(const char *s);
void arena_reset(void);

typedef struct {
    char *s;
    size_t len, cap;
} Buf;
void buf_add(Buf *b, const char *s);
void buf_addn(Buf *b, const char *s, size_t n);
void buf_addf(Buf *b, const char *fmt, ...) FMT_PRINTF(2, 3);
void buf_free(Buf *b);

typedef struct {
    uint32_t *v;
    size_t n, cap;
} U32Vec;
void vec_push(U32Vec *v, uint32_t x);
bool vec_has(const U32Vec *v, uint32_t x);

/* uint32 -> pointer, open addressing; a set stores (void *)1 */
typedef struct {
    uint32_t *keys;
    void **vals;
    uint8_t *state;             /* 0 free, 1 used, 2 deleted */
    size_t cap, n, used;
} Map;
void *map_get(const Map *m, uint32_t k);
bool map_has(const Map *m, uint32_t k);
void map_put(Map *m, uint32_t k, void *v);
void map_del(Map *m, uint32_t k);
void map_clear(Map *m);
void map_free(Map *m);
uint32_t *map_sorted_keys(const Map *m, size_t *n);
#define SET_ADD(m, k) map_put((m), (k), (void *)1)

char *astr_replace(const char *s, const char *old, const char *rep);
char *ajoin(char **parts, size_t n, const char *sep);

bool read_file(const char *path, uint8_t **data, size_t *size);
bool write_if_changed(const char *path, const char *text, size_t len);
char *find_file(const char *dir, const char *name);

/* json.c */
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
Json *json_parse(const char *text, char *err, size_t errsz);
Json *json_parse_n(const char *text, size_t len, char *err, size_t errsz);
const Json *json_get(const Json *obj, const char *key);
void json_free(Json *j);
int64_t json_int(const Json *j);

/* an.c */
enum { OP_REG, OP_IMM, OP_MEM, OP_OTHER };

typedef struct {
    int kind;
    int size;
    const char *reg;            /* OP_REG */
    uint32_t imm;               /* OP_IMM */
    const char *seg, *base, *index;   /* OP_MEM, NULL when absent */
    int scale;
    uint32_t disp;
} Operand;

enum { REP_NONE, REP_REP, REP_REPNE };

typedef struct {
    uint32_t addr;
    int size;
    char mn[32];
    int rep;
    bool lock;
    int nops;
    Operand ops[8];
    uint8_t raw[16];
    char *text;
    bool op16, ad16;
    const char *segovr;
} Insn;

#define INSN_END(i) ((i)->addr + (uint32_t)(i)->size)

typedef struct {
    uint32_t *targets;
    size_t n;
    uint32_t first;             /* unused slots before the first target */
    uint32_t below;             /* slots below the instruction's address (negated index) */
} Table;

/* One module, mapped and relocated to the base it gets at run time. */
typedef struct {
    const char *name;
    PEFile *pe;
    uint32_t base, size;
    const uint8_t *mem;         /* size bytes */
    bool relocs;                /* has a relocation directory */
    Map fixup_at;               /* address of a relocated dword -> 1 */
    Map table_bytes;
    Map iat;                    /* IAT slot address -> PEImport * */
} Image;

typedef struct {
    Image img;
    size_t md;                  /* capstone handle */
    Map insns, funcs, tables, call_tables, decode_cache, rejected, noreturn;
    char **log;
    size_t nlog, caplog;
} Analyzer;

void an_init(Analyzer *an, const char *name, PEFile *pe, const uint8_t *mem, uint32_t base);
void an_run(Analyzer *an, const uint32_t *extra, size_t nextra, const uint32_t *noreturn, size_t nnoreturn);
void an_log(Analyzer *an, const char *fmt, ...) FMT_PRINTF(2, 3);
bool is_jcc(const char *mn);
bool is_loop(const char *mn);
bool img_is_code(const Image *img, uint32_t a);
bool img_u32(const Image *img, uint32_t a, uint32_t *v);
/* call [IAT slot] of an import that never returns (ExitProcess, _exit, ...) */
bool an_call_noreturn(const Analyzer *an, const Insn *ins);
/* the import behind a [disp] memory operand that is an IAT slot, or NULL */
const PEImport *an_iat_import(const Analyzer *an, const Insn *ins);

/* codegen.c */
typedef struct Body Body;

typedef struct {
    Analyzer *an;
    Map *insns;
    Map entries;
    uint32_t *sorted_entries;
    size_t nentries;
    Map noreturn;
    Map *tables;
    Map bodies;
    /* patch hooks from the config: instruction address -> U32Vec of the
     * addresses a hook may continue at; hooks_done: emitted */
    Map hooks, hooks_done;
} Program;

void prog_init(Program *p, Analyzer *an, const uint32_t *noreturn, size_t nnoreturn);
void prog_solve(Program *p, bool quiet);
/* the C of one function; arena strings */
char *prog_generate(Program *p, uint32_t entry, int *unimpl);

/* recomp.c: the modules config/modules.json lists, from game_dir into out_dir */
void recomp_run(const char *game_dir, const char *out_dir, const char *config_dir);

#endif
