/* The program's revision (build/version.h from git), shown by the launcher and named in
 * gen/source.txt, so a new program translates the game again. */
#include <stdio.h>

#include <SDL3/SDL.h>

#include "rt.h"
#include "version.h"

const char rt_revision[] = S4R_REVISION;
const char rt_version[] = S4R_SHOWN;
const long long rt_revision_time = S4R_REVISION_TIME;

#if defined(__x86_64__)
#define ARCH "x86_64"
#elif defined(__aarch64__)
#define ARCH "arm64"
#else
#define ARCH "x86"
#endif

const char *rt_build_line(void)
{
    static char line[96];
    if (!line[0])
        snprintf(line, sizeof line, "ReSettlered IV - %s %s - %s", SDL_GetPlatform(), ARCH, rt_version);
    return line;
}
