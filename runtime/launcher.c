/* The launcher window (docs/launcher.md). The game runs as a child process,
 * this program again with -g, --gen and --launched, and shares the log. */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "../recomp/recomp.h"
#include "host.h"
#include "inno.h"
#include "launcher.h"
#include "module.h"
#include "patchlist.h"
#include "rt.h"
#include "ui.h"
#include "update.h"

typedef enum {
    PAGE_WELCOME,               /* first start: no game folder yet */
    PAGE_TRANSLATE,
    PAGE_MAIN,
    PAGE_SETTINGS,
    PAGE_PATCHES,
    PAGE_TOOLS,
    PAGE_UPDATE,
    PAGE_GAME_MENU,             /* ReSettlered IV's menu in the game: settings and patches */
    PAGE_GAME_SETTINGS,         /* the settings that apply at once, in the game */
} Page;

static Page page;
static bool first_start;
static char data_dir[1100], game_path[2048], gen_path[1200];
static char unpack_path[1200];    /* where a GOG installer is unpacked to */
/* a copy another launcher installed, offered at the first start */
static char found_path[2048];
static const char *found_in;
static int saved_argc;
static char **saved_argv;
static char status[512];          /* what the last action did, under the buttons */

/* the window above the page when something went wrong, or a notice */
static struct {
    bool open, notice;
    char text[2400];
    char detail[1500];
} modal;

static bool update_asked;         /* Check for updates was pressed: say what came of it */

static bool language_open, game_language_open, projects_open, reload_pictures;

/* The game's languages the runtime can show, by the index of
 * Txt/S4_Texts.dat<n> (docs/game-notes.md, Language), each in its own name */
static const struct {
    int index;
    const char *name;
} game_languages[] = {
    {0, "English"}, {1, "Deutsch"},  {2, "Français"}, {3, "Español"}, {4, "Italiano"},
    {5, "Polski"},  {8, "Svenska"},  {9, "Dansk"},    {10, "Norsk"},  {11, "Magyar"},
    {13, "Čeština"}, {14, "Suomi"}, {16, "Русский"},
};
#define NGAME_LANGUAGES (sizeof game_languages / sizeof game_languages[0])

/* what the copy has, and its own choice from its Config/MiscData1.cfg */
static struct {
    bool have[NGAME_LANGUAGES];
    int installed;
} copy_languages;

static void scan_languages(void)
{
    memset(&copy_languages, 0, sizeof copy_languages);
    if (!game_path[0])
        return;
    char *lib = find_file(game_path, "game.lib"), *txt = find_file(game_path, "Txt");
    for (size_t i = 0; i < NGAME_LANGUAGES; i++) {
        char name[32];
        snprintf(name, sizeof name, "S4_Texts.dat%d", game_languages[i].index);
        char *loose = txt ? find_file(txt, name) : NULL;
        copy_languages.have[i] = loose || (lib && lib_has(lib, name));
        free(loose);
    }
    free(lib);
    free(txt);
    char *dir = find_file(game_path, "Config"), *cfg = dir ? find_file(dir, "MiscData1.cfg") : NULL;
    FILE *f = cfg ? fopen(cfg, "rb") : NULL;
    if (f) {
        char text[4096];
        text[fread(text, 1, sizeof text - 1, f)] = 0;
        fclose(f);
        const char *key = strstr(text, "Language"), *eq = key ? strchr(key, '=') : NULL;
        if (eq)
            copy_languages.installed = atoi(eq + 1);
    }
    free(dir);
    free(cfg);
}

static int game_language_now(void)
{
    int chosen = settings_get(SET_GAME_LANGUAGE, -1);
    return chosen >= 0 ? chosen : copy_languages.installed;
}

static const char *language_name(int index)
{
    static char other[16];
    for (size_t i = 0; i < NGAME_LANGUAGES; i++)
        if (game_languages[i].index == index)
            return game_languages[i].name;
    snprintf(other, sizeof other, "%d", index);
    return other;
}

/* The game's menu pictures (s4pics.c); without them the pages draw their own
 * look. The windows' scroll and bars are drawn (drawn.c) until the game's are known. */
#define MAIN_BUTTONS 6
#define MENU_PICTURES (MAIN_BUTTONS + 1) /* and the one of this project's page */
#define PROJECT_URL "https://github.com/fthomys/ReSettlered4"
static struct {
    bool ok;
    SDL_Texture *main, *sub, *button[MENU_PICTURES][2], *bar[2], *gem[2][2], *roll, *page, *rod;
} pics;

static void load_pictures(void);

#define SET_LANGUAGE "launcher_language"   /* a Language's code, unset: the system's */
#define SET_LOG "log"                      /* 0 normal, 1 detailed, 2 everything: -v once or twice */
#define SET_GAME_DIR "game_dir"
#define SET_UPDATES "update_channel"       /* update.h: 0 off, 1 stable, 2 nightly; unset: the package's */
/* the commit time, in minutes, of the build that started last; 0 for a build outside git */
#define SET_LAST_BUILD "last_build"

/* in the order the language window lists them */
static const Language *const languages[] = {&language_en, &language_de, &language_it};
#define NLANGUAGES ((int)(sizeof languages / sizeof languages[0]))

static const Language *language = &language_en;

const char *tr(Text t)
{
    return language->texts[t] ? language->texts[t] : language_en.texts[t];
}

static const Language *language_by_code(const char *code)
{
    for (int i = 0; i < NLANGUAGES; i++)
        if (!strcmp(code, languages[i]->code))
            return languages[i];
    return NULL;
}

/* the first of the system's preferred languages the window speaks */
static const Language *system_language(void)
{
    int n = 0;
    const Language *found = NULL;
    SDL_Locale **loc = SDL_GetPreferredLocales(&n);
    for (int i = 0; loc && i < n && !found; i++)
        if (loc[i]->language)
            found = language_by_code(loc[i]->language);
    SDL_free(loc);
    return found ? found : &language_en;
}

static void choose_language(void)
{
    const char *set = settings_get_str(SET_LANGUAGE);
    const Language *chosen = NULL;
    if (set) {
        chosen = language_by_code(set);
        /* settings written before the codes: 0 English, 1 German */
        if (!chosen && !strcmp(set, "0"))
            chosen = &language_en;
        if (!chosen && !strcmp(set, "1"))
            chosen = &language_de;
    }
    language = chosen ? chosen : system_language();
}

static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(status, sizeof status, fmt, ap);
    va_end(ap);
}

static void show_error(const char *text, const char *detail)
{
    modal.open = true;
    modal.notice = false;
    snprintf(modal.text, sizeof modal.text, "%s", text);
    snprintf(modal.detail, sizeof modal.detail, "%s", detail ? detail : "");
    rt_log("launcher: %s %s", text, detail ? detail : "");
}

/* the update channel the player chose, or the package's own */
static int update_channel(void)
{
    int ch = settings_get(SET_UPDATES, update_default_channel());
    return ch < UPDATE_OFF || ch > UPDATE_NIGHTLY ? update_default_channel() : ch;
}

static void build_date(long long minutes, char *out, size_t n)
{
    SDL_DateTime d;
    if (!SDL_TimeToDateTime((SDL_Time)minutes * 60 * SDL_NS_PER_SECOND, &d, true)) {
        snprintf(out, n, "?");
        return;
    }
    char sep = language->date_separator;
    if (sep)
        snprintf(out, n, "%02d%c%02d%c%04d %02d:%02d", d.day, sep, d.month, sep, d.year, d.hour, d.minute);
    else
        snprintf(out, n, "%04d-%02d-%02d %02d:%02d", d.year, d.month, d.day, d.hour, d.minute);
}

/* A build older than the one that ran last (an update channel switched back, an older
 * release installed) says so once: the data folder still holds what the newer left */
static void check_downgrade(void)
{
    long long now = rt_revision_time / 60, last = settings_get(SET_LAST_BUILD, 0);
    if (now <= 0 || now == last)
        return;
    settings_set(SET_LAST_BUILD, (int)now);
    if (now >= last)
        return;
    char was[32], is[32];
    build_date(last, was, sizeof was);
    build_date(now, is, sizeof is);
    rt_log("launcher: this build (%s) is older than the one that ran last (%s)", is, was);
    modal.open = true;
    modal.notice = true;
    snprintf(modal.text, sizeof modal.text, tr(T_DOWNGRADE_TEXT), was, is);
    modal.detail[0] = 0;
}

static void open_path(const char *path)
{
    if (!shell_open_path(path))
        show_error(tr(T_ERROR), SDL_GetError());
}

bool launcher_is_game_folder(const char *dir)
{
    char *exe_dir = find_file(dir, "Exe");
    char *exe = exe_dir ? find_file(exe_dir, "S4_Main.exe") : NULL;
    SDL_PathInfo info;
    bool ok = exe && SDL_GetPathInfo(exe, &info) && info.type == SDL_PATHTYPE_FILE;
    free(exe);
    free(exe_dir);
    return ok;
}

static struct {
    SDL_Thread *thread;
    SDL_AtomicInt finished, compiling, unpacking, unpacked_mb, unpack_mb;
    bool ok, play_after, translate, hot_failed;
    bool unpack, unpacked;      /* the installer in setup first, into unpack_path */
    Page back;
    char err[1400];
    char setup[2048];
} work;

/* which step the translate page shows (0 unpacking, 1 translating, 2 optimizing) and since when */
static int step_shown = -1;
static uint64_t step_since;

static void unpack_progress(uint64_t done, uint64_t total)
{
    SDL_SetAtomicInt(&work.unpacked_mb, (int)(done >> 20));
    SDL_SetAtomicInt(&work.unpack_mb, (int)(total >> 20));
}

/* unpacks a GOG installer, translates, then lets the shipped gcc build the hot module (module.h) */
static int SDLCALL worker(void *data)
{
    (void)data;
    const char *game = game_path;
    if (work.unpack) {
        SDL_SetAtomicInt(&work.unpacking, 1);
        work.unpacked = inno_unpack(work.setup, unpack_path, unpack_progress, work.err, sizeof work.err);
        SDL_SetAtomicInt(&work.unpacking, 0);
        game = unpack_path;
    }
    work.ok = (!work.unpack || work.unpacked) &&
              (!work.translate || module_translate(game, gen_path, work.err, sizeof work.err));
    if (work.ok && module_hot_wanted(gen_path)) {
        SDL_SetAtomicInt(&work.compiling, 1);
        work.hot_failed = !module_build_hot(gen_path, work.err, sizeof work.err);
    }
    SDL_SetAtomicInt(&work.finished, 1);
    return 0;
}

static void start_game(void);

/* retranslate false: only the hot module is missing */
static void start_work(bool retranslate, bool play_after, Page back)
{
    work.play_after = play_after;
    work.back = back;
    work.err[0] = 0;
    work.translate = retranslate;
    work.hot_failed = false;
    work.unpacked = false;
    SDL_SetAtomicInt(&work.compiling, 0);
    step_shown = -1;
    SDL_SetAtomicInt(&work.unpacked_mb, 0);
    SDL_SetAtomicInt(&work.unpack_mb, 0);
    page = PAGE_TRANSLATE;
    SDL_SetAtomicInt(&work.finished, 0);
    work.thread = SDL_CreateThread(worker, "translate", NULL);
    if (!work.thread)
        fatal("cannot start a thread: %s", SDL_GetError());
}

static void translate(bool play_after, Page back)
{
    start_work(true, play_after, back);
}

/* the game from GOG's offline installer into the data folder, then translated */
static void unpack_installer(const char *setup)
{
    snprintf(work.setup, sizeof work.setup, "%s", setup);
    rt_log("launcher: unpacking %s into %s", setup, unpack_path);
    work.unpack = true;
    start_work(true, false, PAGE_MAIN);
}

/* a new folder needs its own translation: now, not at Play */
static void use_game_folder(const char *path)
{
    snprintf(game_path, sizeof game_path, "%s", path);
    settings_set_str(SET_GAME_DIR, game_path);
    rt_log("launcher: game folder %s", game_path);
    load_pictures();
}

static void poll_work(void)
{
    if (!work.thread || !SDL_GetAtomicInt(&work.finished))
        return;
    SDL_WaitThread(work.thread, NULL);
    work.thread = NULL;
    page = work.back;
    bool unpack = work.unpack;
    work.unpack = false;        /* start_work's other callers translate the game folder as it is */
    if (unpack && work.unpacked) {
        rt_log("launcher: unpacked the installer");
        use_game_folder(unpack_path);
    } else if (unpack) {
        if (first_start)
            page = PAGE_WELCOME;
        show_error(tr(T_UNPACK_FAILED), work.err);
        return;
    }
    if (!work.ok) {
        show_error(tr(T_TRANSLATE_FAILED), work.err);
        return;
    }
    first_start = false;
    /* without the hot module the game runs as well, on TinyCC's code */
    if (work.hot_failed)
        show_error(tr(T_HOT_FAILED), work.err);
    if (work.play_after)
        start_game();
    else if (work.back == PAGE_TOOLS)
        say("%s", tr(T_TRANSLATED));
}

static struct {
    SDL_Mutex *lock;
    bool open, answered, chosen;
    bool installer;             /* a file, GOG's installer, not a folder */
    char path[2048];
} dialog;

static char script_answer[2048];
static bool answer_pending;

/* may come on another thread */
static void SDLCALL dialog_answer(void *data, const char *const *files, int filter)
{
    (void)data;
    (void)filter;
    SDL_LockMutex(dialog.lock);
    if (files && files[0]) {
        snprintf(dialog.path, sizeof dialog.path, "%s", files[0]);
        dialog.chosen = true;
    } else if (!files) {
        rt_log("launcher: the dialog failed: %s", SDL_GetError());
    }
    dialog.answered = true;
    SDL_UnlockMutex(dialog.lock);
}

static void open_dialog(bool installer)
{
    SDL_LockMutex(dialog.lock);
    dialog.open = true;
    dialog.installer = installer;
    dialog.answered = dialog.chosen = false;
    if (answer_pending) {
        snprintf(dialog.path, sizeof dialog.path, "%s", script_answer);
        dialog.answered = dialog.chosen = true;
        answer_pending = false;
    }
    bool answered = dialog.answered;
    SDL_UnlockMutex(dialog.lock);
    if (answered)
        return;
    if (installer) {
        /* SDL keeps the filters until it answers */
        static SDL_DialogFileFilter filter;
        filter = (SDL_DialogFileFilter){tr(T_INSTALLER_FILES), "exe"};
        SDL_ShowOpenFileDialog(dialog_answer, NULL, ui_window(), &filter, 1, SDL_GetUserFolder(SDL_FOLDER_DOWNLOADS),
                               false);
    } else {
        SDL_ShowOpenFolderDialog(dialog_answer, NULL, ui_window(), game_path[0] ? game_path : NULL, false);
    }
}

static void poll_dialog(void)
{
    SDL_LockMutex(dialog.lock);
    bool done = dialog.open && dialog.answered, chosen = dialog.chosen, installer = dialog.installer;
    char path[2048];
    snprintf(path, sizeof path, "%s", dialog.path);
    if (done)
        dialog.open = false;
    SDL_UnlockMutex(dialog.lock);
    if (!done || !chosen)
        return;
    status[0] = 0;
    if (installer) {
        unpack_installer(path);
        return;
    }
    if (!launcher_is_game_folder(path)) {
        char text[2300];
        snprintf(text, sizeof text, tr(T_NO_GAME), path);
        show_error(text, NULL);
        return;
    }
    use_game_folder(path);
    translate(false, PAGE_MAIN);
}

/* --script FILE: "SECONDS click X Y", "key NAME", "choose PATH" (answers the
 * next folder or file dialog), "shot FILE.bmp" or "quit", a step per line. */

typedef struct {
    double t;
    char action[16];
    char arg[1024];
} Step;
static Step steps[128];
static int nsteps, next_step;
static uint64_t script_start;

static void load_script(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        fatal("cannot open the script %s", path);
    char line[1100];
    while (fgets(line, sizeof line, f) && nsteps < (int)(sizeof steps / sizeof steps[0])) {
        Step *st = &steps[nsteps];
        int used = 0;
        if (line[0] == '#' || sscanf(line, "%lf %15s %n", &st->t, st->action, &used) < 2)
            continue;
        snprintf(st->arg, sizeof st->arg, "%s", line + used);
        st->arg[strcspn(st->arg, "\r\n")] = 0;
        nsteps++;
    }
    fclose(f);
    script_start = host_time_us();
}

/* false once the script says quit */
static bool run_script(void)
{
    double t = (host_time_us() - script_start) / 1e6;
    while (next_step < nsteps && steps[next_step].t <= t) {
        Step *st = &steps[next_step++];
        float x, y;
        if (!strcmp(st->action, "click") && sscanf(st->arg, "%f %f", &x, &y) == 2) {
            ui_click(x, y);
        } else if (!strcmp(st->action, "key")) {
            ui_press(SDL_GetKeyFromName(st->arg));
        } else if (!strcmp(st->action, "choose")) {
            snprintf(script_answer, sizeof script_answer, "%s", st->arg);
            answer_pending = true;
        } else if (!strcmp(st->action, "shot")) {
            ui_shot(st->arg);
        } else if (!strcmp(st->action, "quit")) {
            return false;
        }
    }
    return true;
}

static struct {
    SDL_Process *proc;
    SDL_IOStream *out;
    char line[1024];
    size_t len;
    char fatal_msg[1024];       /* the runtime's fatal error */
} child;

static void game_line(const char *s)
{
    if (!strncmp(s, "[fatal] ", 8) && !child.fatal_msg[0])
        snprintf(child.fatal_msg, sizeof child.fatal_msg, "%.1000s", s + 8);
}

static void read_game(void)
{
    char buf[4096];
    size_t n;
    while (child.out && (n = SDL_ReadIO(child.out, buf, sizeof buf)) > 0) {
        for (size_t i = 0; i < n; i++) {
            if (buf[i] == '\n' || buf[i] == '\r') {
                child.line[child.len] = 0;
                game_line(child.line);
                child.len = 0;
            } else if (child.len + 1 < sizeof child.line) {
                child.line[child.len++] = buf[i];
            }
        }
    }
}

static void start_game(void)
{
    /* the window's own options go along but its test script */
    const char *args[96];
    int n = 0;
    for (int i = 0; i < saved_argc && n < 84; i++) {
        if (!strcmp(saved_argv[i], "--script")) {
            i++;
            continue;
        }
        args[n++] = saved_argv[i];
    }
    args[n++] = "-g";
    args[n++] = game_path;
    args[n++] = "--gen";
    args[n++] = gen_path;
    args[n++] = "--launched";
    int log = settings_get(SET_LOG, 0);
    for (int k = 0; k < log && k < 2; k++)
        args[n++] = "-v";
    args[n] = NULL;
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, (void *)args);
    SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
    child.proc = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!child.proc) {
        char text[256];
        snprintf(text, sizeof text, tr(T_GAME_CRASHED), -1);
        show_error(text, SDL_GetError());
        return;
    }
    rt_log("launcher: started the game");
    child.out = SDL_GetProcessOutput(child.proc);
    child.len = 0;
    child.fatal_msg[0] = 0;
    status[0] = 0;
    SDL_HideWindow(ui_window());
}

static void poll_game(void)
{
    if (!child.proc)
        return;
    read_game();
    int code = -1;
    if (!SDL_WaitProcess(child.proc, false, &code))
        return;
    read_game();
    if (child.len) {
        child.line[child.len] = 0;
        game_line(child.line);
        child.len = 0;
    }
    SDL_DestroyProcess(child.proc);
    child.proc = NULL;
    child.out = NULL;
    rt_log("launcher: the game ended with code %d", code);
    if (code == RT_EXIT_RESTART && !child.fatal_msg[0]) {
        start_game();
        return;
    }
    SDL_ShowWindow(ui_window());
    SDL_RaiseWindow(ui_window());
    if (child.fatal_msg[0]) {
        show_error(tr(T_GAME_FAILED), child.fatal_msg);
    } else if (code != 0) {
        char text[256];
        snprintf(text, sizeof text, tr(T_GAME_CRASHED), code);
        show_error(text, tr(T_SEE_LOG));
    }
}

static void play(void)
{
    if (!module_translated(game_path, gen_path))
        translate(true, PAGE_MAIN);
    else if (module_hot_wanted(gen_path))
        start_work(false, true, PAGE_MAIN);
    else
        start_game();
}

static void free_pictures(void)
{
    SDL_Texture **all[] = {&pics.main, &pics.sub, &pics.bar[0], &pics.bar[1], &pics.roll, &pics.page, &pics.rod};
    for (size_t i = 0; i < sizeof all / sizeof *all; i++)
        if (*all[i])
            SDL_DestroyTexture(*all[i]);
    for (int i = 0; i < 2; i++)
        for (int k = 0; k < 2; k++)
            if (pics.gem[i][k])
                SDL_DestroyTexture(pics.gem[i][k]);
    for (int i = 0; i < MENU_PICTURES; i++)
        for (int k = 0; k < 2; k++)
            if (pics.button[i][k])
                SDL_DestroyTexture(pics.button[i][k]);
    memset(&pics, 0, sizeof pics);
}

static bool layer(Picture *base, int index, int x, int y)
{
    Picture p;
    if (!picture_load(index, &p))
        return false;
    picture_draw(base, &p, x, y);
    picture_free(&p);
    return true;
}

static SDL_Texture *picture_texture(int index)
{
    Picture p;
    if (!picture_load(index, &p))
        return NULL;
    SDL_Texture *t = ui_texture(p.argb, p.w, p.h);
    picture_free(&p);
    return t;
}

/* Picture numbers and positions as measured on the game's own menus
 * (docs/game-notes.md, Menu pictures). */
static void load_game_pictures(void)
{
    free_pictures();
    if (!game_path[0] || !pictures_open(game_path))
        return;
    static const struct {
        int index, x, y;
    } decor[] = {{185, 769, 18}, {187, 607, 0}, {188, 0, 524}, {189, 0, 470}, {190, 10, 19}, {191, 729, 212}};
    Picture main_pic = {0}, sub_pic = {0};
    bool ok = picture_load(53, &main_pic) && picture_load(53, &sub_pic) && main_pic.w == UI_W && main_pic.h == UI_H &&
              layer(&main_pic, 44, 0, 0) && layer(&main_pic, game_language_now() == 1 ? 130 : 131, 553, 43) && layer(&sub_pic, 42, 0, 0) &&
              layer(&sub_pic, 184, 213, 4) && layer(&sub_pic, 184, 554, 4) && layer(&sub_pic, 192, 735, 486) &&
              layer(&sub_pic, 193, 711, 579);
    for (size_t i = 0; ok && i < sizeof decor / sizeof *decor; i++)
        ok = layer(&main_pic, decor[i].index, decor[i].x, decor[i].y) &&
             layer(&sub_pic, decor[i].index, decor[i].x, decor[i].y);
    if (ok) {
        pics.main = ui_texture(main_pic.argb, main_pic.w, main_pic.h);
        pics.sub = ui_texture(sub_pic.argb, sub_pic.w, sub_pic.h);
    }
    picture_free(&main_pic);
    picture_free(&sub_pic);
    /* the main menu's buttons, each with its pressed picture after it */
    static const int buttons[MENU_PICTURES] = {194, 196, 198, 200, 202, 208, 204};
    for (int i = 0; i < MENU_PICTURES; i++)
        for (int k = 0; k < 2; k++)
            ok = ok && (pics.button[i][k] = picture_texture(buttons[i] + k));
    /* the wooden bars of the game's other pages */
    ok = ok && (pics.bar[0] = picture_texture(151)) && (pics.bar[1] = picture_texture(152));
    /* the gems of the pages' bar, back and on, each with its pressed picture after it */
    for (int i = 0; i < 2; i++)
        for (int k = 0; k < 2; k++)
            ok = ok && (pics.gem[i][k] = picture_texture(65 + 2 * i + k));
    /* the windows' scroll: roll (214, cut above its rock), sheet (216), rod (215) */
    Picture roll;
    if (ok && picture_load(214, &roll)) {
        pics.roll = ui_texture(roll.argb, roll.w, roll.h < 60 ? roll.h : 60);
        picture_free(&roll);
    }
    ok = ok && pics.roll && (pics.page = picture_texture(216)) && (pics.rod = picture_texture(215));
    pictures_close();
    pics.ok = ok && pics.main && pics.sub;
    if (!pics.ok) {
        rt_log("launcher: the game's menu pictures are not complete, drawing my own");
        free_pictures();
    }
}

static SDL_Texture *drawn_texture(bool (*draw)(Picture *))
{
    Picture p = {0};
    SDL_Texture *t = draw(&p) ? ui_texture(p.argb, p.w, p.h) : NULL;
    picture_free(&p);
    return t;
}

static bool bar_up(Picture *p) { return drawn_bar(p, false); }
static bool bar_down(Picture *p) { return drawn_bar(p, true); }

static void load_pictures(void)
{
    scan_languages();
    load_game_pictures();
    if (pics.ok)
        return;
    pics.roll = drawn_texture(drawn_roll);
    pics.page = drawn_texture(drawn_sheet);
    pics.rod = drawn_texture(drawn_rod);
    pics.bar[0] = drawn_texture(bar_up);
    pics.bar[1] = drawn_texture(bar_down);
}

static bool busy(void)
{
    return work.thread || dialog.open;
}

static void show_status(float x, float y, float w)
{
    if (status[0])
        ui_paragraph(FONT_BODY, x, y, w, UI_GOLD, status);
}

static void version_line(float x, float y)
{
    char v[200];
    snprintf(v, sizeof v, "ReSettlered IV %s - %s", rt_revision, SDL_GetPlatform());
    ui_gold(FONT_SMALL, x, y, v);
}

/* h design pixels of the game's parchment between roll and rod; returns the
 * top of the writing and sets scroll_bottom to the rod */
#define SCROLL_X 160.f
#define SCROLL_W 480.f
/* from the scroll's top to its writing, and from the buttons to its foot */
#define SCROLL_ROOM (72.f + 22.f)
static float scroll_bottom;

static float scroll_at(float y0, float h)
{
    /* the sheet's iron hanger ends at row 102 */
    h = SDL_min(h, 350.f);
    ui_image_part(pics.page, 0, 106, 586, h, 107, y0 + 52, 586, h);
    ui_image(pics.roll, 77, y0, 646, 60);
    ui_image(pics.rod, 83, y0 + 52 + h - 28, 634, 74);
    scroll_bottom = y0 + 52 + h - 28;
    return y0 + 72;
}

static float scroll(float h)
{
    return scroll_at(roundf((UI_H - (52 + SDL_min(h, 350.f) + 46)) / 2), h);
}

static float scroll_title(float y, const char *t)
{
    ui_text(FONT_PAGE, (UI_W - ui_text_width(FONT_PAGE, t)) / 2, y, UI_INK, t);
    return y + ui_line_height(FONT_PAGE) + 10;
}

static void language_window(void)
{
    ui_dim();
    ui_block(false);
    ui_ink(true);
    const float step = 40;
    float h = SCROLL_ROOM + ui_line_height(FONT_PAGE) + 10 + step * NLANGUAGES + 20;
    float y = scroll_title(scroll(h), tr(T_LANGUAGE_TITLE));
    ui_ink(false);
    for (int i = 0; i < NLANGUAGES; i++, y += step) {
        char label[64];
        snprintf(label, sizeof label, languages[i] == language ? "> %s <" : "%s", languages[i]->name);
        if (ui_picture_button((UI_W - 260) / 2, y, 260, 30, pics.bar[0], pics.bar[1], label)) {
            settings_set_str(SET_LANGUAGE, languages[i]->code);
            choose_language();
            language_open = false;
        }
    }
    if (ui_picture_button((UI_W - 260) / 2, scroll_bottom - 46, 260, 30, pics.bar[0], pics.bar[1], tr(T_BACK)) ||
        ui_key(SDLK_ESCAPE))
        language_open = false;
}

static void pick_game_language(int index)
{
    settings_set(SET_GAME_LANGUAGE, index);
    game_language_open = false;
    /* the main menu's logo is the language's; textures are not freed mid-frame */
    reload_pictures = true;
}

/* As installed across the top, the copy's languages in three columns below */
static void game_language_window(void)
{
    ui_dim();
    ui_block(false);
    int chosen = settings_get(SET_GAME_LANGUAGE, -1), n = 0;
    for (size_t i = 0; i < NGAME_LANGUAGES; i++)
        n += copy_languages.have[i];
    const float step = 34, bh = 28, cw = 150, gap = 15;
    float h = SCROLL_ROOM + ui_line_height(FONT_PAGE) + 10 + step * (1 + (n + 2) / 3) + 20;
    ui_ink(true);
    float y = scroll_title(scroll(h), tr(T_GAME_LANGUAGE_TITLE));
    ui_ink(false);
    char name[96], label[112];
    snprintf(name, sizeof name, tr(T_AS_INSTALLED), language_name(copy_languages.installed));
    snprintf(label, sizeof label, chosen < 0 ? "> %s <" : "%s", name);
    if (ui_picture_button((UI_W - 2 * cw - gap) / 2, y, 2 * cw + gap, bh, pics.bar[0], pics.bar[1], label))
        pick_game_language(-1);
    y += step;
    int k = 0;
    for (size_t i = 0; i < NGAME_LANGUAGES; i++) {
        if (!copy_languages.have[i])
            continue;
        snprintf(label, sizeof label, game_languages[i].index == chosen ? "> %s <" : "%s", game_languages[i].name);
        if (ui_picture_button(SCROLL_X + (float)(k % 3) * (cw + gap), y + (float)(k / 3) * step, cw, bh, pics.bar[0],
                              pics.bar[1], label))
            pick_game_language(game_languages[i].index);
        k++;
    }
    if (ui_picture_button((UI_W - 260) / 2, scroll_bottom - 46, 260, 30, pics.bar[0], pics.bar[1], tr(T_BACK)) ||
        ui_key(SDLK_ESCAPE))
        game_language_open = false;
}

/* The other games recompiled the way this one is, as in ReSettlered II's window of
 * the same name. A project joins the list here. */
static const struct {
    const char *name;
    Text about;
    const char *url;
} projects[] = {
    {"ReSettlered II", T_PROJECT_S2, "https://github.com/fthomys/ReSettlered2"},
};

/* each project's name and button share a row, its text below */
static void projects_window(void)
{
    ui_dim();
    ui_block(false);
    const int n = (int)(sizeof projects / sizeof projects[0]);
    const float bh = 30, bw = 220, gap = 16;
    float h = SCROLL_ROOM + ui_line_height(FONT_PAGE) + 10 + 20;
    for (int i = 0; i < n; i++)
        h += (i ? gap : 0) + bh + 6 + ui_paragraph_height(FONT_BODY, SCROLL_W, tr(projects[i].about));
    ui_ink(true);
    float y = scroll_title(scroll(h), tr(T_PROJECTS_TITLE));
    for (int i = 0; i < n; i++) {
        ui_text(FONT_BUTTON, SCROLL_X, y + (bh - ui_line_height(FONT_BUTTON)) / 2, UI_INK, projects[i].name);
        if (ui_picture_button(SCROLL_X + SCROLL_W - bw, y, bw, bh, pics.bar[0], pics.bar[1], tr(T_PROJECT_OPEN)) &&
            !SDL_OpenURL(projects[i].url))
            show_error(tr(T_ERROR), SDL_GetError());
        y += bh + 6;
        y += ui_paragraph(FONT_BODY, SCROLL_X, y, SCROLL_W, UI_INK, tr(projects[i].about)) + gap;
    }
    ui_ink(false);
    if (ui_picture_button((UI_W - 260) / 2, scroll_bottom - 46, 260, 30, pics.bar[0], pics.bar[1], tr(T_BACK)) ||
        ui_key(SDLK_ESCAPE))
        projects_open = false;
}

static void header(void)
{
    ui_logo(46, 22, 104);
    ui_title(160, 30, "ReSettlered IV");
    ui_text(FONT_BODY, 166, 88, UI_MUTED, tr(T_SUBTITLE));
    char label[64];
    snprintf(label, sizeof label, tr(T_SET_LANGUAGE), language->name);
    if (ui_picture_button(UI_W - 46 - 200, 40, 200, 30, pics.bar[0], pics.bar[1], label) && !busy())
        language_open = true;
}

/* the first start's scroll, centred below the header */
#define HEADER_H 118.f
static float first_top(float h)
{
    return roundf(HEADER_H + (UI_H - HEADER_H - (52 + SDL_min(h, 350.f) + 46)) / 2);
}

/* a window above the first start replaces its scroll rather than stacking on it */
static bool window_open(void)
{
    return modal.open || language_open || game_language_open || projects_open;
}

static void page_welcome(bool *quit)
{
    header();
    if (window_open())
        return;
    /* a copy another launcher installed takes the place of the folder paragraph, the sheet holds no more */
    char found[2400] = "";
    if (found_in)
        snprintf(found, sizeof found, tr(T_FOUND_GAME), found_in, found_path);
    const char *choice = found[0] ? found : tr(T_WELCOME_FOLDER);
    float gap = 10, h = SCROLL_ROOM + ui_line_height(FONT_PAGE) + 16 +
                        ui_paragraph_height(FONT_BODY, SCROLL_W, tr(T_WELCOME_TEXT)) + gap +
                        ui_paragraph_height(FONT_BODY, SCROLL_W, choice) + 30 + (found[0] ? 40 : 0);
    ui_ink(true);
    float y = scroll_title(scroll_at(first_top(h), h), tr(T_WELCOME_TITLE));
    y += 6 + ui_paragraph(FONT_BODY, SCROLL_X, y, SCROLL_W, UI_INK, tr(T_WELCOME_TEXT));
    ui_paragraph(FONT_BODY, SCROLL_X, y + gap, SCROLL_W, UI_INK, choice);
    ui_ink(false);
    bool b = busy();
    float by = scroll_bottom - 46;
    if (found[0] && (ui_picture_button(SCROLL_X + SCROLL_W - 260, by - 40, 260, 30, pics.bar[0], pics.bar[1],
                                       tr(T_USE_FOUND)) || ui_key(SDLK_RETURN)) && !b) {
        use_game_folder(found_path);
        translate(false, PAGE_MAIN);
    }
    if ((ui_picture_button(SCROLL_X, by, 110, 30, pics.bar[0], pics.bar[1], tr(T_QUIT)) || ui_key(SDLK_ESCAPE)) && !b)
        *quit = true;
    if ((ui_picture_button(SCROLL_X + 120, by, 175, 30, pics.bar[0], pics.bar[1], tr(T_CHOOSE_FOLDER)) ||
         (!found[0] && ui_key(SDLK_RETURN))) && !b)
        open_dialog(false);
    if (ui_picture_button(SCROLL_X + SCROLL_W - 175, by, 175, 30, pics.bar[0], pics.bar[1], tr(T_CHOOSE_INSTALLER)) &&
        !b)
        open_dialog(true);
}

/* the compiler the package brings for the hot module (module_tcc.c) */
#ifdef __APPLE__
#define HOT_COMPILER "Clang"
#else
#define HOT_COMPILER "GCC"
#endif

static void clock_text(char *out, size_t n, long long seconds)
{
    snprintf(out, n, "%lld:%02lld", seconds / 60, seconds % 60);
}

/* how long the step has taken and, from the share done, about how long it still takes */
static void time_line(char *out, size_t n, int step, float part)
{
    uint64_t now = host_time_us();
    if (step != step_shown)
        step_shown = step, step_since = now;
    long long spent = (long long)((now - step_since) / 1000000);
    char a[24], b[24];
    clock_text(a, sizeof a, spent);
    if (part > 0.05f && part < 1 && spent > 0) {
        clock_text(b, sizeof b, (long long)((double)spent * (1 - part) / part + 0.5));
        snprintf(out, n, tr(T_TIME_LEFT), a, b);
    } else {
        snprintf(out, n, tr(T_TIME_SPENT), a);
    }
}

static void page_translate(void)
{
    int total = 0, done = module_hot_progress(&total);
    int modules = 0, translated = module_translate_progress(&modules);
    bool unpacking = SDL_GetAtomicInt(&work.unpacking);
    bool compiling = !unpacking && SDL_GetAtomicInt(&work.compiling) && total > 0;
    char text[512];
    if (unpacking)
        snprintf(text, sizeof text, tr(T_UNPACK_TEXT), SDL_GetAtomicInt(&work.unpacked_mb),
                 SDL_GetAtomicInt(&work.unpack_mb));
    else if (compiling)
        snprintf(text, sizeof text, tr(T_HOT_TEXT), HOT_COMPILER, done, total);
    else
        snprintf(text, sizeof text, "%s", tr(T_TRANSLATE_TEXT));
    /* the scroll keeps its size from one step to the next where it can */
    float th = SDL_max(ui_paragraph_height(FONT_BODY, SCROLL_W, tr(T_TRANSLATE_TEXT)),
                       ui_paragraph_height(FONT_BODY, SCROLL_W, text));
    float h = SCROLL_ROOM + ui_line_height(FONT_PAGE) + 16 + th + 50 + ui_line_height(FONT_BODY) + 8, top;
    if (first_start) {
        header();
        if (window_open())
            return;
        top = scroll_at(first_top(h), h);
    } else {
        if (pics.ok)
            ui_image(pics.main, 0, 0, UI_W, UI_H);
        ui_dim();
        top = scroll(h);
    }
    ui_ink(true);
    float y = scroll_title(top, tr(unpacking ? T_UNPACK_TITLE : compiling ? T_HOT_TITLE : T_TRANSLATE_TITLE));
    y += 6 + ui_paragraph(FONT_BODY, SCROLL_X, y, SCROLL_W, UI_INK, text);
    ui_ink(false);
    int mb = SDL_GetAtomicInt(&work.unpack_mb);
    float part = unpacking && mb > 0 ? (float)SDL_GetAtomicInt(&work.unpacked_mb) / (float)mb
                 : compiling      ? (float)done / (float)total
                 : modules > 0    ? (float)translated / (float)modules
                                  : -1;
    ui_progress(SCROLL_X, y + 10, SCROLL_W, 24, part);
    char when[96];
    time_line(when, sizeof when, unpacking ? 0 : compiling ? 2 : 1, part);
    ui_ink(true);
    ui_paragraph(FONT_BODY, SCROLL_X, y + 42, SCROLL_W, UI_INK, when);
    ui_ink(false);
}

/* ---- updates (update.c) ---- */

static void poll_update(bool *quit)
{
    static UpdateState last = UPD_IDLE;
    UpdateState s = update_state();
    if (s == last)
        return;
    last = s;
    if (s == UPD_RESTART) {
        /* the installer or the new program takes over */
        *quit = true;
    } else if (s == UPD_FAILED && page == PAGE_UPDATE) {
        page = PAGE_MAIN;
        show_error(tr(T_UPDATE_FAILED), update_error());
    } else if (update_asked && (s == UPD_CURRENT || s == UPD_FAILED || s == UPD_AVAILABLE)) {
        update_asked = false;
        if (s == UPD_CURRENT)
            say("%s", tr(T_UPDATE_NONE));
        else if (s == UPD_FAILED)
            say("%s", tr(T_UPDATE_CHECK_FAILED));
        else
            say(tr(T_UPDATE_AVAILABLE), update_version());
    }
}

static void page_update(void)
{
    if (pics.ok)
        ui_image(pics.main, 0, 0, UI_W, UI_H);
    ui_dim();
    char text[400], amount[160] = "";
    snprintf(text, sizeof text, tr(T_UPDATE_TEXT), update_version());
    long long done, total;
    float part = -1;
    if (update_downloaded(&done, &total)) {
        /* the rate over the last half seconds, smoothed so the time left does not jump */
        static uint64_t since;
        static long long since_bytes;
        static double rate;
        uint64_t now = host_time_us();
        if (!since || done < since_bytes) {
            since = now, since_bytes = done, rate = 0;
        } else if (now - since >= 500000) {
            double r = (double)(done - since_bytes) / ((double)(now - since) / 1e6);
            rate = rate > 0 ? 0.7 * rate + 0.3 * r : r;
            since = now, since_bytes = done;
        }
        part = (float)done / (float)total;
        int n = snprintf(amount, sizeof amount, tr(T_UPDATE_AMOUNT), done / 1048576.0, total / 1048576.0,
                         (int)(100 * part));
        if (rate > 0 && n > 0) {
            long long left = (long long)((double)(total - done) / rate);
            char clock[24];
            snprintf(clock, sizeof clock, "%lld:%02lld", left / 60, left % 60);
            snprintf(amount + n, sizeof amount - (size_t)n, tr(T_UPDATE_RATE), rate / 1048576.0, clock);
        }
        if (language->decimal_comma)
            for (char *c = amount; *c; c++)
                *c = *c == '.' ? ',' : *c;
    }
    float h = SCROLL_ROOM + ui_line_height(FONT_PAGE) + 16 + ui_paragraph_height(FONT_BODY, SCROLL_W, text) + 50 +
              ui_line_height(FONT_BODY) + 8;
    ui_ink(true);
    float y = scroll_title(scroll(h), tr(T_UPDATE_TITLE));
    y += 6 + ui_paragraph(FONT_BODY, SCROLL_X, y, SCROLL_W, UI_INK, text);
    ui_ink(false);
    ui_progress(SCROLL_X, y + 10, SCROLL_W, 24, part);
    ui_ink(true);
    ui_paragraph(FONT_BODY, SCROLL_X, y + 42, SCROLL_W, UI_INK, amount);
    ui_ink(false);
}

/* On the main page under the buttons: the newer version, Update where this package can
 * replace itself, and its release's page in any case (owner, 2026-12-07) */
static void update_offer(float x, float y, float w, float bottom, bool game_look)
{
    if (update_state() != UPD_AVAILABLE)
        return;
    char line[200];
    snprintf(line, sizeof line, tr(T_UPDATE_AVAILABLE), update_version());
    y += 4 + ui_paragraph(FONT_SMALL, x, y, w, game_look ? UI_GAME_YELLOW : UI_GOLD, line);
    if (y + 30 > bottom)
        return;
    const char *label = tr(T_UPDATE_BUTTON);
    bool hit = game_look ? ui_picture_button(x + 2, y, 161, 30, pics.button[1][0], pics.button[1][1], label)
                         : ui_button(x, y, w, 28, label, BUTTON_BRONZE);
    if (!hit || busy())
        return;
    status[0] = 0;
    /* one button (owner, 2026-12-08): a package that cannot replace itself (the Windows zip, a
     * folder this user cannot write) gets the release's page with the download */
    if (update_possible()) {
        update_start();
        page = PAGE_UPDATE;
    } else if (!SDL_OpenURL(update_page())) {
        show_error(tr(T_ERROR), SDL_GetError());
    }
}

/* the drawn main page, for when the game's pictures cannot be read */
#define COL_X 552.f
#define COL_Y 150.f
#define COL_W 170.f
#define COL_H 28.f
#define COL_STEP 38.f

/* the game's buttons are 161x30 from 550,135, 35 apart; Quit takes Exit's place */
static void page_main_game(bool *quit)
{
    ui_image(pics.main, 0, 0, UI_W, UI_H);
    static const Text labels[MAIN_BUTTONS] = {T_PLAY, T_SETTINGS, T_PATCHES, T_TOOLS, T_PROJECTS, T_QUIT};
    static const int rows[MAIN_BUTTONS] = {0, 1, 2, 3, 4, 9};
    bool b = busy();
    for (int i = 0; i < MAIN_BUTTONS; i++) {
        bool hit = ui_picture_button(550, 135 + 35 * rows[i], 161, 30, pics.button[i][0], pics.button[i][1],
                                     tr(labels[i]));
        hit = hit || (i == 0 && ui_key(SDLK_RETURN)) || (i == 5 && ui_key(SDLK_ESCAPE));
        if (!hit || b)
            continue;
        if (i == 4) {
            projects_open = true;
            continue;
        }
        status[0] = 0;
        if (i == 0)
            play();
        else if (i == 5)
            *quit = true;
        else
            page = i == 1 ? PAGE_SETTINGS : i == 2 ? PAGE_PATCHES : PAGE_TOOLS;
    }
    if (ui_picture_button(550, 135 + 35 * 5, 161, 30, pics.button[MAIN_BUTTONS][0], pics.button[MAIN_BUTTONS][1],
                          "GitHub") &&
        !b && !SDL_OpenURL(PROJECT_URL))
        show_error(tr(T_ERROR), SDL_GetError());
    float sy = 135 + 35 * 6 + 12;
    show_status(548, sy, 168);
    if (status[0])
        sy += ui_paragraph_height(FONT_BODY, 168, status) + 8;
    update_offer(548, sy, 168, 135 + 35 * 9 - 5, true);
    /* where and as the game writes its copyright line */
    char v[256];
    snprintf(v, sizeof v, "%s - %s", rt_build_line(), tr(T_SUBTITLE));
    ui_text(FONT_TINY, 176, 584, UI_GAME_YELLOW, v);
}

static void page_main(bool *quit)
{
    if (pics.ok) {
        page_main_game(quit);
        return;
    }
    ui_frame(20, 16, UI_W - 40, UI_H - 50, NULL);
    float tw = ui_title_width("ReSettlered IV");
    ui_title(UI_W - 48 - tw, 40, "ReSettlered IV");
    float sw = ui_text_width(FONT_BODY, tr(T_SUBTITLE));
    ui_text(FONT_BODY, UI_W - 52 - sw, 98, UI_MUTED, tr(T_SUBTITLE));
    ui_logo(70, 100, 330);
    bool b = busy();
    if ((ui_button(COL_X, COL_Y, COL_W, COL_H, tr(T_PLAY), BUTTON_BRONZE) || ui_key(SDLK_RETURN)) && !b)
        play();
    if (ui_button(COL_X, COL_Y + COL_STEP, COL_W, COL_H, tr(T_SETTINGS), BUTTON_BRONZE) && !b) {
        status[0] = 0;
        page = PAGE_SETTINGS;
    }
    if (ui_button(COL_X, COL_Y + 2 * COL_STEP, COL_W, COL_H, tr(T_PATCHES), BUTTON_BRONZE) && !b) {
        status[0] = 0;
        page = PAGE_PATCHES;
    }
    if (ui_button(COL_X, COL_Y + 3 * COL_STEP, COL_W, COL_H, tr(T_TOOLS), BUTTON_BRONZE) && !b) {
        status[0] = 0;
        page = PAGE_TOOLS;
    }
    if (ui_button(COL_X, COL_Y + 4 * COL_STEP, COL_W, COL_H, tr(T_PROJECTS), BUTTON_BRONZE) && !b)
        projects_open = true;
    if (ui_button(COL_X, COL_Y + 5 * COL_STEP, COL_W, COL_H, "GitHub", BUTTON_BRONZE) && !b &&
        !SDL_OpenURL(PROJECT_URL))
        show_error(tr(T_ERROR), SDL_GetError());
    if ((ui_button(COL_X, COL_Y + 9 * COL_STEP, COL_W, COL_H, tr(T_QUIT), BUTTON_RED) || ui_key(SDLK_ESCAPE)) && !b)
        *quit = true;
    char line[1400];
    snprintf(line, sizeof line, tr(T_GAME_AT), game_path);
    ui_paragraph(FONT_SMALL, 56, 460, 440, UI_MUTED, line);
    float sy = COL_Y + 6 * COL_STEP + 10;
    show_status(COL_X - 20, sy, COL_W + 40);
    if (status[0])
        sy += ui_paragraph_height(FONT_BODY, COL_W + 40, status) + 8;
    update_offer(COL_X, sy, COL_W, COL_Y + 9 * COL_STEP - 6, false);
    version_line(28, UI_H - 26);
}

#define SUB_X 100.f
#define SUB_Y 56.f
#define SUB_W 600.f
#define SUB_H 500.f
#define SUB_BTN_X (SUB_X + 110)
#define SUB_BTN_W (SUB_W - 220)
#define SUB_STEP 40.f

static float sub_y, sub_step;

static void sub_page(const char *t, const char *text)
{
    sub_step = SUB_STEP;
    if (pics.ok) {
        ui_image(pics.sub, 0, 0, UI_W, UI_H);
        ui_text(FONT_PAGE, (UI_W - ui_text_width(FONT_PAGE, t)) / 2, 45, UI_TEXT, t);
        sub_y = 112 + ui_paragraph(FONT_BODY, 90, 112, UI_W - 180, UI_TEXT, text) + 18;
        return;
    }
    float y = ui_frame(SUB_X, SUB_Y, SUB_W, SUB_H, t);
    sub_y = y + 6 + ui_paragraph(FONT_BODY, SUB_X + 40, y, SUB_W - 80, UI_TEXT, text) + 14;
}

static bool sub_button(const char *label)
{
    bool hit = (pics.ok ? ui_picture_button((UI_W - 271) / 2, sub_y, 271, 30, pics.bar[0], pics.bar[1], label)
                        : ui_button(SUB_BTN_X, sub_y, SUB_BTN_W, 30, label, BUTTON_BRONZE)) &&
               !busy();
    sub_y += sub_step;
    return hit;
}

/* the left gem (0) or the right one (1), where the game's pages have them */
static bool gem(int side)
{
    return ui_picture_button(side ? 679 : 512, 516, 43, 65, pics.gem[side][0], pics.gem[side][1], "") && !busy();
}

/* back to the main page (in the game: to ReSettlered IV's menu, or out of it): the left gem,
 * as on the game's own pages (owner, 2026-12-07) */
static void back_button(Page to)
{
    bool hit;
    if (pics.ok) {
        show_status(90, 440, UI_W - 180);
        hit = gem(0);
    } else {
        show_status(SUB_X + 40, SUB_Y + SUB_H - 110, SUB_W - 80);
        hit = ui_button(SUB_X + (SUB_W - 220) / 2, SUB_Y + SUB_H - 30 - 32, 220, 32, tr(T_BACK), BUTTON_RED);
    }
    if ((hit || ui_key(SDLK_ESCAPE)) && !busy()) {
        status[0] = 0;
        page = to;
    }
}

static void live_settings(bool in_the_game)
{
    char label[160];
    bool fps = settings_get(SET_SHOW_FPS, 0);
    snprintf(label, sizeof label, tr(T_SET_FPS), tr(fps ? T_ON : T_OFF));
    if (sub_button(label))
        settings_set(SET_SHOW_FPS, !fps);
    bool vsync = settings_get(SET_VSYNC, 1);
    snprintf(label, sizeof label, tr(T_SET_VSYNC), tr(vsync ? T_ON : T_OFF));
    if (sub_button(label)) {
        settings_set(SET_VSYNC, !vsync);
        if (in_the_game)
            video_apply_vsync();
    }
    bool discord = settings_get(SET_DISCORD, 0) != 0;
    snprintf(label, sizeof label, tr(T_SET_DISCORD), tr(discord ? T_ON : T_OFF));
    if (sub_button(label)) {
        settings_set(SET_DISCORD, !discord);
        if (in_the_game)
            discord_set_enabled(settings_get(SET_DISCORD, 0) != 0);
    }
}

static void page_settings(void)
{
    sub_page(tr(T_SETTINGS), tr(T_SETTINGS_TEXT));
    /* Fit all eight rows above the status text in both layouts. */
    sub_step = 34.f;
    char label[160];
    snprintf(label, sizeof label, tr(T_SET_LANGUAGE), language->name);
    if (sub_button(label))
        language_open = true;
    snprintf(label, sizeof label, tr(T_SET_GAME_LANGUAGE), language_name(game_language_now()));
    if (sub_button(label))
        game_language_open = true;
    bool gpu = !patch_on(P_SOFTWARE_RENDER);
    snprintf(label, sizeof label, tr(T_SET_RENDERER), tr(gpu ? T_RENDER_GPU : T_RENDER_SOFTWARE));
    if (sub_button(label))
        settings_set(patch_defs[P_SOFTWARE_RENDER].key, gpu);
    static const Text logs[] = {T_LOG_NORMAL, T_LOG_DETAILED, T_LOG_EVERYTHING};
    int log = settings_get(SET_LOG, 0);
    log = log < 0 || log > 2 ? 0 : log;
    snprintf(label, sizeof label, tr(T_SET_LOG), tr(logs[log]));
    if (sub_button(label))
        settings_set(SET_LOG, (log + 1) % 3);
    live_settings(false);
    if (!update_managed()) {
        static const Text channels[] = {T_OFF, T_UPD_STABLE, T_UPD_NIGHTLY};
        int ch = update_channel();
        snprintf(label, sizeof label, tr(T_SET_UPDATES), tr(channels[ch]));
        if (sub_button(label)) {
            ch = ch == UPDATE_STABLE ? UPDATE_NIGHTLY : ch == UPDATE_NIGHTLY ? UPDATE_OFF : UPDATE_STABLE;
            settings_set(SET_UPDATES, ch);
            if (update_packaged())
                update_check(ch, data_dir);
        }
    }
    back_button(PAGE_MAIN);
}

/* the technical patches are under Settings; the patches in pages, turned with the gems of
 * the bar as on the game's own pages; four to a page without the game's pictures */
#define PATCHES_PER_PAGE 4
static int patches_page;
/* the Patches page inside the game: what the patches read only at the start were then */
static bool in_game;
static int at_start_values[P_COUNT];

static void leave_patches(void)
{
    status[0] = 0;
    patches_page = 0;
    page = in_game ? PAGE_GAME_MENU : PAGE_MAIN;
}

static const struct {
    PatchId id;
    Text name, hint;
} patch_list[] = {
    {P_DRAG_SCROLL, T_PATCH_DRAG_SCROLL, T_PATCH_DRAG_SCROLL_HINT},
    {P_DRAG_BOARD, T_PATCH_DRAG_BOARD, T_PATCH_DRAG_BOARD_HINT},
    {P_SKIP_INTRO, T_PATCH_SKIP_INTRO, T_PATCH_SKIP_INTRO_HINT},
};
#define NPATCHES ((int)(sizeof patch_list / sizeof patch_list[0]))

/* With the game's pictures the patches are written in ink on its parchment, as many as it
 * holds: on the moss the small lines were hard to read (owner, 2026-12-07). */
#define PARCH_TOP 92.f          /* the roll, under the page's title plate */
#define PARCH_X 152.f
#define PARCH_W 474.f
#define PARCH_END 512.f         /* the rod's foot, above the gems */
#define PATCH_ROW 26.f          /* a patch's tick and name */
#define PATCH_GAP 8.f
#define RESTART_ROW 40.f
/* the sheet between roll and rod around the writing (scroll_at) */
#define PARCH_FRAME 54.f
#define PARCH_ROOM (SDL_min(PARCH_END - 98.f - PARCH_TOP, 350.f) - PARCH_FRAME)

static bool restart_due(void)
{
    bool due = false;
    for (int i = 0; i < P_COUNT && in_game; i++)
        due |= patch_defs[i].at_start && patch_get((PatchId)i) != at_start_values[i];
    return due;
}

static float patch_height(int i)
{
    return PATCH_ROW + ui_paragraph_height(FONT_SMALL, PARCH_W - 30, tr(patch_list[i].hint)) + PATCH_GAP;
}

/* in the game, a sheet with a patch read only at the start keeps a line for the restart */
static bool needs_restart_row(int i)
{
    return in_game && patch_defs[patch_list[i].id].at_start;
}

/* the first patch of each sheet, and how many sheets; at least one patch a sheet */
static int parchment_pages(const char *intro, int *first)
{
    float room = PARCH_ROOM - ui_paragraph_height(FONT_BODY, PARCH_W, intro) - PATCH_GAP;
    int pages = 0;
    for (int i = 0; i < NPATCHES;) {
        first[pages++] = i;
        bool row = needs_restart_row(i);
        float used = patch_height(i++);
        while (i < NPATCHES &&
               used + patch_height(i) + ((row || needs_restart_row(i)) ? RESTART_ROW : 0) <= room) {
            row = row || needs_restart_row(i);
            used += patch_height(i++);
        }
    }
    first[pages] = NPATCHES;
    return pages;
}

static void patch_line(int i, float x, float *y, float w, UiColor hint)
{
    bool on = patch_on(patch_list[i].id);
    if (ui_checkbox(x, *y, w, tr(patch_list[i].name), &on) && !busy())
        settings_set(patch_defs[patch_list[i].id].key, on);
    *y += PATCH_ROW;
    *y += PATCH_GAP + ui_paragraph(FONT_SMALL, x + 30, *y, w - 30, hint, tr(patch_list[i].hint));
}

static void page_patches(void)
{
    const char *intro = tr(in_game ? T_PATCHES_TEXT_GAME : T_PATCHES_TEXT);
    bool restart = restart_due(), back, on = false;
    if (pics.ok) {
        int first[NPATCHES + 1], pages = parchment_pages(intro, first);
        patches_page = SDL_min(patches_page, pages - 1);
        float h = ui_paragraph_height(FONT_BODY, PARCH_W, intro) + PATCH_GAP;
        bool row = false;
        for (int i = first[patches_page]; i < first[patches_page + 1]; i++) {
            h += patch_height(i);
            row = row || needs_restart_row(i);
        }
        h += row ? RESTART_ROW : 0;
        ui_image(pics.sub, 0, 0, UI_W, UI_H);
        const char *t = tr(T_PATCHES);
        ui_text(FONT_PAGE, (UI_W - ui_text_width(FONT_PAGE, t)) / 2, 45, UI_TEXT, t);
        float y = scroll_at(PARCH_TOP, h + PARCH_FRAME);
        ui_ink(true);
        y += PATCH_GAP + ui_paragraph(FONT_BODY, PARCH_X, y, PARCH_W, UI_INK, intro);
        for (int i = first[patches_page]; i < first[patches_page + 1]; i++)
            patch_line(i, PARCH_X, &y, PARCH_W, UI_INK);
        if (restart && row) {
            ui_paragraph(FONT_BODY, PARCH_X, y + 5, PARCH_W - 210, UI_INK_RED, tr(T_RESTART_HINT));
            if (ui_picture_button(PARCH_X + PARCH_W - 200, y, 200, 30, pics.bar[0], pics.bar[1], tr(T_RESTART_NOW)))
                rt_restart();
        }
        ui_ink(false);
        back = gem(0);
        if (patches_page + 1 < pages)
            on = gem(1);
        char count[16];
        snprintf(count, sizeof count, "%d / %d", patches_page + 1, pages);
        ui_text(FONT_SMALL, 617 - ui_text_width(FONT_SMALL, count) / 2, 540, UI_TEXT, count);
    } else {
        sub_page(tr(T_PATCHES), intro);
        float x = SUB_X + 50, w = SUB_W - 100, y = sub_y;
        ui_gold(FONT_PAGE, x, y, tr(T_GROUP_COMFORT));
        y += ui_line_height(FONT_PAGE) + 10;
        int pages = (NPATCHES + PATCHES_PER_PAGE - 1) / PATCHES_PER_PAGE;
        for (int i = patches_page * PATCHES_PER_PAGE; i < NPATCHES && i < (patches_page + 1) * PATCHES_PER_PAGE; i++)
            patch_line(i, x, &y, w, UI_MUTED);
        if (in_game)
            snprintf(status, sizeof status, "%s", restart ? tr(T_RESTART_HINT) : "");
        if (restart && ui_button(SUB_X + (SUB_W - 220) / 2, SUB_Y + SUB_H - 30 - 78, 220, 32, tr(T_RESTART_NOW),
                                 BUTTON_BRONZE))
            rt_restart();
        show_status(SUB_X + 40, SUB_Y + SUB_H - 110, SUB_W - 80);
        float by = SUB_Y + SUB_H - 30 - 32;
        back = ui_button(SUB_X + SUB_W / 2 - 230, by, 220, 32, tr(T_BACK), BUTTON_RED) && !busy();
        if (patches_page + 1 < pages)
            on = ui_button(SUB_X + SUB_W / 2 + 10, by, 220, 32, tr(T_NEXT), BUTTON_BRONZE) && !busy();
    }
    if (on)
        patches_page++;
    else if ((back || ui_key(SDLK_ESCAPE)) && !busy()) {
        if (back && patches_page > 0)
            patches_page--;
        else
            leave_patches();
    }
}

/* ReSettlered IV's menu, from the button on the game's main menu (owner, 2026-12-08) */
static void page_game_menu(void)
{
    sub_page("ReSettlered IV", tr(T_GAME_MENU_TEXT));
    if (sub_button(tr(T_SETTINGS)))
        page = PAGE_GAME_SETTINGS;
    if (sub_button(tr(T_PATCHES))) {
        patches_page = 0;
        page = PAGE_PATCHES;
    }
    back_button(PAGE_MAIN);
}

static void page_game_settings(void)
{
    sub_page(tr(T_SETTINGS), tr(T_GAME_SETTINGS_TEXT));
    live_settings(true);
    back_button(PAGE_GAME_MENU);
}

static void page_tools(void)
{
    sub_page(tr(T_TOOLS), tr(T_TOOLS_TEXT));
    if (sub_button(tr(T_CHANGE_FOLDER)))
        open_dialog(false);
    if (sub_button(tr(T_UNPACK_INSTALLER)))
        open_dialog(true);
    if (sub_button(tr(T_RETRANSLATE)))
        translate(false, PAGE_TOOLS);
    char path[1400];
    if (sub_button(tr(T_OPEN_SAVES))) {
        snprintf(path, sizeof path, "%s/Save", data_dir);
        SDL_CreateDirectory(path);
        open_path(path);
    }
    if (sub_button(tr(T_OPEN_DATA)))
        open_path(data_dir);
    if (sub_button(tr(T_OPEN_LOG))) {
        snprintf(path, sizeof path, "%s/resettlered4.log", data_dir);
        open_path(path);
    }
    if (!update_managed() && sub_button(tr(T_CHECK_UPDATES))) {
        if (update_packaged()) {
            int ch = update_channel();
            update_check(ch == UPDATE_OFF ? update_default_channel() : ch, data_dir);
            update_asked = true;
            status[0] = 0;
        } else {
            say("%s", tr(T_UPDATE_SELF_BUILT));
        }
    }
    back_button(PAGE_MAIN);
}

static void draw_modal(void)
{
    ui_dim();
    ui_block(false);
    float th = ui_paragraph_height(FONT_BODY, SCROLL_W, modal.text);
    float dh = modal.detail[0] ? ui_paragraph_height(FONT_SMALL, SCROLL_W, modal.detail) + 8 : 0;
    ui_ink(true);
    float y = scroll_title(scroll(ui_line_height(FONT_PAGE) + th + dh + 130),
                           tr(modal.notice ? T_DOWNGRADE_TITLE : T_ERROR));
    y += 6 + ui_paragraph(FONT_BODY, SCROLL_X, y, SCROLL_W, modal.notice ? UI_INK : UI_INK_RED, modal.text);
    if (modal.detail[0])
        ui_paragraph(FONT_SMALL, SCROLL_X, y + 2, SCROLL_W, UI_INK, modal.detail);
    ui_ink(false);
    float by = scroll_bottom - 46;
    if (!modal.notice && ui_picture_button(SCROLL_X, by, 200, 30, pics.bar[0], pics.bar[1], tr(T_OPEN_LOG_SHORT))) {
        char path[1200];
        snprintf(path, sizeof path, "%s/resettlered4.log", data_dir);
        open_path(path);
    }
    if (ui_picture_button(SCROLL_X + SCROLL_W - 150, by, 150, 30, pics.bar[0], pics.bar[1], tr(T_OK)) ||
        ui_key(SDLK_RETURN) || ui_key(SDLK_ESCAPE))
        modal.open = false;
}

int launcher_run(int argc, char **argv)
{
    saved_argc = argc;
    saved_argv = argv;
    if (!opt.user_dir)
        fatal("ReSettlered IV has no data folder: give --user-dir DIR");
    snprintf(data_dir, sizeof data_dir, "%s", opt.user_dir);
    snprintf(gen_path, sizeof gen_path, "%s/gen", data_dir);
    snprintf(unpack_path, sizeof unpack_path, "%s/game", data_dir);
    settings_load();
    choose_language();
    const char *g = settings_get_str(SET_GAME_DIR);
    if (g)
        snprintf(game_path, sizeof game_path, "%s", g);
    first_start = !g || !launcher_is_game_folder(game_path);
    page = first_start ? PAGE_WELCOME : PAGE_MAIN;
    if (first_start && elsewhere_find_game(found_path, sizeof found_path, &found_in))
        rt_log("launcher: %s has the game in %s", found_in, found_path);
    dialog.lock = SDL_CreateMutex();
    if (!ui_open("ReSettlered IV"))
        fatal("cannot open the launcher window: %s", SDL_GetError());
    load_pictures();
    rt_log("launcher: data folder %s, %s", data_dir, first_start ? "no game folder yet" : game_path);
    if (opt.script)
        load_script(opt.script);
    update_tidy();
    check_downgrade();
    /* test scripts look only at a stand-in (S4R_UPDATE_URL) */
    if (update_packaged() && (!opt.script || SDL_getenv("S4R_UPDATE_URL")))
        update_check(update_channel(), data_dir);

    bool quit = false, again = false;
    while (!quit) {
        UpdateState us = update_state();
        bool moving = work.thread || page == PAGE_TRANSLATE || opt.script || us == UPD_CHECKING ||
                      us == UPD_DOWNLOADING || us == UPD_INSTALLING;
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, child.proc ? 100 : again ? 0 : moving ? 16 : 500)) {
            do {
                if ((e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) && !child.proc)
                    quit = true;
                ui_event(&e);
            } while (SDL_PollEvent(&e));
        }
        if (opt.script && !run_script())
            quit = true;
        poll_dialog();
        poll_work();
        poll_game();
        poll_update(&quit);
        if (child.proc)
            continue;           /* hidden while the game runs */
        ui_begin();
        if (reload_pictures) {
            reload_pictures = false;
            load_pictures();
        }
        ui_block(window_open());
        switch (page) {
        case PAGE_WELCOME: page_welcome(&quit); break;
        case PAGE_TRANSLATE: page_translate(); break;
        case PAGE_MAIN: page_main(&quit); break;
        case PAGE_SETTINGS: page_settings(); break;
        case PAGE_PATCHES: page_patches(); break;
        case PAGE_TOOLS: page_tools(); break;
        case PAGE_UPDATE: page_update(); break;
        case PAGE_GAME_MENU:
        case PAGE_GAME_SETTINGS: page = PAGE_MAIN; break;   /* only in the game's window */
        }
        if (language_open && !modal.open)
            language_window();
        if (game_language_open && !modal.open)
            game_language_window();
        if (projects_open && !modal.open)
            projects_window();
        if (modal.open)
            draw_modal();
        again = ui_end();
    }
    /* only a test script quits while the game runs */
    if (child.proc)
        SDL_KillProcess(child.proc, false);
    if (work.thread)
        SDL_WaitThread(work.thread, NULL);
    free_pictures();
    ui_close();
    return 0;
}

/* ReSettlered IV's menu in the game's window (from the main menu, patches/s4/menu.c), with its
 * Settings and Patches pages, drawn and clicked until it is left; wait lets the game's other
 * threads run between frames. */
void launcher_game_menu(SDL_Window *w, SDL_Renderer *r, void (*wait)(void))
{
    if (!in_game) {
        in_game = true;
        for (int i = 0; i < P_COUNT; i++)
            at_start_values[i] = patch_get((PatchId)i);
    }
    snprintf(data_dir, sizeof data_dir, "%s", opt.user_dir ? opt.user_dir : "");
    snprintf(game_path, sizeof game_path, "%s", opt.game_dir);
    choose_language();
    if (!ui_attach(w, r)) {
        rt_log("the ReSettlered IV menu: no fonts on the game's renderer");
        ui_detach();
        return;
    }
    load_pictures();
    page = PAGE_GAME_MENU;
    patches_page = 0;
    status[0] = 0;
    /* PAGE_MAIN: back in the game */
    while (page != PAGE_MAIN) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                /* the game decides what closing means once the page is gone */
                SDL_PushEvent(&e);
                page = PAGE_MAIN;
                break;
            }
            ui_event(&e);
        }
        if (page == PAGE_MAIN)
            break;
        ui_begin();
        if (page == PAGE_PATCHES)
            page_patches();
        else if (page == PAGE_GAME_SETTINGS)
            page_game_settings();
        else
            page_game_menu();
        ui_end();
        wait();
    }
    free_pictures();
    ui_detach();
}
