#include "mc_pet.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Gentle decay & interaction tuning constants */
#define PET_HUNGER_SEC_PER_PT      1440    /* 2.5 hunger / awake hour */
#define PET_PSEC_PER_PT            36000   /* 0.1 pt/hr * 3600 sec = 1 pt */
#define PET_POOP_INTERVAL_SEC      43200   /* 1 poop / 12 awake hours */
#define PET_HEAL_SEC_PER_PT        7200    /* +1 health / 2 well-cared awake hours */
#define PET_ANGRY_NEGLECT_SEC      (26 * 3600)
#define PET_RUNAWAY_SICK_SEC       (28 * 3600)
#define PET_OFFLINE_DAY_AWAKE_SEC  (14 * 3600)
#define PET_DECAY_STEP_SEC         600     /* 10-min sub-step for smooth transitions */

#define PET_EGG_TAP_CD_MS          250u
#define PET_FEED_CD_MS             4000u
#define PET_PET_CD_MS              6000u
#define PET_PLAY_CD_MS             8000u
#define PET_TRANSIENT_MS           3800u
#define PET_EGG_WOBBLE_MS          650u
#define PET_AUTOSAVE_HINT_MS       60000u

static int clamp_int(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static uint32_t pet_rng_next(McPetState *pet) {
    if (pet->rng_state == 0u) pet->rng_state = 0x5A17C39Du;
    pet->rng_state = pet->rng_state * 1664525u + 1013904223u;
    return pet->rng_state;
}

static void init_result(McPetActionResult *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->event = MC_PET_EVT_NONE;
    out->voice_id = NULL;
}

static int64_t local_day_index(int64_t epoch, int tz_offset_sec) {
    int64_t local = epoch + (int64_t)tz_offset_sec;
    if (local >= 0) return local / 86400LL;
    return (local - 86399LL) / 86400LL;
}

static int64_t local_sec_of_day(int64_t epoch, int tz_offset_sec) {
    int64_t local = epoch + (int64_t)tz_offset_sec;
    int64_t rem = local % 86400LL;
    if (rem < 0) rem += 86400LL;
    return rem;
}

bool mc_pet_is_sleep_hour(const McPetState *pet, int64_t epoch) {
    if (epoch < MC_PET_MIN_VALID_EPOCH) return false;
    int tz = pet ? pet->tz_offset_sec : MC_PET_DEFAULT_TZ_SEC;
    int64_t sod = local_sec_of_day(epoch, tz);
    int hr = (int)(sod / 3600LL);
    return (hr >= MC_PET_SLEEP_START_HR || hr < MC_PET_SLEEP_END_HR);
}

/* Exact O(days) calculation of awake seconds in [t0, t1), awake = [07:00, 21:00) local */
static int64_t calc_awake_seconds(int64_t t0, int64_t t1, int tz_offset_sec) {
    if (t1 <= t0) return 0;
    const int64_t awake_start = (int64_t)MC_PET_SLEEP_END_HR * 3600LL;   /* 25200 */
    const int64_t awake_end   = (int64_t)MC_PET_SLEEP_START_HR * 3600LL; /* 75600 */
    int64_t total = 0;
    int64_t cur = t0;
    int guard = 0;

    while (cur < t1 && guard < 16) {
        guard++;
        int64_t day = local_day_index(cur, tz_offset_sec);
        int64_t day_base = day * 86400LL - (int64_t)tz_offset_sec;
        int64_t next_day = day_base + 86400LL;
        int64_t seg_end = (t1 < next_day) ? t1 : next_day;

        int64_t a0 = day_base + awake_start;
        int64_t a1 = day_base + awake_end;
        int64_t ov0 = (cur > a0) ? cur : a0;
        int64_t ov1 = (seg_end < a1) ? seg_end : a1;
        if (ov1 > ov0) {
            total += (ov1 - ov0);
        }
        cur = seg_end;
    }
    return total;
}

static void update_album_record(McPetState *pet, bool just_reached_adult) {
    if (!pet || pet->species < 0 || pet->species >= MC_PET_SPECIES_COUNT) return;
    McPetAlbumEntry *ent = &pet->album[pet->species];
    if (pet->days_alive > ent->best_days) {
        ent->best_days = pet->days_alive;
    }
    if (pet->stage >= MC_PET_STAGE_ADULT) {
        ent->adult_unlocked = true;
        if (just_reached_adult) {
            ent->raised_count++;
        }
    }
}

/* Recompute non-transient baseline status from current attributes & clock */
static McPetStatus compute_baseline_status(const McPetState *pet, int64_t now_epoch) {
    if (!pet || !pet->active) return MC_PET_STAT_NORMAL;
    if (pet->status == MC_PET_STAT_RUNAWAY) return MC_PET_STAT_RUNAWAY;
    if (pet->vacation_mode) return MC_PET_STAT_VACATION;
    if (pet->stage == MC_PET_STAGE_EGG) return MC_PET_STAT_NORMAL;

    /* Severe health / sick state still sleeps safely at night, shows sick in daytime */
    if (pet->clock_valid && mc_pet_is_sleep_hour(pet, now_epoch)) {
        return MC_PET_STAT_SLEEPING;
    }
    if (pet->health <= 35) {
        return MC_PET_STAT_SICK;
    }
    if (pet->hunger <= 30 || pet->mood <= 30 || pet->neglect_awake_sec >= PET_ANGRY_NEGLECT_SEC) {
        return MC_PET_STAT_ANGRY;
    }
    return MC_PET_STAT_NORMAL;
}

static bool pet_is_transient_status(McPetStatus st) {
    return (st == MC_PET_STAT_HAPPY || st == MC_PET_STAT_EATING || st == MC_PET_STAT_PLAYING);
}

static bool apply_xp_and_check_evolve(McPetState *pet, int xp_add) {
    if (!pet || pet->stage == MC_PET_STAGE_EGG || xp_add <= 0) return false;
    pet->growth_xp = clamp_int(pet->growth_xp + xp_add, 0, 9999);
    bool evolved = false;
    if (pet->stage == MC_PET_STAGE_BABY && pet->growth_xp >= MC_PET_XP_TEEN) {
        pet->stage = MC_PET_STAGE_TEEN;
        evolved = true;
    }
    if (pet->stage == MC_PET_STAGE_TEEN && pet->growth_xp >= MC_PET_XP_ADULT) {
        pet->stage = MC_PET_STAGE_ADULT;
        evolved = true;
        update_album_record(pet, true);
    }
    return evolved;
}

static void advance_awake_substep(McPetState *pet, int32_t dt_sec, McPetEvent *out_evt) {
    if (dt_sec <= 0 || !pet->active || pet->stage == MC_PET_STAGE_EGG ||
        pet->vacation_mode || pet->status == MC_PET_STAT_RUNAWAY) {
        return;
    }

    McPetStatus prev_base = pet->status;
    if (pet_is_transient_status(prev_base) || prev_base == MC_PET_STAT_SLEEPING) {
        if (pet->health <= 35) prev_base = MC_PET_STAT_SICK;
        else if (pet->hunger <= 30 || pet->mood <= 30 || pet->neglect_awake_sec >= PET_ANGRY_NEGLECT_SEC)
            prev_base = MC_PET_STAT_ANGRY;
        else prev_base = MC_PET_STAT_NORMAL;
    }

    /* 1. Neglect timer */
    if (pet->neglect_awake_sec < 100000000) {
        pet->neglect_awake_sec += dt_sec;
    }

    /* 2. Hunger decay: 2.5 pts / awake hour */
    pet->acc_hunger_sec += dt_sec;
    if (pet->acc_hunger_sec >= PET_HUNGER_SEC_PER_PT) {
        int drop = pet->acc_hunger_sec / PET_HUNGER_SEC_PER_PT;
        pet->acc_hunger_sec %= PET_HUNGER_SEC_PER_PT;
        pet->hunger = clamp_int(pet->hunger - drop, 0, 100);
    }

    /* 3. Poop generation: 1 every 12 awake hours (max 3) */
    if (pet->poop_count < MC_PET_MAX_POOP) {
        pet->acc_poop_sec += dt_sec;
        while (pet->acc_poop_sec >= PET_POOP_INTERVAL_SEC && pet->poop_count < MC_PET_MAX_POOP) {
            pet->acc_poop_sec -= PET_POOP_INTERVAL_SEC;
            pet->poop_count++;
        }
    } else {
        pet->acc_poop_sec = 0;
    }

    /* 4. Cleanliness decay: 1.5/hr base + 1.0/hr per poop */
    {
        int64_t rate = 15 + (int64_t)pet->poop_count * 10;
        int64_t acc = (int64_t)pet->acc_clean_psec + rate * (int64_t)dt_sec;
        if (acc >= PET_PSEC_PER_PT) {
            int drop = (int)(acc / PET_PSEC_PER_PT);
            acc %= PET_PSEC_PER_PT;
            pet->clean = clamp_int(pet->clean - drop, 0, 100);
        }
        pet->acc_clean_psec = (int32_t)acc;
    }

    /* 5. Mood decay: 2.0/hr base + 0.5/hr per poop */
    {
        int64_t rate = 20 + (int64_t)pet->poop_count * 5;
        int64_t acc = (int64_t)pet->acc_mood_psec + rate * (int64_t)dt_sec;
        if (acc >= PET_PSEC_PER_PT) {
            int drop = (int)(acc / PET_PSEC_PER_PT);
            acc %= PET_PSEC_PER_PT;
            pet->mood = clamp_int(pet->mood - drop, 0, 100);
        }
        pet->acc_mood_psec = (int32_t)acc;
    }

    /* 6. Health decay (only when poorly cared for) or gentle self-healing */
    if (pet->hunger < 25 || pet->mood < 25 || pet->poop_count >= 2) {
        int64_t rate = (pet->hunger == 0) ? 35 : 30; /* 3.0~3.5 / awake hour */
        int64_t acc = (int64_t)pet->acc_health_psec + rate * (int64_t)dt_sec;
        if (acc >= PET_PSEC_PER_PT) {
            int drop = (int)(acc / PET_PSEC_PER_PT);
            acc %= PET_PSEC_PER_PT;
            pet->health = clamp_int(pet->health - drop, 0, 100);
        }
        pet->acc_health_psec = (int32_t)acc;
        pet->acc_heal_sec = 0;
    } else if (pet->hunger >= 50 && pet->mood >= 50 && pet->poop_count == 0 && pet->health < 100) {
        pet->acc_heal_sec += dt_sec;
        if (pet->acc_heal_sec >= PET_HEAL_SEC_PER_PT) {
            int gain = pet->acc_heal_sec / PET_HEAL_SEC_PER_PT;
            pet->acc_heal_sec %= PET_HEAL_SEC_PER_PT;
            pet->health = clamp_int(pet->health + gain, 0, 100);
        }
        pet->acc_health_psec = 0;
    }

    /* 7. Sick endurance & runaway check (gentle 5-6 total days without care) */
    if (pet->health <= 35) {
        if (pet->sick_awake_sec < 100000000) {
            pet->sick_awake_sec += dt_sec;
        }
        if (pet->sick_awake_sec >= PET_RUNAWAY_SICK_SEC && pet->health <= 10) {
            pet->status = MC_PET_STAT_RUNAWAY;
            pet->rescue_stars = 0;
            pet->dirty = true;
            if (out_evt) *out_evt = MC_PET_EVT_STATUS_RUNAWAY;
            return;
        }
        if (prev_base != MC_PET_STAT_SICK && out_evt && *out_evt != MC_PET_EVT_STATUS_RUNAWAY) {
            *out_evt = MC_PET_EVT_STATUS_SICK;
        }
    } else {
        pet->sick_awake_sec = 0;
        if (prev_base != MC_PET_STAT_ANGRY &&
            (pet->hunger <= 30 || pet->mood <= 30 || pet->neglect_awake_sec >= PET_ANGRY_NEGLECT_SEC)) {
            if (out_evt && *out_evt == MC_PET_EVT_NONE) {
                *out_evt = MC_PET_EVT_STATUS_ANGRY;
            }
        }
    }

    pet->dirty = true;
}

static void advance_awake_seconds(McPetState *pet, int64_t total_awake_sec, McPetEvent *out_evt) {
    int64_t rem = total_awake_sec;
    while (rem > 0 && pet->status != MC_PET_STAT_RUNAWAY) {
        int32_t step = (rem > PET_DECAY_STEP_SEC) ? PET_DECAY_STEP_SEC : (int32_t)rem;
        advance_awake_substep(pet, step, out_evt);
        rem -= step;
    }
}

void mc_pet_init(McPetState *pet, const char *data_dir) {
    if (!pet) return;
    memset(pet, 0, sizeof(*pet));
    if (data_dir && data_dir[0]) {
        snprintf(pet->data_dir, sizeof(pet->data_dir), "%.255s", data_dir);
    }
    pet->tz_offset_sec = MC_PET_DEFAULT_TZ_SEC;
    pet->hunger = 100;
    pet->mood = 100;
    pet->clean = 100;
    pet->health = 100;
    pet->status = MC_PET_STAT_NORMAL;
    pet->rng_state = 0x2026D001u;
}

void mc_pet_set_tz_offset(McPetState *pet, int tz_offset_sec) {
    if (!pet) return;
    pet->tz_offset_sec = clamp_int(tz_offset_sec, -12 * 3600, 14 * 3600);
}

bool mc_pet_load(McPetState *pet) {
    if (!pet || !pet->data_dir[0]) return false;
    char path[300];
    snprintf(path, sizeof(path), "%.255s/pet.conf", pet->data_dir);
    FILE *f = fopen(path, "r");
    if (!f) return false;

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        int v = 0;
        long long lv = 0;
        int idx = 0;
        if (sscanf(line, "active=%d", &v) == 1) pet->active = (v != 0);
        else if (sscanf(line, "species=%d", &v) == 1) pet->species = v;
        else if (sscanf(line, "stage=%d", &v) == 1) pet->stage = v;
        else if (sscanf(line, "egg_taps=%d", &v) == 1) pet->egg_taps = v;
        else if (sscanf(line, "hunger=%d", &v) == 1) pet->hunger = v;
        else if (sscanf(line, "mood=%d", &v) == 1) pet->mood = v;
        else if (sscanf(line, "clean=%d", &v) == 1) pet->clean = v;
        else if (sscanf(line, "health=%d", &v) == 1) pet->health = v;
        else if (sscanf(line, "growth_xp=%d", &v) == 1) pet->growth_xp = v;
        else if (sscanf(line, "days_alive=%d", &v) == 1) pet->days_alive = v;
        else if (sscanf(line, "poop_count=%d", &v) == 1) pet->poop_count = v;
        else if (sscanf(line, "treats=%d", &v) == 1) pet->treats = v;
        else if (sscanf(line, "rescue_stars=%d", &v) == 1) pet->rescue_stars = v;
        else if (sscanf(line, "status=%d", &v) == 1) pet->status = (McPetStatus)v;
        else if (sscanf(line, "vacation_mode=%d", &v) == 1) pet->vacation_mode = (v != 0);
        else if (sscanf(line, "tz_offset_sec=%d", &v) == 1) pet->tz_offset_sec = v;
        else if (sscanf(line, "born_epoch=%lld", &lv) == 1) pet->born_epoch = (int64_t)lv;
        else if (sscanf(line, "last_valid_epoch=%lld", &lv) == 1) pet->last_valid_epoch = (int64_t)lv;
        else if (sscanf(line, "last_day_index=%lld", &lv) == 1) pet->last_day_index = (int64_t)lv;
        else if (sscanf(line, "acc_hunger_sec=%d", &v) == 1) pet->acc_hunger_sec = v;
        else if (sscanf(line, "acc_mood_psec=%d", &v) == 1) pet->acc_mood_psec = v;
        else if (sscanf(line, "acc_clean_psec=%d", &v) == 1) pet->acc_clean_psec = v;
        else if (sscanf(line, "acc_poop_sec=%d", &v) == 1) pet->acc_poop_sec = v;
        else if (sscanf(line, "acc_health_psec=%d", &v) == 1) pet->acc_health_psec = v;
        else if (sscanf(line, "acc_heal_sec=%d", &v) == 1) pet->acc_heal_sec = v;
        else if (sscanf(line, "neglect_awake_sec=%d", &v) == 1) pet->neglect_awake_sec = v;
        else if (sscanf(line, "sick_awake_sec=%d", &v) == 1) pet->sick_awake_sec = v;
        else if (sscanf(line, "offline_day_sec=%d", &v) == 1) pet->offline_day_sec = v;
        else if (sscanf(line, "album_adult_%d=%d", &idx, &v) == 2 &&
                 idx >= 0 && idx < MC_PET_SPECIES_COUNT) {
            pet->album[idx].adult_unlocked = (v != 0);
        } else if (sscanf(line, "album_best_days_%d=%d", &idx, &v) == 2 &&
                   idx >= 0 && idx < MC_PET_SPECIES_COUNT) {
            pet->album[idx].best_days = (v > 0) ? v : 0;
        } else if (sscanf(line, "album_raised_%d=%d", &idx, &v) == 2 &&
                   idx >= 0 && idx < MC_PET_SPECIES_COUNT) {
            pet->album[idx].raised_count = (v > 0) ? v : 0;
        }
    }
    fclose(f);

    /* Sanitize & clamp all loaded values */
    pet->species = clamp_int(pet->species, 0, MC_PET_SPECIES_COUNT - 1);
    pet->stage = clamp_int(pet->stage, MC_PET_STAGE_EGG, MC_PET_STAGE_ADULT);
    pet->egg_taps = clamp_int(pet->egg_taps, 0, MC_PET_EGG_TAPS_NEEDED);
    pet->hunger = clamp_int(pet->hunger, 0, 100);
    pet->mood = clamp_int(pet->mood, 0, 100);
    pet->clean = clamp_int(pet->clean, 0, 100);
    pet->health = clamp_int(pet->health, 0, 100);
    pet->growth_xp = clamp_int(pet->growth_xp, 0, 9999);
    pet->days_alive = clamp_int(pet->days_alive, 0, 99999);
    pet->poop_count = clamp_int(pet->poop_count, 0, MC_PET_MAX_POOP);
    pet->treats = clamp_int(pet->treats, 0, MC_PET_MAX_TREATS);
    pet->rescue_stars = clamp_int(pet->rescue_stars, 0, MC_PET_RESCUE_TARGET);
    pet->tz_offset_sec = clamp_int(pet->tz_offset_sec, -12 * 3600, 14 * 3600);
    if ((int)pet->status < MC_PET_STAT_NORMAL || (int)pet->status > MC_PET_STAT_VACATION) {
        pet->status = MC_PET_STAT_NORMAL;
    }
    if (pet_is_transient_status(pet->status)) {
        pet->status = MC_PET_STAT_NORMAL;
    }
    if (pet->vacation_mode && pet->status != MC_PET_STAT_RUNAWAY) {
        pet->status = MC_PET_STAT_VACATION;
    }
    if (pet->acc_hunger_sec < 0) pet->acc_hunger_sec = 0;
    if (pet->acc_mood_psec < 0) pet->acc_mood_psec = 0;
    if (pet->acc_clean_psec < 0) pet->acc_clean_psec = 0;
    if (pet->acc_poop_sec < 0) pet->acc_poop_sec = 0;
    if (pet->acc_health_psec < 0) pet->acc_health_psec = 0;
    if (pet->acc_heal_sec < 0) pet->acc_heal_sec = 0;
    if (pet->neglect_awake_sec < 0) pet->neglect_awake_sec = 0;
    if (pet->sick_awake_sec < 0) pet->sick_awake_sec = 0;
    if (pet->offline_day_sec < 0) pet->offline_day_sec = 0;

    pet->has_runtime_tick = false;
    pet->last_tick_ms = 0;
    pet->transient_until_ms = 0;
    pet->egg_wobble_until_ms = 0;
    pet->dirty = false;
    return true;
}

bool mc_pet_save(McPetState *pet) {
    if (!pet || !pet->data_dir[0]) return false;
    char tmp[320], dst[300];
    snprintf(tmp, sizeof(tmp), "%.255s/pet.conf.tmp", pet->data_dir);
    snprintf(dst, sizeof(dst), "%.255s/pet.conf", pet->data_dir);

    FILE *f = fopen(tmp, "w");
    if (!f) return false;

    fprintf(f, "version=1\n");
    fprintf(f, "active=%d\n", pet->active ? 1 : 0);
    fprintf(f, "species=%d\n", pet->species);
    fprintf(f, "stage=%d\n", pet->stage);
    fprintf(f, "egg_taps=%d\n", pet->egg_taps);
    fprintf(f, "hunger=%d\n", pet->hunger);
    fprintf(f, "mood=%d\n", pet->mood);
    fprintf(f, "clean=%d\n", pet->clean);
    fprintf(f, "health=%d\n", pet->health);
    fprintf(f, "growth_xp=%d\n", pet->growth_xp);
    fprintf(f, "days_alive=%d\n", pet->days_alive);
    fprintf(f, "poop_count=%d\n", pet->poop_count);
    fprintf(f, "treats=%d\n", pet->treats);
    fprintf(f, "rescue_stars=%d\n", pet->rescue_stars);
    fprintf(f, "status=%d\n", (int)pet->status);
    fprintf(f, "vacation_mode=%d\n", pet->vacation_mode ? 1 : 0);
    fprintf(f, "tz_offset_sec=%d\n", pet->tz_offset_sec);
    fprintf(f, "born_epoch=%lld\n", (long long)pet->born_epoch);
    fprintf(f, "last_valid_epoch=%lld\n", (long long)pet->last_valid_epoch);
    fprintf(f, "last_day_index=%lld\n", (long long)pet->last_day_index);
    fprintf(f, "acc_hunger_sec=%d\n", (int)pet->acc_hunger_sec);
    fprintf(f, "acc_mood_psec=%d\n", (int)pet->acc_mood_psec);
    fprintf(f, "acc_clean_psec=%d\n", (int)pet->acc_clean_psec);
    fprintf(f, "acc_poop_sec=%d\n", (int)pet->acc_poop_sec);
    fprintf(f, "acc_health_psec=%d\n", (int)pet->acc_health_psec);
    fprintf(f, "acc_heal_sec=%d\n", (int)pet->acc_heal_sec);
    fprintf(f, "neglect_awake_sec=%d\n", (int)pet->neglect_awake_sec);
    fprintf(f, "sick_awake_sec=%d\n", (int)pet->sick_awake_sec);
    fprintf(f, "offline_day_sec=%d\n", (int)pet->offline_day_sec);

    for (int i = 0; i < MC_PET_SPECIES_COUNT; i++) {
        fprintf(f, "album_adult_%d=%d\n", i, pet->album[i].adult_unlocked ? 1 : 0);
        fprintf(f, "album_best_days_%d=%d\n", i, pet->album[i].best_days);
        fprintf(f, "album_raised_%d=%d\n", i, pet->album[i].raised_count);
    }

    int err = ferror(f);
    if (fflush(f) != 0) err = 1;
    if (fclose(f) != 0) err = 1;
    if (err) {
        remove(tmp);
        return false;
    }
    if (rename(tmp, dst) != 0) {
        remove(tmp);
        return false;
    }
    pet->dirty = false;
    pet->last_save_ms = pet->last_tick_ms;
    return true;
}

bool mc_pet_start_new(McPetState *pet, int species_or_random,
                      int64_t now_epoch, uint64_t now_ms, McPetActionResult *out) {
    init_result(out);
    if (!pet) return false;

    /* Keep existing commemorative album & unspent learning treats! */
    int chosen = species_or_random;
    if (chosen < 0 || chosen >= MC_PET_SPECIES_COUNT) {
        pet->rng_state ^= (uint32_t)(now_epoch & 0xFFFFFFFFu) ^ (uint32_t)(now_ms & 0xFFFFFFFFu);
        chosen = (int)(pet_rng_next(pet) % (uint32_t)MC_PET_SPECIES_COUNT);
    }

    pet->active = true;
    pet->species = chosen;
    pet->stage = MC_PET_STAGE_EGG;
    pet->egg_taps = 0;
    pet->hunger = 100;
    pet->mood = 100;
    pet->clean = 100;
    pet->health = 100;
    pet->growth_xp = 0;
    pet->days_alive = 0;
    pet->poop_count = 0;
    pet->rescue_stars = 0;
    pet->status = MC_PET_STAT_NORMAL;
    pet->vacation_mode = false;

    pet->acc_hunger_sec = 0;
    pet->acc_mood_psec = 0;
    pet->acc_clean_psec = 0;
    pet->acc_poop_sec = 0;
    pet->acc_health_psec = 0;
    pet->acc_heal_sec = 0;
    pet->neglect_awake_sec = 0;
    pet->sick_awake_sec = 0;
    pet->offline_day_sec = 0;

    pet->clock_valid = (now_epoch >= MC_PET_MIN_VALID_EPOCH);
    pet->born_epoch = pet->clock_valid ? now_epoch : 0;
    pet->last_valid_epoch = pet->clock_valid ? now_epoch : 0;
    pet->last_day_index = pet->clock_valid ? local_day_index(now_epoch, pet->tz_offset_sec) : 0;

    pet->last_tick_ms = now_ms;
    pet->has_runtime_tick = true;
    pet->transient_until_ms = 0;
    pet->egg_wobble_until_ms = now_ms + PET_EGG_WOBBLE_MS;
    pet->last_egg_tap_ms = 0;
    pet->last_feed_ms = 0;
    pet->last_pet_ms = 0;
    pet->last_play_ms = 0;
    pet->dirty = true;

    if (out) {
        out->event = MC_PET_EVT_NEW_EGG;
        out->voice_id = "v_pet_egg_new";
    }
    return true;
}

bool mc_pet_hatch_tap(McPetState *pet, uint64_t now_ms, McPetActionResult *out) {
    init_result(out);
    if (!pet || !pet->active || pet->stage != MC_PET_STAGE_EGG) {
        if (out) out->event = MC_PET_EVT_BLOCKED_STATUS;
        return false;
    }
    if (pet->last_egg_tap_ms > 0 && now_ms >= pet->last_egg_tap_ms &&
        (now_ms - pet->last_egg_tap_ms) < PET_EGG_TAP_CD_MS) {
        if (out) out->event = MC_PET_EVT_COOLDOWN;
        return false;
    }

    pet->last_egg_tap_ms = now_ms;
    pet->egg_taps++;
    pet->egg_wobble_until_ms = now_ms + PET_EGG_WOBBLE_MS;
    pet->dirty = true;

    if (pet->egg_taps < MC_PET_EGG_TAPS_NEEDED) {
        if (out) {
            out->event = MC_PET_EVT_EGG_TAP;
            out->voice_id = "v_pet_egg_tap";
        }
        return true;
    }

    /* Crack open into Stage 1 Baby! */
    pet->stage = MC_PET_STAGE_BABY;
    pet->egg_taps = MC_PET_EGG_TAPS_NEEDED;
    pet->hunger = 85;
    pet->mood = 90;
    pet->clean = 100;
    pet->health = 100;
    pet->growth_xp = 0;
    pet->days_alive = 1;
    pet->poop_count = 0;
    pet->status = MC_PET_STAT_HAPPY;
    pet->transient_until_ms = now_ms + 5000u;
    pet->neglect_awake_sec = 0;
    pet->sick_awake_sec = 0;
    update_album_record(pet, false);

    if (out) {
        out->event = MC_PET_EVT_HATCHED;
        out->evolved = true;
        out->voice_id = mc_pet_species_greet_voice(pet->species);
    }
    return true;
}

bool mc_pet_tick(McPetState *pet, int64_t now_epoch, uint64_t now_ms, McPetActionResult *out) {
    init_result(out);
    if (!pet || !pet->active) return false;

    bool important_change = false;
    McPetEvent decay_evt = MC_PET_EVT_NONE;
    bool valid_now = (now_epoch >= MC_PET_MIN_VALID_EPOCH);
    pet->clock_valid = valid_now;

    /* 1. Compute protected elapsed awake seconds */
    if (!valid_now) {
        /* Unsynced offline RTC mode (e.g. E1 reset to 2019): NEVER trust epoch!
         * Advance gently ONLY by monotonic runtime elapsed ms. */
        if (pet->has_runtime_tick && now_ms > pet->last_tick_ms) {
            uint64_t dms = now_ms - pet->last_tick_ms;
            int64_t dsec = (int64_t)(dms / 1000u);
            if (dsec > MC_PET_JUMP_CLAMP_SEC) dsec = MC_PET_JUMP_CLAMP_SEC;
            if (dsec > 0 && pet->stage > MC_PET_STAGE_EGG &&
                !pet->vacation_mode && pet->status != MC_PET_STAT_RUNAWAY) {
                advance_awake_seconds(pet, dsec, &decay_evt);
                pet->offline_day_sec += (int32_t)dsec;
                while (pet->offline_day_sec >= PET_OFFLINE_DAY_AWAKE_SEC) {
                    pet->offline_day_sec -= PET_OFFLINE_DAY_AWAKE_SEC;
                    pet->days_alive++;
                    update_album_record(pet, false);
                    pet->dirty = true;
                }
            }
        }
    } else {
        /* Valid wall clock (>= 2025-01-01) with strict anti-kill jump guard */
        if (pet->last_valid_epoch < MC_PET_MIN_VALID_EPOCH) {
            /* Transition from unsynced 2019 clock to real NTP clock:
             * Never subtract 2026 - 2019! If loaded cold from an unsynced save,
             * apply at most 1 hour gentle settle; if already ticking live, 0 extra penalty. */
            if (!pet->has_runtime_tick && pet->stage > MC_PET_STAGE_EGG &&
                !pet->vacation_mode && pet->status != MC_PET_STAT_RUNAWAY &&
                !mc_pet_is_sleep_hour(pet, now_epoch)) {
                advance_awake_seconds(pet, MC_PET_JUMP_CLAMP_SEC, &decay_evt);
            }
            pet->last_valid_epoch = now_epoch;
            if (pet->born_epoch < MC_PET_MIN_VALID_EPOCH) pet->born_epoch = now_epoch;
            pet->last_day_index = local_day_index(now_epoch, pet->tz_offset_sec);
            pet->dirty = true;
        } else if (now_epoch < pet->last_valid_epoch) {
            /* Backward clock jump: 0 penalty, re-anchor baseline cleanly! */
            pet->last_valid_epoch = now_epoch;
            pet->last_day_index = local_day_index(now_epoch, pet->tz_offset_sec);
            pet->dirty = true;
        } else {
            int64_t delta = now_epoch - pet->last_valid_epoch;
            if (delta > MC_PET_MAX_JUMP_SEC) {
                /* Huge forward jump (> 48h, e.g. RTC drift or long power-off):
                 * Protect pet from instant death! Settle at most 1 hour gently. */
                if (pet->stage > MC_PET_STAGE_EGG && !pet->vacation_mode &&
                    pet->status != MC_PET_STAT_RUNAWAY &&
                    !mc_pet_is_sleep_hour(pet, now_epoch)) {
                    advance_awake_seconds(pet, MC_PET_JUMP_CLAMP_SEC, &decay_evt);
                }
                int64_t cur_day = local_day_index(now_epoch, pet->tz_offset_sec);
                if (pet->stage > MC_PET_STAGE_EGG && !pet->vacation_mode &&
                    pet->status != MC_PET_STAT_RUNAWAY && cur_day > pet->last_day_index) {
                    pet->days_alive += 1; /* Gentle +1 day cap on jump */
                    update_album_record(pet, false);
                }
                pet->last_valid_epoch = now_epoch;
                pet->last_day_index = cur_day;
                pet->dirty = true;
            } else if (delta > 0) {
                /* Normal bounded progression (<= 48h): count exact awake hours only! */
                int64_t awake_sec = calc_awake_seconds(pet->last_valid_epoch, now_epoch, pet->tz_offset_sec);
                if (awake_sec > 0 && pet->stage > MC_PET_STAGE_EGG &&
                    !pet->vacation_mode && pet->status != MC_PET_STAT_RUNAWAY) {
                    advance_awake_seconds(pet, awake_sec, &decay_evt);
                }
                int64_t cur_day = local_day_index(now_epoch, pet->tz_offset_sec);
                if (pet->stage > MC_PET_STAGE_EGG && !pet->vacation_mode &&
                    pet->status != MC_PET_STAT_RUNAWAY && cur_day > pet->last_day_index) {
                    int64_t ddays = cur_day - pet->last_day_index;
                    if (ddays > 2) ddays = 2;
                    pet->days_alive += (int)ddays;
                    update_album_record(pet, false);
                    pet->dirty = true;
                }
                pet->last_valid_epoch = now_epoch;
                pet->last_day_index = cur_day;
            }
        }
    }

    pet->last_tick_ms = now_ms;
    pet->has_runtime_tick = true;

    /* 2. Transient animation fallback & live status sync */
    McPetStatus prev_status = pet->status;
    if (pet->status != MC_PET_STAT_RUNAWAY) {
        if (pet->vacation_mode) {
            pet->status = MC_PET_STAT_VACATION;
        } else if (pet_is_transient_status(pet->status)) {
            if (now_ms >= pet->transient_until_ms) {
                pet->status = compute_baseline_status(pet, now_epoch);
            }
        } else {
            pet->status = compute_baseline_status(pet, now_epoch);
        }
    }

    if (pet->status != prev_status) {
        important_change = true;
        pet->dirty = true;
    }

    /* 3. Emit high-priority transition event */
    if (decay_evt != MC_PET_EVT_NONE) {
        important_change = true;
        if (out) {
            out->event = decay_evt;
            if (decay_evt == MC_PET_EVT_STATUS_ANGRY) out->voice_id = "v_pet_angry";
            else if (decay_evt == MC_PET_EVT_STATUS_SICK) out->voice_id = "v_pet_sick";
            else if (decay_evt == MC_PET_EVT_STATUS_RUNAWAY) out->voice_id = "v_pet_runaway";
        }
    }

    /* 4. Periodic autosave signal */
    if (pet->dirty && (pet->last_save_ms == 0 ||
                       (now_ms >= pet->last_save_ms && (now_ms - pet->last_save_ms) >= PET_AUTOSAVE_HINT_MS))) {
        important_change = true;
    }

    return important_change;
}

bool mc_pet_feed(McPetState *pet, bool use_treat, uint64_t now_ms, McPetActionResult *out) {
    init_result(out);
    if (!pet || !pet->active || pet->stage == MC_PET_STAGE_EGG ||
        pet->vacation_mode || pet->status == MC_PET_STAT_RUNAWAY ||
        pet->status == MC_PET_STAT_SLEEPING) {
        if (out) {
            out->event = MC_PET_EVT_BLOCKED_STATUS;
            if (pet && pet->status == MC_PET_STAT_SLEEPING) out->voice_id = "v_pet_sleep";
            else if (pet && pet->status == MC_PET_STAT_RUNAWAY) out->voice_id = "v_pet_runaway_hint";
        }
        return false;
    }

    if (use_treat && pet->treats <= 0) {
        if (out) {
            out->event = MC_PET_EVT_NO_TREAT;
            out->voice_id = "v_pet_need_study";
        }
        return false;
    }

    if (!use_treat && pet->last_feed_ms > 0 && now_ms >= pet->last_feed_ms &&
        (now_ms - pet->last_feed_ms) < PET_FEED_CD_MS) {
        if (out) out->event = MC_PET_EVT_COOLDOWN;
        return false;
    }

    int xp = 0;
    if (use_treat) {
        pet->treats--;
        pet->hunger = clamp_int(pet->hunger + 40, 0, 100);
        pet->mood = clamp_int(pet->mood + 30, 0, 100);
        pet->health = clamp_int(pet->health + 10, 0, 100);
        xp = 25; /* Double+ growth XP for learning-earned luxury treat! */
    } else {
        int was_hunger = pet->hunger;
        pet->hunger = clamp_int(pet->hunger + 25, 0, 100);
        pet->mood = clamp_int(pet->mood + 6, 0, 100);
        xp = (was_hunger < 95) ? 12 : 2;
    }

    pet->neglect_awake_sec = 0;
    pet->acc_hunger_sec = 0;
    pet->last_feed_ms = now_ms;
    bool evolved = apply_xp_and_check_evolve(pet, xp);

    /* If sick and still <= 35 health, stay sick until healed; otherwise enjoy meal! */
    if (pet->health > 35) {
        pet->sick_awake_sec = 0;
        pet->status = MC_PET_STAT_EATING;
        pet->transient_until_ms = now_ms + PET_TRANSIENT_MS;
    } else {
        pet->status = MC_PET_STAT_SICK;
    }
    pet->dirty = true;

    if (out) {
        out->evolved = evolved;
        out->xp_delta = xp;
        out->treat_delta = use_treat ? -1 : 0;
        if (evolved) {
            out->event = MC_PET_EVT_EVOLVED;
            out->voice_id = (pet->stage == MC_PET_STAGE_ADULT) ? "v_pet_adult" : "v_pet_grow";
        } else if (use_treat) {
            out->event = MC_PET_EVT_FED_TREAT;
            out->voice_id = "v_pet_feed_treat";
        } else {
            out->event = MC_PET_EVT_FED_NORMAL;
            out->voice_id = "v_pet_feed_ok";
        }
    }
    return true;
}

bool mc_pet_pet_head(McPetState *pet, uint64_t now_ms, McPetActionResult *out) {
    init_result(out);
    if (!pet || !pet->active || pet->stage == MC_PET_STAGE_EGG ||
        pet->vacation_mode || pet->status == MC_PET_STAT_RUNAWAY ||
        pet->status == MC_PET_STAT_SLEEPING) {
        if (out) {
            out->event = MC_PET_EVT_BLOCKED_STATUS;
            if (pet && pet->status == MC_PET_STAT_SLEEPING) out->voice_id = "v_pet_sleep";
            else if (pet && pet->status == MC_PET_STAT_RUNAWAY) out->voice_id = "v_pet_runaway_hint";
        }
        return false;
    }

    if (pet->last_pet_ms > 0 && now_ms >= pet->last_pet_ms &&
        (now_ms - pet->last_pet_ms) < PET_PET_CD_MS) {
        if (out) out->event = MC_PET_EVT_COOLDOWN;
        return false;
    }

    pet->last_pet_ms = now_ms;
    pet->neglect_awake_sec = 0;
    int xp = (pet->health > 35) ? 6 : 2;
    pet->mood = clamp_int(pet->mood + ((pet->health > 35) ? 12 : 5), 0, 100);
    bool evolved = apply_xp_and_check_evolve(pet, xp);

    if (pet->health > 35) {
        pet->status = MC_PET_STAT_HAPPY;
        pet->transient_until_ms = now_ms + PET_TRANSIENT_MS;
    }
    pet->dirty = true;

    if (out) {
        out->evolved = evolved;
        out->xp_delta = xp;
        if (evolved) {
            out->event = MC_PET_EVT_EVOLVED;
            out->voice_id = (pet->stage == MC_PET_STAGE_ADULT) ? "v_pet_adult" : "v_pet_grow";
        } else {
            out->event = MC_PET_EVT_PETTED;
            out->voice_id = (pet->health > 35) ? "v_pet_pet_happy" : "v_pet_sick";
        }
    }
    return true;
}

bool mc_pet_play(McPetState *pet, uint64_t now_ms, McPetActionResult *out) {
    init_result(out);
    if (!pet || !pet->active || pet->stage == MC_PET_STAGE_EGG ||
        pet->vacation_mode || pet->status == MC_PET_STAT_RUNAWAY ||
        pet->status == MC_PET_STAT_SLEEPING || pet->status == MC_PET_STAT_SICK) {
        if (out) {
            out->event = MC_PET_EVT_BLOCKED_STATUS;
            if (pet && pet->status == MC_PET_STAT_SICK) out->voice_id = "v_pet_sick";
            else if (pet && pet->status == MC_PET_STAT_SLEEPING) out->voice_id = "v_pet_sleep";
            else if (pet && pet->status == MC_PET_STAT_RUNAWAY) out->voice_id = "v_pet_runaway_hint";
        }
        return false;
    }

    if (pet->last_play_ms > 0 && now_ms >= pet->last_play_ms &&
        (now_ms - pet->last_play_ms) < PET_PLAY_CD_MS) {
        if (out) out->event = MC_PET_EVT_COOLDOWN;
        return false;
    }

    pet->last_play_ms = now_ms;
    pet->neglect_awake_sec = 0;
    pet->mood = clamp_int(pet->mood + 18, 0, 100);
    pet->hunger = clamp_int(pet->hunger - 4, 0, 100);
    int xp = 10;
    bool evolved = apply_xp_and_check_evolve(pet, xp);

    pet->status = MC_PET_STAT_PLAYING;
    pet->transient_until_ms = now_ms + PET_TRANSIENT_MS;
    pet->dirty = true;

    if (out) {
        out->evolved = evolved;
        out->xp_delta = xp;
        if (evolved) {
            out->event = MC_PET_EVT_EVOLVED;
            out->voice_id = (pet->stage == MC_PET_STAGE_ADULT) ? "v_pet_adult" : "v_pet_grow";
        } else {
            out->event = MC_PET_EVT_PLAYED;
            out->voice_id = "v_pet_play_fun";
        }
    }
    return true;
}

bool mc_pet_clean_or_heal(McPetState *pet, uint64_t now_ms, McPetActionResult *out) {
    init_result(out);
    if (!pet || !pet->active || pet->stage == MC_PET_STAGE_EGG ||
        pet->vacation_mode || pet->status == MC_PET_STAT_RUNAWAY ||
        pet->status == MC_PET_STAT_SLEEPING) {
        if (out) {
            out->event = MC_PET_EVT_BLOCKED_STATUS;
            if (pet && pet->status == MC_PET_STAT_SLEEPING) out->voice_id = "v_pet_sleep";
            else if (pet && pet->status == MC_PET_STAT_RUNAWAY) out->voice_id = "v_pet_runaway_hint";
        }
        return false;
    }

    bool need_heal = (pet->status == MC_PET_STAT_SICK || pet->health < 75);
    int had_poop = pet->poop_count;
    int was_clean = pet->clean;

    pet->poop_count = 0;
    pet->acc_poop_sec = 0;
    pet->acc_clean_psec = 0;
    pet->clean = 100;
    pet->neglect_awake_sec = 0;

    int xp = 0;
    McPetEvent evt = MC_PET_EVT_CLEANED;
    const char *voice = "v_pet_clean_ok";

    if (need_heal) {
        int next_hp = pet->health + 45;
        if (next_hp < 85) next_hp = 85;
        pet->health = clamp_int(next_hp, 0, 100);
        pet->mood = clamp_int(pet->mood + 15, 0, 100);
        pet->sick_awake_sec = 0;
        pet->acc_health_psec = 0;
        xp = 10;
        evt = MC_PET_EVT_HEALED;
        voice = "v_pet_heal_ok";
    } else if (had_poop > 0 || was_clean < 90) {
        pet->mood = clamp_int(pet->mood + 8, 0, 100);
        xp = 8;
    } else {
        pet->mood = clamp_int(pet->mood + 2, 0, 100);
        xp = 0;
    }

    bool evolved = apply_xp_and_check_evolve(pet, xp);
    pet->status = MC_PET_STAT_HAPPY;
    pet->transient_until_ms = now_ms + PET_TRANSIENT_MS;
    pet->dirty = true;

    if (out) {
        out->evolved = evolved;
        out->xp_delta = xp;
        if (evolved) {
            out->event = MC_PET_EVT_EVOLVED;
            out->voice_id = (pet->stage == MC_PET_STAGE_ADULT) ? "v_pet_adult" : "v_pet_grow";
        } else {
            out->event = evt;
            out->voice_id = voice;
        }
    }
    return true;
}

bool mc_pet_toggle_vacation(McPetState *pet, uint64_t now_ms, McPetActionResult *out) {
    init_result(out);
    if (!pet || !pet->active || pet->status == MC_PET_STAT_RUNAWAY) {
        if (out) {
            out->event = MC_PET_EVT_BLOCKED_STATUS;
            if (pet && pet->status == MC_PET_STAT_RUNAWAY) out->voice_id = "v_pet_runaway_hint";
        }
        return false;
    }

    pet->vacation_mode = !pet->vacation_mode;
    pet->dirty = true;

    if (pet->vacation_mode) {
        pet->status = MC_PET_STAT_VACATION;
        if (out) {
            out->event = MC_PET_EVT_VACATION_ON;
            out->voice_id = "v_pet_vacation_on";
        }
    } else {
        pet->neglect_awake_sec = 0;
        pet->status = MC_PET_STAT_HAPPY;
        pet->transient_until_ms = now_ms + PET_TRANSIENT_MS;
        if (out) {
            out->event = MC_PET_EVT_VACATION_OFF;
            out->voice_id = "v_pet_vacation_off";
        }
    }
    return true;
}

bool mc_pet_on_study_reward(McPetState *pet, int stars, uint64_t now_ms, McPetActionResult *out) {
    init_result(out);
    if (!pet || !pet->active || stars <= 0) return false;

    if (pet->status == MC_PET_STAT_RUNAWAY) {
        pet->rescue_stars = clamp_int(pet->rescue_stars + stars, 0, MC_PET_RESCUE_TARGET);
        pet->dirty = true;
        if (pet->rescue_stars >= MC_PET_RESCUE_TARGET) {
            /* Joyful homecoming! Keep stage, growth_xp & days_alive intact! */
            pet->rescue_stars = 0;
            pet->hunger = 75;
            pet->mood = 85;
            pet->clean = 85;
            pet->health = 85;
            pet->poop_count = 0;
            pet->acc_hunger_sec = 0;
            pet->acc_mood_psec = 0;
            pet->acc_clean_psec = 0;
            pet->acc_poop_sec = 0;
            pet->acc_health_psec = 0;
            pet->neglect_awake_sec = 0;
            pet->sick_awake_sec = 0;
            pet->status = MC_PET_STAT_HAPPY;
            pet->transient_until_ms = now_ms + 5000u;
            if (out) {
                out->event = MC_PET_EVT_RESCUED;
                out->voice_id = "v_pet_rescued";
            }
        } else {
            if (out) {
                out->event = MC_PET_EVT_RESCUE_PROGRESS;
                out->voice_id = "v_pet_rescue_step";
            }
        }
        return true;
    }

    /* Pet is home: reward luxury meal tickets (+stars) + gentle growth XP! */
    int before = pet->treats;
    pet->treats = clamp_int(pet->treats + stars, 0, MC_PET_MAX_TREATS);
    int added_treats = pet->treats - before;
    int xp = (pet->stage > MC_PET_STAGE_EGG) ? (stars * 8) : 0;
    bool evolved = apply_xp_and_check_evolve(pet, xp);
    pet->dirty = true;

    if (out) {
        out->evolved = evolved;
        out->xp_delta = xp;
        out->treat_delta = added_treats;
        if (evolved) {
            out->event = MC_PET_EVT_EVOLVED;
            out->voice_id = (pet->stage == MC_PET_STAGE_ADULT) ? "v_pet_adult" : "v_pet_grow";
        } else {
            out->event = MC_PET_EVT_STUDY_TREAT;
            out->voice_id = "v_pet_study_treat";
        }
    }
    return true;
}

int mc_pet_stage_next_xp(int stage) {
    if (stage == MC_PET_STAGE_BABY) return MC_PET_XP_TEEN;
    if (stage == MC_PET_STAGE_TEEN) return MC_PET_XP_ADULT;
    return 0;
}

int mc_pet_album_unlocked_count(const McPetState *pet) {
    if (!pet) return 0;
    int cnt = 0;
    for (int i = 0; i < MC_PET_SPECIES_COUNT; i++) {
        if (pet->album[i].adult_unlocked) cnt++;
    }
    return cnt;
}

void mc_pet_eval_anim(const McPetState *pet, uint64_t now_ms, McPetAnimFrame *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->overlay_icon = -1;
    if (!pet || !pet->active) return;

    uint32_t t = (uint32_t)(now_ms % 1000000u);

    /* Egg wobble animation */
    if (pet->stage == MC_PET_STAGE_EGG) {
        if (now_ms < pet->egg_wobble_until_ms) {
            int phase = (int)((now_ms / 85u) % 4u);
            static const int WOBBLE_X[4] = { -4, 0, 4, 0 };
            out->offset_x = WOBBLE_X[phase];
            out->offset_y = (phase & 1) ? -2 : 0;
            out->overlay_icon = MC_PET_ICON_SPARKLE;
            out->overlay_bob_y = -((phase & 1) * 2);
        } else {
            /* Gentle anticipation wiggle every ~2.4s */
            uint32_t cyc = t % 2400u;
            if (cyc < 180u) out->offset_x = -2;
            else if (cyc < 360u) out->offset_x = 2;
        }
        return;
    }

    /* Status-driven animations */
    switch (pet->status) {
        case MC_PET_STAT_HAPPY:
        case MC_PET_STAT_PLAYING: {
            int phase = (int)((t / 160u) % 4u);
            static const int HOP_Y[4] = { 0, -6, -3, 0 };
            static const int HOP_X[4] = { -2, 0, 2, 0 };
            out->offset_y = HOP_Y[phase];
            out->offset_x = HOP_X[phase];
            out->overlay_icon = (pet->status == MC_PET_STAT_PLAYING)
                                    ? MC_PET_ICON_SPARKLE
                                    : MC_PET_ICON_HEART;
            out->overlay_bob_y = -4 - (phase * 2);
            break;
        }
        case MC_PET_STAT_EATING: {
            int phase = (int)((t / 200u) % 2u);
            out->mouth_open = (phase == 0);
            out->offset_y = (phase == 0) ? -2 : 0;
            out->overlay_icon = MC_PET_ICON_HEART;
            out->overlay_bob_y = -3 - phase * 2;
            break;
        }
        case MC_PET_STAT_SLEEPING: {
            int phase = (int)((t / 700u) % 2u);
            out->offset_y = phase; /* Slow cozy breathing */
            out->blink = true;     /* Eyes closed */
            out->overlay_icon = MC_PET_ICON_ZZZ;
            out->overlay_bob_y = -((int)((t / 350u) % 6u));
            break;
        }
        case MC_PET_STAT_ANGRY: {
            int phase = (int)((t / 300u) % 2u);
            out->flip_x = true; /* Pouting & turned away */
            out->offset_x = (phase == 0) ? -1 : 1;
            out->overlay_icon = MC_PET_ICON_ANGER;
            out->overlay_bob_y = -phase * 2;
            break;
        }
        case MC_PET_STAT_SICK: {
            int phase = (int)((t / 450u) % 2u);
            out->offset_y = 2 + phase; /* Droopy low posture */
            out->blink = ((t % 1800u) < 400u);
            out->overlay_icon = MC_PET_ICON_DIZZY;
            out->overlay_bob_y = -2 - phase * 2;
            break;
        }
        case MC_PET_STAT_RUNAWAY: {
            int phase = (int)((t / 500u) % 2u);
            out->flip_x = true;
            out->offset_x = 0;
            out->offset_y = phase;
            out->overlay_icon = MC_PET_ICON_BUNDLE;
            out->overlay_bob_y = -phase * 2;
            break;
        }
        case MC_PET_STAT_VACATION: {
            int phase = (int)((t / 600u) % 2u);
            out->offset_y = -phase;
            out->overlay_icon = MC_PET_ICON_SUITCASE;
            out->overlay_bob_y = -phase * 2;
            break;
        }
        case MC_PET_STAT_NORMAL:
        default: {
            /* Gentle breathing + occasional natural eye blink + subtle stroll */
            int breath = (int)((t / 650u) % 2u);
            out->offset_y = -breath;
            out->blink = ((t % 4200u) < 160u);
            uint32_t walk_cyc = (t / 3200u) % 4u;
            if (walk_cyc == 1u) out->offset_x = -2;
            else if (walk_cyc == 3u) {
                out->offset_x = 2;
                out->flip_x = true;
            }
            break;
        }
    }
}

const char *mc_pet_species_name(int species) {
    if (species < 0 || species >= MC_PET_SPECIES_COUNT) return "小萌宠";
    return MC_PET_SPECIES[species].zh_name;
}

const char *mc_pet_stage_name(int species, int stage) {
    if (species < 0 || species >= MC_PET_SPECIES_COUNT) species = 0;
    if (stage < 0 || stage >= MC_PET_STAGE_COUNT) stage = 0;
    return MC_PET_SPECIES[species].stage_names[stage];
}

const char *mc_pet_status_label(McPetStatus status) {
    switch (status) {
        case MC_PET_STAT_HAPPY:    return "超开心";
        case MC_PET_STAT_EATING:   return "吃香香";
        case MC_PET_STAT_PLAYING:  return "玩耍中";
        case MC_PET_STAT_SLEEPING: return "盖被睡觉";
        case MC_PET_STAT_ANGRY:    return "生气嘟嘴";
        case MC_PET_STAT_SICK:     return "生病发蔫";
        case MC_PET_STAT_RUNAWAY:  return "出去散心啦";
        case MC_PET_STAT_VACATION: return "度假托管中";
        case MC_PET_STAT_NORMAL:
        default:                   return "元气满满";
    }
}

const char *mc_pet_hint_text(const McPetState *pet) {
    if (!pet || !pet->active) return "选一只蛋，开启陪伴吧！";
    if (pet->stage == MC_PET_STAGE_EGG) {
        int left = MC_PET_EGG_TAPS_NEEDED - pet->egg_taps;
        if (left <= 1) return "蛋壳裂开啦！再点一下破壳！";
        return "点一点小蛋，叫醒你的小伙伴！";
    }
    switch (pet->status) {
        case MC_PET_STAT_RUNAWAY:
            if (pet->rescue_stars == 2) return "就差1颗学习星就能接回家啦！";
            if (pet->rescue_stars == 1) return "已攒1颗星，再学2次接回家！";
            return "留信：去学习赚3颗星接我回家！";
        case MC_PET_STAT_VACATION:
            return "度假托管中，点按钮随时接回！";
        case MC_PET_STAT_SLEEPING:
            return "呼呼大睡中，晚上不掉体力哦！";
        case MC_PET_STAT_SICK:
            return "生病不舒服，点治病帮帮我吧！";
        case MC_PET_STAT_ANGRY:
            return "扁嘴生气啦，喂饭或摸头哄哄我！";
        case MC_PET_STAT_EATING:
            return "吧唧吧唧，真好吃呀！";
        case MC_PET_STAT_PLAYING:
            return "耶！跟你一起玩最开心啦！";
        case MC_PET_STAT_HAPPY:
            return "最喜欢你啦！";
        case MC_PET_STAT_NORMAL:
        default:
            if (pet->poop_count > 0) return "地上有小便便，快用扫把打扫！";
            if (pet->treats > 0) return "有豪华大餐券，喂一顿双倍长大！";
            return "去学习或弹音乐，赚豪华大餐券！";
    }
}

const char *mc_pet_species_greet_voice(int species) {
    static const char *VOICES[MC_PET_SPECIES_COUNT] = {
        "v_pet_sp_0",
        "v_pet_sp_1",
        "v_pet_sp_2",
        "v_pet_sp_3",
        "v_pet_sp_4",
        "v_pet_sp_5",
    };
    if (species < 0 || species >= MC_PET_SPECIES_COUNT) return VOICES[0];
    return VOICES[species];
}
