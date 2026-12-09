#define _POSIX_C_SOURCE 200809L
#include "mc_ui.h"
#include "mc_ai_avatar.h"
#include "mc_font.h"
#include "mc_island_sprites.h"
#include "mc_learn.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---------- Palette (0xAARRGGBB) ---------- */
#define C_BG_DARK    0xFF0C141Au
#define C_BG_CARD    0xFF16242Fu
#define C_BG_CARD_HI 0xFF1F3544u
#define C_BG_SLOT    0xFF131E27u
#define C_BORDER_DK  0xFF080E13u
#define C_BORDER_LT  0xFF334C5Eu
#define C_CYAN      0xFF1EE8E0u
#define C_CYAN_MID  0xFF1098A6u
#define C_CYAN_DIM  0xFF0D4454u
#define C_GRASS      0xFF5AC54Fu
#define C_GOLD       0xFFFFD23Fu
#define C_PURPLE     0xFFCE4EFFu
#define C_BLUE       0xFF3EA6FFu
#define C_RED        0xFFFF4252u
#define C_PINK       0xFFFF88BCu
#define C_ORANGE     0xFFF48824u
#define C_WHITE      0xFFF4F8FCu
#define C_GRAY       0xFF90A4B4u
#define C_DIM        0xFF566876u

/* 3-tier kid-readable font scale: 24px min, 28px cards/buttons, 36px hero */
#define FONT_24 0
#define FONT_28 1
#define FONT_36 2

static inline uint32_t blend_px(uint32_t dst, uint32_t src, uint8_t alpha) {
    if (alpha == 0) return dst;
    if (alpha == 255) return src;
    uint32_t dr = (dst >> 16) & 0xFF, dg = (dst >> 8) & 0xFF, db = dst & 0xFF;
    uint32_t sr = (src >> 16) & 0xFF, sg = (src >> 8) & 0xFF, sb = src & 0xFF;
    uint32_t a = alpha, ia = 255 - alpha;
    uint32_t r = (sr * a + dr * ia) / 255;
    uint32_t g = (sg * a + dg * ia) / 255;
    uint32_t b = (sb * a + db * ia) / 255;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void put_px(uint32_t *fb, int x, int y, uint32_t col) {
    if ((unsigned)x >= MC_FB_W || (unsigned)y >= MC_FB_H) return;
    uint8_t a = (uint8_t)(col >> 24);
    if (a == 255) fb[y * MC_FB_W + x] = col;
    else if (a > 0) fb[y * MC_FB_W + x] = blend_px(fb[y * MC_FB_W + x], col, a);
}

static void fill_rect(uint32_t *fb, int x, int y, int w, int h, uint32_t col) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > MC_FB_W ? MC_FB_W : x + w;
    int y1 = y + h > MC_FB_H ? MC_FB_H : y + h;
    uint8_t a = (uint8_t)(col >> 24);
    for (int py = y0; py < y1; py++) {
        uint32_t *row = fb + py * MC_FB_W;
        if (a == 255) {
            for (int px = x0; px < x1; px++) row[px] = col;
        } else {
            for (int px = x0; px < x1; px++) row[px] = blend_px(row[px], col, a);
        }
    }
}

static void draw_mc_panel(uint32_t *fb, int x, int y, int w, int h,
                          uint32_t fill, uint32_t border, bool selected) {
    fill_rect(fb, x, y, w, h, C_BORDER_DK);
    fill_rect(fb, x + 2, y + 2, w - 4, h - 4, border);
    int pad = selected ? 6 : 4;
    fill_rect(fb, x + pad, y + pad, w - pad * 2, h - pad * 2, fill);
    fill_rect(fb, x + pad, y + pad, w - pad * 2, 2, blend_px(fill, C_WHITE, selected ? 75 : 32));
    fill_rect(fb, x + pad, y + pad, 2, h - pad * 2, blend_px(fill, C_WHITE, selected ? 58 : 22));
    fill_rect(fb, x + pad, y + h - pad - 2, w - pad * 2, 2, C_BORDER_DK);
}

static void draw_circle_ring(uint32_t *fb, int cx, int cy, int r, int thick, uint32_t col) {
    int r_in = r - thick;
    if (r_in < 0) r_in = 0;
    int r_in2 = r_in * r_in;
    int r_out2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 >= r_in2 && d2 <= r_out2) put_px(fb, cx + dx, cy + dy, col);
        }
    }
}

static void draw_circle_arc(uint32_t *fb, int cx, int cy, int r, int thick, float frac_0_1, uint32_t col) {
    if (frac_0_1 <= 0.005f) return;
    if (frac_0_1 > 1.0f) frac_0_1 = 1.0f;
    float max_ang = frac_0_1 * (float)(2.0 * M_PI);
    int r_in = r - thick;
    if (r_in < 0) r_in = 0;
    int r_in2 = r_in * r_in;
    int r_out2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 < r_in2 || d2 > r_out2) continue;
            float a = atan2f((float)dx, (float)(-dy));
            if (a < 0.0f) a += (float)(2.0 * M_PI);
            if (a <= max_ang) put_px(fb, cx + dx, cy + dy, col);
        }
    }
}

static void draw_filled_circle(uint32_t *fb, int cx, int cy, int r, uint32_t col) {
    int r2 = r * r;
    for (int dy = -r; dy <= r; dy++) {
        for (int dx = -r; dx <= r; dx++) {
            if (dx * dx + dy * dy <= r2) put_px(fb, cx + dx, cy + dy, col);
        }
    }
}

static void draw_line(uint32_t *fb, int x0, int y0, int x1, int y1, int thick, uint32_t col) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        fill_rect(fb, x0 - thick / 2, y0 - thick / 2, thick, thick, col);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Crisp 9x8 pixel heart scaled by 3 (27x24 px) for Stealth 3-strike game */
static void draw_mc_heart(uint32_t *fb, int x0, int y0, bool filled) {
    static const char *H[8] = {
        ".KK...KK.",
        "KRRK.KRRK",
        "KRWRKRRRK",
        "KRRRRRRRK",
        ".KRRRRRK.",
        "..KRRRK..",
        "...KRK...",
        "....K....",
    };
    const int sc = 3;
    for (int r = 0; r < 8; r++) {
        for (int c = 0; c < 9; c++) {
            char ch = H[r][c];
            if (ch == '.') continue;
            uint32_t col = C_BORDER_DK;
            if (ch == 'R') col = filled ? C_RED : 0xFF22303Cu;
            else if (ch == 'W') col = filled ? C_WHITE : 0xFF2E3E4Cu;
            fill_rect(fb, x0 + c * sc, y0 + r * sc, sc, sc, col);
        }
    }
}

static const char *brightness_short_name(int lvl) {
    static const char *kShort[MC_BRIGHT_LEVELS] = { "夜灯", "柔和", "日常", "明亮" };
    if (lvl < 0 || lvl >= MC_BRIGHT_LEVELS) return kShort[2];
    return kShort[lvl];
}

static const char *brightness_full_name(int lvl) {
    static const char *kFull[MC_BRIGHT_LEVELS] = { "护眼夜灯", "柔和室内", "标准日常", "户外明亮" };
    if (lvl < 0 || lvl >= MC_BRIGHT_LEVELS) return kFull[2];
    return kFull[lvl];
}

static void draw_pill_btn(uint32_t *fb, int x, int y, int w, int h, uint32_t fill, uint32_t border) {
    fill_rect(fb, x, y, w, h, border);
    fill_rect(fb, x + 1, y + 1, w - 2, h - 2, fill);
    fill_rect(fb, x + 1, y + 1, w - 2, 1, blend_px(fill, C_WHITE, 45));
}

/* Crisp 12x12 pixel crescent moon (level 0 night lamp) or sun (levels 1..3) */
static void draw_bright_icon(uint32_t *fb, int x0, int y0, int sc, int lvl) {
    static const char *MOON_12[12] = {
        "....YYYY....",
        "..YYWWYY....",
        ".YWWYY....S.",
        ".YWWY....SSS",
        "YWWY......S.",
        "YWWY........",
        "YWWY........",
        "YWWY........",
        ".YWWY.....Y.",
        ".YWWYY..YYY.",
        "..YYWWYYYY..",
        "....YYYY....",
    };
    static const char *SUN_12[12] = {
        ".....YY.....",
        ".Y...YY...Y.",
        "..Y.YYYY.Y..",
        "...YWWWWY...",
        "..YWWWWWWY..",
        "YYYWWWWWWYYY",
        "YYYWWWWWWYYY",
        "..YWWWWWWY..",
        "...YWWWWY...",
        "..Y.YYYY.Y..",
        ".Y...YY...Y.",
        ".....YY.....",
    };
    const char **bm = (lvl <= 0) ? MOON_12 : SUN_12;
    uint32_t c_y = (lvl <= 0) ? 0xFFE8A438u : (lvl == 1) ? C_CYAN : (lvl == 2) ? C_ORANGE : C_GOLD;
    uint32_t c_w = (lvl <= 0) ? C_GOLD      : (lvl == 1) ? 0xFFD8F8F4u : (lvl == 2) ? C_GOLD : C_WHITE;
    uint32_t c_s = C_WHITE;
    for (int r = 0; r < 12; r++) {
        for (int c = 0; c < 12; c++) {
            char ch = bm[r][c];
            if (ch == '.') continue;
            uint32_t col = (ch == 'W') ? c_w : (ch == 'S') ? c_s : c_y;
            fill_rect(fb, x0 + c * sc, y0 + r * sc, sc, sc, col);
        }
    }
}

/* Crisp 12x12 pixel keycap + sound waves (on) / red mute X (off) for Key Sound setting */
static void draw_keysound_icon(uint32_t *fb, int x0, int y0, int sc, bool on) {
    static const char *KEY_ON_12[12] = {
        "............",
        ".........C..",
        "KKKKKK....C.",
        "KBBBBBK.C..C",
        "KBWWWBK..C.C",
        "KBWWWBK..C.C",
        "KBBBBBK..C.C",
        "KDDDDDK.C..C",
        "KKKKKK....C.",
        ".........C..",
        "............",
        "............",
    };
    static const char *KEY_OFF_12[12] = {
        "............",
        "............",
        "KKKKKK......",
        "KDDDDDK.....",
        "KDGGGDK.R..R",
        "KDGGGDK..RR.",
        "KDDDDDK..RR.",
        "KDDDDDK.R..R",
        "KKKKKK......",
        "............",
        "............",
        "............",
    };
    const char **bm = on ? KEY_ON_12 : KEY_OFF_12;
    for (int r = 0; r < 12; r++) {
        for (int c = 0; c < 12; c++) {
            char ch = bm[r][c];
            if (ch == '.') continue;
            uint32_t col = C_BORDER_DK;
            if (ch == 'B') col = C_CYAN_MID;
            else if (ch == 'W') col = C_WHITE;
            else if (ch == 'C') col = C_CYAN;
            else if (ch == 'D') col = 0xFF2B3E4Cu;
            else if (ch == 'G') col = C_GRAY;
            else if (ch == 'R') col = C_RED;
            fill_rect(fb, x0 + c * sc, y0 + r * sc, sc, sc, col);
        }
    }
}

static void draw_sprite16(uint32_t *fb, const uint32_t *sp, int x0, int y0, int scale, bool silhouette) {
    for (int sy = 0; sy < 16; sy++) {
        for (int sx = 0; sx < 16; sx++) {
            uint32_t c = sp[sy * 16 + sx];
            if ((c >> 24) == 0) continue;
            if (silhouette) c = 0xFF344F65u;
            fill_rect(fb, x0 + sx * scale, y0 + sy * scale, scale, scale, c);
        }
    }
}

/* Smooth true-color 0xAARRGGBB image blitter (used for HD circular AI Buddy portrait) */
static void draw_argb_img(uint32_t *fb, const uint32_t *img, int w, int h, int x0, int y0) {
    for (int sy = 0; sy < h; sy++) {
        int dy = y0 + sy;
        if ((unsigned)dy >= MC_FB_H) continue;
        uint32_t *row = fb + dy * MC_FB_W;
        const uint32_t *srow = img + sy * w;
        for (int sx = 0; sx < w; sx++) {
            int dx = x0 + sx;
            if ((unsigned)dx >= MC_FB_W) continue;
            uint32_t c = srow[sx];
            uint8_t a = (uint8_t)(c >> 24);
            if (a == 0) continue;
            if (a == 255) row[dx] = c;
            else row[dx] = blend_px(row[dx], c, a);
        }
    }
}

/* ---------- UTF-8 Text Rendering (24 / 28 / 36 px + Optional GB2312 CJK Pack) ---------- */
static McGlyph *g_ext24_glyphs = NULL;
static int      g_ext24_count = 0;
static uint8_t *g_ext24_data = NULL;

static uint32_t read_u32_le(const uint8_t *b) {
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

bool mc_ui_load_ext_font(const char *path) {
    if (!path || !path[0]) return false;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t hdr[12];
    if (fread(hdr, 1, 12, f) != 12) { fclose(f); return false; }
    uint32_t magic = read_u32_le(hdr + 0);
    uint32_t count = read_u32_le(hdr + 4);
    uint32_t blob_bytes = read_u32_le(hdr + 8);
    if (magic != 0x3146434Du || count == 0 || count > 30000 || blob_bytes == 0 || blob_bytes > 16u * 1024u * 1024u) {
        fclose(f);
        return false;
    }

    uint8_t *raw_idx = (uint8_t *)malloc((size_t)count * 12u);
    McGlyph *glyphs = (McGlyph *)malloc((size_t)count * sizeof(McGlyph));
    uint8_t *blob = (uint8_t *)malloc((size_t)blob_bytes);
    if (!raw_idx || !glyphs || !blob) {
        free(raw_idx); free(glyphs); free(blob); fclose(f);
        return false;
    }
    if (fread(raw_idx, 1, (size_t)count * 12u, f) != (size_t)count * 12u ||
        fread(blob, 1, (size_t)blob_bytes, f) != (size_t)blob_bytes) {
        free(raw_idx); free(glyphs); free(blob); fclose(f);
        return false;
    }
    fclose(f);

    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *e = raw_idx + (size_t)i * 12u;
        uint32_t cp = read_u32_le(e + 0);
        if (i > 0 && cp <= glyphs[i - 1].cp) {
            free(raw_idx); free(glyphs); free(blob);
            return false; /* Reject unsorted/corrupt font index before binary search */
        }
        uint8_t w = e[4];
        uint8_t h = e[5];
        uint8_t adv = e[6];
        uint32_t off = read_u32_le(e + 8);
        if ((uint64_t)off + (uint64_t)w * (uint64_t)h > (uint64_t)blob_bytes) {
            w = 0; h = 0; off = 0;
        }
        glyphs[i].cp = cp;
        glyphs[i].adv = adv;
        glyphs[i].w = w;
        glyphs[i].h = h;
        glyphs[i].offset = off;
    }
    free(raw_idx);

    free(g_ext24_glyphs);
    free(g_ext24_data);
    g_ext24_glyphs = glyphs;
    g_ext24_count = (int)count;
    g_ext24_data = blob;
    fprintf(stderr, "ui: loaded ext CJK font %s (%d glyphs, %u bytes)\n", path, g_ext24_count, blob_bytes);
    return true;
}

static const McGlyph *bsearch_glyph(const McGlyph *arr, int count, uint32_t cp) {
    int lo = 0, hi = count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (arr[mid].cp == cp) return &arr[mid];
        if (arr[mid].cp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

static const McGlyph *find_glyph(uint32_t cp, int sz_idx, const uint8_t **data_out) {
    const McGlyph *g = NULL;
    if (sz_idx >= FONT_36) {
        g = bsearch_glyph(MC_FONT36_GLYPHS, MC_FONT36_COUNT, cp);
        if (g) { *data_out = MC_FONT36_DATA; return g; }
    } else if (sz_idx == FONT_28) {
        g = bsearch_glyph(MC_FONT28_GLYPHS, MC_FONT28_COUNT, cp);
        if (g) { *data_out = MC_FONT28_DATA; return g; }
    }
    g = bsearch_glyph(MC_FONT24_GLYPHS, MC_FONT24_COUNT, cp);
    if (g) { *data_out = MC_FONT24_DATA; return g; }
    if (g_ext24_glyphs && g_ext24_count > 0 && g_ext24_data) {
        g = bsearch_glyph(g_ext24_glyphs, g_ext24_count, cp);
        if (g) { *data_out = g_ext24_data; return g; }
    }
    return NULL;
}

static uint32_t next_utf8(const char **s) {
    const uint8_t *p = (const uint8_t *)(*s);
    if (!*p) return 0;
    uint32_t cp = 0;
    if (*p < 0x80) { cp = p[0]; *s += 1; }
    else if ((*p & 0xE0) == 0xC0 && p[1]) {
        cp = ((uint32_t)(p[0] & 0x1F) << 6) | (p[1] & 0x3F); *s += 2;
    } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
        cp = ((uint32_t)(p[0] & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F); *s += 3;
    } else if ((*p & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
        cp = ((uint32_t)(p[0] & 0x07) << 18) | ((uint32_t)(p[1] & 0x3F) << 12) | ((uint32_t)(p[2] & 0x3F) << 6) | (p[3] & 0x3F); *s += 4;
    } else {
        cp = '?'; *s += 1;
    }
    return cp;
}

static int measure_text(const char *str, int sz_idx) {
    int w = 0;
    const char *p = str;
    int fallback = (sz_idx >= FONT_36) ? 20 : (sz_idx == FONT_28 ? 16 : 14);
    while (*p) {
        uint32_t cp = next_utf8(&p);
        const uint8_t *blob = NULL;
        const McGlyph *g = find_glyph(cp, sz_idx, &blob);
        w += g ? g->adv : fallback;
    }
    return w;
}

static void draw_text_raw(uint32_t *fb, int x, int y, const char *str, uint32_t col, int sz_idx, bool shadow) {
    const char *p = str;
    int cx = x;
    int fallback = (sz_idx >= FONT_36) ? 20 : (sz_idx == FONT_28 ? 16 : 14);
    while (*p) {
        uint32_t cp = next_utf8(&p);
        const uint8_t *blob = NULL;
        const McGlyph *g = find_glyph(cp, sz_idx, &blob);
        if (!g) { cx += fallback; continue; }
        int y_off = (sz_idx >= FONT_36 && g->h <= 24) ? 6 : (sz_idx == FONT_28 && g->h <= 24) ? 2 : 0;
        const uint8_t *bm = blob + g->offset;
        for (int gy = 0; gy < g->h; gy++) {
            for (int gx = 0; gx < g->w; gx++) {
                uint8_t a = bm[gy * g->w + gx];
                if (a < 20) continue;
                if (shadow) {
                    int sx = cx + gx + 2, sy = y + y_off + gy + 2;
                    if ((unsigned)sx < MC_FB_W && (unsigned)sy < MC_FB_H) {
                        fb[sy * MC_FB_W + sx] = blend_px(fb[sy * MC_FB_W + sx], 0xFF04080Cu, (uint8_t)(a * 3 / 4));
                    }
                }
                int px = cx + gx, py = y + y_off + gy;
                if ((unsigned)px < MC_FB_W && (unsigned)py < MC_FB_H) {
                    fb[py * MC_FB_W + px] = blend_px(fb[py * MC_FB_W + px], col, a);
                }
            }
        }
        cx += g->adv;
    }
}

/* Smooth compact scaled UTF-8 renderer (num/den of FONT_24, e.g. 2/3 -> 16px, 5/6 -> 20px) for 2D Island HUD */
static void draw_text_compact(uint32_t *fb, int x, int y, const char *str, uint32_t col,
                              int num, int den, bool centered, bool shadow) {
    if (!str || !str[0] || num <= 0 || den <= 0) return;
    int total_w = 0;
    const char *p = str;
    while (*p) {
        uint32_t cp = next_utf8(&p);
        const uint8_t *blob = NULL;
        const McGlyph *g = find_glyph(cp, FONT_24, &blob);
        int adv = g ? g->adv : 14;
        total_w += (adv * num + den / 2) / den;
    }
    int cx = centered ? (x - total_w / 2) : x;
    p = str;
    while (*p) {
        uint32_t cp = next_utf8(&p);
        const uint8_t *blob = NULL;
        const McGlyph *g = find_glyph(cp, FONT_24, &blob);
        if (!g) { cx += (14 * num + den / 2) / den; continue; }
        const uint8_t *bm = blob + g->offset;
        int dw = (g->w * num + den / 2) / den;
        int dh = (g->h * num + den / 2) / den;
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        for (int dy = 0; dy < dh; dy++) {
            int sy = (dy * g->h) / dh;
            for (int dx = 0; dx < dw; dx++) {
                int sx = (dx * g->w) / dw;
                uint8_t a = bm[sy * g->w + sx];
                if (a < 32) continue;
                if (shadow) {
                    int px_s = cx + dx + 1, py_s = y + dy + 1;
                    if ((unsigned)px_s < MC_FB_W && (unsigned)py_s < MC_FB_H) {
                        fb[py_s * MC_FB_W + px_s] = blend_px(fb[py_s * MC_FB_W + px_s], 0xFF0A0604u, (uint8_t)(a * 2 / 3));
                    }
                }
                int px = cx + dx, py = y + dy;
                if ((unsigned)px < MC_FB_W && (unsigned)py < MC_FB_H) {
                    fb[py * MC_FB_W + px] = blend_px(fb[py * MC_FB_W + px], col, a);
                }
            }
        }
        cx += (g->adv * num + den / 2) / den;
    }
}

static void draw_text(uint32_t *fb, int x, int y, const char *str, uint32_t col, int sz_idx) {
    draw_text_raw(fb, x, y, str, col, sz_idx, true);
}

static bool all_in_font28(const char *str) {
    const char *p = str;
    while (*p) {
        uint32_t cp = next_utf8(&p);
        if (!bsearch_glyph(MC_FONT28_GLYPHS, MC_FONT28_COUNT, cp)) return false;
    }
    return true;
}

/* Gracefully clips long dynamic UTF-8 text (playlists/songs/artists) to max_w with ".." */
static void clip_utf8_to_width(const char *str, int sz_idx, int max_w, char *out, size_t out_sz) {
    if (!str || !str[0] || out_sz < 4) { if (out_sz > 0) out[0] = '\0'; return; }
    if (measure_text(str, sz_idx) <= max_w) {
        snprintf(out, out_sz, "%s", str);
        return;
    }
    int ew = measure_text("..", sz_idx);
    int limit = max_w - ew;
    if (limit < 0) limit = 0;
    int fallback = (sz_idx >= FONT_36) ? 20 : (sz_idx == FONT_28 ? 16 : 14);
    const char *p = str;
    int w = 0;
    size_t keep = 0;
    while (*p) {
        const char *prev = p;
        uint32_t cp = next_utf8(&p);
        const uint8_t *blob = NULL;
        const McGlyph *g = find_glyph(cp, sz_idx, &blob);
        int adv = g ? g->adv : fallback;
        size_t clen = (size_t)(p - prev);
        if (w + adv > limit || keep + clen + 3 >= out_sz) break;
        w += adv;
        keep += clen;
    }
    memcpy(out, str, keep);
    out[keep] = '.';
    out[keep + 1] = '.';
    out[keep + 2] = '\0';
}

static void draw_text_clip(uint32_t *fb, int x, int y, const char *str, uint32_t col, int sz_idx, int max_w) {
    char buf[128];
    clip_utf8_to_width(str, sz_idx, max_w, buf, sizeof(buf));
    draw_text_raw(fb, x, y, buf, col, sz_idx, true);
}

static void draw_text_center_clip(uint32_t *fb, int cx, int y, const char *str, uint32_t col, int sz_idx, int max_w) {
    char buf[128];
    clip_utf8_to_width(str, sz_idx, max_w, buf, sizeof(buf));
    int w = measure_text(buf, sz_idx);
    draw_text_raw(fb, cx - w / 2, y, buf, col, sz_idx, true);
}

static void draw_text_center_clean(uint32_t *fb, int cx, int y, const char *str, uint32_t col, int sz_idx, bool shadow) {
    int w = measure_text(str, sz_idx);
    draw_text_raw(fb, cx - w / 2, y, str, col, sz_idx, shadow);
}

static void draw_text_center(uint32_t *fb, int cx, int y, const char *str, uint32_t col, int sz_idx) {
    draw_text_center_clean(fb, cx, y, str, col, sz_idx, true);
}

/* Centered text that tightens spacing by 2px for 4-char cards, or smoothly scales down for 5+ chars! */
static void draw_text_center_fit(uint32_t *fb, int cx, int y, const char *str, uint32_t col, int sz_idx, int max_w) {
    int w = measure_text(str, sz_idx);
    if (w <= max_w) {
        draw_text(fb, cx - w / 2, y, str, col, sz_idx);
        return;
    }
    int tw = 0, ng = 0;
    const char *p = str;
    int fallback = (sz_idx >= FONT_36) ? 20 : (sz_idx == FONT_28 ? 16 : 14);
    while (*p) {
        uint32_t cp = next_utf8(&p);
        const uint8_t *blob = NULL;
        const McGlyph *g = find_glyph(cp, sz_idx, &blob);
        int adv = g ? g->adv : fallback;
        tw += (ng > 0 && adv > 16) ? (adv - 2) : adv;
        ng++;
    }
    if (tw <= max_w + 4) {
        int cur_x = cx - tw / 2;
        p = str;
        while (*p) {
            uint32_t cp = next_utf8(&p);
            const uint8_t *blob = NULL;
            const McGlyph *g = find_glyph(cp, sz_idx, &blob);
            if (!g) { cur_x += fallback; continue; }
            const uint8_t *bm = blob + g->offset;
            for (int gy = 0; gy < g->h; gy++) {
                for (int gx = 0; gx < g->w; gx++) {
                    uint8_t a = bm[gy * g->w + gx];
                    if (a < 20) continue;
                    int sx = cur_x + gx + 1, sy = y + gy + 1;
                    if ((unsigned)sx < MC_FB_W && (unsigned)sy < MC_FB_H) {
                        fb[sy * MC_FB_W + sx] = blend_px(fb[sy * MC_FB_W + sx], 0xFF04080Cu, (uint8_t)(a * 3 / 4));
                    }
                    int px = cur_x + gx, py = y + gy;
                    if ((unsigned)px < MC_FB_W && (unsigned)py < MC_FB_H) {
                        fb[py * MC_FB_W + px] = blend_px(fb[py * MC_FB_W + px], col, a);
                    }
                }
            }
            cur_x += (g->adv > 16) ? (g->adv - 2) : g->adv;
        }
        return;
    }
    /* Smooth scaled fit for 4-5 char labels inside 100px cards */
    float sc = (float)max_w / (float)(w > 0 ? w : 1);
    if (sc < 0.62f) sc = 0.62f;
    if (sc > 0.92f) sc = 0.92f;
    int sw = (int)((float)w * sc + 0.5f);
    int y_off = (int)((1.0f - sc) * 10.0f);
    float cur_xf = (float)(cx - sw / 2);
    p = str;
    while (*p) {
        uint32_t cp = next_utf8(&p);
        const uint8_t *blob = NULL;
        const McGlyph *g = find_glyph(cp, sz_idx, &blob);
        if (!g) { cur_xf += (float)fallback * sc; continue; }
        const uint8_t *bm = blob + g->offset;
        int dw = (int)((float)g->w * sc + 0.5f);
        int dh = (int)((float)g->h * sc + 0.5f);
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        int bx = (int)(cur_xf + 0.5f);
        for (int dy = 0; dy < dh; dy++) {
            int sy0 = (dy * g->h) / dh;
            if (sy0 >= g->h) sy0 = g->h - 1;
            for (int dx = 0; dx < dw; dx++) {
                int sx0 = (dx * g->w) / dw;
                if (sx0 >= g->w) sx0 = g->w - 1;
                uint8_t a = bm[sy0 * g->w + sx0];
                if (a < 24) continue;
                int px = bx + dx, py = y + y_off + dy;
                if ((unsigned)(px + 1) < MC_FB_W && (unsigned)(py + 1) < MC_FB_H) {
                    fb[(py + 1) * MC_FB_W + (px + 1)] = blend_px(fb[(py + 1) * MC_FB_W + (px + 1)], 0xFF04080Cu, (uint8_t)(a * 3 / 4));
                }
                if ((unsigned)px < MC_FB_W && (unsigned)py < MC_FB_H) {
                    fb[py * MC_FB_W + px] = blend_px(fb[py * MC_FB_W + px], col, a);
                }
            }
        }
        cur_xf += (float)g->adv * sc;
    }
}

/* 2x giant hero text renderer (~72px tall!) for Hanzi & English Phonics focus cards */
static void draw_text_2x_center(uint32_t *fb, int cx, int y, const char *str, uint32_t col) {
    int w = measure_text(str, FONT_36) * 2;
    int x = cx - w / 2;
    const char *p = str;
    while (*p) {
        uint32_t cp = next_utf8(&p);
        const uint8_t *blob = NULL;
        const McGlyph *g = find_glyph(cp, FONT_36, &blob);
        if (!g) { x += 40; continue; }
        const uint8_t *bm = blob + g->offset;
        for (int gy = 0; gy < g->h; gy++) {
            for (int gx = 0; gx < g->w; gx++) {
                uint8_t a = bm[gy * g->w + gx];
                if (a < 24) continue;
                fill_rect(fb, x + gx * 2 + 3, y + gy * 2 + 3, 2, 2,
                          ((uint32_t)(a * 3 / 4) << 24) | 0x0004080Cu);
                fill_rect(fb, x + gx * 2, y + gy * 2, 2, 2,
                          ((uint32_t)a << 24) | (col & 0x00FFFFFFu));
            }
        }
        x += g->adv * 2;
    }
}

static void draw_deepslate_bg(uint32_t *fb) {
    for (int y = 0; y < MC_FB_H; y++) {
        uint32_t *row = fb + y * MC_FB_W;
        int by = y >> 4;
        for (int x = 0; x < MC_FB_W; x++) {
            int bx = x >> 4;
            uint32_t h = (uint32_t)(bx * 374761393u + by * 668265263u);
            h = (h ^ (h >> 13)) * 1274126177u;
            int v = (h >> 28) & 3;
            uint32_t c = (v == 0) ? 0xFF0B1218u : (v == 1) ? 0xFF0E171Fu : (v == 2) ? 0xFF101B24u : 0xFF0D161Du;
            if ((x & 15) == 0 || (y & 15) == 0) c = 0xFF091015u;
            row[x] = c;
        }
    }
}

static uint32_t rarity_color(uint8_t r) {
    switch (r) {
        case 1: return C_BLUE;   /* 稀有 */
        case 2: return C_CYAN;  /* 史诗 */
        case 3: return C_GOLD;   /* 传说 */
        default: return C_GRASS; /* 经典 */
    }
}

static void mob_voice_name(int mob_index, char *out, size_t n) {
    if (mob_index < 0 || mob_index >= MC_MOB_COUNT) mob_index = 0;
    snprintf(out, n, "v_mob_%02d.wav", mob_index);
}

static void reset_stealth_game(McAppState *app, uint64_t now_ms) {
    app->stealth_phase = MC_ST_PLAYING;
    app->stealth_elapsed_ms = 0;
    app->stealth_hearts = 3;
    app->stealth_hit_until_ms = 0;
    app->stealth_cal_end_ms = now_ms + 550;
    app->stealth_noise_floor = 0.0012f;
    app->stealth_meter = 0.0f;
}

static void reset_fly_game(McAppState *app, uint64_t now_ms) {
    app->fly_phase = MC_FLY_READY;
    app->fly_y = 144.0f;
    app->fly_vy = 0.0f;
    app->fly_score = 0;
    app->fly_last_step_ms = now_ms;
    float prev_gap = 152.0f;
    for (int i = 0; i < 3; i++) {
        app->fly_pipes[i].x = 290.0f + (float)i * 178.0f;
        int delta = ((i * 37 + 19) % 68) - 34;
        float gy = prev_gap + (float)delta;
        if (gy < 110.0f) gy = 110.0f;
        if (gy > 200.0f) gy = 200.0f;
        app->fly_pipes[i].gap_y = gy;
        prev_gap = gy;
        app->fly_pipes[i].scored = false;
    }
}

static const uint32_t *fly_skin_sprite(int skin_0_3) {
    if (skin_0_3 == 1) return MC_ICON_FLY_CHICK;
    if (skin_0_3 == 2) return MC_ICON_FLY_DINO;
    if (skin_0_3 == 3) return MC_MOBS[1].sprite; /* Crystal Dragon! */
    return MC_ICON_FLY;
}

/* ---------- Reusable Particle & Pixel Fireworks Helpers ---------- */
static void spawn_particle(McAppState *app, float x, float y, float vx, float vy,
                           uint32_t color, uint32_t life_ms, const char *label, uint64_t now_ms) {
    int slot = 0;
    uint64_t oldest = UINT64_MAX;
    for (int i = 0; i < MC_MAX_PARTICLES; i++) {
        if (!app->particles[i].active) { slot = i; break; }
        if (app->particles[i].born_ms < oldest) { oldest = app->particles[i].born_ms; slot = i; }
    }
    McParticle *p = &app->particles[slot];
    p->active = true;
    p->x = x; p->y = y;
    p->vx = vx; p->vy = vy;
    p->color = color;
    p->born_ms = now_ms;
    p->life_ms = life_ms;
    p->label[0] = '\0';
    if (label) snprintf(p->label, sizeof(p->label), "%s", label);
}

void mc_ui_spawn_fireworks(McAppState *app, uint64_t now_ms) {
    static const uint32_t fw_cols[6] = { C_GOLD, C_CYAN, C_RED, C_GRASS, C_PURPLE, C_WHITE };
    app->fireworks_until_ms = now_ms + 1300;
    /* Twin side bursts frame the hero portrait / woodfish cleanly without covering center! */
    for (int i = 0; i < 12; i++) {
        bool right = (i >= 6);
        float bx = right ? 268.0f : 52.0f;
        float by = 88.0f;
        float ang = (float)(i % 6) * (6.28318f / 6.0f) + 0.3f;
        float spd = (i & 1) ? 72.0f : 48.0f;
        spawn_particle(app, bx, by, cosf(ang) * spd, sinf(ang) * spd - 16.0f,
                       fw_cols[i % 6], 1100, NULL, now_ms);
    }
}

static void render_particles(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    for (int i = 0; i < MC_MAX_PARTICLES; i++) {
        const McParticle *p = &app->particles[i];
        if (!p->active || now_ms < p->born_ms) continue;
        uint64_t age = now_ms - p->born_ms;
        if (age >= p->life_ms) continue;
        float t = (float)age / 1000.0f;
        int px = (int)(p->x + p->vx * t);
        int py = (int)(p->y + p->vy * t + (p->label[0] ? 0.0f : 42.0f * t * t));
        if (p->label[0]) {
            draw_text_center(fb, px, py, p->label, p->color, FONT_24);
        } else {
            int sz = (age < p->life_ms / 2) ? 8 : 5;
            fill_rect(fb, px - sz / 2, py - sz / 2, sz, sz, p->color);
        }
    }
}

/* ---------- Shared Icon-Only Top Bar (28 px + Brief Global Volume HUD) ---------- */
static void draw_topbar(uint32_t *fb, const McAppState *app, uint64_t now_ms) {
    fill_rect(fb, 0, 0, MC_FB_W, 28, 0xFF091117u);
    fill_rect(fb, 0, 27, MC_FB_W, 1, C_CYAN_DIM);

    if (app->screen == MC_SCR_HOME) {
        fill_rect(fb, 12, 6, 16, 6, C_GRASS);
        fill_rect(fb, 12, 12, 16, 10, 0xFF7B5030u);
        fill_rect(fb, 14, 12, 3, 2, C_GRASS);
        fill_rect(fb, 22, 12, 3, 3, C_GRASS);
    } else {
        /* Large tactile Back pill (48x24 visual, 68x44 hit zone!) */
        fill_rect(fb, 8, 2, 48, 24, 0xFF1A2D3Au);
        fill_rect(fb, 8, 2, 48, 2, C_CYAN_MID);
        fill_rect(fb, 8, 24, 48, 2, C_BORDER_DK);
        draw_sprite16(fb, MC_ICON_BACK, 24, 6, 1, false);
    }

    if (now_ms < app->vol_hud_until_ms) {
        fill_rect(fb, 68, 4, 150, 20, 0xFF102430u);
        draw_sprite16(fb, MC_ICON_SPEAKER, 74, 6, 1, false);
        int fillw = (app->hw.volume_pct * 102) / 80;
        if (fillw > 102) fillw = 102;
        if (fillw < 0) fillw = 0;
        fill_rect(fb, 98, 9, 102, 10, 0xFF1E3240u);
        if (app->hw.volume_pct == 0) {
            fill_rect(fb, 98, 9, 8, 10, C_RED);
        } else {
            fill_rect(fb, 98, 9, fillw < 4 ? 4 : fillw, 10,
                      (app->hw.volume_pct >= 80) ? C_GOLD : C_CYAN);
        }
    } else {
        if (app->col.stats.learn_stars > 0 &&
            (app->screen == MC_SCR_HOME || app->screen == MC_SCR_ENGLISH ||
             app->screen == MC_SCR_MATH || app->screen == MC_SCR_HANZI ||
             app->screen == MC_SCR_FLY || app->screen == MC_SCR_STORY)) {
            draw_sprite16(fb, MC_ICON_GEM, 76, 6, 1, false);
            char sbuf[16];
            snprintf(sbuf, sizeof(sbuf), "%d", app->col.stats.learn_stars);
            draw_text(fb, 96, 2, sbuf, C_GRASS, FONT_24);
        }
        if (app->screen == MC_SCR_HOME) {
            /* One-tap Night-Lamp / 4-level Brightness quick toggle (x=144..198, zero overlap!) */
            int bl = app->col.stats.brightness_level;
            if (bl < 0 || bl >= MC_BRIGHT_LEVELS) bl = 2;
            uint32_t bfill = (bl == 0) ? 0xFF282010u : (bl == 3) ? 0xFF2E2A14u : 0xFF162834u;
            uint32_t bbdr  = (bl == 0 || bl == 3) ? C_GOLD : C_CYAN_MID;
            draw_pill_btn(fb, 144, 3, 54, 22, bfill, bbdr);
            draw_bright_icon(fb, 149, 8, 1, bl);
            for (int b = 0; b < MC_BRIGHT_LEVELS; b++) {
                int bh = 5 + b * 2;
                int bx = 166 + b * 7;
                int by = 20 - bh;
                uint32_t lit = (bl == 0) ? 0xFFE8A438u : (bl == 1) ? C_CYAN : C_GOLD;
                fill_rect(fb, bx, by, 5, bh, (b <= bl) ? lit : 0xFF223442u);
            }
        }
        if (app->bt_connected) {
            /* Crisp Bluetooth rune indicator in top bar when connected to BT speaker/car! */
            int btx = 204, bty = 6;
            fill_rect(fb, btx + 4, bty, 2, 16, C_BLUE);
            fill_rect(fb, btx + 6, bty + 2, 3, 2, C_BLUE);
            fill_rect(fb, btx + 8, bty + 4, 2, 2, C_BLUE);
            fill_rect(fb, btx + 2, bty + 4, 2, 2, C_BLUE);
            fill_rect(fb, btx + 6, bty + 7, 3, 2, C_BLUE);
            fill_rect(fb, btx + 8, bty + 10, 2, 2, C_BLUE);
            fill_rect(fb, btx + 2, bty + 10, 2, 2, C_BLUE);
            fill_rect(fb, btx + 6, bty + 12, 3, 2, C_BLUE);
        } else if (app->hw.headphone_in) {
            fill_rect(fb, 204, 9, 8, 2, C_GOLD);
            fill_rect(fb, 202, 11, 3, 7, C_GOLD);
            fill_rect(fb, 211, 11, 3, 7, C_GOLD);
        }
    }

    uint32_t wc = app->hw.wifi_connected ? C_CYAN : C_DIM;
    fill_rect(fb, 228, 17, 4, 4, wc);
    fill_rect(fb, 225, 13, 10, 2, wc);
    fill_rect(fb, 222, 9, 16, 2, wc);

    int bx = 250, by = 8;
    fill_rect(fb, bx, by, 54, 12, C_BORDER_DK);
    fill_rect(fb, bx + 54, by + 3, 3, 6, C_GRAY);
    int bars = (app->hw.battery_pct + 15) / 20;
    if (bars < 1) bars = 1;
    if (bars > 5) bars = 5;
    uint32_t bc = (bars <= 1) ? C_RED : (bars == 2) ? C_GOLD : C_GRASS;
    for (int i = 0; i < bars; i++) {
        fill_rect(fb, bx + 2 + i * 10, by + 2, 8, 8, bc);
    }
}

static void draw_sprite24(uint32_t *fb, const uint32_t *spr, int x, int y, int scale, bool flip_x) {
    if (!spr || scale <= 0) return;
    for (int sy = 0; sy < 24; sy++) {
        for (int sx = 0; sx < 24; sx++) {
            int rx = flip_x ? (23 - sx) : sx;
            uint32_t c = spr[sy * 24 + rx];
            if ((c >> 24) == 0) continue;
            fill_rect(fb, x + sx * scale, y + sy * scale, scale, scale, c);
        }
    }
}

static void draw_bt_icon(uint32_t *fb, int x, int y, int s, uint32_t col) {
    /* 10x12 Bluetooth rune bitmap scaled by s */
    static const char *BT_BMP[12] = {
        "....##....",
        "....###...",
        "....#.##..",
        ".#..#..##.",
        "..#.#.##..",
        "...####...",
        "...####...",
        "..#.#.##..",
        ".#..#..##.",
        "....#.##..",
        "....###...",
        "....##...."
    };
    for (int r = 0; r < 12; r++) {
        for (int c = 0; c < 10; c++) {
            if (BT_BMP[r][c] == '#') fill_rect(fb, x + c * s, y + r * s, s, s, col);
        }
    }
}

/* ---------- Home Page 0 (First Screen!): 电子宠物专属小屋 ---------- */
static void render_pet_home(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    const McPetState *pet = &app->pet;

    /* 1. Pet Picker Overlay (6 Original Pets in a clean 2x3 grid + Random Egg!) */
    if (!pet->active || app->pet_picker_open) {
        fill_rect(fb, 0, 28, MC_FB_W, MC_FB_H - 28, 0xFF0E1B24u);
        draw_text_center_fit(fb, pet->active ? 132 : 160, 32, "选只小宠物!", C_GOLD, FONT_24, 180);
        if (pet->active) {
            draw_pill_btn(fb, 254, 31, 58, 26, 0xFF283440u, C_BORDER_LT);
            draw_text_center(fb, 283, 32, "返回", C_WHITE, FONT_24);
        }
        static const char *PICK_NAMES[MC_PET_SPECIES_COUNT] = {
            "小黄鸡", "粉圆团", "小恐龙", "小赤狐", "水泡龙", "星宝宝"
        };
        for (int i = 0; i < MC_PET_SPECIES_COUNT; i++) {
            int col = i % 3;
            int row = i / 3;
            int cx = 10 + col * 102;
            int cy = 62 + row * 86;
            bool cur = (pet->active && pet->species == i);
            uint32_t acc = MC_PET_SPECIES[i].accent_color;
            draw_mc_panel(fb, cx, cy, 96, 80, cur ? 0xFF1D3342u : C_BG_CARD,
                          cur ? C_GOLD : acc, cur);
            draw_sprite24(fb, MC_PET_SPECIES[i].sprites[MC_PET_STAGE_BABY], cx + 24, cy + 4, 2, false);
            if (pet->album[i].adult_unlocked) {
                draw_sprite16(fb, MC_PET_ICONS[MC_PET_ICON_TROPHY], cx + 76, cy + 4, 1, false);
            }
            draw_text_center(fb, cx + 48, cy + 53, PICK_NAMES[i], C_WHITE, FONT_24);
        }
        draw_mc_panel(fb, 20, 240, 280, 54, 0xFF3E2D12u, C_GOLD, true);
        draw_sprite16(fb, MC_PET_ICONS[MC_PET_ICON_STAR], 52, 251, 2, false);
        draw_text_center(fb, 178, 253, "随机神秘蛋!", C_GOLD, FONT_28);
        return;
    }

    int sp = pet->species;
    if (sp < 0 || sp >= MC_PET_SPECIES_COUNT) sp = 0;
    int stg = pet->stage;
    if (stg < 0 || stg > MC_PET_STAGE_ADULT) stg = 0;
    uint32_t acc = MC_PET_SPECIES[sp].accent_color;

    /* 2. Top Pet Info Strip (y=28..60): Name/Stage/Days + 3 Mini Bars + Switch Pill */
    fill_rect(fb, 0, 28, MC_FB_W, 34, 0xFF101D28u);
    if (stg == MC_PET_STAGE_EGG) {
        draw_text_clip(fb, 8, 33, MC_PET_SPECIES[sp].zh_name, C_GOLD, FONT_24, 116);
    } else {
        char hdr[40];
        snprintf(hdr, sizeof(hdr), "%.12s %d天", MC_PET_SPECIES[sp].zh_name, pet->days_alive > 0 ? pet->days_alive : 1);
        draw_text_compact(fb, 8, 36, hdr, C_GOLD, 3, 4, false, true);
    }

    /* Compact 3-bar status meters (Hunger, Mood, Clean) */
    const int vals[3] = { pet->hunger, pet->mood, pet->clean };
    const uint32_t vcols[3] = { C_ORANGE, C_RED, C_CYAN };
    const int vicos[3] = { MC_PET_ICON_DRUMSTICK, MC_PET_ICON_HEART, MC_PET_ICON_SPARKLE };
    for (int i = 0; i < 3; i++) {
        int mx = 128 + i * 44;
        draw_sprite16(fb, MC_PET_ICONS[vicos[i]], mx, 30, 1, false);
        fill_rect(fb, mx, 49, 38, 8, 0xFF1D2F3Cu);
        int fw = (vals[i] * 36) / 100;
        if (fw < 2 && vals[i] > 0) fw = 2;
        if (fw > 36) fw = 36;
        uint32_t bc = (vals[i] < 25) ? C_RED : vcols[i];
        if (fw > 0) fill_rect(fb, mx + 1, 50, fw, 6, bc);
    }
    draw_pill_btn(fb, 260, 32, 54, 26, 0xFF1A2D3Au, C_CYAN_MID);
    draw_text_center(fb, 287, 33, "换宠", C_WHITE, FONT_24);

    /* 3. Cozy Pet Room / Meadow Stage (y=62..234, height=172px) */
    bool is_night = (pet->status == MC_PET_STAT_SLEEPING);
    bool is_vac = (pet->status == MC_PET_STAT_VACATION);
    bool is_runaway = (pet->status == MC_PET_STAT_RUNAWAY);
    uint32_t sky_top = is_night ? 0xFF121A34u : is_vac ? 0xFF1E5D7Au : 0xFF3A88C8u;
    uint32_t sky_bot = is_night ? 0xFF1E2B52u : is_vac ? 0xFF3DA2B8u : 0xFF72BEE8u;
    uint32_t grass_c = is_night ? 0xFF1C4630u : is_vac ? 0xFFE6C87Cu : 0xFF56B048u;
    uint32_t grass_d = is_night ? 0xFF153424u : is_vac ? 0xFFD4B260u : 0xFF429238u;

    fill_rect(fb, 8, 62, 304, 114, sky_top);
    fill_rect(fb, 8, 124, 304, 52, sky_bot);
    fill_rect(fb, 8, 176, 304, 56, grass_c);
    fill_rect(fb, 8, 206, 304, 26, grass_d);
    /* Crisp cozy border around stage */
    fill_rect(fb, 8, 62, 304, 2, acc);
    fill_rect(fb, 8, 230, 304, 2, C_BORDER_DK);
    fill_rect(fb, 8, 62, 2, 170, C_BORDER_LT);
    fill_rect(fb, 310, 62, 2, 170, C_BORDER_LT);

    /* Sky decor: sun/moon + gently drifting clouds / twinkling stars */
    if (is_night) {
        draw_sprite16(fb, MC_PET_ICONS[MC_PET_ICON_MOON], 266, 68, 2, false);
        int tw = (int)((now_ms / 400) % 2);
        fill_rect(fb, 34, 78, 3, 3, tw ? C_GOLD : C_WHITE);
        fill_rect(fb, 94, 70, 3, 3, tw ? C_WHITE : C_GOLD);
        fill_rect(fb, 212, 82, 3, 3, C_GOLD);
        fill_rect(fb, 152, 72, 2, 2, C_WHITE);
    } else {
        draw_sprite16(fb, MC_PET_ICONS[MC_PET_ICON_SUN], 266, 66, 2, false);
        int cd = (int)((now_ms / 180) % 24) - 12;
        draw_sprite16(fb, MC_PET_ICONS[MC_PET_ICON_CLOUD], 122 + cd, 68, 2, false);
        draw_sprite16(fb, MC_PET_ICONS[MC_PET_ICON_CLOUD], 218 - cd / 2, 76, 1, false);
    }

    /* Stage & Album badge on top-left of meadow */
    fill_rect(fb, 14, 68, 92, 26, 0xA00C1822u);
    draw_text_center_fit(fb, 60, 69, mc_pet_stage_name(sp, stg), C_WHITE, FONT_24, 86);
    if (stg == MC_PET_STAGE_ADULT) {
        draw_sprite16(fb, MC_PET_ICONS[MC_PET_ICON_TROPHY], 109, 73, 1, false);
    } else if (stg >= MC_PET_STAGE_BABY) {
        int next_xp = mc_pet_stage_next_xp(stg);
        int prev_xp = (stg == MC_PET_STAGE_TEEN) ? MC_PET_XP_TEEN : 0;
        int span = (next_xp > prev_xp) ? (next_xp - prev_xp) : 100;
        int pct = ((pet->growth_xp - prev_xp) * 100) / span;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        fill_rect(fb, 14, 97, 92, 8, 0xB00C1822u);
        fill_rect(fb, 15, 98, (pct * 90) / 100, 6, C_GOLD);
    }

    /* Ground poops */
    for (int p = 0; p < pet->poop_count && p < 3; p++) {
        int px = (p == 0) ? 38 : (p == 1) ? 248 : 74;
        int py = (p == 2) ? 186 : 178;
        draw_sprite16(fb, MC_PET_ICONS[MC_PET_ICON_POOP], px, py, 2, false);
    }

    /* Main Pet Hero or Runaway Letter */
    McPetAnimFrame af;
    mc_pet_eval_anim(pet, now_ms, &af);
    if (is_runaway) {
        draw_sprite16(fb, MC_PET_ICONS[MC_PET_ICON_BUNDLE], 106, 114 + af.overlay_bob_y, 3, false);
        draw_sprite16(fb, MC_PET_ICONS[MC_PET_ICON_LETTER], 166, 118 - af.overlay_bob_y, 3, false);
        /* Rescue progress bar (3 learning stars!) */
        fill_rect(fb, 68, 174, 184, 24, 0xD010202Cu);
        char rbuf[40];
        snprintf(rbuf, sizeof(rbuf), "集3星接回家 %d/3", pet->rescue_stars);
        draw_text_center(fb, 160, 174, rbuf, C_GOLD, FONT_24);
    } else {
        /* Soft oval shadow under pet */
        fill_rect(fb, 134, 184, 52, 8, 0x55081410u);
        int px = 160 - 36 + af.offset_x * 2;
        int py = 114 + af.offset_y * 2;
        draw_sprite24(fb, MC_PET_SPECIES[sp].sprites[stg], px, py, 3, af.flip_x);
        if (af.overlay_icon >= 0 && af.overlay_icon < MC_PET_ICON_COUNT) {
            draw_sprite16(fb, MC_PET_ICONS[af.overlay_icon],
                          196, 98 + af.overlay_bob_y * 2, 2, false);
        }
    }

    /* Friendly bottom speech / toast bubble inside meadow */
    const char *bubble = (now_ms < app->pet_toast_until_ms && app->pet_toast[0])
                         ? app->pet_toast : mc_pet_hint_text(pet);
    fill_rect(fb, 16, 202, 288, 26, 0xC80D1B26u);
    draw_text_compact(fb, 160, 206, bubble,
                      (now_ms < app->pet_toast_until_ms) ? C_GOLD : C_WHITE, 3, 4, true, true);

    /* 4. Bottom 4 Giant Kid-Friendly Pet Action Buttons (y=237..296, h=59px) */
    if (stg == MC_PET_STAGE_EGG) {
        bool pulse = ((now_ms / 240) % 2) == 0;
        draw_mc_panel(fb, 14, 238, 292, 58, pulse ? 0xFF1D522Eu : 0xFF153E24u, C_GRASS, true);
        char ebuf[40];
        snprintf(ebuf, sizeof(ebuf), "点蛋叫醒它 (%d/%d)", pet->egg_taps, MC_PET_EGG_TAPS_NEEDED);
        draw_text_center(fb, 160, 253, ebuf, C_WHITE, FONT_28);
    } else if (is_runaway) {
        draw_mc_panel(fb, 12, 238, 198, 58, 0xFF1A4E2Cu, C_GRASS, true);
        draw_text_center(fb, 111, 253, "去学习接回家", C_WHITE, FONT_28);
        draw_mc_panel(fb, 216, 238, 92, 58, 0xFF3A2814u, C_GOLD, false);
        draw_text_center(fb, 262, 254, "领新蛋", C_GOLD, FONT_24);
    } else {
        const char *lbl4 = (pet->status == MC_PET_STAT_SICK) ? "治病" :
                           (pet->poop_count > 0) ? "打扫" :
                           is_vac ? "回来" : "度假";
        const int ico4 = (pet->status == MC_PET_STAT_SICK) ? MC_PET_ICON_BANDAGE :
                         (pet->poop_count > 0) ? MC_PET_ICON_BROOM : MC_PET_ICON_SUITCASE;
        const char *blbls[4] = { "喂饭", "大餐", "陪玩", lbl4 };
        const int bicos[4] = { MC_PET_ICON_DRUMSTICK, MC_PET_ICON_CAKE, MC_PET_ICON_STAR, ico4 };
        const uint32_t bbdrs[4] = { C_ORANGE, C_GOLD, C_CYAN,
                                    (pet->status == MC_PET_STAT_SICK || pet->poop_count > 0) ? C_RED : C_GRASS };
        for (int i = 0; i < 4; i++) {
            int bx = 8 + i * 77;
            draw_mc_panel(fb, bx, 236, 73, 61, C_BG_CARD, bbdrs[i], i == 1 && pet->treats > 0);
            draw_sprite16(fb, MC_PET_ICONS[bicos[i]], bx + 20, 239, 2, false);
            draw_text_center(fb, bx + 36, 269, blbls[i], C_WHITE, FONT_24);
            if (i == 1 && pet->treats > 0) {
                fill_rect(fb, bx + 44, 238, 26, 20, C_GOLD);
                char tb[16];
                snprintf(tb, sizeof(tb), "%d", pet->treats > 99 ? 99 : pet->treats);
                draw_text_center(fb, bx + 57, 237, tb, C_BG_DARK, FONT_24);
            }
        }
    }
}

/* ---------- Screen 1: HOME (4 Pages: Page 0 = Virtual Pet First Screen, Page 1..3 = 12 Apps!) ---------- */
static void render_home(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    int hpage = app->home_page % 4;
    if (hpage < 0) hpage = 0;

    if (hpage == 0) {
        render_pet_home(app, fb, now_ms);
    } else {
        const char *titles[12] = {
            "孵怪蛋", "我的怪", "AI伙伴", "飞起来",
            "英语",   "数学",   "识字", "音符盒",
            "敲木鱼", "荒岛露营", "电台", "听故事"
        };
        const uint32_t borders[12] = {
            C_GRASS, C_GOLD,  C_CYAN, C_BLUE,
            C_CYAN, C_GRASS, C_GOLD,  C_PURPLE,
            C_GOLD,  C_GRASS, C_BLUE,  C_ORANGE
        };
        const uint32_t *icons[12] = {
            MC_ICON_EGG,      MC_ICON_BOOK,     NULL,          fly_skin_sprite(app->col.stats.fly_skin),
            MC_ICON_ABC,      MC_ICON_MATH,     MC_ICON_HANZI, MC_ICON_NOTE,
            MC_ICON_WOODFISH, MC_ISLAND_SPRITES[MC_ISL_SPR_CABIN], MC_ICON_RADIO, MC_ICON_STORY
        };

        int page = hpage - 1;
        int base = page * 4;
        int pulse = (int)((now_ms / 220) % 2);
        for (int i = 0; i < 4; i++) {
            int idx = base + i;
            int col = i & 1, row = i >> 1;
            int x = 12 + col * 154;
            int y = 34 + row * 132;
            int w = 142, h = 124;
            bool sel = (app->home_sel == idx);
            bool dim_db = (idx == 2 && !app->hw.wifi_connected);
            uint32_t accent = dim_db ? C_DIM : borders[idx];
            uint32_t bcol = sel ? (pulse ? C_WHITE : accent) : blend_px(C_BG_CARD, accent, 155);
            draw_mc_panel(fb, x, y, w, h, sel ? C_BG_CARD_HI : C_BG_CARD, bcol, sel);

            if (idx == 2) {
                /* HD true-color circular AI Buddy portrait (80x80)! */
                draw_argb_img(fb, MC_AI_IMG_80, 80, 80, x + (w - 80) / 2, y + 7);
                draw_circle_ring(fb, x + w / 2, y + 47, 41, 2, dim_db ? C_DIM : C_CYAN);
            } else if (icons[idx]) {
                draw_sprite16(fb, icons[idx], x + (w - 80) / 2, y + 6, 5, false);
            }
            /* Show golden reward egg badge on 孵怪蛋 when player earned bonus eggs from learning! */
            if (idx == 0 && app->col.stats.bonus_eggs > 0) {
                fill_rect(fb, x + w - 44, y + 6, 38, 26, C_BORDER_DK);
                fill_rect(fb, x + w - 42, y + 8, 34, 22, C_GOLD);
                char eb[12];
                snprintf(eb, sizeof(eb), "+%d", app->col.stats.bonus_eggs);
                draw_text_center(fb, x + w - 25, y + 6, eb, C_BG_DARK, FONT_24);
            }
            draw_text_center(fb, x + w / 2, y + 89, titles[idx], dim_db ? C_GRAY : C_WHITE, FONT_28);
        }
    }

    /* Crisp bottom 4-page indicator pills (Page 0: 宠物 / Page 1: 玩 / Page 2: 学 / Page 3: 听与露营) */
    for (int p = 0; p < 4; p++) {
        int px = 75 + p * 46;
        bool act = (p == hpage);
        uint32_t pill_c = act ? ((p == 0) ? C_ORANGE : C_GOLD) : C_BORDER_LT;
        fill_rect(fb, px, 303, 30, 10, pill_c);
        if (act) fill_rect(fb, px + 4, 305, 22, 6, C_WHITE);
    }

    if ((app->home_logo_held || (app->mark_held && app->stop_held)) && app->home_combo_ms > 0) {
        uint64_t held = (now_ms >= app->home_combo_ms) ? (now_ms - app->home_combo_ms) : 0;
        uint64_t need = app->home_logo_held ? 1500ull : 3000ull;
        int pw = (int)((held * 296) / need);
        if (pw > 296) pw = 296;
        fill_rect(fb, 12, 310, 296, 8, C_BORDER_DK);
        fill_rect(fb, 12, 310, pw, 8, C_ORANGE);
    }
}

/* ---------- Screen 2: 躲猫猫 (High-Sensitivity 15s Echo Stealth Game + Live Noise Bar + Radar) ---------- */
static void render_radar(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    draw_mc_panel(fb, 264, 34, 46, 46, C_BG_CARD,
                  app->radar_submode == 1 ? C_CYAN : C_RED, false);
    draw_sprite16(fb, app->radar_submode == 1 ? MC_ICON_RADAR : MC_MOBS[16].sprite, 271, 41, 2, false);

    if (app->radar_submode == 0) {
        int cx = 160, cy = 172, R = 96;
        draw_filled_circle(fb, cx, cy, R + 4, C_BORDER_DK);
        draw_filled_circle(fb, cx, cy, R, 0xFF0A1B22u);

        for (int s = 0; s < 8; s++) {
            float heat = app->radar.sector_heat[s];
            if (heat < 0.05f) continue;
            float a0 = (float)s * 45.0f - 20.0f;
            float a1 = (float)s * 45.0f + 20.0f;
            uint8_t alpha = (uint8_t)(heat * 200.0f);
            for (int rr = 24; rr < R - 4; rr += 4) {
                for (float deg = a0; deg <= a1; deg += 3.5f) {
                    float rad = deg * (float)(M_PI / 180.0);
                    int px = cx + (int)(sinf(rad) * (float)rr);
                    int py = cy - (int)(cosf(rad) * (float)rr);
                    fill_rect(fb, px - 2, py - 2, 4, 4, ((uint32_t)alpha << 24) | (C_CYAN & 0x00FFFFFFu));
                }
            }
        }

        draw_circle_ring(fb, cx, cy, R, 3, C_CYAN_MID);
        draw_circle_ring(fb, cx, cy, R * 2 / 3, 2, C_CYAN_DIM);
        draw_circle_ring(fb, cx, cy, R / 3, 1, C_CYAN_DIM);
        fill_rect(fb, cx - R, cy, R * 2, 1, C_CYAN_DIM);
        fill_rect(fb, cx, cy - R, 1, R * 2, C_CYAN_DIM);

        float sweep_deg = (float)((now_ms / 18) % 360);
        float srad = sweep_deg * (float)(M_PI / 180.0);
        draw_line(fb, cx, cy, cx + (int)(sinf(srad) * (R - 4)), cy - (int)(cosf(srad) * (R - 4)), 3, 0x661EE8E0u);

        if (app->radar.confidence > 0.15f) {
            float rad = app->radar.angle_deg * (float)(M_PI / 180.0);
            int dist = 34 + (int)(app->radar.level_norm * (float)(R - 44));
            int tx = cx + (int)(sinf(rad) * (float)dist);
            int ty = cy - (int)(cosf(rad) * (float)dist);
            draw_line(fb, cx, cy, tx, ty, 4, C_CYAN);
            fill_rect(fb, tx - 18, ty - 18, 36, 36, 0x601EE8E0u);
            fill_rect(fb, tx - 12, ty - 12, 24, 24, C_CYAN);
            fill_rect(fb, tx - 6, ty - 6, 12, 12, C_WHITE);
        }

        draw_filled_circle(fb, cx, cy, 10, C_CYAN_DIM);
        draw_filled_circle(fb, cx, cy, 5, C_CYAN);

        draw_text_center(fb, cx, 42, "前", C_WHITE, FONT_24);
        draw_text_center(fb, cx, 280, "后", C_WHITE, FONT_24);
        draw_text(fb, 26, cy - 12, "左", C_WHITE, FONT_24);
        draw_text(fb, 270, cy - 12, "右", C_WHITE, FONT_24);
    } else {
        int cx = 160, cy = 122, R = 78;
        bool hit_flash = (now_ms < app->stealth_hit_until_ms);

        if (app->stealth_phase == MC_ST_WIN) {
            int p = (int)((now_ms / 150) % 2) * 6;
            draw_filled_circle(fb, cx, cy, R + 12 + p, 0x45FFD23Fu);
            draw_circle_ring(fb, cx, cy, R, 12, C_GOLD);
            draw_filled_circle(fb, cx, cy, R - 12, 0xFF0E2018u);
            draw_sprite16(fb, MC_MOBS[16].sprite, cx - 56, cy - 56, 7, false);
            for (int i = 0; i < 8; i++) {
                float a = (float)i * 0.785f + (float)now_ms * 0.006f;
                int sx = cx + (int)(cosf(a) * 90.0f);
                int sy = cy + (int)(sinf(a) * 90.0f);
                fill_rect(fb, sx - 4, sy - 4, 8, 8, (i & 1) ? C_GOLD : C_GRASS);
            }
            for (int h = 0; h < 3; h++) draw_mc_heart(fb, 106 + h * 40, 218, h < app->stealth_hearts);
            draw_text_center(fb, 160, 260, "赢啦!", C_GOLD, FONT_36);
        } else if (app->stealth_phase == MC_ST_LOSE) {
            int shake = (int)(sinf((float)now_ms * 0.03f) * 4.0f);
            draw_filled_circle(fb, cx, cy, R + 12, 0x48FF4252u);
            draw_circle_ring(fb, cx, cy, R, 12, C_RED);
            draw_filled_circle(fb, cx, cy, R - 12, 0xFF220B10u);
            draw_sprite16(fb, MC_MOBS[16].sprite, cx - 56 + shake, cy - 56, 7, false);
            for (int h = 0; h < 3; h++) draw_mc_heart(fb, 106 + h * 40, 218, false);
            draw_text_center(fb, 160, 260, "被抓啦!", C_RED, FONT_36);
        } else {
            int ws = hit_flash ? 2 : app->radar.stealth_state;
            uint32_t arc_col = (ws == 2) ? C_RED : (ws == 1) ? C_GOLD : C_GRASS;
            const char *label = (ws == 2) ? "嘘!" : (ws == 1) ? "轻点!" : "安静!";
            float frac = (float)app->stealth_elapsed_ms / 15000.0f;
            if (frac < 0.02f) frac = 0.02f;
            if (frac > 1.0f) frac = 1.0f;

            int shake = hit_flash ? (int)(sinf((float)now_ms * 0.06f) * 8.0f) : 0;
            uint8_t glow_a = (uint8_t)(48 + (int)(app->stealth_meter * 120.0f));
            if (glow_a > 180) glow_a = 180;
            draw_filled_circle(fb, cx, cy, R + 8, ((uint32_t)glow_a << 24) | (arc_col & 0x00FFFFFFu));

            draw_circle_ring(fb, cx, cy, R, 12, 0xFF1A2A34u);
            draw_circle_arc(fb, cx, cy, R, 12, frac, arc_col);
            draw_filled_circle(fb, cx, cy, R - 12, 0xFF0A151Du);
            draw_sprite16(fb, MC_MOBS[16].sprite, cx - 56 + shake, cy - 56, 7, false);

            for (int h = 0; h < 3; h++) {
                draw_mc_heart(fb, 106 + h * 40, 214, h < app->stealth_hearts);
            }

            /* Real-time high-sensitivity noise警戒条 */
            fill_rect(fb, 44, 246, 232, 14, 0xFF12202Au);
            int mw = (int)(app->stealth_meter * 228.0f);
            if (mw < 6) mw = 6;
            if (mw > 228) mw = 228;
            uint32_t mcol = (app->stealth_meter > 0.72f) ? C_RED : (app->stealth_meter > 0.35f) ? C_GOLD : C_GRASS;
            fill_rect(fb, 46, 248, mw, 10, mcol);
            fill_rect(fb, 46 + 166, 245, 3, 16, C_RED);

            draw_text_center(fb, 160, 272, label, arc_col, FONT_28);
        }
    }
}

/* ---------- Screen 3: 孵怪蛋 ---------- */
static void render_hatch(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    if (app->hatch_phase == MC_HATCH_IDLE) {
        /* Gentle study-egg banner at top of Hatch screen encouraging learning! */
        if (app->col.stats.bonus_eggs > 0) {
            draw_mc_panel(fb, 12, 30, 296, 30, 0xFF3A2A10u, C_GOLD, true);
            char btxt[40];
            snprintf(btxt, sizeof(btxt), "金蛋x%d 必出新怪!", app->col.stats.bonus_eggs);
            draw_text_center_fit(fb, 160, 33, btxt, C_GOLD, FONT_24, 276);
        } else {
            draw_mc_panel(fb, 12, 30, 296, 30, 0xFF142834u, C_CYAN_MID, false);
            draw_text_center_fit(fb, 160, 33, "去学习连对3题赢金蛋!", C_CYAN, FONT_24, 276);
        }

        int hw = app->hatch_world;
        if (hw < 0 || hw > 3) hw = 0;
        static const uint32_t HW_RING[4] = { C_CYAN, C_GRASS, C_BLUE, C_PURPLE };
        static const uint32_t HW_GLOW[4] = { 0x261EE8E0u, 0x2A5AC54Fu, 0x2A3EA6FFu, 0x2ACE4EFFu };
        const uint32_t *egg_spr = (hw == 1) ? MC_MOBS[0].egg :
                                  (hw == 2) ? MC_MOBS[34].egg :
                                  (hw == 3) ? MC_MOBS[1].egg : MC_ICON_EGG;

        int breathe_r = 56 + (int)(5.0f * sinf((float)now_ms * 0.004f));
        draw_filled_circle(fb, 160, 124, breathe_r, HW_GLOW[hw]);
        draw_circle_ring(fb, 160, 124, breathe_r - 3, 3, (0x88u << 24) | (HW_RING[hw] & 0x00FFFFFFu));
        int bob = (int)(4.0f * sinf((float)now_ms * 0.005f));
        draw_sprite16(fb, egg_spr, 160 - 48, 124 - 48 + bob, 6, false);

        /* 4 World Egg Selector Pills (y=190..226): 全宇宙 / 森林 / 深海 / 星穹 */
        static const char *HW_NAMES[4] = { "全宇宙", "森林", "深海", "星穹" };
        static const uint32_t HW_BG[4] = { 0xFF143440u, 0xFF1A3E24u, 0xFF142C4Cu, 0xFF34184Au };
        for (int i = 0; i < 4; i++) {
            int bx = 8 + i * 77;
            bool on = (hw == i);
            draw_mc_panel(fb, bx, 190, 73, 34, on ? HW_BG[i] : C_BG_SLOT,
                          on ? HW_RING[i] : C_BORDER_LT, on);
            draw_text_center_fit(fb, bx + 36, 194, HW_NAMES[i], on ? C_WHITE : C_GRAY, FONT_24, 68);
        }

        /* Giant green CTA button with Mic icon + concrete kid action "学怪叫!" */
        draw_mc_panel(fb, 16, 234, 288, 74, 0xFF1A462Bu, C_GRASS, true);
        draw_sprite16(fb, MC_ICON_MIC, 62, 247, 3, false);
        draw_text(fb, 126, 257, "学怪叫!", C_WHITE, FONT_28);
    } else if (app->hatch_phase == MC_HATCH_RECORDING) {
        int cx = 160, cy = 134;
        int lvl = app->live_bars[MC_WAVE_BARS - 1];
        if (lvl < 10) lvl = 10;
        int outer_r = 72 + (lvl * 24) / 100;
        int mid_r = 66 + (lvl * 16) / 100;
        uint32_t wave_col = (lvl > 65 || app->hatch_heard_sound) ? C_PURPLE : C_CYAN;

        draw_filled_circle(fb, cx, cy, outer_r, 0x261EE8E0u);
        draw_circle_ring(fb, cx, cy, outer_r, 4, wave_col);
        draw_circle_ring(fb, cx, cy, mid_r, 3, C_CYAN_MID);

        draw_circle_ring(fb, cx, cy, 74, 8, C_BG_SLOT);
        draw_circle_arc(fb, cx, cy, 74, 8, app->capture_progress, C_GRASS);

        int jiggle = (lvl > 45) ? (int)(sinf((float)now_ms * 0.06f) * 5.0f) : 0;
        draw_sprite16(fb, MC_ICON_EGG, cx - 56 + jiggle, cy - 56, 7, false);

        /* Bright pulsing Mic + "叫吧!" CTA pill at bottom so 6yo knows to make noise NOW */
        bool pulse = ((now_ms / 180) % 2) == 0;
        draw_mc_panel(fb, 46, 246, 228, 60, pulse ? 0xFF134858u : 0xFF0E3442u, wave_col, true);
        draw_sprite16(fb, MC_ICON_MIC, 74, 252, 3, false);
        draw_text(fb, 138, 260, "叫吧!", C_WHITE, FONT_28);
    } else if (app->hatch_phase == MC_HATCH_ANIM) {
        int m = app->last_hatch.mob_index;
        if (m < 0 || m >= MC_MOB_COUNT) m = 0;
        uint64_t dt = now_ms - app->hatch_start_ms;
        int shake = (int)(sinf((float)dt * 0.048f) * (dt > 800 ? 14.0f : 7.0f));
        uint32_t rc = rarity_color(MC_MOBS[m].rarity);

        int cx = 160, cy = 170;
        draw_filled_circle(fb, cx, cy, 92 + (int)((dt / 55) % 14), (0x30u << 24) | (rc & 0x00FFFFFFu));
        draw_sprite16(fb, MC_MOBS[m].egg, cx - 72 + shake, cy - 72, 9, false);

        int ex = cx + shake;
        if (dt > 320) {
            draw_line(fb, ex - 8, cy - 22, ex + 4, cy - 4, 4, C_WHITE);
            draw_line(fb, ex + 4, cy - 4, ex - 10, cy + 12, 4, C_WHITE);
        }
        if (dt > 700) {
            draw_line(fb, ex + 4, cy - 4, ex + 24, cy + 10, 4, C_WHITE);
            draw_line(fb, ex - 22, cy - 10, ex - 8, cy - 22, 4, rc);
        }
        if (dt > 1050) {
            draw_line(fb, ex - 10, cy + 12, ex + 14, cy + 32, 5, C_WHITE);
            draw_line(fb, ex - 28, cy + 16, ex - 10, cy + 12, 4, C_GOLD);
        }

        for (int i = 0; i < 8; i++) {
            float a = (float)i * 0.785f + (float)dt * 0.009f;
            int sx = cx + (int)(cosf(a) * 86.0f);
            int sy = cy + (int)(sinf(a) * 86.0f);
            fill_rect(fb, sx - 4, sy - 4, 8, 8, (i & 1) ? C_WHITE : rc);
        }
    } else {
        /* REVEAL HERO: Gold=Legendary, Cyan=Epic, Blue=Rare, Green=Classic + Auto Voice-Morph Cry! */
        int m = app->last_hatch.mob_index;
        if (m < 0 || m >= MC_MOB_COUNT) m = 0;
        const McMobDef *mob = &MC_MOBS[m];
        bool shiny = (app->last_hatch.variant == MC_VAR_SHINY);
        bool ench = (app->last_hatch.variant == MC_VAR_ENCHANTED);
        uint32_t frame_col = shiny ? C_GOLD : rarity_color(mob->rarity);

        draw_mc_panel(fb, 12, 34, 296, 204, shiny ? 0xFF241E0Eu : C_BG_CARD, frame_col, true);

        if (shiny || ench || mob->rarity >= 1) {
            int nsp = (shiny || mob->rarity >= 2 || ench) ? 8 : 4;
            for (int i = 0; i < nsp; i++) {
                float a = (float)i * (6.283f / (float)nsp) + (float)now_ms * 0.005f;
                int sx = 160 + (int)(cosf(a) * 98.0f);
                int sy = 112 + (int)(sinf(a) * 62.0f);
                uint32_t sc = shiny ? ((i & 1) ? C_GOLD : C_WHITE)
                                    : ench ? ((i & 1) ? C_PURPLE : C_GOLD)
                                           : ((i & 1) ? C_WHITE : frame_col);
                fill_rect(fb, sx - 3, sy - 3, 6, 6, sc);
            }
        }

        int bounce = (now_ms < app->mob_bounce_until_ms) ? -6 : 0;
        draw_sprite16(fb, mob->sprite, 160 - 64, 44 + bounce, 8, false);
        if (shiny) {
            draw_sprite16(fb, MC_ICON_STAR, 256, 42, 2, false);
        }
        draw_text_center(fb, 160, 184, mob->zh_name, shiny ? C_GOLD : C_WHITE, FONT_36);

        /* Adaptive bottom buttons: ZERO dead-end buttons when offline! */
        if (app->hw.wifi_connected) {
            draw_mc_panel(fb, 12, 246, 142, 64, 0xFF1A462Bu, C_GRASS, true);
            draw_text_center(fb, 83, 264, "再孵", C_WHITE, FONT_28);
            draw_mc_panel(fb, 166, 246, 142, 64, 0xFF143444u, C_CYAN, false);
            draw_text_center(fb, 237, 264, "AI伙伴", C_WHITE, FONT_28);
        } else {
            draw_mc_panel(fb, 12, 246, 142, 64, 0xFF163A48u, C_CYAN, false);
            draw_text_center(fb, 83, 264, "听叫声", C_WHITE, FONT_28);
            draw_mc_panel(fb, 166, 246, 142, 64, 0xFF1A462Bu, C_GRASS, true);
            draw_text_center(fb, 237, 264, "再孵", C_WHITE, FONT_28);
        }
    }
}

/* ---------- Screen 4: 我的怪 (36 Original Creatures across All / Forest / Ocean / Starlight Tabs!) ---------- */
static int dex_build_list(int dex_world, int *out_ids) {
    int n = 0;
    int target_w = (dex_world >= 1 && dex_world <= 3) ? (dex_world - 1) : -1;
    for (int m = 0; m < MC_MOB_COUNT; m++) {
        if (target_w < 0 || MC_MOBS[m].world == target_w) {
            out_ids[n++] = m;
        }
    }
    return n;
}

static int dex_pages_for(int count) {
    int p = (count + 5) / 6;
    return (p > 0) ? p : 1;
}

static void render_dex(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    int dw = app->dex_world;
    if (dw < 0 || dw > 3) dw = 0;
    static const char *DW_NAMES[4] = { "全部", "森林", "深海", "星穹" };
    static const uint32_t DW_BDR[4] = { C_GOLD, C_GRASS, C_BLUE, C_PURPLE };
    static const uint32_t DW_BG[4]  = { 0xFF342810u, 0xFF1A3E24u, 0xFF142C4Cu, 0xFF34184Au };

    /* Top World Filter Tabs (y=29..59) */
    for (int t = 0; t < 4; t++) {
        int tx = 8 + t * 77;
        bool on = (dw == t);
        draw_mc_panel(fb, tx, 29, 73, 30, on ? DW_BG[t] : C_BG_SLOT,
                      on ? DW_BDR[t] : C_BORDER_LT, on);
        draw_text_center_fit(fb, tx + 36, 32, DW_NAMES[t], on ? C_WHITE : C_GRAY, FONT_24, 62);
    }

    int ids[MC_MOB_COUNT];
    int total_in_tab = dex_build_list(dw, ids);
    int total_pages = dex_pages_for(total_in_tab);
    int page = app->dex_page % total_pages;
    int base = page * 6;

    for (int i = 0; i < 6; i++) {
        int pos = base + i;
        if (pos >= total_in_tab) break;
        int mob_i = ids[pos];
        int c = i % 3, r = i / 3;
        int x = 6 + c * 104;
        int y = 63 + r * 103;
        int w = 100, h = 99;
        bool unlocked = app->col.unlocked_count[mob_i] > 0;
        bool shiny = app->col.has_shiny[mob_i];
        bool sel = (app->dex_sel == i);
        uint32_t bc = sel ? C_WHITE : (shiny ? C_GOLD : (unlocked ? rarity_color(MC_MOBS[mob_i].rarity) : C_BORDER_LT));
        draw_mc_panel(fb, x, y, w, h, unlocked ? C_BG_CARD : C_BG_SLOT, bc, sel);

        if (unlocked) {
            draw_sprite16(fb, MC_MOBS[mob_i].sprite, x + (w - 64) / 2, y + 6, 4, false);
            if (shiny) {
                draw_sprite16(fb, MC_ICON_STAR, x + w - 20, y + 4, 1, false);
            }
            draw_text_center_fit(fb, x + w / 2, y + 71, MC_MOBS[mob_i].zh_name, shiny ? C_GOLD : C_WHITE, FONT_24, w - 8);
        } else {
            draw_sprite16(fb, MC_MOBS[mob_i].sprite, x + (w - 64) / 2, y + 6, 4, true);
            draw_text_center(fb, x + w / 2, y + 71, "?", C_GRAY, FONT_24);
        }
    }

    draw_mc_panel(fb, 10, 272, 52, 42, C_BG_CARD, C_CYAN_MID, false);
    draw_text_center(fb, 36, 280, "<", C_WHITE, FONT_28);

    draw_mc_panel(fb, 258, 272, 52, 42, C_BG_CARD, C_CYAN_MID, false);
    draw_text_center(fb, 284, 280, ">", C_WHITE, FONT_28);

    /* Center footer: World progress + Shiny badge on line 1, Page counter + bar on line 2 */
    int unl = (dw == 0) ? app->col.unique_unlocked : app->col.world_unlocked[dw - 1];
    int tot = (dw == 0) ? MC_MOB_COUNT : app->col.world_total[dw - 1];
    int shn = (dw == 0) ? app->col.total_shiny : app->col.world_shiny[dw - 1];
    char sbuf[96];
    if (shn > 0) {
        snprintf(sbuf, sizeof(sbuf), "%d/%d 金%d  %d/%d页", unl, tot, shn, page + 1, total_pages);
    } else {
        snprintf(sbuf, sizeof(sbuf), "%d/%d  %d/%d页", unl, tot, page + 1, total_pages);
    }
    draw_text_center_fit(fb, 160, 273, sbuf, (unl >= tot && tot > 0) ? C_GOLD : C_WHITE, FONT_24, 184);
    fill_rect(fb, 76, 304, 168, 6, 0xFF1A2A38u);
    int bar_w = (168 * (page + 1)) / total_pages;
    if (bar_w < 10) bar_w = 10;
    fill_rect(fb, 76, 304, bar_w, 6, DW_BDR[dw]);
}

/* ---------- Screen 5: 怪物详情 (听叫声 + 学我说话 搞笑变声学舌!) ---------- */
static void render_dex_detail(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    int m = app->detail_mob;
    if (m < 0 || m >= MC_MOB_COUNT) m = 0;
    const McMobDef *mob = &MC_MOBS[m];
    const McCaughtEntry *entry = mc_storage_latest_for_mob(&app->col, m);
    bool unlocked = (entry != NULL);
    bool shiny = app->col.has_shiny[m];
    uint32_t rc = unlocked ? (shiny ? C_GOLD : rarity_color(mob->rarity)) : C_BORDER_LT;

    draw_mc_panel(fb, 12, 34, 296, 204, shiny ? 0xFF241E0Eu : C_BG_CARD, rc, unlocked);
    int bounce = (now_ms < app->mob_bounce_until_ms) ? -6 : 0;
    if (app->mimic_recording) {
        int r = 74 + (int)((now_ms / 90) % 10);
        draw_circle_ring(fb, 160, 112, r, 4, C_PURPLE);
    }
    draw_sprite16(fb, mob->sprite, 160 - 64, 44 + bounce, 8, !unlocked);
    if (shiny) {
        draw_sprite16(fb, MC_ICON_STAR, 256, 42, 2, false);
    }
    draw_text_center(fb, 160, 184, unlocked ? mob->zh_name : "未发现",
                     shiny ? C_GOLD : (unlocked ? C_WHITE : C_GRAY), FONT_36);

    if (app->mimic_recording) {
        bool pulse = ((now_ms / 180) % 2) == 0;
        draw_mc_panel(fb, 12, 246, 296, 64, pulse ? 0xFF3A1652u : 0xFF28103Au, C_PURPLE, true);
        draw_sprite16(fb, MC_ICON_MIC, 66, 254, 3, false);
        draw_text(fb, 130, 264, "叫吧!", C_WHITE, FONT_28);
    } else {
        draw_mc_panel(fb, 12, 246, 142, 64, unlocked ? 0xFF163A48u : C_BG_SLOT,
                      unlocked ? C_CYAN : C_DIM, false);
        draw_text_center(fb, 83, 264, "听叫声", unlocked ? C_WHITE : C_DIM, FONT_28);

        draw_mc_panel(fb, 166, 246, 142, 64, unlocked ? 0xFF1A462Bu : C_BG_SLOT,
                      unlocked ? C_GRASS : C_DIM, unlocked);
        draw_text_center(fb, 237, 264, "学我说话", unlocked ? C_WHITE : C_DIM, FONT_24);
    }
}

/* ---------- Screen 6: AI伙伴 (Starlight Robot Avatar + Continuous Hands-Free Chat!) ---------- */
static void render_ai(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    int cx = 160, cy = 132;
    McAiState st = app->ai.state;
    uint32_t halo = C_CYAN;
    int ring_r = 86;
    const char *label = "直接说话";

    if (!app->hw.wifi_connected || st == MC_AI_OFFLINE) {
        halo = C_DIM;
        label = "没连网";
    } else if (st == MC_AI_CONNECTING) {
        halo = C_CYAN;
        ring_r = 84 + (int)((now_ms / 180) % 8);
        label = "连接中";
    } else if (st == MC_AI_LISTENING) {
        halo = C_CYAN;
        ring_r = 86 + (int)((now_ms / 75) % 14);
        label = "我在听";
    } else if (st == MC_AI_THINKING) {
        halo = C_PURPLE;
        ring_r = 86 + (int)((now_ms / 140) % 10);
        label = "想一想";
    } else if (st == MC_AI_SPEAKING || mc_hw_stream_is_active()) {
        halo = C_GOLD;
        ring_r = 86 + (int)((now_ms / 65) % 12);
        label = "我在说";
    } else if (st == MC_AI_ERROR) {
        halo = C_ORANGE;
        label = "连不上";
    } else if (!app->ai_auto_chat) {
        halo = C_BLUE;
        label = "点我续聊";
    } else if (app->ai.status_msg[0]) {
        label = app->ai.status_msg;
    }

    draw_filled_circle(fb, cx, cy, ring_r + 10, (0x34u << 24) | (halo & 0x00FFFFFFu));
    draw_circle_ring(fb, cx, cy, ring_r, 6, halo);
    draw_filled_circle(fb, cx, cy, 76, 0xFF141824u);
    draw_argb_img(fb, MC_AI_IMG_144, 144, 144, cx - 72, cy - 72);
    draw_circle_ring(fb, cx, cy, 73, 3, halo);

    draw_text_center(fb, 160, 252, label, halo == C_DIM ? C_GRAY : C_WHITE, FONT_28);
}

/* ---------- Screen 7: 飞起来 (Tap+Shout Flap / Voice-Fly + Unlockable Original Skins!) ---------- */
static void render_fly(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    int skin = app->col.stats.fly_skin & 3;
    bool day_theme = (skin == 1 || skin == 2 || skin == 3);

    /* Sky gradient (sunny daytime blue vs starry night sky) */
    for (int y = 28; y < 292; y++) {
        uint32_t c;
        if (day_theme) {
            c = (y < 120) ? 0xFF1C62B8u : (y < 220) ? 0xFF287CD4u : 0xFF4298E8u;
        } else {
            c = (y < 120) ? 0xFF0A1426u : (y < 220) ? 0xFF10223Cu : 0xFF18304Cu;
        }
        fill_rect(fb, 0, y, MC_FB_W, 1, c);
    }
    /* Twinkling pixel stars or fluffy clouds */
    for (int s = 0; s < 8; s++) {
        int sx = (s * 77 + 23 - (int)(now_ms / 90)) % 340 - 20;
        if (sx < -20) sx += 340;
        int sy = 44 + (s * 29) % 100;
        if (day_theme) {
            fill_rect(fb, sx, sy, 22, 8, 0x80FFFFFFu);
            fill_rect(fb, sx + 4, sy - 4, 14, 4, 0x90FFFFFFu);
        } else {
            fill_rect(fb, sx, sy, 3, 3, (s & 1) ? 0xFF88B4E8u : C_WHITE);
        }
    }
    /* Scrolling pillars (wide kid-friendly 134px gap!) */
    const int pipe_w = 34;
    const int gap_h = 134;
    for (int i = 0; i < 3; i++) {
        int px = (int)app->fly_pipes[i].x;
        int gy = (int)app->fly_pipes[i].gap_y;
        if (px + pipe_w < 0 || px > MC_FB_W) continue;
        uint32_t body_dk = day_theme ? 0xFF1A6C7Eu : 0xFF282038u;
        uint32_t body_lt = day_theme ? 0xFF2EAAC2u : 0xFF3E2F54u;
        uint32_t cap_col = day_theme ? 0xFF66E2F4u : C_ORANGE;

        int top_h = gy - gap_h / 2 - 28;
        if (top_h > 0) {
            fill_rect(fb, px, 28, pipe_w, top_h, body_dk);
            fill_rect(fb, px + 4, 28, pipe_w - 8, top_h - 4, body_lt);
            fill_rect(fb, px - 3, 28 + top_h - 10, pipe_w + 6, 10, cap_col);
        }
        int bot_y = gy + gap_h / 2;
        int bot_h = 292 - bot_y;
        if (bot_h > 0) {
            fill_rect(fb, px, bot_y, pipe_w, bot_h, body_dk);
            fill_rect(fb, px + 4, bot_y + 4, pipe_w - 8, bot_h - 4, body_lt);
            fill_rect(fb, px - 3, bot_y, pipe_w + 6, 10, cap_col);
        }
    }
    /* Scrolling grass + brick/dirt ground */
    fill_rect(fb, 0, 292, MC_FB_W, 8, C_GRASS);
    fill_rect(fb, 0, 300, MC_FB_W, 20, day_theme ? 0xFFB85424u : 0xFF6B462Au);
    int gshift = (int)((now_ms / 28) % 16);
    for (int gx = -gshift; gx < MC_FB_W; gx += 16) {
        fill_rect(fb, gx, 292, 8, 4, 0xFF42A83Au);
    }

    /* Flyer sprite (Blue Bird / Rocket Chick / Winged Dino / Crystal Dragon!) */
    int py = (int)app->fly_y;
    if (py < 30) py = 30;
    if (py > 246) py = 246;
    draw_sprite16(fb, fly_skin_sprite(skin), 58, py, 3, false);

    draw_topbar(fb, app, now_ms);

    /* Top controls: Score (when playing) OR Skin Selector (when ready/over) + Mode Badge */
    char sbuf[32];
    if (app->fly_phase == MC_FLY_PLAYING) {
        snprintf(sbuf, sizeof(sbuf), "%d", app->fly_score);
        draw_text_center(fb, 128, 36, sbuf, C_WHITE, FONT_36);
    } else {
        const char *sknames[4] = { "小蓝鸟", "火箭鸡", "飞翼龙", "紫晶龙" };
        uint32_t sfill = (skin == 1) ? 0xFF5A2C10u : (skin == 2) ? 0xFF144A24u : (skin == 3) ? 0xFF3E1858u : 0xFF163244u;
        uint32_t sbdr  = (skin == 1) ? C_ORANGE    : (skin == 2) ? C_GRASS     : (skin == 3) ? C_PURPLE    : C_GOLD;
        draw_mc_panel(fb, 76, 34, 114, 38, sfill, sbdr, false);
        draw_text_center(fb, 133, 40, sknames[skin], C_WHITE, FONT_24);
    }

    draw_mc_panel(fb, 200, 34, 112, 38, app->fly_mode ? 0xFF381C4Eu : 0xFF163A48u,
                  app->fly_mode ? C_PURPLE : C_CYAN, false);
    draw_text_center(fb, 256, 40, app->fly_mode ? "声控飞" : "点+喊", C_WHITE, FONT_24);

    /* Always show live voice meter in READY & PLAYING so shouting feedback is instant & visible! */
    if (app->fly_phase != MC_FLY_OVER) {
        int mh = (int)(app->fly_mic_level * 120.0f);
        if (mh > 120) mh = 120;
        if (mh < 3) mh = 3;
        fill_rect(fb, 8, 120, 12, 120, 0xCC101E2Au);
        fill_rect(fb, 9, 240 - mh, 10, mh, (app->fly_mic_level > 0.30f) ? C_GOLD : C_PURPLE);
        /* Trigger threshold tick */
        fill_rect(fb, 6, 240 - 36, 16, 2, C_WHITE);
    }

    if (now_ms < app->fly_toast_until_ms && app->fly_toast[0]) {
        draw_mc_panel(fb, 46, 84, 228, 42, 0xE014202Cu, C_GOLD, true);
        draw_text_center(fb, 160, 92, app->fly_toast, C_GOLD, FONT_24);
    }

    if (app->fly_phase == MC_FLY_READY) {
        draw_mc_panel(fb, 42, 208, 236, 68, 0xFF1A462Bu, C_GRASS, true);
        draw_text_center(fb, 160, 226, app->fly_mode ? "喊一声飞!" : "点或喊飞!", C_WHITE, FONT_28);
    } else if (app->fly_phase == MC_FLY_OVER) {
        draw_mc_panel(fb, 34, 92, 252, 114, 0xFF16242Fu, C_GOLD, true);
        snprintf(sbuf, sizeof(sbuf), "得分 %d", app->fly_score);
        draw_text_center(fb, 160, 108, sbuf, C_WHITE, FONT_28);
        snprintf(sbuf, sizeof(sbuf), "最高 %d", app->col.stats.fly_best);
        draw_text_center(fb, 160, 152, sbuf, C_GOLD, FONT_28);

        draw_mc_panel(fb, 54, 220, 212, 62, 0xFF1A462Bu, C_GRASS, true);
        draw_text_center(fb, 160, 236, "再来!", C_WHITE, FONT_28);
    }
}

/* ---------- Screen 8: 音符盒 (8-Note Color Pads + 4 Synth Instruments + Public-Domain Melodies!) ---------- */
static const float NOTE_FREQS[8] = {
    523.25f, 587.33f, 659.25f, 698.46f, 783.99f, 880.00f, 987.77f, 1046.50f
};
static const char *NOTE_LABELS[8] = { "1", "2", "3", "4", "5", "6", "7", "i" };
static const char *DRUM_LABELS[8] = { "底鼓", "军鼓", "闭镲", "开镲", "高嗵", "低嗵", "拍手", "吊镲" };
static const uint32_t NOTE_COLORS[8] = {
    C_RED, C_ORANGE, C_GOLD, C_GRASS, C_CYAN, C_BLUE, C_PURPLE, 0xFFFF72B6u
};
static const int NOTE_LED_COLS[8] = { 1, 3, 3, 2, 4, 4, 5, 5 };

/* 5 Public-Domain Kid Song Melodies (note indices 0..7 in C Major, -1 terminates) */
#define NOTE_SONG_COUNT 6
static const int SONG_TWINKLE[] = { 0,0,4,4,5,5,4, 3,3,2,2,1,1,0, -1 };
static const int SONG_TIGER[]   = { 0,1,2,0, 0,1,2,0, 2,3,4, 2,3,4, -1 };
static const int SONG_JOY[]     = { 2,2,3,4, 4,3,2,1, 0,0,1,2, 2,1,1, -1 };
static const int SONG_JASMINE[] = { 2,2,4,5,7,7,5, 4,4,5,4,2, 4,4,2,1,2,4,2, 1,0,1,2,1,0, -1 };
static const int SONG_BEE[]     = { 4,2,2, 3,1,1, 0,1,2,3,4,4,4, 4,2,2, 3,1,1, 0,2,4,4,0, -1 };

static const int *note_song_melody(int song_idx) {
    switch (song_idx) {
        case 1: return SONG_TWINKLE;
        case 2: return SONG_TIGER;
        case 3: return SONG_JOY;
        case 4: return SONG_JASMINE;
        case 5: return SONG_BEE;
        default: return NULL;
    }
}

static int note_target_key(const McAppState *app) {
    const int *mel = note_song_melody(app->note_song);
    if (!mel) return -1;
    int len = 0;
    while (mel[len] >= 0) len++;
    if (len == 0) return -1;
    return mel[app->note_song_step % len];
}

static void render_note(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    const char *inst_names[4] = { "木琴", "钢琴", "电子", "架子鼓" };
    const char *song_names[NOTE_SONG_COUNT] = { "选歌", "小星星", "两只虎", "欢乐颂", "茉莉花", "小蜜蜂" };
    bool is_rhy = (app->note_mode == 1);
    bool is_drum = (!is_rhy && (app->note_inst & 3) == 3);

    /* Top 3 compact control pills: Mode (自由弹/掉方块) | Instrument | Song */
    draw_mc_panel(fb, 8, 32, 98, 36, is_rhy ? 0xFF3E1850u : 0xFF143444u,
                  is_rhy ? C_GOLD : C_CYAN, is_rhy);
    draw_text_center_fit(fb, 57, 37, is_rhy ? "掉方块" : "自由弹", C_WHITE, FONT_24, 90);

    draw_mc_panel(fb, 112, 32, 94, 36, is_drum ? 0xFF3E1C1Au : 0xFF1A2840u,
                  is_drum ? C_ORANGE : C_PURPLE, false);
    draw_text_center_fit(fb, 159, 37, inst_names[app->note_inst & 3], C_WHITE, FONT_24, 86);

    int sidx = app->note_song % NOTE_SONG_COUNT;
    draw_mc_panel(fb, 212, 32, 100, 36, sidx ? 0xFF2C2610u : 0xFF162C38u,
                  sidx ? C_GOLD : C_CYAN, sidx != 0);
    draw_text_center_fit(fb, 262, 37, song_names[sidx], C_WHITE, FONT_24, 92);

    if (is_rhy) {
        /* Mode 1: 4-Lane Rhythm-Drop Mini-Game ("掉方块" — 劲乐团/钢琴块!) */
        static const uint32_t LANE_COLS[4] = { C_RED, C_GOLD, C_GRASS, C_CYAN };
        static const char *LANE_TAGS[4] = { "1 2", "3 4", "5 6", "7 高" };

        /* Draw 4 vertical rhythm tracks (x = 12 + lane*75, w = 71) */
        for (int l = 0; l < 4; l++) {
            int lx = 12 + l * 75;
            bool fl = (now_ms < app->rhy_lane_flash_ms[l]);
            uint32_t lane_bg = fl ? blend_px(0xFF0E1620u, LANE_COLS[l], 65) : 0xFF0C141Cu;
            fill_rect(fb, lx, 72, 71, 174, lane_bg);
            fill_rect(fb, lx, 72, 2, 174, 0xFF1A2A38u);
            fill_rect(fb, lx + 69, 72, 2, 174, 0xFF1A2A38u);
        }

        /* Golden target hit zone across all 4 lanes (y = 208..244) */
        fill_rect(fb, 10, 208, 300, 36, 0x28FFD23Fu);
        fill_rect(fb, 10, 208, 300, 2, C_GOLD);
        fill_rect(fb, 10, 242, 300, 2, C_GOLD);

        /* Falling glowing musical blocks with note numbers! */
        bool lane_ready[4] = { false, false, false, false };
        for (int i = 0; i < MC_RHY_MAX_NOTES; i++) {
            if (!app->rhy_notes[i].active) continue;
            int l = app->rhy_notes[i].lane & 3;
            int nk = app->rhy_notes[i].note_key & 7;
            int by = (int)app->rhy_notes[i].y;
            if (by >= 166 && by <= 258) lane_ready[l] = true;
            if (by < 92 || by > 256) continue;
            int bx = 16 + l * 75;
            uint32_t bc = LANE_COLS[l];
            bool in_zone = (by >= 190 && by <= 246);
            uint32_t fill = in_zone ? blend_px(bc, C_WHITE, 55) : bc;
            draw_mc_panel(fb, bx, by - 16, 63, 34, fill, in_zone ? C_WHITE : 0xFF091016u, in_zone);
            bool dark_txt = (l == 1 || l == 3);
            draw_text_center_clean(fb, bx + 31, by - 12, NOTE_LABELS[nk],
                                   dark_txt ? C_BG_DARK : C_WHITE, FONT_24, !dark_txt);
        }

        /* Clean dark HUD bar at top of playfield so Score & Combo never clash with lane lines */
        fill_rect(fb, 10, 72, 300, 28, 0xD8091118u);
        char hbuf[24];
        snprintf(hbuf, sizeof(hbuf), "分 %d", app->rhy_score);
        draw_text(fb, 18, 73, hbuf, C_WHITE, FONT_24);
        if (app->rhy_combo >= 2) {
            snprintf(hbuf, sizeof(hbuf), "连击 x%d", app->rhy_combo);
            int cw = measure_text(hbuf, FONT_24);
            draw_text(fb, 302 - cw, 73, hbuf, C_GOLD, FONT_24);
        }

        /* 4 Giant Bottom Tap Pads (y = 248..312) with high-contrast labels */
        for (int l = 0; l < 4; l++) {
            int lx = 12 + l * 75;
            bool fl = (now_ms < app->rhy_lane_flash_ms[l]);
            bool cue = lane_ready[l];
            uint32_t bc = LANE_COLS[l];
            uint32_t fill = fl ? bc : cue ? blend_px(bc, C_WHITE, 55) : blend_px(C_BG_CARD, bc, 95);
            uint32_t bdr = (fl || cue) ? C_WHITE : bc;
            draw_mc_panel(fb, lx, 248, 71, 64, fill, bdr, fl || cue);
            bool dark_txt = (l == 1 && (fl || cue)) || (l == 3 && (fl || cue));
            draw_text_center_clean(fb, lx + 35, 267, LANE_TAGS[l],
                                   dark_txt ? C_BG_DARK : C_WHITE, FONT_24, !dark_txt);
        }

        /* Song Completed Celebration Overlay */
        if (app->rhy_done) {
            draw_mc_panel(fb, 34, 96, 252, 134, 0xF0142230u, C_GOLD, true);
            draw_text_center(fb, 160, 108, "弹完啦 真棒!", C_GOLD, FONT_28);
            snprintf(hbuf, sizeof(hbuf), "得分 %d", app->rhy_score);
            draw_text_center(fb, 160, 146, hbuf, C_WHITE, FONT_28);
            draw_mc_panel(fb, 84, 184, 152, 38, 0xFF1A462Bu, C_GRASS, true);
            draw_text_center(fb, 160, 190, "再玩一次", C_WHITE, FONT_24);
        }
        return;
    }

    /* Mode 0: Classic Free-Play 8-Key Piano / Real 8-Piece Drum Kit */
    int nb_bounce = (now_ms < app->note_hit_ms + 160) ? -7 : 0;
    draw_sprite16(fb, MC_ICON_NOTE, 160 - 40, 80 + nb_bounce, 5, false);

    int target = is_drum ? -1 : note_target_key(app);
    bool blink = ((now_ms / 240) % 2) == 0;
    for (int i = 0; i < 8; i++) {
        int col = i & 3, row = i >> 2;
        int x = 10 + col * 76;
        int y = 172 + row * 72;
        int w = 72, h = 66;
        bool active = (app->note_last_key == i && now_ms < app->note_hit_ms + 180);
        bool guide = (target == i);
        uint32_t base_col = NOTE_COLORS[i];
        uint32_t fill = active ? base_col : (guide && blink) ? blend_px(base_col, C_WHITE, 90)
                                                             : blend_px(C_BG_CARD, base_col, is_drum ? 82 : 110);
        uint32_t bdr = (guide || active) ? C_WHITE : base_col;
        draw_mc_panel(fb, x, y, w, h, fill, bdr, guide || active);
        bool light_bg = (guide && blink) || (active && (i >= 1 && i <= 4));
        if (is_drum) {
            draw_text_center_clean(fb, x + w / 2, y + 20, DRUM_LABELS[i],
                                   light_bg ? C_BG_DARK : C_WHITE, FONT_24, !light_bg);
        } else {
            draw_text_center_clean(fb, x + w / 2, y + 18, NOTE_LABELS[i],
                                   light_bg ? C_BG_DARK : C_WHITE, FONT_28, !light_bg);
        }
    }
}

/* ---------- Screen 9: 敲木鱼 (Today + Total + Blind Screen-Off Tap + 100 Fireworks!) ---------- */
static void render_woodfish(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    /* Calm zen dark backdrop */
    fill_rect(fb, 0, 28, MC_FB_W, MC_FB_H - 28, 0xFF0A0E12u);
    draw_topbar(fb, app, now_ms);

    /* Today & Total counters */
    char tbuf[32], abuf[32];
    snprintf(tbuf, sizeof(tbuf), "今日 %d", app->col.stats.woodfish_today);
    snprintf(abuf, sizeof(abuf), "累计 %d", app->col.stats.woodfish_total);
    draw_text_center(fb, 86, 36, tbuf, C_GOLD, FONT_24);
    draw_text_center(fb, 232, 36, abuf, C_WHITE, FONT_24);

    /* Center Woodfish with ripple + squash-bounce */
    int cx = 160, cy = 158;
    bool hit = (now_ms < app->wf_bounce_until_ms);
    if (hit) {
        int r = 74 + (int)((app->wf_bounce_until_ms - now_ms) / 10);
        draw_circle_ring(fb, cx, cy, r, 3, C_GOLD);
        draw_filled_circle(fb, cx, cy, 72, 0x26FFD23Fu);
    } else {
        draw_circle_ring(fb, cx, cy, 76, 2, 0xFF282218u);
    }
    int dy = hit ? 5 : 0;
    draw_sprite16(fb, MC_ICON_WOODFISH, cx - 64, cy - 64 + dy, 8, false);

    /* Bottom style pill (centered with speaker cue + safe margins so rapid tapping never flips!) */
    const char *styles[3] = { "木鱼", "颂钵", "纯震动" };
    draw_mc_panel(fb, 68, 262, 184, 46, 0xFF1C1914u, C_GOLD, false);
    draw_sprite16(fb, MC_ICON_SPEAKER, 82, 277, 1, false);
    draw_text_center(fb, 170, 271, styles[app->col.stats.woodfish_style % 3], C_WHITE, FONT_28);
}

/* ---------- Shared Bottom 3 Giant Buttons for Play-to-Learn Screens ---------- */
static void render_learn_3buttons(const McAppState *app, uint32_t *fb, int font_sz) {
    const McLearnState *ln = &app->learn;
    static const uint32_t btn_acc[3] = { C_CYAN, C_GOLD, C_PURPLE };
    for (int i = 0; i < 3; i++) {
        int x = 12 + i * 101;
        int y = 218;
        int w = 94, h = 92;
        uint32_t fill = C_BG_CARD;
        uint32_t bdr = btn_acc[i];
        bool hi = false;
        if (ln->selected_slot >= 0) {
            if (i == ln->correct_slot && ln->answered_ok) {
                fill = 0xFF1B5228u; bdr = C_GRASS; hi = true;
            } else if (i == ln->selected_slot && !ln->answered_ok) {
                fill = 0xFF421A20u; bdr = C_ORANGE; hi = true;
            }
        }
        draw_mc_panel(fb, x, y, w, h, fill, bdr, hi);
        int ty = (font_sz >= FONT_36) ? (y + 24) : (font_sz == FONT_28 ? (y + 28) : (y + 32));
        draw_text_center(fb, x + w / 2, ty, ln->choices[i], C_WHITE, font_sz);
    }
}

static void render_learn_header_badges(const McAppState *app, uint32_t *fb, uint64_t now_ms,
                                       const char *pill_text, uint32_t pill_col) {
    /* Top-right stage/mode pill */
    draw_mc_panel(fb, 198, 32, 112, 34, 0xFF152534u, pill_col, false);
    draw_text_center(fb, 254, 36, pill_text, C_WHITE, FONT_24);

    /* Streak 3-dot egg progress indicator on top-left below Back */
    int streak = app->col.stats.learn_streak;
    for (int i = 0; i < 3; i++) {
        uint32_t dc = (i < streak) ? C_GRASS : 0xFF223442u;
        fill_rect(fb, 14 + i * 22, 42, 16, 16, C_BORDER_DK);
        fill_rect(fb, 16 + i * 22, 44, 12, 12, dc);
    }
    draw_sprite16(fb, MC_ICON_EGG, 82, 40, 1, streak < 3);

    /* Live Voice-Answer Mic indicator when listening */
    if (app->learn.voice_listening) {
        bool pulse = ((now_ms / 180) % 2) == 0;
        draw_filled_circle(fb, 152, 49, pulse ? 15 : 13, 0x601EE8E0u);
        draw_sprite16(fb, MC_ICON_MIC, 144, 41, 1, false);
    }
    /* Toast banner (unlock celebration or gentle tap fallback hint) */
    if (now_ms < app->learn.toast_until_ms && app->learn.hint_toast[0]) {
        draw_mc_panel(fb, 24, 174, 272, 36, 0xE810202Cu, C_GOLD, true);
        draw_text_center(fb, 160, 179, app->learn.hint_toast, C_GOLD, FONT_24);
    }
}

/* ---------- Screen 10: 英语自然拼读 (m / a / t -> mat & 26 Letters!) ---------- */
static void render_english(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);
    const McLearnState *ln = &app->learn;
    int eid = ln->eng_item_id;
    if (eid < 0 || eid >= MC_ENG_COUNT) eid = 0;
    const McEngItem *it = &MC_ENG_ITEMS[eid];

    draw_mc_panel(fb, 12, 70, 296, 140, ln->answered_ok ? 0xFF153424u : C_BG_CARD,
                  ln->answered_ok ? C_GRASS : C_CYAN, ln->answered_ok);

    if (it->is_blend) {
        /* Distinct color-coded Phonics phoneme tiles (e.g. [m] [a] [t] -> mat!) */
        char letters[4] = {0};
        int nl = 0;
        for (const char *p = it->tiles; *p && nl < 4; p++) {
            if (*p != '-') letters[nl++] = *p;
        }
        static const uint32_t tile_cols[3] = { C_RED, C_GOLD, C_CYAN };
        int tw = 64, gap = 12;
        int total_w = nl * tw + (nl - 1) * gap;
        int sx = 160 - total_w / 2;
        int active_tile = (int)(((now_ms - ln->q_start_ms) / 550) % (uint64_t)(nl + 1));
        for (int i = 0; i < nl; i++) {
            bool glow = ln->answered_ok || (active_tile == i) || (active_tile == nl);
            uint32_t tc = tile_cols[i % 3];
            draw_mc_panel(fb, sx + i * (tw + gap), 82, tw, 68,
                          glow ? blend_px(C_BG_DARK, tc, 150) : C_BG_SLOT,
                          glow ? C_WHITE : tc, glow);
            char ls[2] = { letters[i], '\0' };
            draw_text_center(fb, sx + i * (tw + gap) + tw / 2, 96, ls,
                             (glow && (i % 3 == 1)) ? C_WHITE : C_WHITE, FONT_36);
        }
        /* Prop icon + Chinese meaning cue below tiles */
        const uint32_t *prop = (it->prop_icon == 1) ? MC_ICON_MAT :
                               (it->prop_icon == 2) ? MC_ICON_APPLE :
                               (it->prop_icon == 3) ? MC_ICON_SUN :
                               (it->prop_icon == 4) ? MC_MOBS[28].sprite :
                               (it->prop_icon == 5) ? MC_MOBS[11].sprite : MC_ICON_ABC;
        draw_sprite16(fb, prop, 54, 160, 2, false);
        draw_text(fb, 100, 164, it->cue, C_GOLD, FONT_28);
    } else {
        /* Single letter Phonics card: giant letter + friendly cue + speaker tap prompt */
        const uint32_t *prop = (it->prop_icon == 2) ? MC_ICON_APPLE :
                               (it->prop_icon == 4) ? MC_MOBS[28].sprite :
                               (it->prop_icon == 5) ? MC_MOBS[11].sprite : MC_ICON_SPEAKER;
        if (ln->answered_ok) {
            draw_text_2x_center(fb, 160, 74, it->answer, C_GOLD);
            draw_text_center(fb, 160, 168, it->cue, C_GRASS, FONT_28);
        } else {
            draw_sprite16(fb, prop, 44, 96, 4, false);
            draw_text_center(fb, 206, 86, it->answer, C_CYAN, FONT_36);
            draw_text_center(fb, 206, 144, it->cue, C_WHITE, FONT_24);
        }
    }

    render_learn_3buttons(app, fb, it->is_blend ? FONT_28 : FONT_36);
    render_learn_header_badges(app, fb, now_ms, mc_learn_eng_stage_name(app->col.stats.eng_stage), C_CYAN);
}

/* ---------- Screen 11: 趣味数学 (4 Modes: <=10 Visual / <=20 Carry-Borrow / Compare & Pattern / Story & Mul-Div!) ---------- */
static void render_math(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);
    const McLearnState *ln = &app->learn;

    draw_mc_panel(fb, 12, 70, 296, 140, ln->answered_ok ? 0xFF153424u : C_BG_CARD,
                  C_GRASS, ln->answered_ok);

    if (mc_learn_math_is_visual10(ln)) {
        if (ln->math_op == MC_MATH_OP_ADD) {
            /* Visual Addition <=10: left red apples + right green gems in tidy rows */
            for (int i = 0; i < ln->math_a; i++) {
                int col = i % 3, row = i / 3;
                draw_sprite16(fb, MC_ICON_APPLE, 24 + col * 34, 82 + row * 34, 2, false);
            }
            draw_text_center(fb, 156, 98, "+", C_GOLD, FONT_36);
            for (int i = 0; i < ln->math_b; i++) {
                int col = i % 3, row = i / 3;
                draw_sprite16(fb, MC_ICON_GEM, 182 + col * 34, 82 + row * 34, 2, false);
            }
        } else {
            /* Visual Subtraction <=10: tidy 2x5 array, last math_b items crossed out! */
            for (int i = 0; i < ln->math_a; i++) {
                int col = i % 5, row = i / 5;
                int sx = 34 + col * 52;
                int sy = 80 + row * 40;
                bool gone = (i >= ln->math_a - ln->math_b);
                draw_sprite16(fb, MC_ICON_APPLE, sx, sy, 2, gone);
                if (gone) {
                    draw_line(fb, sx + 2, sy + 2, sx + 30, sy + 30, 3, C_RED);
                    draw_line(fb, sx + 30, sy + 2, sx + 2, sy + 30, 3, C_RED);
                }
            }
        }
        char eq[36];
        if (ln->answered_ok) {
            if (ln->math_op == MC_MATH_OP_ADD) snprintf(eq, sizeof(eq), "%d + %d = %d", ln->math_a, ln->math_b, ln->math_ans);
            else snprintf(eq, sizeof(eq), "%d - %d = %d", ln->math_a, ln->math_b, ln->math_ans);
        } else {
            snprintf(eq, sizeof(eq), "%s", ln->prompt_main);
        }
        draw_text_center(fb, 160, 168, eq, ln->answered_ok ? C_GOLD : C_WHITE, FONT_28);
    } else if (ln->math_op == MC_MATH_OP_MUL) {
        /* Visual Grouped Multiplication Intro: concrete glowing boxes of apples! */
        int groups = ln->math_a;
        int per = ln->math_b;
        int gw = (groups <= 2) ? 132 : (groups == 3 ? 88 : 66);
        int gap = 6;
        int total_w = groups * gw + (groups - 1) * gap;
        int sx0 = 160 - total_w / 2;
        for (int g = 0; g < groups; g++) {
            int gx = sx0 + g * (gw + gap);
            draw_mc_panel(fb, gx, 80, gw, 82, 0xFF142634u, C_GOLD, false);
            int cols = (per <= 2) ? 2 : (per <= 4) ? 2 : 3;
            int step = (cols == 3 || groups >= 4) ? 20 : 34;
            int ix0 = gx + (gw - cols * step) / 2 + 2;
            for (int k = 0; k < per; k++) {
                int c = k % cols, r = k / cols;
                draw_sprite16(fb, MC_ICON_APPLE, ix0 + c * step, 90 + r * 28,
                              (cols == 3 || groups >= 4) ? 1 : 2, false);
            }
        }
        char eq[36];
        if (ln->answered_ok) snprintf(eq, sizeof(eq), "%d组×%d = %d", ln->math_a, ln->math_b, ln->math_ans);
        else snprintf(eq, sizeof(eq), "%s", ln->prompt_main);
        draw_text_center(fb, 160, 168, eq, ln->answered_ok ? C_GOLD : C_WHITE, FONT_28);
    } else {
        /* Rich Card Layout for <=20 Carry/Borrow, Compare (> < =), Sequence Pattern, Fair Division & Story! */
        const uint32_t *badge = (ln->math_op == MC_MATH_OP_CMP) ? MC_ICON_STAR :
                                (ln->math_op == MC_MATH_OP_SEQ) ? MC_ICON_BOLT :
                                (ln->math_op == MC_MATH_OP_DIV) ? MC_ICON_APPLE :
                                (ln->math_op == MC_MATH_OP_STORY) ? MC_MOBS[12].sprite : MC_ICON_GEM;
        draw_sprite16(fb, badge, 24, 82, 2, false);

        char eq[44];
        if (ln->answered_ok && ln->math_op == MC_MATH_OP_ADD) {
            snprintf(eq, sizeof(eq), "%d + %d = %d", ln->math_a, ln->math_b, ln->math_ans);
        } else if (ln->answered_ok && ln->math_op == MC_MATH_OP_SUB) {
            snprintf(eq, sizeof(eq), "%d - %d = %d", ln->math_a, ln->math_b, ln->math_ans);
        } else if (ln->answered_ok && ln->math_op == MC_MATH_OP_CMP) {
            const char *sym = (ln->math_ans > 0) ? ">" : (ln->math_ans < 0 ? "<" : "=");
            snprintf(eq, sizeof(eq), "答案: %s", sym);
        } else if (ln->answered_ok) {
            snprintf(eq, sizeof(eq), "答案 = %d !", ln->math_ans);
        } else {
            snprintf(eq, sizeof(eq), "%.43s", ln->prompt_main);
        }
        int fs = (measure_text(eq, FONT_36) <= 236) ? FONT_36 :
                 (measure_text(eq, FONT_28) <= 264) ? FONT_28 : FONT_24;
        draw_text_center_clip(fb, 168, (fs == FONT_36) ? 92 : 98, eq,
                              ln->answered_ok ? C_GOLD : C_WHITE, fs, 268);

        /* Make-10 hint pill or friendly sub-prompt at bottom of card */
        fill_rect(fb, 22, 162, 276, 36, 0xFF102432u);
        draw_text_center_clip(fb, 160, 167, ln->prompt_sub, C_GOLD, FONT_24, 268);
    }

    render_learn_3buttons(app, fb, FONT_36);
    render_learn_header_badges(app, fb, now_ms, mc_learn_math_mode_name(ln->sub_mode), C_GRASS);
}

/* ---------- Screen 12: 快乐识字 (84-Char Curriculum + Listen/Fill-in-Blank Dual Modes!) ---------- */
static const uint32_t *hanzi_icon_for(const McHanziItem *it) {
    if (it->mob_sprite >= 0 && it->mob_sprite < MC_MOB_COUNT) return MC_MOBS[it->mob_sprite].sprite;
    switch (it->special_icon) {
        case 0: return MC_ICON_FIRE;
        case 1: return MC_ICON_RAIN;
        case 2: return MC_ICON_BOLT;
        case 3: return MC_ICON_SUN;
        case 4: return MC_ICON_TREE;
        case 5: return MC_ICON_FISH;
        case 6: return MC_ICON_STAR;
        case 7: return MC_ICON_GEM;
        case 8: return MC_ICON_WAVE;
        default: return MC_ICON_FLY;
    }
}

static void render_hanzi(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);
    const McLearnState *ln = &app->learn;
    int hid = ln->hanzi_id;
    if (hid < 0 || hid >= MC_HANZI_COUNT) hid = 0;
    const McHanziItem *it = &MC_HANZI_ITEMS[hid];
    bool fill_mode = ((ln->sub_mode % mc_learn_hanzi_mode_count()) == MC_HANZI_MODE_FILL);

    draw_mc_panel(fb, 12, 70, 296, 140, ln->answered_ok ? 0xFF202E1Cu : C_BG_CARD,
                  C_GOLD, ln->answered_ok);

    if (ln->answered_ok) {
        /* Giant 72px 2x-rendered Hanzi celebration + matching prop icon! */
        draw_sprite16(fb, hanzi_icon_for(it), 36, 98, 4, false);
        draw_text_2x_center(fb, 186, 84, it->ch, C_GOLD);
        draw_text_center(fb, 186, 166, it->word, C_GRASS, FONT_28);
    } else if (fill_mode) {
        /* Mode 1: Fun Word Fill-in-Blank ("大 _ 猫" + vivid clue!) */
        int bob = (int)(3.0f * sinf((float)now_ms * 0.006f));
        draw_sprite16(fb, hanzi_icon_for(it), 24, 96 + bob, 3, false);
        draw_text_center_clip(fb, 192, 92, ln->prompt_main, C_WHITE, FONT_36, 212);
        fill_rect(fb, 24, 160, 272, 36, 0xFF142836u);
        draw_text_center_clip(fb, 160, 166, ln->prompt_sub, C_GOLD, FONT_24, 260);
    } else {
        /* Mode 0: Vivid visual prop + speaker cue to associate word meaning -> character! */
        int bob = (int)(3.0f * sinf((float)now_ms * 0.006f));
        draw_sprite16(fb, hanzi_icon_for(it), 44, 92 + bob, 5, false);
        draw_text_center(fb, 212, 96, it->word, C_WHITE, FONT_28);
        draw_mc_panel(fb, 152, 142, 120, 42, 0xFF143444u, C_CYAN, false);
        draw_sprite16(fb, MC_ICON_SPEAKER, 164, 155, 1, false);
        draw_text(fb, 188, 149, "再听", C_WHITE, FONT_24);
    }

    render_learn_3buttons(app, fb, FONT_36);
    render_learn_header_badges(app, fb, now_ms, mc_learn_hanzi_mode_name(ln->sub_mode), C_GOLD);
}

/* ---------- Screen 13: 电台与音乐 (User-Configurable Radio + Local Music Library!) ---------- */
static void render_radio(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    /* Top segmented tabs: 网络电台 | 本地音乐 */
    draw_mc_panel(fb, 12, 32, 144, 38, app->radio_tab == 0 ? 0xFF163D52u : C_BG_CARD,
                  app->radio_tab == 0 ? C_CYAN : C_BORDER_LT, app->radio_tab == 0);
    draw_text_center(fb, 84, 38, "网络电台", C_WHITE, FONT_24);

    draw_mc_panel(fb, 164, 32, 144, 38, app->radio_tab == 1 ? 0xFF4A1822u : C_BG_CARD,
                  app->radio_tab == 1 ? C_RED : C_BORDER_LT, app->radio_tab == 1);
    draw_text_center(fb, 236, 38, "本地音乐", C_WHITE, FONT_24);

    if (app->radio_tab == 0) {
        if (app->radio.count <= 0) {
            draw_mc_panel(fb, 12, 78, 296, 156, C_BG_CARD, C_CYAN_MID, false);
            draw_sprite16(fb, MC_ICON_RADIO, 160 - 24, 92, 3, false);
            draw_text_center(fb, 160, 152, "自定义网络电台", C_WHITE, FONT_28);
            draw_text_center(fb, 160, 192, "请配置 radio.conf", C_GOLD, FONT_24);

            draw_mc_panel(fb, 34, 242, 252, 66, 0xFF163648u, C_CYAN, true);
            draw_text_center(fb, 160, 260, "去听本地音乐", C_WHITE, FONT_28);
            return;
        }
        int ridx = app->col.stats.radio_idx % app->radio.count;
        if (ridx < 0) ridx = 0;
        const McRadioStation *st = &app->radio.items[ridx];

        draw_mc_panel(fb, 12, 78, 296, 156, C_BG_CARD,
                      app->media_playing ? C_CYAN : C_BLUE, app->media_playing);
        draw_sprite16(fb, MC_ICON_RADIO, 24, 86, 3, false);
        /* Category tag pill */
        fill_rect(fb, 84, 94, 68, 28, 0xFF163648u);
        draw_text_center_clip(fb, 118, 95, st->tag, C_CYAN, FONT_24, 64);
        /* Station number */
        char idx_s[16];
        snprintf(idx_s, sizeof(idx_s), "%d/%d", ridx + 1, app->radio.count);
        draw_text(fb, 296 - measure_text(idx_s, FONT_24), 95, idx_s, C_GRAY, FONT_24);

        /* Station name */
        draw_text_center_clip(fb, 160, 144, st->name, C_WHITE, FONT_28, 272);

        /* Equalizer or status */
        if (!app->hw.wifi_connected) {
            draw_text_center(fb, 160, 188, "请先连Wi-Fi", C_ORANGE, FONT_24);
        } else if (app->media_error) {
            draw_text_center(fb, 160, 188, "连接失败 点重试", C_RED, FONT_24);
        } else if (app->media_buffering) {
            draw_text_center(fb, 160, 188, "连接电台中...", C_GOLD, FONT_24);
        } else if (app->media_playing && !app->media_paused) {
            for (int b = 0; b < 9; b++) {
                int h = 8 + (int)((sinf((float)now_ms * 0.011f + (float)b * 0.9f) + 1.0f) * 12.0f);
                fill_rect(fb, 92 + b * 16, 218 - h, 10, h, (b & 1) ? C_CYAN : C_GRASS);
            }
        } else {
            draw_text_center(fb, 160, 188, "点中间开始听", C_GRAY, FONT_24);
        }

        /* Bottom controls: 上一台 | 播放/暂停 | 下一台 */
        draw_mc_panel(fb, 12, 242, 86, 66, C_BG_CARD, C_CYAN_MID, false);
        draw_text_center(fb, 55, 260, "<", C_WHITE, FONT_28);

        bool active_play = (app->media_playing && !app->media_paused);
        draw_mc_panel(fb, 108, 242, 104, 66, active_play ? 0xFF3E2216u : 0xFF1A462Bu,
                      active_play ? C_ORANGE : C_GRASS, true);
        draw_text_center(fb, 160, 260, active_play ? "暂停" : "播放", C_WHITE, FONT_28);

        draw_mc_panel(fb, 222, 242, 86, 66, C_BG_CARD, C_CYAN_MID, false);
        draw_text_center(fb, 265, 260, ">", C_WHITE, FONT_28);
    } else {
        /* Local Music Tab (3-Level Drill-Down: 我的专辑 -> 歌曲列表 -> 播放器!) */
        const McMusicStatus *ms = &app->music;
        if (ms->ready && ms->playlist_count > 0) {
            bool has_now = (app->media_playing || ms->playing_id > 0);
            if (app->music_view == 0) {
                /* ===== Level 0: 我的专辑 (4 rows/page) ===== */
                draw_text(fb, 16, 78, "本地歌单", C_GOLD, FONT_24);
                if (has_now) {
                    draw_mc_panel(fb, 180, 73, 60, 34, 0xFF1A462Bu, C_GRASS, false);
                    draw_text_center(fb, 210, 78, "播>", C_WHITE, FONT_24);
                }
                draw_mc_panel(fb, 246, 73, 62, 34, 0xFF182A3Cu, C_CYAN_MID, false);
                draw_text_center(fb, 277, 78, "刷新", C_CYAN, FONT_24);

                int pl_pages = (ms->playlist_count + 3) / 4;
                if (pl_pages < 1) pl_pages = 1;
                int pg = app->music_pl_page;
                if (pg < 0) pg = 0;
                if (pg >= pl_pages) pg = pl_pages - 1;

                for (int r = 0; r < 4; r++) {
                    int idx = pg * 4 + r;
                    if (idx >= ms->playlist_count) break;
                    int ry = 110 + r * 42;
                    const McMusicPlaylist *pl = &ms->playlists[idx];
                    bool is_cur = (idx == ms->playlist_idx);
                    uint32_t fill = is_cur ? 0xFF2C1720u : C_BG_CARD;
                    uint32_t bdr  = is_cur ? C_RED : C_BORDER_LT;
                    draw_mc_panel(fb, 12, ry, 296, 38, fill, bdr, is_cur);

                    char cnt_s[24];
                    if (pl->track_count > 0) snprintf(cnt_s, sizeof(cnt_s), "%d首", pl->track_count);
                    else snprintf(cnt_s, sizeof(cnt_s), ">");
                    int cw = measure_text(cnt_s, FONT_24);
                    int name_max = 264 - cw;
                    if (name_max < 120) name_max = 120;
                    draw_text_clip(fb, 22, ry + 7, pl->name, is_cur ? C_GOLD : C_WHITE, FONT_24, name_max);
                    draw_text(fb, 298 - cw, ry + 7, cnt_s, is_cur ? C_GOLD : C_GRAY, FONT_24);
                }

                /* Bottom Pager */
                draw_mc_panel(fb, 12, 280, 86, 34, C_BG_CARD, C_BORDER_LT, false);
                draw_text_center(fb, 55, 285, "<", C_WHITE, FONT_24);
                char pstr[28];
                snprintf(pstr, sizeof(pstr), "%d/%d", pg + 1, pl_pages);
                draw_text_center(fb, 160, 285, pstr, C_GRAY, FONT_24);
                draw_mc_panel(fb, 222, 280, 86, 34, C_BG_CARD, C_BORDER_LT, false);
                draw_text_center(fb, 265, 285, ">", C_WHITE, FONT_24);
            } else if (app->music_view == 1) {
                /* ===== Level 1: 歌曲列表 (4 songs/page, tap any song -> Play & Player!) ===== */
                draw_mc_panel(fb, 12, 73, 76, 34, 0xFF281620u, C_RED, false);
                draw_text_center(fb, 50, 78, "<歌单", C_WHITE, FONT_24);

                const char *plname = (ms->playlist_idx >= 0 && ms->playlist_idx < ms->playlist_count)
                                     ? ms->playlists[ms->playlist_idx].name : "歌单";
                int pl_max_w = has_now ? 148 : 210;
                draw_text_clip(fb, 94, 78, plname, C_GOLD, FONT_24, pl_max_w);

                if (has_now) {
                    draw_mc_panel(fb, 250, 73, 58, 34, 0xFF1A462Bu, C_GRASS, false);
                    draw_text_center(fb, 279, 78, "播>", C_WHITE, FONT_24);
                }

                if (ms->track_count <= 0) {
                    draw_mc_panel(fb, 12, 114, 296, 154, C_BG_CARD, C_BORDER_LT, false);
                    draw_text_center(fb, 160, 174, "歌单为空", C_GRAY, FONT_28);
                } else {
                    int tr_pages = (ms->track_count + 3) / 4;
                    if (tr_pages < 1) tr_pages = 1;
                    int pg = app->music_tr_page;
                    if (pg < 0) pg = 0;
                    if (pg >= tr_pages) pg = tr_pages - 1;

                    for (int r = 0; r < 4; r++) {
                        int idx = pg * 4 + r;
                        if (idx >= ms->track_count) break;
                        int ry = 110 + r * 42;
                        const McMusicTrack *tr = &ms->tracks[idx];
                        bool is_now = (ms->playing_id > 0 && tr->id == ms->playing_id);
                        draw_mc_panel(fb, 12, ry, 296, 38,
                                      is_now ? 0xFF341822u : C_BG_CARD,
                                      is_now ? C_RED : C_BORDER_LT, is_now);
                        fill_rect(fb, 16, ry + 10, 3, 18, C_GRASS);

                        if (is_now) {
                            for (int b = 0; b < 3; b++) {
                                int bh = (app->media_playing && !app->media_paused)
                                         ? (6 + (int)((sinf((float)now_ms * 0.012f + (float)b * 1.4f) + 1.0f) * 6.0f))
                                         : (8 + b * 3);
                                fill_rect(fb, 20 + b * 6, ry + 28 - bh, 4, bh, C_GOLD);
                            }
                        } else {
                            char num_s[16];
                            snprintf(num_s, sizeof(num_s), "%02d", idx + 1);
                            draw_text(fb, 20, ry + 7, num_s, C_GRAY, FONT_24);
                        }

                        if (tr->artist[0]) {
                            draw_text_clip(fb, 52, ry + 7, tr->title, is_now ? C_GOLD : C_WHITE, FONT_24, 166);
                            draw_text_clip(fb, 224, ry + 7, tr->artist, C_GRAY, FONT_24, 78);
                        } else {
                            draw_text_clip(fb, 52, ry + 7, tr->title, is_now ? C_GOLD : C_WHITE, FONT_24, 246);
                        }
                    }

                    /* Bottom Pager */
                    draw_mc_panel(fb, 12, 280, 86, 34, C_BG_CARD, C_BORDER_LT, false);
                    draw_text_center(fb, 55, 285, "<", C_WHITE, FONT_24);
                    char pstr[28];
                    snprintf(pstr, sizeof(pstr), "%d/%d", pg + 1, tr_pages);
                    draw_text_center(fb, 160, 285, pstr, C_GRAY, FONT_24);
                    draw_mc_panel(fb, 222, 280, 86, 34, C_BG_CARD, C_BORDER_LT, false);
                    draw_text_center(fb, 265, 285, ">", C_WHITE, FONT_24);
                }
            } else {
                /* ===== Level 2: 播放器 (Now Playing + Progress Seek + Play Mode!) ===== */
                draw_mc_panel(fb, 12, 73, 80, 34, 0xFF281620u, C_RED, false);
                draw_text_center(fb, 52, 78, "<歌曲", C_WHITE, FONT_24);

                draw_mc_panel(fb, 98, 73, 70, 34, 0xFF1A2836u, C_BORDER_LT, false);
                draw_text_center(fb, 133, 78, "歌单", C_WHITE, FONT_24);

                const char *mode_lbl = (ms->play_mode == 1) ? "随机播放" :
                                       (ms->play_mode == 2) ? "单曲循环" : "顺序播放";
                uint32_t mode_bdr = (ms->play_mode == 1) ? C_PURPLE :
                                    (ms->play_mode == 2) ? C_GOLD : C_CYAN;
                draw_mc_panel(fb, 174, 73, 134, 34, 0xFF182836u, mode_bdr, false);
                draw_text_center(fb, 241, 78, mode_lbl, C_WHITE, FONT_24);

                draw_mc_panel(fb, 12, 112, 296, 124, C_BG_CARD, C_RED, app->media_playing);

                const char *title_s = ms->playing_title;
                const char *artist_s = ms->playing_artist;
                int dur_s = ms->playing_dur_sec;
                if (!title_s[0] && ms->track_count > 0) {
                    int ti = ms->track_idx % ms->track_count;
                    title_s = ms->tracks[ti].title;
                    artist_s = ms->tracks[ti].artist;
                    dur_s = ms->tracks[ti].duration_sec;
                }
                if (!title_s[0]) title_s = "请选一首歌";

                int tfont = (all_in_font28(title_s) && measure_text(title_s, FONT_28) <= 272) ? FONT_28 : FONT_24;
                draw_text_center_clip(fb, 160, tfont == FONT_28 ? 120 : 122, title_s, C_WHITE, tfont, 272);
                draw_text_center_clip(fb, 160, 154, artist_s[0] ? artist_s : ms->status_msg, C_GRAY, FONT_24, 268);

                if (app->media_playing && !app->media_paused) {
                    for (int b = 0; b < 6; b++) {
                        int h = 6 + (int)((sinf((float)now_ms * 0.012f + (float)b * 1.1f) + 1.0f) * 9.0f);
                        fill_rect(fb, 24 + b * 14, 206 - h, 8, h, (b & 1) ? C_RED : C_GOLD);
                    }
                } else {
                    draw_text(fb, 24, 182, app->media_paused ? "已暂停" : "点播放", C_GRAY, FONT_24);
                }
                int pos = app->media_playing ? app->media_pos_sec : 0;
                if (dur_s > 0 && pos > dur_s) pos = dur_s;
                char tbuf[40];
                if (dur_s > 0) snprintf(tbuf, sizeof(tbuf), "%02d:%02d / %02d:%02d", pos / 60, pos % 60, dur_s / 60, dur_s % 60);
                else snprintf(tbuf, sizeof(tbuf), "%02d:%02d", pos / 60, pos % 60);
                int tw = measure_text(tbuf, FONT_24);
                draw_text(fb, 296 - tw, 182, tbuf, C_GOLD, FONT_24);

                /* Progress bar (tappable to seek instantly on local audio!) */
                const int bx = 24, by = 216, bw = 272, bh = 10;
                fill_rect(fb, bx, by, bw, bh, 0xFF1A2632u);
                int fill_w = (dur_s > 0 && app->media_playing) ? (int)(((int64_t)app->media_pos_sec * bw) / dur_s) : 0;
                if (fill_w < 0) fill_w = 0;
                if (fill_w > bw) fill_w = bw;
                if (fill_w > 0) fill_rect(fb, bx, by + 1, fill_w, bh - 2, C_GRASS);
                if (dur_s > 0) {
                    int kx = bx + fill_w - 7;
                    if (kx < bx) kx = bx;
                    if (kx > bx + bw - 14) kx = bx + bw - 14;
                    fill_rect(fb, kx, by - 4, 14, 18, C_WHITE);
                    fill_rect(fb, kx + 2, by - 2, 10, 14, C_GOLD);
                }

                /* Bottom Transport Bar */
                draw_mc_panel(fb, 12, 242, 86, 66, C_BG_CARD, C_RED, false);
                draw_text_center(fb, 55, 260, "<", C_WHITE, FONT_28);
                bool active_play = (app->media_playing && !app->media_paused);
                draw_mc_panel(fb, 108, 242, 104, 66, active_play ? 0xFF3E2216u : 0xFF1A462Bu,
                              active_play ? C_ORANGE : C_GRASS, true);
                draw_text_center(fb, 160, 260, active_play ? "暂停" : "播放", C_WHITE, FONT_28);
                draw_mc_panel(fb, 222, 242, 86, 66, C_BG_CARD, C_RED, false);
                draw_text_center(fb, 265, 260, ">", C_WHITE, FONT_28);
            }
        } else {
            draw_mc_panel(fb, 12, 78, 296, 152, C_BG_CARD, C_RED, false);
            draw_sprite16(fb, MC_ICON_NOTE, 160 - 32, 92, 4, false);
            draw_text_center(fb, 160, 168, ms->status_msg[0] ? ms->status_msg : "请放歌曲到 /Music",
                             C_WHITE, FONT_24);

            draw_mc_panel(fb, 34, 242, 252, 66, 0xFF1A462Bu, C_GRASS, true);
            draw_text_center(fb, 160, 260, "重新扫描", C_WHITE, FONT_28);
        }
    }
}

/* ---------- Screen 14: 听故事 (Interactive Science Detective Cases + 25GB Local Stories!) ---------- */
static void render_story(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    /* Top segmented tabs: 小侦探 | 本地故事 */
    draw_mc_panel(fb, 12, 32, 144, 38, app->story_tab == 0 ? 0xFF3C2612u : C_BG_CARD,
                  app->story_tab == 0 ? C_ORANGE : C_BORDER_LT, app->story_tab == 0);
    draw_text_center(fb, 84, 38, "小侦探", C_WHITE, FONT_24);

    draw_mc_panel(fb, 164, 32, 144, 38, app->story_tab == 1 ? 0xFF163A48u : C_BG_CARD,
                  app->story_tab == 1 ? C_CYAN : C_BORDER_LT, app->story_tab == 1);
    draw_text_center(fb, 236, 38, "绘本故事", C_WHITE, FONT_24);

    if (app->story_tab == 0) {
        int ci = app->det_case_idx % MC_DET_CASE_COUNT;
        if (ci < 0) ci = 0;
        const McDetectiveCase *dc = &MC_DET_CASES[ci];

        draw_mc_panel(fb, 12, 76, 296, 134, app->det_solved ? 0xFF163624u : C_BG_CARD,
                      app->det_solved ? C_GOLD : C_ORANGE, app->det_solved);
        /* Cute Fox Detective + case number */
        draw_sprite16(fb, MC_MOBS[12].sprite, 24, 96, 4, false);
        char cnum[20];
        snprintf(cnum, sizeof(cnum), "第%d案", ci + 1);
        fill_rect(fb, 100, 86, 68, 28, 0xFF3E2610u);
        draw_text_center(fb, 134, 87, cnum, C_GOLD, FONT_24);

        /* Next Case mini button */
        fill_rect(fb, 224, 86, 72, 28, 0xFF183444u);
        draw_text_center(fb, 260, 87, "换案>", C_CYAN, FONT_24);

        draw_text(fb, 100, 124, dc->title, C_WHITE, FONT_28);
        draw_text(fb, 100, 166, app->det_solved ? "破案成功!" : dc->clue_summary,
                  app->det_solved ? C_GOLD : C_CYAN, FONT_24);

        /* 3 Giant Suspect/Clue Cards at bottom (100px wide so 4-char names breathe cleanly!) */
        for (int i = 0; i < 3; i++) {
            int x = 6 + i * 104;
            int y = 218;
            int w = 100, h = 92;
            bool ok = (app->det_solved && i == dc->correct_idx);
            bool miss = (!app->det_solved && app->det_pick == i);
            uint32_t fill = ok ? 0xFF1B5228u : miss ? 0xFF421A20u : C_BG_CARD;
            uint32_t bdr = ok ? C_GOLD : miss ? C_ORANGE : C_CYAN_MID;
            draw_mc_panel(fb, x, y, w, h, fill, bdr, ok || miss);
            draw_sprite16(fb, MC_MOBS[dc->sprite_mob[i]].sprite, x + (w - 48) / 2, y + 8, 3, false);
            draw_text_center_fit(fb, x + w / 2, y + 60, dc->choices[i], C_WHITE, FONT_24, w - 12);
        }
    } else {
        /* Local 25GB Story Library: 4-View Kid-Friendly Album -> Episode(-20/+20) -> History -> Player! */
        if (app->stories.count <= 0 || !app->stories.items) {
            draw_mc_panel(fb, 12, 78, 296, 152, C_BG_CARD, C_CYAN_MID, false);
            draw_sprite16(fb, MC_ICON_STORY, 160 - 32, 90, 4, false);
            draw_text_center(fb, 160, 162, "把故事放进Stories", C_WHITE, FONT_24);
            draw_text_center(fb, 160, 194, "支持MP3断点续播", C_GRAY, FONT_24);

            draw_mc_panel(fb, 54, 242, 212, 66, 0xFF163A48u, C_CYAN, true);
            draw_text_center(fb, 160, 260, "刷新故事", C_WHITE, FONT_28);
        } else if (app->story_view == 0) {
            /* ===== View 0: 专辑首页 (Giant "接着听" + "最近听" + 4 Color-Coded Album Rows!) ===== */
            bool has_hist = (app->col.story_hist_count > 0 || app->col.stats.story_last_path[0] != '\0');
            if (app->media_playing) {
                draw_mc_panel(fb, 12, 73, 180, 34, 0xFF1A462Bu, C_GRASS, false);
                draw_text_center(fb, 102, 78, "正在播 >", C_WHITE, FONT_24);
            } else if (has_hist) {
                draw_mc_panel(fb, 12, 73, 180, 34, 0xFF3E2A10u, C_GOLD, false);
                draw_text_center(fb, 102, 78, "接着听 >", C_GOLD, FONT_24);
            } else {
                draw_mc_panel(fb, 12, 73, 180, 34, 0xFF162834u, C_BORDER_LT, false);
                draw_text_center(fb, 102, 78, "选一个故事", C_GRAY, FONT_24);
            }
            draw_mc_panel(fb, 198, 73, 110, 34, 0xFF143444u, C_CYAN, false);
            draw_text_center(fb, 253, 78, "最近听", C_WHITE, FONT_24);

            static const uint32_t ALB_COLS[7] = {
                C_BLUE, C_CYAN, C_GRASS, C_GOLD, C_ORANGE, C_RED, C_PURPLE
            };
            int alb_cnt = app->stories.album_count;
            int pages = (alb_cnt > 0) ? ((alb_cnt + 3) / 4) : 1;
            int pg = app->story_alb_page;
            if (pg < 0) pg = 0;
            if (pg >= pages) pg = pages - 1;
            int cur_alb = mc_stories_find_album_for_idx(&app->stories, app->story_idx);

            for (int r = 0; r < 4; r++) {
                int ai = pg * 4 + r;
                if (ai >= alb_cnt) break;
                int ry = 110 + r * 42;
                const McStoryAlbum *a = &app->stories.albums[ai];
                bool is_cur = (app->media_playing && ai == cur_alb);
                draw_mc_panel(fb, 12, ry, 296, 38,
                              is_cur ? 0xFF1A3428u : C_BG_CARD,
                              is_cur ? C_GRASS : C_BORDER_LT, is_cur);
                /* Color-coded season stripe so albums stand apart at a glance! */
                fill_rect(fb, 16, ry + 7, 5, 24, ALB_COLS[ai % 7]);

                char cnt_s[24];
                snprintf(cnt_s, sizeof(cnt_s), "%d集", a->count);
                int cw = measure_text(cnt_s, FONT_24);
                int max_nw = 260 - cw;
                if (max_nw < 110) max_nw = 110;
                draw_text_clip(fb, 28, ry + 7, a->disp_name, is_cur ? C_GOLD : C_WHITE, FONT_24, max_nw);
                draw_text(fb, 298 - cw, ry + 7, cnt_s, is_cur ? C_GOLD : C_GRAY, FONT_24);
            }

            draw_mc_panel(fb, 12, 280, 86, 34, C_BG_CARD, C_BORDER_LT, false);
            draw_text_center(fb, 55, 285, "<", C_WHITE, FONT_24);
            char pstr[28];
            snprintf(pstr, sizeof(pstr), "%d/%d", pg + 1, pages);
            draw_text_center(fb, 160, 285, pstr, C_GRAY, FONT_24);
            draw_mc_panel(fb, 222, 280, 86, 34, C_BG_CARD, C_BORDER_LT, false);
            draw_text_center(fb, 265, 285, ">", C_WHITE, FONT_24);
        } else if (app->story_view == 1) {
            /* ===== View 1: 选集 (4 Episodes/Page + Smart << -20 / +20 >> Fast Jump!) ===== */
            int ai = app->story_alb_idx;
            if (ai < 0 || ai >= app->stories.album_count) ai = 0;
            const McStoryAlbum *a = &app->stories.albums[ai];

            draw_mc_panel(fb, 12, 73, 76, 34, 0xFF143040u, C_CYAN, false);
            draw_text_center(fb, 50, 78, "<专辑", C_WHITE, FONT_24);
            draw_text_clip(fb, 94, 78, a->disp_name, C_GOLD, FONT_24, app->media_playing ? 148 : 210);
            if (app->media_playing) {
                draw_mc_panel(fb, 250, 73, 58, 34, 0xFF1A462Bu, C_GRASS, false);
                draw_text_center(fb, 279, 78, "播>", C_WHITE, FONT_24);
            }

            int pages = (a->count > 0) ? ((a->count + 3) / 4) : 1;
            int pg = app->story_ep_page;
            if (pg < 0) pg = 0;
            if (pg >= pages) pg = pages - 1;

            for (int r = 0; r < 4; r++) {
                int rel = pg * 4 + r;
                if (rel >= a->count) break;
                int gi = a->start_idx + rel;
                if (gi >= app->stories.count) break;
                int ry = 110 + r * 42;
                const McStoryTrack *tr = &app->stories.items[gi];
                bool is_now = (app->media_playing && gi == app->story_idx);
                bool seen_h = (mc_storage_find_story_hist(&app->col, tr->path) >= 0);

                draw_mc_panel(fb, 12, ry, 296, 38,
                              is_now ? 0xFF1A3628u : C_BG_CARD,
                              is_now ? C_GRASS : (seen_h ? C_CYAN_MID : C_BORDER_LT), is_now);
                if (is_now) {
                    for (int b = 0; b < 3; b++) {
                        int bh = !app->media_paused
                                 ? (6 + (int)((sinf((float)now_ms * 0.012f + (float)b * 1.4f) + 1.0f) * 6.0f))
                                 : (8 + b * 3);
                        fill_rect(fb, 20 + b * 6, ry + 28 - bh, 4, bh, C_GOLD);
                    }
                    draw_text_clip(fb, 46, ry + 7, tr->title, C_GOLD, FONT_24, 254);
                } else {
                    if (seen_h) fill_rect(fb, 16, ry + 9, 4, 20, C_CYAN);
                    const char *dt = tr->title;
                    if (dt[0] >= '0' && dt[0] <= '9' && dt[1] >= '0' && dt[1] <= '9' && dt[2] == '_') dt += 3;
                    draw_text_clip(fb, 24, ry + 7, dt, C_WHITE, FONT_24, 276);
                }
            }

            /* Smart 5-button pager: << (-20 eps) | < | pg/pages | > | >> (+20 eps) */
            draw_mc_panel(fb, 12, 280, 50, 34, C_BG_CARD, C_CYAN_MID, false);
            draw_text_center(fb, 37, 285, "<<", C_CYAN, FONT_24);
            draw_mc_panel(fb, 66, 280, 44, 34, C_BG_CARD, C_BORDER_LT, false);
            draw_text_center(fb, 88, 285, "<", C_WHITE, FONT_24);
            char pstr[28];
            snprintf(pstr, sizeof(pstr), "%d/%d", pg + 1, pages);
            draw_text_center(fb, 160, 285, pstr, C_GRAY, FONT_24);
            draw_mc_panel(fb, 210, 280, 44, 34, C_BG_CARD, C_BORDER_LT, false);
            draw_text_center(fb, 232, 285, ">", C_WHITE, FONT_24);
            draw_mc_panel(fb, 258, 280, 50, 34, C_BG_CARD, C_CYAN_MID, false);
            draw_text_center(fb, 283, 285, ">>", C_CYAN, FONT_24);
        } else if (app->story_view == 2) {
            /* ===== View 2: 最近听 (Persisted Play History, up to 16 Recent Stories!) ===== */
            draw_mc_panel(fb, 12, 73, 76, 34, 0xFF143040u, C_CYAN, false);
            draw_text_center(fb, 50, 78, "<专辑", C_WHITE, FONT_24);
            draw_text_center(fb, 164, 78, "最近听过", C_CYAN, FONT_24);
            if (app->media_playing) {
                draw_mc_panel(fb, 250, 73, 58, 34, 0xFF1A462Bu, C_GRASS, false);
                draw_text_center(fb, 279, 78, "播>", C_WHITE, FONT_24);
            }

            if (app->col.story_hist_count <= 0) {
                draw_mc_panel(fb, 12, 114, 296, 154, C_BG_CARD, C_BORDER_LT, false);
                draw_text_center(fb, 160, 154, "还没有听过故事", C_GRAY, FONT_24);
                draw_text_center(fb, 160, 194, "回专辑选一个听吧", C_GOLD, FONT_24);
            } else {
                int hcnt = app->col.story_hist_count;
                int pages = (hcnt + 3) / 4;
                int pg = app->story_hist_page;
                if (pg < 0) pg = 0;
                if (pg >= pages) pg = pages - 1;

                for (int r = 0; r < 4; r++) {
                    int hi = pg * 4 + r;
                    if (hi >= hcnt) break;
                    int ry = 110 + r * 42;
                    const McStoryHistItem *h = &app->col.story_hist[hi];
                    bool is_now = (app->media_playing && app->story_idx < app->stories.count &&
                                   strcmp(app->stories.items[app->story_idx].path, h->path) == 0);
                    draw_mc_panel(fb, 12, ry, 296, 38,
                                  is_now ? 0xFF1A3628u : C_BG_CARD,
                                  is_now ? C_GRASS : C_BORDER_LT, is_now);
                    static const uint32_t HIST_COLS[7] = {
                        C_BLUE, C_CYAN, C_GRASS, C_GOLD, C_ORANGE, C_RED, C_PURPLE
                    };
                    int hgi = mc_stories_find_path(&app->stories, h->path);
                    int hai = (hgi >= 0) ? mc_stories_find_album_for_idx(&app->stories, hgi) : 0;
                    fill_rect(fb, 16, ry + 7, 5, 24, HIST_COLS[(hai >= 0 ? hai : 0) % 7]);

                    char tbuf[16];
                    snprintf(tbuf, sizeof(tbuf), "%02d:%02d", h->pos_sec / 60, h->pos_sec % 60);
                    int tw = measure_text(tbuf, FONT_24);
                    const char *dt = h->title;
                    if (dt[0] >= '0' && dt[0] <= '9' && dt[1] >= '0' && dt[1] <= '9' && dt[2] == '_') dt += 3;
                    draw_text_clip(fb, 26, ry + 7, dt, is_now ? C_GOLD : C_WHITE, FONT_24, 262 - tw);
                    draw_text(fb, 298 - tw, ry + 7, tbuf, is_now ? C_GRASS : C_GOLD, FONT_24);
                }

                draw_mc_panel(fb, 12, 280, 86, 34, C_BG_CARD, C_BORDER_LT, false);
                draw_text_center(fb, 55, 285, "<", C_WHITE, FONT_24);
                char pstr[28];
                snprintf(pstr, sizeof(pstr), "%d/%d", pg + 1, pages);
                draw_text_center(fb, 160, 285, pstr, C_GRAY, FONT_24);
                draw_mc_panel(fb, 222, 280, 86, 34, C_BG_CARD, C_BORDER_LT, false);
                draw_text_center(fb, 265, 285, ">", C_WHITE, FONT_24);
            }
        } else {
            /* ===== View 3: 故事播放器 (Sub-header + Seekable Progress Bar + 重听!) ===== */
            draw_mc_panel(fb, 12, 73, 84, 34, 0xFF143040u, C_CYAN, false);
            draw_text_center(fb, 54, 78, "<选集", C_WHITE, FONT_24);
            draw_mc_panel(fb, 102, 73, 98, 34, 0xFF1A2836u, C_BORDER_LT, false);
            draw_text_center(fb, 151, 78, "换专辑", C_WHITE, FONT_24);
            draw_mc_panel(fb, 206, 73, 102, 34, 0xFF182C3Cu, C_GOLD, false);
            draw_text_center(fb, 257, 78, "最近听", C_GOLD, FONT_24);

            int si = app->story_idx % app->stories.count;
            if (si < 0) si = 0;
            const McStoryTrack *tr = &app->stories.items[si];
            int ai = mc_stories_find_album_for_idx(&app->stories, si);
            const McStoryAlbum *alb = (ai >= 0 && ai < app->stories.album_count) ? &app->stories.albums[ai] : NULL;
            const char *disp_alb = alb ? alb->disp_name : tr->album;
            const char *disp_title = tr->title;
            /* Strip redundant leading "024 " or "01_" in Player since "24/159" is right above it! */
            {
                const char *p = disp_title;
                while (*p >= '0' && *p <= '9') p++;
                if (p > disp_title && (*p == ' ' || *p == '_' || *p == '-')) {
                    while (*p == ' ' || *p == '_' || *p == '-') p++;
                    if (*p) disp_title = p;
                }
            }

            draw_mc_panel(fb, 12, 112, 296, 124, C_BG_CARD,
                          app->media_playing ? C_GRASS : C_CYAN, app->media_playing);
            char cbuf[28];
            if (alb && alb->count > 0) snprintf(cbuf, sizeof(cbuf), "%d/%d", si - alb->start_idx + 1, alb->count);
            else snprintf(cbuf, sizeof(cbuf), "%d/%d", si + 1, app->stories.count);
            int cw = measure_text(cbuf, FONT_24);
            draw_text_clip(fb, 24, 118, disp_alb, C_CYAN, FONT_24, 260 - cw);
            draw_text(fb, 296 - cw, 118, cbuf, C_GRAY, FONT_24);

            draw_text_center_clip(fb, 160, 148, disp_title, C_WHITE, FONT_24, 276);

            int hidx = mc_storage_find_story_hist(&app->col, tr->path);
            int saved_pos = (hidx >= 0) ? app->col.story_hist[hidx].pos_sec :
                            (strcmp(tr->path, app->col.stats.story_last_path) == 0 ? app->col.stats.story_pos_sec : 0);
            int pos = app->media_playing ? app->media_pos_sec : saved_pos;
            int dur = (tr->duration_sec > 0) ? tr->duration_sec : (pos > 0 ? pos + 15 : 60);
            if (pos > dur) pos = dur;

            char pbuf[40];
            snprintf(pbuf, sizeof(pbuf), "%02d:%02d / %02d:%02d", pos / 60, pos % 60, dur / 60, dur % 60);
            draw_text(fb, 24, 179, pbuf, C_GOLD, FONT_24);
            draw_mc_panel(fb, 226, 174, 72, 32, 0xFF183648u, C_CYAN, false);
            draw_text_center(fb, 262, 178, "重听", C_WHITE, FONT_24);

            /* Giant Tappable Progress Bar */
            const int bx = 24, by = 213, bw = 272, bh = 12;
            fill_rect(fb, bx, by, bw, bh, 0xFF1A2A38u);
            int fill_w = (dur > 0) ? (int)(((int64_t)pos * bw) / dur) : 0;
            if (fill_w < 0) fill_w = 0;
            if (fill_w > bw) fill_w = bw;
            if (fill_w > 0) fill_rect(fb, bx, by + 2, fill_w, bh - 4, app->media_playing ? C_GRASS : C_CYAN);
            int kx = bx + fill_w - 8;
            if (kx < bx) kx = bx;
            if (kx > bx + bw - 16) kx = bx + bw - 16;
            fill_rect(fb, kx, by - 4, 16, 20, C_WHITE);
            fill_rect(fb, kx + 2, by - 2, 12, 16, C_GOLD);

            draw_mc_panel(fb, 12, 242, 86, 66, C_BG_CARD, C_CYAN_MID, false);
            draw_text_center(fb, 55, 260, "<", C_WHITE, FONT_28);
            bool active_play = (app->media_playing && !app->media_paused);
            draw_mc_panel(fb, 108, 242, 104, 66, active_play ? 0xFF3E2216u : 0xFF1A462Bu,
                          active_play ? C_ORANGE : C_GRASS, true);
            draw_text_center(fb, 160, 260, active_play ? "暂停" : "播放", C_WHITE, FONT_28);
            draw_mc_panel(fb, 222, 242, 86, 66, C_BG_CARD, C_CYAN_MID, false);
            draw_text_center(fb, 265, 260, ">", C_WHITE, FONT_28);
        }
    }
}

/* ---------- Screen 15: 家长设置 (6 Clean Rows: Brightness, KeySound, LED/Vibr, Vol, Wi-Fi/BT, Cloud Backup!) ---------- */
static void render_settings(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    int bl = app->col.stats.brightness_level;
    if (bl < 0 || bl >= MC_BRIGHT_LEVELS) bl = 2;
    bool key_on = (app->col.stats.key_sound != 0);

    for (int i = 0; i < 6; i++) {
        int y = 30 + i * 46;
        bool sel = (!app->parent_unlocked && app->settings_sel == i);
        draw_mc_panel(fb, 12, y, 296, 42, sel ? C_BG_CARD_HI : C_BG_CARD,
                      sel ? C_CYAN : C_BORDER_LT, sel);

        if (i == 0) {
            draw_bright_icon(fb, 24, y + 9, 2, bl);
            draw_text(fb, 56, y + 9, "亮度", C_WHITE, FONT_24);
            bool can_dn = (bl > 0);
            bool can_up = (bl < MC_BRIGHT_LEVELS - 1);
            draw_pill_btn(fb, 138, y + 7, 34, 28,
                          can_dn ? 0xFF1A2D3Au : 0xFF0E171Fu, can_dn ? C_CYAN_MID : C_DIM);
            draw_text_center(fb, 155, y + 8, "-", can_dn ? C_WHITE : C_DIM, FONT_24);

            uint32_t lfill = (bl == 0) ? 0xFF3A2A10u : (bl == 1) ? 0xFF14343Eu :
                             (bl == 2) ? 0xFF153C4Cu : 0xFF423612u;
            uint32_t lbdr  = (bl == 0 || bl == 3) ? C_GOLD : C_CYAN;
            draw_pill_btn(fb, 176, y + 7, 84, 28, lfill, lbdr);
            draw_text_center(fb, 218, y + 8, brightness_short_name(bl),
                             (bl == 0 || bl == 3) ? C_GOLD : C_WHITE, FONT_24);

            draw_pill_btn(fb, 264, y + 7, 34, 28,
                          can_up ? 0xFF1A2D3Au : 0xFF0E171Fu, can_up ? C_CYAN_MID : C_DIM);
            draw_text_center(fb, 281, y + 8, "+", can_up ? C_WHITE : C_DIM, FONT_24);
        } else if (i == 1) {
            draw_keysound_icon(fb, 24, y + 9, 2, key_on);
            draw_text(fb, 56, y + 9, "按键音", C_WHITE, FONT_24);
            draw_pill_btn(fb, 214, y + 7, 84, 28,
                          key_on ? 0xFF288A3Eu : 0xFF0E171Fu, key_on ? C_GRASS : C_DIM);
            draw_text_center(fb, 256, y + 8, key_on ? "开" : "关", key_on ? C_WHITE : C_GRAY, FONT_24);
        } else if (i == 2) {
            /* Dual toggle row: LED + Vibration */
            draw_sprite16(fb, MC_ICON_LED, 18, y + 8, 2, false);
            draw_pill_btn(fb, 52, y + 7, 94, 28,
                          app->hw.led_enabled ? 0xFF288A3Eu : 0xFF0E171Fu,
                          app->hw.led_enabled ? C_GRASS : C_DIM);
            draw_text_center(fb, 99, y + 8, app->hw.led_enabled ? "灯:开" : "灯:关",
                             app->hw.led_enabled ? C_WHITE : C_GRAY, FONT_24);

            draw_sprite16(fb, MC_ICON_VIBR, 162, y + 7, 2, false);
            draw_pill_btn(fb, 196, y + 7, 102, 28,
                          app->hw.vibr_enabled ? 0xFF288A3Eu : 0xFF0E171Fu,
                          app->hw.vibr_enabled ? C_GRASS : C_DIM);
            draw_text_center(fb, 247, y + 8, app->hw.vibr_enabled ? "振:开" : "振:关",
                             app->hw.vibr_enabled ? C_WHITE : C_GRAY, FONT_24);
        } else if (i == 3) {
            draw_sprite16(fb, MC_ICON_SPEAKER, 20, y + 5, 2, false);
            draw_text(fb, 56, y + 9, "音量", C_WHITE, FONT_24);
            draw_pill_btn(fb, 214, y + 7, 84, 28, 0xFF0F1F2Bu, C_CYAN_MID);
            int level = (app->hw.volume_pct == 0) ? 0 : (app->hw.volume_pct >= 65) ? 3 : (app->hw.volume_pct >= 35) ? 2 : 1;
            for (int b = 0; b < 3; b++) {
                int bh = 9 + b * 6;
                int bx = 226 + b * 22;
                int by = y + 32 - bh;
                fill_rect(fb, bx, by, 14, bh, (b < level) ? C_CYAN : 0xFF223442u);
            }
        } else if (i == 4) {
            /* Dual network/audio entry: Wi-Fi | Bluetooth Speaker */
            draw_pill_btn(fb, 20, y + 6, 134, 30,
                          app->hw.wifi_connected ? 0xFF143A46u : 0xFF3E2216u,
                          app->hw.wifi_connected ? C_CYAN : C_ORANGE);
            draw_text_center(fb, 87, y + 8, app->hw.wifi_connected ? "网:已连" : "Wi-Fi", C_WHITE, FONT_24);

            draw_pill_btn(fb, 164, y + 6, 136, 30,
                          app->bt_connected ? 0xFF163864u : (app->bt_enabled ? 0xFF1B2F48u : 0xFF121C26u),
                          app->bt_connected ? C_BLUE : (app->bt_enabled ? C_CYAN : C_BORDER_LT));
            draw_text_center(fb, 232, y + 8, app->bt_connected ? "蓝牙已连" : "蓝牙外放",
                             app->bt_connected ? C_GOLD : C_WHITE, FONT_24);
        } else {
            /* Cloud Progress Sync Row: Manual Backup | Restore */
            draw_text(fb, 20, y + 9, "云端", C_CYAN, FONT_24);
            draw_pill_btn(fb, 76, y + 6, 106, 30,
                          app->cloud_busy ? 0xFF3A2C12u : 0xFF18442Eu,
                          app->cloud_busy ? C_GOLD : C_GRASS);
            draw_text_center(fb, 129, y + 8, app->cloud_busy ? "同步中" : "备份", C_WHITE, FONT_24);

            draw_pill_btn(fb, 190, y + 6, 108, 30, 0xFF18304Au, C_BLUE);
            draw_text_center(fb, 244, y + 8, "恢复", C_WHITE, FONT_24);
        }
    }

    if (!app->parent_unlocked && (app->settings_batt_held || (app->mark_held && app->stop_held)) && app->parent_combo_ms > 0) {
        uint64_t held = (now_ms >= app->parent_combo_ms) ? (now_ms - app->parent_combo_ms) : 0;
        int pw = (int)((held * 296) / 3000);
        if (pw > 296) pw = 296;
        fill_rect(fb, 12, 308, 296, 8, C_BORDER_DK);
        fill_rect(fb, 12, 308, pw, 8, C_RED);
    }

    if (app->parent_unlocked) {
        draw_mc_panel(fb, 12, 226, 296, 80, 0xFF3A1218u, C_RED, true);
        if (app->factory_holding && app->factory_hold_ms > 0) {
            uint64_t held = (now_ms >= app->factory_hold_ms) ? (now_ms - app->factory_hold_ms) : 0;
            int pw = (int)((held * 284) / 3000);
            if (pw > 284) pw = 284;
            fill_rect(fb, 18, 232, pw, 68, 0xFF8C1E2Au);
        }
        draw_text_center(fb, 160, 252, "按住3秒回原厂", C_WHITE, FONT_28);
    }
}

/* ---------- Screen 17: 蓝牙外放 (Native Bluetooth Speaker / Car / Headphone Manager!) ---------- */
static void render_bt(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    /* Top control card: Bluetooth On/Off + Scan */
    draw_mc_panel(fb, 12, 32, 296, 62,
                  app->bt_connected ? 0xFF122C48u : C_BG_CARD,
                  app->bt_connected ? C_BLUE : (app->bt_enabled ? C_CYAN : C_BORDER_LT),
                  app->bt_connected);
    draw_bt_icon(fb, 22, 42, 2, app->bt_enabled ? C_BLUE : C_DIM);
    if (app->bt_connected && app->bt_connected_name[0]) {
        draw_text_clip(fb, 50, 35, app->bt_connected_name, C_GOLD, FONT_24, 154);
        draw_text_clip(fb, 50, 61, "蓝牙外放中", C_GRASS, FONT_24, 154);
    } else if (app->bt_status_msg[0]) {
        draw_text_clip(fb, 50, 35, app->bt_enabled ? "蓝牙已开" : "蓝牙已关", C_WHITE, FONT_24, 154);
        draw_text_clip(fb, 50, 61, app->bt_status_msg, C_CYAN, FONT_24, 154);
    } else {
        draw_text(fb, 50, 35, app->bt_enabled ? "蓝牙已开" : "蓝牙已关", C_WHITE, FONT_24);
        draw_text(fb, 50, 61, app->bt_enabled ? "点下方搜音箱" : "点右侧开启", C_GRAY, FONT_24);
    }

    draw_pill_btn(fb, 212, 44, 86, 36,
                  app->bt_enabled ? 0xFF288A3Eu : 0xFF1A2834u,
                  app->bt_enabled ? C_GRASS : C_BORDER_LT);
    draw_text_center(fb, 255, 49, app->bt_enabled ? "开" : "关", C_WHITE, FONT_24);

    if (!app->bt_enabled) {
        draw_mc_panel(fb, 12, 104, 296, 152, C_BG_CARD, C_BORDER_LT, false);
        draw_text_center(fb, 160, 126, "连接音箱/耳机/车载", C_WHITE, FONT_24);
        draw_text_center(fb, 160, 162, "断连自动切回喇叭", C_GRASS, FONT_24);
        draw_text_center(fb, 160, 198, "离线关Wi-Fi更稳哦", C_GOLD, FONT_24);
        return;
    }

    /* Device list (up to 3 visible rows: y = 100..256) */
    int total = app->bt_dev_count;
    int pages = (total > 0) ? ((total + 2) / 3) : 1;
    int pg = app->bt_dev_page;
    if (pg < 0) pg = 0;
    if (pg >= pages) pg = pages - 1;

    if (total == 0) {
        draw_mc_panel(fb, 12, 102, 296, 150, C_BG_CARD, C_CYAN_DIM, false);
        draw_text_center(fb, 160, 142, app->bt_scanning ? "正在搜蓝牙音箱..." : "暂未发现设备", C_GOLD, FONT_24);
        draw_text_center(fb, 160, 180, "请先打开音箱配对", C_GRAY, FONT_24);
    } else {
        for (int r = 0; r < 3; r++) {
            int idx = pg * 3 + r;
            if (idx >= total) break;
            int ry = 100 + r * 52;
            bool is_conn = app->bt_devs[idx].connected;
            bool is_pair = app->bt_devs[idx].paired;
            draw_mc_panel(fb, 12, ry, 296, 48,
                          is_conn ? 0xFF14344Cu : C_BG_CARD,
                          is_conn ? C_BLUE : (is_pair ? C_GOLD : C_BORDER_LT), is_conn);
            draw_text_clip(fb, 20, ry + 11, app->bt_devs[idx].name[0] ? app->bt_devs[idx].name : app->bt_devs[idx].mac,
                           is_conn ? C_GOLD : C_WHITE, FONT_24, 196);
            draw_pill_btn(fb, 224, ry + 9, 76, 30,
                          is_conn ? 0xFF5A2028u : 0xFF1B4B34u,
                          is_conn ? C_ORANGE : C_GRASS);
            draw_text_center(fb, 262, ry + 11, is_conn ? "断开" : "连接", C_WHITE, FONT_24);
        }
    }

    /* Bottom controls: Pager + Scan Button */
    if (pages > 1) {
        draw_mc_panel(fb, 12, 264, 62, 46, C_BG_CARD, C_BORDER_LT, false);
        draw_text_center(fb, 43, 274, "<", C_WHITE, FONT_24);
        draw_mc_panel(fb, 80, 264, 160, 46, app->bt_scanning ? 0xFF3E2D12u : 0xFF143A52u,
                      app->bt_scanning ? C_GOLD : C_CYAN, true);
        draw_text_center(fb, 160, 274, app->bt_scanning ? "搜索中..." : "搜音箱", C_WHITE, FONT_24);
        draw_mc_panel(fb, 246, 264, 62, 46, C_BG_CARD, C_BORDER_LT, false);
        draw_text_center(fb, 277, 274, ">", C_WHITE, FONT_24);
    } else {
        draw_mc_panel(fb, 12, 264, 296, 46, app->bt_scanning ? 0xFF3E2D12u : 0xFF143A52u,
                      app->bt_scanning ? C_GOLD : C_CYAN, true);
        draw_text_center(fb, 160, 274, app->bt_scanning ? "正在搜索附近蓝牙音箱..." : "搜索附近蓝牙音箱", C_WHITE, FONT_24);
    }
}

/* ---------- Screen 16: 网络设置 (In-App Wi-Fi On/Off + Scanner + 4-Mode Password Keyboard!) ---------- */
static const char *WIFI_KB_LOWER[3] = { "qwertyuiop", "asdfghjkl", "zxcvbnm" };
static const char *WIFI_KB_UPPER[3] = { "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
static const char *WIFI_KB_SYM[3]   = { "@#$%&*_-",   "!?+=.,:;",  "/()[]~^'" };
static const char *WIFI_KB_NUM[4]   = { "123", "456", "789", ".0-" };

static void render_wifi(const McAppState *app, uint32_t *fb, uint64_t now_ms) {
    draw_topbar(fb, app, now_ms);

    if (app->wifi_view == 1) {
        /* ===== SubView 1: 附近 Wi-Fi 扫描列表 ===== */
        draw_mc_panel(fb, 12, 33, 76, 34, 0xFF1A2836u, C_BORDER_LT, false);
        draw_text_center(fb, 50, 38, "<返回", C_WHITE, FONT_24);
        draw_text_center(fb, 160, 38, "附近Wi-Fi", C_GOLD, FONT_24);
        draw_mc_panel(fb, 236, 33, 72, 34, 0xFF143444u, C_CYAN, false);
        draw_text_center(fb, 272, 38, "刷新", C_WHITE, FONT_24);

        if (app->wifi_op_state == MC_WOP_SCANNING) {
            draw_mc_panel(fb, 12, 78, 296, 188, C_BG_CARD, C_CYAN, false);
            draw_sprite16(fb, MC_ICON_WIFI, 160 - 24, 108, 3, false);
            draw_text_center(fb, 160, 174, "正在搜索Wi-Fi...", C_GOLD, FONT_28);
            draw_text_center(fb, 160, 214, "仅支持2.4G热点", C_GRAY, FONT_24);
            return;
        }
        if (app->wifi_op_state == MC_WOP_CONNECTING) {
            draw_mc_panel(fb, 12, 78, 296, 188, C_BG_CARD, C_CYAN, true);
            draw_text_center_clip(fb, 160, 126, app->wifi_target_ssid, C_WHITE, FONT_28, 272);
            draw_text_center(fb, 160, 176, "正在连接...", C_GOLD, FONT_28);
            return;
        }
        if (app->wifi_scan_count <= 0) {
            draw_mc_panel(fb, 12, 78, 296, 188, C_BG_CARD, C_BORDER_LT, false);
            draw_text_center(fb, 160, 134, "未搜到2.4G网络", C_GRAY, FONT_24);
            draw_text_center(fb, 160, 176, "点右上角刷新重试", C_GOLD, FONT_24);
            return;
        }

        int pages = (app->wifi_scan_count + 3) / 4;
        if (pages < 1) pages = 1;
        int pg = app->wifi_scan_page;
        if (pg < 0) pg = 0;
        if (pg >= pages) pg = pages - 1;

        for (int r = 0; r < 4; r++) {
            int idx = pg * 4 + r;
            if (idx >= app->wifi_scan_count) break;
            int ry = 73 + r * 50;
            const McWifiScanItem *it = &app->wifi_scans[idx];
            bool saved = (it->saved_net_id >= 0);
            draw_mc_panel(fb, 12, ry, 296, 45, saved ? 0xFF142E24u : C_BG_CARD,
                          saved ? C_GRASS : C_BORDER_LT, false);

            /* 3-bar Wi-Fi signal strength indicator */
            int bars = (it->rssi >= -55) ? 3 : (it->rssi >= -72) ? 2 : 1;
            uint32_t bcol = (bars == 3) ? C_GRASS : (bars == 2) ? C_GOLD : C_ORANGE;
            for (int b = 0; b < 3; b++) {
                int bh = 7 + b * 6;
                fill_rect(fb, 20 + b * 6, ry + 32 - bh, 4, bh, (b < bars) ? bcol : 0xFF283642u);
            }

            draw_text_clip(fb, 44, ry + 10, it->ssid, C_WHITE, FONT_24, 186);

            uint32_t pill_bg = saved ? 0xFF1E5630u : (!it->secured ? 0xFF163A48u : 0xFF382814u);
            uint32_t pill_fg = saved ? C_GRASS : (!it->secured ? C_CYAN : C_GOLD);
            const char *badge = saved ? "已存" : (!it->secured ? "开放" : "连>");
            fill_rect(fb, 238, ry + 8, 62, 29, pill_bg);
            draw_text_center(fb, 269, ry + 10, badge, pill_fg, FONT_24);
        }

        /* Bottom Pager */
        draw_mc_panel(fb, 12, 278, 86, 34, C_BG_CARD, C_BORDER_LT, false);
        draw_text_center(fb, 55, 283, "<", C_WHITE, FONT_24);
        char pstr[28];
        snprintf(pstr, sizeof(pstr), "%d/%d", pg + 1, pages);
        draw_text_center(fb, 160, 283, pstr, C_GRAY, FONT_24);
        draw_mc_panel(fb, 222, 278, 86, 34, C_BG_CARD, C_BORDER_LT, false);
        draw_text_center(fb, 265, 283, ">", C_WHITE, FONT_24);
        return;
    }

    if (app->wifi_view == 2) {
        /* ===== SubView 2: 四模式大按键 Wi-Fi 密码键盘 (123 / abc / ABC / #!) ===== */
        /* Show target SSID cleanly in top bar */
        draw_text_clip(fb, 76, 3, app->wifi_target_ssid, C_GOLD, FONT_24, 136);

        /* Password display box + Backspace button */
        bool busy = (app->wifi_op_state == MC_WOP_CONNECTING);
        bool fail = (app->wifi_op_state == MC_WOP_FAIL);
        draw_mc_panel(fb, 6, 31, 236, 40, 0xFF0E1922u, fail ? C_RED : C_CYAN, false);
        if (busy) {
            draw_text_center(fb, 124, 39, "正在连接...", C_GOLD, FONT_24);
        } else if (fail && app->wifi_op_msg[0]) {
            draw_text_center_clip(fb, 124, 39, app->wifi_op_msg, C_RED, FONT_24, 220);
        } else if (!app->wifi_pass[0]) {
            draw_text(fb, 16, 39, "输入Wi-Fi密码", C_DIM, FONT_24);
        } else {
            /* Show rightmost visible characters + blinking cursor */
            const char *disp = app->wifi_pass;
            int max_pw = 204;
            while (*disp && measure_text(disp, FONT_24) > max_pw) disp++;
            char show_buf[80];
            snprintf(show_buf, sizeof(show_buf), "%s%s", disp, ((now_ms / 450) & 1) ? "_" : "");
            draw_text(fb, 14, 39, show_buf, C_WHITE, FONT_24);
        }
        draw_mc_panel(fb, 246, 31, 68, 40, 0xFF421C22u, C_ORANGE, false);
        draw_text_center(fb, 280, 39, "删", C_WHITE, FONT_24);

        /* Keyboard Body (y = 76 .. 264) */
        if (app->wifi_kb_mode == 0) {
            /* Mode 0: Giant 4x3 Numpad (98x43 px per key!) */
            for (int r = 0; r < 4; r++) {
                for (int c = 0; c < 3; c++) {
                    int kx = 8 + c * 103;
                    int ky = 76 + r * 47;
                    draw_mc_panel(fb, kx, ky, 98, 43, C_BG_CARD, C_BORDER_LT, false);
                    char ch[2] = { WIFI_KB_NUM[r][c], '\0' };
                    draw_text_center(fb, kx + 49, ky + 8, ch, C_WHITE, FONT_28);
                }
            }
        } else if (app->wifi_kb_mode == 1 || app->wifi_kb_mode == 2) {
            /* Mode 1/2: Tall 3-row QWERTY (56px tall keys!) */
            const char **rows = (app->wifi_kb_mode == 2) ? WIFI_KB_UPPER : WIFI_KB_LOWER;
            const int x0s[3] = { 5, 7, 10 };
            const int ws[3]  = { 30, 32, 40 };
            const int ps[3]  = { 31, 34, 43 };
            for (int r = 0; r < 3; r++) {
                int len = (int)strlen(rows[r]);
                for (int c = 0; c < len; c++) {
                    int kx = x0s[r] + c * ps[r];
                    int ky = 78 + r * 62;
                    draw_mc_panel(fb, kx, ky, ws[r], 56, C_BG_CARD, C_BORDER_LT, false);
                    char ch[2] = { rows[r][c], '\0' };
                    draw_text_center(fb, kx + ws[r] / 2, ky + 15, ch, C_WHITE, FONT_24);
                }
            }
        } else {
            /* Mode 3: 3x8 Common Wi-Fi Symbols (37x56 px per key!) */
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 8; c++) {
                    int kx = 5 + c * 39;
                    int ky = 78 + r * 62;
                    draw_mc_panel(fb, kx, ky, 37, 56, C_BG_CARD, C_BORDER_LT, false);
                    char ch[2] = { WIFI_KB_SYM[r][c], '\0' };
                    draw_text_center(fb, kx + 18, ky + 15, ch, C_WHITE, FONT_24);
                }
            }
        }

        /* Bottom Mode & Connect Bar (y = 269..313) */
        bool m0 = (app->wifi_kb_mode == 0);
        bool m12 = (app->wifi_kb_mode == 1 || app->wifi_kb_mode == 2);
        bool m3 = (app->wifi_kb_mode == 3);
        draw_mc_panel(fb, 6, 269, 58, 44, m0 ? 0xFF163D52u : C_BG_CARD, m0 ? C_CYAN : C_BORDER_LT, false);
        draw_text_center(fb, 35, 279, "123", C_WHITE, FONT_24);

        draw_mc_panel(fb, 68, 269, 58, 44, m12 ? 0xFF163D52u : C_BG_CARD,
                      app->wifi_kb_mode == 2 ? C_GOLD : (m12 ? C_CYAN : C_BORDER_LT), false);
        draw_text_center(fb, 97, 279, app->wifi_kb_mode == 2 ? "ABC" : "abc",
                         app->wifi_kb_mode == 2 ? C_GOLD : C_WHITE, FONT_24);

        draw_mc_panel(fb, 130, 269, 54, 44, m3 ? 0xFF163D52u : C_BG_CARD, m3 ? C_CYAN : C_BORDER_LT, false);
        draw_text_center(fb, 157, 279, "#!", C_WHITE, FONT_24);

        draw_mc_panel(fb, 188, 269, 126, 44, busy ? 0xFF3E2A14u : 0xFF1A462Bu,
                      busy ? C_GOLD : C_GRASS, true);
        draw_text_center(fb, 251, 279, busy ? "连接中" : "连接", C_WHITE, FONT_24);
        return;
    }

    /* ===== SubView 0: 网络设置主页 (One-Tap Wi-Fi On/Off + Saved List + Scan New Wi-Fi!) ===== */
    draw_mc_panel(fb, 12, 34, 296, 64, C_BG_CARD, app->hw.wifi_connected ? C_CYAN : C_ORANGE, false);
    draw_sprite16(fb, MC_ICON_WIFI, 20, 42, 3, false);
    draw_text(fb, 76, 40, "Wi-Fi", C_WHITE, FONT_28);
    const char *wsub = (app->wifi_op_state == MC_WOP_OK) ? "连接成功!" :
                       (app->wifi_op_state == MC_WOP_CONNECTING) ? "连接中..." :
                       (app->hw.wifi_connected ? "已连接" : "已关闭");
    draw_text(fb, 76, 70, wsub,
              app->hw.wifi_connected || app->wifi_op_state == MC_WOP_OK ? C_CYAN : C_GRAY, FONT_24);

    uint32_t wfill = app->hw.wifi_connected ? 0xFF288A3Eu : 0xFF242E38u;
    uint32_t wbdr  = app->hw.wifi_connected ? C_GRASS : C_DIM;
    draw_mc_panel(fb, 214, 44, 84, 44, wfill, wbdr, app->hw.wifi_connected);
    draw_text_center(fb, 256, 52, app->hw.wifi_connected ? "开" : "关",
                     app->hw.wifi_connected ? C_WHITE : C_GRAY, FONT_28);

    /* Saved Wi-Fi list (up to 2 clickable saved networks) */
    int shown = (app->wifi_net_count > 2) ? 2 : app->wifi_net_count;
    for (int i = 0; i < shown; i++) {
        int y = 106 + i * 62;
        const McWifiNet *wn = &app->wifi_nets[i];
        bool sel = (app->wifi_sel == i);
        draw_mc_panel(fb, 12, y, 296, 56, wn->active ? 0xFF143428u : C_BG_CARD,
                      wn->active ? C_GRASS : (sel ? C_CYAN : C_BORDER_LT), wn->active || sel);
        draw_text_clip(fb, 24, y + 15, wn->ssid, C_WHITE, FONT_24, 196);
        fill_rect(fb, 226, y + 12, 70, 32, wn->active ? 0xFF1E5630u : 0xFF1A3648u);
        draw_text_center(fb, 261, y + 15, wn->active ? "已连" : "切换", wn->active ? C_GRASS : C_CYAN, FONT_24);
    }
    if (shown == 0) {
        draw_mc_panel(fb, 12, 114, 296, 112, C_BG_CARD, C_BORDER_LT, false);
        draw_text_center(fb, 160, 144, "暂无已存Wi-Fi", C_GRAY, FONT_24);
        draw_text_center(fb, 160, 178, "点下方搜索并连接", C_GOLD, FONT_24);
    }

    /* Bottom dual CTA: Left = In-app Wi-Fi Scanner, Right = Full Parent Settings (Key Sound / BT / Cloud!) */
    draw_mc_panel(fb, 12, 238, 180, 72, 0xFF143A4Eu, C_CYAN, true);
    draw_text_center(fb, 102, 248, "搜附近Wi-Fi", C_WHITE, FONT_24);
    draw_text_compact(fb, 102, 281, "选网输密码 直接连", C_GOLD, 3, 4, true, true);

    draw_mc_panel(fb, 198, 238, 110, 72, 0xFF282214u, C_GOLD, true);
    draw_text_center(fb, 253, 248, "全部设置", C_GOLD, FONT_24);
    draw_text_compact(fb, 253, 281, "按键/蓝牙", C_WHITE, 3, 4, true, true);
}

static void island_text_cb(uint32_t *fb, int x, int y, const char *utf8,
                           uint32_t color, int size_tier, bool centered, void *user) {
    (void)user;
    if (!utf8 || !utf8[0]) return;
    /* Only cast dark drop-shadow behind bright text; dark wood-brown text on cream looks razor-sharp without shadow! */
    int r = (int)((color >> 16) & 0xFF), g = (int)((color >> 8) & 0xFF), b = (int)(color & 0xFF);
    bool is_light = (r * 3 + g * 6 + b) > 1200;
    if (size_tier <= 0) {
        draw_text_compact(fb, x, y + 2, utf8, color, 2, 3, centered, is_light);
    } else if (size_tier == 1) {
        draw_text_compact(fb, x, y, utf8, color, 5, 6, centered, is_light);
    } else {
        if (centered) draw_text_center_clean(fb, x, y, utf8, color, FONT_28, is_light);
        else draw_text_raw(fb, x, y, utf8, color, FONT_28, is_light);
    }
}

/* ---------- Lifecycle & Unified 6-Button State Machine ---------- */
void mc_ui_init(McAppState *app, const char *data_dir) {
    memset(app, 0, sizeof(*app));
    app->screen = MC_SCR_HOME;
    app->home_sel = 0; /* Default highlight on app pages: 孵怪蛋! */
    app->home_page = 0; /* First screen on boot: Virtual Pet Room! */
    app->radar_submode = 1;
    app->stealth_hearts = 3;
    app->chat_mob_context = -1;
    app->just_completed_world = -1;
    app->note_last_key = -1;
    app->det_pick = -1;
    app->learn.selected_slot = -1;
    app->hw.battery_pct = 100;
    app->hw.screen_on = true;
    app->hw.led_enabled = true;
    app->hw.vibr_enabled = true;
    mc_storage_init(&app->col, data_dir);
    mc_storage_load(&app->col);
    mc_stories_ensure(&app->stories);
    mc_pet_init(&app->pet, data_dir);
    mc_pet_load(&app->pet);
    mc_island_init(&app->island, data_dir);
    mc_island_load(&app->island);
    mc_island_set_text_cb(&app->island, island_text_cb, NULL);
    app->hw.volume_pct = app->col.stats.volume_pct;
    if (app->hw.volume_pct > 80) app->hw.volume_pct = 80;
    reset_fly_game(app, 0);
}

static void push_act(McUiAction *acts, int *n, int max_acts, McUiActionType t, int ai, const char *as) {
    if (*n >= max_acts) return;
    acts[*n].type = t;
    acts[*n].arg_int = ai;
    acts[*n].arg_str[0] = '\0';
    acts[*n].arg_str2[0] = '\0';
    if (as) snprintf(acts[*n].arg_str, sizeof(acts[*n].arg_str), "%s", as);
    (*n)++;
}

static void push_act2(McUiAction *acts, int *n, int max_acts, McUiActionType t, const char *s1, const char *s2) {
    if (*n >= max_acts) return;
    acts[*n].type = t;
    acts[*n].arg_int = 0;
    acts[*n].arg_str[0] = '\0';
    acts[*n].arg_str2[0] = '\0';
    if (s1) snprintf(acts[*n].arg_str, sizeof(acts[*n].arg_str), "%s", s1);
    if (s2) snprintf(acts[*n].arg_str2, sizeof(acts[*n].arg_str2), "%s", s2);
    (*n)++;
}

static const char *home_voice_for(int idx) {
    switch (idx % 12) {
        case 0:  return "v_mode_hatch.wav";
        case 1:  return "v_mode_dex.wav";
        case 2:  return "v_mode_ai.wav";
        case 3:  return "v_mode_fly.wav";
        case 4:  return "v_mode_eng.wav";
        case 5:  return "v_mode_math.wav";
        case 6:  return "v_mode_hanzi.wav";
        case 7:  return "v_mode_note.wav";
        case 8:  return "v_mode_woodfish.wav";
        case 9:  return "v_mode_island.wav";
        case 10: return "v_mode_radio.wav";
        default: return "v_mode_story.wav";
    }
}

static void pet_show_toast(McAppState *app, const char *msg, uint64_t now_ms) {
    if (!app || !msg) return;
    snprintf(app->pet_toast, sizeof(app->pet_toast), "%.47s", msg);
    app->pet_toast_until_ms = now_ms + 2400;
}

static void dispatch_pet_result(McAppState *app, const McPetActionResult *res, uint64_t now_ms,
                                McUiAction *acts, int *na, int max_acts) {
    if (!app || !res) return;
    if (res->evolved) {
        mc_ui_spawn_fireworks(app, now_ms);
        app->flash_color = C_GOLD;
        app->flash_until_ms = now_ms + 280;
        if (app->hw.vibr_enabled) mc_hw_vibrate_ms(220);
        pet_show_toast(app, "太棒啦! 长大升级啦!", now_ms);
    } else if (res->event == MC_PET_EVT_HATCHED) {
        mc_ui_spawn_fireworks(app, now_ms);
        if (app->hw.vibr_enabled) mc_hw_vibrate_ms(180);
        pet_show_toast(app, "破壳啦! 你好小伙伴!", now_ms);
    } else if (res->event == MC_PET_EVT_FED_TREAT) {
        spawn_particle(app, 160.0f, 128.0f, 0.0f, -52.0f, C_GOLD, 850, "大餐!", now_ms);
        if (app->hw.vibr_enabled) mc_hw_vibrate_ms(95);
        pet_show_toast(app, "豪华大餐! 成长翻倍!", now_ms);
    } else if (res->event == MC_PET_EVT_FED_NORMAL) {
        spawn_particle(app, 160.0f, 134.0f, 0.0f, -48.0f, C_ORANGE, 750, "真香", now_ms);
        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(24);
        pet_show_toast(app, "吧唧吧唧 吃饱啦!", now_ms);
    } else if (res->event == MC_PET_EVT_NO_TREAT) {
        pet_show_toast(app, "去学习或弹音乐赚大餐!", now_ms);
    } else if (res->event == MC_PET_EVT_PETTED) {
        spawn_particle(app, 160.0f, 120.0f, 0.0f, -55.0f, C_RED, 800, "喜欢!", now_ms);
        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(22);
        pet_show_toast(app, "摸摸头 开心极啦!", now_ms);
    } else if (res->event == MC_PET_EVT_PLAYED) {
        spawn_particle(app, 160.0f, 120.0f, 0.0f, -60.0f, C_CYAN, 800, "耶!", now_ms);
        if (app->hw.vibr_enabled) mc_hw_vibrate_ms(60);
        pet_show_toast(app, "一起玩好开心!", now_ms);
    } else if (res->event == MC_PET_EVT_CLEANED) {
        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(24);
        pet_show_toast(app, "扫干净香喷喷!", now_ms);
    } else if (res->event == MC_PET_EVT_HEALED) {
        if (app->hw.vibr_enabled) mc_hw_vibrate_ms(80);
        pet_show_toast(app, "病好啦 充满活力!", now_ms);
    } else if (res->event == MC_PET_EVT_VACATION_ON) {
        pet_show_toast(app, "去度假啦 暂停掉血", now_ms);
    } else if (res->event == MC_PET_EVT_VACATION_OFF) {
        pet_show_toast(app, "度假回来啦!", now_ms);
    } else if (res->event == MC_PET_EVT_EGG_TAP) {
        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(28);
        pet_show_toast(app, "咚咚咚 快醒啦!", now_ms);
    } else if (res->event == MC_PET_EVT_RESCUED) {
        mc_ui_spawn_fireworks(app, now_ms);
        pet_show_toast(app, "集满3星 欢喜回家啦!", now_ms);
    }

    if (res->voice_id && res->voice_id[0]) {
        char vwav[64];
        snprintf(vwav, sizeof(vwav), "%.56s.wav", res->voice_id);
        const char *sfx = (res->evolved || res->event == MC_PET_EVT_HATCHED || res->event == MC_PET_EVT_RESCUED)
                          ? "fireworks.wav"
                          : (res->event == MC_PET_EVT_FED_TREAT ? "rare.wav" : "learn_ok.wav");
        if (res->event == MC_PET_EVT_NO_TREAT || res->event == MC_PET_EVT_VACATION_ON ||
            res->event == MC_PET_EVT_VACATION_OFF || res->event == MC_PET_EVT_EGG_TAP) {
            push_act(acts, na, max_acts, MC_ACT_PLAY_VOICE, 0, vwav);
        } else {
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, sfx, vwav);
        }
    }
    if (app->pet.dirty) {
        mc_pet_save(&app->pet);
        app->cloud_dirty = true;
    }
}

static void consume_island_events(McAppState *app, const McIslandEvents *iev, uint64_t now_ms,
                                  McUiAction *acts, int *na, int max_acts) {
    if (!app || !iev) return;
    if (iev->vibrate_ms > 0 && app->hw.vibr_enabled) mc_hw_vibrate_ms(iev->vibrate_ms);
    if (iev->led_set && app->hw.led_enabled) mc_hw_led_set(true, iev->led_color, iev->led_pwm);
    if (iev->sfx[0] && iev->voice[0]) {
        push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, iev->sfx, iev->voice);
    } else if (iev->voice[0]) {
        push_act(acts, na, max_acts, MC_ACT_PLAY_VOICE, 0, iev->voice);
    } else if (iev->sfx[0]) {
        push_act(acts, na, max_acts, MC_ACT_PLAY_SFX, 0, iev->sfx);
    }
    if (iev->state_dirty) {
        mc_island_save(&app->island);
        app->cloud_dirty = true;
    }
    if (iev->request_learning_airdrop) {
        /* Launch a quick 2-question learning rescue quiz, then fly airdrop back into island! */
        app->island_airdrop_quiz_left = 2;
        app->screen = MC_SCR_MATH;
        app->learn.q_idx = 0;
        mc_learn_next_question(app, now_ms);
        snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "答对2题领荒岛空投!");
        app->learn.toast_until_ms = now_ms + 3000;
        push_act(acts, na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_island_call_airdrop.wav");
    } else if (iev->request_exit_home) {
        mc_island_save(&app->island);
        app->screen = MC_SCR_HOME;
        app->home_page = 3;
        app->home_sel = 9;
        push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
    }
}

static bool is_learn_screen(McScreen s) {
    return s == MC_SCR_ENGLISH || s == MC_SCR_MATH || s == MC_SCR_HANZI;
}

static void spawn_hanzi_fx(McAppState *app, McHanziFx fx, uint64_t now_ms) {
    uint32_t c1 = C_GOLD, c2 = C_WHITE;
    float vy_base = -50.0f;
    if (fx == MC_FX_FIRE)      { c1 = C_ORANGE; c2 = C_RED;   vy_base = -90.0f; }
    else if (fx == MC_FX_RAIN) { c1 = C_CYAN;  c2 = C_BLUE;  vy_base = 65.0f;  }
    else if (fx == MC_FX_BOLT) { c1 = C_GOLD;   c2 = C_CYAN; vy_base = 20.0f;  }
    else if (fx == MC_FX_WIND) { c1 = C_WHITE;  c2 = C_CYAN; vy_base = -20.0f; }
    else if (fx == MC_FX_SNOW) { c1 = C_WHITE;  c2 = C_BLUE;  vy_base = 35.0f;  }
    else if (fx == MC_FX_LEAF) { c1 = C_GRASS;  c2 = C_GOLD;  vy_base = -45.0f; }
    for (int i = 0; i < 12; i++) {
        float px = 40.0f + (float)((i * 23) % 240);
        float py = (vy_base > 0.0f) ? 74.0f : 185.0f;
        float vx = (fx == MC_FX_WIND) ? 95.0f : (float)(((i % 5) - 2) * 24);
        float vy = vy_base + (float)((i % 3) * 14 - 14);
        spawn_particle(app, px, py, vx, vy, (i & 1) ? c1 : c2, 950, NULL, now_ms);
    }
}

static void grade_learn_choice(McAppState *app, int slot, uint64_t now_ms,
                               McUiAction *acts, int *na, int max_acts) {
    if (slot < 0 || slot > 2 || app->learn.answered_ok) return;
    if (app->learn.voice_listening) {
        app->learn.voice_listening = false;
        push_act(acts, na, max_acts, MC_ACT_AI_ABORT, 0, NULL);
    }
    app->learn.voice_arm_at_ms = 0;
    app->learn.selected_slot = slot;

    if (slot == app->learn.correct_slot) {
        app->learn.answered_ok = true;
        bool bonus_egg = false;
        int unlocked_skin = 0;
        mc_storage_award_star(&app->col, &bonus_egg, &unlocked_skin);
        bool eng_unlocked = (app->screen == MC_SCR_ENGLISH) ? mc_storage_record_eng_ok(&app->col) : false;

        /* Unified Motivation Loop: every correct study answer feeds the Virtual Pet & Island Airdrop! */
        McPetActionResult pres;
        memset(&pres, 0, sizeof(pres));
        bool pet_hooked = mc_pet_on_study_reward(&app->pet, 1, now_ms, &pres);
        if (app->pet.dirty) mc_pet_save(&app->pet);
        app->cloud_dirty = true;

        app->flash_color = C_GRASS;
        app->flash_until_ms = now_ms + 240;
        if (app->hw.vibr_enabled) mc_hw_vibrate_ms((unlocked_skin || eng_unlocked || pres.event == MC_PET_EVT_RESCUED) ? 220 : (bonus_egg ? 180 : 75));

        if (app->screen == MC_SCR_HANZI && app->learn.hanzi_id >= 0 && app->learn.hanzi_id < MC_HANZI_COUNT) {
            spawn_hanzi_fx(app, MC_HANZI_ITEMS[app->learn.hanzi_id].fx, now_ms);
        } else {
            mc_ui_spawn_fireworks(app, now_ms);
        }
        spawn_particle(app, 160.0f, 120.0f, 0.0f, -55.0f, C_GRASS, 900, "+1★", now_ms);

        /* Priority 1: Island Airdrop rescue quiz completion -> return directly to Island with parachute drop! */
        if (app->island_airdrop_quiz_left > 0) {
            app->island_airdrop_quiz_left--;
            if (app->island_airdrop_quiz_left <= 0) {
                mc_island_grant_airdrop(&app->island, now_ms);
                mc_island_save(&app->island);
                app->screen = MC_SCR_ISLAND;
                push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "fireworks.wav", "v_island_airdrop.wav");
                return;
            }
            snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "还差1题就能领空投!");
            app->learn.toast_until_ms = now_ms + 2200;
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "learn_ok.wav", "v_learn_ok1.wav");
            app->learn.next_q_at_ms = now_ms + 1900;
            return;
        }

        /* Priority 2: Runaway pet rescued by 3 learning stars! */
        if (pet_hooked && pres.event == MC_PET_EVT_RESCUED) {
            app->study_for_pet_rescue = false;
            snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "宠物欢喜回家啦!");
            app->learn.toast_until_ms = now_ms + 3400;
            pet_show_toast(app, "集满3星 欢喜回家啦!", now_ms);
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "fireworks.wav", "v_pet_rescued.wav");
            app->learn.next_q_at_ms = now_ms + 3200;
            return;
        } else if (pet_hooked && pres.event == MC_PET_EVT_RESCUE_PROGRESS) {
            snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "接宠物回家 %d/3 ★", app->pet.rescue_stars);
            app->learn.toast_until_ms = now_ms + 2400;
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "learn_ok.wav", "v_pet_rescue_step.wav");
            app->learn.next_q_at_ms = now_ms + 2200;
            return;
        }

        if (unlocked_skin == 1) {
            snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "火箭鸡皮肤解锁!");
            app->learn.toast_until_ms = now_ms + 3200;
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "skin_unlock.wav", "v_unlock_skin1.wav");
            app->learn.next_q_at_ms = now_ms + 3400;
        } else if (unlocked_skin == 2) {
            snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "飞翼龙皮肤解锁!");
            app->learn.toast_until_ms = now_ms + 3200;
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "skin_unlock.wav", "v_unlock_skin2.wav");
            app->learn.next_q_at_ms = now_ms + 3400;
        } else if (unlocked_skin == 3) {
            snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "紫晶龙皮肤解锁!");
            app->learn.toast_until_ms = now_ms + 3200;
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "skin_unlock.wav", "v_unlock_skin3.wav");
            app->learn.next_q_at_ms = now_ms + 3400;
        } else if (eng_unlocked) {
            snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "新字母解锁啦!");
            app->learn.toast_until_ms = now_ms + 3000;
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "skin_unlock.wav", "v_eng_unlock.wav");
            app->learn.next_q_at_ms = now_ms + 3200;
        } else if (bonus_egg) {
            snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "奖神秘金蛋+大餐!");
            app->learn.toast_until_ms = now_ms + 2600;
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "fireworks.wav", "v_learn_ok3.wav");
            app->learn.next_q_at_ms = now_ms + 2800;
        } else {
            const char *okv = ((app->col.stats.learn_stars % 5) == 0 && pet_hooked)
                              ? "v_learn_star_pet.wav"
                              : ((app->col.stats.learn_stars & 1) ? "v_learn_ok1.wav" : "v_learn_ok2.wav");
            if (pet_hooked && pres.treat_delta > 0) {
                snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "+1★ 宠物大餐+1!");
                app->learn.toast_until_ms = now_ms + 1800;
            }
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "learn_ok.wav", okv);
            app->learn.next_q_at_ms = now_ms + 2100;
        }
    } else {
        app->learn.answered_ok = false;
        mc_storage_reset_streak(&app->col);
        if (app->hw.vibr_enabled) mc_hw_vibrate_ms(40);
        push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "learn_wrong.wav", "v_learn_retry.wav");
    }
}

int mc_ui_try_learn_stt(McAppState *app, const char *stt_text, uint64_t now_ms,
                        McUiAction *acts, int max_acts) {
    int na = 0;
    if (!app || !is_learn_screen(app->screen) || app->learn.answered_ok) return 0;
    int slot = mc_learn_match_stt(app, stt_text);
    if (slot >= 0) {
        grade_learn_choice(app, slot, now_ms, acts, &na, max_acts);
    } else {
        /* Unclear voice match -> NEVER count wrong or break streak; encourage tapping! */
        app->learn.voice_listening = false;
        snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "点一下大按钮!");
        app->learn.toast_until_ms = now_ms + 2000;
    }
    return na;
}

static void leave_subscreen_cleanup(McAppState *app, McUiAction *acts, int *na, int max_acts) {
    if (app->screen == MC_SCR_AI) {
        app->ai_tap_listening = false;
        app->ai_auto_chat = false;
        app->ai_auto_listen_at_ms = 0;
        push_act(acts, na, max_acts, MC_ACT_AI_ABORT, 0, NULL);
    } else if (is_learn_screen(app->screen)) {
        if (app->learn.voice_listening) {
            app->learn.voice_listening = false;
            push_act(acts, na, max_acts, MC_ACT_AI_ABORT, 0, NULL);
        }
        app->learn.voice_arm_at_ms = 0;
        app->learn.next_q_at_ms = 0;
        push_act(acts, na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
    } else if (app->screen == MC_SCR_RADIO) {
        push_act(acts, na, max_acts, MC_ACT_MEDIA_STOP, 0, NULL);
    } else if (app->screen == MC_SCR_STORY) {
        if (app->story_tab == 1 && app->stories.count > 0 && app->media_playing) {
            int si = app->story_idx % app->stories.count;
            mc_storage_save_story_pos(&app->col, app->stories.items[si].path, app->media_pos_sec);
        }
        push_act(acts, na, max_acts, MC_ACT_MEDIA_STOP, 0, NULL);
        push_act(acts, na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
    } else if (app->screen == MC_SCR_DEX_DETAIL && app->mimic_recording) {
        app->mimic_recording = false;
        push_act(acts, na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
    }
    app->parent_unlocked = false;
    app->factory_holding = false;
}

static void trigger_note_key(McAppState *app, int key, uint64_t now_ms, McUiAction *acts, int *na, int max_acts) {
    if (key < 0 || key > 7) return;
    app->note_last_key = key;
    app->note_hit_ms = now_ms;
    bool is_drum = ((app->note_inst & 3) == 3);
    char fstr[24];
    if (is_drum) {
        snprintf(fstr, sizeof(fstr), "%d", key);
    } else {
        snprintf(fstr, sizeof(fstr), "%.2f", NOTE_FREQS[key]);
    }
    push_act(acts, na, max_acts, MC_ACT_SYNTH_NOTE, app->note_inst & 3, fstr);
    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(is_drum && (key == 0 || key == 1) ? 22 : 16);

    int col = key & 3, row = key >> 2;
    spawn_particle(app, (float)(46 + col * 76), (float)(176 + row * 72),
                   (float)((key - 3) * 8), -75.0f, NOTE_COLORS[key], 620,
                   is_drum ? DRUM_LABELS[key] : NOTE_LABELS[key], now_ms);

    if (!is_drum && app->note_song > 0 && key == note_target_key(app)) {
        const int *mel = note_song_melody(app->note_song);
        int len = 0;
        while (mel && mel[len] >= 0) len++;
        app->note_song_step++;
        if (len > 0 && app->note_song_step >= len) {
            app->note_song_step = 0;
            bool b_egg = false; int u_skin = 0;
            mc_storage_award_star(&app->col, &b_egg, &u_skin);
            McPetActionResult pres;
            memset(&pres, 0, sizeof(pres));
            (void)mc_pet_on_study_reward(&app->pet, 1, now_ms, &pres);
            if (app->pet.dirty) mc_pet_save(&app->pet);
            app->cloud_dirty = true;
            mc_ui_spawn_fireworks(app, now_ms);
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "rare.wav",
                      (pres.event == MC_PET_EVT_RESCUED) ? "v_pet_rescued.wav" : "v_pet_study_treat.wav");
            if (app->hw.vibr_enabled) mc_hw_vibrate_ms(140);
        }
    }
}

static void reset_rhythm_game(McAppState *app, uint64_t now_ms) {
    if (app->note_song <= 0 || app->note_song >= NOTE_SONG_COUNT) app->note_song = 1;
    if ((app->note_inst & 3) == 3) app->note_inst = 0;
    memset(app->rhy_notes, 0, sizeof(app->rhy_notes));
    memset(app->rhy_lane_flash_ms, 0, sizeof(app->rhy_lane_flash_ms));
    const int *mel = note_song_melody(app->note_song);
    int len = 0;
    while (mel && mel[len] >= 0) len++;
    app->rhy_total = len;
    app->rhy_spawn_idx = 0;
    app->rhy_score = 0;
    app->rhy_combo = 0;
    app->rhy_hits = 0;
    app->rhy_done = false;
    app->rhy_last_step_ms = now_ms;
    /* Pre-spawn the very first block right away so gameplay starts instantaneously! */
    if (len > 0) {
        int nk = mel[0] & 7;
        app->rhy_notes[0].active = true;
        app->rhy_notes[0].note_key = nk;
        app->rhy_notes[0].lane = nk / 2;
        app->rhy_notes[0].y = 84.0f;
        app->rhy_spawn_idx = 1;
    }
    app->rhy_next_spawn_ms = now_ms + ((app->note_song == 4) ? 560u : 640u);
}

static void hit_rhythm_lane(McAppState *app, int lane, uint64_t now_ms,
                            McUiAction *acts, int *na, int max_acts) {
    if (lane < 0 || lane > 3) return;
    app->rhy_lane_flash_ms[lane] = now_ms + 180;
    int inst = app->note_inst & 3;
    if (inst == 3) inst = 0;

    /* Find the lowest active block in this lane inside the generous kid-friendly hit zone */
    int best = -1;
    float best_y = -1.0f;
    for (int i = 0; i < MC_RHY_MAX_NOTES; i++) {
        if (!app->rhy_notes[i].active || app->rhy_notes[i].lane != lane) continue;
        float y = app->rhy_notes[i].y;
        if (y >= 145.0f && y <= 284.0f && y > best_y) {
            best_y = y;
            best = i;
        }
    }

    char fstr[24];
    if (best >= 0) {
        int nk = app->rhy_notes[best].note_key & 7;
        float dist = fabsf(app->rhy_notes[best].y - 226.0f);
        bool perfect = (dist <= 32.0f);
        app->rhy_notes[best].active = false;
        app->rhy_score += perfect ? 10 : 6;
        app->rhy_combo++;
        app->rhy_hits++;
        app->note_last_key = nk;
        app->note_hit_ms = now_ms;
        snprintf(fstr, sizeof(fstr), "%.2f", NOTE_FREQS[nk]);
        push_act(acts, na, max_acts, MC_ACT_SYNTH_NOTE, inst, fstr);
        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
        spawn_particle(app, (float)(47 + lane * 75), 196.0f, 0.0f, -68.0f,
                       perfect ? C_GOLD : C_GRASS, 620, perfect ? "完美!" : "好棒!", now_ms);

        /* Check if entire song is now cleared! */
        bool any_left = false;
        for (int i = 0; i < MC_RHY_MAX_NOTES; i++) {
            if (app->rhy_notes[i].active) { any_left = true; break; }
        }
        if (!any_left && app->rhy_spawn_idx >= app->rhy_total && app->rhy_total > 0) {
            app->rhy_done = true;
            bool b_egg = false; int u_skin = 0;
            mc_storage_award_star(&app->col, &b_egg, &u_skin);
            McPetActionResult pres;
            memset(&pres, 0, sizeof(pres));
            (void)mc_pet_on_study_reward(&app->pet, 1, now_ms, &pres);
            if (app->pet.dirty) mc_pet_save(&app->pet);
            app->cloud_dirty = true;
            mc_ui_spawn_fireworks(app, now_ms);
            push_act2(acts, na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "rare.wav",
                      (pres.event == MC_PET_EVT_RESCUED) ? "v_pet_rescued.wav" : "v_pet_study_treat.wav");
            if (app->hw.vibr_enabled) mc_hw_vibrate_ms(140);
        }
    } else {
        /* Gentle preview tone when tapping an empty lane so kids never feel ignored */
        int nk = lane * 2;
        snprintf(fstr, sizeof(fstr), "%.2f", NOTE_FREQS[nk]);
        push_act(acts, na, max_acts, MC_ACT_SYNTH_NOTE, inst, fstr);
        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(12);
    }
}

static void trigger_woodfish_knock(McAppState *app, uint64_t now_ms, McUiAction *acts, int *na, int max_acts) {
    /* 80ms debounce prevents accidental pocket bounce / switch chatter */
    if (app->wf_last_tap_ms > 0 && now_ms < app->wf_last_tap_ms + 80) return;
    app->wf_last_tap_ms = now_ms;
    app->wf_bounce_until_ms = now_ms + 150;
    mc_storage_woodfish_tap(&app->col);

    int style = app->col.stats.woodfish_style % 3;
    if (style == 0) {
        push_act(acts, na, max_acts, MC_ACT_SYNTH_NOTE, 4, "615.00");
    } else if (style == 1) {
        push_act(acts, na, max_acts, MC_ACT_SYNTH_NOTE, 5, "432.00");
    }
    if (app->hw.vibr_enabled) mc_hw_vibrate_ms((style == 2) ? 45 : 32);

    if (app->hw.screen_on) {
        spawn_particle(app, 160.0f + (float)(((int)now_ms % 41) - 20), 108.0f,
                       0.0f, -52.0f, C_GOLD, 680, "+1", now_ms);
    }

    /* Delight: Every 100 taps -> pixel fireworks + celebration buzz! */
    if (app->col.stats.woodfish_today > 0 && (app->col.stats.woodfish_today % 100) == 0) {
        mc_ui_spawn_fireworks(app, now_ms);
        push_act(acts, na, max_acts, MC_ACT_PLAY_SFX, 0, "fireworks.wav");
        if (app->hw.vibr_enabled) mc_hw_vibrate_ms(220);
    }
}

static bool is_key_click_sfx(const char *sfx) {
    return sfx && (strcmp(sfx, "click.wav") == 0 || strcmp(sfx, "vol_max.wav") == 0);
}

static int filter_key_sound_actions(const McAppState *app, McUiAction *acts, int na) {
    if (!app || !acts || na <= 0 || app->col.stats.key_sound) return na;
    int out = 0;
    for (int i = 0; i < na; i++) {
        if (acts[i].type == MC_ACT_PLAY_SFX && is_key_click_sfx(acts[i].arg_str)) {
            continue;
        }
        if (acts[i].type == MC_ACT_PLAY_SFX_AND_VOICE && is_key_click_sfx(acts[i].arg_str)) {
            if (!acts[i].arg_str2[0]) continue;
            acts[i].type = MC_ACT_PLAY_VOICE;
            memcpy(acts[i].arg_str, acts[i].arg_str2, sizeof(acts[i].arg_str));
            acts[i].arg_str[sizeof(acts[i].arg_str) - 1] = '\0';
            acts[i].arg_str2[0] = '\0';
        }
        if (out != i) acts[out] = acts[i];
        out++;
    }
    return out;
}

static void apply_brightness_level(McAppState *app, int new_level, uint64_t now_ms, bool show_toast) {
    if (new_level < 0) new_level = 0;
    if (new_level >= MC_BRIGHT_LEVELS) new_level = MC_BRIGHT_LEVELS - 1;
    app->col.stats.brightness_level = new_level;
    mc_storage_save_stats(&app->col);
    if (app->hw.screen_on) {
        mc_hw_set_screen(true, mc_brightness_value(new_level));
    }
    if (show_toast) {
        snprintf(app->bright_toast, sizeof(app->bright_toast), "%s", brightness_full_name(new_level));
        app->bright_toast_until_ms = now_ms + 1800;
    }
}

static int mc_ui_handle_event_impl(McAppState *app, const McEvent *ev, uint64_t now_ms, McUiAction *acts, int max_acts) {
    int na = 0;
    if (!ev || ev->type == MC_EV_NONE) return 0;

    /* Track MARK / STOP held states globally for 3s parent combo */
    if (ev->type == MC_EV_KEY_MARK_DOWN) app->mark_held = true;
    else if (ev->type == MC_EV_KEY_MARK_UP) { app->mark_held = false; app->home_combo_ms = 0; app->parent_combo_ms = 0; }
    else if (ev->type == MC_EV_KEY_STOP_DOWN) app->stop_held = true;
    else if (ev->type == MC_EV_KEY_STOP_UP) { app->stop_held = false; app->home_combo_ms = 0; app->parent_combo_ms = 0; }

    /* Power button global handling: short press keeps Woodfish blind-tap & Meditation alive! */
    if (ev->type == MC_EV_KEY_POWER_LONG) {
        push_act(acts, &na, max_acts, MC_ACT_POWEROFF, 0, NULL);
        return na;
    }
    if (ev->type == MC_EV_KEY_POWER_SHORT) {
        app->hw.screen_on = !app->hw.screen_on;
        mc_hw_set_screen(app->hw.screen_on,
                         app->hw.screen_on ? mc_brightness_value(app->col.stats.brightness_level) : 0);
        if (!app->hw.screen_on) {
            if (app->screen == MC_SCR_WOODFISH) {
                app->wf_screen_off_ms = now_ms;
            } else if (app->screen == MC_SCR_RADIO || app->screen == MC_SCR_STORY) {
                /* Keep Radio / Local Music / Bedtime Stories playing smoothly with screen off! */
            } else {
                push_act(acts, &na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
            }
        }
        return na;
    }

    /* Volume keys ALWAYS adjust real software master volume (0%..80%, step 10%) */
    if (ev->type == MC_EV_KEY_VOL_UP || ev->type == MC_EV_KEY_VOL_DOWN) {
        int delta = (ev->type == MC_EV_KEY_VOL_UP) ? 10 : -10;
        int nv = app->hw.volume_pct + delta;
        bool hit_max = (delta > 0 && nv >= 80);
        if (nv > 80) nv = 80;
        if (nv < 0) nv = 0;
        app->col.stats.volume_pct = nv;
        mc_storage_save_stats(&app->col);
        app->vol_hud_until_ms = now_ms + 1600;
        push_act(acts, &na, max_acts, MC_ACT_SET_VOLUME, nv, NULL);
        if (nv > 0) {
            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, hit_max ? "vol_max.wav" : "click.wav");
        }
        return na;
    }

    /* Screen-OFF input handling:
     * - In Woodfish: REC taps blind (5-min idle cutoff guards pocket spam).
     * - In Radio/Story: REC pauses/resumes, MARK skips next blindly!
     * - Elsewhere: Touch or REC/MARK wakes screen cleanly. */
    if (!app->hw.screen_on) {
        if (app->screen == MC_SCR_WOODFISH) {
            if (ev->type == MC_EV_KEY_REC_DOWN) {
                uint64_t ref = (app->wf_last_tap_ms > app->wf_screen_off_ms) ? app->wf_last_tap_ms : app->wf_screen_off_ms;
                if (now_ms <= ref + 300000ull) {
                    trigger_woodfish_knock(app, now_ms, acts, &na, max_acts);
                }
            }
            return na;
        }
        if (app->screen == MC_SCR_RADIO || (app->screen == MC_SCR_STORY && app->story_tab == 1)) {
            if (ev->type == MC_EV_KEY_REC_DOWN) {
                push_act(acts, &na, max_acts, MC_ACT_MEDIA_TOGGLE_PAUSE, 0, NULL);
                return na;
            } else if (ev->type == MC_EV_KEY_MARK_DOWN) {
                if (app->screen == MC_SCR_RADIO && app->radio_tab == 0 && app->radio.count > 0) {
                    app->col.stats.radio_idx = (app->col.stats.radio_idx + 1) % app->radio.count;
                    mc_storage_save_stats(&app->col);
                    push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, 0, app->radio.items[app->col.stats.radio_idx].url);
                } else if (app->screen == MC_SCR_RADIO && app->radio_tab == 1) {
                    push_act(acts, &na, max_acts, MC_ACT_MUSIC_STEP, 1, NULL);
                } else if (app->screen == MC_SCR_STORY && app->stories.count > 0) {
                    app->story_idx = (app->story_idx + 1) % app->stories.count;
                    app->story_alb_idx = mc_stories_find_album_for_idx(&app->stories, app->story_idx);
                    const McStoryTrack *tr = &app->stories.items[app->story_idx];
                    mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, 0, tr->duration_sec);
                    push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, 0, tr->path);
                }
                return na;
            }
        }
        if (ev->type == MC_EV_TOUCH_DOWN || ev->type == MC_EV_KEY_REC_DOWN || ev->type == MC_EV_KEY_MARK_DOWN) {
            app->hw.screen_on = true;
            mc_hw_set_screen(true, mc_brightness_value(app->col.stats.brightness_level));
        }
        return na;
    }

    if (ev->type == MC_EV_HEADPHONE_CHANGE) {
        app->hw.headphone_in = (ev->value != 0);
        return na;
    }

    /* Top-left tactile Back button works across standard sub-screens (MC_SCR_ISLAND handles its own Menu/Back!) */
    if (app->screen != MC_SCR_HOME && app->screen != MC_SCR_ISLAND &&
        ev->type == MC_EV_TOUCH_DOWN && ev->y < 32 && ev->x < 72) {
        if (app->screen == MC_SCR_DEX_DETAIL) {
            if (app->mimic_recording) {
                app->mimic_recording = false;
                push_act(acts, &na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
            }
            app->screen = MC_SCR_DEX;
            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
        } else if (app->screen == MC_SCR_BT) {
            app->screen = MC_SCR_SETTINGS;
            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
        } else if (app->screen == MC_SCR_WIFI) {
            app->wifi_factory_exit_ms = 0;
            if (app->wifi_view > 0) {
                app->wifi_view--;
                mc_hw_wifi_clear_op_status();
            } else {
                app->screen = (app->wifi_return_scr == MC_SCR_HOME) ? MC_SCR_HOME : MC_SCR_SETTINGS;
            }
            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
        } else if (app->screen == MC_SCR_RADIO && app->radio_tab == 1 &&
                   app->music.ready && app->music_view > 0) {
            app->music_view--;
            if (app->music_view == 1) app->music_tr_page = app->music.track_idx / 4;
            if (app->music_view == 0) app->music_pl_page = app->music.playlist_idx / 4;
            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
            if (!app->media_playing) push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
        } else if (app->screen == MC_SCR_STORY && app->story_tab == 1 &&
                   app->stories.count > 0 && app->story_view > 0) {
            if (app->story_view == 3) {
                app->story_alb_idx = mc_stories_find_album_for_idx(&app->stories, app->story_idx);
                if (app->story_alb_idx < app->stories.album_count) {
                    app->story_ep_page = (app->story_idx - app->stories.albums[app->story_alb_idx].start_idx) / 4;
                }
                app->story_view = 1;
            } else {
                app->story_view = 0;
            }
            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
            if (!app->media_playing) push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
        } else {
            if (app->screen == MC_SCR_STORY && app->story_tab == 1 &&
                app->stories.count > 0 && app->media_playing) {
                int si = app->story_idx % app->stories.count;
                const McStoryTrack *tr = &app->stories.items[si];
                mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, app->media_pos_sec, tr->duration_sec);
            }
            leave_subscreen_cleanup(app, acts, &na, max_acts);
            app->screen = MC_SCR_HOME;
            push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
        }
        return na;
    }

    switch (app->screen) {
        case MC_SCR_HOME:
            if (app->mark_held && app->stop_held) {
                if (app->home_combo_ms == 0) app->home_combo_ms = now_ms;
                break;
            }
            if (ev->type == MC_EV_TOUCH_DOWN && ev->y < 36 && ev->x < 72) {
                /* Kid-proof 1.5s long-press on top-left grass icon opens Parent Settings (works on E1 single-ADC hw!) */
                app->touch_active = false;
                app->home_logo_held = true;
                app->home_combo_ms = now_ms;
                break;
            }
            if (ev->type == MC_EV_TOUCH_UP && app->home_logo_held) {
                app->home_logo_held = false;
                app->home_combo_ms = 0;
                break;
            }
            if (ev->type == MC_EV_TOUCH_DOWN && ev->y < 32 && ev->x >= 136 && ev->x < 212) {
                /* One-tap Night-Lamp / 4-level Brightness quick toggle (steps dimmer first for bedtime!) */
                app->touch_active = false;
                int cur = app->col.stats.brightness_level;
                if (cur < 0 || cur >= MC_BRIGHT_LEVELS) cur = 2;
                int nl = (cur + MC_BRIGHT_LEVELS - 1) % MC_BRIGHT_LEVELS;
                apply_brightness_level(app, nl, now_ms, true);
                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                break;
            }
            if (ev->type == MC_EV_TOUCH_DOWN && ev->y < 32 && ev->x >= 212) {
                /* Direct tap on top-right Wi-Fi icon opens Network & Wi-Fi On/Off Settings! */
                app->touch_active = false;
                app->screen = MC_SCR_WIFI;
                app->wifi_return_scr = MC_SCR_HOME;
                app->wifi_view = 0;
                app->wifi_sel = 0;
                app->wifi_factory_exit_ms = 0;
                push_act(acts, &na, max_acts, MC_ACT_WIFI_REFRESH, 0, NULL);
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                break;
            }
            if (ev->type == MC_EV_TOUCH_DOWN) {
                app->touch_down_x = ev->x;
                app->touch_down_y = ev->y;
                app->touch_active = true;
            } else if (ev->type == MC_EV_TOUCH_UP && app->touch_active) {
                app->touch_active = false;
                int dy = ev->y - app->touch_down_y;
                int dx = ev->x - app->touch_down_x;
                int tx = app->touch_down_x, ty = app->touch_down_y;
                if (dx <= -54 || (app->home_page > 0 && dy <= -38)) {
                    app->pet_picker_open = false;
                    app->home_page = (app->home_page + 1) % 4;
                    if (app->home_page > 0) app->home_sel = (app->home_page - 1) * 4;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    if (app->hw.vibr_enabled) mc_hw_vibrate_ms(18);
                } else if (dx >= 54 || (app->home_page > 0 && dy >= 38)) {
                    app->pet_picker_open = false;
                    app->home_page = (app->home_page + 3) % 4;
                    if (app->home_page > 0) app->home_sel = (app->home_page - 1) * 4;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    if (app->hw.vibr_enabled) mc_hw_vibrate_ms(18);
                } else if (ty >= 298) {
                    /* Tap bottom 4-page pills directly (0=Pet, 1=Play, 2=Learn, 3=Listen & Island) */
                    app->pet_picker_open = false;
                    if (tx < 113) app->home_page = 0;
                    else if (tx < 160) app->home_page = 1;
                    else if (tx < 207) app->home_page = 2;
                    else app->home_page = 3;
                    if (app->home_page > 0) app->home_sel = (app->home_page - 1) * 4;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    if (app->hw.vibr_enabled) mc_hw_vibrate_ms(18);
                } else if (app->home_page == 0 && ty >= 28 && ty < 298) {
                    /* ===== First Screen: Virtual Pet Room Interactions ===== */
                    McPetActionResult pres;
                    memset(&pres, 0, sizeof(pres));
                    if (!app->pet.active || app->pet_picker_open) {
                        if (app->pet.active && ty < 60 && tx >= 244) {
                            app->pet_picker_open = false;
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                        } else if (ty >= 238) {
                            app->pet_picker_open = false;
                            mc_pet_start_new(&app->pet, -1, (int64_t)time(NULL), now_ms, &pres);
                            dispatch_pet_result(app, &pres, now_ms, acts, &na, max_acts);
                        } else if (ty >= 60 && ty < 236) {
                            int col = (tx - 10) / 102;
                            if (col < 0) col = 0;
                            if (col > 2) col = 2;
                            int row = (ty - 62) / 86;
                            if (row < 0) row = 0;
                            if (row > 1) row = 1;
                            int pick = row * 3 + col;
                            if (pick >= 0 && pick < MC_PET_SPECIES_COUNT) {
                                app->pet_picker_open = false;
                                mc_pet_start_new(&app->pet, pick, (int64_t)time(NULL), now_ms, &pres);
                                dispatch_pet_result(app, &pres, now_ms, acts, &na, max_acts);
                            }
                        }
                    } else if (ty < 62 && tx >= 254) {
                        /* Open 6-pet picker / album overlay */
                        app->pet_picker_open = true;
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    } else if (app->pet.stage == MC_PET_STAGE_EGG) {
                        /* Tap egg or bottom wake CTA to hatch in 3 taps! */
                        if (mc_pet_hatch_tap(&app->pet, now_ms, &pres)) {
                            dispatch_pet_result(app, &pres, now_ms, acts, &na, max_acts);
                        }
                    } else if (app->pet.status == MC_PET_STAT_RUNAWAY) {
                        if (ty >= 236 && tx >= 214) {
                            app->pet_picker_open = true;
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                        } else if (ty >= 236) {
                            /* Jump directly to Play-to-Learn to earn 3 stars and bring pet home! */
                            app->study_for_pet_rescue = true;
                            app->screen = MC_SCR_MATH;
                            app->learn.q_idx = 0;
                            mc_learn_next_question(app, now_ms);
                            snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast),
                                     "集满3星接宠物回家 (%d/3)", app->pet.rescue_stars);
                            app->learn.toast_until_ms = now_ms + 3000;
                            push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_pet_runaway_hint.wav");
                        } else {
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_pet_runaway_hint.wav");
                        }
                    } else if (ty >= 62 && ty < 236) {
                        /* Tap pet body -> Pet head! */
                        if (mc_pet_pet_head(&app->pet, now_ms, &pres)) {
                            dispatch_pet_result(app, &pres, now_ms, acts, &na, max_acts);
                        } else {
                            pet_show_toast(app, mc_pet_hint_text(&app->pet), now_ms);
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(14);
                        }
                    } else if (ty >= 236) {
                        int btn = (tx - 8) / 77;
                        if (btn < 0) btn = 0;
                        if (btn > 3) btn = 3;
                        if (btn == 0) {
                            mc_pet_feed(&app->pet, false, now_ms, &pres);
                            dispatch_pet_result(app, &pres, now_ms, acts, &na, max_acts);
                        } else if (btn == 1) {
                            mc_pet_feed(&app->pet, true, now_ms, &pres);
                            dispatch_pet_result(app, &pres, now_ms, acts, &na, max_acts);
                        } else if (btn == 2) {
                            mc_pet_play(&app->pet, now_ms, &pres);
                            dispatch_pet_result(app, &pres, now_ms, acts, &na, max_acts);
                        } else {
                            if (app->pet.status == MC_PET_STAT_SICK || app->pet.poop_count > 0) {
                                mc_pet_clean_or_heal(&app->pet, now_ms, &pres);
                            } else {
                                mc_pet_toggle_vacation(&app->pet, now_ms, &pres);
                            }
                            dispatch_pet_result(app, &pres, now_ms, acts, &na, max_acts);
                        }
                    }
                } else if (app->home_page > 0 && ty >= 32 && ty < 294) {
                    int col = (tx >= 160) ? 1 : 0;
                    int row = (ty >= 164) ? 1 : 0;
                    app->home_sel = ((app->home_page - 1) % 3) * 4 + row * 2 + col;
                    goto enter_home_sel;
                }
            } else if (ev->type == MC_EV_KEY_MARK_DOWN) {
                if (app->home_page == 0) {
                    app->pet_picker_open = false;
                    app->home_page = 1;
                    app->home_sel = 0;
                } else {
                    app->home_sel = (app->home_sel + 1) % 12;
                    app->home_page = (app->home_sel / 4) + 1;
                }
                if (app->hw.vibr_enabled) mc_hw_vibrate_ms(18);
                push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, home_voice_for(app->home_sel));
            } else if (ev->type == MC_EV_KEY_STOP_DOWN) {
                if (app->pet_picker_open) {
                    app->pet_picker_open = false;
                } else {
                    push_act(acts, &na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
                }
            } else if (ev->type == MC_EV_KEY_REC_DOWN) {
                if (app->home_page == 0 && !app->pet_picker_open) {
                    McPetActionResult pres;
                    memset(&pres, 0, sizeof(pres));
                    if (!app->pet.active) {
                        mc_pet_start_new(&app->pet, -1, (int64_t)time(NULL), now_ms, &pres);
                    } else if (app->pet.stage == MC_PET_STAGE_EGG) {
                        mc_pet_hatch_tap(&app->pet, now_ms, &pres);
                    } else if (app->pet.status == MC_PET_STAT_RUNAWAY) {
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_pet_runaway_hint.wav");
                    } else {
                        mc_pet_feed(&app->pet, app->pet.treats > 0, now_ms, &pres);
                    }
                    dispatch_pet_result(app, &pres, now_ms, acts, &na, max_acts);
                    break;
                }
            enter_home_sel:
                if (app->hw.vibr_enabled) mc_hw_vibrate_ms(20);
                switch (app->home_sel % 12) {
                    case 0: { /* 孵怪蛋 + 交替播报引导学习赢金蛋的鼓励语音! */
                        app->screen = MC_SCR_HATCH;
                        app->hatch_phase = MC_HATCH_IDLE;
                        app->hatch_visit_cnt++;
                        const char *hv = "v_mode_hatch.wav";
                        if (app->col.stats.bonus_eggs == 0 && (app->hatch_visit_cnt % 2) == 0) {
                            static const char *ENC[4] = {
                                "v_hatch_encourage_1.wav", "v_hatch_encourage_2.wav",
                                "v_hatch_encourage_3.wav", "v_hatch_encourage_4.wav"
                            };
                            hv = ENC[(app->hatch_visit_cnt / 2) & 3];
                        }
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", hv);
                        break;
                    }
                    case 1: /* 我的怪 */
                        app->screen = MC_SCR_DEX;
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_mode_dex.wav");
                        break;
                    case 2: /* AI伙伴 */
                        if (!app->hw.wifi_connected) {
                            app->home_sel = 0;
                            app->home_page = 0;
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_offline.wav");
                        } else {
                            app->screen = MC_SCR_AI;
                            app->chat_mob_context = -1;
                            app->chat_clue[0] = '\0';
                            app->ai_tap_listening = false;
                            app->ai_auto_chat = true;
                            app->ai_seen_tts_seq = app->ai.tts_done_seq;
                            app->ai_auto_listen_at_ms = now_ms + 2200;
                            push_act(acts, &na, max_acts, MC_ACT_AI_CONNECT, 0, NULL);
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_mode_ai.wav");
                        }
                        break;
                    case 3: /* 飞起来 */
                        app->screen = MC_SCR_FLY;
                        reset_fly_game(app, now_ms);
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_mode_fly.wav");
                        break;
                    case 4: /* 英语自然拼读 */
                        app->screen = MC_SCR_ENGLISH;
                        app->learn.q_idx = 0;
                        mc_learn_next_question(app, now_ms);
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", app->learn.voice_clip);
                        break;
                    case 5: /* 趣味数学 */
                        app->screen = MC_SCR_MATH;
                        app->learn.q_idx = 0;
                        mc_learn_next_question(app, now_ms);
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", app->learn.voice_clip);
                        break;
                    case 6: /* 快乐识字 */
                        app->screen = MC_SCR_HANZI;
                        app->learn.q_idx = 0;
                        mc_learn_next_question(app, now_ms);
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", app->learn.voice_clip);
                        break;
                    case 7: /* 音符盒 */
                        app->screen = MC_SCR_NOTE;
                        app->note_song_step = 0;
                        app->note_last_key = -1;
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_mode_note.wav");
                        break;
                    case 8: /* 敲木鱼 */
                        app->screen = MC_SCR_WOODFISH;
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "woodfish.wav", "v_mode_woodfish.wav");
                        break;
                    case 9: /* 2D 荒岛露营 */
                        app->screen = MC_SCR_ISLAND;
                        app->island.view = MC_ISL_VIEW_MENU;
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_mode_island.wav");
                        break;
                    case 10: /* 电台与音乐 */
                        app->screen = MC_SCR_RADIO;
                        app->radio_tab = (app->radio.count > 0) ? 0 : 1;
                        app->music_view = 0;
                        app->music_pl_page = 0;
                        app->music_tr_page = 0;
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_mode_radio.wav");
                        break;
                    default: /* 听故事 */
                        app->screen = MC_SCR_STORY;
                        push_act(acts, &na, max_acts, MC_ACT_STORY_RESCAN, 0, NULL);
                        app->story_tab = (app->stories.count > 0) ? 1 : 0;
                        app->story_view = 0;
                        app->story_alb_page = 0;
                        app->story_hist_page = 0;
                        app->det_solved = false;
                        app->det_pick = -1;
                        if (app->story_tab == 0) {
                            char vn[48];
                            snprintf(vn, sizeof(vn), "%s.wav", MC_DET_CASES[app->det_case_idx % MC_DET_CASE_COUNT].voice_intro);
                            push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", vn);
                        } else {
                            push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_mode_story.wav");
                        }
                        break;
                }
            }
            break;

        case MC_SCR_RADAR:
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                app->screen = MC_SCR_HOME;
                push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
            } else if (ev->type == MC_EV_KEY_MARK_DOWN ||
                       (ev->type == MC_EV_TOUCH_DOWN && ev->x >= 256 && ev->y >= 28 && ev->y <= 86)) {
                app->radar_submode ^= 1;
                if (app->radar_submode == 1) reset_stealth_game(app, now_ms);
                push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "sonar.wav",
                          app->radar_submode == 1 ? "v_stealth_enter.wav" : "v_mode_radar.wav");
            } else if (ev->type == MC_EV_KEY_REC_DOWN ||
                       (ev->type == MC_EV_TOUCH_DOWN && app->radar_submode == 1 && app->stealth_phase != MC_ST_PLAYING && ev->y >= 44)) {
                if (app->radar_submode == 1) {
                    reset_stealth_game(app, now_ms);
                    push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "sonar.wav", "v_stealth_enter.wav");
                } else {
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "sonar.wav");
                }
            }
            break;

        case MC_SCR_HATCH:
            if (app->hatch_phase == MC_HATCH_IDLE) {
                if (ev->type == MC_EV_KEY_STOP_DOWN) {
                    app->screen = MC_SCR_HOME;
                    push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
                } else if (ev->type == MC_EV_KEY_MARK_DOWN) {
                    app->hatch_world = (app->hatch_world + 1) % 4;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    if (app->hw.vibr_enabled) mc_hw_vibrate_ms(18);
                } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 186 && ev->y <= 230) {
                    /* Tap one of the 4 World Egg Selector pills: 全宇宙 / 森林 / 深海 / 星穹 */
                    int pick_w = (ev->x - 8) / 77;
                    if (pick_w < 0) pick_w = 0;
                    if (pick_w > 3) pick_w = 3;
                    app->hatch_world = pick_w;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    if (app->hw.vibr_enabled) mc_hw_vibrate_ms(18);
                } else if (ev->type == MC_EV_KEY_REC_DOWN || (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 44)) {
                    app->hatch_phase = MC_HATCH_RECORDING;
                    app->hatch_start_ms = now_ms;
                    app->hatch_heard_sound = false;
                    push_act(acts, &na, max_acts, MC_ACT_START_CAPTURE, 0, NULL);
                }
            } else if (app->hatch_phase == MC_HATCH_RECORDING) {
                if (ev->type == MC_EV_KEY_STOP_DOWN) {
                    app->hatch_phase = MC_HATCH_IDLE;
                    push_act(acts, &na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
                } else if (ev->type == MC_EV_KEY_REC_DOWN || (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 44)) {
                    if (app->hatch_heard_sound) {
                        push_act(acts, &na, max_acts, MC_ACT_STOP_CAPTURE, 0, NULL);
                    }
                }
            } else if (app->hatch_phase == MC_HATCH_REVEAL) {
                if (ev->type == MC_EV_KEY_STOP_DOWN) {
                    app->screen = MC_SCR_HOME;
                    push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
                } else if (ev->type == MC_EV_KEY_REC_DOWN) {
                    app->hatch_phase = MC_HATCH_RECORDING;
                    app->hatch_start_ms = now_ms;
                    app->hatch_heard_sound = false;
                    push_act(acts, &na, max_acts, MC_ACT_START_CAPTURE, 0, NULL);
                } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 34 && ev->y < 242) {
                    app->mob_bounce_until_ms = now_ms + 220;
                    if (app->last_entry.cry_wav[0]) {
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_WAV, 0, app->last_entry.cry_wav);
                    } else {
                        char vn[32];
                        mob_voice_name(app->last_hatch.mob_index, vn, sizeof(vn));
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, vn);
                    }
                } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 242) {
                    if (app->hw.wifi_connected) {
                        if (ev->x < 160) {
                            app->hatch_phase = MC_HATCH_RECORDING;
                            app->hatch_start_ms = now_ms;
                            app->hatch_heard_sound = false;
                            push_act(acts, &na, max_acts, MC_ACT_START_CAPTURE, 0, NULL);
                        } else {
                            app->chat_mob_context = app->last_hatch.mob_index;
                            snprintf(app->chat_clue, sizeof(app->chat_clue), "%s", app->last_hatch.zh_clue);
                            app->screen = MC_SCR_AI;
                            app->ai_tap_listening = false;
                            app->ai_auto_chat = true;
                            app->ai_seen_tts_seq = app->ai.tts_done_seq;
                            app->ai_auto_listen_at_ms = now_ms + 2400;
                            push_act(acts, &na, max_acts, MC_ACT_AI_CONNECT, 0, NULL);
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_ai_hint.wav");
                        }
                    } else {
                        if (ev->x < 160) {
                            app->mob_bounce_until_ms = now_ms + 220;
                            if (app->last_entry.cry_wav[0]) {
                                push_act(acts, &na, max_acts, MC_ACT_PLAY_WAV, 0, app->last_entry.cry_wav);
                            }
                        } else {
                            app->hatch_phase = MC_HATCH_RECORDING;
                            app->hatch_start_ms = now_ms;
                            app->hatch_heard_sound = false;
                            push_act(acts, &na, max_acts, MC_ACT_START_CAPTURE, 0, NULL);
                        }
                    }
                }
            }
            break;

        case MC_SCR_DEX: {
            int dex_ids[MC_MOB_COUNT];
            int dex_cnt = dex_build_list(app->dex_world, dex_ids);
            int dex_pgs = dex_pages_for(dex_cnt);
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                app->screen = MC_SCR_HOME;
                push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
            } else if (ev->type == MC_EV_KEY_MARK_DOWN) {
                app->dex_sel++;
                if (app->dex_sel >= 6 || (app->dex_page % dex_pgs) * 6 + app->dex_sel >= dex_cnt) {
                    app->dex_sel = 0;
                    app->dex_page = (app->dex_page + 1) % dex_pgs;
                }
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
            } else if (ev->type == MC_EV_KEY_REC_DOWN) {
                int pos = (app->dex_page % dex_pgs) * 6 + app->dex_sel;
                if (pos >= 0 && pos < dex_cnt) {
                    int mob_i = dex_ids[pos];
                    if (app->col.unlocked_count[mob_i] > 0) {
                        const McCaughtEntry *ce = mc_storage_latest_for_mob(&app->col, mob_i);
                        char vn[32];
                        mob_voice_name(mob_i, vn, sizeof(vn));
                        app->detail_mob = mob_i;
                        app->mimic_recording = false;
                        app->screen = MC_SCR_DEX_DETAIL;
                        if (ce && ce->cry_wav[0]) {
                            push_act2(acts, &na, max_acts, MC_ACT_PLAY_VOICE_AND_WAV, vn, ce->cry_wav);
                        } else {
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, vn);
                        }
                    } else {
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_locked.wav");
                    }
                }
            } else if (ev->type == MC_EV_TOUCH_DOWN) {
                app->touch_down_x = ev->x;
                app->touch_down_y = ev->y;
                app->touch_active = true;
            } else if (ev->type == MC_EV_TOUCH_UP && app->touch_active) {
                app->touch_active = false;
                int dx = ev->x - app->touch_down_x;
                if (dx <= -48) {
                    app->dex_page = (app->dex_page + 1) % dex_pgs;
                    app->dex_sel = 0;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                } else if (dx >= 48) {
                    app->dex_page = (app->dex_page + dex_pgs - 1) % dex_pgs;
                    app->dex_sel = 0;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                } else if (app->touch_down_y >= 28 && app->touch_down_y < 60) {
                    int tab = (app->touch_down_x - 8) / 77;
                    if (tab < 0) tab = 0;
                    if (tab > 3) tab = 3;
                    app->dex_world = tab;
                    app->dex_page = 0;
                    app->dex_sel = 0;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    if (app->hw.vibr_enabled) mc_hw_vibrate_ms(16);
                } else if (app->touch_down_y >= 270) {
                    app->dex_page = (app->touch_down_x < 160)
                        ? ((app->dex_page + dex_pgs - 1) % dex_pgs)
                        : ((app->dex_page + 1) % dex_pgs);
                    app->dex_sel = 0;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                } else if (app->touch_down_y >= 62 && app->touch_down_y < 270) {
                    int c = (app->touch_down_x - 6) / 104;
                    int r = (app->touch_down_y - 62) / 104;
                    if (c >= 0 && c < 3 && r >= 0 && r < 2) {
                        app->dex_sel = r * 3 + c;
                        int pos = (app->dex_page % dex_pgs) * 6 + app->dex_sel;
                        if (pos >= 0 && pos < dex_cnt) {
                            int mob_i = dex_ids[pos];
                            if (app->col.unlocked_count[mob_i] > 0) {
                                const McCaughtEntry *ce = mc_storage_latest_for_mob(&app->col, mob_i);
                                char vn[32];
                                mob_voice_name(mob_i, vn, sizeof(vn));
                                app->detail_mob = mob_i;
                                app->mimic_recording = false;
                                app->screen = MC_SCR_DEX_DETAIL;
                                if (ce && ce->cry_wav[0]) {
                                    push_act2(acts, &na, max_acts, MC_ACT_PLAY_VOICE_AND_WAV, vn, ce->cry_wav);
                                } else {
                                    push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, vn);
                                }
                            } else {
                                push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_locked.wav");
                            }
                        }
                    }
                }
            }
            break;
        }

        case MC_SCR_DEX_DETAIL: {
            const McCaughtEntry *ce = mc_storage_latest_for_mob(&app->col, app->detail_mob);
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                if (app->mimic_recording) {
                    app->mimic_recording = false;
                    push_act(acts, &na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
                } else {
                    app->screen = MC_SCR_DEX;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                }
            } else if (app->mimic_recording) {
                if (ev->type == MC_EV_KEY_REC_DOWN || (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 44)) {
                    if (app->hatch_heard_sound) {
                        push_act(acts, &na, max_acts, MC_ACT_STOP_CAPTURE, 0, NULL);
                    }
                }
            } else if (ev->type == MC_EV_KEY_MARK_DOWN ||
                       (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 242 && ev->x >= 160)) {
                /* Start "学我说话" Monster Mimic Voice Changer! */
                if (ce) {
                    app->mimic_recording = true;
                    app->hatch_heard_sound = false;
                    push_act(acts, &na, max_acts, MC_ACT_START_MIMIC, app->detail_mob, NULL);
                }
            } else if (ev->type == MC_EV_KEY_REC_DOWN ||
                       (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 242 && ev->x < 160)) {
                app->mob_bounce_until_ms = now_ms + 220;
                if (ce && ce->cry_wav[0]) {
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_WAV, 0, ce->cry_wav);
                } else {
                    char vn[32];
                    mob_voice_name(app->detail_mob, vn, sizeof(vn));
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, vn);
                }
            } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 34 && ev->y < 242) {
                app->mob_bounce_until_ms = now_ms + 220;
                if (ce) {
                    char vn[32];
                    mob_voice_name(app->detail_mob, vn, sizeof(vn));
                    if (ce->cry_wav[0]) push_act2(acts, &na, max_acts, MC_ACT_PLAY_VOICE_AND_WAV, vn, ce->cry_wav);
                    else push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, vn);
                } else {
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_locked.wav");
                }
            }
            break;
        }

        case MC_SCR_AI:
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                /* First STOP interrupts active speaking/listening; second STOP exits Home! */
                if (app->ai.state == MC_AI_SPEAKING || app->ai.state == MC_AI_LISTENING ||
                    mc_hw_stream_is_active()) {
                    app->ai_tap_listening = false;
                    app->ai_auto_chat = false;
                    app->ai_auto_listen_at_ms = 0;
                    push_act(acts, &na, max_acts, MC_ACT_AI_ABORT, 0, NULL);
                } else {
                    leave_subscreen_cleanup(app, acts, &na, max_acts);
                    app->screen = MC_SCR_HOME;
                    push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
                }
            } else if (ev->type == MC_EV_KEY_REC_DOWN || (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 44)) {
                if (!app->hw.wifi_connected) {
                    app->screen = MC_SCR_HOME;
                    app->home_sel = 0;
                    app->home_page = 0;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_offline.wav");
                } else if (app->ai.state == MC_AI_LISTENING && app->ai_tap_listening) {
                    app->ai_tap_listening = false;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "ai_end.wav");
                    push_act(acts, &na, max_acts, MC_ACT_AI_STOP, 0, NULL);
                } else {
                    /* Start/interrupt listening immediately + re-enable continuous loop! */
                    app->ai_press_ms = now_ms;
                    app->ai_tap_listening = true;
                    app->ai_auto_chat = true;
                    app->ai_auto_listen_at_ms = 0;
                    app->ai_listen_start_ms = now_ms;
                    push_act(acts, &na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
                    push_act(acts, &na, max_acts, MC_ACT_AI_START, 0, NULL);
                }
            } else if (ev->type == MC_EV_KEY_REC_UP || ev->type == MC_EV_TOUCH_UP) {
                if (app->ai.state == MC_AI_LISTENING && app->ai_press_ms > 0 &&
                    now_ms >= app->ai_press_ms + 550) {
                    app->ai_tap_listening = false;
                    app->ai_press_ms = 0;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "ai_end.wav");
                    push_act(acts, &na, max_acts, MC_ACT_AI_STOP, 0, NULL);
                }
            } else if (ev->type == MC_EV_KEY_MARK_DOWN) {
                app->ai_tap_listening = false;
                app->ai_auto_chat = false;
                push_act(acts, &na, max_acts, MC_ACT_AI_ABORT, 0, NULL);
            }
            break;

        case MC_SCR_FLY:
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                app->screen = MC_SCR_HOME;
                push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
            } else if (ev->type == MC_EV_KEY_MARK_DOWN ||
                       (ev->type == MC_EV_TOUCH_DOWN && ev->x >= 196 && ev->y >= 30 && ev->y <= 78)) {
                app->fly_mode ^= 1;
                reset_fly_game(app, now_ms);
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
            } else if (app->fly_phase != MC_FLY_PLAYING && ev->type == MC_EV_TOUCH_DOWN &&
                       ev->x >= 72 && ev->x < 196 && ev->y >= 30 && ev->y <= 78) {
                /* Cycle flyer skin: Blue Bird (0) -> Rocket Chick (1 @5★) -> Winged Dino (2 @10★) -> Crystal Dragon (3 @15★) */
                int want = (app->col.stats.fly_skin + 1) & 3;
                if (mc_storage_skin_unlocked(&app->col, want)) {
                    app->col.stats.fly_skin = want;
                    mc_storage_save_stats(&app->col);
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "learn_ok.wav");
                } else {
                    int req = (want == 1) ? 5 : (want == 2) ? 10 : 15;
                    int need = req - app->col.stats.learn_stars;
                    if (need < 1) need = 1;
                    snprintf(app->fly_toast, sizeof(app->fly_toast), "%s差%d颗星解锁!",
                             want == 1 ? "火箭鸡" : want == 2 ? "飞翼龙" : "紫晶龙", need);
                    app->fly_toast_until_ms = now_ms + 2200;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                }
            } else if (ev->type == MC_EV_KEY_REC_DOWN || (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 44)) {
                if (app->fly_phase == MC_FLY_OVER) {
                    reset_fly_game(app, now_ms);
                    app->fly_phase = MC_FLY_PLAYING;
                    app->fly_vy = -142.0f;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "fly_flap.wav");
                } else {
                    if (app->fly_phase == MC_FLY_READY) {
                        app->fly_phase = MC_FLY_PLAYING;
                        app->fly_last_step_ms = now_ms;
                    }
                    app->fly_vy = -142.0f;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "fly_flap.wav");
                }
            }
            break;

        case MC_SCR_NOTE:
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                app->screen = MC_SCR_HOME;
                push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
            } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 28 && ev->y < 72 && ev->x < 109) {
                /* Top-left pill: Toggle 自由弹 (0) <-> 掉方块 Rhythm-Drop (1) */
                app->note_mode ^= 1;
                if (app->note_mode == 1) reset_rhythm_game(app, now_ms);
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
            } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 28 && ev->y < 72 && ev->x < 209) {
                /* Top-mid pill: Instrument switcher (melodic 0..2 in Rhythm-Drop, 0..3 in Free-Play) */
                if (app->note_mode == 1) {
                    app->note_inst = (app->note_inst + 1) % 3;
                } else {
                    app->note_inst = (app->note_inst + 1) & 3;
                }
                trigger_note_key(app, 0, now_ms, acts, &na, max_acts);
            } else if (ev->type == MC_EV_KEY_MARK_DOWN ||
                       (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 28 && ev->y < 72 && ev->x >= 209)) {
                /* Top-right pill or MARK key: Cycle song */
                if (app->note_mode == 1) {
                    app->note_song = (app->note_song % (NOTE_SONG_COUNT - 1)) + 1; /* 1..5 */
                    reset_rhythm_game(app, now_ms);
                } else {
                    app->note_song = (app->note_song + 1) % NOTE_SONG_COUNT;
                    app->note_song_step = 0;
                    if (app->note_song > 0 && (app->note_inst & 3) == 3) app->note_inst = 0;
                }
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
            } else if (app->note_mode == 1) {
                /* Rhythm-Drop ("掉方块") Controls */
                if (app->rhy_done) {
                    if (ev->type == MC_EV_KEY_REC_DOWN || (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 72)) {
                        reset_rhythm_game(app, now_ms);
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    }
                } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 72) {
                    int lane = (ev->x - 10) / 75;
                    if (lane < 0) lane = 0;
                    if (lane > 3) lane = 3;
                    hit_rhythm_lane(app, lane, now_ms, acts, &na, max_acts);
                } else if (ev->type == MC_EV_KEY_REC_DOWN) {
                    /* REC auto-hits the lowest note currently approaching the hit line! */
                    int best_lane = 0;
                    float best_y = -1.0f;
                    for (int i = 0; i < MC_RHY_MAX_NOTES; i++) {
                        if (app->rhy_notes[i].active && app->rhy_notes[i].y > best_y) {
                            best_y = app->rhy_notes[i].y;
                            best_lane = app->rhy_notes[i].lane;
                        }
                    }
                    hit_rhythm_lane(app, best_lane, now_ms, acts, &na, max_acts);
                }
            } else if (ev->type == MC_EV_KEY_REC_DOWN) {
                int k = (app->note_song > 0) ? note_target_key(app) : ((app->note_last_key + 1) & 7);
                if (k < 0) k = 0;
                trigger_note_key(app, k, now_ms, acts, &na, max_acts);
            } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 166) {
                int col = (ev->x - 10) / 76;
                int row = (ev->y - 172) / 72;
                if (col < 0) col = 0;
                if (col > 3) col = 3;
                if (row < 0) row = 0;
                if (row > 1) row = 1;
                trigger_note_key(app, row * 4 + col, now_ms, acts, &na, max_acts);
            } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 72 && ev->y < 166) {
                /* Tap the bouncing Note Block itself -> plays next guide note or happy chord note! */
                int k = (app->note_song > 0) ? note_target_key(app) : ((int)(now_ms / 13) & 7);
                trigger_note_key(app, k, now_ms, acts, &na, max_acts);
            }
            break;

        case MC_SCR_WOODFISH:
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                app->screen = MC_SCR_HOME;
                push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
            } else if (ev->type == MC_EV_KEY_MARK_DOWN ||
                       (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 262 && ev->x >= 72 && ev->x <= 248)) {
                app->col.stats.woodfish_style = (app->col.stats.woodfish_style + 1) % 3;
                mc_storage_save_stats(&app->col);
                if (app->col.stats.woodfish_style == 0) push_act(acts, &na, max_acts, MC_ACT_SYNTH_NOTE, 4, "615.00");
                else if (app->col.stats.woodfish_style == 1) push_act(acts, &na, max_acts, MC_ACT_SYNTH_NOTE, 5, "432.00");
                if (app->hw.vibr_enabled) mc_hw_vibrate_ms(28);
            } else if (ev->type == MC_EV_KEY_REC_DOWN ||
                       (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 44)) {
                trigger_woodfish_knock(app, now_ms, acts, &na, max_acts);
            }
            break;

        case MC_SCR_ENGLISH:
        case MC_SCR_MATH:
        case MC_SCR_HANZI:
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                leave_subscreen_cleanup(app, acts, &na, max_acts);
                app->screen = MC_SCR_HOME;
                push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
            } else if (ev->type == MC_EV_KEY_MARK_DOWN ||
                       (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 30 && ev->y < 70 && ev->x >= 190)) {
                /* Top-right pill switches Stage (Eng) or Mode (Math), or next char (Hanzi) */
                if (app->learn.voice_listening) {
                    app->learn.voice_listening = false;
                    push_act(acts, &na, max_acts, MC_ACT_AI_ABORT, 0, NULL);
                }
                if (app->screen == MC_SCR_ENGLISH) {
                    app->col.stats.eng_stage = (app->col.stats.eng_stage + 1) & 3;
                    mc_storage_save_stats(&app->col);
                    app->learn.q_idx = 0;
                } else if (app->screen == MC_SCR_MATH) {
                    app->learn.sub_mode = (app->learn.sub_mode + 1) % mc_learn_math_mode_count();
                } else if (app->screen == MC_SCR_HANZI) {
                    app->learn.sub_mode = (app->learn.sub_mode + 1) % mc_learn_hanzi_mode_count();
                }
                mc_learn_next_question(app, now_ms);
                push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", app->learn.voice_clip);
            } else if (ev->type == MC_EV_KEY_REC_DOWN) {
                /* REC triggers voice-answer listening right away (or replays prompt if offline) */
                if (app->hw.wifi_connected && !app->learn.answered_ok) {
                    app->learn.voice_listening = true;
                    app->learn.voice_arm_at_ms = 0;
                    app->learn.voice_end_ms = now_ms + 3400;
                    app->learn.seen_stt_seq = app->ai.stt_seq;
                    push_act(acts, &na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
                    push_act(acts, &na, max_acts, MC_ACT_AI_START, 1, NULL);
                } else {
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, app->learn.voice_clip);
                }
            } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 214) {
                /* 3 Giant Bottom Buttons: instant grading, immediately cancels mic! */
                int slot = (ev->x < 109) ? 0 : (ev->x < 211) ? 1 : 2;
                grade_learn_choice(app, slot, now_ms, acts, &na, max_acts);
            } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 70 && ev->y < 214) {
                /* Tapping Question Stage replays voice prompt & re-arms voice answer */
                if (app->learn.voice_listening) {
                    app->learn.voice_listening = false;
                    push_act(acts, &na, max_acts, MC_ACT_AI_ABORT, 0, NULL);
                }
                app->learn.voice_arm_at_ms = now_ms + 3000;
                push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, app->learn.voice_clip);
            }
            break;

        case MC_SCR_RADIO:
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                if (app->radio_tab == 1 && app->music.ready && app->music_view > 0) {
                    app->music_view--;
                    if (app->music_view == 1) app->music_tr_page = app->music.track_idx / 4;
                    if (app->music_view == 0) app->music_pl_page = app->music.playlist_idx / 4;
                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                    if (!app->media_playing) push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                } else {
                    leave_subscreen_cleanup(app, acts, &na, max_acts);
                    app->screen = MC_SCR_HOME;
                    push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
                }
            } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 30 && ev->y < 74) {
                int new_tab = (ev->x >= 160) ? 1 : 0;
                if (new_tab != app->radio_tab) {
                    app->radio_tab = new_tab;
                    app->touch_active = false;
                    if (new_tab == 1) {
                        app->music_view = 0;
                        app->music_pl_page = 0;
                        app->music_tr_page = 0;
                    }
                    push_act(acts, &na, max_acts, MC_ACT_MEDIA_STOP, 0, NULL);
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                }
            } else if (app->radio_tab == 0) {
                /* User-Configurable Radio Controls */
                if (app->radio.count <= 0) {
                    if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 238) {
                        app->radio_tab = 1;
                        app->music_view = 0;
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    }
                } else if (ev->type == MC_EV_KEY_MARK_DOWN ||
                    (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 238 && ev->x >= 216)) {
                    app->col.stats.radio_idx = (app->col.stats.radio_idx + 1) % app->radio.count;
                    mc_storage_save_stats(&app->col);
                    push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, 0, app->radio.items[app->col.stats.radio_idx].url);
                } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 238 && ev->x < 104) {
                    app->col.stats.radio_idx = (app->col.stats.radio_idx + app->radio.count - 1) % app->radio.count;
                    mc_storage_save_stats(&app->col);
                    push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, 0, app->radio.items[app->col.stats.radio_idx].url);
                } else if (ev->type == MC_EV_KEY_REC_DOWN ||
                           (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74)) {
                    if (app->media_playing) {
                        push_act(acts, &na, max_acts, MC_ACT_MEDIA_TOGGLE_PAUSE, 0, NULL);
                    } else {
                        int ri = app->col.stats.radio_idx % app->radio.count;
                        push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, 0, app->radio.items[ri].url);
                    }
                }
            } else {
                /* Local Music 3-Level Drill-Down Controls */
                const McMusicStatus *ms = &app->music;
                bool has_now = (app->media_playing || ms->playing_id > 0);
                if (ms->ready && ms->playlist_count > 0) {
                    if (app->music_view == 0) {
                        /* ===== Level 0: 本地歌单 ===== */
                        int pl_pages = (ms->playlist_count + 3) / 4;
                        if (pl_pages < 1) pl_pages = 1;
                        if (app->music_pl_page >= pl_pages) app->music_pl_page = pl_pages - 1;
                        if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74) {
                            app->touch_down_x = ev->x;
                            app->touch_down_y = ev->y;
                            app->touch_active = true;
                        } else if (ev->type == MC_EV_TOUCH_UP && app->touch_active) {
                            app->touch_active = false;
                            int dy = ev->y - app->touch_down_y;
                            int dx = ev->x - app->touch_down_x;
                            int tx = app->touch_down_x, ty = app->touch_down_y;
                            if (dy <= -34 || dx <= -56) {
                                app->music_pl_page = (app->music_pl_page + 1) % pl_pages;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else if (dy >= 34 || dx >= 56) {
                                app->music_pl_page = (app->music_pl_page + pl_pages - 1) % pl_pages;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else if (ty < 109) {
                                if (tx >= 244) {
                                    push_act(acts, &na, max_acts, MC_ACT_MUSIC_RESCAN, 0, NULL);
                                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                                } else if (has_now && tx >= 176 && tx < 244) {
                                    app->music_view = 2;
                                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                                }
                            } else if (ty >= 278) {
                                if (tx < 120) app->music_pl_page = (app->music_pl_page + pl_pages - 1) % pl_pages;
                                else if (tx >= 200) app->music_pl_page = (app->music_pl_page + 1) % pl_pages;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else if (ty >= 109 && ty < 278) {
                                int r = (ty - 110) / 42;
                                if (r < 0) r = 0;
                                if (r > 3) r = 3;
                                int idx = app->music_pl_page * 4 + r;
                                if (idx < ms->playlist_count) {
                                    app->music_view = 1;
                                    app->music_tr_page = 0;
                                    push_act(acts, &na, max_acts, MC_ACT_MUSIC_SELECT_PL, idx, NULL);
                                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                                }
                            }
                        } else if (ev->type == MC_EV_KEY_MARK_DOWN) {
                            app->music_pl_page = (app->music_pl_page + 1) % pl_pages;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if (ev->type == MC_EV_KEY_REC_DOWN) {
                            int idx = app->music_pl_page * 4;
                            if (idx < ms->playlist_count) {
                                app->music_view = 1;
                                app->music_tr_page = 0;
                                push_act(acts, &na, max_acts, MC_ACT_MUSIC_SELECT_PL, idx, NULL);
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                            }
                        }
                    } else if (app->music_view == 1) {
                        /* ===== Level 1: 歌曲列表 ===== */
                        int tr_pages = (ms->track_count > 0) ? ((ms->track_count + 3) / 4) : 1;
                        if (app->music_tr_page >= tr_pages) app->music_tr_page = tr_pages - 1;
                        if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74) {
                            app->touch_down_x = ev->x;
                            app->touch_down_y = ev->y;
                            app->touch_active = true;
                        } else if (ev->type == MC_EV_TOUCH_UP && app->touch_active) {
                            app->touch_active = false;
                            int dy = ev->y - app->touch_down_y;
                            int dx = ev->x - app->touch_down_x;
                            int tx = app->touch_down_x, ty = app->touch_down_y;
                            if ((dy <= -34 || dx <= -56) && tr_pages > 1) {
                                app->music_tr_page = (app->music_tr_page + 1) % tr_pages;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else if ((dy >= 34 || dx >= 56) && tr_pages > 1) {
                                app->music_tr_page = (app->music_tr_page + tr_pages - 1) % tr_pages;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else if (ty < 109) {
                                if (tx < 94) {
                                    app->music_view = 0;
                                    app->music_pl_page = ms->playlist_idx / 4;
                                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                                } else if (has_now && tx >= 246) {
                                    app->music_view = 2;
                                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                                }
                            } else if (ty >= 278 && tr_pages > 1) {
                                if (tx < 120) app->music_tr_page = (app->music_tr_page + tr_pages - 1) % tr_pages;
                                else if (tx >= 200) app->music_tr_page = (app->music_tr_page + 1) % tr_pages;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else if (ty >= 109 && ty < 278 && ms->track_count > 0) {
                                int r = (ty - 110) / 42;
                                if (r < 0) r = 0;
                                if (r > 3) r = 3;
                                int idx = app->music_tr_page * 4 + r;
                                if (idx < ms->track_count) {
                                    app->music_view = 2;
                                    push_act(acts, &na, max_acts, MC_ACT_MUSIC_PLAY, idx, NULL);
                                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(20);
                                }
                            }
                        } else if (ev->type == MC_EV_KEY_MARK_DOWN && tr_pages > 1) {
                            app->music_tr_page = (app->music_tr_page + 1) % tr_pages;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if (ev->type == MC_EV_KEY_REC_DOWN && ms->track_count > 0) {
                            int idx = app->music_tr_page * 4;
                            if (idx < ms->track_count) {
                                app->music_view = 2;
                                push_act(acts, &na, max_acts, MC_ACT_MUSIC_PLAY, idx, NULL);
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(20);
                            }
                        }
                    } else {
                        /* ===== Level 2: 播放器 ===== */
                        if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74 && ev->y < 108) {
                            if (ev->x < 96) {
                                app->music_view = 1;
                                app->music_tr_page = ms->track_idx / 4;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else if (ev->x < 172) {
                                app->music_view = 0;
                                app->music_pl_page = ms->playlist_idx / 4;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else {
                                push_act(acts, &na, max_acts, MC_ACT_MUSIC_PLAY_MODE, 0, NULL);
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                            }
                        } else if (ev->type == MC_EV_KEY_MARK_DOWN ||
                                   (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 238 && ev->x >= 216)) {
                            push_act(acts, &na, max_acts, MC_ACT_MUSIC_STEP, 1, NULL);
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                        } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 238 && ev->x < 104) {
                            push_act(acts, &na, max_acts, MC_ACT_MUSIC_STEP, -1, NULL);
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                        } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 200 && ev->y < 238 &&
                                   ms->playing_dur_sec > 0) {
                            /* Tap progress bar on local audio -> instant seek! */
                            float frac = (float)(ev->x - 24) / 272.0f;
                            if (frac < 0.0f) frac = 0.0f;
                            if (frac > 0.96f) frac = 0.96f;
                            int target_sec = (int)(frac * (float)ms->playing_dur_sec);
                            app->media_pos_sec = target_sec;
                            push_act(acts, &na, max_acts, MC_ACT_MUSIC_SEEK, target_sec, NULL);
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                        } else if (ev->type == MC_EV_KEY_REC_DOWN ||
                                   (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 108)) {
                            if (app->media_playing) {
                                push_act(acts, &na, max_acts, MC_ACT_MEDIA_TOGGLE_PAUSE, 0, NULL);
                            } else if (ms->track_count > 0) {
                                push_act(acts, &na, max_acts, MC_ACT_MUSIC_PLAY, ms->track_idx, NULL);
                            }
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                        }
                    }
                } else {
                    if (ev->type == MC_EV_KEY_REC_DOWN || (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74)) {
                        push_act(acts, &na, max_acts, MC_ACT_MUSIC_RESCAN, 0, NULL);
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    }
                }
            }
            break;

        case MC_SCR_STORY:
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                if (app->story_tab == 1 && app->stories.count > 0 && app->story_view > 0) {
                    if (app->story_view == 3) {
                        app->story_alb_idx = mc_stories_find_album_for_idx(&app->stories, app->story_idx);
                        if (app->story_alb_idx < app->stories.album_count) {
                            app->story_ep_page = (app->story_idx - app->stories.albums[app->story_alb_idx].start_idx) / 4;
                        }
                        app->story_view = 1;
                    } else {
                        app->story_view = 0;
                    }
                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                    if (!app->media_playing) push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                } else {
                    if (app->story_tab == 1 && app->stories.count > 0 && app->media_playing) {
                        int si = app->story_idx % app->stories.count;
                        const McStoryTrack *tr = &app->stories.items[si];
                        mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, app->media_pos_sec, tr->duration_sec);
                    }
                    leave_subscreen_cleanup(app, acts, &na, max_acts);
                    app->screen = MC_SCR_HOME;
                    push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
                }
            } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 30 && ev->y < 74) {
                int new_tab = (ev->x >= 160) ? 1 : 0;
                if (new_tab != app->story_tab) {
                    if (app->story_tab == 1 && app->stories.count > 0 && app->media_playing) {
                        int si = app->story_idx % app->stories.count;
                        const McStoryTrack *tr = &app->stories.items[si];
                        mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, app->media_pos_sec, tr->duration_sec);
                    }
                    app->story_tab = new_tab;
                    app->touch_active = false;
                    app->story_view = 0;
                    push_act(acts, &na, max_acts, MC_ACT_MEDIA_STOP, 0, NULL);
                    push_act(acts, &na, max_acts, MC_ACT_STOP_AUDIO, 0, NULL);
                    if (new_tab == 1) {
                        push_act(acts, &na, max_acts, MC_ACT_STORY_RESCAN, 0, NULL);
                        if (app->stories.count == 0) {
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_story_empty.wav");
                        }
                    } else {
                        char vn[48];
                        snprintf(vn, sizeof(vn), "%s.wav", MC_DET_CASES[app->det_case_idx % MC_DET_CASE_COUNT].voice_intro);
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, vn);
                    }
                }
            } else if (app->story_tab == 0) {
                /* Interactive Detective Cases */
                int ci = app->det_case_idx % MC_DET_CASE_COUNT;
                const McDetectiveCase *dc = &MC_DET_CASES[ci];
                if (ev->type == MC_EV_KEY_MARK_DOWN ||
                    (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74 && ev->y < 126 && ev->x >= 216)) {
                    app->det_case_idx = (ci + 1) % MC_DET_CASE_COUNT;
                    app->det_solved = false;
                    app->det_pick = -1;
                    char vn[48];
                    snprintf(vn, sizeof(vn), "%s.wav", MC_DET_CASES[app->det_case_idx].voice_intro);
                    push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", vn);
                } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 214) {
                    int pick = (ev->x < 109) ? 0 : (ev->x < 211) ? 1 : 2;
                    app->det_pick = pick;
                    if (pick == dc->correct_idx) {
                        if (!app->det_solved) {
                            app->det_solved = true;
                            bool egg = false;
                            int skin = 0;
                            mc_storage_award_star(&app->col, &egg, &skin);
                            mc_ui_spawn_fireworks(app, now_ms);
                            if (app->hw.vibr_enabled) mc_hw_vibrate_ms(160);
                        }
                        char vn[48];
                        snprintf(vn, sizeof(vn), "%s.wav", dc->voice_solved);
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "learn_ok.wav", vn);
                    } else {
                        if (app->hw.vibr_enabled) mc_hw_vibrate_ms(40);
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "learn_wrong.wav", "v_det_miss.wav");
                    }
                } else if (ev->type == MC_EV_KEY_REC_DOWN ||
                           (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74 && ev->y < 214)) {
                    char vn[48];
                    snprintf(vn, sizeof(vn), "%s.wav", app->det_solved ? dc->voice_solved : dc->voice_intro);
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, vn);
                }
            } else {
                /* Local Stories 4-View Kid-Friendly Browser & Player */
                if (app->stories.count <= 0 || !app->stories.items) {
                    if (ev->type == MC_EV_KEY_REC_DOWN || (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74)) {
                        push_act(acts, &na, max_acts, MC_ACT_STORY_RESCAN, 0, NULL);
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    }
                } else if (app->story_view == 0) {
                    /* ===== View 0: 专辑首页 ===== */
                    int pages = (app->stories.album_count > 0) ? ((app->stories.album_count + 3) / 4) : 1;
                    if (app->story_alb_page >= pages) app->story_alb_page = pages - 1;
                    if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74) {
                        app->touch_down_x = ev->x;
                        app->touch_down_y = ev->y;
                        app->touch_active = true;
                    } else if (ev->type == MC_EV_TOUCH_UP && app->touch_active) {
                        app->touch_active = false;
                        int dy = ev->y - app->touch_down_y;
                        int dx = ev->x - app->touch_down_x;
                        int tx = app->touch_down_x, ty = app->touch_down_y;
                        if ((dy <= -34 || dx <= -56) && pages > 1) {
                            app->story_alb_page = (app->story_alb_page + 1) % pages;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if ((dy >= 34 || dx >= 56) && pages > 1) {
                            app->story_alb_page = (app->story_alb_page + pages - 1) % pages;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if (ty < 109) {
                            if (tx >= 196) {
                                /* Open Play History ("最近听") */
                                app->story_hist_page = 0;
                                app->story_view = 2;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else {
                                /* "接着听 >" or "正在播 >" */
                                if (app->media_playing) {
                                    app->story_view = 3;
                                } else {
                                    int si = -1;
                                    int start_s = 0;
                                    if (app->col.story_hist_count > 0) {
                                        si = mc_stories_find_path(&app->stories, app->col.story_hist[0].path);
                                        start_s = app->col.story_hist[0].pos_sec;
                                    }
                                    if (si < 0 && app->col.stats.story_last_path[0]) {
                                        si = mc_stories_find_path(&app->stories, app->col.stats.story_last_path);
                                        start_s = app->col.stats.story_pos_sec;
                                    }
                                    if (si < 0) { si = 0; start_s = 0; }
                                    app->story_idx = si;
                                    app->story_alb_idx = mc_stories_find_album_for_idx(&app->stories, si);
                                    const McStoryTrack *tr = &app->stories.items[si];
                                    mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, start_s, tr->duration_sec);
                                    app->story_view = 3;
                                    push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, start_s, tr->path);
                                }
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                            }
                        } else if (ty >= 278 && pages > 1) {
                            if (tx < 120) app->story_alb_page = (app->story_alb_page + pages - 1) % pages;
                            else if (tx >= 200) app->story_alb_page = (app->story_alb_page + 1) % pages;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if (ty >= 109 && ty < 278) {
                            int r = (ty - 110) / 42;
                            if (r < 0) r = 0;
                            if (r > 3) r = 3;
                            int ai = app->story_alb_page * 4 + r;
                            if (ai < app->stories.album_count) {
                                app->story_alb_idx = ai;
                                app->story_ep_page = 0;
                                /* Auto-land on the episode last listened to inside THIS album! */
                                int ah = mc_storage_find_album_hist(&app->col, app->stories.albums[ai].album);
                                if (ah >= 0) {
                                    int gi = mc_stories_find_path(&app->stories, app->col.story_hist[ah].path);
                                    if (gi >= app->stories.albums[ai].start_idx &&
                                        gi < app->stories.albums[ai].start_idx + app->stories.albums[ai].count) {
                                        app->story_ep_page = (gi - app->stories.albums[ai].start_idx) / 4;
                                    }
                                }
                                app->story_view = 1;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                            }
                        }
                    } else if (ev->type == MC_EV_KEY_MARK_DOWN && pages > 1) {
                        app->story_alb_page = (app->story_alb_page + 1) % pages;
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                    } else if (ev->type == MC_EV_KEY_REC_DOWN) {
                        int ai = app->story_alb_page * 4;
                        if (ai < app->stories.album_count) {
                            app->story_alb_idx = ai;
                            app->story_ep_page = 0;
                            app->story_view = 1;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                        }
                    }
                } else if (app->story_view == 1) {
                    /* ===== View 1: 选集 (with << -20 / +20 >> Fast Jump!) ===== */
                    int ai = app->story_alb_idx;
                    if (ai < 0 || ai >= app->stories.album_count) ai = 0;
                    const McStoryAlbum *a = &app->stories.albums[ai];
                    int pages = (a->count > 0) ? ((a->count + 3) / 4) : 1;
                    if (app->story_ep_page >= pages) app->story_ep_page = pages - 1;
                    if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74) {
                        app->touch_down_x = ev->x;
                        app->touch_down_y = ev->y;
                        app->touch_active = true;
                    } else if (ev->type == MC_EV_TOUCH_UP && app->touch_active) {
                        app->touch_active = false;
                        int dy = ev->y - app->touch_down_y;
                        int dx = ev->x - app->touch_down_x;
                        int tx = app->touch_down_x, ty = app->touch_down_y;
                        if ((dy <= -34 || dx <= -56) && pages > 1) {
                            app->story_ep_page = (app->story_ep_page + 1) % pages;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if ((dy >= 34 || dx >= 56) && pages > 1) {
                            app->story_ep_page = (app->story_ep_page + pages - 1) % pages;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if (ty < 109) {
                            if (tx < 94) {
                                app->story_view = 0;
                                app->story_alb_page = ai / 4;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else if (app->media_playing && tx >= 244) {
                                app->story_view = 3;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            }
                        } else if (ty >= 278 && pages > 1) {
                            if (tx < 64) {
                                app->story_ep_page -= 5;
                                if (app->story_ep_page < 0) app->story_ep_page = 0;
                            } else if (tx < 118) {
                                app->story_ep_page = (app->story_ep_page + pages - 1) % pages;
                            } else if (tx >= 256) {
                                app->story_ep_page += 5;
                                if (app->story_ep_page >= pages) app->story_ep_page = pages - 1;
                            } else if (tx >= 202) {
                                app->story_ep_page = (app->story_ep_page + 1) % pages;
                            }
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if (ty >= 109 && ty < 278) {
                            int r = (ty - 110) / 42;
                            if (r < 0) r = 0;
                            if (r > 3) r = 3;
                            int rel = app->story_ep_page * 4 + r;
                            if (rel < a->count) {
                                int gi = a->start_idx + rel;
                                const McStoryTrack *tr = &app->stories.items[gi];
                                int hidx = mc_storage_find_story_hist(&app->col, tr->path);
                                int start_s = (hidx >= 0) ? app->col.story_hist[hidx].pos_sec : 0;
                                if (tr->duration_sec > 15 && start_s >= tr->duration_sec - 8) start_s = 0;
                                app->story_idx = gi;
                                app->story_view = 3;
                                mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, start_s, tr->duration_sec);
                                push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, start_s, tr->path);
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(20);
                            }
                        }
                    } else if (ev->type == MC_EV_KEY_MARK_DOWN && pages > 1) {
                        app->story_ep_page = (app->story_ep_page + 1) % pages;
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                    } else if (ev->type == MC_EV_KEY_REC_DOWN && a->count > 0) {
                        int gi = a->start_idx + app->story_ep_page * 4;
                        if (gi < app->stories.count) {
                            const McStoryTrack *tr = &app->stories.items[gi];
                            int hidx = mc_storage_find_story_hist(&app->col, tr->path);
                            int start_s = (hidx >= 0) ? app->col.story_hist[hidx].pos_sec : 0;
                            app->story_idx = gi;
                            app->story_view = 3;
                            mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, start_s, tr->duration_sec);
                            push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, start_s, tr->path);
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(20);
                        }
                    }
                } else if (app->story_view == 2) {
                    /* ===== View 2: 最近听 (Play History) ===== */
                    int hcnt = app->col.story_hist_count;
                    int pages = (hcnt > 0) ? ((hcnt + 3) / 4) : 1;
                    if (app->story_hist_page >= pages) app->story_hist_page = pages - 1;
                    if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 74) {
                        app->touch_down_x = ev->x;
                        app->touch_down_y = ev->y;
                        app->touch_active = true;
                    } else if (ev->type == MC_EV_TOUCH_UP && app->touch_active) {
                        app->touch_active = false;
                        int dy = ev->y - app->touch_down_y;
                        int dx = ev->x - app->touch_down_x;
                        int tx = app->touch_down_x, ty = app->touch_down_y;
                        if ((dy <= -34 || dx <= -56) && pages > 1) {
                            app->story_hist_page = (app->story_hist_page + 1) % pages;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if ((dy >= 34 || dx >= 56) && pages > 1) {
                            app->story_hist_page = (app->story_hist_page + pages - 1) % pages;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if (ty < 109) {
                            if (tx < 94) {
                                app->story_view = 0;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            } else if (app->media_playing && tx >= 244) {
                                app->story_view = 3;
                                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                            }
                        } else if (ty >= 278 && pages > 1) {
                            if (tx < 120) app->story_hist_page = (app->story_hist_page + pages - 1) % pages;
                            else if (tx >= 200) app->story_hist_page = (app->story_hist_page + 1) % pages;
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                        } else if (ty >= 109 && ty < 278 && hcnt > 0) {
                            int r = (ty - 110) / 42;
                            if (r < 0) r = 0;
                            if (r > 3) r = 3;
                            int hi = app->story_hist_page * 4 + r;
                            if (hi < hcnt) {
                                const McStoryHistItem *h = &app->col.story_hist[hi];
                                int gi = mc_stories_find_path(&app->stories, h->path);
                                if (gi >= 0) {
                                    const McStoryTrack *tr = &app->stories.items[gi];
                                    int start_s = h->pos_sec;
                                    if (tr->duration_sec > 15 && start_s >= tr->duration_sec - 8) start_s = 0;
                                    app->story_idx = gi;
                                    app->story_alb_idx = mc_stories_find_album_for_idx(&app->stories, gi);
                                    app->story_view = 3;
                                    mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, start_s, tr->duration_sec);
                                    push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, start_s, tr->path);
                                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(20);
                                }
                            }
                        }
                    } else if (ev->type == MC_EV_KEY_MARK_DOWN && pages > 1) {
                        app->story_hist_page = (app->story_hist_page + 1) % pages;
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                    }
                } else {
                    /* ===== View 3: 故事播放器 ===== */
                    if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 73 && ev->y < 109) {
                        if (ev->x < 98) {
                            app->story_alb_idx = mc_stories_find_album_for_idx(&app->stories, app->story_idx);
                            if (app->story_alb_idx < app->stories.album_count) {
                                app->story_ep_page = (app->story_idx - app->stories.albums[app->story_alb_idx].start_idx) / 4;
                            }
                            app->story_view = 1;
                        } else if (ev->x < 202) {
                            app->story_alb_idx = mc_stories_find_album_for_idx(&app->stories, app->story_idx);
                            app->story_alb_page = app->story_alb_idx / 4;
                            app->story_view = 0;
                        } else {
                            app->story_hist_page = 0;
                            app->story_view = 2;
                        }
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                    } else if (ev->type == MC_EV_KEY_MARK_DOWN ||
                               (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 238 && ev->x >= 216)) {
                        app->story_idx = (app->story_idx + 1) % app->stories.count;
                        app->story_alb_idx = mc_stories_find_album_for_idx(&app->stories, app->story_idx);
                        const McStoryTrack *tr = &app->stories.items[app->story_idx];
                        mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, 0, tr->duration_sec);
                        push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, 0, tr->path);
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                    } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 238 && ev->x < 104) {
                        app->story_idx = (app->story_idx + app->stories.count - 1) % app->stories.count;
                        app->story_alb_idx = mc_stories_find_album_for_idx(&app->stories, app->story_idx);
                        const McStoryTrack *tr = &app->stories.items[app->story_idx];
                        mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, 0, tr->duration_sec);
                        push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, 0, tr->path);
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                    } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 168 && ev->y < 204 && ev->x >= 218) {
                        /* One-tap "重听": restart current story cleanly from 00:00! */
                        int si = app->story_idx % app->stories.count;
                        const McStoryTrack *tr = &app->stories.items[si];
                        app->media_pos_sec = 0;
                        mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, 0, tr->duration_sec);
                        push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, 0, tr->path);
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                    } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 204 && ev->y < 238) {
                        /* Tappable Progress Bar: seek directly to tapped timestamp! */
                        int si = app->story_idx % app->stories.count;
                        const McStoryTrack *tr = &app->stories.items[si];
                        int dur = (tr->duration_sec > 0) ? tr->duration_sec : 60;
                        float frac = (float)(ev->x - 24) / 272.0f;
                        if (frac < 0.0f) frac = 0.0f;
                        if (frac > 0.96f) frac = 0.96f;
                        int target_sec = (int)(frac * (float)dur);
                        if (target_sec < 0) target_sec = 0;
                        app->media_pos_sec = target_sec;
                        mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, target_sec, tr->duration_sec);
                        push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, target_sec, tr->path);
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                    } else if (ev->type == MC_EV_KEY_REC_DOWN ||
                               (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 110)) {
                        int si = app->story_idx % app->stories.count;
                        const McStoryTrack *tr = &app->stories.items[si];
                        if (app->media_playing) {
                            mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, app->media_pos_sec, tr->duration_sec);
                            push_act(acts, &na, max_acts, MC_ACT_MEDIA_TOGGLE_PAUSE, 0, NULL);
                        } else {
                            int hidx = mc_storage_find_story_hist(&app->col, tr->path);
                            int start_s = (hidx >= 0) ? app->col.story_hist[hidx].pos_sec :
                                          (strcmp(tr->path, app->col.stats.story_last_path) == 0 ? app->col.stats.story_pos_sec : 0);
                            mc_storage_record_story_hist(&app->col, tr->path, tr->album, tr->title, start_s, tr->duration_sec);
                            push_act(acts, &na, max_acts, MC_ACT_MEDIA_PLAY, start_s, tr->path);
                        }
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
                    }
                }
            }
            break;

        case MC_SCR_SETTINGS:
            if (!app->parent_unlocked && app->mark_held && app->stop_held) {
                if (app->parent_combo_ms == 0) app->parent_combo_ms = now_ms;
                break;
            }
            if (!app->parent_unlocked && ev->type == MC_EV_TOUCH_DOWN && ev->y < 34 && ev->x >= 230) {
                /* Hidden 3s long-press on top-right battery icon unlocks Factory Rollback on touch hardware */
                app->settings_batt_held = true;
                app->parent_combo_ms = now_ms;
                break;
            }
            if (ev->type == MC_EV_TOUCH_UP && app->settings_batt_held) {
                app->settings_batt_held = false;
                app->parent_combo_ms = 0;
                break;
            }
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                if (!app->mark_held) {
                    app->screen = MC_SCR_HOME;
                    app->parent_unlocked = false;
                    app->factory_holding = false;
                    push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_home.wav");
                }
            } else if (ev->type == MC_EV_KEY_MARK_DOWN) {
                if (!app->stop_held && !app->parent_unlocked) {
                    app->settings_sel = (app->settings_sel + 1) % 6;
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                }
            } else if (app->parent_unlocked) {
                if ((ev->type == MC_EV_TOUCH_DOWN && ev->y >= 220) || ev->type == MC_EV_KEY_REC_DOWN) {
                    app->factory_holding = true;
                    app->factory_hold_ms = now_ms;
                } else if (ev->type == MC_EV_TOUCH_UP || ev->type == MC_EV_KEY_REC_UP) {
                    app->factory_holding = false;
                    app->factory_hold_ms = 0;
                } else if (ev->type == MC_EV_TOUCH_DOWN && ev->y < 220) {
                    app->parent_unlocked = false;
                    app->factory_holding = false;
                }
            } else if (ev->type == MC_EV_KEY_REC_DOWN || ev->type == MC_EV_TOUCH_DOWN) {
                if (ev->type == MC_EV_TOUCH_DOWN) {
                    if (ev->y < 30 || ev->y >= 306) break;
                    int idx = (ev->y - 30) / 46;
                    if (idx < 0 || idx > 5) break;
                    app->settings_sel = idx;
                }
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                if (app->settings_sel == 0) {
                    int bl = app->col.stats.brightness_level;
                    if (bl < 0 || bl >= MC_BRIGHT_LEVELS) bl = 2;
                    int nl = bl;
                    if (ev->type == MC_EV_TOUCH_DOWN && ev->x >= 130 && ev->x < 176) {
                        nl = (bl > 0) ? (bl - 1) : 0;
                    } else if (ev->type == MC_EV_TOUCH_DOWN && ev->x >= 260) {
                        nl = (bl < MC_BRIGHT_LEVELS - 1) ? (bl + 1) : (MC_BRIGHT_LEVELS - 1);
                    } else {
                        nl = (bl + 1) % MC_BRIGHT_LEVELS;
                    }
                    apply_brightness_level(app, nl, now_ms, false);
                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                } else if (app->settings_sel == 1) {
                    app->col.stats.key_sound = app->col.stats.key_sound ? 0 : 1;
                    mc_storage_save_stats(&app->col);
                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                } else if (app->settings_sel == 2) {
                    /* Dual row: left half = LED, right half = Vibration */
                    if (ev->type == MC_EV_TOUCH_DOWN && ev->x >= 158) {
                        app->hw.vibr_enabled = !app->hw.vibr_enabled;
                    } else {
                        app->hw.led_enabled = !app->hw.led_enabled;
                        if (!app->hw.led_enabled) mc_hw_led_set(false, 0, 0);
                    }
                } else if (app->settings_sel == 3) {
                    int nv = (app->hw.volume_pct < 30) ? 50 : (app->hw.volume_pct < 65) ? 80 : 20;
                    app->col.stats.volume_pct = nv;
                    mc_storage_save_stats(&app->col);
                    push_act(acts, &na, max_acts, MC_ACT_SET_VOLUME, nv, NULL);
                } else if (app->settings_sel == 4) {
                    /* Dual row: left half = Wi-Fi, right half = Bluetooth Speaker */
                    if (ev->type == MC_EV_TOUCH_DOWN && ev->x >= 160) {
                        app->screen = MC_SCR_BT;
                        app->bt_dev_page = 0;
                    } else {
                        app->screen = MC_SCR_WIFI;
                        app->wifi_return_scr = MC_SCR_SETTINGS;
                        app->wifi_view = 0;
                        app->wifi_sel = 0;
                        app->wifi_factory_exit_ms = 0;
                        push_act(acts, &na, max_acts, MC_ACT_WIFI_REFRESH, 0, NULL);
                    }
                } else if (app->settings_sel == 5) {
                    /* Cloud Sync Row: left half = Manual Backup, right half = Restore from Cloud */
                    if (ev->type == MC_EV_TOUCH_DOWN && ev->x >= 186) {
                        push_act(acts, &na, max_acts, MC_ACT_CLOUD_RESTORE, 0, NULL);
                    } else {
                        push_act(acts, &na, max_acts, MC_ACT_CLOUD_BACKUP, 1, NULL);
                    }
                }
            }
            break;

        case MC_SCR_ISLAND: {
            McIslandEvents iev;
            memset(&iev, 0, sizeof(iev));
            if (ev->type == MC_EV_TOUCH_DOWN) {
                mc_island_handle_tap(&app->island, ev->x, ev->y, now_ms, &iev);
                consume_island_events(app, &iev, now_ms, acts, &na, max_acts);
            } else if (ev->type == MC_EV_KEY_REC_DOWN) {
                mc_island_handle_key(&app->island, MC_ISL_KEY_REC, now_ms, &iev);
                consume_island_events(app, &iev, now_ms, acts, &na, max_acts);
            } else if (ev->type == MC_EV_KEY_MARK_DOWN) {
                mc_island_handle_key(&app->island, MC_ISL_KEY_MARK, now_ms, &iev);
                consume_island_events(app, &iev, now_ms, acts, &na, max_acts);
            } else if (ev->type == MC_EV_KEY_STOP_DOWN) {
                mc_island_handle_key(&app->island, MC_ISL_KEY_STOP, now_ms, &iev);
                consume_island_events(app, &iev, now_ms, acts, &na, max_acts);
            }
            break;
        }

        case MC_SCR_BT:
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                app->screen = MC_SCR_SETTINGS;
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
            } else if (ev->type == MC_EV_TOUCH_DOWN) {
                int pages = (app->bt_dev_count > 0) ? ((app->bt_dev_count + 2) / 3) : 1;
                if (ev->y >= 32 && ev->y < 96 && ev->x >= 200) {
                    push_act(acts, &na, max_acts, MC_ACT_BT_TOGGLE, app->bt_enabled ? 0 : 1, NULL);
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                } else if (app->bt_enabled && ev->y >= 260) {
                    if (pages > 1 && ev->x < 76) {
                        app->bt_dev_page = (app->bt_dev_page + pages - 1) % pages;
                    } else if (pages > 1 && ev->x >= 244) {
                        app->bt_dev_page = (app->bt_dev_page + 1) % pages;
                    } else {
                        push_act(acts, &na, max_acts, MC_ACT_BT_SCAN, 0, NULL);
                    }
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                } else if (app->bt_enabled && ev->y >= 98 && ev->y < 256 && app->bt_dev_count > 0) {
                    int r = (ev->y - 100) / 52;
                    if (r >= 0 && r < 3) {
                        int idx = app->bt_dev_page * 3 + r;
                        if (idx >= 0 && idx < app->bt_dev_count) {
                            if (app->bt_devs[idx].connected) {
                                push_act(acts, &na, max_acts, MC_ACT_BT_DISCONNECT, 0, NULL);
                            } else {
                                push_act(acts, &na, max_acts, MC_ACT_BT_CONNECT, 0, app->bt_devs[idx].mac);
                            }
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                        }
                    }
                }
            } else if (ev->type == MC_EV_KEY_REC_DOWN && app->bt_enabled) {
                push_act(acts, &na, max_acts, MC_ACT_BT_SCAN, 0, NULL);
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
            }
            break;

        case MC_SCR_WIFI:
            if (ev->type == MC_EV_KEY_STOP_DOWN) {
                app->wifi_factory_exit_ms = 0;
                if (app->wifi_view > 0) {
                    app->wifi_view--;
                    mc_hw_wifi_clear_op_status();
                } else {
                    app->screen = (app->wifi_return_scr == MC_SCR_HOME) ? MC_SCR_HOME : MC_SCR_SETTINGS;
                }
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
            } else if (app->wifi_view == 1) {
                /* ===== SubView 1: 附近 Wi-Fi 扫描列表 ===== */
                int pages = (app->wifi_scan_count > 0) ? ((app->wifi_scan_count + 3) / 4) : 1;
                if (app->wifi_scan_page >= pages) app->wifi_scan_page = pages - 1;
                if (ev->type == MC_EV_TOUCH_DOWN && ev->y >= 32) {
                    app->touch_down_x = ev->x;
                    app->touch_down_y = ev->y;
                    app->touch_active = true;
                } else if (ev->type == MC_EV_TOUCH_UP && app->touch_active) {
                    app->touch_active = false;
                    int dy = ev->y - app->touch_down_y;
                    int dx = ev->x - app->touch_down_x;
                    int tx = app->touch_down_x, ty = app->touch_down_y;
                    if ((dy <= -34 || dx <= -56) && pages > 1) {
                        app->wifi_scan_page = (app->wifi_scan_page + 1) % pages;
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                    } else if ((dy >= 34 || dx >= 56) && pages > 1) {
                        app->wifi_scan_page = (app->wifi_scan_page + pages - 1) % pages;
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                    } else if (ty < 70) {
                        if (tx < 94) {
                            app->wifi_view = 0;
                            mc_hw_wifi_clear_op_status();
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                        } else if (tx >= 230) {
                            app->wifi_scan_page = 0;
                            push_act(acts, &na, max_acts, MC_ACT_WIFI_SCAN, 0, NULL);
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                        }
                    } else if (ty >= 274 && pages > 1) {
                        if (tx < 120) app->wifi_scan_page = (app->wifi_scan_page + pages - 1) % pages;
                        else if (tx >= 200) app->wifi_scan_page = (app->wifi_scan_page + 1) % pages;
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                    } else if (ty >= 72 && ty < 274 &&
                               app->wifi_op_state != MC_WOP_SCANNING &&
                               app->wifi_op_state != MC_WOP_CONNECTING &&
                               app->wifi_scan_count > 0) {
                        int r = (ty - 73) / 50;
                        if (r >= 0 && r < 4) {
                            int idx = app->wifi_scan_page * 4 + r;
                            if (idx < app->wifi_scan_count) {
                                const McWifiScanItem *it = &app->wifi_scans[idx];
                                snprintf(app->wifi_target_ssid, sizeof(app->wifi_target_ssid), "%s", it->ssid);
                                app->wifi_pass[0] = '\0';
                                mc_hw_wifi_clear_op_status();
                                if (it->saved_net_id >= 0) {
                                    app->wifi_view = 0;
                                    push_act(acts, &na, max_acts, MC_ACT_WIFI_SELECT, it->saved_net_id, NULL);
                                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "learn_ok.wav");
                                } else if (!it->secured) {
                                    push_act2(acts, &na, max_acts, MC_ACT_WIFI_CONNECT_NEW, it->ssid, "");
                                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                                } else {
                                    app->wifi_kb_mode = 0; /* Start with giant 123 numpad! */
                                    app->wifi_view = 2;
                                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                                }
                            }
                        }
                    }
                } else if (ev->type == MC_EV_KEY_MARK_DOWN && pages > 1) {
                    app->wifi_scan_page = (app->wifi_scan_page + 1) % pages;
                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                }
            } else if (app->wifi_view == 2) {
                /* ===== SubView 2: 四模式大按键密码键盘 ===== */
                if (ev->type == MC_EV_TOUCH_DOWN && app->wifi_op_state != MC_WOP_CONNECTING) {
                    if (app->wifi_op_state == MC_WOP_FAIL) mc_hw_wifi_clear_op_status();
                    if (ev->y >= 30 && ev->y < 74 && ev->x >= 242) {
                        /* Backspace */
                        size_t len = strlen(app->wifi_pass);
                        if (len > 0) app->wifi_pass[len - 1] = '\0';
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(14);
                    } else if (ev->y >= 268) {
                        if (ev->x < 66) {
                            app->wifi_kb_mode = 0;
                        } else if (ev->x < 128) {
                            app->wifi_kb_mode = (app->wifi_kb_mode == 1) ? 2 : 1;
                        } else if (ev->x < 186) {
                            app->wifi_kb_mode = 3;
                        } else {
                            /* Connect! */
                            push_act2(acts, &na, max_acts, MC_ACT_WIFI_CONNECT_NEW,
                                      app->wifi_target_ssid, app->wifi_pass);
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                        }
                        if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                    } else if (ev->y >= 74 && ev->y < 268) {
                        char typed = '\0';
                        if (app->wifi_kb_mode == 0) {
                            int r = (ev->y - 76) / 47;
                            int c = (ev->x - 8) / 103;
                            if (r >= 0 && r < 4 && c >= 0 && c < 3) typed = WIFI_KB_NUM[r][c];
                        } else if (app->wifi_kb_mode == 1 || app->wifi_kb_mode == 2) {
                            const char **rows = (app->wifi_kb_mode == 2) ? WIFI_KB_UPPER : WIFI_KB_LOWER;
                            const int x0s[3] = { 5, 7, 10 };
                            const int ps[3]  = { 31, 34, 43 };
                            int r = (ev->y - 78) / 62;
                            if (r >= 0 && r < 3) {
                                int len = (int)strlen(rows[r]);
                                int c = (ev->x - x0s[r]) / ps[r];
                                if (c < 0) c = 0;
                                if (c >= len) c = len - 1;
                                typed = rows[r][c];
                            }
                        } else {
                            int r = (ev->y - 78) / 62;
                            int c = (ev->x - 5) / 39;
                            if (r >= 0 && r < 3 && c >= 0 && c < 8) typed = WIFI_KB_SYM[r][c];
                        }
                        if (typed) {
                            size_t len = strlen(app->wifi_pass);
                            if (len + 1 < sizeof(app->wifi_pass)) {
                                app->wifi_pass[len] = typed;
                                app->wifi_pass[len + 1] = '\0';
                            }
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(14);
                        }
                    }
                }
            } else {
                /* ===== SubView 0: 网络设置主页 ===== */
                if (ev->type == MC_EV_KEY_MARK_DOWN) {
                    if (app->wifi_net_count > 0) {
                        app->wifi_sel = (app->wifi_sel + 1) % (app->wifi_net_count > 2 ? 2 : app->wifi_net_count);
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    }
                } else if (ev->type == MC_EV_KEY_REC_DOWN) {
                    if (app->wifi_net_count > 0 && app->wifi_sel < app->wifi_net_count) {
                        push_act(acts, &na, max_acts, MC_ACT_WIFI_SELECT, app->wifi_nets[app->wifi_sel].net_id, NULL);
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "learn_ok.wav");
                    } else {
                        app->wifi_view = 1;
                        app->wifi_scan_page = 0;
                        push_act(acts, &na, max_acts, MC_ACT_WIFI_SCAN, 0, NULL);
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    }
                } else if (ev->type == MC_EV_TOUCH_DOWN) {
                    if (ev->y >= 238 && ev->x >= 196) {
                        /* Direct touch entry to Parent Settings (Brightness / Key Sound / BT / Cloud!) */
                        app->screen = MC_SCR_SETTINGS;
                        app->parent_unlocked = false;
                        app->factory_holding = false;
                        app->settings_batt_held = false;
                        app->parent_combo_ms = 0;
                        push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_mode_settings.wav");
                    } else if (ev->y >= 238) {
                        /* In-app Wi-Fi scan & password entry (zero factory reboot!) */
                        app->wifi_view = 1;
                        app->wifi_scan_page = 0;
                        push_act(acts, &na, max_acts, MC_ACT_WIFI_SCAN, 0, NULL);
                        push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                    } else if (ev->y >= 104 && ev->y < 230 && app->wifi_net_count > 0) {
                        int row = (ev->y - 104) / 62;
                        if (row >= 0 && row < app->wifi_net_count && row < 2) {
                            app->wifi_sel = row;
                            push_act(acts, &na, max_acts, MC_ACT_WIFI_SELECT, app->wifi_nets[row].net_id, NULL);
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "learn_ok.wav");
                        }
                    } else if (ev->y >= 34 && ev->y < 104) {
                        if (ev->x >= 200) {
                            /* One-tap Wi-Fi On/Off switch right on top card! */
                            push_act(acts, &na, max_acts, MC_ACT_WIFI_TOGGLE, app->hw.wifi_connected ? 0 : 1, NULL);
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                            if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(20);
                        } else {
                            push_act(acts, &na, max_acts, MC_ACT_WIFI_REFRESH, 0, NULL);
                            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "click.wav");
                        }
                    }
                }
            }
            break;
    }
    return na;
}

int mc_ui_handle_event(McAppState *app, const McEvent *ev, uint64_t now_ms, McUiAction *acts, int max_acts) {
    int na = mc_ui_handle_event_impl(app, ev, now_ms, acts, max_acts);
    return filter_key_sound_actions(app, acts, na);
}

int mc_ui_tick_timers(McAppState *app, uint64_t now_ms, McUiAction *acts, int max_acts) {
    int na = 0;

    /* 1. Home & Settings Parent Entry / Unlock Timers (touch-first + key-combo fallback) */
    if (app->screen == MC_SCR_HOME && app->home_combo_ms > 0) {
        bool ready = (app->home_logo_held && now_ms >= app->home_combo_ms + 1500) ||
                     (app->mark_held && app->stop_held && now_ms >= app->home_combo_ms + 3000);
        if (ready) {
            app->screen = MC_SCR_SETTINGS;
            app->parent_unlocked = false;
            app->factory_holding = false;
            app->home_logo_held = false;
            app->settings_batt_held = false;
            app->home_combo_ms = 0;
            app->parent_combo_ms = 0;
            push_act2(acts, &na, max_acts, MC_ACT_PLAY_SFX_AND_VOICE, "click.wav", "v_mode_settings.wav");
        }
    }
    if (app->screen == MC_SCR_SETTINGS) {
        if (!app->parent_unlocked && (app->settings_batt_held || (app->mark_held && app->stop_held)) &&
            app->parent_combo_ms > 0 && now_ms >= app->parent_combo_ms + 3000) {
            app->parent_unlocked = true;
            app->factory_holding = false;
            app->settings_batt_held = false;
            app->parent_combo_ms = 0;
            push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_parent_gate.wav");
        }
        if (app->parent_unlocked && app->factory_holding &&
            app->factory_hold_ms > 0 && now_ms >= app->factory_hold_ms + 3000) {
            app->factory_holding = false;
            push_act(acts, &na, max_acts, MC_ACT_RESTORE_FACTORY, 0, NULL);
        }
    }

    /* 1b. One-shot official Wi-Fi setup timer & AI Buddy THINKING 8.5s hang watchdog */
    if (app->screen == MC_SCR_WIFI && app->wifi_factory_exit_ms > 0 && now_ms >= app->wifi_factory_exit_ms) {
        app->wifi_factory_exit_ms = 0;
        push_act(acts, &na, max_acts, MC_ACT_WIFI_FACTORY_ONCE, 0, NULL);
    }
    if (app->screen == MC_SCR_AI && app->ai.state == MC_AI_THINKING) {
        if (app->ai_think_start_ms == 0) app->ai_think_start_ms = now_ms;
        else if (now_ms >= app->ai_think_start_ms + 8500) {
            /* Watchdog guarantees AI Buddy can NEVER freeze on "想一想"! */
            app->ai_think_start_ms = 0;
            app->ai_tap_listening = false;
            push_act(acts, &na, max_acts, MC_ACT_AI_ABORT, 0, NULL);
            push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, "v_too_quiet.wav");
        }
    } else {
        app->ai_think_start_ms = 0;
    }

    /* 2. Expire finished particles */
    for (int i = 0; i < MC_MAX_PARTICLES; i++) {
        if (app->particles[i].active && now_ms >= app->particles[i].born_ms + app->particles[i].life_ms) {
            app->particles[i].active = false;
        }
    }

    /* 2b. Virtual Pet gentle clock-guarded tick & 2D Island Camping world tick */
    {
        McPetActionResult pres;
        memset(&pres, 0, sizeof(pres));
        if (mc_pet_tick(&app->pet, (int64_t)time(NULL), now_ms, &pres)) {
            if (app->screen == MC_SCR_HOME && app->home_page == 0 && pres.voice_id && pres.voice_id[0]) {
                char vwav[64];
                snprintf(vwav, sizeof(vwav), "%.56s.wav", pres.voice_id);
                push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, vwav);
            }
        }
        if (app->pet.dirty && (app->pet.last_save_ms == 0 || now_ms >= app->pet.last_save_ms + 30000u)) {
            mc_pet_save(&app->pet);
            app->pet.last_save_ms = now_ms;
            app->cloud_dirty = true;
        }
    }
    if (app->screen == MC_SCR_ISLAND) {
        McIslandEvents iev;
        memset(&iev, 0, sizeof(iev));
        mc_island_tick(&app->island, now_ms, &iev);
        consume_island_events(app, &iev, now_ms, acts, &na, max_acts);
    }

    /* 3. Flappy ("飞起来") Tap+Shout Flap (mode 0) & Voice-Fly Levitation (mode 1)
     *    Self-audio AEC fix: Voice-triggered flaps use crisp haptic tap instead of loud fly_flap.wav,
     *    eliminating the speaker-to-mic infinite bounce loop at ALL volume levels! */
    if (app->screen == MC_SCR_FLY) {
        if (app->fly_phase == MC_FLY_READY) {
            float launch_thr = app->fly_mode ? 0.20f : 0.30f;
            if (app->fly_mic_level > launch_thr) {
                app->fly_phase = MC_FLY_PLAYING;
                app->fly_last_step_ms = now_ms;
                app->fly_vy = app->fly_mode ? -105.0f : -142.0f;
                app->fly_shout_cd_ms = now_ms + 260;
                if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(18);
            }
        }
        if (app->fly_phase == MC_FLY_PLAYING) {
            float dt = (app->fly_last_step_ms > 0 && now_ms > app->fly_last_step_ms && now_ms - app->fly_last_step_ms < 200)
                       ? (float)(now_ms - app->fly_last_step_ms) / 1000.0f : 0.033f;
            app->fly_last_step_ms = now_ms;

            if (app->fly_mode == 1) {
                /* Responsive continuous Voice-Fly: speaking/shouting smoothly lifts flyer upward! */
                float lift = app->fly_mic_level * 620.0f;
                app->fly_vy += (225.0f - lift) * dt;
                if (app->fly_vy < -160.0f) app->fly_vy = -160.0f;
                if (app->fly_vy > 140.0f) app->fly_vy = 140.0f;
            } else {
                /* Default "点+喊" mode: tapping plays fly_flap.wav, shouting flaps cleanly with haptic! */
                if (app->fly_mic_level > 0.30f && now_ms >= app->fly_shout_cd_ms) {
                    app->fly_vy = -142.0f;
                    app->fly_shout_cd_ms = now_ms + 230;
                    if (app->hw.vibr_enabled) mc_hw_vibrate_tap_ms(16);
                }
                app->fly_vy += 290.0f * dt;
                if (app->fly_vy > 175.0f) app->fly_vy = 175.0f;
            }
            app->fly_y += app->fly_vy * dt;
            if (app->fly_y < 30.0f) { app->fly_y = 30.0f; app->fly_vy = 0.0f; }

            bool hit = (app->fly_y >= 252.0f);
            float max_x = 0.0f;
            float max_x_gap = 152.0f;
            for (int i = 0; i < 3; i++) {
                if (app->fly_pipes[i].x > max_x) {
                    max_x = app->fly_pipes[i].x;
                    max_x_gap = app->fly_pipes[i].gap_y;
                }
            }
            float speed = 58.0f + fminf(24.0f, (float)app->fly_score * 1.5f);
            for (int i = 0; i < 3; i++) {
                app->fly_pipes[i].x -= speed * dt;
                if (!app->fly_pipes[i].scored && app->fly_pipes[i].x + 34.0f < 58.0f) {
                    app->fly_pipes[i].scored = true;
                    app->fly_score++;
                    mc_storage_update_fly_best(&app->col, app->fly_score);
                    push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "fly_score.wav");
                }
                if (app->fly_pipes[i].x < -40.0f) {
                    app->fly_pipes[i].x = max_x + 178.0f;
                    max_x = app->fly_pipes[i].x;
                    /* Smooth delta within +-42px of previous gap so zero impossible leaps! */
                    int delta = (int)(((now_ms * 17u + (uint64_t)i * 53u) % 85u)) - 42;
                    float ng = max_x_gap + (float)delta;
                    if (ng < 108.0f) ng = 108.0f;
                    if (ng > 204.0f) ng = 204.0f;
                    app->fly_pipes[i].gap_y = ng;
                    max_x_gap = ng;
                    app->fly_pipes[i].scored = false;
                }
                /* Forgiving kid hitbox (inner 28x28 box on 48x48 flyer vs generous 134px gap) */
                if (app->fly_pipes[i].x < 96.0f && app->fly_pipes[i].x + 34.0f > 68.0f) {
                    if (app->fly_y + 10.0f < app->fly_pipes[i].gap_y - 67.0f ||
                        app->fly_y + 38.0f > app->fly_pipes[i].gap_y + 67.0f) {
                        hit = true;
                    }
                }
            }
            if (hit) {
                app->fly_phase = MC_FLY_OVER;
                mc_storage_update_fly_best(&app->col, app->fly_score);
                app->flash_color = C_RED;
                app->flash_until_ms = now_ms + 220;
                if (app->hw.vibr_enabled) mc_hw_vibrate_ms(120);
                push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "fly_hit.wav");
            }
        }
    }

    /* 3b. Rhythm-Drop ("掉方块" 劲乐团/钢琴块) falling note physics & melody spawner */
    if (app->screen == MC_SCR_NOTE && app->note_mode == 1 && !app->rhy_done) {
        float dt = (app->rhy_last_step_ms > 0 && now_ms > app->rhy_last_step_ms && now_ms - app->rhy_last_step_ms < 200)
                   ? (float)(now_ms - app->rhy_last_step_ms) / 1000.0f : 0.030f;
        app->rhy_last_step_ms = now_ms;

        bool any_active = false;
        for (int i = 0; i < MC_RHY_MAX_NOTES; i++) {
            if (!app->rhy_notes[i].active) continue;
            app->rhy_notes[i].y += 92.0f * dt;
            if (app->rhy_notes[i].y > 286.0f) {
                app->rhy_notes[i].active = false;
                app->rhy_combo = 0;
            } else {
                any_active = true;
            }
        }

        const int *mel = note_song_melody(app->note_song);
        if (mel && app->rhy_spawn_idx < app->rhy_total && now_ms >= app->rhy_next_spawn_ms) {
            for (int i = 0; i < MC_RHY_MAX_NOTES; i++) {
                if (!app->rhy_notes[i].active) {
                    int nk = mel[app->rhy_spawn_idx++] & 7;
                    app->rhy_notes[i].active = true;
                    app->rhy_notes[i].note_key = nk;
                    app->rhy_notes[i].lane = nk / 2;
                    app->rhy_notes[i].y = 74.0f;
                    any_active = true;
                    break;
                }
            }
            app->rhy_next_spawn_ms = now_ms + ((app->note_song == 4) ? 560u : 640u);
        } else if (!any_active && app->rhy_spawn_idx >= app->rhy_total && app->rhy_total > 0) {
            app->rhy_done = true;
            mc_ui_spawn_fireworks(app, now_ms);
            push_act(acts, &na, max_acts, MC_ACT_PLAY_SFX, 0, "rare.wav");
            if (app->hw.vibr_enabled) mc_hw_vibrate_ms(140);
        }
    }

    /* 4. Play-to-Learn Auto-Advance & Optional Online Voice Answer Fallback */
    if (is_learn_screen(app->screen)) {
        if (app->learn.answered_ok && app->learn.next_q_at_ms > 0 && now_ms >= app->learn.next_q_at_ms) {
            app->learn.next_q_at_ms = 0;
            mc_learn_next_question(app, now_ms);
            push_act(acts, &na, max_acts, MC_ACT_PLAY_VOICE, 0, app->learn.voice_clip);
        } else if (!app->learn.answered_ok && app->learn.voice_arm_at_ms > 0) {
            if (mc_hw_is_playing()) {
                app->learn.voice_arm_at_ms = now_ms + 280;
            } else if (now_ms >= app->learn.voice_arm_at_ms) {
                app->learn.voice_arm_at_ms = 0;
                if (app->hw.wifi_connected && mc_ai_is_connected()) {
                    app->learn.voice_listening = true;
                    app->learn.voice_end_ms = now_ms + 3200;
                    app->learn.seen_stt_seq = app->ai.stt_seq;
                    push_act(acts, &na, max_acts, MC_ACT_AI_START, 1, NULL);
                }
            }
        } else if (app->learn.voice_listening && app->learn.voice_end_ms > 0 && now_ms >= app->learn.voice_end_ms) {
            /* Gentle timeout: NEVER counts wrong, NEVER resets streak -> nudge kid to tap! */
            app->learn.voice_listening = false;
            app->learn.voice_end_ms = 0;
            snprintf(app->learn.hint_toast, sizeof(app->learn.hint_toast), "点一下也行!");
            app->learn.toast_until_ms = now_ms + 2000;
            push_act(acts, &na, max_acts, MC_ACT_AI_STOP, 0, NULL);
        }
    }

    return filter_key_sound_actions(app, acts, na);
}

void mc_ui_update(McAppState *app, uint64_t now_ms) {
    app->anim_tick++;
    if (!app->hw.led_enabled) {
        mc_hw_led_set(false, 0, 0);
        return;
    }

    /* Woodfish gives brief warm-white micro flash even during blind screen-off tapping */
    if (app->screen == MC_SCR_WOODFISH && now_ms < app->wf_bounce_until_ms) {
        mc_hw_led_set(true, 6, 150);
        return;
    }

    if (!app->hw.screen_on) {
        mc_hw_led_set(false, 0, 0);
        return;
    }

    /* Fireworks rainbow flash! */
    if (now_ms < app->fireworks_until_ms) {
        int col = (int)((now_ms / 110) % 6) + 1;
        mc_hw_led_set(true, col, 240);
        return;
    }

    int breathe = 60 + (int)(55.0f * (0.5f + 0.5f * sinf((float)now_ms * 0.004f)));
    if (app->screen == MC_SCR_RADAR) {
        if (app->radar_submode == 1) {
            int col = (app->stealth_phase == MC_ST_WIN) ? 3 :
                      (app->stealth_phase == MC_ST_LOSE || app->radar.stealth_state == 2) ? 1 :
                      (app->radar.stealth_state == 1) ? 3 : 2;
            int pwm = (app->stealth_phase != MC_ST_PLAYING || app->radar.stealth_state == 2) ? 240 : breathe;
            mc_hw_led_set(true, col, pwm);
        } else {
            int pwm = app->radar.confidence > 0.2f ? 220 : breathe;
            mc_hw_led_set(true, 4, pwm);
        }
    } else if (app->screen == MC_SCR_HATCH) {
        if (app->hatch_phase == MC_HATCH_RECORDING) {
            mc_hw_led_set(true, app->hatch_heard_sound ? 5 : 4, 200);
        } else if (app->hatch_phase == MC_HATCH_ANIM) {
            int m = app->last_hatch.mob_index;
            mc_hw_led_set(true, (m >= 0 && m < MC_MOB_COUNT) ? MC_MOBS[m].led_color : 4, 230);
        } else if (app->hatch_phase == MC_HATCH_REVEAL) {
            int m = app->last_hatch.mob_index;
            int c = (m >= 0 && m < MC_MOB_COUNT) ? MC_MOBS[m].led_color : 2;
            if (app->last_hatch.variant == MC_VAR_SHINY) c = 3;
            else if (app->last_hatch.variant == MC_VAR_ENCHANTED) c = 5;
            mc_hw_led_set(true, c, breathe + 40);
        } else {
            mc_hw_led_set(true, 2, breathe);
        }
    } else if (app->screen == MC_SCR_AI) {
        McAiState st = app->ai.state;
        if (st == MC_AI_LISTENING) mc_hw_led_set(true, 4, 220);
        else if (st == MC_AI_THINKING) mc_hw_led_set(true, 6, 190);
        else if (st == MC_AI_SPEAKING || mc_hw_stream_is_active()) mc_hw_led_set(true, 5, 210);
        else mc_hw_led_set(true, 1, breathe);
    } else if (is_learn_screen(app->screen)) {
        if (app->learn.voice_listening) mc_hw_led_set(true, 4, 210);
        else if (app->learn.answered_ok) mc_hw_led_set(true, 2, 220);
        else mc_hw_led_set(true, 3, breathe);
    } else if (app->screen == MC_SCR_NOTE && app->note_last_key >= 0 && now_ms < app->note_hit_ms + 300) {
        mc_hw_led_set(true, NOTE_LED_COLS[app->note_last_key & 7], 220);
    } else if (app->screen == MC_SCR_WOODFISH) {
        mc_hw_led_set(true, 3, 28);
    } else if (app->screen == MC_SCR_RADIO || app->screen == MC_SCR_STORY) {
        mc_hw_led_set(true, app->media_playing ? 4 : 3, breathe);
    } else {
        mc_hw_led_set(true, 2, breathe / 2 + 20);
    }
}

void mc_ui_render(const McAppState *app, uint32_t *fb_320x320, uint64_t now_ms) {
    draw_deepslate_bg(fb_320x320);
    switch (app->screen) {
        case MC_SCR_HOME:       render_home(app, fb_320x320, now_ms); break;
        case MC_SCR_RADAR:      render_radar(app, fb_320x320, now_ms); break;
        case MC_SCR_HATCH:      render_hatch(app, fb_320x320, now_ms); break;
        case MC_SCR_DEX:        render_dex(app, fb_320x320, now_ms); break;
        case MC_SCR_DEX_DETAIL: render_dex_detail(app, fb_320x320, now_ms); break;
        case MC_SCR_AI:         render_ai(app, fb_320x320, now_ms); break;
        case MC_SCR_FLY:        render_fly(app, fb_320x320, now_ms); break;
        case MC_SCR_NOTE:       render_note(app, fb_320x320, now_ms); break;
        case MC_SCR_WOODFISH:   render_woodfish(app, fb_320x320, now_ms); break;
        case MC_SCR_ENGLISH:    render_english(app, fb_320x320, now_ms); break;
        case MC_SCR_MATH:       render_math(app, fb_320x320, now_ms); break;
        case MC_SCR_HANZI:      render_hanzi(app, fb_320x320, now_ms); break;
        case MC_SCR_RADIO:      render_radio(app, fb_320x320, now_ms); break;
        case MC_SCR_STORY:      render_story(app, fb_320x320, now_ms); break;
        case MC_SCR_ISLAND:     mc_island_render_world(&app->island, fb_320x320, now_ms); break;
        case MC_SCR_SETTINGS:   render_settings(app, fb_320x320, now_ms); break;
        case MC_SCR_WIFI:       render_wifi(app, fb_320x320, now_ms); break;
        case MC_SCR_BT:         render_bt(app, fb_320x320, now_ms); break;
    }
    if (now_ms < app->bright_toast_until_ms && app->bright_toast[0]) {
        int bl = app->col.stats.brightness_level;
        if (bl < 0 || bl >= MC_BRIGHT_LEVELS) bl = 2;
        uint32_t tfill = (bl == 0) ? 0xFF1F1A10u : (bl == 3) ? 0xFF222012u : 0xFF0E202Cu;
        uint32_t tbdr  = (bl == 0 || bl == 3) ? C_GOLD : C_CYAN;
        draw_mc_panel(fb_320x320, 44, 34, 232, 46, tfill, tbdr, false);
        draw_bright_icon(fb_320x320, 56, 45, 2, bl);
        draw_text(fb_320x320, 88, 45, app->bright_toast,
                  (bl == 0 || bl == 3) ? C_GOLD : C_WHITE, FONT_24);
        for (int b = 0; b < MC_BRIGHT_LEVELS; b++) {
            int bh = 8 + b * 4;
            int bx = 200 + b * 16;
            int by = 68 - bh;
            uint32_t lit = (bl == 0) ? 0xFFE8A438u : (bl == 1) ? C_CYAN : C_GOLD;
            fill_rect(fb_320x320, bx, by, 12, bh, (b <= bl) ? lit : 0xFF223442u);
        }
    }
    render_particles(app, fb_320x320, now_ms);
    if (now_ms < app->flash_until_ms) {
        uint8_t a = (uint8_t)(((app->flash_until_ms - now_ms) * 180) / 350);
        fill_rect(fb_320x320, 0, 0, MC_FB_W, MC_FB_H, ((uint32_t)a << 24) | (app->flash_color & 0x00FFFFFFu));
    }
}

int mc_ui_save_ppm(const uint32_t *fb_320x320, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", MC_FB_W, MC_FB_H);
    uint8_t row[MC_FB_W * 3];
    for (int y = 0; y < MC_FB_H; y++) {
        for (int x = 0; x < MC_FB_W; x++) {
            uint32_t c = fb_320x320[y * MC_FB_W + x];
            row[x * 3 + 0] = (uint8_t)((c >> 16) & 0xFF);
            row[x * 3 + 1] = (uint8_t)((c >> 8) & 0xFF);
            row[x * 3 + 2] = (uint8_t)(c & 0xFF);
        }
        fwrite(row, 1, sizeof(row), f);
    }
    fclose(f);
    return 0;
}
