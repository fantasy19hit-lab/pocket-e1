#define _POSIX_C_SOURCE 200809L
#include "../src/mc_island.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ============================================================================
 * Minimal Self-Contained CJK24 Loader (reads existing assets/font_cjk24.bin)
 * Purely for realistic preview rendering in tests; mc_island.c has 0 font dep.
 * ============================================================================ */
typedef struct {
    uint32_t cp;
    uint8_t  w, h, adv;
    uint32_t off;
} TestGlyph;

typedef struct {
    TestGlyph *glyphs;
    int        count;
    uint8_t   *blob;
} TestFont;

static uint32_t rd_u32_le(const uint8_t *b) {
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

static bool test_font_load(TestFont *tf, const char *path) {
    memset(tf, 0, sizeof(*tf));
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    uint8_t hdr[12];
    if (fread(hdr, 1, 12, f) != 12) { fclose(f); return false; }
    uint32_t magic = rd_u32_le(hdr + 0);
    uint32_t count = rd_u32_le(hdr + 4);
    uint32_t bytes = rd_u32_le(hdr + 8);
    if (magic != 0x3146434Du || count == 0 || count > 30000 || bytes == 0) {
        fclose(f);
        return false;
    }
    uint8_t *raw = (uint8_t *)malloc((size_t)count * 12u);
    TestGlyph *gl = (TestGlyph *)malloc((size_t)count * sizeof(TestGlyph));
    uint8_t *blob = (uint8_t *)malloc((size_t)bytes);
    if (!raw || !gl || !blob) {
        free(raw); free(gl); free(blob); fclose(f);
        return false;
    }
    if (fread(raw, 1, (size_t)count * 12u, f) != (size_t)count * 12u ||
        fread(blob, 1, (size_t)bytes, f) != (size_t)bytes) {
        free(raw); free(gl); free(blob); fclose(f);
        return false;
    }
    fclose(f);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *e = raw + (size_t)i * 12u;
        gl[i].cp  = rd_u32_le(e + 0);
        gl[i].w   = e[4];
        gl[i].h   = e[5];
        gl[i].adv = e[6];
        gl[i].off = rd_u32_le(e + 8);
    }
    free(raw);
    tf->glyphs = gl;
    tf->count = (int)count;
    tf->blob = blob;
    return true;
}

static void test_font_free(TestFont *tf) {
    free(tf->glyphs);
    free(tf->blob);
    memset(tf, 0, sizeof(*tf));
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

static const TestGlyph *find_test_glyph(const TestFont *tf, uint32_t cp) {
    int lo = 0, hi = tf->count - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (tf->glyphs[mid].cp == cp) return &tf->glyphs[mid];
        if (tf->glyphs[mid].cp < cp) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

static uint32_t blend_argb(uint32_t dst, uint32_t src, uint8_t a) {
    uint32_t dr = (dst >> 16) & 0xFFu, dg = (dst >> 8) & 0xFFu, db = dst & 0xFFu;
    uint32_t sr = (src >> 16) & 0xFFu, sg = (src >> 8) & 0xFFu, sb = src & 0xFFu;
    uint32_t ia = 255u - a;
    uint32_t r = (sr * a + dr * ia) / 255u;
    uint32_t g = (sg * a + dg * ia) / 255u;
    uint32_t b = (sb * a + db * ia) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static void test_draw_text_cb(uint32_t *fb, int x, int y, const char *utf8,
                              uint32_t color, int size_tier, bool centered, void *user) {
    const TestFont *tf = (const TestFont *)user;
    if (!tf || !tf->glyphs || !utf8) return;

    /* Compact scaling: tier 0 -> 18px (3/4 of 24px), tier 1 -> 24px (1:1), tier 2 -> 28px */
    float sc = (size_tier <= 0) ? 0.78f : ((size_tier == 1) ? 1.0f : 1.15f);

    int total_w = 0;
    const char *p = utf8;
    while (*p) {
        uint32_t cp = next_utf8(&p);
        const TestGlyph *g = find_test_glyph(tf, cp);
        total_w += (int)((float)(g ? g->adv : 12) * sc);
    }
    int cx = centered ? (x - total_w / 2) : x;

    p = utf8;
    while (*p) {
        uint32_t cp = next_utf8(&p);
        const TestGlyph *g = find_test_glyph(tf, cp);
        if (!g) { cx += (int)(12.0f * sc); continue; }
        int dw = (int)((float)g->w * sc);
        int dh = (int)((float)g->h * sc);
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        const uint8_t *bm = tf->blob + g->off;
        for (int dy = 0; dy < dh; dy++) {
            int sy = (dy * g->h) / dh;
            for (int dx = 0; dx < dw; dx++) {
                int sx = (dx * g->w) / dw;
                uint8_t a = bm[sy * g->w + sx];
                if (a < 28) continue;
                int px = cx + dx, py = y + dy;
                if ((unsigned)px < MC_ISL_FB_W && (unsigned)py < MC_ISL_FB_H) {
                    /* Soft contrast shadow for readability on bright parchment or dark wood */
                    if (px + 1 < MC_ISL_FB_W && py + 1 < MC_ISL_FB_H && (color & 0x00FFFFFFu) > 0x00808080u) {
                        fb[(py + 1) * MC_ISL_FB_W + (px + 1)] =
                            blend_argb(fb[(py + 1) * MC_ISL_FB_W + (px + 1)], 0xFF20140Cu, (uint8_t)(a / 2));
                    }
                    fb[py * MC_ISL_FB_W + px] = blend_argb(fb[py * MC_ISL_FB_W + px], color, a);
                }
            }
        }
        cx += (int)((float)g->adv * sc);
    }
}

/* ============================================================================
 * Dependency-free Uncompressed PNG Writer (valid RFC 1950/1951 stored blocks)
 * ============================================================================ */
static uint32_t crc32_buf(const uint8_t *buf, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        crc ^= buf[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

static void write_be32(FILE *f, uint32_t v) {
    uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
    fwrite(b, 1, 4, f);
}

static void write_png_chunk(FILE *f, const char tag[4], const uint8_t *data, size_t len) {
    write_be32(f, (uint32_t)len);
    uint8_t *tmp = (uint8_t *)malloc(len + 4u);
    assert(tmp != NULL);
    memcpy(tmp, tag, 4);
    if (len > 0) memcpy(tmp + 4, data, len);
    fwrite(tmp, 1, len + 4u, f);
    uint32_t crc = crc32_buf(tmp, len + 4u);
    write_be32(f, crc);
    free(tmp);
}

static bool write_argb_png(const char *path, const uint32_t *argb, int w, int h) {
    size_t row_bytes = (size_t)w * 3u + 1u; /* Filter byte + RGB */
    size_t raw_len = row_bytes * (size_t)h;
    uint8_t *raw = (uint8_t *)malloc(raw_len);
    if (!raw) return false;

    for (int y = 0; y < h; y++) {
        uint8_t *dst = raw + (size_t)y * row_bytes;
        dst[0] = 0; /* Filter type None */
        for (int x = 0; x < w; x++) {
            uint32_t c = argb[y * w + x];
            dst[1 + x * 3 + 0] = (uint8_t)((c >> 16) & 0xFFu);
            dst[1 + x * 3 + 1] = (uint8_t)((c >> 8) & 0xFFu);
            dst[1 + x * 3 + 2] = (uint8_t)(c & 0xFFu);
        }
    }

    /* Adler-32 over raw scanlines */
    uint32_t s1 = 1u, s2 = 0u;
    for (size_t i = 0; i < raw_len; i++) {
        s1 = (s1 + raw[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    uint32_t adler = (s2 << 16) | s1;

    /* Pack into zlib stream with 65535-byte stored DEFLATE blocks */
    size_t max_blocks = raw_len / 65535u + 2u;
    uint8_t *zbuf = (uint8_t *)malloc(2u + raw_len + max_blocks * 5u + 4u);
    if (!zbuf) { free(raw); return false; }
    size_t zp = 0;
    zbuf[zp++] = 0x78; /* CMF */
    zbuf[zp++] = 0x01; /* FLG (valid FCHECK for 0x7801 % 31 == 0) */
    size_t off = 0;
    while (off < raw_len) {
        size_t blk = raw_len - off;
        if (blk > 65535u) blk = 65535u;
        bool last = (off + blk == raw_len);
        zbuf[zp++] = last ? 0x01 : 0x00;
        uint16_t len16 = (uint16_t)blk;
        uint16_t nlen16 = (uint16_t)(~len16);
        zbuf[zp++] = (uint8_t)(len16 & 0xFFu);
        zbuf[zp++] = (uint8_t)(len16 >> 8);
        zbuf[zp++] = (uint8_t)(nlen16 & 0xFFu);
        zbuf[zp++] = (uint8_t)(nlen16 >> 8);
        memcpy(zbuf + zp, raw + off, blk);
        zp += blk;
        off += blk;
    }
    zbuf[zp++] = (uint8_t)((adler >> 24) & 0xFFu);
    zbuf[zp++] = (uint8_t)((adler >> 16) & 0xFFu);
    zbuf[zp++] = (uint8_t)((adler >> 8) & 0xFFu);
    zbuf[zp++] = (uint8_t)(adler & 0xFFu);

    FILE *f = fopen(path, "wb");
    if (!f) { free(raw); free(zbuf); return false; }
    static const uint8_t SIG[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    fwrite(SIG, 1, 8, f);
    uint8_t ihdr[13] = {
        (uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
        (uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h,
        8, 2, 0, 0, 0 /* 8-bit RGB */
    };
    write_png_chunk(f, "IHDR", ihdr, 13);
    write_png_chunk(f, "IDAT", zbuf, zp);
    write_png_chunk(f, "IEND", NULL, 0);
    fclose(f);
    free(raw);
    free(zbuf);
    return true;
}

/* ============================================================================
 * Unit Tests
 * ============================================================================ */
static void step_sim(McIslandState *st, uint64_t *now_ms, int steps, uint64_t step_ms, McIslandEvents *ev) {
    for (int i = 0; i < steps; i++) {
        *now_ms += step_ms;
        mc_island_tick(st, *now_ms, ev);
    }
}

static void test_island_generation_and_reachability(void) {
    McIslandState st;
    for (uint32_t s = 1; s <= 12; s++) {
        mc_island_init(&st, "/tmp/mc_island_test_gen");
        mc_island_new_game(&st, MC_ISL_MODE_SURVIVAL, 0x1000u + s * 7919u, 1000u);

        int streams = 0, palms = 0, fruits = 0, woods = 0, stones = 0, shells = 0, land = 0;
        for (int y = 0; y < MC_ISL_MAP_H; y++) {
            for (int x = 0; x < MC_ISL_MAP_W; x++) {
                uint8_t t = st.cur.terrain[y][x];
                uint8_t o = st.cur.obj[y][x];
                if (t == MC_ISL_TERR_STREAM) streams++;
                if (t == MC_ISL_TERR_SAND || t == MC_ISL_TERR_GRASS ||
                    t == MC_ISL_TERR_GRASS_FLOWER || t == MC_ISL_TERR_ROCK_SLOPE) land++;
                if (o == MC_ISL_OBJ_PALM_TREE) palms++;
                if (o == MC_ISL_OBJ_FRUIT_TREE) fruits++;
                if (o == MC_ISL_OBJ_WOOD_PILE) woods++;
                if (o == MC_ISL_OBJ_STONE_ORE) stones++;
                if (o == MC_ISL_OBJ_SHELL_BOTTLE) shells++;
            }
        }
        int fish = 0, crabs = 0;
        for (int i = 0; i < st.critter_count; i++) {
            if (st.critters[i].kind == MC_ISL_CRITTER_FISH) fish++;
            if (st.critters[i].kind == MC_ISL_CRITTER_CRAB) crabs++;
        }
        assert(land >= 60);
        assert(streams >= 4);
        assert(palms >= 6);
        assert(fruits >= 5);
        assert(woods >= 5);
        assert(stones >= 5);
        assert(shells >= 4);
        assert(fish >= 3);
        assert(crabs >= 3);
        assert(st.cur.obj[st.cur.player_ty][st.cur.player_tx] == MC_ISL_OBJ_NONE);
    }
    printf("[PASS] 12 random islands generation & guaranteed resources\n");
}

static void test_tap_walk_and_gathering(void) {
    McIslandState st;
    McIslandEvents ev;
    uint64_t now = 1000u;
    mc_island_init(&st, "/tmp/mc_island_test_gather");
    mc_island_new_game(&st, MC_ISL_MODE_SURVIVAL, 0x20261206u, now);

    /* Place a palm tree, stone ore, and stream near player to test tap-to-walk & auto-interact */
    int px = st.cur.player_tx, py = st.cur.player_ty;
    int palm_x = px + 2, palm_y = py;
    st.cur.terrain[py][px + 1] = MC_ISL_TERR_GRASS;
    st.cur.obj[py][px + 1] = MC_ISL_OBJ_NONE;
    st.cur.terrain[palm_y][palm_x] = MC_ISL_TERR_GRASS;
    st.cur.obj[palm_y][palm_x] = MC_ISL_OBJ_PALM_TREE;

    int wood_before = st.cur.inv.wood;
    int leaf_before = st.cur.inv.leaf;
    int fruit_before = st.cur.inv.fruit;

    /* Tap the palm tree in screen coordinates -> walks 1 tile then shakes palm tree automatically! */
    int tap_x = palm_x * MC_ISL_TILE_PX + 16 - (int)st.cam_x;
    int tap_y = MC_ISL_VIEW_Y + palm_y * MC_ISL_TILE_PX + 16 - (int)st.cam_y;
    mc_island_handle_tap(&st, tap_x, tap_y, now, &ev);
    assert(st.path_len >= 1);
    step_sim(&st, &now, 10, 50u, &ev);

    assert(st.cur.player_tx == px + 1);
    assert(st.cur.inv.wood == wood_before + 1);
    assert(st.cur.inv.leaf == leaf_before + 1);
    assert(st.cur.inv.fruit == fruit_before + 1);

    /* Place a stone ore right next to player and press REC key -> mines +2 stone */
    st.cur.obj[py - 1][st.cur.player_tx] = MC_ISL_OBJ_STONE_ORE;
    int stone_before = st.cur.inv.stone;
    mc_island_handle_key(&st, MC_ISL_KEY_REC, now, &ev);
    assert(st.cur.inv.stone == stone_before + 2);
    assert(st.cur.obj[py - 1][st.cur.player_tx] == MC_ISL_OBJ_NONE);

    /* Place stream adjacent and tap it directly -> fills water=100 & water_bottle+1 */
    st.cur.water = 40;
    int wb_before = st.cur.inv.water_bottle;
    st.cur.terrain[py + 1][st.cur.player_tx] = MC_ISL_TERR_STREAM;
    st.cur.obj[py + 1][st.cur.player_tx] = MC_ISL_OBJ_NONE;
    int st_x = st.cur.player_tx * MC_ISL_TILE_PX + 16 - (int)st.cam_x;
    int st_y = MC_ISL_VIEW_Y + (py + 1) * MC_ISL_TILE_PX + 16 - (int)st.cam_y;
    mc_island_handle_tap(&st, st_x, st_y, now, &ev);
    assert(st.cur.water == 100);
    assert(st.cur.inv.water_bottle == wb_before + 1);

    printf("[PASS] Tap-to-walk BFS, palm shaking, stone mining & stream drinking\n");
}

static void test_fishing_and_crabbing_minigame(void) {
    McIslandState st;
    McIslandEvents ev;
    uint64_t now = 2000u;
    mc_island_init(&st, "/tmp/mc_island_test_mg");
    mc_island_new_game(&st, MC_ISL_MODE_SURVIVAL, 0x77771111u, now);

    /* Position fish spot and crab right next to player */
    int px = st.cur.player_tx, py = st.cur.player_ty;
    st.critter_count = 2;
    st.critters[0].active = true;
    st.critters[0].kind = MC_ISL_CRITTER_FISH;
    st.critters[0].tx = px + 1; st.critters[0].ty = py;
    st.critters[0].x_f = (float)(px + 1); st.critters[0].y_f = (float)py;

    st.critters[1].active = true;
    st.critters[1].kind = MC_ISL_CRITTER_CRAB;
    st.critters[1].tx = px - 1; st.critters[1].ty = py;
    st.critters[1].x_f = (float)(px - 1); st.critters[1].y_f = (float)py;

    /* Trigger fish mini-game via REC */
    mc_island_handle_key(&st, MC_ISL_KEY_REC, now, &ev);
    assert(st.view == MC_ISL_VIEW_MINIGAME);
    assert(st.mg_kind == MC_ISL_CRITTER_FISH);

    /* Test miss first (cursor starts at 0.08, outside green zone) */
    int hp_before = st.cur.energy;
    mc_island_handle_tap(&st, 160, 200, now, &ev);
    assert(st.mg_result == -1);
    assert(st.cur.energy == hp_before); /* Gentle miss: never hurts kid */
    step_sim(&st, &now, 20, 60u, &ev);
    assert(st.view == MC_ISL_VIEW_PLAY);

    /* Re-enter fishing and wait until cursor enters green zone, then catch! */
    mc_island_handle_key(&st, MC_ISL_KEY_REC, now, &ev);
    assert(st.view == MC_ISL_VIEW_MINIGAME);
    for (int i = 0; i < 40; i++) {
        now += 25u;
        mc_island_tick(&st, now, &ev);
        if (st.mg_cursor >= st.mg_zone_start + 0.05f && st.mg_cursor <= st.mg_zone_end - 0.05f) {
            break;
        }
    }
    mc_island_handle_key(&st, MC_ISL_KEY_REC, now, &ev);
    assert(st.mg_result == 1);
    assert(st.cur.inv.fish_raw == 1);
    assert(st.total_fish == 1);
    assert(ev.vibrate_ms > 0);
    assert(strcmp(ev.voice, "v_island_fish_ok.wav") == 0);
    step_sim(&st, &now, 20, 60u, &ev);
    assert(st.view == MC_ISL_VIEW_PLAY);

    /* Now catch the crab! */
    mc_island_handle_key(&st, MC_ISL_KEY_REC, now, &ev);
    assert(st.view == MC_ISL_VIEW_MINIGAME);
    assert(st.mg_kind == MC_ISL_CRITTER_CRAB);
    for (int i = 0; i < 40; i++) {
        now += 25u;
        mc_island_tick(&st, now, &ev);
        if (st.mg_cursor >= st.mg_zone_start + 0.05f && st.mg_cursor <= st.mg_zone_end - 0.05f) {
            break;
        }
    }
    mc_island_handle_tap(&st, 160, 200, now, &ev);
    assert(st.mg_result == 1);
    assert(st.cur.inv.crab_raw == 1);
    assert(st.total_crabs == 1);
    assert(strcmp(ev.voice, "v_island_crab_ok.wav") == 0);

    printf("[PASS] Fishing & Crabbing timing mini-game (miss + green-zone catch)\n");
}

static void test_campfire_roast_buildings_and_raft(void) {
    McIslandState st;
    McIslandEvents ev;
    uint64_t now = 5000u;
    mc_island_init(&st, "/tmp/mc_island_test_build");
    mc_island_new_game(&st, MC_ISL_MODE_SURVIVAL, 0x33445566u, now);

    /* Clear 3x3 around player and grant full building materials */
    int px = st.cur.player_tx, py = st.cur.player_ty;
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            st.cur.terrain[py + dy][px + dx] = MC_ISL_TERR_GRASS;
            st.cur.obj[py + dy][px + dx] = MC_ISL_OBJ_NONE;
        }
    }
    st.cur.inv.wood = 30;
    st.cur.inv.stone = 15;
    st.cur.inv.leaf = 5;
    st.cur.inv.fish_raw = 1;
    st.cur.inv.crab_raw = 1;

    /* 1. Build Campfire (col 0, row 0 in build overlay) */
    mc_island_handle_tap(&st, 110, MC_ISL_BAR_Y + 25, now, &ev); /* Bottom Build btn */
    assert(st.view == MC_ISL_VIEW_BUILD);
    mc_island_handle_tap(&st, 60, 110, now, &ev); /* Campfire */
    assert(st.view == MC_ISL_VIEW_PLAY);
    assert(mc_island_has_nearby_fire(&st));

    /* Roast fish + crab at nearby campfire via Bag overlay */
    mc_island_handle_tap(&st, 35, MC_ISL_BAR_Y + 25, now, &ev); /* Bag */
    assert(st.view == MC_ISL_VIEW_BAG);
    mc_island_handle_tap(&st, 80, 175, now, &ev); /* Roast fish */
    mc_island_handle_tap(&st, 80, 175, now, &ev); /* Roast crab */
    assert(st.cur.inv.fish_raw == 0);
    assert(st.cur.inv.crab_raw == 0);
    assert(st.cur.inv.fish_cooked == 2);

    /* Eat cooked fish */
    st.cur.food = 40;
    st.cur.energy = 60;
    mc_island_handle_tap(&st, 60, 110, now, &ev);
    assert(st.cur.inv.fish_cooked == 1);
    assert(st.cur.food == 85);
    assert(st.cur.energy == 80);
    mc_island_handle_key(&st, MC_ISL_KEY_STOP, now, &ev); /* Close Bag */
    assert(st.view == MC_ISL_VIEW_PLAY);

    /* 2. Build Shelter (col 1, row 0) then upgrade to Cabin (col 2, row 0) */
    mc_island_handle_key(&st, MC_ISL_KEY_MARK, now, &ev);
    mc_island_handle_tap(&st, 150, 110, now, &ev); /* Shelter */
    assert(mc_island_has_nearby_shelter(&st));

    /* Sleep in shelter at night -> advances to Day 2 morning & restores full energy */
    st.cur.day_ms = (uint32_t)(MC_ISL_DAY_MS * 8u / 10u);
    st.cur.energy = 35;
    int sx = -1, sy = -1;
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            if (st.cur.obj[py + dy][px + dx] == MC_ISL_OBJ_SHELTER) { sx = px + dx; sy = py + dy; }
        }
    }
    assert(sx >= 0);
    mc_island_handle_tap(&st, sx * MC_ISL_TILE_PX + 16 - (int)st.cam_x,
                         MC_ISL_VIEW_Y + sy * MC_ISL_TILE_PX + 16 - (int)st.cam_y, now, &ev);
    assert(st.cur.day == 2);
    assert(st.cur.energy == 100);
    assert(st.best_days >= 2);

    /* Upgrade Shelter to Cabin */
    mc_island_handle_key(&st, MC_ISL_KEY_MARK, now, &ev);
    mc_island_handle_tap(&st, 245, 110, now, &ev); /* Cabin */
    assert(st.cur.obj[sy][sx] == MC_ISL_OBJ_CABIN);

    /* 3. Build Coastal Raft (col 2, row 1) -> triggers Survival Raft Victory! */
    mc_island_handle_key(&st, MC_ISL_KEY_MARK, now, &ev);
    mc_island_handle_tap(&st, 245, 200, now, &ev); /* Raft */
    assert(st.cur.has_raft == true);
    assert(st.total_rafts == 1);
    assert(st.view == MC_ISL_VIEW_RESULT);
    assert(st.result_victory == true);

    /* Tap Continue Endless Camping */
    mc_island_handle_tap(&st, 90, 240, now, &ev);
    assert(st.view == MC_ISL_VIEW_PLAY);

    printf("[PASS] Campfire roast, Shelter -> Cabin upgrade, sleep-to-morning & Raft victory\n");
}

static void test_survival_rain_night_and_sleepout_plus_airdrop(void) {
    McIslandState st;
    McIslandEvents ev;
    uint64_t now = 10000u;
    mc_island_init(&st, "/tmp/mc_island_test_surv");
    mc_island_new_game(&st, MC_ISL_MODE_SURVIVAL, 0x8899AABB, now);

    /* Rain without shelter drains energy faster than rain with shelter */
    st.cur.weather = MC_ISL_WEATHER_RAIN;
    int e0 = st.cur.energy;
    step_sim(&st, &now, 100, 100u, &ev); /* 10 seconds */
    int drain_exposed = e0 - st.cur.energy;

    st.cur.energy = 100;
    st.cur.food = 90;
    st.cur.water = 90;
    st.cur.obj[st.cur.player_ty][st.cur.player_tx + 1] = MC_ISL_OBJ_SHELTER;
    assert(mc_island_has_nearby_shelter(&st));
    step_sim(&st, &now, 100, 100u, &ev);
    int drain_sheltered = 100 - st.cur.energy;
    assert(drain_exposed > drain_sheltered);

    /* Low food (<30) allows requesting Learning Airdrop */
    st.cur.food = 20;
    st.cur.water = 50;
    assert(mc_island_can_request_airdrop(&st));
    mc_island_handle_tap(&st, 35, MC_ISL_BAR_Y + 25, now, &ev); /* Bag */
    mc_island_handle_tap(&st, 230, 175, now, &ev); /* Learning Airdrop btn */
    assert(ev.request_learning_airdrop == true);

    /* Host completes quiz and grants airdrop crate! */
    mc_island_grant_airdrop(&st, now);
    assert(st.airdrop_anim == true);
    assert(st.cur.obj[st.airdrop_ty][st.airdrop_tx] == MC_ISL_OBJ_AIRDROP);
    step_sim(&st, &now, 15, 100u, &ev);
    assert(st.airdrop_anim == false);

    /* Open crate via REC key (crate dropped within 1 tile of player on open island, move adjacent if needed) */
    st.cur.player_tx = st.airdrop_tx;
    st.cur.player_ty = st.airdrop_ty;
    int fc_before = st.cur.inv.fish_cooked;
    int wb_before = st.cur.inv.water_bottle;
    int wd_before = st.cur.inv.wood;
    mc_island_handle_key(&st, MC_ISL_KEY_REC, now, &ev);
    assert(st.cur.inv.fish_cooked == fc_before + 2);
    assert(st.cur.inv.water_bottle == wb_before + 2);
    assert(st.cur.inv.wood == wd_before + 3);
    assert(st.cur.food >= 45);

    /* Energy reaches 0 -> gentle sleep-out summary (never crash!) */
    st.cur.food = 0;
    st.cur.water = 0;
    st.cur.energy = 1;
    step_sim(&st, &now, 30, 100u, &ev);
    assert(st.cur.camping_over == true);
    assert(st.view == MC_ISL_VIEW_RESULT);
    assert(st.result_victory == false);

    /* Learning airdrop can gently wake player right back up! */
    mc_island_grant_airdrop(&st, now);
    assert(st.cur.camping_over == false);
    assert(st.view == MC_ISL_VIEW_PLAY);
    assert(st.cur.energy >= 50);

    printf("[PASS] Survival weather/shelter drain, Learning Airdrop & gentle sleep-out\n");
}

static void test_creative_peaceful_mode(void) {
    McIslandState st;
    McIslandEvents ev;
    uint64_t now = 20000u;
    mc_island_init(&st, "/tmp/mc_island_test_creative");
    mc_island_new_game(&st, MC_ISL_MODE_CREATIVE, 0xCAFEBABEu, now);

    /* Simulate a full stormy day + night: vitals stay 100 forever */
    st.cur.weather = MC_ISL_WEATHER_RAIN;
    step_sim(&st, &now, 1000, 100u, &ev); /* 100s > 1 full day */
    assert(st.cur.day >= 2);
    assert(st.cur.food == 100);
    assert(st.cur.water == 100);
    assert(st.cur.energy == 100);
    assert(st.cur.camping_over == false);
    assert(st.view == MC_ISL_VIEW_PLAY);

    /* Even with 0 materials, creative mode builds cabin & flowers freely! */
    memset(&st.cur.inv, 0, sizeof(st.cur.inv));
    mc_island_handle_key(&st, MC_ISL_KEY_MARK, now, &ev);
    mc_island_handle_tap(&st, 245, 110, now, &ev); /* Cabin */
    assert(mc_island_has_nearby_shelter(&st));

    mc_island_handle_key(&st, MC_ISL_KEY_MARK, now, &ev);
    mc_island_handle_tap(&st, 60, 200, now, &ev); /* Flower bush */
    assert(st.view == MC_ISL_VIEW_PLAY);

    printf("[PASS] Peaceful Creative mode (never hungry/tired, free building)\n");
}

static void test_save_load_dual_slots_roundtrip(void) {
    const char *dir = "/tmp/mc_island_test_persist";
    McIslandState st1;
    McIslandEvents ev;
    uint64_t now = 30000u;

    mc_island_init(&st1, dir);
    mc_island_new_game(&st1, MC_ISL_MODE_SURVIVAL, 0x11223344u, now);
    st1.cur.day = 4;
    st1.best_days = 7;
    st1.total_fish = 9;
    st1.total_crabs = 5;
    st1.cur.inv.wood = 11;
    st1.cur.inv.fish_cooked = 3;
    st1.cur.food = 64;
    st1.cur.water = 72;
    /* Switch to creative slot and customize it too */
    mc_island_save(&st1);
    mc_island_new_game(&st1, MC_ISL_MODE_CREATIVE, 0x55667788u, now + 100u);
    st1.cur.inv.stone = 18;
    st1.cur.obj[st1.cur.player_ty][st1.cur.player_tx + 1] = MC_ISL_OBJ_CABIN;
    assert(mc_island_save(&st1));

    McIslandState st2;
    mc_island_init(&st2, dir);
    assert(mc_island_load(&st2));
    assert(st2.best_days == 7);
    assert(st2.total_fish == 9);
    assert(st2.total_crabs == 5);
    assert(st2.active_mode == MC_ISL_MODE_CREATIVE);
    assert(st2.cur.seed == 0x55667788u);
    assert(st2.cur.inv.stone == 18);
    assert(st2.slots[0].valid == true);
    assert(st2.slots[0].seed == 0x11223344u);
    assert(st2.slots[0].day == 4);
    assert(st2.slots[0].food == 64);
    assert(st2.slots[0].water == 72);
    assert(st2.slots[0].inv.wood == 11);
    assert(st2.slots[0].inv.fish_cooked == 3);

    /* Switching back to Survival resumes slot 0 seamlessly */
    mc_island_enter_mode(&st2, MC_ISL_MODE_SURVIVAL, now + 500u, &ev);
    assert(st2.cur.day == 4);
    assert(st2.cur.inv.wood == 11);

    printf("[PASS] Atomic island.conf save/load dual-mode roundtrip\n");
}

static void blit_quad(uint32_t *canvas, int cw, const uint32_t *sub, int ox, int oy) {
    for (int y = 0; y < MC_ISL_FB_H; y++) {
        memcpy(canvas + (oy + y) * cw + ox, sub + y * MC_ISL_FB_W, MC_ISL_FB_W * sizeof(uint32_t));
    }
}

static void test_render_and_generate_preview_png(void) {
    /* 1. Verify standalone NULL-text-callback rendering works cleanly with zero font dependency */
    McIslandState st;
    McIslandEvents ev;
    uint32_t fb[MC_ISL_FB_W * MC_ISL_FB_H];
    mc_island_init(&st, "/tmp/mc_island_test_render");
    mc_island_render_world(&st, fb, 1000u);
    mc_island_new_game(&st, MC_ISL_MODE_SURVIVAL, 0x51A4D3E1u, 1000u);
    mc_island_render_world(&st, fb, 1200u);

    /* 2. Load real E1 CJK24 font if present so preview shows exact device visuals */
    TestFont tf;
    bool has_font = test_font_load(&tf, "assets/font_cjk24.bin");
    if (has_font) {
        mc_island_set_text_cb(&st, test_draw_text_cb, &tf);
        printf("  Loaded E1 font_cjk24.bin (%d glyphs) for high-fidelity preview\n", tf.count);
    }

    /* Compose 2x2 showcase sheet (660 x 660 with cozy dark-wood gutters) */
    const int CW = 660, CH = 660;
    uint32_t *canvas = (uint32_t *)malloc((size_t)CW * (size_t)CH * sizeof(uint32_t));
    assert(canvas != NULL);
    for (int i = 0; i < CW * CH; i++) canvas[i] = 0xFF281B12u;

    /* Prepare a photogenic camp around the player */
    st.best_days = 5;
    st.cur.day = 3;
    st.cur.food = 78;
    st.cur.water = 86;
    st.cur.energy = 92;
    st.cur.inv.wood = 8;
    st.cur.inv.stone = 5;
    st.cur.inv.fish_cooked = 2;
    st.cur.inv.water_bottle = 2;

    /* Position explorer along natural southeastern shore so grass, beach, ocean,
     * stream, cabin, campfire, palm, fruit tree, crab, fish & raft blend organically! */
    int px = 11, py = 10;
    st.cur.player_tx = px;
    st.cur.player_ty = py;
    st.px_f = (float)px;
    st.py_f = (float)py;
    st.cam_x = (float)(px * MC_ISL_TILE_PX + 16 - MC_ISL_FB_W / 2);
    st.cam_y = (float)(py * MC_ISL_TILE_PX + 16 - MC_ISL_VIEW_H / 2);

    /* Ensure natural coastal contour around (11,10) */
    for (int ty = py - 2; ty <= py + 3; ty++) {
        for (int tx = px - 3; tx <= px + 4; tx++) {
            if (tx < 1 || tx >= MC_ISL_MAP_W - 1 || ty < 1 || ty >= MC_ISL_MAP_H - 1) continue;
            int diag = (tx - px) + (ty - py);
            if (diag >= 5) st.cur.terrain[ty][tx] = MC_ISL_TERR_DEEP_WATER;
            else if (diag >= 3) st.cur.terrain[ty][tx] = MC_ISL_TERR_SHALLOW_WATER;
            else if (diag >= 1) st.cur.terrain[ty][tx] = MC_ISL_TERR_SAND;
            else if (st.cur.terrain[ty][tx] != MC_ISL_TERR_STREAM) {
                st.cur.terrain[ty][tx] = ((tx + ty) % 3 == 0) ? MC_ISL_TERR_GRASS_FLOWER : MC_ISL_TERR_GRASS;
            }
            st.cur.obj[ty][tx] = MC_ISL_OBJ_NONE;
        }
    }
    /* Cozy camp + natural coastline props */
    st.cur.obj[py][px - 1]     = MC_ISL_OBJ_CAMPFIRE_ON;
    st.cur.obj[py - 1][px - 2] = MC_ISL_OBJ_CABIN;
    st.cur.obj[py - 2][px]     = MC_ISL_OBJ_FRUIT_TREE;
    st.cur.obj[py - 1][px + 2] = MC_ISL_OBJ_PALM_TREE;
    st.cur.obj[py + 1][px - 2] = MC_ISL_OBJ_SHELTER;
    st.cur.obj[py + 1][px - 1] = MC_ISL_OBJ_FLOWER_BUSH;
    st.cur.obj[py][px + 2]     = MC_ISL_OBJ_SHELL_BOTTLE;
    st.cur.obj[py + 1][px + 2] = MC_ISL_OBJ_RAFT;
    st.cur.obj[py - 1][px + 1] = MC_ISL_OBJ_AIRDROP;

    /* Put a friendly beach crab on sand and bubbling coastal fish in shallow water */
    for (int i = 2; i < st.critter_count; i++) st.critters[i].active = false;
    if (st.critter_count >= 2) {
        st.critters[0].active = true;
        st.critters[0].kind = MC_ISL_CRITTER_FISH;
        st.critters[0].tx = px + 3; st.critters[0].ty = py;
        st.critters[0].x_f = (float)(px + 3); st.critters[0].y_f = (float)py;

        st.critters[1].active = true;
        st.critters[1].kind = MC_ISL_CRITTER_CRAB;
        st.critters[1].tx = px + 1; st.critters[1].ty = py + 1;
        st.critters[1].x_f = (float)(px + 1); st.critters[1].y_f = (float)(py + 1);
    }

    /* Quad 1 (Top-Left): Dual-Mode Opening Menu */
    st.view = MC_ISL_VIEW_MENU;
    st.cur.day_ms = 12000u;
    mc_island_render_world(&st, fb, 1400u);
    blit_quad(canvas, CW, fb, 6, 6);

    /* Quad 2 (Top-Right): Survival Sunny Daytime Camp */
    st.view = MC_ISL_VIEW_PLAY;
    st.cur.day_ms = 18000u;
    st.cur.weather = MC_ISL_WEATHER_SUNNY;
    st.toast[0] = '\0';
    mc_island_render_world(&st, fb, 1800u);
    blit_quad(canvas, CW, fb, 334, 6);

    /* Quad 3 (Bottom-Left): Cozy Night Campfire Glow + Rain + Cabin Window Light */
    st.view = MC_ISL_VIEW_PLAY;
    st.cur.day_ms = (uint32_t)(MC_ISL_DAY_MS * 82u / 100u); /* Deep cozy night */
    st.cur.weather = MC_ISL_WEATHER_RAIN;
    mc_island_render_world(&st, fb, 2400u);
    blit_quad(canvas, CW, fb, 6, 334);

    /* Quad 4 (Bottom-Right): Beach Crab Catching Reaction Mini-Game */
    st.cur.day_ms = 22000u;
    st.cur.weather = MC_ISL_WEATHER_SUNNY;
    mc_island_handle_tap(&st, (px + 1) * MC_ISL_TILE_PX + 16 - (int)st.cam_x,
                         MC_ISL_VIEW_Y + (py + 1) * MC_ISL_TILE_PX + 16 - (int)st.cam_y, 2600u, &ev);
    assert(st.view == MC_ISL_VIEW_MINIGAME);
    st.mg_cursor = 0.52f; /* Show pointer right inside bright green zone */
    mc_island_render_world(&st, fb, 2800u);
    blit_quad(canvas, CW, fb, 334, 334);

    assert(write_argb_png("/tmp/mc_island_preview.png", canvas, CW, CH));
    free(canvas);
    if (has_font) test_font_free(&tf);

    printf("[PASS] Rendered 4-panel showcase -> /tmp/mc_island_preview.png\n");
}

int main(void) {
    printf("=== Running Pocket-E1 Island Camping Unit Tests ===\n");
    test_island_generation_and_reachability();
    test_tap_walk_and_gathering();
    test_fishing_and_crabbing_minigame();
    test_campfire_roast_buildings_and_raft();
    test_survival_rain_night_and_sleepout_plus_airdrop();
    test_creative_peaceful_mode();
    test_save_load_dual_slots_roundtrip();
    test_render_and_generate_preview_png();
    printf("=== ALL POCKET-E1 ISLAND TESTS PASSED ===\n");
    return 0;
}
