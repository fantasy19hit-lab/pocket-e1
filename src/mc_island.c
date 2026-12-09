#define _POSIX_C_SOURCE 200809L
#include "mc_island.h"
#include "mc_island_sprites.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ============================================================================
 * Cozy Pixel Island Warm Palette (0xAARRGGBB)
 * ============================================================================ */
#define C_WOOD_OUT    0xFF3E2618u /* Deep warm umber border */
#define C_WOOD_MID    0xFF8C5630u /* Caramel frame mid */
#define C_WOOD_HI     0xFFD99A5Cu /* Sunlit wood bevel highlight */
#define C_PARCH_BG    0xFFF7E4BCu /* Warm parchment card fill */
#define C_PARCH_DARK  0xFFE6CA92u /* Slightly deeper parchment */
#define C_HUD_BG      0xFF4C301Eu /* Cozy top wooden plank */
#define C_HUD_INNER   0xFF6B4429u /* Plank inner fill */
#define C_CREAM       0xFFFFF8E6u /* Bright warm cream text */
#define C_INK         0xFF3B2416u /* Dark brown text on parchment */
#define C_GOLD        0xFFFFD448u /* Sunny gold highlight */
#define C_ORANGE      0xFFF28830u /* Campfire orange */
#define C_RED         0xFFE64840u /* Coral red */
#define C_GREEN       0xFF56B848u /* Meadow green */
#define C_GREEN_LT    0xFF8CE26Cu /* Bright lime green */
#define C_BLUE        0xFF42A8E8u /* Freshwater blue */
#define C_CYAN        0xFF62DCE6u /* Tropical shallow cyan */
#define C_NIGHT_TINT  0xFF14244Cu /* Soft cozy midnight blue */
#define C_DUSK_TINT   0xFFE87838u /* Warm sunset amber */
#define C_RAIN_TINT   0xFF3C6488u /* Gentle rainy cool haze */
#define C_SHADOW      0x68241A12u /* Warm translucent ground shadow */

/* ============================================================================
 * Helpers: Math, RNG, Events, Particles, Toast
 * ============================================================================ */
static inline int clamp_i(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline float clamp_f(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static uint32_t xorshift32(uint32_t *state) {
    uint32_t x = *state;
    if (x == 0) x = 0x51A4D3E1u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static int rng_range(uint32_t *rng, int lo, int hi) {
    if (hi <= lo) return lo;
    return lo + (int)(xorshift32(rng) % (uint32_t)(hi - lo + 1));
}

static void ev_clear(McIslandEvents *ev) {
    if (ev) memset(ev, 0, sizeof(*ev));
}

static void ev_sfx(McIslandEvents *ev, const char *name) {
    if (!ev || !name) return;
    snprintf(ev->sfx, sizeof(ev->sfx), "%.47s", name);
}

static void ev_voice(McIslandEvents *ev, const char *name) {
    if (!ev || !name) return;
    snprintf(ev->voice, sizeof(ev->voice), "%.47s", name);
}

static void ev_led(McIslandEvents *ev, int color, int pwm) {
    if (!ev) return;
    ev->led_set = true;
    ev->led_color = clamp_i(color, 0, 6);
    ev->led_pwm = clamp_i(pwm, 0, 255);
}

static void set_toast(McIslandState *st, const char *msg, uint64_t now_ms, uint32_t dur_ms) {
    if (!st || !msg) return;
    snprintf(st->toast, sizeof(st->toast), "%.63s", msg);
    st->toast_until_ms = now_ms + dur_ms;
}

static void spawn_burst(McIslandState *st, float wx, float wy, uint32_t col1, uint32_t col2,
                        int count, uint64_t now_ms) {
    if (!st) return;
    for (int k = 0; k < count; k++) {
        int slot = -1;
        for (int i = 0; i < MC_ISL_MAX_PARTICLES; i++) {
            if (!st->particles[i].active) { slot = i; break; }
        }
        if (slot < 0) slot = (int)(xorshift32(&st->rng_state) % MC_ISL_MAX_PARTICLES);
        float ang = (float)(xorshift32(&st->rng_state) % 360u) * (float)(M_PI / 180.0);
        float spd = 18.0f + (float)(xorshift32(&st->rng_state) % 36u);
        McIslandParticle *p = &st->particles[slot];
        p->active = true;
        p->x = wx;
        p->y = wy;
        p->vx = cosf(ang) * spd;
        p->vy = sinf(ang) * spd - 26.0f;
        p->color = (k & 1) ? col2 : col1;
        p->born_ms = now_ms;
        p->life_ms = 550u + (xorshift32(&st->rng_state) % 350u);
    }
}

static void ensure_dir(const char *path) {
    if (!path || !path[0]) return;
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%.255s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

/* ============================================================================
 * Map Queries & Island Generation (20x16 Tropical Pixel Island)
 * ============================================================================ */
static bool in_bounds(int tx, int ty) {
    return tx >= 0 && tx < MC_ISL_MAP_W && ty >= 0 && ty < MC_ISL_MAP_H;
}

static bool is_land_terrain(uint8_t t) {
    return t == MC_ISL_TERR_SAND || t == MC_ISL_TERR_GRASS ||
           t == MC_ISL_TERR_GRASS_FLOWER || t == MC_ISL_TERR_ROCK_SLOPE;
}

static bool is_obj_blocking(uint8_t o) {
    return o != MC_ISL_OBJ_NONE && o != MC_ISL_OBJ_FLOWER_BUSH;
}

static bool is_walkable(const McIslandSlot *slot, int tx, int ty) {
    if (!in_bounds(tx, ty)) return false;
    if (!is_land_terrain(slot->terrain[ty][tx])) return false;
    if (is_obj_blocking(slot->obj[ty][tx])) return false;
    return true;
}

static bool tile_adjacent_to_terrain(const McIslandSlot *slot, int tx, int ty, uint8_t target_t) {
    static const int dx[4] = { 1, -1, 0, 0 };
    static const int dy[4] = { 0, 0, 1, -1 };
    for (int i = 0; i < 4; i++) {
        int nx = tx + dx[i], ny = ty + dy[i];
        if (in_bounds(nx, ny) && slot->terrain[ny][nx] == target_t) return true;
    }
    return false;
}

static int count_reachable_land(const McIslandSlot *slot, int sx, int sy) {
    bool vis[MC_ISL_MAP_H][MC_ISL_MAP_W];
    memset(vis, 0, sizeof(vis));
    int qx[MC_ISL_MAP_W * MC_ISL_MAP_H];
    int qy[MC_ISL_MAP_W * MC_ISL_MAP_H];
    int head = 0, tail = 0;
    if (!is_walkable(slot, sx, sy)) return 0;
    vis[sy][sx] = true;
    qx[tail] = sx; qy[tail] = sy; tail++;
    static const int dx[4] = { 1, -1, 0, 0 };
    static const int dy[4] = { 0, 0, 1, -1 };
    while (head < tail) {
        int x = qx[head], y = qy[head];
        head++;
        for (int d = 0; d < 4; d++) {
            int nx = x + dx[d], ny = y + dy[d];
            if (in_bounds(nx, ny) && !vis[ny][nx] && is_walkable(slot, nx, ny)) {
                vis[ny][nx] = true;
                qx[tail] = nx; qy[tail] = ny; tail++;
            }
        }
    }
    return tail;
}

static void place_guaranteed_obj(McIslandSlot *slot, uint32_t *rng, uint8_t obj_type,
                                 int target_cnt, uint8_t pref_t1, uint8_t pref_t2) {
    int placed = 0;
    for (int y = 0; y < MC_ISL_MAP_H; y++) {
        for (int x = 0; x < MC_ISL_MAP_W; x++) {
            if (slot->obj[y][x] == obj_type) placed++;
        }
    }
    int tries = 0;
    while (placed < target_cnt && tries < 400) {
        tries++;
        int x = rng_range(rng, 2, MC_ISL_MAP_W - 3);
        int y = rng_range(rng, 2, MC_ISL_MAP_H - 3);
        if (abs(x - slot->player_tx) + abs(y - slot->player_ty) <= 1) continue;
        if (slot->obj[y][x] != MC_ISL_OBJ_NONE) continue;
        uint8_t t = slot->terrain[y][x];
        if (!is_land_terrain(t)) continue;
        if (tries < 260 && t != pref_t1 && t != pref_t2) continue;
        slot->obj[y][x] = obj_type;
        placed++;
    }
}

static void generate_island_slot(McIslandSlot *slot, McIslandMode mode, uint32_t seed) {
    if (seed == 0) seed = 0x51A4D3E1u;
    uint32_t cur_seed = seed;

    for (int attempt = 0; attempt < 8; attempt++) {
        memset(slot, 0, sizeof(*slot));
        slot->valid = true;
        slot->mode = (int)mode;
        slot->seed = cur_seed;
        slot->day = 1;
        slot->day_ms = 8000u; /* Morning sunshine */
        slot->weather = MC_ISL_WEATHER_SUNNY;

        uint32_t rng = cur_seed ^ 0x9E3779B9u;
        float ph1 = (float)(xorshift32(&rng) % 628u) * 0.01f;
        float ph2 = (float)(xorshift32(&rng) % 628u) * 0.01f;
        float cx = 9.5f + (float)(rng_range(&rng, -6, 6)) * 0.1f;
        float cy = 7.5f + (float)(rng_range(&rng, -5, 5)) * 0.1f;

        /* 1. Sculpt organic tropical island coastline */
        for (int y = 0; y < MC_ISL_MAP_H; y++) {
            for (int x = 0; x < MC_ISL_MAP_W; x++) {
                float dx = ((float)x - cx) / 7.2f;
                float dy = ((float)y - cy) / 5.4f;
                float ang = atan2f(dy, dx);
                float dist = sqrtf(dx * dx + dy * dy);
                float wobble = 0.11f * sinf(ang * 2.0f + ph1) + 0.07f * cosf(ang * 3.0f + ph2);
                float r = dist + wobble;
                if (x <= 0 || x >= MC_ISL_MAP_W - 1 || y <= 0 || y >= MC_ISL_MAP_H - 1) {
                    slot->terrain[y][x] = MC_ISL_TERR_DEEP_WATER;
                } else if (r < 0.72f) {
                    slot->terrain[y][x] = ((xorshift32(&rng) % 9u) == 0u)
                        ? MC_ISL_TERR_GRASS_FLOWER : MC_ISL_TERR_GRASS;
                } else if (r < 0.94f) {
                    slot->terrain[y][x] = MC_ISL_TERR_SAND;
                } else if (r < 1.16f) {
                    slot->terrain[y][x] = MC_ISL_TERR_SHALLOW_WATER;
                } else {
                    slot->terrain[y][x] = MC_ISL_TERR_DEEP_WATER;
                }
            }
        }

        /* Ensure every land tile touching deep water has a shallow-water buffer */
        for (int y = 1; y < MC_ISL_MAP_H - 1; y++) {
            for (int x = 1; x < MC_ISL_MAP_W - 1; x++) {
                if (slot->terrain[y][x] == MC_ISL_TERR_DEEP_WATER) {
                    if (tile_adjacent_to_terrain(slot, x, y, MC_ISL_TERR_SAND) ||
                        tile_adjacent_to_terrain(slot, x, y, MC_ISL_TERR_GRASS)) {
                        slot->terrain[y][x] = MC_ISL_TERR_SHALLOW_WATER;
                    }
                }
            }
        }

        /* 2. Add a cozy rocky hillside patch in north-west or north-east */
        int rock_cx = (xorshift32(&rng) & 1u) ? rng_range(&rng, 6, 8) : rng_range(&rng, 11, 13);
        int rock_cy = rng_range(&rng, 4, 6);
        for (int dy = -1; dy <= 1; dy++) {
            for (int dx = -1; dx <= 1; dx++) {
                int rx = rock_cx + dx, ry = rock_cy + dy;
                if (in_bounds(rx, ry) && slot->terrain[ry][rx] == MC_ISL_TERR_GRASS &&
                    (abs(dx) + abs(dy) <= 1 || (xorshift32(&rng) & 1u))) {
                    slot->terrain[ry][rx] = MC_ISL_TERR_ROCK_SLOPE;
                }
            }
        }

        /* 3. Carve a sparkling freshwater stream from inland to southern/eastern shore */
        int sx = rng_range(&rng, 7, 12);
        int sy = rng_range(&rng, 5, 7);
        int stream_len = 0;
        int dir_x = (sx < 10) ? -1 : 1;
        for (int step = 0; step < 8; step++) {
            if (!in_bounds(sx, sy)) break;
            if (slot->terrain[sy][sx] == MC_ISL_TERR_DEEP_WATER ||
                slot->terrain[sy][sx] == MC_ISL_TERR_SHALLOW_WATER) {
                break;
            }
            slot->terrain[sy][sx] = MC_ISL_TERR_STREAM;
            stream_len++;
            if (step % 2 == 0) sy++;
            else sx += dir_x;
        }
        /* Guarantee at least 4 stream tiles */
        if (stream_len < 4) {
            for (int k = 0; k < 4; k++) {
                if (in_bounds(10, 6 + k)) slot->terrain[6 + k][10] = MC_ISL_TERR_STREAM;
            }
        }

        /* 4. Choose safe player spawn near island center */
        slot->player_tx = 9;
        slot->player_ty = 8;
        bool found_spawn = false;
        for (int rad = 0; rad <= 5 && !found_spawn; rad++) {
            for (int dy = -rad; dy <= rad && !found_spawn; dy++) {
                for (int dx = -rad; dx <= rad && !found_spawn; dx++) {
                    int tx = 9 + dx, ty = 8 + dy;
                    if (in_bounds(tx, ty) &&
                        (slot->terrain[ty][tx] == MC_ISL_TERR_GRASS ||
                         slot->terrain[ty][tx] == MC_ISL_TERR_SAND)) {
                        slot->player_tx = tx;
                        slot->player_ty = ty;
                        found_spawn = true;
                    }
                }
            }
        }

        /* 5. Place guaranteed tropical resources */
        place_guaranteed_obj(slot, &rng, MC_ISL_OBJ_PALM_TREE,    6, MC_ISL_TERR_SAND, MC_ISL_TERR_GRASS);
        place_guaranteed_obj(slot, &rng, MC_ISL_OBJ_FRUIT_TREE,   5, MC_ISL_TERR_GRASS, MC_ISL_TERR_GRASS_FLOWER);
        place_guaranteed_obj(slot, &rng, MC_ISL_OBJ_WOOD_PILE,    5, MC_ISL_TERR_GRASS, MC_ISL_TERR_SAND);
        place_guaranteed_obj(slot, &rng, MC_ISL_OBJ_STONE_ORE,    5, MC_ISL_TERR_ROCK_SLOPE, MC_ISL_TERR_GRASS);
        place_guaranteed_obj(slot, &rng, MC_ISL_OBJ_SHELL_BOTTLE, 4, MC_ISL_TERR_SAND, MC_ISL_TERR_SAND);
        place_guaranteed_obj(slot, &rng, MC_ISL_OBJ_FLOWER_BUSH,  4, MC_ISL_TERR_GRASS, MC_ISL_TERR_GRASS_FLOWER);

        /* Verify reachability so the island is never trapped or broken */
        int reach = count_reachable_land(slot, slot->player_tx, slot->player_ty);
        if (reach >= 48) {
            break;
        }
        cur_seed = cur_seed * 1664525u + 1013904223u;
    }

    /* 6. Initial player vitals & starter backpack */
    if (mode == MC_ISL_MODE_CREATIVE) {
        slot->food = 100;
        slot->water = 100;
        slot->energy = 100;
        slot->inv.wood = 6;
        slot->inv.stone = 4;
        slot->inv.leaf = 4;
        slot->inv.fruit = 4;
        slot->inv.fish_cooked = 2;
        slot->inv.water_bottle = 2;
    } else {
        slot->food = 90;
        slot->water = 90;
        slot->energy = 100;
        slot->inv.wood = 1;
        slot->inv.stone = 0;
        slot->inv.leaf = 1;
        slot->inv.fruit = 2;
        slot->inv.fish_cooked = 0;
        slot->inv.water_bottle = 1;
    }
}

static void populate_critters(McIslandState *st, uint64_t now_ms) {
    memset(st->critters, 0, sizeof(st->critters));
    st->critter_count = 0;
    uint32_t rng = st->cur.seed ^ 0xA5A51234u ^ (uint32_t)(st->cur.day * 7919);

    /* Collect coastal shallow water spots (adjacent to sand/land) for fishing */
    int fish_cand_x[80], fish_cand_y[80], fish_n = 0;
    int crab_cand_x[80], crab_cand_y[80], crab_n = 0;

    for (int y = 1; y < MC_ISL_MAP_H - 1; y++) {
        for (int x = 1; x < MC_ISL_MAP_W - 1; x++) {
            uint8_t t = st->cur.terrain[y][x];
            if (t == MC_ISL_TERR_SHALLOW_WATER && st->cur.obj[y][x] == MC_ISL_OBJ_NONE) {
                if (tile_adjacent_to_terrain(&st->cur, x, y, MC_ISL_TERR_SAND) ||
                    tile_adjacent_to_terrain(&st->cur, x, y, MC_ISL_TERR_GRASS)) {
                    if (fish_n < 80) { fish_cand_x[fish_n] = x; fish_cand_y[fish_n] = y; fish_n++; }
                }
            } else if (t == MC_ISL_TERR_SAND && st->cur.obj[y][x] == MC_ISL_OBJ_NONE &&
                       (x != st->cur.player_tx || y != st->cur.player_ty)) {
                if (crab_n < 80) { crab_cand_x[crab_n] = x; crab_cand_y[crab_n] = y; crab_n++; }
            }
        }
    }

    /* Spawn up to 5 fish spots */
    int want_fish = fish_n < 5 ? fish_n : 5;
    for (int i = 0; i < want_fish && st->critter_count < MC_ISL_MAX_CRITTERS; i++) {
        int pick = (int)(xorshift32(&rng) % (uint32_t)fish_n);
        int tx = fish_cand_x[pick], ty = fish_cand_y[pick];
        fish_cand_x[pick] = fish_cand_x[fish_n - 1];
        fish_cand_y[pick] = fish_cand_y[fish_n - 1];
        fish_n--;

        McIslandCritter *c = &st->critters[st->critter_count++];
        c->active = true;
        c->kind = MC_ISL_CRITTER_FISH;
        c->tx = tx; c->ty = ty;
        c->x_f = (float)tx; c->y_f = (float)ty;
        c->from_x = c->x_f; c->from_y = c->y_f;
        c->next_move_ms = now_ms + 3000u;
    }

    /* Spawn up to 5 beach crabs */
    int want_crab = crab_n < 5 ? crab_n : 5;
    for (int i = 0; i < want_crab && st->critter_count < MC_ISL_MAX_CRITTERS; i++) {
        int pick = (int)(xorshift32(&rng) % (uint32_t)crab_n);
        int tx = crab_cand_x[pick], ty = crab_cand_y[pick];
        crab_cand_x[pick] = crab_cand_x[crab_n - 1];
        crab_cand_y[pick] = crab_cand_y[crab_n - 1];
        crab_n--;

        McIslandCritter *c = &st->critters[st->critter_count++];
        c->active = true;
        c->kind = MC_ISL_CRITTER_CRAB;
        c->tx = tx; c->ty = ty;
        c->x_f = (float)tx; c->y_f = (float)ty;
        c->from_x = c->x_f; c->from_y = c->y_f;
        c->next_move_ms = now_ms + 1800u + (xorshift32(&rng) % 2400u);
    }
}

static void refresh_morning_resources(McIslandState *st, uint64_t now_ms) {
    uint32_t rng = st->rng_state ^ (uint32_t)(st->cur.day * 2654435761u);
    place_guaranteed_obj(&st->cur, &rng, MC_ISL_OBJ_WOOD_PILE,    4, MC_ISL_TERR_GRASS, MC_ISL_TERR_SAND);
    place_guaranteed_obj(&st->cur, &rng, MC_ISL_OBJ_STONE_ORE,    4, MC_ISL_TERR_ROCK_SLOPE, MC_ISL_TERR_GRASS);
    place_guaranteed_obj(&st->cur, &rng, MC_ISL_OBJ_SHELL_BOTTLE, 4, MC_ISL_TERR_SAND, MC_ISL_TERR_SAND);
    st->rng_state = rng;
    /* Wake all resting fish/crabs */
    for (int i = 0; i < st->critter_count; i++) {
        if (!st->critters[i].active) {
            st->critters[i].active = true;
            st->critters[i].respawn_at_ms = 0;
            st->critters[i].next_move_ms = now_ms + 2000u;
        }
    }
}

static void sync_camera_immediate(McIslandState *st) {
    float target_x = st->px_f * (float)MC_ISL_TILE_PX + 16.0f - (float)MC_ISL_FB_W * 0.5f;
    float target_y = st->py_f * (float)MC_ISL_TILE_PX + 16.0f - (float)MC_ISL_VIEW_H * 0.5f;
    float max_x = (float)(MC_ISL_MAP_W * MC_ISL_TILE_PX - MC_ISL_FB_W);
    float max_y = (float)(MC_ISL_MAP_H * MC_ISL_TILE_PX - MC_ISL_VIEW_H);
    st->cam_x = clamp_f(target_x, 0.0f, max_x);
    st->cam_y = clamp_f(target_y, 0.0f, max_y);
}

static void bind_cur_runtime(McIslandState *st, uint64_t now_ms) {
    st->px_f = (float)st->cur.player_tx;
    st->py_f = (float)st->cur.player_ty;
    st->step_from_x = st->px_f;
    st->step_from_y = st->py_f;
    st->stepping = false;
    st->path_len = 0;
    st->path_idx = 0;
    st->pending_act = 0;
    st->food_acc = 0.0f;
    st->water_acc = 0.0f;
    st->energy_acc = 0.0f;
    st->low_warned = false;
    st->airdrop_anim = false;
    st->last_tick_ms = now_ms;
    populate_critters(st, now_ms);
    sync_camera_immediate(st);
}

static void commit_cur_to_slot(McIslandState *st) {
    int m = (st->active_mode == MC_ISL_MODE_CREATIVE) ? 1 : 0;
    st->slots[m] = st->cur;
    st->slots[m].valid = true;
    st->slots[m].mode = m;
}

/* ============================================================================
 * Persistence: <data_dir>/island.conf (atomic tmp + rename)
 * ============================================================================ */
static char hex_digit(uint8_t v) {
    v &= 0x0Fu;
    return (v < 10) ? (char)('0' + v) : (char)('A' + (v - 10));
}

static int parse_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    return 0;
}

static void write_slot(FILE *f, int idx, const McIslandSlot *s) {
    fprintf(f, "s%d_valid=%d\n", idx, s->valid ? 1 : 0);
    if (!s->valid) return;
    fprintf(f, "s%d_seed=%u\n", idx, (unsigned)s->seed);
    fprintf(f, "s%d_day=%d\n", idx, s->day);
    fprintf(f, "s%d_day_ms=%u\n", idx, (unsigned)s->day_ms);
    fprintf(f, "s%d_weather=%d\n", idx, s->weather);
    fprintf(f, "s%d_vitals=%d,%d,%d\n", idx, s->food, s->water, s->energy);
    fprintf(f, "s%d_pos=%d,%d\n", idx, s->player_tx, s->player_ty);
    fprintf(f, "s%d_inv=%d,%d,%d,%d,%d,%d,%d,%d\n", idx,
            s->inv.wood, s->inv.stone, s->inv.leaf, s->inv.fruit,
            s->inv.fish_raw, s->inv.crab_raw, s->inv.fish_cooked, s->inv.water_bottle);
    fprintf(f, "s%d_flags=%d,%d,%d\n", idx,
            s->has_raft ? 1 : 0, s->raft_celebrated ? 1 : 0, s->camping_over ? 1 : 0);
    for (int y = 0; y < MC_ISL_MAP_H; y++) {
        char trow[MC_ISL_MAP_W + 1];
        char orow[MC_ISL_MAP_W + 1];
        for (int x = 0; x < MC_ISL_MAP_W; x++) {
            trow[x] = hex_digit(s->terrain[y][x]);
            orow[x] = hex_digit(s->obj[y][x]);
        }
        trow[MC_ISL_MAP_W] = '\0';
        orow[MC_ISL_MAP_W] = '\0';
        fprintf(f, "s%d_t%02d=%s\n", idx, y, trow);
        fprintf(f, "s%d_o%02d=%s\n", idx, y, orow);
    }
}

void mc_island_init(McIslandState *st, const char *data_dir) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    if (data_dir && data_dir[0]) {
        snprintf(st->data_dir, sizeof(st->data_dir), "%.223s", data_dir);
    } else {
        snprintf(st->data_dir, sizeof(st->data_dir), ".");
    }
    st->view = MC_ISL_VIEW_MENU;
    st->active_mode = MC_ISL_MODE_SURVIVAL;
    st->menu_sel = 0;
    st->best_days = 1;
    st->rng_state = 0x51A4D3E1u;

    /* Prepare preview island so menu background looks lush right away */
    generate_island_slot(&st->cur, MC_ISL_MODE_SURVIVAL, 0x51A4D3E1u);
    bind_cur_runtime(st, 0);
}

void mc_island_set_text_cb(McIslandState *st, McIslandDrawTextFn fn, void *user) {
    if (!st) return;
    st->text_fn = fn;
    st->text_user = user;
}

bool mc_island_save(const McIslandState *st) {
    if (!st || !st->data_dir[0]) return false;
    ensure_dir(st->data_dir);

    /* Keep live state synced into a local copy for persistence */
    McIslandSlot s0 = st->slots[0];
    McIslandSlot s1 = st->slots[1];
    if (st->cur.valid) {
        if (st->active_mode == MC_ISL_MODE_SURVIVAL) s0 = st->cur;
        else s1 = st->cur;
    }

    char tmp[256], dst[256];
    snprintf(tmp, sizeof(tmp), "%.220s/island.conf.tmp", st->data_dir);
    snprintf(dst, sizeof(dst), "%.220s/island.conf", st->data_dir);
    FILE *f = fopen(tmp, "w");
    if (!f) return false;

    fprintf(f, "version=1\n");
    fprintf(f, "best_days=%d\n", st->best_days);
    fprintf(f, "total_fish=%d\n", st->total_fish);
    fprintf(f, "total_crabs=%d\n", st->total_crabs);
    fprintf(f, "total_rafts=%d\n", st->total_rafts);
    fprintf(f, "last_mode=%d\n", (int)st->active_mode);
    write_slot(f, 0, &s0);
    write_slot(f, 1, &s1);

    fflush(f);
    fclose(f);
    return rename(tmp, dst) == 0;
}

bool mc_island_load(McIslandState *st) {
    if (!st || !st->data_dir[0]) return false;
    char path[256];
    snprintf(path, sizeof(path), "%.220s/island.conf", st->data_dir);
    FILE *f = fopen(path, "r");
    if (!f) return false;

    memset(st->slots, 0, sizeof(st->slots));
    st->slots[0].mode = MC_ISL_MODE_SURVIVAL;
    st->slots[1].mode = MC_ISL_MODE_CREATIVE;

    char line[128];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        int v = 0, a = 0, b = 0, c = 0;
        unsigned u = 0;
        if (sscanf(line, "best_days=%d", &v) == 1) st->best_days = clamp_i(v, 1, 9999);
        else if (sscanf(line, "total_fish=%d", &v) == 1) st->total_fish = clamp_i(v, 0, 99999);
        else if (sscanf(line, "total_crabs=%d", &v) == 1) st->total_crabs = clamp_i(v, 0, 99999);
        else if (sscanf(line, "total_rafts=%d", &v) == 1) st->total_rafts = clamp_i(v, 0, 99999);
        else if (sscanf(line, "last_mode=%d", &v) == 1) {
            st->active_mode = (v == 1) ? MC_ISL_MODE_CREATIVE : MC_ISL_MODE_SURVIVAL;
            st->menu_sel = (int)st->active_mode;
        } else if (line[0] == 's' && (line[1] == '0' || line[1] == '1') && line[2] == '_') {
            int si = line[1] - '0';
            McIslandSlot *sl = &st->slots[si];
            sl->mode = si;
            const char *k = line + 3;
            if (sscanf(k, "valid=%d", &v) == 1) sl->valid = (v != 0);
            else if (sscanf(k, "seed=%u", &u) == 1) sl->seed = u;
            else if (sscanf(k, "day=%d", &v) == 1) sl->day = clamp_i(v, 1, 9999);
            else if (sscanf(k, "day_ms=%u", &u) == 1) sl->day_ms = u % MC_ISL_DAY_MS;
            else if (sscanf(k, "weather=%d", &v) == 1) sl->weather = (v == 1) ? 1 : 0;
            else if (sscanf(k, "vitals=%d,%d,%d", &a, &b, &c) == 3) {
                sl->food = clamp_i(a, 0, 100);
                sl->water = clamp_i(b, 0, 100);
                sl->energy = clamp_i(c, 0, 100);
            } else if (sscanf(k, "pos=%d,%d", &a, &b) == 2) {
                sl->player_tx = clamp_i(a, 1, MC_ISL_MAP_W - 2);
                sl->player_ty = clamp_i(b, 1, MC_ISL_MAP_H - 2);
            } else if (strncmp(k, "inv=", 4) == 0) {
                int iv[8] = {0};
                if (sscanf(k + 4, "%d,%d,%d,%d,%d,%d,%d,%d",
                           &iv[0], &iv[1], &iv[2], &iv[3],
                           &iv[4], &iv[5], &iv[6], &iv[7]) == 8) {
                    sl->inv.wood = clamp_i(iv[0], 0, 99);
                    sl->inv.stone = clamp_i(iv[1], 0, 99);
                    sl->inv.leaf = clamp_i(iv[2], 0, 99);
                    sl->inv.fruit = clamp_i(iv[3], 0, 99);
                    sl->inv.fish_raw = clamp_i(iv[4], 0, 99);
                    sl->inv.crab_raw = clamp_i(iv[5], 0, 99);
                    sl->inv.fish_cooked = clamp_i(iv[6], 0, 99);
                    sl->inv.water_bottle = clamp_i(iv[7], 0, 99);
                }
            } else if (sscanf(k, "flags=%d,%d,%d", &a, &b, &c) == 3) {
                sl->has_raft = (a != 0);
                sl->raft_celebrated = (b != 0);
                sl->camping_over = (c != 0);
            } else if ((k[0] == 't' || k[0] == 'o') && strlen(k) >= 4 && k[3] == '=') {
                int row = (k[1] - '0') * 10 + (k[2] - '0');
                const char *hex = k + 4;
                if (row >= 0 && row < MC_ISL_MAP_H && strlen(hex) >= MC_ISL_MAP_W) {
                    for (int x = 0; x < MC_ISL_MAP_W; x++) {
                        uint8_t val = (uint8_t)parse_hex(hex[x]);
                        if (k[0] == 't') {
                            sl->terrain[row][x] = (val <= MC_ISL_TERR_ROCK_SLOPE) ? val : MC_ISL_TERR_GRASS;
                        } else {
                            sl->obj[row][x] = (val <= MC_ISL_OBJ_AIRDROP) ? val : MC_ISL_OBJ_NONE;
                        }
                    }
                }
            }
        }
    }
    fclose(f);

    int m = (st->active_mode == MC_ISL_MODE_CREATIVE) ? 1 : 0;
    if (st->slots[m].valid) {
        st->cur = st->slots[m];
        bind_cur_runtime(st, 0);
    } else if (st->slots[0].valid) {
        st->cur = st->slots[0];
        bind_cur_runtime(st, 0);
    } else if (st->slots[1].valid) {
        st->cur = st->slots[1];
        bind_cur_runtime(st, 0);
    }
    return true;
}

/* ============================================================================
 * Public Status Helpers
 * ============================================================================ */
bool mc_island_can_request_airdrop(const McIslandState *st) {
    if (!st) return false;
    if (st->active_mode != MC_ISL_MODE_SURVIVAL) return false;
    return (st->cur.food < 30 || st->cur.water < 30 || st->cur.camping_over);
}

bool mc_island_is_night(const McIslandState *st) {
    if (!st) return false;
    float p = (float)st->cur.day_ms / (float)MC_ISL_DAY_MS;
    return p >= 0.70f && p <= 0.94f;
}

static bool has_obj_within(const McIslandSlot *sl, int cx, int cy, int rad, uint8_t o1, uint8_t o2) {
    for (int dy = -rad; dy <= rad; dy++) {
        for (int dx = -rad; dx <= rad; dx++) {
            int tx = cx + dx, ty = cy + dy;
            if (!in_bounds(tx, ty)) continue;
            uint8_t o = sl->obj[ty][tx];
            if (o == o1 || o == o2) return true;
        }
    }
    return false;
}

bool mc_island_has_nearby_shelter(const McIslandState *st) {
    if (!st) return false;
    return has_obj_within(&st->cur, st->cur.player_tx, st->cur.player_ty, 2,
                          MC_ISL_OBJ_SHELTER, MC_ISL_OBJ_CABIN);
}

bool mc_island_has_nearby_fire(const McIslandState *st) {
    if (!st) return false;
    return has_obj_within(&st->cur, st->cur.player_tx, st->cur.player_ty, 2,
                          MC_ISL_OBJ_CAMPFIRE_ON, MC_ISL_OBJ_CAMPFIRE_ON);
}

/* ============================================================================
 * Start / Mode Switch / Airdrop Grant
 * ============================================================================ */
void mc_island_new_game(McIslandState *st, McIslandMode mode, uint32_t seed, uint64_t now_ms) {
    if (!st) return;
    if (st->cur.valid && st->active_mode != mode) {
        commit_cur_to_slot(st);
    }
    st->active_mode = mode;
    st->menu_sel = (int)mode;
    if (seed == 0) {
        st->rng_state ^= (uint32_t)(now_ms * 2654435761u + 0x71359u);
        seed = xorshift32(&st->rng_state);
    }
    generate_island_slot(&st->cur, mode, seed);
    st->view = MC_ISL_VIEW_PLAY;
    st->result_victory = false;
    st->airdrop_pending_quiz = false;
    bind_cur_runtime(st, now_ms);
    commit_cur_to_slot(st);
    set_toast(st, (mode == MC_ISL_MODE_SURVIVAL) ? "新荒岛开局! 找果子和淡水吧" : "和平小岛! 自由建小屋吧",
              now_ms, 2600u);
    mc_island_save(st);
}

void mc_island_enter_mode(McIslandState *st, McIslandMode mode, uint64_t now_ms, McIslandEvents *out_ev) {
    if (!st) return;
    ev_clear(out_ev);
    if (st->cur.valid && st->active_mode != mode) {
        commit_cur_to_slot(st);
    }
    int m = (mode == MC_ISL_MODE_CREATIVE) ? 1 : 0;
    st->active_mode = mode;
    st->menu_sel = m;
    if (st->slots[m].valid && !st->slots[m].camping_over) {
        st->cur = st->slots[m];
        st->view = MC_ISL_VIEW_PLAY;
        bind_cur_runtime(st, now_ms);
        set_toast(st, (mode == MC_ISL_MODE_SURVIVAL) ? "欢迎回到露营小岛!" : "回到你的自由小岛!",
                  now_ms, 2200u);
    } else {
        uint32_t seed = (uint32_t)(now_ms ^ 0x51A4D3E1u ^ (uint32_t)(m * 4099));
        mc_island_new_game(st, mode, seed, now_ms);
    }
    ev_sfx(out_ev, "click.wav");
    ev_voice(out_ev, (mode == MC_ISL_MODE_SURVIVAL) ? "v_island_start_surv.wav" : "v_island_start_build.wav");
    ev_led(out_ev, (mode == MC_ISL_MODE_SURVIVAL) ? 3 : 2, 180);
    if (out_ev) out_ev->vibrate_ms = 25;
}

static bool find_nearby_free_land(const McIslandSlot *sl, int cx, int cy, int max_rad, int *out_x, int *out_y) {
    for (int rad = 1; rad <= max_rad; rad++) {
        for (int dy = -rad; dy <= rad; dy++) {
            for (int dx = -rad; dx <= rad; dx++) {
                if (abs(dx) != rad && abs(dy) != rad) continue;
                int tx = cx + dx, ty = cy + dy;
                if (in_bounds(tx, ty) && is_land_terrain(sl->terrain[ty][tx]) &&
                    sl->obj[ty][tx] == MC_ISL_OBJ_NONE &&
                    (tx != sl->player_tx || ty != sl->player_ty)) {
                    *out_x = tx;
                    *out_y = ty;
                    return true;
                }
            }
        }
    }
    return false;
}

void mc_island_grant_airdrop(McIslandState *st, uint64_t now_ms) {
    if (!st) return;
    st->airdrop_pending_quiz = false;

    /* If player had gently slept out, wake them up with the airdrop! */
    if (st->cur.camping_over) {
        st->cur.camping_over = false;
        st->cur.food = clamp_i(st->cur.food + 40, 45, 100);
        st->cur.water = clamp_i(st->cur.water + 40, 45, 100);
        st->cur.energy = 65;
        st->view = MC_ISL_VIEW_PLAY;
    }

    int ax = st->cur.player_tx, ay = st->cur.player_ty;
    if (find_nearby_free_land(&st->cur, st->cur.player_tx, st->cur.player_ty, 4, &ax, &ay)) {
        st->cur.obj[ay][ax] = MC_ISL_OBJ_AIRDROP;
        st->airdrop_anim = true;
        st->airdrop_tx = ax;
        st->airdrop_ty = ay;
        st->airdrop_start_ms = now_ms;
        set_toast(st, "学习空投箱降落啦! 快去开箱!", now_ms, 3000u);
    } else {
        /* Fallback: directly add into backpack if island is packed full */
        st->cur.inv.fish_cooked = clamp_i(st->cur.inv.fish_cooked + 2, 0, 99);
        st->cur.inv.water_bottle = clamp_i(st->cur.inv.water_bottle + 2, 0, 99);
        st->cur.inv.wood = clamp_i(st->cur.inv.wood + 3, 0, 99);
        set_toast(st, "空投补给已入包! +2烤鱼+2水+3木", now_ms, 3000u);
    }
    spawn_burst(st, (float)(ax * MC_ISL_TILE_PX + 16), (float)(ay * MC_ISL_TILE_PX + 16),
                C_GOLD, C_GREEN_LT, 12, now_ms);
    commit_cur_to_slot(st);
    mc_island_save(st);
}

/* ============================================================================
 * BFS Pathfinding & Interaction Engine
 * ============================================================================ */
static bool compute_bfs_path(McIslandState *st, int goal_tx, int goal_ty, bool adjacent_ok) {
    int sx = st->cur.player_tx, sy = st->cur.player_ty;
    if (sx == goal_tx && sy == goal_ty) {
        st->path_len = 0;
        st->path_idx = 0;
        return true;
    }
    if (adjacent_ok && abs(sx - goal_tx) <= 1 && abs(sy - goal_ty) <= 1) {
        st->path_len = 0;
        st->path_idx = 0;
        return true;
    }

    int prev_x[MC_ISL_MAP_H][MC_ISL_MAP_W];
    int prev_y[MC_ISL_MAP_H][MC_ISL_MAP_W];
    bool vis[MC_ISL_MAP_H][MC_ISL_MAP_W];
    memset(vis, 0, sizeof(vis));
    for (int y = 0; y < MC_ISL_MAP_H; y++) {
        for (int x = 0; x < MC_ISL_MAP_W; x++) {
            prev_x[y][x] = -1;
            prev_y[y][x] = -1;
        }
    }

    int qx[MC_ISL_MAP_W * MC_ISL_MAP_H];
    int qy[MC_ISL_MAP_W * MC_ISL_MAP_H];
    int head = 0, tail = 0;
    vis[sy][sx] = true;
    qx[tail] = sx; qy[tail] = sy; tail++;

    int best_x = -1, best_y = -1;
    int best_d = 9999;
    static const int dx[4] = { 1, -1, 0, 0 };
    static const int dy[4] = { 0, 0, 1, -1 };

    while (head < tail) {
        int x = qx[head], y = qy[head];
        head++;

        int cheb = abs(x - goal_tx) > abs(y - goal_ty) ? abs(x - goal_tx) : abs(y - goal_ty);
        int manh = abs(x - goal_tx) + abs(y - goal_ty);
        if (!adjacent_ok && x == goal_tx && y == goal_ty) {
            best_x = x; best_y = y;
            break;
        }
        if (adjacent_ok && cheb <= 1 && (x != goal_tx || y != goal_ty)) {
            best_x = x; best_y = y;
            break;
        }
        if (manh < best_d && (x != sx || y != sy)) {
            best_d = manh;
            best_x = x; best_y = y;
        }

        for (int d = 0; d < 4; d++) {
            int nx = x + dx[d], ny = y + dy[d];
            if (!in_bounds(nx, ny) || vis[ny][nx]) continue;
            if (!is_walkable(&st->cur, nx, ny)) continue;
            vis[ny][nx] = true;
            prev_x[ny][nx] = x;
            prev_y[ny][nx] = y;
            qx[tail] = nx; qy[tail] = ny; tail++;
        }
    }

    if (best_x < 0) return false;
    /* Reconstruct path in reverse */
    int rev_x[MC_ISL_MAP_W * MC_ISL_MAP_H];
    int rev_y[MC_ISL_MAP_W * MC_ISL_MAP_H];
    int rn = 0;
    int cx = best_x, cy = best_y;
    while ((cx != sx || cy != sy) && rn < MC_ISL_MAP_W * MC_ISL_MAP_H) {
        rev_x[rn] = cx;
        rev_y[rn] = cy;
        rn++;
        int px = prev_x[cy][cx], py = prev_y[cy][cx];
        if (px < 0) break;
        cx = px; cy = py;
    }

    int plen = rn > MC_ISL_MAX_PATH ? MC_ISL_MAX_PATH : rn;
    for (int i = 0; i < plen; i++) {
        st->path_x[i] = rev_x[rn - 1 - i];
        st->path_y[i] = rev_y[rn - 1 - i];
    }
    st->path_len = plen;
    st->path_idx = 0;
    return plen > 0;
}

static int find_critter_at(const McIslandState *st, int tx, int ty, int radius) {
    for (int i = 0; i < st->critter_count; i++) {
        const McIslandCritter *c = &st->critters[i];
        if (!c->active) continue;
        if (abs(c->tx - tx) <= radius && abs(c->ty - ty) <= radius) return i;
    }
    return -1;
}

static void start_catch_minigame(McIslandState *st, int critter_idx, uint64_t now_ms, McIslandEvents *ev) {
    if (critter_idx < 0 || critter_idx >= st->critter_count) return;
    const McIslandCritter *c = &st->critters[critter_idx];
    if (!c->active) return;
    st->view = MC_ISL_VIEW_MINIGAME;
    st->mg_kind = c->kind;
    st->mg_critter_idx = critter_idx;
    st->mg_cursor = 0.08f;
    st->mg_dir = 1.0f;
    if (c->kind == MC_ISL_CRITTER_FISH) {
        st->mg_speed = 0.85f;
        st->mg_zone_start = 0.31f;
        st->mg_zone_end = 0.69f;
        ev_voice(ev, "v_island_fish_go.wav");
    } else {
        st->mg_speed = 0.98f;
        st->mg_zone_start = 0.33f;
        st->mg_zone_end = 0.67f;
        ev_voice(ev, "v_island_crab_go.wav");
    }
    st->mg_result = 0;
    st->mg_result_until_ms = 0;
    ev_sfx(ev, "egg_shake.wav");
    ev_led(ev, 4, 210);
    if (ev) ev->vibrate_ms = 25;
    (void)now_ms;
}

static void spend_action_energy(McIslandState *st, int cost) {
    if (st->active_mode == MC_ISL_MODE_SURVIVAL) {
        st->cur.energy = clamp_i(st->cur.energy - cost, 0, 100);
    }
}

static void advance_to_next_morning(McIslandState *st, uint64_t now_ms, McIslandEvents *ev) {
    st->cur.day++;
    st->cur.day_ms = 6000u; /* Bright morning */
    if (st->active_mode == MC_ISL_MODE_SURVIVAL && st->cur.day > st->best_days) {
        st->best_days = st->cur.day;
    }
    st->cur.weather = ((xorshift32(&st->rng_state) % 10u) < 3u)
        ? MC_ISL_WEATHER_RAIN : MC_ISL_WEATHER_SUNNY;
    refresh_morning_resources(st, now_ms);
    commit_cur_to_slot(st);
    mc_island_save(st);
    if (ev) ev->state_dirty = true;
}

static bool execute_tile_interact(McIslandState *st, int tx, int ty, uint64_t now_ms, McIslandEvents *ev) {
    if (!in_bounds(tx, ty)) return false;
    uint8_t obj = st->cur.obj[ty][tx];
    uint8_t terr = st->cur.terrain[ty][tx];
    float wx = (float)(tx * MC_ISL_TILE_PX + 16);
    float wy = (float)(ty * MC_ISL_TILE_PX + 16);

    if (obj == MC_ISL_OBJ_AIRDROP) {
        st->cur.obj[ty][tx] = MC_ISL_OBJ_NONE;
        st->cur.inv.fish_cooked = clamp_i(st->cur.inv.fish_cooked + 2, 0, 99);
        st->cur.inv.water_bottle = clamp_i(st->cur.inv.water_bottle + 2, 0, 99);
        st->cur.inv.wood = clamp_i(st->cur.inv.wood + 3, 0, 99);
        if (st->active_mode == MC_ISL_MODE_SURVIVAL) {
            if (st->cur.food < 45) st->cur.food = 45;
            if (st->cur.water < 45) st->cur.water = 45;
            st->cur.energy = clamp_i(st->cur.energy + 25, 0, 100);
        }
        set_toast(st, "开空投箱! +2烤鱼 +2淡水 +3木头", now_ms, 2800u);
        spawn_burst(st, wx, wy, C_GOLD, C_GREEN_LT, 14, now_ms);
        ev_sfx(ev, "hatch.wav");
        ev_voice(ev, "v_island_airdrop.wav");
        ev_led(ev, 3, 240);
        if (ev) { ev->vibrate_ms = 65; ev->state_dirty = true; }
        commit_cur_to_slot(st);
        mc_island_save(st);
        return true;
    }

    if (obj == MC_ISL_OBJ_PALM_TREE) {
        st->cur.inv.wood = clamp_i(st->cur.inv.wood + 1, 0, 99);
        st->cur.inv.leaf = clamp_i(st->cur.inv.leaf + 1, 0, 99);
        st->cur.inv.fruit = clamp_i(st->cur.inv.fruit + 1, 0, 99);
        spend_action_energy(st, 3);
        set_toast(st, "摇椰子树! +1木头 +1椰叶 +1果", now_ms, 1900u);
        spawn_burst(st, wx, wy, C_GREEN_LT, C_WOOD_HI, 9, now_ms);
        ev_sfx(ev, "woodfish.wav");
        ev_led(ev, 2, 180);
        if (ev) ev->vibrate_ms = 28;
        commit_cur_to_slot(st);
        return true;
    }

    if (obj == MC_ISL_OBJ_FRUIT_TREE) {
        st->cur.inv.fruit = clamp_i(st->cur.inv.fruit + 2, 0, 99);
        st->cur.inv.wood = clamp_i(st->cur.inv.wood + 1, 0, 99);
        spend_action_energy(st, 2);
        set_toast(st, "摘红果子! +2红果 +1木头", now_ms, 1900u);
        spawn_burst(st, wx, wy, C_RED, C_GREEN_LT, 10, now_ms);
        ev_sfx(ev, "fly_score.wav");
        ev_led(ev, 1, 180);
        if (ev) ev->vibrate_ms = 25;
        commit_cur_to_slot(st);
        return true;
    }

    if (obj == MC_ISL_OBJ_WOOD_PILE) {
        st->cur.obj[ty][tx] = MC_ISL_OBJ_NONE;
        st->cur.inv.wood = clamp_i(st->cur.inv.wood + 2, 0, 99);
        st->cur.inv.leaf = clamp_i(st->cur.inv.leaf + 1, 0, 99);
        spend_action_energy(st, 2);
        set_toast(st, "捡到原木堆! +2木头 +1椰叶", now_ms, 1900u);
        spawn_burst(st, wx, wy, C_WOOD_HI, C_GOLD, 8, now_ms);
        ev_sfx(ev, "woodfish.wav");
        if (ev) ev->vibrate_ms = 24;
        commit_cur_to_slot(st);
        return true;
    }

    if (obj == MC_ISL_OBJ_STONE_ORE) {
        st->cur.obj[ty][tx] = MC_ISL_OBJ_NONE;
        st->cur.inv.stone = clamp_i(st->cur.inv.stone + 2, 0, 99);
        spend_action_energy(st, 3);
        set_toast(st, "敲开大石矿! +2石头", now_ms, 1900u);
        spawn_burst(st, wx, wy, C_CREAM, C_CYAN, 10, now_ms);
        ev_sfx(ev, "click.wav");
        if (ev) ev->vibrate_ms = 35;
        commit_cur_to_slot(st);
        return true;
    }

    if (obj == MC_ISL_OBJ_SHELL_BOTTLE) {
        st->cur.obj[ty][tx] = MC_ISL_OBJ_NONE;
        uint32_t roll = xorshift32(&st->rng_state) % 4u;
        if (roll == 0) {
            st->cur.inv.fish_cooked = clamp_i(st->cur.inv.fish_cooked + 1, 0, 99);
            set_toast(st, "漂流瓶宝藏! 捡到1串烤鱼!", now_ms, 2200u);
        } else if (roll == 1) {
            st->cur.inv.wood = clamp_i(st->cur.inv.wood + 2, 0, 99);
            st->cur.inv.stone = clamp_i(st->cur.inv.stone + 1, 0, 99);
            set_toast(st, "漂流瓶宝藏! +2木头 +1石头!", now_ms, 2200u);
        } else if (roll == 2) {
            st->cur.inv.water_bottle = clamp_i(st->cur.inv.water_bottle + 1, 0, 99);
            st->cur.inv.fruit = clamp_i(st->cur.inv.fruit + 2, 0, 99);
            set_toast(st, "贝壳惊喜! +1淡水 +2红果!", now_ms, 2200u);
        } else {
            st->cur.inv.leaf = clamp_i(st->cur.inv.leaf + 2, 0, 99);
            st->cur.inv.wood = clamp_i(st->cur.inv.wood + 2, 0, 99);
            set_toast(st, "退潮宝贝! +2木头 +2椰叶!", now_ms, 2200u);
        }
        spawn_burst(st, wx, wy, C_GOLD, C_CYAN, 12, now_ms);
        ev_sfx(ev, "rare.wav");
        ev_voice(ev, "v_island_treasure.wav");
        ev_led(ev, 5, 210);
        if (ev) ev->vibrate_ms = 45;
        commit_cur_to_slot(st);
        return true;
    }

    if (obj == MC_ISL_OBJ_CAMPFIRE_OFF) {
        st->cur.obj[ty][tx] = MC_ISL_OBJ_CAMPFIRE_ON;
        set_toast(st, "篝火点着啦! 暖洋洋的!", now_ms, 2000u);
        spawn_burst(st, wx, wy, C_ORANGE, C_GOLD, 12, now_ms);
        ev_sfx(ev, "hatch.wav");
        ev_voice(ev, "v_island_fire_on.wav");
        ev_led(ev, 3, 220);
        if (ev) ev->vibrate_ms = 35;
        commit_cur_to_slot(st);
        return true;
    }

    if (obj == MC_ISL_OBJ_CAMPFIRE_ON) {
        if (st->cur.inv.fish_raw > 0) {
            st->cur.inv.fish_raw--;
            st->cur.inv.fish_cooked = clamp_i(st->cur.inv.fish_cooked + 1, 0, 99);
            set_toast(st, "滋啦! 香喷喷烤鱼做好啦!", now_ms, 2200u);
            spawn_burst(st, wx, wy, C_ORANGE, C_GOLD, 12, now_ms);
            ev_sfx(ev, "learn_ok.wav");
            ev_voice(ev, "v_island_cook_ok.wav");
            ev_led(ev, 3, 220);
            if (ev) ev->vibrate_ms = 40;
        } else if (st->cur.inv.crab_raw > 0) {
            st->cur.inv.crab_raw--;
            st->cur.inv.fish_cooked = clamp_i(st->cur.inv.fish_cooked + 1, 0, 99);
            set_toast(st, "滋啦! 香喷喷烤大蟹做好啦!", now_ms, 2200u);
            spawn_burst(st, wx, wy, C_RED, C_GOLD, 12, now_ms);
            ev_sfx(ev, "learn_ok.wav");
            ev_voice(ev, "v_island_cook_ok.wav");
            ev_led(ev, 3, 220);
            if (ev) ev->vibrate_ms = 40;
        } else {
            st->cur.energy = clamp_i(st->cur.energy + 18, 0, 100);
            set_toast(st, "烤烤火暖暖身子! 精力回升", now_ms, 1900u);
            spawn_burst(st, wx, wy, C_ORANGE, C_GOLD, 8, now_ms);
            ev_sfx(ev, "click.wav");
            if (ev) ev->vibrate_ms = 20;
        }
        commit_cur_to_slot(st);
        return true;
    }

    if (obj == MC_ISL_OBJ_SHELTER || obj == MC_ISL_OBJ_CABIN) {
        bool is_cabin = (obj == MC_ISL_OBJ_CABIN);
        st->cur.energy = 100;
        if (is_cabin) {
            st->cur.food = clamp_i(st->cur.food + 20, 0, 100);
        }
        float phase = (float)st->cur.day_ms / (float)MC_ISL_DAY_MS;
        if (phase >= 0.55f) {
            advance_to_next_morning(st, now_ms, ev);
            set_toast(st, is_cabin ? "小木屋睡得好香! 天亮啦!" : "草棚安稳过夜! 新一天开始!",
                      now_ms, 2400u);
        } else {
            set_toast(st, is_cabin ? "在小木屋午休, 精力全满!" : "在草棚歇一会, 精力回满!",
                      now_ms, 2200u);
        }
        spawn_burst(st, wx, wy, C_GOLD, C_CREAM, 10, now_ms);
        ev_sfx(ev, "learn_ok.wav");
        ev_voice(ev, "v_island_sleep.wav");
        ev_led(ev, 3, 180);
        if (ev) ev->vibrate_ms = 35;
        commit_cur_to_slot(st);
        return true;
    }

    if (obj == MC_ISL_OBJ_RAFT) {
        set_toast(st, "大木筏真神气! 随时扬帆探索!", now_ms, 2400u);
        spawn_burst(st, wx, wy, C_CYAN, C_GOLD, 12, now_ms);
        ev_sfx(ev, "fireworks.wav");
        ev_voice(ev, "v_island_raft_win.wav");
        ev_led(ev, 5, 240);
        if (ev) ev->vibrate_ms = 55;
        return true;
    }

    if (terr == MC_ISL_TERR_STREAM) {
        st->cur.water = 100;
        st->cur.inv.water_bottle = clamp_i(st->cur.inv.water_bottle + 1, 0, 9);
        set_toast(st, "喝了清甜小溪水! 水壶+1", now_ms, 2000u);
        spawn_burst(st, wx, wy, C_BLUE, C_CYAN, 10, now_ms);
        ev_sfx(ev, "fly_score.wav");
        ev_voice(ev, "v_island_drink.wav");
        ev_led(ev, 4, 200);
        if (ev) ev->vibrate_ms = 25;
        commit_cur_to_slot(st);
        return true;
    }

    return false;
}

static bool interact_nearest_context(McIslandState *st, uint64_t now_ms, McIslandEvents *ev) {
    int px = st->cur.player_tx, py = st->cur.player_ty;

    /* Priority 1: Airdrop crate adjacent */
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            int tx = px + dx, ty = py + dy;
            if (in_bounds(tx, ty) && st->cur.obj[ty][tx] == MC_ISL_OBJ_AIRDROP) {
                return execute_tile_interact(st, tx, ty, now_ms, ev);
            }
        }
    }

    /* Priority 2: Nearby fish or crab critter */
    int ci = find_critter_at(st, px, py, 1);
    if (ci >= 0) {
        start_catch_minigame(st, ci, now_ms, ev);
        return true;
    }

    /* Priority 3: Adjacent interactive object (tree, stone, wood, fire, shelter, shell, raft) */
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx == 0 && dy == 0) continue;
            int tx = px + dx, ty = py + dy;
            if (!in_bounds(tx, ty)) continue;
            uint8_t o = st->cur.obj[ty][tx];
            if (o != MC_ISL_OBJ_NONE && o != MC_ISL_OBJ_FLOWER_BUSH) {
                return execute_tile_interact(st, tx, ty, now_ms, ev);
            }
        }
    }

    /* Priority 4: Adjacent freshwater stream */
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            int tx = px + dx, ty = py + dy;
            if (in_bounds(tx, ty) && st->cur.terrain[ty][tx] == MC_ISL_TERR_STREAM) {
                return execute_tile_interact(st, tx, ty, now_ms, ev);
            }
        }
    }

    set_toast(st, "点树、小溪、螃蟹或鱼泡就能玩!", now_ms, 1800u);
    ev_sfx(ev, "click.wav");
    return false;
}

/* ============================================================================
 * Building & Crafting System
 * ============================================================================ */
typedef struct {
    const char *name;
    int wood;
    int stone;
    int leaf;
    int fruit;
    int spr_id;
} BuildRecipe;

static const BuildRecipe RECIPES[MC_ISL_BUILD_COUNT] = {
    { "篝火",   2, 1, 0, 0, MC_ISL_SPR_FIRE_ON_0 },
    { "草棚",   4, 0, 2, 0, MC_ISL_SPR_SHELTER },
    { "小木屋", 8, 4, 0, 0, MC_ISL_SPR_CABIN },
    { "种花",   0, 0, 0, 1, MC_ISL_SPR_FLOWER_BUSH },
    { "种果树", 0, 0, 0, 2, MC_ISL_SPR_FRUIT_TREE },
    { "大木筏", 12, 6, 0, 0, MC_ISL_SPR_RAFT },
};

static bool can_afford_recipe(const McIslandState *st, int bid) {
    if (bid < 0 || bid >= MC_ISL_BUILD_COUNT) return false;
    if (st->active_mode == MC_ISL_MODE_CREATIVE) return true;
    const BuildRecipe *r = &RECIPES[bid];
    return st->cur.inv.wood >= r->wood &&
           st->cur.inv.stone >= r->stone &&
           st->cur.inv.leaf >= r->leaf &&
           st->cur.inv.fruit >= r->fruit;
}

static bool find_nearest_shallow_for_raft(const McIslandSlot *sl, int px, int py, int *ox, int *oy) {
    int best_d = 9999;
    int bx = -1, by = -1;
    for (int y = 1; y < MC_ISL_MAP_H - 1; y++) {
        for (int x = 1; x < MC_ISL_MAP_W - 1; x++) {
            if (sl->terrain[y][x] != MC_ISL_TERR_SHALLOW_WATER) continue;
            if (sl->obj[y][x] != MC_ISL_OBJ_NONE) continue;
            if (!tile_adjacent_to_terrain(sl, x, y, MC_ISL_TERR_SAND) &&
                !tile_adjacent_to_terrain(sl, x, y, MC_ISL_TERR_GRASS)) continue;
            int d = abs(x - px) + abs(y - py);
            if (d < best_d) { best_d = d; bx = x; by = y; }
        }
    }
    if (bx >= 0) { *ox = bx; *oy = by; return true; }
    return false;
}

static void execute_build(McIslandState *st, int bid, uint64_t now_ms, McIslandEvents *ev) {
    if (bid < 0 || bid >= MC_ISL_BUILD_COUNT) return;
    const BuildRecipe *r = &RECIPES[bid];
    bool creative = (st->active_mode == MC_ISL_MODE_CREATIVE);
    bool has_mats = (st->cur.inv.wood >= r->wood && st->cur.inv.stone >= r->stone &&
                     st->cur.inv.leaf >= r->leaf && st->cur.inv.fruit >= r->fruit);

    if (!creative && !has_mats) {
        set_toast(st, "材料还差一点点, 再去采点吧!", now_ms, 2000u);
        ev_sfx(ev, "learn_wrong.wav");
        if (ev) ev->vibrate_ms = 25;
        return;
    }

    int tx = -1, ty = -1;
    uint8_t new_obj = MC_ISL_OBJ_NONE;
    if (bid == MC_ISL_BUILD_RAFT) {
        if (!find_nearest_shallow_for_raft(&st->cur, st->cur.player_tx, st->cur.player_ty, &tx, &ty)) {
            set_toast(st, "海边没有空位放木筏啦!", now_ms, 2000u);
            ev_sfx(ev, "learn_wrong.wav");
            return;
        }
        new_obj = MC_ISL_OBJ_RAFT;
    } else if (bid == MC_ISL_BUILD_CABIN) {
        /* Upgrade nearby shelter first if present */
        for (int dy = -2; dy <= 2 && tx < 0; dy++) {
            for (int dx = -2; dx <= 2 && tx < 0; dx++) {
                int cx = st->cur.player_tx + dx, cy = st->cur.player_ty + dy;
                if (in_bounds(cx, cy) && st->cur.obj[cy][cx] == MC_ISL_OBJ_SHELTER) {
                    tx = cx; ty = cy;
                }
            }
        }
        if (tx < 0 && !find_nearby_free_land(&st->cur, st->cur.player_tx, st->cur.player_ty, 3, &tx, &ty)) {
            set_toast(st, "附近太挤啦, 走到空草地再建!", now_ms, 2000u);
            ev_sfx(ev, "learn_wrong.wav");
            return;
        }
        new_obj = MC_ISL_OBJ_CABIN;
    } else {
        if (!find_nearby_free_land(&st->cur, st->cur.player_tx, st->cur.player_ty, 3, &tx, &ty)) {
            set_toast(st, "附近太挤啦, 换个空地再建!", now_ms, 2000u);
            ev_sfx(ev, "learn_wrong.wav");
            return;
        }
        if (bid == MC_ISL_BUILD_CAMPFIRE) new_obj = MC_ISL_OBJ_CAMPFIRE_ON;
        else if (bid == MC_ISL_BUILD_SHELTER) new_obj = MC_ISL_OBJ_SHELTER;
        else if (bid == MC_ISL_BUILD_FLOWER) {
            new_obj = MC_ISL_OBJ_FLOWER_BUSH;
            if (st->cur.terrain[ty][tx] == MC_ISL_TERR_GRASS) {
                st->cur.terrain[ty][tx] = MC_ISL_TERR_GRASS_FLOWER;
            }
        } else if (bid == MC_ISL_BUILD_TREE) {
            new_obj = MC_ISL_OBJ_FRUIT_TREE;
        }
    }

    /* Deduct materials (creative mode uses mats if available, otherwise free peaceful magic!) */
    if (!creative || has_mats) {
        st->cur.inv.wood -= r->wood;
        st->cur.inv.stone -= r->stone;
        st->cur.inv.leaf -= r->leaf;
        st->cur.inv.fruit -= r->fruit;
    }

    st->cur.obj[ty][tx] = new_obj;
    st->view = MC_ISL_VIEW_PLAY;
    float wx = (float)(tx * MC_ISL_TILE_PX + 16);
    float wy = (float)(ty * MC_ISL_TILE_PX + 16);
    spawn_burst(st, wx, wy, C_GOLD, C_GREEN_LT, 14, now_ms);

    if (bid == MC_ISL_BUILD_RAFT) {
        st->cur.has_raft = true;
        st->total_rafts++;
        ev_sfx(ev, "fireworks.wav");
        ev_voice(ev, "v_island_raft_win.wav");
        ev_led(ev, 5, 250);
        if (ev) { ev->vibrate_ms = 90; ev->state_dirty = true; }
        if (st->active_mode == MC_ISL_MODE_SURVIVAL && !st->cur.raft_celebrated) {
            st->cur.raft_celebrated = true;
            st->result_victory = true;
            st->view = MC_ISL_VIEW_RESULT;
        } else {
            set_toast(st, "海边大木筏建成啦! 太威风了!", now_ms, 2800u);
        }
    } else if (bid == MC_ISL_BUILD_CABIN) {
        set_toast(st, "升级星露谷小木屋成功!", now_ms, 2400u);
        ev_sfx(ev, "hatch.wav");
        ev_voice(ev, "v_island_build_cabin.wav");
        ev_led(ev, 3, 220);
        if (ev) { ev->vibrate_ms = 60; ev->state_dirty = true; }
    } else if (bid == MC_ISL_BUILD_SHELTER) {
        set_toast(st, "草棚搭好啦! 不怕下雨啦!", now_ms, 2300u);
        ev_sfx(ev, "hatch.wav");
        ev_voice(ev, "v_island_build_shelter.wav");
        ev_led(ev, 2, 200);
        if (ev) { ev->vibrate_ms = 50; ev->state_dirty = true; }
    } else if (bid == MC_ISL_BUILD_CAMPFIRE) {
        set_toast(st, "篝火点亮啦! 靠近可以烤鱼哦!", now_ms, 2300u);
        ev_sfx(ev, "hatch.wav");
        ev_voice(ev, "v_island_fire_on.wav");
        ev_led(ev, 3, 220);
        if (ev) { ev->vibrate_ms = 45; ev->state_dirty = true; }
    } else {
        set_toast(st, (bid == MC_ISL_BUILD_FLOWER) ? "种下五彩花丛啦!" : "种下一棵小红果树啦!",
                  now_ms, 2000u);
        ev_sfx(ev, "learn_ok.wav");
        ev_led(ev, 2, 180);
        if (ev) { ev->vibrate_ms = 30; ev->state_dirty = true; }
    }
    commit_cur_to_slot(st);
    mc_island_save(st);
}

/* ============================================================================
 * Tick Update (Movement, Critters, Day/Night, Weather, Vitals, Minigame)
 * ============================================================================ */
void mc_island_tick(McIslandState *st, uint64_t now_ms, McIslandEvents *out_ev) {
    if (!st) return;
    ev_clear(out_ev);

    if (st->last_tick_ms == 0 || now_ms < st->last_tick_ms) {
        st->last_tick_ms = now_ms;
        return;
    }
    uint64_t dt_ms = now_ms - st->last_tick_ms;
    if (dt_ms > 250u) dt_ms = 250u;
    st->last_tick_ms = now_ms;
    float dt = (float)dt_ms * 0.001f;

    /* 1. Particles */
    for (int i = 0; i < MC_ISL_MAX_PARTICLES; i++) {
        McIslandParticle *p = &st->particles[i];
        if (!p->active) continue;
        if (now_ms >= p->born_ms + p->life_ms) {
            p->active = false;
            continue;
        }
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        p->vy += 68.0f * dt;
    }

    /* 2. Airdrop parachute animation completion */
    if (st->airdrop_anim && now_ms >= st->airdrop_start_ms + 1200u) {
        st->airdrop_anim = false;
    }

    /* 3. Fishing / Crab catching mini-game cursor oscillation */
    if (st->view == MC_ISL_VIEW_MINIGAME) {
        if (st->mg_result == 0) {
            st->mg_cursor += st->mg_dir * st->mg_speed * dt;
            if (st->mg_cursor >= 0.96f) { st->mg_cursor = 0.96f; st->mg_dir = -1.0f; }
            if (st->mg_cursor <= 0.04f) { st->mg_cursor = 0.04f; st->mg_dir = 1.0f; }
        } else if (now_ms >= st->mg_result_until_ms) {
            st->view = MC_ISL_VIEW_PLAY;
        }
        return;
    }

    if (st->view != MC_ISL_VIEW_PLAY) return;

    /* 4. Smooth step-by-step player walking */
    const uint64_t STEP_MS = 155u;
    if (st->stepping) {
        float t = (float)(now_ms - st->step_start_ms) / (float)STEP_MS;
        if (t >= 1.0f) {
            st->px_f = (float)st->cur.player_tx;
            st->py_f = (float)st->cur.player_ty;
            st->stepping = false;
        } else {
            st->px_f = st->step_from_x + ((float)st->cur.player_tx - st->step_from_x) * t;
            st->py_f = st->step_from_y + ((float)st->cur.player_ty - st->step_from_y) * t;
        }
    }
    if (!st->stepping && st->path_idx < st->path_len) {
        int nx = st->path_x[st->path_idx];
        int ny = st->path_y[st->path_idx];
        st->path_idx++;
        if (is_walkable(&st->cur, nx, ny)) {
            if (nx < st->cur.player_tx) st->facing_left = true;
            else if (nx > st->cur.player_tx) st->facing_left = false;
            st->step_from_x = (float)st->cur.player_tx;
            st->step_from_y = (float)st->cur.player_ty;
            st->cur.player_tx = nx;
            st->cur.player_ty = ny;
            st->step_start_ms = now_ms;
            st->stepping = true;
        } else {
            st->path_len = 0;
            st->path_idx = 0;
        }
    }

    /* Trigger queued interaction once player arrives next to target */
    if (!st->stepping && st->path_idx >= st->path_len && st->pending_act != 0) {
        int act = st->pending_act;
        int ptx = st->pending_tx, pty = st->pending_ty;
        int pci = st->pending_critter_idx;
        st->pending_act = 0;
        if (act == 2 && pci >= 0 && pci < st->critter_count && st->critters[pci].active &&
            abs(st->cur.player_tx - st->critters[pci].tx) <= 1 &&
            abs(st->cur.player_ty - st->critters[pci].ty) <= 1) {
            start_catch_minigame(st, pci, now_ms, out_ev);
        } else if ((act == 1 || act == 3) &&
                   abs(st->cur.player_tx - ptx) <= 1 && abs(st->cur.player_ty - pty) <= 1) {
            execute_tile_interact(st, ptx, pty, now_ms, out_ev);
        }
    }

    /* 5. Smooth camera tracking */
    float target_x = st->px_f * (float)MC_ISL_TILE_PX + 16.0f - (float)MC_ISL_FB_W * 0.5f;
    float target_y = st->py_f * (float)MC_ISL_TILE_PX + 16.0f - (float)MC_ISL_VIEW_H * 0.5f;
    float max_x = (float)(MC_ISL_MAP_W * MC_ISL_TILE_PX - MC_ISL_FB_W);
    float max_y = (float)(MC_ISL_MAP_H * MC_ISL_TILE_PX - MC_ISL_VIEW_H);
    target_x = clamp_f(target_x, 0.0f, max_x);
    target_y = clamp_f(target_y, 0.0f, max_y);
    float lerp = clamp_f(dt * 9.0f, 0.0f, 1.0f);
    st->cam_x += (target_x - st->cam_x) * lerp;
    st->cam_y += (target_y - st->cam_y) * lerp;

    /* 6. Critters: beach crabs scuttle sideways; caught critters respawn gently */
    static const int cdx[4] = { 1, -1, 0, 0 };
    static const int cdy[4] = { 0, 0, 1, -1 };
    for (int i = 0; i < st->critter_count; i++) {
        McIslandCritter *c = &st->critters[i];
        if (!c->active) {
            if (c->respawn_at_ms > 0 && now_ms >= c->respawn_at_ms) {
                c->active = true;
                c->respawn_at_ms = 0;
                c->next_move_ms = now_ms + 2200u;
            }
            continue;
        }
        if (c->kind == MC_ISL_CRITTER_CRAB) {
            if (c->move_start_ms > 0) {
                float mt = (float)(now_ms - c->move_start_ms) / 360.0f;
                if (mt >= 1.0f) {
                    c->x_f = (float)c->tx;
                    c->y_f = (float)c->ty;
                    c->move_start_ms = 0;
                } else {
                    c->x_f = c->from_x + ((float)c->tx - c->from_x) * mt;
                    c->y_f = c->from_y + ((float)c->ty - c->from_y) * mt;
                }
            } else if (now_ms >= c->next_move_ms) {
                c->next_move_ms = now_ms + 2400u + (xorshift32(&st->rng_state) % 2400u);
                int start_d = (int)(xorshift32(&st->rng_state) % 4u);
                for (int k = 0; k < 4; k++) {
                    int d = (start_d + k) % 4;
                    int nx = c->tx + cdx[d], ny = c->ty + cdy[d];
                    if (in_bounds(nx, ny) && st->cur.terrain[ny][nx] == MC_ISL_TERR_SAND &&
                        st->cur.obj[ny][nx] == MC_ISL_OBJ_NONE &&
                        (nx != st->cur.player_tx || ny != st->cur.player_ty)) {
                        c->from_x = (float)c->tx;
                        c->from_y = (float)c->ty;
                        c->tx = nx; c->ty = ny;
                        c->move_start_ms = now_ms;
                        break;
                    }
                }
            }
        }
    }

    /* 7. Day/Night cycle & Weather */
    st->cur.day_ms += (uint32_t)dt_ms;
    if (st->cur.day_ms >= MC_ISL_DAY_MS) {
        advance_to_next_morning(st, now_ms, out_ev);
        set_toast(st, (st->cur.weather == MC_ISL_WEATHER_RAIN)
                  ? "新的一天! 下起小阵雨啦, 快躲草棚"
                  : "新的一天开始啦! 阳光暖暖的!",
                  now_ms, 2600u);
        ev_voice(out_ev, (st->cur.weather == MC_ISL_WEATHER_RAIN)
                 ? "v_island_rain.wav" : "v_island_new_day.wav");
    }

    /* 8. Mode vitals */
    if (st->active_mode == MC_ISL_MODE_CREATIVE) {
        st->cur.food = 100;
        st->cur.water = 100;
        st->cur.energy = 100;
        return;
    }

    /* Survival mode gentle vital drain */
    st->food_acc += dt * 0.42f;   /* ~1 point per 2.4s */
    st->water_acc += dt * 0.48f;  /* ~1 point per 2.1s */

    float e_rate = 0.16f;
    bool sheltered = mc_island_has_nearby_shelter(st);
    bool near_fire = mc_island_has_nearby_fire(st);
    if (st->cur.weather == MC_ISL_WEATHER_RAIN && !sheltered) {
        e_rate += 0.34f; /* Getting rained on without shelter drains energy faster */
    }
    if (mc_island_is_night(st) && !near_fire && !sheltered) {
        e_rate += 0.22f; /* Chilly night without campfire or shelter */
    }
    if (st->cur.food == 0 || st->cur.water == 0) {
        e_rate += 0.65f; /* Hungry/thirsty speeds up fatigue */
    }
    st->energy_acc += dt * e_rate;

    if (st->food_acc >= 1.0f) {
        int sub = (int)st->food_acc;
        st->food_acc -= (float)sub;
        st->cur.food = clamp_i(st->cur.food - sub, 0, 100);
    }
    if (st->water_acc >= 1.0f) {
        int sub = (int)st->water_acc;
        st->water_acc -= (float)sub;
        st->cur.water = clamp_i(st->cur.water - sub, 0, 100);
    }
    if (st->energy_acc >= 1.0f) {
        int sub = (int)st->energy_acc;
        st->energy_acc -= (float)sub;
        st->cur.energy = clamp_i(st->cur.energy - sub, 0, 100);
    }

    if ((st->cur.food < 30 || st->cur.water < 30) && !st->low_warned) {
        st->low_warned = true;
        set_toast(st, (st->cur.food <= st->cur.water)
                  ? "肚子咕咕叫啦! 吃果子或叫学习空投!"
                  : "口渴啦! 去小溪喝水或叫学习空投!",
                  now_ms, 2800u);
        ev_voice(out_ev, (st->cur.food <= st->cur.water)
                 ? "v_island_hungry.wav" : "v_island_thirsty.wav");
        ev_led(out_ev, 0, 180);
    } else if (st->cur.food >= 40 && st->cur.water >= 40) {
        st->low_warned = false;
    }

    if (st->cur.energy <= 0) {
        st->cur.camping_over = true;
        st->result_victory = false;
        st->view = MC_ISL_VIEW_RESULT;
        if (st->cur.day > st->best_days) st->best_days = st->cur.day;
        commit_cur_to_slot(st);
        mc_island_save(st);
        ev_sfx(out_ev, "stealth_warn.wav");
        ev_voice(out_ev, "v_island_sleep_out.wav");
        ev_led(out_ev, 3, 160);
        if (out_ev) { out_ev->vibrate_ms = 70; out_ev->state_dirty = true; }
    }
}

/* ============================================================================
 * Input Handlers (Touch & Physical Keys)
 * ============================================================================ */
static void trigger_minigame_catch(McIslandState *st, uint64_t now_ms, McIslandEvents *ev) {
    if (st->mg_result != 0) {
        st->view = MC_ISL_VIEW_PLAY;
        return;
    }
    bool hit = (st->mg_cursor >= st->mg_zone_start && st->mg_cursor <= st->mg_zone_end);
    int ci = st->mg_critter_idx;
    if (hit) {
        st->mg_result = 1;
        st->mg_result_until_ms = now_ms + 900u;
        if (st->mg_kind == MC_ISL_CRITTER_FISH) {
            st->cur.inv.fish_raw = clamp_i(st->cur.inv.fish_raw + 1, 0, 99);
            st->total_fish++;
            set_toast(st, "太棒了! 拉起一条大肥鱼!", now_ms, 2200u);
            ev_voice(ev, "v_island_fish_ok.wav");
        } else {
            st->cur.inv.crab_raw = clamp_i(st->cur.inv.crab_raw + 1, 0, 99);
            st->total_crabs++;
            set_toast(st, "啪! 扣住一只大红螃蟹!", now_ms, 2200u);
            ev_voice(ev, "v_island_crab_ok.wav");
        }
        if (ci >= 0 && ci < st->critter_count) {
            st->critters[ci].active = false;
            st->critters[ci].respawn_at_ms = now_ms + 24000u;
            spawn_burst(st, (float)(st->critters[ci].tx * MC_ISL_TILE_PX + 16),
                        (float)(st->critters[ci].ty * MC_ISL_TILE_PX + 16),
                        C_GOLD, C_CYAN, 14, now_ms);
        }
        ev_sfx(ev, "fly_score.wav");
        ev_led(ev, 2, 230);
        if (ev) { ev->vibrate_ms = 60; ev->state_dirty = true; }
        commit_cur_to_slot(st);
        mc_island_save(st);
    } else {
        st->mg_result = -1;
        st->mg_result_until_ms = now_ms + 850u;
        set_toast(st, "差一点点! 它吐泡泡跑啦, 再试试!", now_ms, 1800u);
        ev_sfx(ev, "learn_wrong.wav");
        ev_voice(ev, "v_island_catch_miss.wav");
        ev_led(ev, 3, 140);
        if (ev) ev->vibrate_ms = 25;
    }
}

static void handle_bag_tap(McIslandState *st, int x, int y, uint64_t now_ms, McIslandEvents *ev) {
    /* Overlay panel bounds: x=16..304, y=42..254 */
    if (x < 16 || x > 304 || y < 42 || y > 254) {
        st->view = MC_ISL_VIEW_PLAY;
        ev_sfx(ev, "click.wav");
        return;
    }
    /* Close button top-right of modal */
    if (x >= 262 && y <= 78) {
        st->view = MC_ISL_VIEW_PLAY;
        ev_sfx(ev, "click.wav");
        return;
    }

    /* Row 1 action cards: y = 84..148 -> 3 big eat/drink cards */
    if (y >= 84 && y <= 148) {
        if (x < 112) {
            /* Eat cooked fish */
            if (st->cur.inv.fish_cooked > 0) {
                st->cur.inv.fish_cooked--;
                st->cur.food = clamp_i(st->cur.food + 45, 0, 100);
                st->cur.energy = clamp_i(st->cur.energy + 20, 0, 100);
                set_toast(st, "啊呜! 烤鱼真香! 饱食+45 精力+20", now_ms, 2200u);
                ev_sfx(ev, "learn_ok.wav");
                ev_voice(ev, "v_island_eat_good.wav");
                if (ev) ev->vibrate_ms = 30;
                commit_cur_to_slot(st);
            } else {
                set_toast(st, "还没有烤鱼, 去篝火旁烤一条吧!", now_ms, 1800u);
                ev_sfx(ev, "learn_wrong.wav");
            }
            return;
        } else if (x < 208) {
            /* Eat fruit/coconut */
            if (st->cur.inv.fruit > 0) {
                st->cur.inv.fruit--;
                st->cur.food = clamp_i(st->cur.food + 22, 0, 100);
                st->cur.water = clamp_i(st->cur.water + 12, 0, 100);
                set_toast(st, "咔嚓! 甜椰果! 饱食+22 水分+12", now_ms, 2000u);
                ev_sfx(ev, "fly_score.wav");
                if (ev) ev->vibrate_ms = 22;
                commit_cur_to_slot(st);
            } else {
                set_toast(st, "果子吃完啦, 去摇椰子树或果树!", now_ms, 1800u);
                ev_sfx(ev, "learn_wrong.wav");
            }
            return;
        } else {
            /* Drink water bottle */
            if (st->cur.inv.water_bottle > 0) {
                st->cur.inv.water_bottle--;
                st->cur.water = clamp_i(st->cur.water + 45, 0, 100);
                set_toast(st, "咕咚咕咚! 好清爽! 水分+45", now_ms, 2000u);
                ev_sfx(ev, "fly_score.wav");
                ev_voice(ev, "v_island_drink.wav");
                if (ev) ev->vibrate_ms = 22;
                commit_cur_to_slot(st);
            } else {
                set_toast(st, "水壶空啦, 去淡水小溪装水吧!", now_ms, 1800u);
                ev_sfx(ev, "learn_wrong.wav");
            }
            return;
        }
    }

    /* Row 2: y = 156..204 -> Left: Roast near fire; Right: Learning Airdrop when low */
    if (y >= 156 && y <= 204) {
        if (x < 160) {
            if (!mc_island_has_nearby_fire(st)) {
                set_toast(st, "要站在燃烧的篝火旁边才能烤哦!", now_ms, 2000u);
                ev_sfx(ev, "learn_wrong.wav");
            } else if (st->cur.inv.fish_raw > 0) {
                st->cur.inv.fish_raw--;
                st->cur.inv.fish_cooked = clamp_i(st->cur.inv.fish_cooked + 1, 0, 99);
                set_toast(st, "滋啦! 烤鱼做好啦!", now_ms, 2000u);
                ev_sfx(ev, "learn_ok.wav");
                ev_voice(ev, "v_island_cook_ok.wav");
                commit_cur_to_slot(st);
            } else if (st->cur.inv.crab_raw > 0) {
                st->cur.inv.crab_raw--;
                st->cur.inv.fish_cooked = clamp_i(st->cur.inv.fish_cooked + 1, 0, 99);
                set_toast(st, "滋啦! 烤螃蟹做好啦!", now_ms, 2000u);
                ev_sfx(ev, "learn_ok.wav");
                ev_voice(ev, "v_island_cook_ok.wav");
                commit_cur_to_slot(st);
            } else {
                set_toast(st, "先去海边钓鱼或抓红螃蟹吧!", now_ms, 1900u);
                ev_sfx(ev, "click.wav");
            }
            return;
        } else {
            if (mc_island_can_request_airdrop(st)) {
                st->airdrop_pending_quiz = true;
                st->view = MC_ISL_VIEW_PLAY;
                if (ev) {
                    ev->request_learning_airdrop = true;
                    ev->vibrate_ms = 40;
                }
                ev_sfx(ev, "rare.wav");
                ev_voice(ev, "v_island_call_airdrop.wav");
                set_toast(st, "呼叫学习空投! 答对2题就空投!", now_ms, 2600u);
            } else {
                set_toast(st, "饱食或水分低于30%就能呼叫空投!", now_ms, 2000u);
                ev_sfx(ev, "click.wav");
            }
            return;
        }
    }
}

static void handle_build_tap(McIslandState *st, int x, int y, uint64_t now_ms, McIslandEvents *ev) {
    if (x < 14 || x > 306 || y < 40 || y > 256) {
        st->view = MC_ISL_VIEW_PLAY;
        ev_sfx(ev, "click.wav");
        return;
    }
    if (x >= 264 && y <= 76) {
        st->view = MC_ISL_VIEW_PLAY;
        ev_sfx(ev, "click.wav");
        return;
    }
    /* 3 cols x 2 rows grid: x=22..298, y=78..248 */
    if (y >= 78 && y <= 248 && x >= 22 && x <= 298) {
        int col = (x - 22) / 92;
        int row = (y - 78) / 85;
        if (col >= 0 && col < 3 && row >= 0 && row < 2) {
            int bid = row * 3 + col;
            execute_build(st, bid, now_ms, ev);
        }
    }
}

void mc_island_handle_tap(McIslandState *st, int x, int y, uint64_t now_ms, McIslandEvents *out_ev) {
    if (!st) return;
    ev_clear(out_ev);

    /* 1. Mode Selection Menu */
    if (st->view == MC_ISL_VIEW_MENU) {
        /* Survival card: y = 84..166 */
        if (x >= 20 && x <= 300 && y >= 84 && y <= 166) {
            mc_island_enter_mode(st, MC_ISL_MODE_SURVIVAL, now_ms, out_ev);
            return;
        }
        /* Creative card: y = 176..258 */
        if (x >= 20 && x <= 300 && y >= 176 && y <= 258) {
            mc_island_enter_mode(st, MC_ISL_MODE_CREATIVE, now_ms, out_ev);
            return;
        }
        /* Bottom row: New Random Island (left) | Exit Home (right) */
        if (y >= 268 && y <= 312) {
            if (x < 164) {
                uint32_t seed = (uint32_t)(now_ms ^ xorshift32(&st->rng_state));
                mc_island_new_game(st, (McIslandMode)st->menu_sel, seed, now_ms);
                ev_sfx(out_ev, "hatch.wav");
                ev_voice(out_ev, "v_island_new_map.wav");
                if (out_ev) out_ev->vibrate_ms = 35;
            } else {
                mc_island_save(st);
                ev_sfx(out_ev, "click.wav");
                if (out_ev) out_ev->request_exit_home = true;
            }
            return;
        }
        return;
    }

    /* 2. Fishing / Crab Mini-game */
    if (st->view == MC_ISL_VIEW_MINIGAME) {
        trigger_minigame_catch(st, now_ms, out_ev);
        return;
    }

    /* 3. Result Screen (Raft Victory or Gentle Sleep-out) */
    if (st->view == MC_ISL_VIEW_RESULT) {
        if (y >= 216 && y <= 278) {
            if (x < 160) {
                if (st->result_victory) {
                    /* Continue endless island camping */
                    st->view = MC_ISL_VIEW_PLAY;
                    set_toast(st, "继续无尽海岛大冒险!", now_ms, 2200u);
                    ev_sfx(out_ev, "learn_ok.wav");
                } else {
                    /* Request learning airdrop to wake up! */
                    st->airdrop_pending_quiz = true;
                    if (out_ev) {
                        out_ev->request_learning_airdrop = true;
                        out_ev->vibrate_ms = 40;
                    }
                    ev_sfx(out_ev, "rare.wav");
                    ev_voice(out_ev, "v_island_call_airdrop.wav");
                }
            } else {
                /* Start fresh survival island */
                uint32_t seed = (uint32_t)(now_ms ^ xorshift32(&st->rng_state));
                mc_island_new_game(st, st->active_mode, seed, now_ms);
                ev_sfx(out_ev, "hatch.wav");
            }
            return;
        }
        if (y > 278) {
            st->view = MC_ISL_VIEW_MENU;
            ev_sfx(out_ev, "click.wav");
        }
        return;
    }

    /* 4. Bag or Build modal */
    if (st->view == MC_ISL_VIEW_BAG) {
        handle_bag_tap(st, x, y, now_ms, out_ev);
        return;
    }
    if (st->view == MC_ISL_VIEW_BUILD) {
        handle_build_tap(st, x, y, now_ms, out_ev);
        return;
    }

    /* 5. Main Play View */
    /* Top HUD bar taps: right corner menu/back OR low-vital airdrop pill */
    if (y < MC_ISL_VIEW_Y) {
        if (x >= 262) {
            commit_cur_to_slot(st);
            mc_island_save(st);
            st->view = MC_ISL_VIEW_MENU;
            ev_sfx(out_ev, "click.wav");
            return;
        }
        if (st->active_mode == MC_ISL_MODE_CREATIVE && x >= 200 && x < 262) {
            uint32_t seed = (uint32_t)(now_ms ^ xorshift32(&st->rng_state));
            mc_island_new_game(st, MC_ISL_MODE_CREATIVE, seed, now_ms);
            ev_sfx(out_ev, "hatch.wav");
            ev_voice(out_ev, "v_island_new_map.wav");
            return;
        }
        if (mc_island_can_request_airdrop(st)) {
            st->view = MC_ISL_VIEW_BAG;
            ev_sfx(out_ev, "click.wav");
            return;
        }
        return;
    }

    /* Bottom Wooden Action Bar (4 big buttons: x = 0..79, 80..159, 160..239, 240..319) */
    if (y >= MC_ISL_BAR_Y) {
        int btn = x / 80;
        if (btn == 0) {
            st->view = MC_ISL_VIEW_BAG;
            ev_sfx(out_ev, "click.wav");
            if (out_ev) out_ev->vibrate_ms = 18;
        } else if (btn == 1) {
            st->view = MC_ISL_VIEW_BUILD;
            ev_sfx(out_ev, "click.wav");
            if (out_ev) out_ev->vibrate_ms = 18;
        } else if (btn == 2) {
            interact_nearest_context(st, now_ms, out_ev);
        } else {
            commit_cur_to_slot(st);
            mc_island_save(st);
            st->view = MC_ISL_VIEW_MENU;
            ev_sfx(out_ev, "click.wav");
            if (out_ev) out_ev->vibrate_ms = 18;
        }
        return;
    }

    /* Map Viewport Tap -> Tap-to-Walk or Tap-to-Interact! */
    int wx = (int)st->cam_x + x;
    int wy = (int)st->cam_y + (y - MC_ISL_VIEW_Y);
    int tx = wx / MC_ISL_TILE_PX;
    int ty = wy / MC_ISL_TILE_PX;
    if (!in_bounds(tx, ty)) return;

    /* Check critter near tap */
    int ci = find_critter_at(st, tx, ty, 0);
    if (ci >= 0) {
        if (abs(st->cur.player_tx - st->critters[ci].tx) <= 1 &&
            abs(st->cur.player_ty - st->critters[ci].ty) <= 1) {
            st->path_len = 0; st->path_idx = 0; st->pending_act = 0;
            start_catch_minigame(st, ci, now_ms, out_ev);
            return;
        }
        st->pending_act = 2;
        st->pending_critter_idx = ci;
        st->pending_tx = st->critters[ci].tx;
        st->pending_ty = st->critters[ci].ty;
        compute_bfs_path(st, st->critters[ci].tx, st->critters[ci].ty, true);
        ev_sfx(out_ev, "click.wav");
        return;
    }

    /* Check interactive object or freshwater stream at tapped tile */
    uint8_t obj = st->cur.obj[ty][tx];
    uint8_t terr = st->cur.terrain[ty][tx];
    bool is_obj_target = (obj != MC_ISL_OBJ_NONE && obj != MC_ISL_OBJ_FLOWER_BUSH);
    bool is_stream_target = (terr == MC_ISL_TERR_STREAM);

    if (is_obj_target || is_stream_target) {
        if (abs(st->cur.player_tx - tx) <= 1 && abs(st->cur.player_ty - ty) <= 1) {
            st->path_len = 0; st->path_idx = 0; st->pending_act = 0;
            execute_tile_interact(st, tx, ty, now_ms, out_ev);
            return;
        }
        st->pending_act = is_obj_target ? 1 : 3;
        st->pending_tx = tx;
        st->pending_ty = ty;
        compute_bfs_path(st, tx, ty, true);
        ev_sfx(out_ev, "click.wav");
        return;
    }

    /* Otherwise walk to tapped land tile */
    st->pending_act = 0;
    if (is_walkable(&st->cur, tx, ty)) {
        compute_bfs_path(st, tx, ty, false);
        ev_sfx(out_ev, "click.wav");
    } else {
        /* Tapped ocean/unwalkable -> walk to closest shore tile toward tap */
        compute_bfs_path(st, tx, ty, true);
        ev_sfx(out_ev, "click.wav");
    }
}

void mc_island_handle_key(McIslandState *st, int key_id, uint64_t now_ms, McIslandEvents *out_ev) {
    if (!st) return;
    ev_clear(out_ev);

    if (st->view == MC_ISL_VIEW_MENU) {
        if (key_id == MC_ISL_KEY_MARK || key_id == MC_ISL_KEY_VOL_UP || key_id == MC_ISL_KEY_VOL_DOWN) {
            st->menu_sel = 1 - st->menu_sel;
            ev_sfx(out_ev, "click.wav");
        } else if (key_id == MC_ISL_KEY_REC) {
            mc_island_enter_mode(st, (McIslandMode)st->menu_sel, now_ms, out_ev);
        } else if (key_id == MC_ISL_KEY_STOP) {
            mc_island_save(st);
            ev_sfx(out_ev, "click.wav");
            if (out_ev) out_ev->request_exit_home = true;
        }
        return;
    }

    if (st->view == MC_ISL_VIEW_MINIGAME) {
        if (key_id == MC_ISL_KEY_REC) {
            trigger_minigame_catch(st, now_ms, out_ev);
        } else if (key_id == MC_ISL_KEY_STOP) {
            st->view = MC_ISL_VIEW_PLAY;
            ev_sfx(out_ev, "click.wav");
        }
        return;
    }

    if (st->view == MC_ISL_VIEW_BAG || st->view == MC_ISL_VIEW_BUILD) {
        if (key_id == MC_ISL_KEY_STOP || key_id == MC_ISL_KEY_MARK) {
            st->view = MC_ISL_VIEW_PLAY;
            ev_sfx(out_ev, "click.wav");
        }
        return;
    }

    if (st->view == MC_ISL_VIEW_RESULT) {
        if (key_id == MC_ISL_KEY_REC) {
            if (st->result_victory) {
                st->view = MC_ISL_VIEW_PLAY;
            } else {
                uint32_t seed = (uint32_t)(now_ms ^ xorshift32(&st->rng_state));
                mc_island_new_game(st, st->active_mode, seed, now_ms);
            }
            ev_sfx(out_ev, "click.wav");
        } else if (key_id == MC_ISL_KEY_STOP) {
            st->view = MC_ISL_VIEW_MENU;
            ev_sfx(out_ev, "click.wav");
        }
        return;
    }

    /* Main play view */
    if (key_id == MC_ISL_KEY_REC) {
        interact_nearest_context(st, now_ms, out_ev);
    } else if (key_id == MC_ISL_KEY_MARK) {
        st->view = MC_ISL_VIEW_BUILD;
        ev_sfx(out_ev, "click.wav");
    } else if (key_id == MC_ISL_KEY_STOP) {
        commit_cur_to_slot(st);
        mc_island_save(st);
        st->view = MC_ISL_VIEW_MENU;
        ev_sfx(out_ev, "click.wav");
    }
}

/* ============================================================================
 * Pure 320x320 Pixel Renderer (Cozy Warm Lighting, Campfire Glow & Rain)
 * ============================================================================ */
static inline uint32_t blend_px(uint32_t dst, uint32_t src, uint8_t alpha) {
    if (alpha == 0) return dst;
    if (alpha == 255) return src;
    uint32_t dr = (dst >> 16) & 0xFFu, dg = (dst >> 8) & 0xFFu, db = dst & 0xFFu;
    uint32_t sr = (src >> 16) & 0xFFu, sg = (src >> 8) & 0xFFu, sb = src & 0xFFu;
    uint32_t a = alpha, ia = 255u - alpha;
    uint32_t r = (sr * a + dr * ia) / 255u;
    uint32_t g = (sg * a + dg * ia) / 255u;
    uint32_t b = (sb * a + db * ia) / 255u;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static inline void put_px(uint32_t *fb, int x, int y, uint32_t col) {
    if ((unsigned)x >= MC_ISL_FB_W || (unsigned)y >= MC_ISL_FB_H) return;
    uint8_t a = (uint8_t)(col >> 24);
    if (a == 255) fb[y * MC_ISL_FB_W + x] = col;
    else if (a > 0) fb[y * MC_ISL_FB_W + x] = blend_px(fb[y * MC_ISL_FB_W + x], col, a);
}

static void fill_rect(uint32_t *fb, int x, int y, int w, int h, uint32_t col) {
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > MC_ISL_FB_W ? MC_ISL_FB_W : x + w;
    int y1 = y + h > MC_ISL_FB_H ? MC_ISL_FB_H : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    uint8_t a = (uint8_t)(col >> 24);
    for (int py = y0; py < y1; py++) {
        uint32_t *row = fb + py * MC_ISL_FB_W;
        if (a == 255) {
            for (int px = x0; px < x1; px++) row[px] = col;
        } else if (a > 0) {
            for (int px = x0; px < x1; px++) row[px] = blend_px(row[px], col, a);
        }
    }
}

static void fill_rect_clip(uint32_t *fb, int x, int y, int w, int h, uint32_t col,
                           int clip_y0, int clip_y1) {
    int y0 = y < clip_y0 ? clip_y0 : y;
    int y1 = y + h > clip_y1 ? clip_y1 : y + h;
    if (y0 >= y1) return;
    fill_rect(fb, x, y0, w, y1 - y0, col);
}

static void draw_wood_panel(uint32_t *fb, int x, int y, int w, int h,
                            uint32_t fill, uint32_t border, bool hi_gold) {
    uint32_t out_c = hi_gold ? C_GOLD : C_WOOD_OUT;
    /* Pixel-rounded corners */
    fill_rect(fb, x + 2, y, w - 4, h, out_c);
    fill_rect(fb, x, y + 2, w, h - 4, out_c);
    fill_rect(fb, x + 2, y + 2, w - 4, h - 4, border);
    fill_rect(fb, x + 4, y + 4, w - 8, h - 8, fill);
    /* Top sunlit bevel & bottom shadow */
    fill_rect(fb, x + 4, y + 4, w - 8, 2, blend_px(fill, 0xFFFFFFFFu, 70));
    fill_rect(fb, x + 4, y + h - 6, w - 8, 2, blend_px(fill, C_WOOD_OUT, 60));
}

static void draw_ellipse_shadow(uint32_t *fb, int cx, int cy, int rx, int ry, int clip_y0, int clip_y1) {
    for (int dy = -ry; dy <= ry; dy++) {
        int py = cy + dy;
        if (py < clip_y0 || py >= clip_y1) continue;
        for (int dx = -rx; dx <= rx; dx++) {
            if (dx * dx * ry * ry + dy * dy * rx * rx <= rx * rx * ry * ry) {
                put_px(fb, cx + dx, py, C_SHADOW);
            }
        }
    }
}

static void draw_spr16(uint32_t *fb, int spr_id, int x0, int y0, int scale,
                       bool flip_x, int clip_y0, int clip_y1) {
    if (spr_id < 0 || spr_id >= MC_ISL_SPR_COUNT) return;
    const uint32_t *sp = MC_ISLAND_SPRITES[spr_id];
    for (int sy = 0; sy < 16; sy++) {
        int dy = y0 + sy * scale;
        if (dy + scale <= clip_y0 || dy >= clip_y1) continue;
        for (int sx = 0; sx < 16; sx++) {
            int ssx = flip_x ? (15 - sx) : sx;
            uint32_t c = sp[sy * 16 + ssx];
            if ((c >> 24) == 0) continue;
            fill_rect_clip(fb, x0 + sx * scale, dy, scale, scale, c, clip_y0, clip_y1);
        }
    }
}

/* Crisp built-in 5x7 ASCII mini bitmap font for numbers & fallback labels */
static uint8_t ascii_row_5x7(char ch, int row) {
    static const uint8_t DIG[10][7] = {
        {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, /* 0 */
        {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}, /* 1 */
        {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}, /* 2 */
        {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}, /* 3 */
        {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, /* 4 */
        {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}, /* 5 */
        {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, /* 6 */
        {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}, /* 7 */
        {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, /* 8 */
        {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}, /* 9 */
    };
    if (ch >= '0' && ch <= '9') return DIG[ch - '0'][row];
    switch (ch) {
        case 'D': { static const uint8_t d[7]={0x1E,0x11,0x11,0x11,0x11,0x11,0x1E}; return d[row]; }
        case 'B': { static const uint8_t d[7]={0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}; return d[row]; }
        case 'S': { static const uint8_t d[7]={0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}; return d[row]; }
        case 'C': { static const uint8_t d[7]={0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}; return d[row]; }
        case 'M': { static const uint8_t d[7]={0x11,0x1B,0x15,0x11,0x11,0x11,0x11}; return d[row]; }
        case 'N': { static const uint8_t d[7]={0x11,0x19,0x15,0x13,0x11,0x11,0x11}; return d[row]; }
        case 'G': { static const uint8_t d[7]={0x0E,0x11,0x10,0x17,0x11,0x11,0x0E}; return d[row]; }
        case 'O': { static const uint8_t d[7]={0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}; return d[row]; }
        case 'K': { static const uint8_t d[7]={0x11,0x12,0x14,0x18,0x14,0x12,0x11}; return d[row]; }
        case 'X': case 'x': { static const uint8_t d[7]={0x00,0x11,0x0A,0x04,0x0A,0x11,0x00}; return d[row]; }
        case '+': { static const uint8_t d[7]={0x00,0x04,0x04,0x1F,0x04,0x04,0x00}; return d[row]; }
        case '-': { static const uint8_t d[7]={0x00,0x00,0x00,0x1F,0x00,0x00,0x00}; return d[row]; }
        case '/': { static const uint8_t d[7]={0x01,0x02,0x02,0x04,0x08,0x08,0x10}; return d[row]; }
        case '!': { static const uint8_t d[7]={0x04,0x04,0x04,0x04,0x04,0x00,0x04}; return d[row]; }
        case '.': { static const uint8_t d[7]={0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}; return d[row]; }
        default: return 0;
    }
}

static void draw_mini_ascii(uint32_t *fb, int x, int y, const char *s, uint32_t col,
                            int scale, bool centered) {
    if (!s || !s[0]) return;
    int len = (int)strlen(s);
    int total_w = len * 6 * scale - scale;
    int sx = centered ? (x - total_w / 2) : x;
    for (int i = 0; i < len; i++) {
        for (int r = 0; r < 7; r++) {
            uint8_t bits = ascii_row_5x7(s[i], r);
            for (int c = 0; c < 5; c++) {
                if (bits & (1u << (4 - c))) {
                    fill_rect(fb, sx + c * scale + 1, y + r * scale + 1, scale, scale, 0xA01A1008u);
                    fill_rect(fb, sx + c * scale, y + r * scale, scale, scale, col);
                }
            }
        }
        sx += 6 * scale;
    }
}

static void draw_label(const McIslandState *st, uint32_t *fb, int x, int y,
                       const char *zh, const char *ascii_fallback,
                       uint32_t col, int tier, bool centered) {
    if (st->text_fn && zh && zh[0]) {
        st->text_fn(fb, x, y, zh, col, tier, centered, st->text_user);
    } else if (ascii_fallback && ascii_fallback[0]) {
        int sc = (tier >= 2) ? 3 : 2;
        draw_mini_ascii(fb, x, y + 3, ascii_fallback, col, sc, centered);
    }
}

static int obj_to_sprite(uint8_t obj, uint64_t now_ms) {
    switch (obj) {
        case MC_ISL_OBJ_PALM_TREE:    return MC_ISL_SPR_PALM_TREE;
        case MC_ISL_OBJ_FRUIT_TREE:   return MC_ISL_SPR_FRUIT_TREE;
        case MC_ISL_OBJ_WOOD_PILE:    return MC_ISL_SPR_WOOD_PILE;
        case MC_ISL_OBJ_STONE_ORE:    return MC_ISL_SPR_STONE_ORE;
        case MC_ISL_OBJ_SHELL_BOTTLE: return MC_ISL_SPR_SHELL_BOTTLE;
        case MC_ISL_OBJ_FLOWER_BUSH:  return MC_ISL_SPR_FLOWER_BUSH;
        case MC_ISL_OBJ_CAMPFIRE_OFF: return MC_ISL_SPR_FIRE_OFF;
        case MC_ISL_OBJ_CAMPFIRE_ON:  return ((now_ms / 240u) & 1u) ? MC_ISL_SPR_FIRE_ON_1 : MC_ISL_SPR_FIRE_ON_0;
        case MC_ISL_OBJ_SHELTER:      return MC_ISL_SPR_SHELTER;
        case MC_ISL_OBJ_CABIN:        return MC_ISL_SPR_CABIN;
        case MC_ISL_OBJ_RAFT:         return MC_ISL_SPR_RAFT;
        case MC_ISL_OBJ_AIRDROP:      return MC_ISL_SPR_AIRDROP;
        default:                      return -1;
    }
}

static void render_map_viewport(const McIslandState *st, uint32_t *fb, uint64_t now_ms,
                                int view_y, int view_h) {
    int cam_ix = (int)st->cam_x;
    int cam_iy = (int)st->cam_y;
    int water_frame = (int)((now_ms / 520u) & 1u);
    int clip_y0 = view_y;
    int clip_y1 = view_y + view_h;

    /* 1. Terrain tiles (32x32 each) + subtle shoreline edge highlight */
    int tx0 = clamp_i(cam_ix / MC_ISL_TILE_PX, 0, MC_ISL_MAP_W - 1);
    int tx1 = clamp_i((cam_ix + MC_ISL_FB_W) / MC_ISL_TILE_PX + 1, 0, MC_ISL_MAP_W - 1);
    int ty0 = clamp_i(cam_iy / MC_ISL_TILE_PX, 0, MC_ISL_MAP_H - 1);
    int ty1 = clamp_i((cam_iy + view_h) / MC_ISL_TILE_PX + 1, 0, MC_ISL_MAP_H - 1);

    for (int ty = ty0; ty <= ty1; ty++) {
        for (int tx = tx0; tx <= tx1; tx++) {
            uint8_t t = st->cur.terrain[ty][tx];
            int sx = tx * MC_ISL_TILE_PX - cam_ix;
            int sy = view_y + ty * MC_ISL_TILE_PX - cam_iy;
            int spr = MC_ISL_SPR_GRASS;
            if (t == MC_ISL_TERR_DEEP_WATER) spr = water_frame ? MC_ISL_SPR_WATER_DEEP_1 : MC_ISL_SPR_WATER_DEEP_0;
            else if (t == MC_ISL_TERR_SHALLOW_WATER) spr = MC_ISL_SPR_WATER_SHALLOW;
            else if (t == MC_ISL_TERR_SAND) spr = MC_ISL_SPR_SAND;
            else if (t == MC_ISL_TERR_GRASS) spr = MC_ISL_SPR_GRASS;
            else if (t == MC_ISL_TERR_GRASS_FLOWER) spr = MC_ISL_SPR_GRASS_FLOWER;
            else if (t == MC_ISL_TERR_STREAM) spr = MC_ISL_SPR_STREAM;
            else if (t == MC_ISL_TERR_ROCK_SLOPE) spr = MC_ISL_SPR_ROCK_SLOPE;
            draw_spr16(fb, spr, sx, sy, 2, false, clip_y0, clip_y1);

            /* Cozy seafoam edge where shallow water meets sand/land */
            if (t == MC_ISL_TERR_SHALLOW_WATER) {
                uint32_t foam = water_frame ? 0xD8E8FCFFu : 0xB8D8F8FFu;
                if (in_bounds(tx, ty - 1) && is_land_terrain(st->cur.terrain[ty - 1][tx])) {
                    fill_rect_clip(fb, sx, sy, MC_ISL_TILE_PX, 2, foam, clip_y0, clip_y1);
                }
                if (in_bounds(tx, ty + 1) && is_land_terrain(st->cur.terrain[ty + 1][tx])) {
                    fill_rect_clip(fb, sx, sy + MC_ISL_TILE_PX - 2, MC_ISL_TILE_PX, 2, foam, clip_y0, clip_y1);
                }
                if (in_bounds(tx - 1, ty) && is_land_terrain(st->cur.terrain[ty][tx - 1])) {
                    fill_rect_clip(fb, sx, sy, 2, MC_ISL_TILE_PX, foam, clip_y0, clip_y1);
                }
                if (in_bounds(tx + 1, ty) && is_land_terrain(st->cur.terrain[ty][tx + 1])) {
                    fill_rect_clip(fb, sx + MC_ISL_TILE_PX - 2, sy, 2, MC_ISL_TILE_PX, foam, clip_y0, clip_y1);
                }
            }
        }
    }

    /* 2. Walk target subtle destination marker */
    if (st->path_len > 0 && st->path_idx < st->path_len) {
        int gx = st->path_x[st->path_len - 1] * MC_ISL_TILE_PX - cam_ix;
        int gy = view_y + st->path_y[st->path_len - 1] * MC_ISL_TILE_PX - cam_iy;
        uint32_t ring = ((now_ms / 250u) & 1u) ? 0xAAFFF088u : 0x66FFF088u;
        fill_rect_clip(fb, gx + 4, gy + 4, 24, 2, ring, clip_y0, clip_y1);
        fill_rect_clip(fb, gx + 4, gy + 26, 24, 2, ring, clip_y0, clip_y1);
        fill_rect_clip(fb, gx + 4, gy + 4, 2, 24, ring, clip_y0, clip_y1);
        fill_rect_clip(fb, gx + 26, gy + 4, 2, 24, ring, clip_y0, clip_y1);
    }

    /* 3. Row-sorted Objects + Player + Critters for natural 2.5D top-down depth */
    int p_row = clamp_i((int)(st->py_f + 0.5f), 0, MC_ISL_MAP_H - 1);
    for (int ty = ty0; ty <= ty1; ty++) {
        /* Static objects in this row */
        for (int tx = tx0; tx <= tx1; tx++) {
            uint8_t o = st->cur.obj[ty][tx];
            if (o == MC_ISL_OBJ_NONE) continue;
            if (st->airdrop_anim && o == MC_ISL_OBJ_AIRDROP &&
                tx == st->airdrop_tx && ty == st->airdrop_ty) {
                continue; /* Drawn later with sky parachute drop offset */
            }
            int spr = obj_to_sprite(o, now_ms);
            if (spr < 0) continue;
            int sx = tx * MC_ISL_TILE_PX - cam_ix;
            int sy = view_y + ty * MC_ISL_TILE_PX - cam_iy;
            if (o != MC_ISL_OBJ_RAFT && o != MC_ISL_OBJ_FLOWER_BUSH && o != MC_ISL_OBJ_SHELL_BOTTLE) {
                draw_ellipse_shadow(fb, sx + 16, sy + 28, 11, 4, clip_y0, clip_y1);
            }
            int bob = (o == MC_ISL_OBJ_RAFT) ? (int)((now_ms / 480u) & 1u) : 0;
            draw_spr16(fb, spr, sx, sy + bob, 2, false, clip_y0, clip_y1);
        }

        /* Active critters in this row */
        for (int i = 0; i < st->critter_count; i++) {
            const McIslandCritter *c = &st->critters[i];
            if (!c->active) continue;
            int cr = clamp_i((int)(c->y_f + 0.5f), 0, MC_ISL_MAP_H - 1);
            if (cr != ty) continue;
            int sx = (int)(c->x_f * (float)MC_ISL_TILE_PX) - cam_ix;
            int sy = view_y + (int)(c->y_f * (float)MC_ISL_TILE_PX) - cam_iy;
            if (c->kind == MC_ISL_CRITTER_FISH) {
                int fsp = ((now_ms / 420u + (uint64_t)i) & 1u)
                    ? MC_ISL_SPR_FISH_SPOT_1 : MC_ISL_SPR_FISH_SPOT_0;
                draw_spr16(fb, fsp, sx, sy, 2, false, clip_y0, clip_y1);
            } else {
                draw_ellipse_shadow(fb, sx + 16, sy + 27, 10, 3, clip_y0, clip_y1);
                int hop = (c->move_start_ms > 0) ? -2 : (int)((now_ms / 600u + (uint64_t)i) & 1u);
                draw_spr16(fb, MC_ISL_SPR_CRAB, sx, sy + hop, 2, false, clip_y0, clip_y1);
            }
        }

        /* Player explorer in this row */
        if (ty == p_row) {
            int sx = (int)(st->px_f * (float)MC_ISL_TILE_PX) - cam_ix;
            int sy = view_y + (int)(st->py_f * (float)MC_ISL_TILE_PX) - cam_iy;
            draw_ellipse_shadow(fb, sx + 16, sy + 29, 10, 4, clip_y0, clip_y1);
            bool walk_fr = st->stepping && (((now_ms / 130u) & 1u) != 0);
            int idle_bob = (!st->stepping && ((now_ms / 520u) & 1u)) ? -1 : 0;
            draw_spr16(fb, walk_fr ? MC_ISL_SPR_PLAYER_WALK : MC_ISL_SPR_PLAYER_IDLE,
                       sx, sy - 2 + idle_bob, 2, st->facing_left, clip_y0, clip_y1);
        }
    }

    /* 4. Animated sky-dropping Learning Airdrop Crate */
    if (st->airdrop_anim) {
        float t = clamp_f((float)(now_ms - st->airdrop_start_ms) / 1200.0f, 0.0f, 1.0f);
        int sx = st->airdrop_tx * MC_ISL_TILE_PX - cam_ix + (int)(sinf(t * 9.0f) * 8.0f * (1.0f - t));
        int dst_y = view_y + st->airdrop_ty * MC_ISL_TILE_PX - cam_iy;
        int sy = dst_y - (int)((1.0f - t) * 140.0f);
        draw_ellipse_shadow(fb, st->airdrop_tx * MC_ISL_TILE_PX - cam_ix + 16, dst_y + 28,
                            (int)(4 + 8 * t), (int)(2 + 2 * t), clip_y0, clip_y1);
        draw_spr16(fb, MC_ISL_SPR_AIRDROP, sx, sy, 2, false, clip_y0, clip_y1);
    }

    /* 5. Day/Dusk/Night Atmospheric Lighting + Warm Campfire & Cabin Glow! */
    float phase = (float)st->cur.day_ms / (float)MC_ISL_DAY_MS;
    float night_k = 0.0f;
    float dusk_k = 0.0f;
    if (phase >= 0.54f && phase < 0.72f) {
        float u = (phase - 0.54f) / 0.18f;
        dusk_k = sinf(u * (float)M_PI);
        if (u > 0.55f) night_k = (u - 0.55f) / 0.45f * 0.75f;
    } else if (phase >= 0.72f && phase < 0.92f) {
        night_k = 1.0f;
    } else if (phase >= 0.92f) {
        float u = (phase - 0.92f) / 0.08f;
        night_k = 1.0f - u;
        dusk_k = sinf(u * (float)M_PI) * 0.55f;
    }
    /* Creative mode keeps night super soft and pleasant */
    if (st->active_mode == MC_ISL_MODE_CREATIVE) {
        night_k *= 0.42f;
    }

    if (dusk_k > 0.02f) {
        fill_rect(fb, 0, view_y, MC_ISL_FB_W, view_h,
                  ((uint32_t)(dusk_k * 46.0f) << 24) | (C_DUSK_TINT & 0x00FFFFFFu));
    }

    if (night_k > 0.02f) {
        /* Gather warm point lights (lit campfires + cozy cabin windows) */
        int lx[16], ly[16], lr[16], ln = 0;
        float flicker = 1.0f + 0.05f * sinf((float)now_ms * 0.012f);
        for (int ty = 0; ty < MC_ISL_MAP_H && ln < 16; ty++) {
            for (int tx = 0; tx < MC_ISL_MAP_W && ln < 16; tx++) {
                uint8_t o = st->cur.obj[ty][tx];
                if (o == MC_ISL_OBJ_CAMPFIRE_ON || o == MC_ISL_OBJ_CABIN) {
                    int px = tx * MC_ISL_TILE_PX + 16 - cam_ix;
                    int py = view_y + ty * MC_ISL_TILE_PX + 16 - cam_iy;
                    if (px < -100 || px > MC_ISL_FB_W + 100 || py < view_y - 100 || py > clip_y1 + 100) continue;
                    lx[ln] = px;
                    ly[ln] = py;
                    lr[ln] = (o == MC_ISL_OBJ_CAMPFIRE_ON) ? (int)(92.0f * flicker) : 66;
                    ln++;
                }
            }
        }

        uint8_t max_dark = (uint8_t)(night_k * 158.0f);
        for (int py = clip_y0; py < clip_y1; py++) {
            uint32_t *row = fb + py * MC_ISL_FB_W;
            for (int px = 0; px < MC_ISL_FB_W; px++) {
                float lit = 0.0f;
                for (int i = 0; i < ln; i++) {
                    int dx = px - lx[i], dy = py - ly[i];
                    int r = lr[i];
                    int d2 = dx * dx + dy * dy;
                    if (d2 < r * r) {
                        float f = 1.0f - sqrtf((float)d2) / (float)r;
                        float g = f * f;
                        if (g > lit) lit = g;
                    }
                }
                uint8_t dark_a = (uint8_t)((float)max_dark * (1.0f - clamp_f(lit * 1.25f, 0.0f, 1.0f)));
                uint32_t c = row[px];
                if (dark_a > 0) c = blend_px(c, C_NIGHT_TINT, dark_a);
                if (lit > 0.04f) {
                    uint8_t warm_a = (uint8_t)(lit * 124.0f * night_k);
                    c = blend_px(c, 0xFFFFB842u, warm_a);
                }
                row[px] = c;
            }
        }

        /* Twinkling golden fireflies / night sparkles */
        for (int i = 0; i < 8; i++) {
            int fx = (int)(((i * 73 + (int)(now_ms / 180u)) % 300) + 10);
            int fy = view_y + ((i * 47 + 19) % (view_h - 24)) + 12;
            if (((now_ms / 340u + (uint64_t)i) % 3u) != 0u) {
                fill_rect(fb, fx, fy, 2, 2, 0xCCFFF288u);
            }
        }
    }

    /* 6. Gentle Tropical Rain Shower */
    if (st->cur.weather == MC_ISL_WEATHER_RAIN) {
        fill_rect(fb, 0, view_y, MC_ISL_FB_W, view_h, 0x26386488u);
        int fall = (int)((now_ms / 16u) % 240u);
        for (int i = 0; i < 28; i++) {
            int rx = (i * 37 + fall / 2) % MC_ISL_FB_W;
            int ry = view_y + ((i * 53 + fall * 2) % view_h);
            for (int k = 0; k < 6; k++) {
                int px = rx - k / 2;
                int py = ry + k;
                if (py >= clip_y0 && py < clip_y1) {
                    put_px(fb, px, py, (k < 2) ? 0xC0D8F4FFu : 0x808CCEF8u);
                }
            }
        }
    }

    /* 7. Sparkle / Woodchip / Firework Particles */
    for (int i = 0; i < MC_ISL_MAX_PARTICLES; i++) {
        const McIslandParticle *p = &st->particles[i];
        if (!p->active) continue;
        int px = (int)p->x - cam_ix;
        int py = view_y + (int)p->y - cam_iy;
        if (py >= clip_y0 && py < clip_y1 - 3) {
            fill_rect(fb, px - 1, py - 1, 4, 4, C_WOOD_OUT);
            fill_rect(fb, px, py, 3, 3, p->color);
        }
    }
}

static void draw_meter_bar(uint32_t *fb, int x, int y, int w, int h, int val_0_100,
                           uint32_t fill_col, int icon_spr) {
    draw_spr16(fb, icon_spr, x, y + (h - 16) / 2, 1, false, 0, MC_ISL_FB_H);
    int bx = x + 18;
    int bw = w - 18;
    fill_rect(fb, bx, y + 3, bw, h - 6, C_WOOD_OUT);
    fill_rect(fb, bx + 2, y + 5, bw - 4, h - 10, 0xFF332016u);
    int fw = ((bw - 4) * clamp_i(val_0_100, 0, 100)) / 100;
    if (fw > 0) {
        fill_rect(fb, bx + 2, y + 5, fw, h - 10, fill_col);
        fill_rect(fb, bx + 2, y + 5, fw, 2, blend_px(fill_col, 0xFFFFFFFFu, 85));
    }
}

static void render_top_hud(const McIslandState *st, uint32_t *fb, uint64_t now_ms) {
    fill_rect(fb, 0, 0, MC_ISL_FB_W, MC_ISL_HUD_H, C_WOOD_OUT);
    fill_rect(fb, 0, 0, MC_ISL_FB_W, MC_ISL_HUD_H - 2, C_HUD_BG);
    fill_rect(fb, 2, 2, MC_ISL_FB_W - 4, MC_ISL_HUD_H - 6, C_HUD_INNER);

    /* Day badge + sun/moon dot */
    uint32_t sky_dot = mc_island_is_night(st) ? C_GOLD : (st->cur.weather == MC_ISL_WEATHER_RAIN ? C_CYAN : 0xFFFFDE48u);
    fill_rect(fb, 7, 11, 12, 12, C_WOOD_OUT);
    fill_rect(fb, 9, 13, 8, 8, sky_dot);
    char dbuf[16];
    snprintf(dbuf, sizeof(dbuf), "D%d", st->cur.day);
    draw_mini_ascii(fb, 22, 11, dbuf, C_CREAM, 2, false);

    if (st->active_mode == MC_ISL_MODE_SURVIVAL) {
        uint32_t fcol = (st->cur.food < 30 && ((now_ms / 300u) & 1u)) ? C_RED : C_ORANGE;
        uint32_t wcol = (st->cur.water < 30 && ((now_ms / 300u) & 1u)) ? C_RED : C_BLUE;
        uint32_t ecol = (st->cur.energy < 30) ? C_RED : C_GREEN_LT;
        draw_meter_bar(fb, 58,  7, 66, 20, st->cur.food,   fcol, MC_ISL_SPR_ICON_FISH_COOKED);
        draw_meter_bar(fb, 126, 7, 66, 20, st->cur.water,  wcol, MC_ISL_SPR_ICON_WATER);
        draw_meter_bar(fb, 194, 7, 66, 20, st->cur.energy, ecol, MC_ISL_SPR_ICON_ENERGY);
    } else {
        /* Peaceful creative mode shows quick wood / stone / fruit counts + New Island pill */
        char cnt[12];
        draw_spr16(fb, MC_ISL_SPR_ICON_WOOD, 62, 10, 1, false, 0, MC_ISL_FB_H);
        snprintf(cnt, sizeof(cnt), "%d", st->cur.inv.wood);
        draw_mini_ascii(fb, 81, 11, cnt, C_CREAM, 2, false);

        draw_spr16(fb, MC_ISL_SPR_ICON_STONE, 112, 10, 1, false, 0, MC_ISL_FB_H);
        snprintf(cnt, sizeof(cnt), "%d", st->cur.inv.stone);
        draw_mini_ascii(fb, 131, 11, cnt, C_CREAM, 2, false);

        draw_spr16(fb, MC_ISL_SPR_ICON_FRUIT, 158, 10, 1, false, 0, MC_ISL_FB_H);
        snprintf(cnt, sizeof(cnt), "%d", st->cur.inv.fruit);
        draw_mini_ascii(fb, 177, 11, cnt, C_CREAM, 2, false);

        draw_wood_panel(fb, 204, 4, 54, 26, C_GREEN, C_WOOD_MID, false);
        draw_mini_ascii(fb, 231, 10, "NEW", C_CREAM, 2, true);
    }

    /* Right Menu button */
    draw_wood_panel(fb, 264, 4, 52, 26, C_PARCH_DARK, C_WOOD_MID, false);
    if (st->text_fn) {
        draw_label(st, fb, 290, 7, "菜单", "M", C_INK, 0, true);
    } else {
        draw_mini_ascii(fb, 290, 10, "M", C_INK, 2, true);
    }
}

static int get_context_interact_sprite(const McIslandState *st, uint64_t now_ms) {
    int px = st->cur.player_tx, py = st->cur.player_ty;
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            int tx = px + dx, ty = py + dy;
            if (in_bounds(tx, ty) && st->cur.obj[ty][tx] == MC_ISL_OBJ_AIRDROP) {
                return MC_ISL_SPR_AIRDROP;
            }
        }
    }
    int ci = find_critter_at(st, px, py, 1);
    if (ci >= 0) {
        return (st->critters[ci].kind == MC_ISL_CRITTER_FISH)
            ? MC_ISL_SPR_ICON_FISH_RAW : MC_ISL_SPR_ICON_CRAB;
    }
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            if (dx == 0 && dy == 0) continue;
            int tx = px + dx, ty = py + dy;
            if (!in_bounds(tx, ty)) continue;
            uint8_t o = st->cur.obj[ty][tx];
            if (o != MC_ISL_OBJ_NONE && o != MC_ISL_OBJ_FLOWER_BUSH) {
                return obj_to_sprite(o, now_ms);
            }
        }
    }
    for (int dy = -1; dy <= 1; dy++) {
        for (int dx = -1; dx <= 1; dx++) {
            int tx = px + dx, ty = py + dy;
            if (in_bounds(tx, ty) && st->cur.terrain[ty][tx] == MC_ISL_TERR_STREAM) {
                return MC_ISL_SPR_ICON_WATER;
            }
        }
    }
    return MC_ISL_SPR_PALM_TREE;
}

static void render_bottom_bar(const McIslandState *st, uint32_t *fb, uint64_t now_ms) {
    fill_rect(fb, 0, MC_ISL_BAR_Y, MC_ISL_FB_W, MC_ISL_BAR_H, C_WOOD_OUT);
    fill_rect(fb, 0, MC_ISL_BAR_Y + 2, MC_ISL_FB_W, MC_ISL_BAR_H - 2, C_HUD_BG);

    bool alert_airdrop = mc_island_can_request_airdrop(st) && (((now_ms / 350u) & 1u) != 0);
    int ctx_spr = get_context_interact_sprite(st, now_ms);

    const int sprs[4] = {
        alert_airdrop ? MC_ISL_SPR_AIRDROP : MC_ISL_SPR_ICON_FISH_COOKED,
        MC_ISL_SPR_ICON_HAMMER,
        ctx_spr,
        MC_ISL_SPR_CABIN,
    };
    const char *zh_labels[4] = { "背包", "建造", "互动", "模式" };
    const char *en_labels[4] = { "BAG", "BLD", "GO!", "MOD" };

    for (int i = 0; i < 4; i++) {
        int bx = 4 + i * 79;
        int by = MC_ISL_BAR_Y + 3;
        int bw = 75;
        int bh = 56;
        bool highlight = (i == 2) || (i == 0 && alert_airdrop);
        uint32_t bg = (i == 2) ? 0xFF68BE52u : ((i == 0 && alert_airdrop) ? C_ORANGE : C_PARCH_BG);
        draw_wood_panel(fb, bx, by, bw, bh, bg, C_WOOD_MID, highlight);
        draw_spr16(fb, sprs[i], bx + (bw - 32) / 2, by + 2, 2, false, 0, MC_ISL_FB_H);
        if (st->text_fn) {
            draw_label(st, fb, bx + bw / 2, by + 34, zh_labels[i], en_labels[i],
                       (i == 2) ? C_CREAM : C_INK, 0, true);
        } else {
            draw_mini_ascii(fb, bx + bw / 2, by + 39, en_labels[i],
                            (i == 2) ? C_CREAM : C_INK, 2, true);
        }
    }
}

static void render_toast_banner(const McIslandState *st, uint32_t *fb, uint64_t now_ms) {
    if (!st->toast[0] || now_ms >= st->toast_until_ms) return;
    if (!st->text_fn) return;
    draw_wood_panel(fb, 14, MC_ISL_VIEW_Y + 6, MC_ISL_FB_W - 28, 34, 0xE83E2618u, C_WOOD_HI, true);
    draw_label(st, fb, MC_ISL_FB_W / 2, MC_ISL_VIEW_Y + 11, st->toast, NULL, C_CREAM, 0, true);
}

static void render_menu_overlay(const McIslandState *st, uint32_t *fb, uint64_t now_ms) {
    /* Soft warm sunlit scrim over real island background */
    fill_rect(fb, 0, 0, MC_ISL_FB_W, MC_ISL_FB_H, 0x60261A10u);

    /* Title wooden banner */
    draw_wood_panel(fb, 16, 12, 288, 62, C_PARCH_BG, C_WOOD_MID, true);
    draw_spr16(fb, MC_ISL_SPR_PLAYER_IDLE, 24, 24, 2, false, 0, MC_ISL_FB_H);
    draw_spr16(fb, MC_ISL_SPR_CRAB, 264, 26, 2, false, 0, MC_ISL_FB_H);
    draw_label(st, fb, 160, 26, "荒岛露营冒险", "ISLAND", C_INK, 1, true);

    /* Card 1: Survival Mode */
    bool s_sel = (st->menu_sel == 0);
    draw_wood_panel(fb, 20, 84, 280, 82, 0xFFFFE6B8u, C_ORANGE, s_sel);
    draw_spr16(fb, ((now_ms / 280u) & 1u) ? MC_ISL_SPR_FIRE_ON_1 : MC_ISL_SPR_FIRE_ON_0,
               32, 108, 2, false, 0, MC_ISL_FB_H);
    draw_spr16(fb, MC_ISL_SPR_ICON_FISH_COOKED, 254, 108, 2, false, 0, MC_ISL_FB_H);
    draw_label(st, fb, 160, 96, "生存模式", "SURV", C_INK, 1, true);
    char ssub[48];
    snprintf(ssub, sizeof(ssub), "昼夜求生 最高%d天", st->best_days);
    char ssub_en[20];
    snprintf(ssub_en, sizeof(ssub_en), "BEST D%d", st->best_days);
    draw_label(st, fb, 160, 132, ssub, ssub_en, 0xFF8C3B18u, 0, true);

    /* Card 2: Peaceful Building Mode */
    bool c_sel = (st->menu_sel == 1);
    draw_wood_panel(fb, 20, 176, 280, 82, 0xFFE6F8CCu, C_GREEN, c_sel);
    draw_spr16(fb, MC_ISL_SPR_CABIN, 32, 200, 2, false, 0, MC_ISL_FB_H);
    draw_spr16(fb, MC_ISL_SPR_FLOWER_BUSH, 254, 200, 2, false, 0, MC_ISL_FB_H);
    draw_label(st, fb, 160, 188, "建造模式", "BUILD", C_INK, 1, true);
    draw_label(st, fb, 160, 224, "和平探索 自由建岛", "FREE", 0xFF2D6E2Cu, 0, true);

    /* Bottom buttons: New Random Island | Home */
    draw_wood_panel(fb, 20, 268, 138, 44, C_PARCH_BG, C_WOOD_MID, false);
    draw_spr16(fb, MC_ISL_SPR_PALM_TREE, 28, 274, 2, false, 0, MC_ISL_FB_H);
    draw_label(st, fb, 104, 278, "新小岛", "NEW", C_INK, 0, true);

    draw_wood_panel(fb, 166, 268, 134, 44, C_PARCH_DARK, C_WOOD_MID, false);
    draw_label(st, fb, 233, 278, "回主页", "HOME", C_INK, 0, true);
}

static void render_bag_overlay(const McIslandState *st, uint32_t *fb, uint64_t now_ms) {
    fill_rect(fb, 0, MC_ISL_VIEW_Y, MC_ISL_FB_W, MC_ISL_VIEW_H, 0x8020140Cu);
    draw_wood_panel(fb, 16, 42, 288, 212, C_PARCH_BG, C_WOOD_MID, true);
    draw_label(st, fb, 144, 50, "背包与吃喝", "BAG", C_INK, 0, true);
    draw_wood_panel(fb, 264, 48, 32, 28, C_RED, C_WOOD_OUT, false);
    draw_mini_ascii(fb, 280, 55, "X", C_CREAM, 2, true);

    /* 3 big consume cards */
    const int ispr[3] = { MC_ISL_SPR_ICON_FISH_COOKED, MC_ISL_SPR_ICON_FRUIT, MC_ISL_SPR_ICON_WATER };
    const int icnt[3] = { st->cur.inv.fish_cooked, st->cur.inv.fruit, st->cur.inv.water_bottle };
    const char *inm[3] = { "吃烤鱼", "吃红果", "喝淡水" };
    for (int i = 0; i < 3; i++) {
        int cx = 24 + i * 92;
        draw_wood_panel(fb, cx, 84, 86, 64, icnt[i] > 0 ? 0xFFFFF4D6u : C_PARCH_DARK, C_WOOD_MID, icnt[i] > 0);
        draw_spr16(fb, ispr[i], cx + 8, 92, 2, false, 0, MC_ISL_FB_H);
        char nb[12];
        snprintf(nb, sizeof(nb), "x%d", icnt[i]);
        draw_mini_ascii(fb, cx + 46, 102, nb, C_INK, 2, false);
        draw_label(st, fb, cx + 43, 122, inm[i], NULL, C_INK, 0, true);
    }

    /* Row 2: Left = Roast Fish/Crab; Right = Learning Airdrop */
    bool can_roast = mc_island_has_nearby_fire(st) && (st->cur.inv.fish_raw > 0 || st->cur.inv.crab_raw > 0);
    draw_wood_panel(fb, 24, 156, 132, 46, can_roast ? C_ORANGE : C_PARCH_DARK, C_WOOD_MID, can_roast);
    draw_spr16(fb, MC_ISL_SPR_FIRE_ON_0, 30, 163, 2, false, 0, MC_ISL_FB_H);
    draw_label(st, fb, 106, 167, "烤鱼蟹", "COOK", can_roast ? C_CREAM : C_INK, 0, true);

    bool can_drop = mc_island_can_request_airdrop(st);
    uint32_t dcol = can_drop ? (((now_ms / 320u) & 1u) ? C_GREEN : C_GOLD) : C_PARCH_DARK;
    draw_wood_panel(fb, 164, 156, 132, 46, dcol, C_WOOD_MID, can_drop);
    draw_spr16(fb, MC_ISL_SPR_AIRDROP, 170, 163, 2, false, 0, MC_ISL_FB_H);
    draw_label(st, fb, 246, 167, "学习空投", "DROP", can_drop ? C_INK : 0xFF7A6648u, 0, true);

    /* Bottom material strip: wood, stone, leaf, raw fish, raw crab */
    const int mspr[5] = { MC_ISL_SPR_ICON_WOOD, MC_ISL_SPR_ICON_STONE, MC_ISL_SPR_ICON_LEAF,
                          MC_ISL_SPR_ICON_FISH_RAW, MC_ISL_SPR_ICON_CRAB };
    const int mcnt[5] = { st->cur.inv.wood, st->cur.inv.stone, st->cur.inv.leaf,
                          st->cur.inv.fish_raw, st->cur.inv.crab_raw };
    for (int i = 0; i < 5; i++) {
        int mx = 26 + i * 54;
        draw_spr16(fb, mspr[i], mx, 214, 1, false, 0, MC_ISL_FB_H);
        char b[16];
        snprintf(b, sizeof(b), "%d", mcnt[i]);
        draw_mini_ascii(fb, mx + 19, 215, b, C_INK, 2, false);
    }
}

static void render_build_overlay(const McIslandState *st, uint32_t *fb) {
    fill_rect(fb, 0, MC_ISL_VIEW_Y, MC_ISL_FB_W, MC_ISL_VIEW_H, 0x8020140Cu);
    draw_wood_panel(fb, 14, 40, 292, 216, C_PARCH_BG, C_WOOD_MID, true);
    draw_label(st, fb, 140, 48,
               (st->active_mode == MC_ISL_MODE_CREATIVE) ? "自由建造 (和平)" : "营地建造",
               "BUILD", C_INK, 0, true);
    draw_wood_panel(fb, 266, 46, 32, 28, C_RED, C_WOOD_OUT, false);
    draw_mini_ascii(fb, 282, 53, "X", C_CREAM, 2, true);

    for (int i = 0; i < MC_ISL_BUILD_COUNT; i++) {
        int col = i % 3;
        int row = i / 3;
        int cx = 22 + col * 92;
        int cy = 78 + row * 85;
        bool ok = can_afford_recipe(st, i);
        draw_wood_panel(fb, cx, cy, 88, 80, ok ? 0xFFE9F8D2u : C_PARCH_DARK,
                        ok ? C_GREEN : C_WOOD_MID, ok);
        draw_spr16(fb, RECIPES[i].spr_id, cx + 28, cy + 6, 2, false, 0, MC_ISL_FB_H);
        draw_label(st, fb, cx + 44, cy + 36, RECIPES[i].name, NULL, C_INK, 0, true);

        /* Compact material cost icons */
        int rx = cx + 8;
        int ry = cy + 60;
        if (st->active_mode == MC_ISL_MODE_CREATIVE) {
            draw_mini_ascii(fb, cx + 44, ry + 1, "OK", C_GREEN, 2, true);
        } else {
            const BuildRecipe *r = &RECIPES[i];
            if (r->wood > 0) {
                draw_spr16(fb, MC_ISL_SPR_ICON_WOOD, rx, ry - 2, 1, false, 0, MC_ISL_FB_H);
                char b[16]; snprintf(b, sizeof(b), "%d", r->wood);
                draw_mini_ascii(fb, rx + 17, ry + 1, b, C_INK, 1, false);
                rx += 34;
            }
            if (r->stone > 0) {
                draw_spr16(fb, MC_ISL_SPR_ICON_STONE, rx, ry - 2, 1, false, 0, MC_ISL_FB_H);
                char b[16]; snprintf(b, sizeof(b), "%d", r->stone);
                draw_mini_ascii(fb, rx + 17, ry + 1, b, C_INK, 1, false);
                rx += 34;
            }
            if (r->leaf > 0) {
                draw_spr16(fb, MC_ISL_SPR_ICON_LEAF, rx, ry - 2, 1, false, 0, MC_ISL_FB_H);
                char b[16]; snprintf(b, sizeof(b), "%d", r->leaf);
                draw_mini_ascii(fb, rx + 17, ry + 1, b, C_INK, 1, false);
                rx += 34;
            }
            if (r->fruit > 0) {
                draw_spr16(fb, MC_ISL_SPR_ICON_FRUIT, rx, ry - 2, 1, false, 0, MC_ISL_FB_H);
                char b[16]; snprintf(b, sizeof(b), "%d", r->fruit);
                draw_mini_ascii(fb, rx + 17, ry + 1, b, C_INK, 1, false);
            }
        }
    }
}

static void render_minigame_overlay(const McIslandState *st, uint32_t *fb, uint64_t now_ms) {
    fill_rect(fb, 0, MC_ISL_VIEW_Y, MC_ISL_FB_W, MC_ISL_VIEW_H, 0x60101824u);
    draw_wood_panel(fb, 20, 60, 280, 184, C_PARCH_BG, C_WOOD_MID, true);

    bool is_fish = (st->mg_kind == MC_ISL_CRITTER_FISH);
    int spr = is_fish ? MC_ISL_SPR_ICON_FISH_RAW : MC_ISL_SPR_CRAB;
    int wiggle = (int)(sinf((float)now_ms * 0.015f) * 14.0f);
    draw_spr16(fb, spr, 144 + wiggle, 72, 2, false, 0, MC_ISL_FB_H);

    const char *title = is_fish ? "抓大鱼! 绿区点一下!" : "扣大螃蟹! 绿区点一下!";
    if (st->mg_result == 1) title = is_fish ? "耶! 钓到大肥鱼啦!" : "耶! 抓到大红螃蟹啦!";
    else if (st->mg_result == -1) title = "差一点点, 再来一次!";
    draw_label(st, fb, 160, 108, title, is_fish ? "FISH!" : "CRAB!",
               (st->mg_result == 1) ? C_GREEN : C_INK, 0, true);

    /* Giant timing bar (x = 44..276, w = 232, h = 30) */
    int bx = 44, by = 142, bw = 232, bh = 30;
    fill_rect(fb, bx - 3, by - 3, bw + 6, bh + 6, C_WOOD_OUT);
    fill_rect(fb, bx, by, bw, bh, 0xFF344C62u);

    /* Bright Meadow Green Target Zone */
    int zx = bx + (int)(st->mg_zone_start * (float)bw);
    int zw = (int)((st->mg_zone_end - st->mg_zone_start) * (float)bw);
    fill_rect(fb, zx, by + 2, zw, bh - 4, C_GREEN);
    fill_rect(fb, zx + 2, by + 4, zw - 4, 6, C_GREEN_LT);

    /* Sliding golden-red pointer cursor */
    int cx = bx + (int)(st->mg_cursor * (float)bw);
    fill_rect(fb, cx - 5, by - 6, 10, bh + 12, C_WOOD_OUT);
    fill_rect(fb, cx - 3, by - 4, 6, bh + 8, C_GOLD);
    fill_rect(fb, cx - 2, by + 2, 4, bh - 4, C_RED);

    /* Giant tap CTA button */
    uint32_t btn_c = (st->mg_result == 1) ? C_GOLD : C_GREEN;
    draw_wood_panel(fb, 68, 188, 184, 44, btn_c, C_WOOD_MID, true);
    draw_label(st, fb, 160, 198, is_fish ? "收杆拉鱼!" : "啪! 扣住它!", "GO!", C_CREAM, 1, true);
}

static void render_result_overlay(const McIslandState *st, uint32_t *fb) {
    fill_rect(fb, 0, 0, MC_ISL_FB_W, MC_ISL_FB_H, 0x881A1410u);
    draw_wood_panel(fb, 20, 40, 280, 248, C_PARCH_BG,
                    st->result_victory ? C_GOLD : C_ORANGE, true);

    draw_spr16(fb, st->result_victory ? MC_ISL_SPR_RAFT : MC_ISL_SPR_SHELTER,
               144, 56, 2, false, 0, MC_ISL_FB_H);
    draw_label(st, fb, 160, 96,
               st->result_victory ? "大木筏建成通关啦!" : "玩得太累睡着啦!",
               st->result_victory ? "WIN!" : "SLEEP", C_INK, 1, true);

    char stat1[48], stat2[48], en1[24];
    snprintf(stat1, sizeof(stat1), "本次坚持 %d 天", st->cur.day);
    snprintf(stat2, sizeof(stat2), "历史最高 %d 天", st->best_days);
    snprintf(en1, sizeof(en1), "D%d / B%d", st->cur.day, st->best_days);
    draw_label(st, fb, 160, 138, stat1, en1, 0xFF8C3B18u, 0, true);
    draw_label(st, fb, 160, 170, stat2, NULL, C_GREEN, 0, true);

    draw_wood_panel(fb, 32, 216, 122, 54, C_GREEN, C_WOOD_MID, true);
    draw_label(st, fb, 93, 230, st->result_victory ? "继续露营" : "学习空投",
               "GO!", C_CREAM, 0, true);

    draw_wood_panel(fb, 166, 216, 122, 54, C_ORANGE, C_WOOD_MID, false);
    draw_label(st, fb, 227, 230, "再来一局", "NEW", C_CREAM, 0, true);
}

void mc_island_render_world(const McIslandState *st, uint32_t *fb, uint64_t now_ms) {
    if (!st || !fb) return;

    if (st->view == MC_ISL_VIEW_MENU) {
        render_map_viewport(st, fb, now_ms, 0, MC_ISL_FB_H);
        render_menu_overlay(st, fb, now_ms);
        return;
    }

    render_map_viewport(st, fb, now_ms, MC_ISL_VIEW_Y, MC_ISL_VIEW_H);
    render_top_hud(st, fb, now_ms);
    render_bottom_bar(st, fb, now_ms);

    if (st->view == MC_ISL_VIEW_BAG) {
        render_bag_overlay(st, fb, now_ms);
    } else if (st->view == MC_ISL_VIEW_BUILD) {
        render_build_overlay(st, fb);
    } else if (st->view == MC_ISL_VIEW_MINIGAME) {
        render_minigame_overlay(st, fb, now_ms);
    } else if (st->view == MC_ISL_VIEW_RESULT) {
        render_result_overlay(st, fb);
    } else {
        render_toast_banner(st, fb, now_ms);
    }
}
