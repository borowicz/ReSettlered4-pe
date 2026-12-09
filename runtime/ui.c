/* The launcher's drawing kit (ui.h). Rock, moss, bronze and gold are made from
 * noise here; fonts: Liberation Sans (the runtime's Arial) and Cinzel. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* its own copy, as gdi32.c has one: static, so the two never meet */
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../third_party/stb/stb_truetype.h"
#pragma GCC diagnostic pop
#include "icon.h"
#include "rt.h"
#include "ui.h"

extern const unsigned char font_sans_regular[], font_sans_bold[], font_cinzel[];

/* Latin-1 plus the quotes, ellipsis, euro sign and bullet the window's languages use;
 * Latin Extended-A and Cyrillic for the names of the game's languages */
static const int extras[] = {0x2018, 0x2019, 0x201a, 0x201c, 0x201d, 0x201e, 0x2026, 0x20ac, 0x2022};
#define NEXTRA ((int)(sizeof extras / sizeof extras[0]))
#define G_LATIN1 95
#define G_EXTRA (G_LATIN1 + 96)
#define G_EXT_A (G_EXTRA + NEXTRA)
#define G_CYRILLIC (G_EXT_A + 128)
#define NGLYPHS (G_CYRILLIC + 96)

typedef struct {
    const unsigned char *ttf;
    float size;                 /* em size, design pixels */
    stbtt_fontinfo info;
    float k;                    /* font units to screen pixels */
    float ascent, line;         /* screen pixels */
    stbtt_packedchar chars[NGLYPHS];
} Font;

static Font fonts[FONT_COUNT] = {
    [FONT_BODY] = {font_sans_regular, 17},
    [FONT_SMALL] = {font_sans_regular, 14},
    [FONT_BUTTON] = {font_sans_bold, 17},
    [FONT_PAGE] = {font_sans_bold, 21},
    [FONT_TITLE] = {font_cinzel, 46},
    [FONT_TINY] = {font_sans_bold, 11},
};

static SDL_Window *window;
static SDL_Renderer *renderer;
static SDL_Texture *atlas, *logo;
static int atlas_size;
static float scale = 1, ox, oy;   /* screen pixels per design pixel, and the margin */
static SDL_Cursor *hand_cursor, *arrow_cursor;
static bool hand_shown;

/* the made textures, one texel per design pixel */
static SDL_Texture *tex_rock, *tex_moss, *tex_bronze, *tex_red, *tex_gold;
#define TEX_W 640
#define TEX_H 480

/* input since the last frame, in design pixels */
static float mouse_x = -1, mouse_y = -1;
static bool held;
static float down_x, down_y, up_x, up_y;
static bool released;
/* a click fires one button: a window opened by it may have one under the pointer */
static bool consumed;
static SDL_Keycode keys[16];
static int nkeys;
/* Keyboard focus: buttons count in the order they are drawn. The ring is
 * shown once Tab was pressed and hidden again by the mouse. */
static int focus = -1, activated = -1;
static bool show_focus;
static int nbuttons, last_nbuttons;
static bool over_button, blocked, disabled, ink;

/* text quads and shapes, sent to the renderer in batches */
#define MAXQUADS 1024
static SDL_Vertex verts[MAXQUADS * 4];
static int indices[MAXQUADS * 6];
static int nquads;

static SDL_FColor fcolor(UiColor c)
{
    return (SDL_FColor){c.r / 255.f, c.g / 255.f, c.b / 255.f, c.a / 255.f};
}

static UiColor mix(UiColor a, UiColor b, float t)
{
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    return (UiColor){(uint8_t)(a.r + (b.r - a.r) * t), (uint8_t)(a.g + (b.g - a.g) * t),
                     (uint8_t)(a.b + (b.b - a.b) * t), (uint8_t)(a.a + (b.a - a.a) * t)};
}

static void flush(void)
{
    if (nquads)
        SDL_RenderGeometry(renderer, atlas, verts, nquads * 4, indices, nquads * 6);
    nquads = 0;
}


static float lattice(int x, int y, int seed)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xffffff) / 16777215.f;
}

static float smooth_noise(float x, float y, int seed)
{
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - xi, fy = y - yi;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = lattice(xi, yi, seed), b = lattice(xi + 1, yi, seed);
    float c = lattice(xi, yi + 1, seed), d = lattice(xi + 1, yi + 1, seed);
    return a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy;
}

static float fbm(float x, float y, int seed)
{
    float v = 0, amp = 0.5f;
    for (int o = 0; o < 5; o++) {
        v += amp * smooth_noise(x, y, seed + o);
        x *= 2;
        y *= 2;
        amp *= 0.5f;
    }
    return v;
}

float ui_noise(float x, float y, int seed)
{
    return fbm(x, y, seed);
}

static int by_value(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

/* A colour and the share of the area that has it or one listed before */
typedef struct {
    UiColor c;
    float upto;
} Shade;

/* Blotches in given shares, cut at the noise's own quantiles so the shares
 * hold; neighbouring shades blend over a narrow band. */
static SDL_Texture *mottled(int w, int h, float grain, const Shade *shades, int n, int seed)
{
    size_t count = (size_t)w * h;
    float *v = malloc(count * sizeof *v), *sorted = malloc(count * sizeof *v);
    uint8_t *rgba = malloc(count * 4);
    SDL_Texture *t = NULL;
    if (!v || !sorted || !rgba)
        goto out;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            v[(size_t)y * w + x] = fbm(x / grain, y / grain, seed);
    memcpy(sorted, v, count * sizeof *v);
    qsort(sorted, count, sizeof *v, by_value);
    float limit[8];
    for (int i = 0; i < n; i++)
        limit[i] = sorted[(size_t)fminf(shades[i].upto * (count - 1), (float)(count - 1))];
    const float band = 0.035f;
    for (size_t i = 0; i < count; i++) {
        int k = 0;
        while (k < n - 1 && v[i] > limit[k])
            k++;
        UiColor c = shades[k].c;
        if (k < n - 1 && limit[k] - v[i] < band)
            c = mix(c, shades[k + 1].c, 0.5f - (limit[k] - v[i]) / band * 0.5f);
        rgba[4 * i] = c.r;
        rgba[4 * i + 1] = c.g;
        rgba[4 * i + 2] = c.b;
        rgba[4 * i + 3] = 0xff;
    }
    t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) {
        SDL_UpdateTexture(t, NULL, rgba, w * 4);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    }
out:
    free(v);
    free(sorted);
    free(rgba);
    return t;
}

static void make_textures(void)
{
    /* the brown rock around the game's panels, kept dark so the panel stands out */
    static const Shade rock[] = {
        {{0x22, 0x19, 0x11, 0xff}, 0.12f}, {{0x2c, 0x21, 0x17, 0xff}, 0.42f},
        {{0x36, 0x2a, 0x1e, 0xff}, 0.74f}, {{0x41, 0x33, 0x25, 0xff}, 0.93f},
        {{0x4e, 0x3e, 0x2e, 0xff}, 1.0f},
    };
    /* the moss green stone of the panels, with its light patches */
    static const Shade moss[] = {
        {{0x34, 0x3e, 0x16, 0xff}, 0.10f}, {{0x45, 0x51, 0x1d, 0xff}, 0.35f},
        {{0x53, 0x60, 0x24, 0xff}, 0.65f}, {{0x62, 0x6f, 0x2e, 0xff}, 0.86f},
        {{0x78, 0x82, 0x40, 0xff}, 0.97f}, {{0x90, 0x94, 0x56, 0xff}, 1.0f},
    };
    /* the bronze of the buttons */
    static const Shade bronze[] = {
        {{0x47, 0x2c, 0x12, 0xff}, 0.18f}, {{0x5b, 0x3a, 0x18, 0xff}, 0.50f},
        {{0x6e, 0x48, 0x1f, 0xff}, 0.80f}, {{0x82, 0x58, 0x29, 0xff}, 0.95f},
        {{0x9a, 0x6c, 0x35, 0xff}, 1.0f},
    };
    static const Shade red[] = {
        {{0x4c, 0x1a, 0x10, 0xff}, 0.18f}, {{0x60, 0x23, 0x16, 0xff}, 0.50f},
        {{0x74, 0x2d, 0x1c, 0xff}, 0.80f}, {{0x88, 0x38, 0x24, 0xff}, 0.95f},
        {{0x9e, 0x46, 0x2e, 0xff}, 1.0f},
    };
    /* the gold of the frames, worn and uneven */
    static const Shade gold[] = {
        {{0x7a, 0x52, 0x14, 0xff}, 0.15f}, {{0xa6, 0x76, 0x22, 0xff}, 0.45f},
        {{0xc8, 0x98, 0x34, 0xff}, 0.78f}, {{0xe2, 0xbc, 0x5a, 0xff}, 0.95f},
        {{0xf6, 0xe0, 0x96, 0xff}, 1.0f},
    };
    tex_rock = mottled(TEX_W, TEX_H, 22.0f, rock, 5, 41);
    tex_moss = mottled(TEX_W, TEX_H, 30.0f, moss, 6, 7);
    tex_bronze = mottled(TEX_W, 64, 12.0f, bronze, 5, 11);
    tex_red = mottled(TEX_W, 64, 12.0f, red, 5, 23);
    tex_gold = mottled(TEX_W, 64, 3.0f, gold, 5, 37);
}

/* packs every font at the current scale, growing the texture until all fit */
static bool pack_fonts(void)
{
    for (int size = 512; size <= 4096; size *= 2) {
        unsigned char *alpha = calloc((size_t)size, (size_t)size);
        stbtt_pack_context pc;
        if (!alpha || !stbtt_PackBegin(&pc, alpha, size, size, 0, 1, NULL)) {
            free(alpha);
            return false;
        }
        bool fits = true;
        for (int f = 0; f < FONT_COUNT && fits; f++) {
            Font *ft = &fonts[f];
            float px = ft->size * scale;
            stbtt_InitFont(&ft->info, ft->ttf, stbtt_GetFontOffsetForIndex(ft->ttf, 0));
            ft->k = stbtt_ScaleForMappingEmToPixels(&ft->info, px);
            int asc, desc, gap;
            stbtt_GetFontVMetrics(&ft->info, &asc, &desc, &gap);
            ft->ascent = asc * ft->k;
            ft->line = (asc - desc + gap) * ft->k;
            stbtt_PackSetOversampling(&pc, px < 40 ? 2 : 1, 1);
            stbtt_pack_range ranges[5] = {
                {.font_size = STBTT_POINT_SIZE(px), .first_unicode_codepoint_in_range = 32,
                 .num_chars = 95, .chardata_for_range = ft->chars},
                {.font_size = STBTT_POINT_SIZE(px), .first_unicode_codepoint_in_range = 160,
                 .num_chars = 96, .chardata_for_range = ft->chars + G_LATIN1},
                {.font_size = STBTT_POINT_SIZE(px), .array_of_unicode_codepoints = (int *)extras,
                 .num_chars = NEXTRA, .chardata_for_range = ft->chars + G_EXTRA},
                {.font_size = STBTT_POINT_SIZE(px), .first_unicode_codepoint_in_range = 0x100,
                 .num_chars = 128, .chardata_for_range = ft->chars + G_EXT_A},
                {.font_size = STBTT_POINT_SIZE(px), .first_unicode_codepoint_in_range = 0x400,
                 .num_chars = 96, .chardata_for_range = ft->chars + G_CYRILLIC},
            };
            /* the big title never shows a language name, and would double the atlas */
            fits = stbtt_PackFontRanges(&pc, ft->ttf, 0, ranges, f == FONT_TITLE ? 3 : 5);
        }
        stbtt_PackEnd(&pc);
        if (!fits) {
            free(alpha);
            continue;
        }
        uint8_t *rgba = malloc((size_t)size * size * 4);
        if (!rgba) {
            free(alpha);
            return false;
        }
        for (size_t i = 0; i < (size_t)size * size; i++) {
            rgba[4 * i] = rgba[4 * i + 1] = rgba[4 * i + 2] = 255;
            rgba[4 * i + 3] = alpha[i];
        }
        free(alpha);
        if (atlas)
            SDL_DestroyTexture(atlas);
        atlas = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, size, size);
        if (atlas) {
            SDL_UpdateTexture(atlas, NULL, rgba, size * 4);
            SDL_SetTextureBlendMode(atlas, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(atlas, SDL_SCALEMODE_LINEAR);
        }
        free(rgba);
        atlas_size = size;
        return atlas != NULL;
    }
    return false;
}

/* the design fits the window's pixels, centred */
static void rescale(void)
{
    int pw, ph;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    if (pw <= 0 || ph <= 0)
        return;
    float s = SDL_min((float)pw / UI_W, (float)ph / UI_H);
    ox = floorf((pw - UI_W * s) / 2);
    oy = floorf((ph - UI_H * s) / 2);
    if (s == scale && atlas)
        return;
    scale = s;
    if (!pack_fonts())
        fatal("cannot prepare the launcher's fonts");
}

/* what drawing needs on the renderer; a fresh input state for the first frame */
static void setup(void)
{
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    for (int q = 0; q < MAXQUADS; q++) {
        static const int corner[6] = {0, 1, 2, 1, 3, 2};
        for (int i = 0; i < 6; i++)
            indices[q * 6 + i] = q * 4 + corner[i];
    }
    make_textures();
    const IconImage *im = &icon_images[0];
    logo = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, im->w, im->h);
    if (logo) {
        SDL_UpdateTexture(logo, NULL, im->rgba, im->w * 4);
        SDL_SetTextureBlendMode(logo, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(logo, SDL_SCALEMODE_LINEAR);
    }
    hand_cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_POINTER);
    arrow_cursor = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_DEFAULT);
    hand_shown = false;
    mouse_x = mouse_y = -1;
    held = released = consumed = show_focus = false;
    nkeys = 0;
    focus = activated = -1;
    last_nbuttons = 0;
    rescale();
}

bool ui_open(const char *title)
{
    SDL_SetHint(SDL_HINT_APP_NAME, "ReSettlered IV");
    SDL_SetHint(SDL_HINT_APP_ID, "resettlered4");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
        rt_log("SDL_Init: %s", SDL_GetError());
        return false;
    }
    /* Window size in system units: pixels on Windows and X11, so it follows the
     * display scale; macOS and Wayland scale by pixel density. */
    float cs = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (cs <= 0)
        cs = 1;
    window = SDL_CreateWindow(title, (int)(UI_W * cs), (int)(UI_H * cs),
                              SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    if (!window) {
        rt_log("SDL_CreateWindow: %s", SDL_GetError());
        return false;
    }
    /* Software rendering on Windows: G-Sync runs the whole screen at the frame
     * rate of any window with a Direct3D swap chain, and this one draws on input. */
    const char *driver = NULL;
#ifdef _WIN32
    if (!SDL_GetHint(SDL_HINT_RENDER_DRIVER))
        driver = SDL_SOFTWARE_RENDERER;
#endif
    renderer = SDL_CreateRenderer(window, driver);
    if (!renderer) {
        rt_log("SDL_CreateRenderer: %s", SDL_GetError());
        return false;
    }
    SDL_SetRenderVSync(renderer, 1);
    setup();
    video_window_icon(window);
    SDL_ShowWindow(window);
    return true;
}

bool ui_attach(SDL_Window *w, SDL_Renderer *r)
{
    window = w;
    renderer = r;
    setup();
    return atlas != NULL;
}

void ui_detach(void)
{
    SDL_SetCursor(SDL_GetDefaultCursor());
    SDL_Texture *all[] = {atlas, logo, tex_rock, tex_moss, tex_bronze, tex_red, tex_gold};
    for (size_t i = 0; i < sizeof all / sizeof *all; i++)
        if (all[i])
            SDL_DestroyTexture(all[i]);
    SDL_DestroyCursor(hand_cursor);
    SDL_DestroyCursor(arrow_cursor);
    atlas = logo = tex_rock = tex_moss = tex_bronze = tex_red = tex_gold = NULL;
    hand_cursor = arrow_cursor = NULL;
    renderer = NULL;
    window = NULL;
}

void ui_close(void)
{
    if (renderer)
        SDL_DestroyRenderer(renderer);
    if (window)
        SDL_DestroyWindow(window);
    renderer = NULL;
    window = NULL;
    atlas = logo = tex_rock = tex_moss = tex_bronze = tex_red = tex_gold = NULL;
}

SDL_Window *ui_window(void)
{
    return window;
}


static void to_design(float wx, float wy, float *x, float *y)
{
    float d = SDL_GetWindowPixelDensity(window);
    *x = (wx * d - ox) / scale;
    *y = (wy * d - oy) / scale;
}

void ui_event(const SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_MOUSE_MOTION:
        to_design(e->motion.x, e->motion.y, &mouse_x, &mouse_y);
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (e->button.button == SDL_BUTTON_LEFT) {
            to_design(e->button.x, e->button.y, &down_x, &down_y);
            mouse_x = down_x;
            mouse_y = down_y;
            held = true;
            show_focus = false;
        }
        break;
    case SDL_EVENT_MOUSE_BUTTON_UP:
        if (e->button.button == SDL_BUTTON_LEFT && held) {
            to_design(e->button.x, e->button.y, &up_x, &up_y);
            held = false;
            released = true;
        }
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
        mouse_x = mouse_y = -1;
        break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
        rescale();
        break;
    case SDL_EVENT_KEY_DOWN: {
        SDL_Keycode k = e->key.key;
        if (k == SDLK_TAB && last_nbuttons > 0) {
            bool back = e->key.mod & SDL_KMOD_SHIFT;
            if (!show_focus && focus >= 0)
                ;                           /* show where it is first */
            else if (focus < 0)
                focus = back ? last_nbuttons - 1 : 0;
            else
                focus = (focus + (back ? last_nbuttons - 1 : 1)) % last_nbuttons;
            show_focus = true;
        } else if ((k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) && show_focus && focus >= 0) {
            activated = focus;
        } else if (nkeys < (int)(sizeof keys / sizeof keys[0])) {
            keys[nkeys++] = k;
        }
        break;
    }
    }
}

void ui_click(float x, float y)
{
    mouse_x = down_x = up_x = x;
    mouse_y = down_y = up_y = y;
    released = true;
}

void ui_press(SDL_Keycode k)
{
    SDL_Event e = {.type = SDL_EVENT_KEY_DOWN};
    e.key.key = k;
    ui_event(&e);
}

static char shot_path[1100];

void ui_shot(const char *path)
{
    snprintf(shot_path, sizeof shot_path, "%s", path);
}

static void save_shot(void)
{
    SDL_Surface *s = SDL_RenderReadPixels(renderer, NULL);
    if (s && SDL_SaveBMP(s, shot_path))
        rt_log("screenshot %s", shot_path);
    else
        rt_log("cannot save the screenshot %s: %s", shot_path, SDL_GetError());
    SDL_DestroySurface(s);
    shot_path[0] = 0;
}

bool ui_key(SDL_Keycode k)
{
    if (blocked)
        return false;
    for (int i = 0; i < nkeys; i++)
        if (keys[i] == k)
            return true;
    return false;
}

void ui_block(bool on)
{
    blocked = on;
}

void ui_disabled(bool on)
{
    disabled = on;
}


/* design rectangle to screen pixels, with edges on whole pixels */
static SDL_FRect rect(float x, float y, float w, float h)
{
    float x0 = roundf(ox + x * scale), y0 = roundf(oy + y * scale);
    float x1 = roundf(ox + (x + w) * scale), y1 = roundf(oy + (y + h) * scale);
    return (SDL_FRect){x0, y0, x1 - x0, y1 - y0};
}

static SDL_FRect inset(SDL_FRect r, float d)
{
    return (SDL_FRect){r.x + d, r.y + d, r.w - 2 * d, r.h - 2 * d};
}

/* one pixel of the game's 800x600 menus, in screen pixels */
static float gpx(void)
{
    return SDL_max(1.f, roundf(scale));
}

static void fill(SDL_FRect r, UiColor c)
{
    if (r.w <= 0 || r.h <= 0)
        return;
    SDL_SetRenderDrawColor(renderer, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(renderer, &r);
}

static void gradient(SDL_FRect r, UiColor top, UiColor bottom)
{
    SDL_FColor t = fcolor(top), b = fcolor(bottom);
    SDL_Vertex v[4] = {
        {{r.x, r.y}, t, {0, 0}}, {{r.x + r.w, r.y}, t, {0, 0}},
        {{r.x, r.y + r.h}, b, {0, 0}}, {{r.x + r.w, r.y + r.h}, b, {0, 0}},
    };
    SDL_RenderGeometry(renderer, NULL, v, 4, indices, 6);
}

/* r filled with a made texture, a texel per design pixel, from texel sx, sy */
static void textured(SDL_Texture *t, SDL_FRect r, float sx, float sy, float tw, float th)
{
    if (!t || r.w <= 0 || r.h <= 0) {
        fill(r, (UiColor){0x30, 0x28, 0x1c, 0xff});
        return;
    }
    SDL_FRect src = {fmodf(sx, SDL_max(1.f, tw - r.w / scale)), fmodf(sy, SDL_max(1.f, th - r.h / scale)),
                     r.w / scale, r.h / scale};
    if (src.x < 0)
        src.x = 0;
    if (src.y < 0)
        src.y = 0;
    if (src.w > tw)
        src.w = tw;
    if (src.h > th)
        src.h = th;
    SDL_RenderTexture(renderer, t, &src, &r);
}

/* t screen pixels, light at the top and left, or the other way round when sunken */
static void bevel(SDL_FRect r, float t, UiColor light, UiColor dark, bool sunken)
{
    UiColor a = sunken ? dark : light, b = sunken ? light : dark;
    fill((SDL_FRect){r.x, r.y, r.w, t}, a);
    fill((SDL_FRect){r.x, r.y, t, r.h}, a);
    fill((SDL_FRect){r.x, r.y + r.h - t, r.w, t}, b);
    fill((SDL_FRect){r.x + r.w - t, r.y, t, r.h}, b);
}

/* colour from c0 in the middle to c1 at the rim */
static void disc(float cx, float cy, float radius, UiColor c0, UiColor c1)
{
    enum { N = 28 };
    SDL_Vertex v[N + 2];
    int idx[N * 3];
    v[0] = (SDL_Vertex){{cx, cy}, fcolor(c0), {0, 0}};
    for (int i = 0; i <= N; i++) {
        float a = (float)i / N * 6.2831853f;
        v[i + 1] = (SDL_Vertex){{cx + cosf(a) * radius, cy + sinf(a) * radius}, fcolor(c1), {0, 0}};
    }
    for (int i = 0; i < N; i++) {
        idx[i * 3] = 0;
        idx[i * 3 + 1] = i + 1;
        idx[i * 3 + 2] = i + 2;
    }
    SDL_RenderGeometry(renderer, NULL, v, N + 2, idx, N * 3);
}

/* the blue gems in the corners of the game's frames */
static void gem(float x, float y, float size)
{
    float cx = roundf(ox + x * scale), cy = roundf(oy + y * scale), r = size * scale;
    disc(cx + scale, cy + scale, r * 1.15f, (UiColor){0, 0, 0, 0x90}, (UiColor){0, 0, 0, 0});
    disc(cx, cy, r * 1.1f, (UiColor){0xf2, 0xd8, 0x80, 0xff}, (UiColor){0x8a, 0x5c, 0x16, 0xff});
    disc(cx, cy, r * 0.82f, (UiColor){0x3c, 0x6c, 0xf0, 0xff}, (UiColor){0x0c, 0x18, 0x6a, 0xff});
    disc(cx - r * 0.28f, cy - r * 0.3f, r * 0.26f, (UiColor){0xf4, 0xf8, 0xff, 0xff},
         (UiColor){0x9c, 0xb8, 0xff, 0x00});
}

/* dark line, worn gold lit at its inner top and left, dark line inside */
static void gold_band(SDL_FRect r, float t, float seed)
{
    float p = gpx();
    UiColor dark = {0x22, 0x16, 0x06, 0xff};
    fill(r, dark);
    SDL_FRect g = inset(r, p);
    SDL_FRect sides[4] = {
        {g.x, g.y, g.w, t}, {g.x, g.y + g.h - t, g.w, t}, {g.x, g.y, t, g.h}, {g.x + g.w - t, g.y, t, g.h},
    };
    for (int i = 0; i < 4; i++)
        textured(tex_gold, sides[i], seed + i * 97, i * 13, TEX_W, 64);
    bevel(g, p, (UiColor){0xfa, 0xe6, 0xa4, 0xc0}, (UiColor){0x4a, 0x30, 0x08, 0xc0}, false);
    SDL_FRect in = inset(g, t);
    bevel((SDL_FRect){in.x - p, in.y - p, in.w + 2 * p, in.h + 2 * p}, p, (UiColor){0x4a, 0x30, 0x08, 0xff},
          (UiColor){0xf0, 0xd0, 0x80, 0xff}, false);
}

void ui_dim(void)
{
    int pw, ph;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    flush();
    fill((SDL_FRect){0, 0, (float)pw, (float)ph}, (UiColor){0, 0, 0, 0xa0});
}


static int utf8_next(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    int c = s[0];
    int n = c < 0x80 ? 0 : c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
    if (n)
        c &= 0x3f >> n;
    for (int i = 1; i <= n; i++) {
        if ((s[i] & 0xc0) != 0x80) {
            *p = (const char *)s + i;
            return 0xfffd;
        }
        c = c << 6 | (s[i] & 0x3f);
    }
    *p = (const char *)s + 1 + n;
    return c;
}

static int glyph(int cp)
{
    if (cp >= 32 && cp < 127)
        return cp - 32;
    if (cp >= 160 && cp < 256)
        return G_LATIN1 + cp - 160;
    if (cp >= 0x100 && cp < 0x180)
        return G_EXT_A + cp - 0x100;
    if (cp >= 0x400 && cp < 0x460)
        return G_CYRILLIC + cp - 0x400;
    for (int i = 0; i < NEXTRA; i++)
        if (extras[i] == cp)
            return G_EXTRA + i;
    return '?' - 32;
}

/* One line from x on baseline base, coloured c0 at g0 to c1 at g0 + gh;
 * returns its width in screen pixels and draws only when draw is set. */
static float run(Font *ft, float x, float base, UiColor c0, UiColor c1, float g0, float gh, const char *s,
                 bool draw)
{
    float xpos = x, ypos = base;
    int prev = 0;
    while (*s) {
        int cp = utf8_next(&s);
        if (cp == '\n')
            break;
        int g = glyph(cp);
        if (g == '?' - 32)
            cp = '?';
        if (prev)
            xpos += stbtt_GetCodepointKernAdvance(&ft->info, prev, cp) * ft->k;
        prev = cp;
        stbtt_aligned_quad q;
        stbtt_GetPackedQuad(ft->chars, atlas_size, atlas_size, g, &xpos, &ypos, &q, 0);
        if (!draw || q.x1 <= q.x0)
            continue;
        if (nquads == MAXQUADS)
            flush();
        SDL_FColor top = fcolor(mix(c0, c1, (q.y0 - g0) / gh));
        SDL_FColor bottom = fcolor(mix(c0, c1, (q.y1 - g0) / gh));
        SDL_Vertex *v = &verts[nquads++ * 4];
        v[0] = (SDL_Vertex){{q.x0, q.y0}, top, {q.s0, q.t0}};
        v[1] = (SDL_Vertex){{q.x1, q.y0}, top, {q.s1, q.t0}};
        v[2] = (SDL_Vertex){{q.x0, q.y1}, bottom, {q.s0, q.t1}};
        v[3] = (SDL_Vertex){{q.x1, q.y1}, bottom, {q.s1, q.t1}};
    }
    if (draw)
        flush();
    return xpos - x;
}

/* the game's menu lettering: a black shadow to the lower right */
static void shadowed(Font *ft, float x, float base, UiColor c0, UiColor c1, float g0, float gh, const char *s)
{
    float d = SDL_max(1.f, roundf(1.5f * scale));
    UiColor dark = {0, 0, 0, 0xe0};
    if (!ink)
        run(ft, x + d, base + d, dark, dark, 0, 1, s, true);
    run(ft, x, base, c0, c1, g0, gh, s, true);
}

float ui_text(UiFont f, float x, float y, UiColor c, const char *s)
{
    Font *ft = &fonts[f];
    float base = roundf(oy + y * scale + ft->ascent);
    shadowed(ft, ox + x * scale, base, c, c, 0, 1, s);
    return run(ft, 0, 0, c, c, 0, 1, s, false) / scale;
}

static const UiColor gold_light = {0xff, 0xec, 0x9a, 0xff}, gold_deep = {0xe8, 0x9c, 0x22, 0xff};

float ui_gold(UiFont f, float x, float y, const char *s)
{
    Font *ft = &fonts[f];
    float base = roundf(oy + y * scale + ft->ascent), cap = ft->size * scale;
    shadowed(ft, ox + x * scale, base, gold_light, gold_deep, base - cap * 0.72f, cap * 0.75f, s);
    return run(ft, 0, 0, UI_GOLD, UI_GOLD, 0, 1, s, false) / scale;
}

float ui_text_width(UiFont f, const char *s)
{
    return run(&fonts[f], 0, 0, UI_TEXT, UI_TEXT, 0, 1, s, false) / scale;
}

float ui_line_height(UiFont f)
{
    return fonts[f].line / scale;
}

float ui_title_width(const char *s)
{
    return ui_text_width(FONT_TITLE, s);
}

/* the gold of the game's logo, with an outline and a shadow to stand on stone */
void ui_title(float x, float y, const char *s)
{
    Font *ft = &fonts[FONT_TITLE];
    float top = roundf(oy + y * scale), base = roundf(top + ft->ascent), x0 = ox + x * scale;
    float sh = SDL_max(1.f, roundf(3 * scale)), o = SDL_max(1.f, roundf(scale));
    UiColor shadow = {0x10, 0x08, 0x02, 0xc0}, outline = {0x3a, 0x22, 0x06, 0xff};
    UiColor light = {0xff, 0xf2, 0xb0, 0xff}, deep = {0xc8, 0x82, 0x18, 0xff};
    float g0 = base - ft->ascent * 0.7f, gh = ft->ascent * 0.72f;
    run(ft, x0 + sh, base + sh, shadow, shadow, 0, 1, s, true);
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++)
            if (dx || dy)
                run(ft, x0 + dx * o, base + dy * o, outline, outline, 0, 1, s, true);
    run(ft, x0, base, light, deep, g0, gh, s, true);
}

/* Lines of at most w design pixels, drawn or only counted; a word longer than
 * a line (a path) breaks anywhere. */
static float paragraph(UiFont f, float x, float y, float w, UiColor c, const char *s, bool draw)
{
    float lh = ui_line_height(f), cy = y;
    char line[1024] = "";
    size_t len = 0;
    for (;;) {
        size_t n = strcspn(s, " \n");
        char cand[1024];
        snprintf(cand, sizeof cand, "%s%s%.*s", line, len ? " " : "", (int)n, s);
        if (!len || ui_text_width(f, cand) <= w) {
            snprintf(line, sizeof line, "%s", cand);
        } else {
            if (draw)
                ui_text(f, x, cy, c, line);
            cy += lh;
            snprintf(line, sizeof line, "%.*s", (int)n, s);
        }
        len = strlen(line);
        /* a word wider than the line: as much as fits, then the rest */
        while (ui_text_width(f, line) > w && len > 1) {
            size_t cut = len;
            char head[1024];
            do {
                do
                    cut--;
                while (cut > 1 && (line[cut] & 0xc0) == 0x80);
                snprintf(head, sizeof head, "%.*s", (int)cut, line);
            } while (cut > 1 && ui_text_width(f, head) > w);
            if (draw)
                ui_text(f, x, cy, c, head);
            cy += lh;
            memmove(line, line + cut, len - cut + 1);
            len = strlen(line);
        }
        s += n;
        if (*s == '\n' || !*s) {
            if (draw && len)
                ui_text(f, x, cy, c, line);
            cy += lh;
            line[0] = 0;
            len = 0;
            if (!*s)
                break;
        }
        s++;
    }
    return cy - y;
}

float ui_paragraph(UiFont f, float x, float y, float w, UiColor c, const char *s)
{
    return paragraph(f, x, y, w, c, s, true);
}

float ui_paragraph_height(UiFont f, float w, const char *s)
{
    return paragraph(f, 0, 0, w, UI_TEXT, s, false);
}


static void focus_ring(SDL_FRect r);

SDL_Texture *ui_texture(const uint32_t *argb, int w, int h)
{
    SDL_Texture *t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (t) {
        SDL_UpdateTexture(t, NULL, argb, w * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    }
    return t;
}

void ui_image(SDL_Texture *t, float x, float y, float w, float h)
{
    if (!t)
        return;
    flush();
    SDL_FRect r = rect(x, y, w, h);
    SDL_RenderTexture(renderer, t, NULL, &r);
}

void ui_image_part(SDL_Texture *t, float sx, float sy, float sw, float sh, float x, float y, float w, float h)
{
    if (!t)
        return;
    flush();
    SDL_FRect r = rect(x, y, w, h), src = {sx, sy, sw, sh};
    SDL_RenderTexture(renderer, t, &src, &r);
}

void ui_ink(bool on)
{
    ink = on;
}

bool ui_picture_button(float x, float y, float w, float h, SDL_Texture *up, SDL_Texture *down, const char *label)
{
#define IN(px, py) ((px) >= x && (px) < x + w && (py) >= y && (py) < y + h)
    bool dead = blocked || disabled;
    int id = dead ? -1 : nbuttons++;
    bool hover = !dead && IN(mouse_x, mouse_y);
    bool pressed = hover && held && IN(down_x, down_y);
    bool hit = !dead && !consumed && ((released && IN(down_x, down_y) && IN(up_x, up_y)) || activated == id);
    consumed = consumed || hit;
#undef IN
    if (hover)
        over_button = true;
    float push = pressed ? -1 : 0;
    ui_image(pressed && down ? down : up, x + push, y + push, w, h);
    SDL_FRect r = rect(x + push, y + push, w, h);
    if (hover && !pressed)
        fill(inset(r, gpx()), (UiColor){0xff, 0xf0, 0xb0, 0x26});
    if (disabled)
        fill(r, (UiColor){0x30, 0x30, 0x30, 0x90});
    Font *ft = &fonts[FONT_BUTTON];
    float tw = run(ft, 0, 0, UI_TEXT, UI_TEXT, 0, 1, label, false);
    float tx = roundf(r.x + (r.w - tw) / 2), base = roundf(r.y + r.h / 2 + ft->size * scale * 0.36f);
    bool was = ink;
    ink = false;
    shadowed(ft, tx, base, disabled ? UI_MUTED : UI_TEXT, disabled ? UI_MUTED : UI_TEXT, 0, 1, label);
    ink = was;
    if (show_focus && focus == id)
        focus_ring(r);
    return hit;
}

void ui_logo(float x, float y, float size)
{
    if (!logo)
        return;
    SDL_FRect r = rect(x, y, size, size);
    SDL_RenderTexture(renderer, logo, NULL, &r);
}

/* a bronze plate with a gold rim, as the game puts its page titles on */
static void plate(SDL_FRect r, float seed)
{
    float p = gpx();
    fill(r, (UiColor){0x1e, 0x12, 0x04, 0xff});
    SDL_FRect rim = inset(r, p);
    textured(tex_gold, rim, seed, 5, TEX_W, 64);
    SDL_FRect face = inset(rim, 2 * p);
    textured(tex_bronze, face, seed * 3, 9, TEX_W, 64);
    bevel(face, p, (UiColor){0x2a, 0x18, 0x06, 0xff}, (UiColor){0xe6, 0xc2, 0x6c, 0xff}, false);
    /* the light falls on the plate's upper half */
    gradient((SDL_FRect){face.x, face.y, face.w, face.h / 2}, (UiColor){0xff, 0xf0, 0xc0, 0x30},
             (UiColor){0xff, 0xf0, 0xc0, 0x00});
}

float ui_frame(float x, float y, float w, float h, const char *title)
{
    float p = gpx(), band = 7 * p;
    SDL_FRect r = rect(x, y, w, h);
    /* a shadow on the rock below the panel */
    fill((SDL_FRect){r.x + 4 * p, r.y + 5 * p, r.w, r.h}, (UiColor){0, 0, 0, 0x70});
    gold_band(r, band, x + y);
    SDL_FRect face = inset(r, p + band);
    textured(tex_moss, face, x * 0.7f + 31, y * 0.5f + 17, TEX_W, TEX_H);
    /* the stone is lit from above and darkens towards its edges */
    float edge = 14 * scale;
    gradient((SDL_FRect){face.x, face.y, face.w, edge}, (UiColor){0, 0, 0, 0x50}, (UiColor){0, 0, 0, 0});
    gradient((SDL_FRect){face.x, face.y + face.h - edge, face.w, edge}, (UiColor){0, 0, 0, 0},
             (UiColor){0, 0, 0, 0x60});
    float gs = 8;
    gem(x + 3, y + 3, gs);
    gem(x + w - 3, y + 3, gs);
    gem(x + 3, y + h - 3, gs);
    gem(x + w - 3, y + h - 3, gs);
    if (!title || !title[0])
        return y + 22;
    Font *ft = &fonts[FONT_PAGE];
    float tw = run(ft, 0, 0, UI_TEXT, UI_TEXT, 0, 1, title, false) / scale;
    float ph = ui_line_height(FONT_PAGE) + 12, pw = SDL_max(tw + 70, 220.f);
    float px = x + (w - pw) / 2, py = y - ph / 2 + 3;
    plate(rect(px, py, pw, ph), px);
    ui_text(FONT_PAGE, px + (pw - tw) / 2, py + 6, UI_TEXT, title);
    return py + ph + 16;
}

void ui_well(float x, float y, float w, float h)
{
    SDL_FRect r = rect(x, y, w, h);
    float p = gpx();
    fill(r, (UiColor){0x16, 0x1a, 0x08, 0x90});
    bevel(r, p, (UiColor){0xb6, 0xb8, 0x7a, 0x90}, (UiColor){0x08, 0x0a, 0x02, 0xc0}, true);
}

static void focus_ring(SDL_FRect r)
{
    float p = gpx();
    SDL_FRect ring = inset(r, -2 * p);
    UiColor c = {0xff, 0xe0, 0x70, 0xff};
    fill((SDL_FRect){ring.x, ring.y, ring.w, p}, c);
    fill((SDL_FRect){ring.x, ring.y + ring.h - p, ring.w, p}, c);
    fill((SDL_FRect){ring.x, ring.y, p, ring.h}, c);
    fill((SDL_FRect){ring.x + ring.w - p, ring.y, p, ring.h}, c);
}

bool ui_button(float x, float y, float w, float h, const char *label, UiButtonStyle style)
{
#define IN(px, py) ((px) >= x && (px) < x + w && (py) >= y && (py) < y + h)
    bool dead = blocked || disabled;
    int id = dead ? -1 : nbuttons++;
    bool hover = !dead && IN(mouse_x, mouse_y);
    bool pressed = hover && held && IN(down_x, down_y);
    bool hit = !dead && !consumed && ((released && IN(down_x, down_y) && IN(up_x, up_y)) || activated == id);
    consumed = consumed || hit;
#undef IN
    if (hover)
        over_button = true;

    /* drawn like the game's: thin gold rim lit at the top left, bronze face */
    SDL_FRect r = rect(x, y, w, h);
    float p = gpx();
    fill((SDL_FRect){r.x + 2 * p, r.y + 3 * p, r.w, r.h}, (UiColor){0, 0, 0, 0x60});
    fill(r, (UiColor){0x1a, 0x10, 0x04, 0xff});
    SDL_FRect rim = inset(r, p);
    textured(tex_gold, rim, x * 3 + y, y, TEX_W, 64);
    bevel(rim, p, (UiColor){0xfc, 0xe8, 0xa8, 0xff}, (UiColor){0x50, 0x34, 0x0c, 0xff}, pressed);
    SDL_FRect face = inset(rim, 2 * p);
    if (disabled)
        fill(face, (UiColor){0x50, 0x4a, 0x40, 0xff});
    else
        textured(style == BUTTON_RED ? tex_red : tex_bronze, face, x * 7 + y * 3, y * 2, TEX_W, 64);
    if (!disabled)
        gradient((SDL_FRect){face.x, face.y, face.w, face.h * 0.55f}, (UiColor){0xff, 0xf0, 0xc8, pressed ? 0x08 : 0x28},
                 (UiColor){0xff, 0xf0, 0xc8, 0x00});
    if (hover && !pressed)
        fill(face, (UiColor){0xff, 0xe8, 0xa0, 0x22});

    Font *ft = &fonts[FONT_BUTTON];
    float tw = run(ft, 0, 0, UI_TEXT, UI_TEXT, 0, 1, label, false);
    float push = pressed ? p : 0;
    float tx = roundf(r.x + (r.w - tw) / 2 + push);
    float base = roundf(r.y + r.h / 2 + ft->size * scale * 0.36f + push);
    shadowed(ft, tx, base, disabled ? UI_MUTED : UI_TEXT, disabled ? UI_MUTED : UI_TEXT, 0, 1, label);
    if (show_focus && focus == id)
        focus_ring(r);
    return hit;
}

bool ui_checkbox(float x, float y, float w, const char *label, bool *on)
{
    const float box = 20;
    float lh = ui_line_height(FONT_BODY);
    float h = SDL_max(box, lh);
#define IN(px, py) ((px) >= x && (px) < x + w && (py) >= y && (py) < y + h)
    bool dead = blocked || disabled;
    int id = dead ? -1 : nbuttons++;
    bool hover = !dead && IN(mouse_x, mouse_y);
    bool hit = !dead && !consumed && ((released && IN(down_x, down_y) && IN(up_x, up_y)) || activated == id);
    consumed = consumed || hit;
#undef IN
    if (hover)
        over_button = true;
    if (hit)
        *on = !*on;
    float by = y + (h - box) / 2;
    SDL_FRect r = rect(x, by, box, box);
    float p = gpx();
    /* the game's ticks: a gold square, sunk into the stone, filled when on */
    fill(r, (UiColor){0x1a, 0x10, 0x04, 0xff});
    SDL_FRect rim = inset(r, p);
    textured(tex_gold, rim, x, by, TEX_W, 64);
    SDL_FRect inside = inset(rim, 2 * p);
    fill(inside, (UiColor){0x14, 0x10, 0x06, 0xff});
    bevel(inside, p, (UiColor){0xe8, 0xcc, 0x7c, 0xff}, (UiColor){0x00, 0x00, 0x00, 0xff}, true);
    SDL_FRect mark = inset(inside, 3 * p);
    if (*on && !disabled)
        gradient(mark, (UiColor){0xff, 0xf0, 0xa0, 0xff}, (UiColor){0xe0, 0x8a, 0x18, 0xff});
    else if (*on)
        fill(mark, UI_MUTED);
    else if (hover)
        fill(mark, (UiColor){0xff, 0xd2, 0x5a, 0x50});
    ui_text(FONT_BODY, x + box + 10, y + (h - lh) / 2, ink ? UI_INK : disabled ? UI_MUTED : UI_TEXT, label);
    if (show_focus && focus == id)
        focus_ring(r);
    return hit;
}

void ui_progress(float x, float y, float w, float h, float fraction)
{
    SDL_FRect r = rect(x, y, w, h);
    float p = gpx();
    fill(r, (UiColor){0x1a, 0x10, 0x04, 0xff});
    SDL_FRect rim = inset(r, p);
    textured(tex_gold, rim, x, y, TEX_W, 64);
    SDL_FRect track = inset(rim, 2 * p);
    fill(track, (UiColor){0x10, 0x0c, 0x04, 0xff});
    SDL_FRect bar = inset(track, p);
    if (fraction >= 0) {
        bar.w = roundf(bar.w * SDL_min(fraction, 1.f));
    } else {
        /* no end known: a piece of bar swings from side to side */
        float t = SDL_GetTicks() / 1000.f, full = bar.w;
        bar.w = roundf(full * 0.25f);
        bar.x = roundf(bar.x + (full - bar.w) * (0.5f - 0.5f * cosf(t * 2.5f)));
    }
    if (bar.w > 0)
        gradient(bar, (UiColor){0xff, 0xec, 0x9a, 0xff}, (UiColor){0xc0, 0x74, 0x10, 0xff});
}

void ui_begin(void)
{
    nbuttons = 0;
    over_button = false;
    blocked = false;
    disabled = false;
    ink = false;
    SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0xff);
    SDL_RenderClear(renderer);
    /* the rock fills the whole window, past the design's edges */
    int pw, ph;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    if (tex_rock)
        SDL_RenderTexture(renderer, tex_rock, NULL, &(SDL_FRect){0, 0, (float)pw, (float)ph});
    /* darker at the edges, as the game's menus vignette */
    float e = 60 * scale;
    gradient((SDL_FRect){0, 0, (float)pw, e}, (UiColor){0, 0, 0, 0x90}, (UiColor){0, 0, 0, 0});
    gradient((SDL_FRect){0, ph - e, (float)pw, e}, (UiColor){0, 0, 0, 0}, (UiColor){0, 0, 0, 0xa0});
}

bool ui_end(void)
{
    /* input handled this frame may have changed parts already drawn */
    bool again = released || activated >= 0 || nkeys > 0;
    flush();
    if (shot_path[0])
        save_shot();
    SDL_RenderPresent(renderer);
    if (over_button != hand_shown) {
        SDL_SetCursor(over_button ? hand_cursor : arrow_cursor);
        hand_shown = over_button;
    }
    if (nbuttons != last_nbuttons)
        focus = -1;               /* another page */
    last_nbuttons = nbuttons;
    released = false;
    consumed = false;
    activated = -1;
    nkeys = 0;
    return again;
}
