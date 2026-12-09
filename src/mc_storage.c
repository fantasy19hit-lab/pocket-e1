#define _POSIX_C_SOURCE 200809L
#include "mc_storage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static void ensure_dir(const char *path) {
    char tmp[300];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    mkdir(tmp, 0755);
}

static void recompute_stats(McCollection *col) {
    memset(col->unlocked_count, 0, sizeof(col->unlocked_count));
    memset(col->has_shiny, 0, sizeof(col->has_shiny));
    memset(col->world_total, 0, sizeof(col->world_total));
    memset(col->world_unlocked, 0, sizeof(col->world_unlocked));
    memset(col->world_shiny, 0, sizeof(col->world_shiny));
    for (int m = 0; m < MC_MOB_COUNT; m++) {
        int w = MC_MOBS[m].world;
        if (w >= 0 && w < MC_WORLD_COUNT) col->world_total[w]++;
    }
    col->unique_unlocked = 0;
    col->total_shiny = 0;
    col->has_dragon = false;
    for (int i = 0; i < col->count; i++) {
        int m = col->items[i].mob_index;
        if (m >= 0 && m < MC_MOB_COUNT) {
            int w = MC_MOBS[m].world;
            if (col->unlocked_count[m] == 0) {
                col->unique_unlocked++;
                if (w >= 0 && w < MC_WORLD_COUNT) col->world_unlocked[w]++;
            }
            col->unlocked_count[m]++;
            if (col->items[i].variant == MC_VAR_SHINY && !col->has_shiny[m]) {
                col->has_shiny[m] = true;
                col->total_shiny++;
                if (w >= 0 && w < MC_WORLD_COUNT) col->world_shiny[w]++;
            }
            if (m == 1) col->has_dragon = true;
        }
    }
}

int mc_today_yyyymmdd(void) {
    time_t now = time(NULL);
    struct tm lt;
    if (localtime_r(&now, &lt)) {
        return (lt.tm_year + 1900) * 10000 + (lt.tm_mon + 1) * 100 + lt.tm_mday;
    }
    return 20260101;
}

int mc_brightness_value(int level_0_3) {
    static const int kVals[MC_BRIGHT_LEVELS] = { 28, 85, 160, 235 };
    if (level_0_3 < 0 || level_0_3 >= MC_BRIGHT_LEVELS) return kVals[2];
    return kVals[level_0_3];
}

void mc_storage_load_stats(McCollection *col) {
    if (!col) return;
    memset(&col->stats, 0, sizeof(col->stats));
    col->stats.volume_pct = 50;
    col->stats.key_sound = 1;
    col->stats.brightness_level = 2;
    char path[300];
    snprintf(path, sizeof(path), "%s/stats.conf", col->base_dir);
    FILE *f = fopen(path, "r");
    if (f) {
        char line[320];
        while (fgets(line, sizeof(line), f)) {
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
            int v = 0;
            if (sscanf(line, "woodfish_today=%d", &v) == 1) col->stats.woodfish_today = v;
            else if (sscanf(line, "woodfish_total=%d", &v) == 1) col->stats.woodfish_total = v;
            else if (sscanf(line, "woodfish_day=%d", &v) == 1) col->stats.woodfish_day = v;
            else if (sscanf(line, "woodfish_style=%d", &v) == 1) col->stats.woodfish_style = v;
            else if (sscanf(line, "fly_best=%d", &v) == 1) col->stats.fly_best = v;
            else if (sscanf(line, "fly_skin=%d", &v) == 1) col->stats.fly_skin = v;
            else if (sscanf(line, "last_daily_egg_day=%d", &v) == 1) col->stats.last_daily_egg_day = v;
            else if (sscanf(line, "volume_pct=%d", &v) == 1) col->stats.volume_pct = v;
            else if (sscanf(line, "key_sound=%d", &v) == 1) col->stats.key_sound = (v != 0) ? 1 : 0;
            else if (sscanf(line, "brightness_level=%d", &v) == 1) col->stats.brightness_level = v;
            else if (sscanf(line, "learn_stars=%d", &v) == 1) col->stats.learn_stars = v;
            else if (sscanf(line, "learn_streak=%d", &v) == 1) col->stats.learn_streak = v;
            else if (sscanf(line, "bonus_eggs=%d", &v) == 1) col->stats.bonus_eggs = v;
            else if (sscanf(line, "eng_stage=%d", &v) == 1) col->stats.eng_stage = v;
            else if (sscanf(line, "eng_correct_cnt=%d", &v) == 1) col->stats.eng_correct_cnt = v;
            else if (sscanf(line, "radio_idx=%d", &v) == 1) col->stats.radio_idx = v;
            else if (sscanf(line, "story_pos_sec=%d", &v) == 1) col->stats.story_pos_sec = v;
            else if (strncmp(line, "story_last_path=", 16) == 0) {
                snprintf(col->stats.story_last_path, sizeof(col->stats.story_last_path), "%.255s", line + 16);
            }
        }
        fclose(f);
    }
    if (col->stats.woodfish_style < 0 || col->stats.woodfish_style > 2) col->stats.woodfish_style = 0;
    if (col->stats.volume_pct < 0) col->stats.volume_pct = 0;
    if (col->stats.volume_pct > 100) col->stats.volume_pct = 100;
    col->stats.key_sound = col->stats.key_sound ? 1 : 0;
    if (col->stats.brightness_level < 0 || col->stats.brightness_level >= MC_BRIGHT_LEVELS) {
        col->stats.brightness_level = 2;
    }
    if (col->stats.learn_stars < 0) col->stats.learn_stars = 0;
    if (col->stats.learn_streak < 0 || col->stats.learn_streak > 2) col->stats.learn_streak = 0;
    if (col->stats.bonus_eggs < 0) col->stats.bonus_eggs = 0;
    if (col->stats.eng_stage < 0 || col->stats.eng_stage > 3) col->stats.eng_stage = 0;
    if (col->stats.eng_correct_cnt < 0) col->stats.eng_correct_cnt = 0;
    if (col->stats.radio_idx < 0 || col->stats.radio_idx > 15) col->stats.radio_idx = 0;
    if (col->stats.story_pos_sec < 0) col->stats.story_pos_sec = 0;
    if (col->stats.fly_skin < 0 || col->stats.fly_skin > 3 ||
        !mc_storage_skin_unlocked(col, col->stats.fly_skin)) {
        col->stats.fly_skin = 0;
    }
    int today = mc_today_yyyymmdd();
    if (col->stats.woodfish_day != today) {
        col->stats.woodfish_day = today;
        col->stats.woodfish_today = 0;
    }
}

void mc_storage_save_stats(const McCollection *col) {
    if (!col) return;
    char tmp[320], dst[300];
    snprintf(tmp, sizeof(tmp), "%s/stats.conf.tmp", col->base_dir);
    snprintf(dst, sizeof(dst), "%s/stats.conf", col->base_dir);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "woodfish_today=%d\n", col->stats.woodfish_today);
    fprintf(f, "woodfish_total=%d\n", col->stats.woodfish_total);
    fprintf(f, "woodfish_day=%d\n", col->stats.woodfish_day);
    fprintf(f, "woodfish_style=%d\n", col->stats.woodfish_style);
    fprintf(f, "fly_best=%d\n", col->stats.fly_best);
    fprintf(f, "fly_skin=%d\n", col->stats.fly_skin);
    fprintf(f, "last_daily_egg_day=%d\n", col->stats.last_daily_egg_day);
    fprintf(f, "volume_pct=%d\n", col->stats.volume_pct);
    fprintf(f, "key_sound=%d\n", col->stats.key_sound ? 1 : 0);
    fprintf(f, "brightness_level=%d\n", col->stats.brightness_level);
    fprintf(f, "learn_stars=%d\n", col->stats.learn_stars);
    fprintf(f, "learn_streak=%d\n", col->stats.learn_streak);
    fprintf(f, "bonus_eggs=%d\n", col->stats.bonus_eggs);
    fprintf(f, "eng_stage=%d\n", col->stats.eng_stage);
    fprintf(f, "eng_correct_cnt=%d\n", col->stats.eng_correct_cnt);
    fprintf(f, "radio_idx=%d\n", col->stats.radio_idx);
    fprintf(f, "story_pos_sec=%d\n", col->stats.story_pos_sec);
    fprintf(f, "story_last_path=%s\n", col->stats.story_last_path);
    fflush(f);
    fclose(f);
    rename(tmp, dst);
}

void mc_storage_woodfish_tap(McCollection *col) {
    if (!col) return;
    int today = mc_today_yyyymmdd();
    if (col->stats.woodfish_day != today) {
        col->stats.woodfish_day = today;
        col->stats.woodfish_today = 0;
    }
    col->stats.woodfish_today++;
    col->stats.woodfish_total++;
    mc_storage_save_stats(col);
}

void mc_storage_update_fly_best(McCollection *col, int score) {
    if (!col || score <= col->stats.fly_best) return;
    col->stats.fly_best = score;
    mc_storage_save_stats(col);
}

bool mc_storage_skin_unlocked(const McCollection *col, int skin_0_3) {
    if (skin_0_3 <= 0) return true;
    if (!col) return false;
    if (skin_0_3 == 1) return col->stats.learn_stars >= 5;
    if (skin_0_3 == 2) return col->stats.learn_stars >= 10;
    if (skin_0_3 == 3) return col->stats.learn_stars >= 15;
    return false;
}

void mc_storage_award_star(McCollection *col, bool *out_bonus_egg, int *out_unlocked_skin) {
    if (out_bonus_egg) *out_bonus_egg = false;
    if (out_unlocked_skin) *out_unlocked_skin = 0;
    if (!col) return;
    int prev = col->stats.learn_stars;
    col->stats.learn_stars++;
    col->stats.learn_streak++;
    if (col->stats.learn_streak >= 3) {
        col->stats.learn_streak = 0;
        col->stats.bonus_eggs++;
        if (out_bonus_egg) *out_bonus_egg = true;
    }
    if (prev < 5 && col->stats.learn_stars >= 5) {
        col->stats.fly_skin = 1; /* Auto-equip newly unlocked Rocket Chick! */
        if (out_unlocked_skin) *out_unlocked_skin = 1;
    } else if (prev < 10 && col->stats.learn_stars >= 10) {
        col->stats.fly_skin = 2; /* Auto-equip newly unlocked Winged Dino! */
        if (out_unlocked_skin) *out_unlocked_skin = 2;
    } else if (prev < 15 && col->stats.learn_stars >= 15) {
        col->stats.fly_skin = 3; /* Auto-equip newly unlocked Crystal Dragon! */
        if (out_unlocked_skin) *out_unlocked_skin = 3;
    }
    mc_storage_save_stats(col);
}

bool mc_storage_record_eng_ok(McCollection *col) {
    if (!col) return false;
    col->stats.eng_correct_cnt++;
    int target_stage = col->stats.eng_correct_cnt / 6;
    if (target_stage > 3) target_stage = 3;
    bool unlocked = false;
    if (target_stage > col->stats.eng_stage) {
        col->stats.eng_stage = target_stage;
        unlocked = true;
    }
    mc_storage_save_stats(col);
    return unlocked;
}

void mc_storage_reset_streak(McCollection *col) {
    if (!col) return;
    if (col->stats.learn_streak != 0) {
        col->stats.learn_streak = 0;
        mc_storage_save_stats(col);
    }
}

bool mc_storage_consume_bonus_egg(McCollection *col) {
    if (!col || col->stats.bonus_eggs <= 0) return false;
    col->stats.bonus_eggs--;
    mc_storage_save_stats(col);
    return true;
}

void mc_storage_save_story_pos(McCollection *col, const char *path, int pos_sec) {
    if (!col || !path) return;
    snprintf(col->stats.story_last_path, sizeof(col->stats.story_last_path), "%s", path);
    col->stats.story_pos_sec = (pos_sec > 0) ? pos_sec : 0;
    mc_storage_save_stats(col);
}

void mc_storage_apply_daily_and_shiny_world(McCollection *col, McHatchResult *res, uint32_t seed, int world_filter) {
    if (!col || !res) return;
    int today = mc_today_yyyymmdd();
    /* Daily First Mystery Egg: guaranteed unlocked new mob (favoring chosen world if any locked remains!) */
    if (col->stats.last_daily_egg_day != today && col->unique_unlocked < MC_MOB_COUNT) {
        if (col->unlocked_count[res->mob_index] > 0) {
            int locked_w[MC_MOB_COUNT], nlw = 0;
            int locked_all[MC_MOB_COUNT], nla = 0;
            int target_w = (world_filter >= 1 && world_filter <= MC_WORLD_COUNT) ? (world_filter - 1) : -1;
            for (int i = 0; i < MC_MOB_COUNT; i++) {
                if (col->unlocked_count[i] == 0) {
                    locked_all[nla++] = i;
                    if (target_w >= 0 && MC_MOBS[i].world == target_w) {
                        locked_w[nlw++] = i;
                    }
                }
            }
            if (nlw > 0) {
                res->mob_index = locked_w[seed % (uint32_t)nlw];
            } else if (nla > 0) {
                res->mob_index = locked_all[seed % (uint32_t)nla];
            }
        }
        col->stats.last_daily_egg_day = today;
        mc_storage_save_stats(col);
    }
    /* 5% Golden Shiny Rare Variant! */
    uint32_t h = seed * 2654435761u ^ (uint32_t)(col->count * 97 + res->power * 13);
    if ((h % 20u) == 0u) {
        res->variant = MC_VAR_SHINY;
        if (res->power < 95) res->power = 99;
    }
}

void mc_storage_apply_daily_and_shiny(McCollection *col, McHatchResult *res, uint32_t seed) {
    mc_storage_apply_daily_and_shiny_world(col, res, seed, 0);
}

int mc_storage_next_capture_id(const McCollection *col) {
    if (!col || col->count <= 0) return 1;
    int max_id = 0;
    for (int i = 0; i < col->count; i++) {
        if (col->items[i].id > max_id) max_id = col->items[i].id;
    }
    return max_id + 1;
}

void mc_storage_init(McCollection *col, const char *base_dir) {
    memset(col, 0, sizeof(*col));
    snprintf(col->base_dir, sizeof(col->base_dir), "%s", base_dir);
    ensure_dir(col->base_dir);
    char sub[300];
    snprintf(sub, sizeof(sub), "%s/captures", col->base_dir);
    ensure_dir(sub);
}

static void load_story_hist(McCollection *col) {
    col->story_hist_count = 0;
    char path[300];
    snprintf(path, sizeof(path), "%.255s/story_history.tsv", col->base_dir);
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof(line), f) && col->story_hist_count < MC_MAX_STORY_HIST) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (len == 0 || line[0] == '#') continue;
        char *cols[5] = {0};
        int nc = 0;
        char *p = line;
        while (nc < 5) {
            cols[nc++] = p;
            char *tab = strchr(p, '\t');
            if (!tab) break;
            *tab = '\0';
            p = tab + 1;
        }
        if (nc < 5 || !cols[0][0]) continue;
        McStoryHistItem *h = &col->story_hist[col->story_hist_count++];
        memset(h, 0, sizeof(*h));
        snprintf(h->path, sizeof(h->path), "%.255s", cols[0]);
        snprintf(h->album, sizeof(h->album), "%.63s", cols[1]);
        snprintf(h->title, sizeof(h->title), "%.95s", cols[2]);
        h->pos_sec = atoi(cols[3]);
        h->dur_sec = atoi(cols[4]);
    }
    fclose(f);
}

static void save_story_hist(const McCollection *col) {
    char tmp[320], dst[300];
    snprintf(tmp, sizeof(tmp), "%.255s/story_history.tsv.tmp", col->base_dir);
    snprintf(dst, sizeof(dst), "%.255s/story_history.tsv", col->base_dir);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < col->story_hist_count; i++) {
        const McStoryHistItem *h = &col->story_hist[i];
        fprintf(f, "%s\t%s\t%s\t%d\t%d\n", h->path, h->album, h->title, h->pos_sec, h->dur_sec);
    }
    fflush(f);
    fclose(f);
    rename(tmp, dst);
}

void mc_storage_record_story_hist(McCollection *col, const char *path, const char *album,
                                  const char *title, int pos_sec, int dur_sec) {
    if (!col || !path || !path[0]) return;
    if (pos_sec < 0) pos_sec = 0;
    /* Update stats last story too */
    snprintf(col->stats.story_last_path, sizeof(col->stats.story_last_path), "%s", path);
    col->stats.story_pos_sec = pos_sec;
    mc_storage_save_stats(col);

    int exist = -1;
    for (int i = 0; i < col->story_hist_count; i++) {
        if (strcmp(col->story_hist[i].path, path) == 0) { exist = i; break; }
    }
    McStoryHistItem item;
    memset(&item, 0, sizeof(item));
    snprintf(item.path, sizeof(item.path), "%.255s", path);
    snprintf(item.album, sizeof(item.album), "%.63s", (album && album[0]) ? album : "");
    snprintf(item.title, sizeof(item.title), "%.95s", (title && title[0]) ? title : "");
    item.pos_sec = pos_sec;
    item.dur_sec = dur_sec;

    if (exist >= 0) {
        if (!item.album[0]) snprintf(item.album, sizeof(item.album), "%s", col->story_hist[exist].album);
        if (!item.title[0]) snprintf(item.title, sizeof(item.title), "%s", col->story_hist[exist].title);
        if (item.dur_sec <= 0) item.dur_sec = col->story_hist[exist].dur_sec;
        if (exist > 0) {
            memmove(&col->story_hist[1], &col->story_hist[0], (size_t)exist * sizeof(McStoryHistItem));
        }
        col->story_hist[0] = item;
    } else {
        int shift = (col->story_hist_count < MC_MAX_STORY_HIST) ? col->story_hist_count : (MC_MAX_STORY_HIST - 1);
        if (shift > 0) {
            memmove(&col->story_hist[1], &col->story_hist[0], (size_t)shift * sizeof(McStoryHistItem));
        }
        col->story_hist[0] = item;
        if (col->story_hist_count < MC_MAX_STORY_HIST) col->story_hist_count++;
    }
    save_story_hist(col);
}

int mc_storage_find_story_hist(const McCollection *col, const char *path) {
    if (!col || !path || !path[0]) return -1;
    for (int i = 0; i < col->story_hist_count; i++) {
        if (strcmp(col->story_hist[i].path, path) == 0) return i;
    }
    return -1;
}

int mc_storage_find_album_hist(const McCollection *col, const char *album) {
    if (!col || !album || !album[0]) return -1;
    for (int i = 0; i < col->story_hist_count; i++) {
        if (strcmp(col->story_hist[i].album, album) == 0) return i;
    }
    return -1;
}

int mc_storage_load(McCollection *col) {
    col->count = 0;
    char path[300];
    snprintf(path, sizeof(path), "%s/collection.tsv", col->base_dir);
    FILE *f = fopen(path, "r");
    if (!f) {
        recompute_stats(col);
        mc_storage_load_stats(col);
        load_story_hist(col);
        return 0;
    }
    char line[768];
    while (fgets(line, sizeof(line), f) && col->count < MC_MAX_CAUGHT) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (len == 0 || line[0] == '#') continue;

        McCaughtEntry e;
        memset(&e, 0, sizeof(e));
        int var_i = 0;
        char *cols[8] = {0};
        int nc = 0;
        char *p = line;
        while (nc < 8) {
            cols[nc++] = p;
            char *tab = strchr(p, '\t');
            if (!tab) break;
            *tab = '\0';
            p = tab + 1;
        }
        if (nc < 8) continue;
        e.id = atoi(cols[0]);
        e.mob_index = atoi(cols[1]);
        var_i = atoi(cols[2]);
        e.variant = (McVariant)var_i;
        e.power = atoi(cols[3]);
        e.timestamp = atol(cols[4]);
        snprintf(e.clue, sizeof(e.clue), "%s", cols[5]);
        snprintf(e.raw_wav, sizeof(e.raw_wav), "%s", cols[6]);
        snprintf(e.cry_wav, sizeof(e.cry_wav), "%s", cols[7]);
        if (e.mob_index >= 0 && e.mob_index < MC_MOB_COUNT) {
            col->items[col->count++] = e;
        }
    }
    fclose(f);
    recompute_stats(col);
    mc_storage_load_stats(col);
    load_story_hist(col);
    return col->count;
}

static void save_all(const McCollection *col) {
    char tmp[320], dst[300];
    snprintf(tmp, sizeof(tmp), "%s/collection.tsv.tmp", col->base_dir);
    snprintf(dst, sizeof(dst), "%s/collection.tsv", col->base_dir);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# id\tmob\tvariant\tpower\ttime\tclue\traw\tcry\n");
    for (int i = 0; i < col->count; i++) {
        const McCaughtEntry *e = &col->items[i];
        fprintf(f, "%d\t%d\t%d\t%d\t%ld\t%s\t%s\t%s\n",
                e->id, e->mob_index, (int)e->variant, e->power, e->timestamp,
                e->clue, e->raw_wav, e->cry_wav);
    }
    fflush(f);
    fclose(f);
    rename(tmp, dst);
}

int mc_storage_add(McCollection *col, const McHatchResult *res,
                   const char *raw_wav, const char *cry_wav, McCaughtEntry *out_entry) {
    if (!col || !res) return -1;
    if (col->count >= MC_MAX_CAUGHT) {
        /* Smart eviction: never evict the sole unlock or sole shiny record of any mob! */
        int shiny_cnt[MC_MOB_COUNT];
        memset(shiny_cnt, 0, sizeof(shiny_cnt));
        for (int i = 0; i < col->count; i++) {
            int m = col->items[i].mob_index;
            if (m >= 0 && m < MC_MOB_COUNT && col->items[i].variant == MC_VAR_SHINY) {
                shiny_cnt[m]++;
            }
        }
        int evict_idx = -1;
        for (int i = 0; i < col->count; i++) {
            int m = col->items[i].mob_index;
            if (m < 0 || m >= MC_MOB_COUNT) { evict_idx = i; break; }
            int total_for_m = col->unlocked_count[m] + (m == res->mob_index ? 1 : 0);
            if (total_for_m <= 1) continue;
            if (col->items[i].variant == MC_VAR_SHINY) {
                int s_for_m = shiny_cnt[m] + ((m == res->mob_index && res->variant == MC_VAR_SHINY) ? 1 : 0);
                if (s_for_m <= 1) continue;
            }
            evict_idx = i;
            break;
        }
        if (evict_idx < 0) evict_idx = 0;
        if (evict_idx < col->count - 1) {
            memmove(&col->items[evict_idx], &col->items[evict_idx + 1],
                    (size_t)(col->count - 1 - evict_idx) * sizeof(McCaughtEntry));
        }
        col->count--;
    }
    int next_id = mc_storage_next_capture_id(col);
    McCaughtEntry e;
    memset(&e, 0, sizeof(e));
    e.id = next_id;
    e.mob_index = res->mob_index;
    e.variant = res->variant;
    e.power = res->power;
    e.timestamp = (long)time(NULL);
    snprintf(e.clue, sizeof(e.clue), "%s", res->zh_clue);
    snprintf(e.raw_wav, sizeof(e.raw_wav), "%s", raw_wav ? raw_wav : "");
    snprintf(e.cry_wav, sizeof(e.cry_wav), "%s", cry_wav ? cry_wav : "");
    col->items[col->count++] = e;
    recompute_stats(col);
    save_all(col);
    if (out_entry) *out_entry = e;
    return next_id;
}

int mc_storage_update_mob_cry(McCollection *col, int mob_index,
                              const char *raw_wav, const char *cry_wav) {
    if (!col || mob_index < 0 || mob_index >= MC_MOB_COUNT) return -1;
    for (int i = col->count - 1; i >= 0; i--) {
        if (col->items[i].mob_index == mob_index) {
            if (raw_wav && raw_wav[0]) snprintf(col->items[i].raw_wav, sizeof(col->items[i].raw_wav), "%s", raw_wav);
            if (cry_wav && cry_wav[0]) snprintf(col->items[i].cry_wav, sizeof(col->items[i].cry_wav), "%s", cry_wav);
            col->items[i].timestamp = (long)time(NULL);
            save_all(col);
            return col->items[i].id;
        }
    }
    return -1;
}

const McCaughtEntry *mc_storage_latest_for_mob(const McCollection *col, int mob_index) {
    if (!col) return NULL;
    for (int i = col->count - 1; i >= 0; i--) {
        if (col->items[i].mob_index == mob_index) return &col->items[i];
    }
    return NULL;
}
