#include "../src/mc_pet.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* Helper: UTC epoch for YYYY-MM-DD HH:MM:SS in UTC+8 (Beijing Time)
 * Reference: 2026-06-01 00:00:00 UTC = 1780272000LL
 * So 2026-06-01 00:00:00 UTC+8 = 1780272000LL - 8*3600 = 1780243200LL */
static int64_t bj_epoch(int day_offset, int hour, int minute) {
    const int64_t base_2026_06_01_00_bj = 1780272000LL - 8LL * 3600LL;
    return base_2026_06_01_00_bj
         + (int64_t)day_offset * 86400LL
         + (int64_t)hour * 3600LL
         + (int64_t)minute * 60LL;
}

static void hatch_fresh_pet(McPetState *pet, int species, int64_t start_ep, uint64_t *ms) {
    McPetActionResult res;
    assert(mc_pet_start_new(pet, species, start_ep, *ms, &res));
    assert(res.event == MC_PET_EVT_NEW_EGG);
    for (int i = 0; i < MC_PET_EGG_TAPS_NEEDED; i++) {
        *ms += 1000u;
        assert(mc_pet_hatch_tap(pet, *ms, &res));
    }
    assert(res.event == MC_PET_EVT_HATCHED);
    assert(pet->stage == MC_PET_STAGE_BABY);
    /* Top up to 100/100/100/100 cleanly via treat for predictable baseline */
    pet->hunger = 100;
    pet->mood = 100;
    pet->clean = 100;
    pet->health = 100;
    pet->status = MC_PET_STAT_NORMAL;
    pet->transient_until_ms = 0;
}

static void test_species_and_random_egg(void) {
    McPetState pet;
    mc_pet_init(&pet, "/tmp/mc_pet_test_species");
    uint64_t ms = 1000u;
    int64_t ep = bj_epoch(0, 10, 0);

    /* Verify all 6 curated species sprites & metadata */
    for (int sp = 0; sp < MC_PET_SPECIES_COUNT; sp++) {
        McPetActionResult res;
        assert(mc_pet_start_new(&pet, sp, ep, ms, &res));
        assert(pet.species == sp);
        assert(pet.stage == MC_PET_STAGE_EGG);
        assert(mc_pet_species_name(sp)[0] != '\0');
        assert(mc_pet_species_greet_voice(sp)[0] != '\0');
        for (int st = 0; st < MC_PET_STAGE_COUNT; st++) {
            assert(mc_pet_stage_name(sp, st)[0] != '\0');
            int non_empty = 0;
            for (int p = 0; p < MC_PET_SPRITE_PIXELS; p++) {
                if ((MC_PET_SPECIES[sp].sprites[st][p] >> 24) != 0u) non_empty++;
            }
            assert(non_empty >= 80);
        }
        ms += 500u;
    }

    /* Verify all 20 shared 16x16 icons have crisp visible pixels */
    for (int ic = 0; ic < MC_PET_ICON_COUNT; ic++) {
        int non_empty = 0;
        for (int p = 0; p < MC_PET_ICON_PIXELS; p++) {
            if ((MC_PET_ICONS[ic][p] >> 24) != 0u) non_empty++;
        }
        assert(non_empty >= 20);
    }

    /* Verify mystery random egg (-1) produces valid species across multiple species */
    bool seen[MC_PET_SPECIES_COUNT] = { false };
    int unique = 0;
    pet.treats = 5;
    pet.album[MC_PET_MOCHI].adult_unlocked = true;
    for (int i = 0; i < 40; i++) {
        assert(mc_pet_start_new(&pet, -1, ep + i * 73LL, ms + (uint64_t)i * 131u, NULL));
        assert(pet.species >= 0 && pet.species < MC_PET_SPECIES_COUNT);
        if (!seen[pet.species]) {
            seen[pet.species] = true;
            unique++;
        }
    }
    assert(MC_PET_SPECIES_COUNT == 6);
    assert(unique >= 4);
    /* Starting a new egg keeps earned learning treats and album badges! */
    assert(pet.treats == 5);
    assert(pet.album[MC_PET_MOCHI].adult_unlocked == true);
    printf("[PASS] 6 original pet species + 20 icons + random mystery egg (seen %d/6)\n", unique);
}

static void test_hatch_and_egg_protection(void) {
    McPetState pet;
    mc_pet_init(&pet, "/tmp/mc_pet_test_hatch");
    int64_t ep = bj_epoch(0, 9, 0);
    uint64_t ms = 1000u;
    McPetActionResult res;

    assert(mc_pet_start_new(&pet, MC_PET_CHICK, ep, ms, &res));
    assert(pet.stage == MC_PET_STAGE_EGG);

    /* Eggs never decay over 36h */
    ep += 36LL * 3600LL;
    ms += 5000u;
    mc_pet_tick(&pet, ep, ms, &res);
    assert(pet.hunger == 100 && pet.mood == 100 && pet.health == 100 && pet.poop_count == 0);

    /* Tap 1 */
    assert(mc_pet_hatch_tap(&pet, ms, &res));
    assert(res.event == MC_PET_EVT_EGG_TAP);
    assert(pet.stage == MC_PET_STAGE_EGG);

    /* Rapid double tap rejected by debounce */
    assert(!mc_pet_hatch_tap(&pet, ms + 50u, &res));
    assert(res.event == MC_PET_EVT_COOLDOWN);

    /* Tap 2 */
    ms += 500u;
    assert(mc_pet_hatch_tap(&pet, ms, &res));
    assert(res.event == MC_PET_EVT_EGG_TAP);

    /* Tap 3 -> hatches! */
    ms += 500u;
    assert(mc_pet_hatch_tap(&pet, ms, &res));
    assert(res.event == MC_PET_EVT_HATCHED);
    assert(res.evolved == true);
    assert(pet.stage == MC_PET_STAGE_BABY);
    assert(pet.days_alive == 1);
    assert(strcmp(res.voice_id, "v_pet_sp_0") == 0);
    printf("[PASS] egg immunity + 3-tap hatch\n");
}

static void test_feed_interact_and_growth(void) {
    McPetState pet;
    mc_pet_init(&pet, "/tmp/mc_pet_test_growth");
    int64_t ep = bj_epoch(0, 10, 0);
    uint64_t ms = 2000u;
    McPetActionResult res;

    hatch_fresh_pet(&pet, MC_PET_DINO, ep, &ms);
    pet.hunger = 50;
    pet.mood = 50;

    /* Luxury treat without tickets fails gently */
    assert(!mc_pet_feed(&pet, true, ms, &res));
    assert(res.event == MC_PET_EVT_NO_TREAT);

    /* Normal free food works and gives +12 XP */
    assert(mc_pet_feed(&pet, false, ms, &res));
    assert(res.event == MC_PET_EVT_FED_NORMAL);
    assert(pet.hunger == 75);
    assert(res.xp_delta == 12);
    assert(pet.status == MC_PET_STAT_EATING);

    /* Cooldown check on immediate normal feed */
    assert(!mc_pet_feed(&pet, false, ms + 1000u, &res));
    assert(res.event == MC_PET_EVT_COOLDOWN);

    /* Earn 2 study stars while pet is home -> 2 luxury treats + 16 XP */
    ms += 5000u;
    assert(mc_pet_on_study_reward(&pet, 2, ms, &res));
    assert(res.event == MC_PET_EVT_STUDY_TREAT);
    assert(pet.treats == 2);
    assert(res.xp_delta == 16);

    /* Feed luxury treat -> consumes 1 ticket, +25 XP (double+ normal!), huge mood/hunger */
    pet.hunger = 50;
    pet.mood = 50;
    assert(mc_pet_feed(&pet, true, ms, &res));
    assert(res.event == MC_PET_EVT_FED_TREAT);
    assert(pet.treats == 1);
    assert(pet.hunger == 90);
    assert(pet.mood == 80);
    assert(res.xp_delta == 25);

    /* Pet head + cooldown */
    ms += 10000u;
    assert(mc_pet_pet_head(&pet, ms, &res));
    assert(res.event == MC_PET_EVT_PETTED);
    assert(!mc_pet_pet_head(&pet, ms + 1000u, &res));
    assert(res.event == MC_PET_EVT_COOLDOWN);

    /* Play interaction increases mood and gently burns 4 hunger */
    int h_before = pet.hunger;
    ms += 10000u;
    assert(mc_pet_play(&pet, ms, &res));
    assert(res.event == MC_PET_EVT_PLAYED);
    assert(pet.hunger == h_before - 4);
    assert(pet.status == MC_PET_STAT_PLAYING);

    /* Clean poop */
    pet.poop_count = 2;
    pet.clean = 40;
    ms += 5000u;
    assert(mc_pet_clean_or_heal(&pet, ms, &res));
    assert(res.event == MC_PET_EVT_CLEANED);
    assert(pet.poop_count == 0 && pet.clean == 100);

    /* Progress Baby -> Teen -> Adult via study treats + feeding */
    bool reached_teen = false;
    bool reached_adult = false;
    for (int i = 0; i < 20 && !reached_adult; i++) {
        ms += 15000u;
        mc_pet_on_study_reward(&pet, 1, ms, &res);
        if (res.evolved && pet.stage == MC_PET_STAGE_TEEN) reached_teen = true;
        if (res.evolved && pet.stage == MC_PET_STAGE_ADULT) reached_adult = true;
        if (!reached_adult && pet.treats > 0) {
            ms += 5000u;
            mc_pet_feed(&pet, true, ms, &res);
            if (res.evolved && pet.stage == MC_PET_STAGE_TEEN) reached_teen = true;
            if (res.evolved && pet.stage == MC_PET_STAGE_ADULT) reached_adult = true;
        }
    }
    assert(reached_teen);
    assert(reached_adult);
    assert(pet.stage == MC_PET_STAGE_ADULT);
    assert(pet.album[MC_PET_DINO].adult_unlocked == true);
    assert(pet.album[MC_PET_DINO].raised_count == 1);
    assert(mc_pet_album_unlocked_count(&pet) == 1);
    printf("[PASS] normal vs luxury feed, interactions, growth 0->1->2->3 & album badge\n");
}

static void test_gentle_decay_lifecycle(void) {
    McPetState pet;
    mc_pet_init(&pet, "/tmp/mc_pet_test_decay");
    /* Start 08:00 AM Beijing time */
    int64_t ep = bj_epoch(0, 8, 0);
    uint64_t ms = 1000u;

    hatch_fresh_pet(&pet, MC_PET_FOX, ep, &ms);

    int first_angry_hr = -1;
    int first_sick_hr = -1;
    int first_runaway_hr = -1;

    /* Advance 2 hours per tick across 7 full days (168h) with realistic sleep cycles */
    for (int hr = 2; hr <= 168; hr += 2) {
        ep += 2LL * 3600LL;
        ms += 2000u;
        McPetActionResult res;
        mc_pet_tick(&pet, ep, ms, &res);

        /* At 24h (1 full day neglected), pet must still be gentle (not angry/sick/runaway) */
        if (hr == 24) {
            assert(pet.status == MC_PET_STAT_NORMAL);
            assert(pet.health == 100);
        }
        if (first_angry_hr < 0 && pet.status == MC_PET_STAT_ANGRY) {
            first_angry_hr = hr;
        }
        if (first_sick_hr < 0 && pet.status == MC_PET_STAT_SICK) {
            first_sick_hr = hr;
        }
        if (first_runaway_hr < 0 && pet.status == MC_PET_STAT_RUNAWAY) {
            first_runaway_hr = hr;
        }
    }

    printf("  Decay timeline: ANGRY@%dh (%.2fd) -> SICK@%dh (%.2fd) -> RUNAWAY@%dh (%.2fd)\n",
           first_angry_hr, first_angry_hr / 24.0,
           first_sick_hr, first_sick_hr / 24.0,
           first_runaway_hr, first_runaway_hr / 24.0);

    /* Verify gentle timeline bands:
     * Angry:   36..48h (1.5..2.0 days)
     * Sick:    72..96h (3.0..4.0 days)
     * Runaway: 120..144h (5.0..6.0 days) */
    assert(first_angry_hr >= 36 && first_angry_hr <= 48);
    assert(first_sick_hr >= 72 && first_sick_hr <= 96);
    assert(first_runaway_hr >= 120 && first_runaway_hr <= 144);
    printf("[PASS] gentle decay curve (Normal -> Angry -> Sick -> Runaway)\n");
}

static void test_heal_and_study_rescue(void) {
    McPetState pet;
    mc_pet_init(&pet, "/tmp/mc_pet_test_rescue");
    int64_t ep = bj_epoch(0, 9, 0);
    uint64_t ms = 1000u;
    McPetActionResult res;

    hatch_fresh_pet(&pet, MC_PET_NEWT, ep, &ms);
    /* Promote to Teen stage with 150 XP & 8 days alive */
    pet.stage = MC_PET_STAGE_TEEN;
    pet.growth_xp = 150;
    pet.days_alive = 8;

    /* Test sick -> heal */
    pet.health = 25;
    pet.poop_count = 3;
    pet.status = MC_PET_STAT_SICK;
    assert(!mc_pet_play(&pet, ms, &res));
    assert(res.event == MC_PET_EVT_BLOCKED_STATUS);
    assert(mc_pet_clean_or_heal(&pet, ms, &res));
    assert(res.event == MC_PET_EVT_HEALED);
    assert(pet.health >= 85 && pet.poop_count == 0 && pet.clean == 100);

    /* Put pet in RUNAWAY state */
    int saved_xp = pet.growth_xp; /* 160 after heal +10 XP */
    pet.status = MC_PET_STAT_RUNAWAY;
    pet.rescue_stars = 0;
    pet.hunger = 0;
    pet.health = 0;

    /* Normal care & vacation blocked while runaway */
    assert(!mc_pet_feed(&pet, false, ms + 10000u, &res));
    assert(res.event == MC_PET_EVT_BLOCKED_STATUS);
    assert(!mc_pet_toggle_vacation(&pet, ms + 10000u, &res));
    assert(res.event == MC_PET_EVT_BLOCKED_STATUS);

    /* Earn 3 study stars to bring Bubble Newt home WITHOUT losing stage or XP! */
    ms += 10000u;
    assert(mc_pet_on_study_reward(&pet, 1, ms, &res));
    assert(res.event == MC_PET_EVT_RESCUE_PROGRESS);
    assert(pet.rescue_stars == 1 && pet.status == MC_PET_STAT_RUNAWAY);

    ms += 10000u;
    assert(mc_pet_on_study_reward(&pet, 1, ms, &res));
    assert(res.event == MC_PET_EVT_RESCUE_PROGRESS);
    assert(pet.rescue_stars == 2 && pet.status == MC_PET_STAT_RUNAWAY);

    ms += 10000u;
    assert(mc_pet_on_study_reward(&pet, 1, ms, &res));
    assert(res.event == MC_PET_EVT_RESCUED);
    assert(pet.status == MC_PET_STAT_HAPPY);
    assert(pet.rescue_stars == 0);
    assert(pet.hunger >= 75 && pet.mood >= 85 && pet.health >= 85);
    assert(pet.stage == MC_PET_STAGE_TEEN);
    assert(pet.growth_xp == saved_xp);
    assert(pet.days_alive == 8);
    printf("[PASS] heal + 3-star study rescue (stage & XP preserved)\n");
}

static void test_clock_guards_night_and_vacation(void) {
    McPetState pet;
    mc_pet_init(&pet, "/tmp/mc_pet_test_clock");
    uint64_t ms = 1000u;
    McPetActionResult res;

    /* 1. Unsynced 2019 RTC offline mode (E1 battery reset pitfall!) */
    int64_t ep_2019 = 1546300800LL; /* 2019-01-01 00:00:00 UTC */
    hatch_fresh_pet(&pet, MC_PET_STARLING, ep_2019, &ms);
    assert(pet.clock_valid == false);

    /* Even if 2019 epoch jumps 10 days while ms only advances 1 hour -> only 1h gentle decay */
    ms += 3600u * 1000u;
    mc_pet_tick(&pet, ep_2019 + 10LL * 86400LL, ms, &res);
    assert(pet.clock_valid == false);
    assert(pet.hunger >= 96 && pet.health == 100);
    assert(pet.status == MC_PET_STAT_NORMAL); /* Never falsely sleeps in 2019 mode! */

    /* 2. Sudden NTP sync jump from 2019 -> 2026 (live & cold-loaded) -> ZERO kill! */
    int64_t ep_2026 = bj_epoch(0, 12, 0);
    int h_before_ntp = pet.hunger;
    ms += 5000u;
    mc_pet_tick(&pet, ep_2026, ms, &res);
    assert(pet.clock_valid == true);
    assert(pet.hunger >= h_before_ntp - 3);
    assert(pet.health == 100);
    assert(pet.status == MC_PET_STAT_NORMAL);
    assert(pet.days_alive <= 2);

    /* Cold-loaded unsynced save jumping straight to 2026 settles at most 1h gently */
    pet.last_valid_epoch = 0;
    pet.has_runtime_tick = false;
    pet.hunger = 90;
    mc_pet_tick(&pet, ep_2026, ms + 5000u, &res);
    assert(pet.hunger >= 87 && pet.hunger <= 89);
    assert(pet.health == 100 && pet.status == MC_PET_STAT_NORMAL);

    /* 3. Backward clock jump (2026-06-01 -> 2026-05-20) -> 0 penalty! */
    int h_before_back = pet.hunger;
    int m_before_back = pet.mood;
    ms += 5000u;
    mc_pet_tick(&pet, ep_2026 - 12LL * 86400LL, ms, &res);
    assert(pet.hunger == h_before_back);
    assert(pet.mood == m_before_back);
    assert(pet.health == 100);

    /* 4. Giant forward clock jump (+10 days > 48h) -> capped at <= 1 hour gentle settle! */
    int64_t ep_jump = ep_2026;
    pet.last_valid_epoch = ep_jump;
    pet.hunger = 95;
    pet.mood = 95;
    pet.health = 100;
    pet.days_alive = 3;
    ms += 5000u;
    mc_pet_tick(&pet, ep_jump + 10LL * 86400LL, ms, &res);
    assert(pet.hunger >= 92);
    assert(pet.mood >= 92);
    assert(pet.health == 100);
    assert(pet.status == MC_PET_STAT_NORMAL);
    assert(pet.days_alive == 4); /* Gentle +1 day cap, never +10! */

    /* 5. Nighttime sleep protection: 21:00 -> next day 06:55 (nearly 10 hours) = 0 decay! */
    int64_t ep_night = bj_epoch(20, 21, 0);
    pet.last_valid_epoch = ep_night;
    pet.hunger = 80;
    pet.mood = 80;
    pet.clean = 80;
    pet.health = 90;
    pet.poop_count = 0;
    pet.neglect_awake_sec = 0;
    ms += 5000u;
    mc_pet_tick(&pet, ep_night, ms, &res);
    assert(pet.status == MC_PET_STAT_SLEEPING);

    /* Sleep through entire night until 06:55 next morning */
    ms += 5000u;
    mc_pet_tick(&pet, bj_epoch(21, 6, 55), ms, &res);
    assert(pet.status == MC_PET_STAT_SLEEPING);
    assert(pet.hunger == 80 && pet.mood == 80 && pet.clean == 80 && pet.health == 90 && pet.poop_count == 0);

    /* Wake up at 07:05 */
    ms += 5000u;
    mc_pet_tick(&pet, bj_epoch(21, 7, 5), ms, &res);
    assert(pet.status == MC_PET_STAT_NORMAL);

    /* 6. Vacation pause mode: 4 full days (2 x 48h ticks) = 0 decay! */
    assert(mc_pet_toggle_vacation(&pet, ms, &res));
    assert(res.event == MC_PET_EVT_VACATION_ON);
    assert(pet.status == MC_PET_STAT_VACATION);
    int vh = pet.hunger, vm = pet.mood, vc = pet.clean, vhp = pet.health;

    ms += 5000u;
    mc_pet_tick(&pet, bj_epoch(23, 7, 5), ms, &res);
    ms += 5000u;
    mc_pet_tick(&pet, bj_epoch(25, 7, 5), ms, &res);
    assert(pet.status == MC_PET_STAT_VACATION);
    assert(pet.hunger == vh && pet.mood == vm && pet.clean == vc && pet.health == vhp && pet.poop_count == 0);

    assert(mc_pet_toggle_vacation(&pet, ms, &res));
    assert(res.event == MC_PET_EVT_VACATION_OFF);
    assert(pet.status == MC_PET_STAT_HAPPY);
    printf("[PASS] 2019 RTC guard, 2019->2026 jump, backward jump, >48h cap, night sleep & vacation\n");
}

static void test_persistence_roundtrip(void) {
    const char *dir = "/tmp/mc_pet_test_persist";
    mkdir(dir, 0755);

    McPetState a;
    mc_pet_init(&a, dir);
    int64_t ep = bj_epoch(5, 14, 30);
    uint64_t ms = 10000u;
    hatch_fresh_pet(&a, MC_PET_MOCHI, ep, &ms);
    a.stage = MC_PET_STAGE_TEEN;
    a.hunger = 67;
    a.mood = 82;
    a.clean = 73;
    a.health = 91;
    a.growth_xp = 144;
    a.days_alive = 12;
    a.poop_count = 1;
    a.treats = 7;
    a.rescue_stars = 0;
    a.vacation_mode = true;
    a.status = MC_PET_STAT_VACATION;
    a.neglect_awake_sec = 4321;
    a.album[MC_PET_CHICK].adult_unlocked = true;
    a.album[MC_PET_CHICK].best_days = 25;
    a.album[MC_PET_CHICK].raised_count = 2;
    a.album[MC_PET_MOCHI].best_days = 12;

    assert(mc_pet_save(&a));
    assert(a.dirty == false);

    /* Ensure temporary file was atomically renamed away */
    FILE *tmpf = fopen("/tmp/mc_pet_test_persist/pet.conf.tmp", "r");
    assert(tmpf == NULL);

    McPetState b;
    mc_pet_init(&b, dir);
    assert(mc_pet_load(&b));
    assert(b.active == true);
    assert(b.species == MC_PET_MOCHI);
    assert(b.stage == MC_PET_STAGE_TEEN);
    assert(b.hunger == 67 && b.mood == 82 && b.clean == 73 && b.health == 91);
    assert(b.growth_xp == 144 && b.days_alive == 12);
    assert(b.poop_count == 1 && b.treats == 7);
    assert(b.vacation_mode == true && b.status == MC_PET_STAT_VACATION);
    assert(b.neglect_awake_sec == 4321);
    assert(b.last_valid_epoch == a.last_valid_epoch);
    assert(b.album[MC_PET_CHICK].adult_unlocked == true);
    assert(b.album[MC_PET_CHICK].best_days == 25);
    assert(b.album[MC_PET_CHICK].raised_count == 2);
    assert(b.album[MC_PET_MOCHI].best_days == 12);
    printf("[PASS] pet.conf atomic save & reload roundtrip\n");
}

static void test_anim_and_helpers(void) {
    McPetState pet;
    mc_pet_init(&pet, "/tmp/mc_pet_test_anim");
    uint64_t ms = 1000u;
    mc_pet_start_new(&pet, MC_PET_CHICK, bj_epoch(0, 10, 0), ms, NULL);

    McPetAnimFrame af;
    mc_pet_eval_anim(&pet, ms + 100u, &af);
    assert(af.overlay_icon == MC_PET_ICON_SPARKLE);
    assert(mc_pet_hint_text(&pet)[0] != '\0');

    pet.stage = MC_PET_STAGE_BABY;
    pet.status = MC_PET_STAT_ANGRY;
    mc_pet_eval_anim(&pet, ms, &af);
    assert(af.flip_x == true && af.overlay_icon == MC_PET_ICON_ANGER);
    assert(mc_pet_status_label(pet.status)[0] != '\0');

    pet.status = MC_PET_STAT_SICK;
    mc_pet_eval_anim(&pet, ms, &af);
    assert(af.overlay_icon == MC_PET_ICON_DIZZY);

    pet.status = MC_PET_STAT_SLEEPING;
    mc_pet_eval_anim(&pet, ms, &af);
    assert(af.blink == true && af.overlay_icon == MC_PET_ICON_ZZZ);

    pet.status = MC_PET_STAT_RUNAWAY;
    mc_pet_eval_anim(&pet, ms, &af);
    assert(af.overlay_icon == MC_PET_ICON_BUNDLE);
    assert(mc_pet_stage_next_xp(MC_PET_STAGE_BABY) == MC_PET_XP_TEEN);
    assert(mc_pet_stage_next_xp(MC_PET_STAGE_TEEN) == MC_PET_XP_ADULT);
    assert(mc_pet_stage_next_xp(MC_PET_STAGE_ADULT) == 0);
    printf("[PASS] procedural animation frames & UI label helpers\n");
}

int main(void) {
    test_species_and_random_egg();
    test_hatch_and_egg_protection();
    test_feed_interact_and_growth();
    test_gentle_decay_lifecycle();
    test_heal_and_study_rescue();
    test_clock_guards_night_and_vacation();
    test_persistence_roundtrip();
    test_anim_and_helpers();
    printf("\n=== ALL 8 MC_PET TEST SUITES PASSED ===\n");
    return 0;
}
