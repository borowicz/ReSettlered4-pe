/* Regression tests for the shared SHA-256 implementation. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../common/sha256.h"

static void check(bool ok, const char *message)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", message);
        exit(1);
    }
}

static void test_vectors(void)
{
    char digest[65];
    sha256_hex((const uint8_t *)"", 0, digest);
    check(!strcmp(digest, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"),
          "empty input vector");

    sha256_hex((const uint8_t *)"abc", 3, digest);
    check(!strcmp(digest, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"),
          "abc vector");

    const size_t size = 1000000;
    uint8_t *million = malloc(size);
    check(million != NULL, "allocate million-byte test vector");
    memset(million, 'a', size);
    sha256_hex(million, size, digest);
    check(!strcmp(digest, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"),
          "million-a vector");

    Sha256Context ctx;
    sha256_init(&ctx);
    for (size_t offset = 0; offset < size;) {
        size_t chunk = (offset % 37) + 1;
        if (chunk > size - offset)
            chunk = size - offset;
        sha256_update(&ctx, million + offset, chunk);
        offset += chunk;
    }
    sha256_final(&ctx, digest);
    check(!strcmp(digest, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"),
          "streaming updates across many block boundaries");
    free(million);
}

static void test_file_hash(void)
{
    char path[] = "/tmp/resettlered4-sha256.XXXXXX";
    int fd = mkstemp(path);
    check(fd >= 0, "create temporary hash fixture");
    FILE *file = fdopen(fd, "wb");
    check(file != NULL, "open temporary hash fixture");

    const size_t size = 150123;
    uint8_t *data = malloc(size);
    check(data != NULL, "allocate file fixture");
    for (size_t i = 0; i < size; i++)
        data[i] = (uint8_t)((i * 37u + 11u) & 0xffu);

    check(fwrite(data, 1, size, file) == size, "write complete file fixture");
    check(fclose(file) == 0, "close file fixture");

    char expected[65], actual[65];
    sha256_hex(data, size, expected);
    uint64_t actual_size = 0;
    check(sha256_file(path, actual, &actual_size), "hash file incrementally");
    check(actual_size == size, "report exact file size");
    check(!strcmp(actual, expected), "file hash matches memory hash");

    check(unlink(path) == 0, "remove temporary hash fixture");
    free(data);
}

int main(void)
{
    test_vectors();
    test_file_hash();
    puts("PASS: SHA-256 tests");
    return 0;
}
