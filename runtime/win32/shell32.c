#include <SDL3/SDL.h>
#include <strings.h>

#include "rt.h"

bool shell_open_path(const char *path)
{
    char full[2048];
#ifdef _WIN32
    bool absolute = path[0] == '/' || path[0] == '\\' || (path[0] && path[1] == ':');
#else
    bool absolute = path[0] == '/';
#endif
    if (!absolute) {
        char *cwd = SDL_GetCurrentDirectory();
        if (!cwd)
            return false;
        int n = SDL_snprintf(full, sizeof full, "%s%s", cwd, path);
        SDL_free(cwd);
        if (n < 0 || (size_t)n >= sizeof full)
            return SDL_SetError("File path is too long");
        path = full;
    }

    char url[3 * sizeof full + 9] = "file://";
    size_t n = 7;
#ifdef _WIN32
    if ((path[0] == '\\' && path[1] == '\\') || (path[0] == '/' && path[1] == '/'))
        path += 2;
    else
        url[n++] = '/';
#endif
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
        unsigned char c = *p;
#ifdef _WIN32
        if (c == '\\')
            c = '/';
#endif
        if (n + 3 >= sizeof url)
            return SDL_SetError("File URL is too long");
        if (SDL_isalnum(c) || SDL_strchr("/:-._~", c)) {
            url[n++] = (char)c;
        } else {
            static const char hex[] = "0123456789ABCDEF";
            url[n++] = '%';
            url[n++] = hex[c >> 4];
            url[n++] = hex[c & 15];
        }
    }
    url[n] = 0;
    return SDL_OpenURL(url);
}

enum { SE_ERR_FNF = 2, SE_ERR_NOASSOC = 31, SHELL_OPENED = 33 };

static unsigned open_document(const char *file)
{
    char path[2048];
    SDL_PathInfo info;
    /* ShellExecute is limited to shipped documents; user-layer paths are not passed
     * to an external application by pathname. */
    if (!file || !*file || !vfs_lookup_game(file, path, sizeof path) || !SDL_GetPathInfo(path, &info))
        return SE_ERR_FNF;
    const char *ext = SDL_strrchr(path, '.');
    if (info.type != SDL_PATHTYPE_FILE || !ext ||
        (strcasecmp(ext, ".htm") && strcasecmp(ext, ".html") && strcasecmp(ext, ".pdf")))
        return SE_ERR_NOASSOC;
    if (opt.headless)
        return SE_ERR_NOASSOC;
    if (shell_open_path(path))
        return SHELL_OPENED;
    DEBUG("ShellExecuteA: %s", SDL_GetError());
    return SE_ERR_NOASSOC;
}

static void sh_ShellExecuteA(void)
{
    const char *verb = ARG(1) ? gstr(ARG(1)) : "";
    const char *file = ARG(2) ? gstr(ARG(2)) : NULL;
    unsigned result = SE_ERR_NOASSOC;
    if ((!*verb || !strcasecmp(verb, "open")) && !ARG(3) && !ARG(4))
        result = open_document(file);
    if (result == SE_ERR_FNF)
        win_set_last_error(2);      /* ERROR_FILE_NOT_FOUND */
    else if (result == SE_ERR_NOASSOC)
        win_set_last_error(1155);   /* ERROR_NO_ASSOCIATION */
    RET_STD(6, result);
}

const NativeExport shell32_exports[] = {
    {"shell32", "ShellExecuteA", sh_ShellExecuteA},
    {0}
};
