#ifndef MC_STORAGE_H
#define MC_STORAGE_H

#include "mc_dsp.h"
#include "mc_sprites.h"
#include <stdbool.h>
#include <stdint.h>

#define MC_MAX_CAUGHT     512
#define MC_MAX_STORY_HIST 16
#define MC_BRIGHT_LEVELS  4
#define MC_WORLD_COUNT    3 /* 0=森林谷, 1=深海湾, 2=星穹界 */

typedef struct {
    char path[256];
    char album[64];
    char title[96];
    int  pos_sec;
    int  dur_sec;
} McStoryHistItem;

typedef struct {
    int id;
    int mob_index;
    McVariant variant;
    int power;
    long timestamp;
    char clue[48];
    char raw_wav[256];
    char cry_wav[256];
} McCaughtEntry;

typedef struct {
    int woodfish_today;
    int woodfish_total;
    int woodfish_day;       /* YYYYMMDD */
    int woodfish_style;     /* 0=woodfish, 1=bowl, 2=vibrate only */
    int fly_best;
    int fly_skin;           /* 0=小蓝鸟, 1=火箭小鸡(5★), 2=飞翼小龙(10★), 3=紫晶飞龙(15★) */
    int last_daily_egg_day; /* YYYYMMDD for guaranteed-new first egg each day */
    int volume_pct;         /* 0..100 software master volume, default 50 */
    int key_sound;          /* 1=on (default), 0=muted UI click/vol_max SFX */
    int brightness_level;   /* 0=夜灯(28), 1=柔和(85), 2=日常(160, default), 3=明亮(235) */
    int learn_stars;        /* cumulative emeralds earned across Eng/Math/Hanzi/Story */
    int learn_streak;       /* 0..2 consecutive correct answers -> 3 awards bonus egg! */
    int bonus_eggs;         /* mystery bonus eggs earned from learning */
    int eng_stage;          /* 0=基础6音, 1=进阶词, 2=扩展音, 3=26字母 */
    int eng_correct_cnt;    /* cumulative English answers -> auto-unlocks next stage every 6! */
    int radio_idx;          /* last played city radio station 0..15 */
    int story_pos_sec;      /* last local story resume second */
    char story_last_path[256];
} McUserStats;

typedef struct {
    char base_dir[256];
    McCaughtEntry items[MC_MAX_CAUGHT];
    int count;
    int unlocked_count[MC_MOB_COUNT];
    bool has_shiny[MC_MOB_COUNT];
    int unique_unlocked;
    int total_shiny;
    int world_total[MC_WORLD_COUNT];
    int world_unlocked[MC_WORLD_COUNT];
    int world_shiny[MC_WORLD_COUNT];
    bool has_dragon;
    McUserStats stats;
    McStoryHistItem story_hist[MC_MAX_STORY_HIST];
    int story_hist_count;
} McCollection;

void mc_storage_init(McCollection *col, const char *base_dir);
int  mc_storage_load(McCollection *col);
int  mc_storage_add(McCollection *col, const McHatchResult *res,
                    const char *raw_wav, const char *cry_wav, McCaughtEntry *out_entry);
int  mc_storage_update_mob_cry(McCollection *col, int mob_index,
                               const char *raw_wav, const char *cry_wav);
const McCaughtEntry *mc_storage_latest_for_mob(const McCollection *col, int mob_index);

int  mc_today_yyyymmdd(void);
int  mc_brightness_value(int level_0_3);
void mc_storage_load_stats(McCollection *col);
void mc_storage_save_stats(const McCollection *col);
void mc_storage_woodfish_tap(McCollection *col);
void mc_storage_update_fly_best(McCollection *col, int score);
void mc_storage_apply_daily_and_shiny(McCollection *col, McHatchResult *res, uint32_t seed);
void mc_storage_apply_daily_and_shiny_world(McCollection *col, McHatchResult *res, uint32_t seed, int world_filter);
int  mc_storage_next_capture_id(const McCollection *col);
/* Award 1 star; sets *out_bonus_egg on 3-streak, *out_unlocked_skin=1(Chick@5), 2(Dino@10), 3(Dragon@15) */
void mc_storage_award_star(McCollection *col, bool *out_bonus_egg, int *out_unlocked_skin);
/* Record 1 correct English answer; returns true if it auto-unlocked the next Phonics stage! */
bool mc_storage_record_eng_ok(McCollection *col);
void mc_storage_reset_streak(McCollection *col);
bool mc_storage_consume_bonus_egg(McCollection *col);
bool mc_storage_skin_unlocked(const McCollection *col, int skin_0_3);
void mc_storage_save_story_pos(McCollection *col, const char *path, int pos_sec);
void mc_storage_record_story_hist(McCollection *col, const char *path, const char *album,
                                  const char *title, int pos_sec, int dur_sec);
int  mc_storage_find_story_hist(const McCollection *col, const char *path);
int  mc_storage_find_album_hist(const McCollection *col, const char *album);

#endif /* MC_STORAGE_H */
