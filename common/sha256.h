/* SHA-256, shared by the recompiler and runtime. */
#ifndef S4R_SHA256_H
#define S4R_SHA256_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t state[8];
    uint64_t total_bytes;
    uint8_t buffer[64];
    size_t buffered;
} Sha256Context;

void sha256_init(Sha256Context *ctx);
void sha256_update(Sha256Context *ctx, const uint8_t *data, size_t n);
void sha256_final(Sha256Context *ctx, char out[65]);
bool sha256_parse_hex(const char *text, char out[65]);
void sha256_hex(const uint8_t *data, size_t n, char out[65]);
bool sha256_file(const char *path, char out[65], uint64_t *size);

#endif
