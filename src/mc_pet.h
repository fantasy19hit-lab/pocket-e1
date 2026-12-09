#ifndef MC_PET_H
#define MC_PET_H

#include "mc_pet_sprites.h"
#include <stdbool.h>
#include <stdint.h>

/* 6 original open-source companion pets (0..5) */
typedef enum {
    MC_PET_CHICK    = 0, /* 小黄鸡 */
    MC_PET_MOCHI    = 1, /* 粉圆团 */
    MC_PET_DINO     = 2, /* 小恐龙 */
    MC_PET_FOX      = 3, /* 小赤狐 */
    MC_PET_NEWT     = 4, /* 水泡龙 */
    MC_PET_STARLING = 5, /* 星宝宝 */
} McPetSpecies;

/* 4 growth stages */
typedef enum {
    MC_PET_STAGE_EGG   = 0,
    MC_PET_STAGE_BABY  = 1,
    MC_PET_STAGE_TEEN  = 2,
    MC_PET_STAGE_ADULT = 3,
} McPetStage;

/* Pet live status */
typedef enum {
    MC_PET_STAT_NORMAL   = 0,
    MC_PET_STAT_HAPPY    = 1,
    MC_PET_STAT_EATING   = 2,
    MC_PET_STAT_PLAYING  = 3,
    MC_PET_STAT_SLEEPING = 4,
    MC_PET_STAT_ANGRY    = 5,
    MC_PET_STAT_SICK     = 6,
    MC_PET_STAT_RUNAWAY  = 7,
    MC_PET_STAT_VACATION = 8,
} McPetStatus;

/* Action / tick outcome events for UI voice & particle dispatch */
typedef enum {
    MC_PET_EVT_NONE = 0,
    MC_PET_EVT_NEW_EGG,
    MC_PET_EVT_EGG_TAP,
    MC_PET_EVT_HATCHED,
    MC_PET_EVT_FED_NORMAL,
    MC_PET_EVT_FED_TREAT,
    MC_PET_EVT_NO_TREAT,
    MC_PET_EVT_PETTED,
    MC_PET_EVT_PLAYED,
    MC_PET_EVT_CLEANED,
    MC_PET_EVT_HEALED,
    MC_PET_EVT_EVOLVED,
    MC_PET_EVT_VACATION_ON,
    MC_PET_EVT_VACATION_OFF,
    MC_PET_EVT_STUDY_TREAT,
    MC_PET_EVT_RESCUE_PROGRESS,
    MC_PET_EVT_RESCUED,
    MC_PET_EVT_STATUS_ANGRY,
    MC_PET_EVT_STATUS_SICK,
    MC_PET_EVT_STATUS_RUNAWAY,
    MC_PET_EVT_COOLDOWN,
    MC_PET_EVT_BLOCKED_STATUS,
} McPetEvent;

/* Key thresholds & clock-guard constants */
#define MC_PET_MIN_VALID_EPOCH  1735689600LL  /* 2025-01-01 00:00:00 UTC */
#define MC_PET_MAX_JUMP_SEC     (48LL * 3600LL)
#define MC_PET_JUMP_CLAMP_SEC   3600LL
#define MC_PET_SLEEP_START_HR   21            /* 21:00 local */
#define MC_PET_SLEEP_END_HR     7             /* 07:00 local */
#define MC_PET_DEFAULT_TZ_SEC   (8 * 3600)    /* Asia/Shanghai UTC+8 */

#define MC_PET_EGG_TAPS_NEEDED  3
#define MC_PET_XP_TEEN          100
#define MC_PET_XP_ADULT         280
#define MC_PET_MAX_POOP         3
#define MC_PET_MAX_TREATS       99
#define MC_PET_RESCUE_TARGET    3

/* Per-species commemorative album entry */
typedef struct {
    bool adult_unlocked; /* Reached stage 3 (adult) at least once */
    int  best_days;      /* Highest companionship days achieved */
    int  raised_count;   /* Times raised to adulthood */
} McPetAlbumEntry;

/* Optional rich feedback from actions & ticks */
typedef struct {
    McPetEvent  event;
    bool        evolved;
    int         xp_delta;
    int         treat_delta;
    const char *voice_id; /* Suggested voice key (e.g. "v_pet_hatch"), or NULL */
} McPetActionResult;

/* Lightweight procedural animation overlay hints for the 24x24 renderer */
typedef struct {
    int  offset_x;      /* Horizontal wobble/hop offset in logical px */
    int  offset_y;      /* Vertical breathing/bounce offset in logical px */
    bool flip_x;        /* Facing left/turned away (e.g. angry pout) */
    bool blink;         /* Periodic natural eye blink frame */
    bool mouth_open;    /* Eating chomp frame */
    int  overlay_icon;  /* -1 = none, or McPetIconId */
    int  overlay_bob_y; /* Floating bob offset for overlay icon */
} McPetAnimFrame;

/* Full persistent + runtime companion pet state */
typedef struct {
    char data_dir[256];

    bool active;
    int  species;       /* 0..MC_PET_SPECIES_COUNT-1 */
    int  stage;         /* McPetStage 0..3 */
    int  egg_taps;      /* 0..MC_PET_EGG_TAPS_NEEDED */

    int  hunger;        /* 0..100 */
    int  mood;          /* 0..100 */
    int  clean;         /* 0..100 */
    int  health;        /* 0..100 */
    int  growth_xp;     /* 0..9999 */
    int  days_alive;    /* 0 (egg) or >= 1 (hatched) */
    int  poop_count;    /* 0..3 */
    int  treats;        /* 0..99 luxury meal tickets earned from learning/music */
    int  rescue_stars;  /* 0..3 learning stars collected while runaway */

    McPetStatus status;
    bool vacation_mode;
    bool clock_valid;
    int  tz_offset_sec;

    int64_t  born_epoch;
    int64_t  last_valid_epoch;
    int64_t  last_day_index;

    /* Runtime monotonic timestamps (ms) */
    uint64_t last_tick_ms;
    uint64_t transient_until_ms;
    uint64_t egg_wobble_until_ms;
    uint64_t last_egg_tap_ms;
    uint64_t last_feed_ms;
    uint64_t last_pet_ms;
    uint64_t last_play_ms;
    uint64_t last_save_ms;
    bool     has_runtime_tick;

    /* Exact gentle-decay sub-unit accumulators (persisted in pet.conf) */
    int32_t acc_hunger_sec;     /* 1440 awake sec -> -1 hunger */
    int32_t acc_mood_psec;      /* 36000 (0.1pt*hr*sec) -> -1 mood */
    int32_t acc_clean_psec;     /* 36000 (0.1pt*hr*sec) -> -1 clean */
    int32_t acc_poop_sec;       /* 43200 awake sec -> +1 poop */
    int32_t acc_health_psec;    /* 36000 (0.1pt*hr*sec) -> -1 health */
    int32_t acc_heal_sec;       /* 7200 well-cared awake sec -> +1 health */
    int32_t neglect_awake_sec;  /* Unattended awake seconds */
    int32_t sick_awake_sec;     /* Sick awake seconds before runaway */
    int32_t offline_day_sec;    /* Awake seconds in clock-less mode -> +1 day/14h */

    McPetAlbumEntry album[MC_PET_SPECIES_COUNT];

    bool     dirty;             /* Unsaved changes pending */
    uint32_t rng_state;
} McPetState;

/* Lifecycle & persistence */
void mc_pet_init(McPetState *pet, const char *data_dir);
bool mc_pet_load(McPetState *pet);
bool mc_pet_save(McPetState *pet);
void mc_pet_set_tz_offset(McPetState *pet, int tz_offset_sec);

/* Start a new egg: species_or_random in [0..5] for choice, or < 0 for mystery random egg */
bool mc_pet_start_new(McPetState *pet, int species_or_random,
                      int64_t now_epoch, uint64_t now_ms, McPetActionResult *out);

/* Periodic update: transient animation fallback + gentle clock-guarded decay + autosave flag */
bool mc_pet_tick(McPetState *pet, int64_t now_epoch, uint64_t now_ms, McPetActionResult *out);

/* Core player interactions */
bool mc_pet_hatch_tap(McPetState *pet, uint64_t now_ms, McPetActionResult *out);
bool mc_pet_feed(McPetState *pet, bool use_treat, uint64_t now_ms, McPetActionResult *out);
bool mc_pet_pet_head(McPetState *pet, uint64_t now_ms, McPetActionResult *out);
bool mc_pet_play(McPetState *pet, uint64_t now_ms, McPetActionResult *out);
bool mc_pet_clean_or_heal(McPetState *pet, uint64_t now_ms, McPetActionResult *out);
bool mc_pet_toggle_vacation(McPetState *pet, uint64_t now_ms, McPetActionResult *out);

/* Learning / music incentive hook:
 * - If pet is RUNAWAY: accumulates rescue_stars; reaching 3 brings pet home with stage intact!
 * - If pet is home: awards luxury meal treats (+stars) + gentle growth XP! */
bool mc_pet_on_study_reward(McPetState *pet, int stars, uint64_t now_ms, McPetActionResult *out);

/* Queries, animation helper & friendly Chinese UI labels */
bool        mc_pet_is_sleep_hour(const McPetState *pet, int64_t epoch);
int         mc_pet_stage_next_xp(int stage);
int         mc_pet_album_unlocked_count(const McPetState *pet);
void        mc_pet_eval_anim(const McPetState *pet, uint64_t now_ms, McPetAnimFrame *out);
const char *mc_pet_species_name(int species);
const char *mc_pet_stage_name(int species, int stage);
const char *mc_pet_status_label(McPetStatus status);
const char *mc_pet_hint_text(const McPetState *pet);
const char *mc_pet_species_greet_voice(int species);

#endif /* MC_PET_H */
