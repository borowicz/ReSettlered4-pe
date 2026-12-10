/* GOG's offline installer of the game unpacked without running it, so a
 * player on Linux or macOS needs no Windows to install the copy
 * (docs/launcher.md; the format in docs/game-notes.md, GOG offline installer). */
#ifndef S4R_INNO_H
#define S4R_INNO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Called on the unpacking thread after each piece, with bytes written and in all. */
typedef void (*InnoProgress)(uint64_t done, uint64_t total);

/* Writes the game files of setup (the installer's .exe) below dest, each checked
 * against the MD5 the installer names. False with a message in err. */
bool inno_unpack(const char *setup, const char *dest, InnoProgress progress, char *err, size_t errlen);

#ifdef INNO_TESTING
bool inno_test_safe_path(const char *path);
#endif

#ifdef INNO_FUZZING
/* Parses an untrusted installer buffer without writing extracted files. */
bool inno_fuzz_parse_bytes(const uint8_t *bytes, size_t length);
#endif

#endif
