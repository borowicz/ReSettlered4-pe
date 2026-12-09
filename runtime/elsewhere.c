/* The game installed by another launcher, offered at the first start
 * (docs/launcher.md): Heroic lists its GOG games in
 * <its data folder>/gog_store/installed.json ("installed": [{"install_path"}]),
 * Lutris each game in games/<slug>.yml under its config or data folder, a Wine
 * game with "exe:" and "prefix:" (both read from their sources, 2026-12-08). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../recomp/recomp.h"
#include "launcher.h"

static bool has_game(const char *dir)
{
    char *exe_dir = find_file(dir, "Exe");
    char *exe = exe_dir ? find_file(exe_dir, "S4_Main.exe") : NULL;
    bool ok = exe != NULL;
    free(exe);
    free(exe_dir);
    return ok;
}

/* dir, or the folder above it, when it holds the game */
static bool take(const char *dir, char *out, size_t n)
{
    char up[2048];
    snprintf(up, sizeof up, "%s", dir);
    for (int i = 0; i < 2; i++) {
        if (up[0] && has_game(up)) {
            snprintf(out, n, "%s", up);
            return true;
        }
        char *slash = strrchr(up, '/');
#ifdef _WIN32
        char *back = strrchr(up, '\\');
        if (back > slash)
            slash = back;
#endif
        if (!slash)
            break;
        *slash = 0;
    }
    return false;
}

static bool from_heroic(const char *installed, char *out, size_t n)
{
    uint8_t *text;
    size_t size;
    if (!read_file(installed, &text, &size))
        return false;
    char err[200];
    Json *j = json_parse_n((const char *)text, size, err, sizeof err);
    free(text);
    const Json *list = j ? json_get(j, "installed") : NULL;
    bool found = false;
    for (size_t i = 0; list && list->type == J_ARR && i < list->n && !found; i++) {
        const Json *p = json_get(list->items[i], "install_path");
        found = p && p->type == J_STR && take(p->str, out, n);
    }
    if (j)
        json_free(j);
    return found;
}

/* the value of "key:" on a line of a Lutris game's YAML, without quotes */
static bool yaml_value(const char *line, const char *key, char *out, size_t n)
{
    while (*line == ' ')
        line++;
    size_t k = strlen(key);
    if (strncmp(line, key, k) || line[k] != ':')
        return false;
    line += k + 1;
    while (*line == ' ')
        line++;
    size_t len = strcspn(line, "\r\n");
    if (len >= 2 && (line[0] == '\'' || line[0] == '"') && line[len - 1] == line[0])
        line++, len -= 2;
    snprintf(out, n, "%.*s", (int)len, line);
    return len > 0;
}

static bool from_lutris(const char *games, char *out, size_t n)
{
    int count = 0;
    char **names = SDL_GlobDirectory(games, "*.yml", 0, &count);
    bool found = false;
    for (int i = 0; names && i < count && !found; i++) {
        char path[2048], exe[1024] = "", prefix[1024] = "", line[2048];
        snprintf(path, sizeof path, "%s/%s", games, names[i]);
        FILE *f = fopen(path, "r");
        while (f && fgets(line, sizeof line, f))
            if (!yaml_value(line, "exe", exe, sizeof exe))
                yaml_value(line, "prefix", prefix, sizeof prefix);
        if (f)
            fclose(f);
        if (!exe[0])
            continue;
        /* Lutris takes a relative exe from the game's folder, which for a Wine game is mostly the prefix */
        if (exe[0] == '/')
            snprintf(path, sizeof path, "%s", exe);
        else
            snprintf(path, sizeof path, "%s/%s", prefix, exe);
        char *slash = strrchr(path, '/');
        if (slash && (exe[0] == '/' || prefix[0])) {
            *slash = 0;
            found = take(path, out, n);
        }
    }
    SDL_free(names);
    return found;
}

#if !defined _WIN32 && !defined __APPLE__
/* $var, else home/fallback, as the XDG base directory specification says */
static void xdg_dir(char *out, size_t n, const char *var, const char *home, const char *fallback)
{
    const char *v = SDL_getenv(var);
    if (v && v[0])
        snprintf(out, n, "%s", v);
    else if (home)
        snprintf(out, n, "%s/%s", home, fallback);
    else
        out[0] = 0;
}
#endif

bool elsewhere_find_game(char *path, size_t n, const char **found_in)
{
    char heroic[2][2048] = {"", ""}, lutris[2][2048] = {"", ""};
#ifdef _WIN32
    const char *appdata = SDL_getenv("APPDATA");
    if (appdata)
        snprintf(heroic[0], sizeof heroic[0], "%s/heroic/gog_store/installed.json", appdata);
#elif defined __APPLE__
    const char *home = SDL_getenv("HOME");
    if (home)
        snprintf(heroic[0], sizeof heroic[0], "%s/Library/Application Support/heroic/gog_store/installed.json", home);
#else
    const char *home = SDL_getenv("HOME");
    char config[1024], data[1024];
    xdg_dir(config, sizeof config, "XDG_CONFIG_HOME", home, ".config");
    xdg_dir(data, sizeof data, "XDG_DATA_HOME", home, ".local/share");
    if (config[0]) {
        snprintf(heroic[0], sizeof heroic[0], "%s/heroic/gog_store/installed.json", config);
        snprintf(lutris[0], sizeof lutris[0], "%s/lutris/games", config);
    }
    if (home)
        snprintf(heroic[1], sizeof heroic[1],
                 "%s/.var/app/com.heroicgameslauncher.hgl/config/heroic/gog_store/installed.json", home);
    if (data[0])
        snprintf(lutris[1], sizeof lutris[1], "%s/lutris/games", data);
#endif
    for (int i = 0; i < 2; i++)
        if (heroic[i][0] && from_heroic(heroic[i], path, n)) {
            *found_in = "Heroic";
            return true;
        }
    for (int i = 0; i < 2; i++)
        if (lutris[i][0] && from_lutris(lutris[i], path, n)) {
            *found_in = "Lutris";
            return true;
        }
    return false;
}
