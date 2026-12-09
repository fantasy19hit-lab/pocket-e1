#define _POSIX_C_SOURCE 200809L
#include "../src/mc_dsp.h"
#include "../src/mc_learn.h"
#include "../src/mc_media.h"
#include "../src/mc_storage.h"
#include "../src/mc_ui.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static float ang_diff_deg(float a, float b) {
    float d = fmodf(a - b + 540.0f, 360.0f) - 180.0f;
    return fabsf(d);
}

static void test_doa_4_directions(void) {
    McMicConfig cfg;
    mc_mic_config_default(&cfg);
    const int sr = 48000;
    const int n = 1024;
    const float c_sound = 343.0f;

    /* Create crisp broadband clap/chirp source signal */
    float src[1200];
    uint32_t rng = 0xDEADBEEFu;
    for (int i = 0; i < 1200; i++) {
        float t = (float)(i - 300) / (float)sr;
        float env = (i >= 300 && i < 700) ? expf(-30.0f * t) : 0.0f;
        rng = rng * 1664525u + 1013904223u;
        float wn = (float)((int32_t)rng) / 2147483648.0f;
        src[i] = env * (0.65f * wn + 0.35f * sinf((float)(2.0 * M_PI * 1400.0 * t))) * 0.45f;
    }

    float test_angles[4] = { 0.0f, 90.0f, 180.0f, 270.0f };
    int expected_sec[4] = { 0, 2, 4, 6 };

    for (int k = 0; k < 4; k++) {
        float deg = test_angles[k];
        float rad = deg * (float)(M_PI / 180.0);
        float ux = sinf(rad), uy = cosf(rad);

        float buf8[1024 * 8];
        for (int m = 0; m < 8; m++) {
            /* Distance projection along direction u: mic further toward source receives signal EARLIER */
            float proj = cfg.mic_x[m] * ux + cfg.mic_y[m] * uy;
            float delay_samples = (-proj / c_sound) * (float)sr;
            for (int i = 0; i < n; i++) {
                float idx = (float)i + 80.0f - delay_samples;
                int i0 = (int)floorf(idx);
                float frac = idx - (float)i0;
                float s = 0.0f;
                if (i0 >= 0 && i0 + 1 < 1200) {
                    s = src[i0] * (1.0f - frac) + src[i0 + 1] * frac;
                }
                buf8[i * 8 + m] = s;
            }
        }

        McRadarFrame rf;
        memset(&rf, 0, sizeof(rf));
        /* Feed 3 blocks so circular smoother converges */
        for (int r = 0; r < 3; r++) {
            mc_doa_process_f32(buf8, n, sr, &cfg, &rf);
        }
        float err = ang_diff_deg(rf.angle_deg, deg);
        printf("  DOA target=%5.1f -> est=%5.1f (sector=%d, exp=%d, err=%.1f deg, conf=%.2f)\n",
               deg, rf.angle_deg, rf.sector, expected_sec[k], err, rf.confidence);
        assert(rf.triggered == 1);
        assert(rf.sector == expected_sec[k]);
        assert(err < 20.0f);
    }
    printf("[PASS] 8-mic GCC-PHAT 4-direction localization\n");
}

static void test_stealth_levels(void) {
    McMicConfig cfg;
    mc_mic_config_default(&cfg);
    float buf[1024 * 8];
    McRadarFrame rf;
    memset(&rf, 0, sizeof(rf));

    /* Quiet */
    memset(buf, 0, sizeof(buf));
    mc_doa_process_f32(buf, 1024, 48000, &cfg, &rf);
    assert(rf.stealth_state == 0);

    /* Medium -> Warn (high-sensitivity E1 PDM: warn=0.0055, alert=0.0155) */
    for (int i = 0; i < 1024 * 8; i++) buf[i] = 0.014f * sinf((float)i * 0.1f);
    mc_doa_process_f32(buf, 1024, 48000, &cfg, &rf);
    assert(rf.stealth_state == 1);

    /* Loud -> Alert */
    for (int i = 0; i < 1024 * 8; i++) buf[i] = 0.045f * sinf((float)i * 0.1f);
    mc_doa_process_f32(buf, 1024, 48000, &cfg, &rf);
    assert(rf.stealth_state == 2);
    printf("[PASS] High-sensitivity Echo Stealth 3-level traffic light\n");
}

static void test_mob_classification_and_cry(void) {
    McAcousticFeat feat;
    memset(&feat, 0, sizeof(feat));
    feat.rms_db = -18.0f;
    feat.pitch_hz = 220.0f;
    feat.pulse_count = 2;

    const char *tags[] = {
        "Bell", "Thunder", "Speech", "Pig", "Moo", "Sheep", "Wind", "Siren",
        "Bird", "Music", "Water", "Dog", "Cat", "Bee", "Frog", "Laughter",
        "Fire", "Finger snapping", "Chicken, rooster", "Car"
    };

    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        McTagEvent ev = { .prob = 0.85f };
        snprintf(ev.label, sizeof(ev.label), "%s", tags[i]);
        McHatchResult hr;
        mc_classify_mob(&ev, 1, &feat, 0, false, &hr);
        assert(hr.mob_index >= 0 && hr.mob_index < MC_MOB_COUNT);
    }

    /* Dragon guarantee on 6th catch (total_caught == 5) with loud sound */
    McTagEvent speech = { .label = "Speech", .prob = 0.7f };
    feat.rms_db = -14.0f;
    McHatchResult dragon_hr;
    mc_classify_mob(&speech, 1, &feat, 5, false, &dragon_hr);
    assert(dragon_hr.mob_index == 1);

    /* Synthesize a 1.5s test tone + verify cry WAV generation across diverse creatures */
    int16_t pcm[24000];
    for (int i = 0; i < 24000; i++) {
        pcm[i] = (int16_t)(16000.0 * sin(2.0 * M_PI * 330.0 * i / 16000.0));
    }
    McAcousticFeat ef;
    mc_extract_features(pcm, 24000, 16000, &ef);
    assert(ef.pitch_hz > 300.0f && ef.pitch_hz < 360.0f);
    assert(ef.rms_db > -12.0f);

    int mobs_cry[8] = { 0, 1, 6, 10, 16, 25, 34, 35 };
    for (int i = 0; i < 8; i++) {
        char path[128];
        snprintf(path, sizeof(path), "/tmp/test_mc_cry_%d.wav", mobs_cry[i]);
        assert(mc_make_mob_cry_wav(pcm, 24000, 16000, mobs_cry[i], MC_VAR_ENCHANTED, path) == 0);
        FILE *f = fopen(path, "rb");
        assert(f != NULL);
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fclose(f);
        assert(sz > 48000);
        remove(path);
    }
    /* Verify all 36 original creatures (12 Forest + 12 Ocean + 12 Starlight) and world-filtered classification! */
    int wcnt[3] = {0, 0, 0};
    for (int m = 0; m < MC_MOB_COUNT; m++) {
        assert(MC_MOBS[m].world < 3);
        wcnt[MC_MOBS[m].world]++;
    }
    assert(MC_MOB_COUNT == 36);
    assert(wcnt[0] == 12 && wcnt[1] == 12 && wcnt[2] == 12);

    bool seen_w[3] = { false, false, false };
    for (int wf = 1; wf <= 3; wf++) {
        for (int t = 0; t < 40; t++) {
            McTagEvent sp;
            memset(&sp, 0, sizeof(sp));
            snprintf(sp.label, sizeof(sp.label), "%s", (t % 3 == 0) ? "Music" : (t % 3 == 1) ? "Speech" : "Car");
            sp.prob = 0.8f;
            McAcousticFeat af = feat;
            af.pitch_hz = 120.0f + (float)(t * 17);
            af.rms_db = -36.0f + (float)(t % 28);
            af.pulse_count = (t % 6) + 1;
            McHatchResult hr;
            mc_classify_mob_world(&sp, 1, &af, t, true, wf, &hr);
            assert(hr.mob_index >= 0 && hr.mob_index < MC_MOB_COUNT);
            assert(MC_MOBS[hr.mob_index].world == (wf - 1));
            seen_w[wf - 1] = true;
        }
    }
    assert(seen_w[0] && seen_w[1] && seen_w[2]);
    printf("[PASS] 36-creature classification (12 Forest + 12 Ocean + 12 Starlight), world eggs, Dragon guarantee & cry WAV\n");
}

static void test_smart_eviction_and_dex_tabs(void) {
    /* Stress test > 512 catches: verify smart eviction NEVER loses any of the 36 unlocks or shiny badges! */
    remove("/tmp/test_mc_evict/collection.tsv");
    McCollection col;
    mc_storage_init(&col, "/tmp/test_mc_evict");
    for (int m = 0; m < MC_MOB_COUNT; m++) {
        McHatchResult hr;
        memset(&hr, 0, sizeof(hr));
        hr.mob_index = m;
        hr.variant = (m % 6 == 0) ? MC_VAR_SHINY : MC_VAR_NORMAL;
        hr.power = 90;
        snprintf(hr.zh_clue, sizeof(hr.zh_clue), "测试");
        assert(mc_storage_add(&col, &hr, "", "", NULL) > 0);
    }
    assert(col.unique_unlocked == 36);
    assert(col.total_shiny == 6);

    /* Flood 520 duplicate catches of mob 0..5 to push well past MC_MAX_CAUGHT (512) */
    for (int k = 0; k < 520; k++) {
        McHatchResult hr;
        memset(&hr, 0, sizeof(hr));
        hr.mob_index = k % 6;
        hr.variant = MC_VAR_NORMAL;
        hr.power = 50;
        snprintf(hr.zh_clue, sizeof(hr.zh_clue), "重复");
        assert(mc_storage_add(&col, &hr, "", "", NULL) > 0);
    }
    assert(col.count == MC_MAX_CAUGHT);
    assert(col.unique_unlocked == 36);
    assert(col.total_shiny == 6);
    for (int m = 0; m < MC_MOB_COUNT; m++) {
        assert(col.unlocked_count[m] >= 1);
        if (m % 6 == 0) assert(col.has_shiny[m]);
    }
    assert(col.world_unlocked[0] == 12 && col.world_unlocked[1] == 12 && col.world_unlocked[2] == 12);

    /* Verify Dex world tab switching & Hatch world egg pill selection */
    McAppState app;
    mc_ui_init(&app, "/tmp/test_mc_evict");
    app.screen = MC_SCR_DEX;
    McUiAction acts[4];
    /* Tap Starlight tab (tab 3 -> x=245, y=42) */
    McEvent ev = { .type = MC_EV_TOUCH_DOWN, .x = 245, .y = 42 };
    mc_ui_handle_event(&app, &ev, 100, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 245, .y = 42 };
    mc_ui_handle_event(&app, &ev, 140, acts, 4);
    assert(app.dex_world == 3 && app.dex_page == 0);

    /* Switch to Hatch and tap Deep Bay egg pill (index 2 -> x=170, y=206) */
    app.screen = MC_SCR_HATCH;
    app.hatch_phase = MC_HATCH_IDLE;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 170, .y = 206 };
    mc_ui_handle_event(&app, &ev, 200, acts, 4);
    assert(app.hatch_world == 2 && app.hatch_phase == MC_HATCH_IDLE);

    /* Verify 6-pet single-screen picker selection (row 1, col 2 -> Starling, species 5) */
    app.screen = MC_SCR_HOME;
    app.home_page = 0;
    app.pet_picker_open = true;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 260, .y = 180 };
    mc_ui_handle_event(&app, &ev, 300, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 260, .y = 180 };
    mc_ui_handle_event(&app, &ev, 340, acts, 4);
    assert(app.pet.active && app.pet.species == MC_PET_STARLING);

    printf("[PASS] Smart 512-cap anti-eviction (36/36 + 6 shiny preserved), Dex world tabs, Hatch world eggs & 6-pet picker\n");
}

static void test_storage_and_ui_flow(void) {
    remove("/tmp/test_mc_storage_unit/story_history.tsv");
    McAppState app;
    mc_ui_init(&app, "/tmp/test_mc_storage_unit");
    McHatchResult hr;
    memset(&hr, 0, sizeof(hr));
    hr.mob_index = 0; hr.variant = MC_VAR_GIANT; hr.power = 88;
    snprintf(hr.zh_clue, sizeof(hr.zh_clue), "敲击金属声");
    assert(mc_storage_add(&app.col, &hr, "/tmp/r.wav", "/tmp/c.wav", NULL) > 0);

    McCollection reloaded;
    mc_storage_init(&reloaded, "/tmp/test_mc_storage_unit");
    assert(mc_storage_load(&reloaded) >= 1);
    assert(reloaded.unlocked_count[0] >= 1);

    /* Unified 4-page Home flow:
     * Page 0 = Virtual Pet First Screen; Page 1..3 = 12 Apps (with Island Camping on Page 3 Slot 9)!
     * STOP on Home NEVER enters Settings; MARK+STOP 3s -> Parent Settings -> MARK+STOP 3s -> Factory Gate! */
    assert(app.home_page == 0); /* Boot directly on Virtual Pet first screen! */
    McUiAction acts[4];
    /* Swipe left from Pet first screen (Page 0) -> Page 1 (Play apps, slot 0 = Hatch) */
    McEvent ev = { .type = MC_EV_TOUCH_DOWN, .x = 260, .y = 160 };
    mc_ui_handle_event(&app, &ev, 900, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 80, .y = 160 };
    mc_ui_handle_event(&app, &ev, 940, acts, 4);
    assert(app.home_page == 1 && app.home_sel == 0);

    ev = (McEvent){ .type = MC_EV_KEY_REC_DOWN };
    mc_ui_handle_event(&app, &ev, 1000, acts, 4);
    assert(app.screen == MC_SCR_HATCH);

    ev.type = MC_EV_KEY_STOP_DOWN;
    mc_ui_handle_event(&app, &ev, 1100, acts, 4);
    assert(app.screen == MC_SCR_HOME);
    ev.type = MC_EV_KEY_STOP_UP;
    mc_ui_handle_event(&app, &ev, 1150, acts, 4);

    /* Pressing STOP again on Home stays safely on Home (kid-proof!) */
    ev.type = MC_EV_KEY_STOP_DOWN;
    mc_ui_handle_event(&app, &ev, 1200, acts, 4);
    assert(app.screen == MC_SCR_HOME);
    ev.type = MC_EV_KEY_STOP_UP;
    mc_ui_handle_event(&app, &ev, 1250, acts, 4);

    /* Offline tap on AI Buddy (Page 1, bottom-left = tile 2) redirects back to Hatch highlight */
    app.hw.wifi_connected = false;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 80, .y = 230 };
    mc_ui_handle_event(&app, &ev, 1300, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 80, .y = 230 };
    mc_ui_handle_event(&app, &ev, 1340, acts, 4);
    assert(app.screen == MC_SCR_HOME && app.home_sel == 0);

    /* Home vertical swipe Page 1 -> Page 2 -> Page 3 (with Island Camping on slot 9!) */
    app.home_page = 1;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 160, .y = 240 };
    mc_ui_handle_event(&app, &ev, 1400, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 160, .y = 140 };
    mc_ui_handle_event(&app, &ev, 1460, acts, 4);
    assert(app.home_page == 2 && app.home_sel == 4);

    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 160, .y = 240 };
    mc_ui_handle_event(&app, &ev, 1470, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 160, .y = 140 };
    mc_ui_handle_event(&app, &ev, 1490, acts, 4);
    assert(app.home_page == 3 && app.home_sel == 8);

    /* Tapping top-right on Page 3 enters 2D Island Camping (slot 9) */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 240, .y = 90 };
    mc_ui_handle_event(&app, &ev, 1492, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 240, .y = 90 };
    mc_ui_handle_event(&app, &ev, 1495, acts, 4);
    assert(app.screen == MC_SCR_ISLAND);
    app.screen = MC_SCR_HOME; app.home_page = 3; app.home_sel = 8;

    /* Home MARK wraps 8..11 -> back to Page 1 slot 0 */
    for (int k = 0; k < 4; k++) {
        ev = (McEvent){ .type = MC_EV_KEY_MARK_DOWN };
        mc_ui_handle_event(&app, &ev, 1500 + (uint64_t)k * 60, acts, 4);
        ev.type = MC_EV_KEY_MARK_UP;
        mc_ui_handle_event(&app, &ev, 1520 + (uint64_t)k * 60, acts, 4);
    }
    assert(app.home_page == 1 && app.home_sel == 0);

    /* Simultaneous MARK+STOP 3s on Home enters Parent Settings */
    ev.type = MC_EV_KEY_MARK_DOWN;
    mc_ui_handle_event(&app, &ev, 2000, acts, 4);
    ev.type = MC_EV_KEY_STOP_DOWN;
    mc_ui_handle_event(&app, &ev, 2050, acts, 4);
    int nta = mc_ui_tick_timers(&app, 5100, acts, 4);
    assert(nta >= 1 && app.screen == MC_SCR_SETTINGS && !app.parent_unlocked);
    ev.type = MC_EV_KEY_MARK_UP; mc_ui_handle_event(&app, &ev, 5200, acts, 4);
    ev.type = MC_EV_KEY_STOP_UP; mc_ui_handle_event(&app, &ev, 5250, acts, 4);

    /* Inside Settings, MARK+STOP 3s unlocks Factory Restore */
    ev.type = MC_EV_KEY_MARK_DOWN; mc_ui_handle_event(&app, &ev, 6000, acts, 4);
    ev.type = MC_EV_KEY_STOP_DOWN; mc_ui_handle_event(&app, &ev, 6050, acts, 4);
    nta = mc_ui_tick_timers(&app, 9100, acts, 4);
    assert(nta >= 1 && app.parent_unlocked);
    ev.type = MC_EV_KEY_MARK_UP; mc_ui_handle_event(&app, &ev, 9150, acts, 4);
    ev.type = MC_EV_KEY_STOP_UP; mc_ui_handle_event(&app, &ev, 9160, acts, 4);

    /* Dex 6-page swipe & Global Volume key stays volume (NOT page flip!) */
    app.screen = MC_SCR_DEX;
    app.dex_page = 0;
    app.hw.volume_pct = 60;
    ev = (McEvent){ .type = MC_EV_KEY_VOL_DOWN };
    int na = mc_ui_handle_event(&app, &ev, 9500, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_SET_VOLUME && acts[0].arg_int == 50 && app.dex_page == 0);

    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 240, .y = 150 };
    mc_ui_handle_event(&app, &ev, 10000, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 80, .y = 150 };
    mc_ui_handle_event(&app, &ev, 10100, acts, 4);
    assert(app.dex_page == 1);

    /* Woodfish knock + blind screen-off tap + debounce */
    app.screen = MC_SCR_WOODFISH;
    int t0 = app.col.stats.woodfish_today;
    int tot0 = app.col.stats.woodfish_total;
    ev = (McEvent){ .type = MC_EV_KEY_REC_DOWN };
    mc_ui_handle_event(&app, &ev, 11000, acts, 4);
    assert(app.col.stats.woodfish_today == t0 + 1 && app.col.stats.woodfish_total == tot0 + 1);
    /* Short Power turns screen off; REC still knocks blind, touch is ignored! */
    ev = (McEvent){ .type = MC_EV_KEY_POWER_SHORT };
    mc_ui_handle_event(&app, &ev, 11200, acts, 4);
    assert(!app.hw.screen_on);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 160, .y = 160 };
    mc_ui_handle_event(&app, &ev, 11300, acts, 4);
    assert(!app.hw.screen_on && app.col.stats.woodfish_today == t0 + 1);
    ev = (McEvent){ .type = MC_EV_KEY_REC_DOWN };
    mc_ui_handle_event(&app, &ev, 11400, acts, 4);
    assert(!app.hw.screen_on && app.col.stats.woodfish_today == t0 + 2);
    ev = (McEvent){ .type = MC_EV_KEY_POWER_SHORT };
    mc_ui_handle_event(&app, &ev, 11500, acts, 4);
    assert(app.hw.screen_on);

    /* Rhythm Box: Jasmine Flower (song 4), Little Bee (song 5), and real 8-piece Drum Kit (inst 3, pad 0..7)! */
    app.screen = MC_SCR_NOTE;
    app.note_inst = 0; app.note_song = 4; app.note_song_step = 0; /* Jasmine Flower */
    ev = (McEvent){ .type = MC_EV_KEY_REC_DOWN };
    na = mc_ui_handle_event(&app, &ev, 12000, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_SYNTH_NOTE && app.note_song_step == 1);

    app.note_inst = 3; app.note_song = 0; /* Drum Kit */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 120, .y = 200 }; /* Pad 1 = Snare */
    na = mc_ui_handle_event(&app, &ev, 12100, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_SYNTH_NOTE && acts[0].arg_int == 3 && strcmp(acts[0].arg_str, "1") == 0);

    /* Tap+Shout Flappy (mode 0): shouting launches silently (NO loud fly_flap.wav self-echo loop!) */
    app.screen = MC_SCR_FLY;
    app.fly_mode = 0; app.fly_phase = MC_FLY_READY; app.fly_mic_level = 0.45f;
    nta = mc_ui_tick_timers(&app, 12200, acts, 4);
    assert(app.fly_phase == MC_FLY_PLAYING && nta == 0);

    /* Rhythm-Drop ("掉方块" 劲乐团/钢琴块) toggle, falling physics, hit scoring & combo! */
    app.screen = MC_SCR_NOTE;
    app.note_mode = 0; app.note_song = 0;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 55, .y = 50 }; /* Top-left pill toggles 掉方块 */
    na = mc_ui_handle_event(&app, &ev, 12220, acts, 4);
    assert(app.note_mode == 1 && app.note_song == 1 && app.rhy_notes[0].active);
    /* Move first falling block into golden hit zone and tap its lane -> plays synth note + scores! */
    app.rhy_notes[0].y = 222.0f;
    int target_lane = app.rhy_notes[0].lane;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 40 + target_lane * 75, .y = 280 };
    na = mc_ui_handle_event(&app, &ev, 12240, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_SYNTH_NOTE && app.rhy_score == 10 && app.rhy_combo == 1);
    app.note_mode = 0;

    /* AI Buddy THINKING 8.5s hang watchdog: never freezes on "想一想"! */
    app.screen = MC_SCR_AI;
    app.ai.state = MC_AI_THINKING;
    app.ai_think_start_ms = 0;
    mc_ui_tick_timers(&app, 12300, acts, 4);
    assert(app.ai_think_start_ms == 12300);
    nta = mc_ui_tick_timers(&app, 21000, acts, 4);
    assert(nta >= 1 && acts[0].type == MC_ACT_AI_ABORT);

    /* Parent Settings Row 4 right -> Bluetooth Speaker Manager, Row 5 -> Cloud Backup/Restore, Row 4 left -> Wi-Fi! */
    app.screen = MC_SCR_SETTINGS; app.parent_unlocked = false; app.settings_sel = 0;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 230, .y = 230 }; /* Row 4 right: 蓝牙外放 */
    mc_ui_handle_event(&app, &ev, 21900, acts, 4);
    assert(app.screen == MC_SCR_BT);
    app.screen = MC_SCR_SETTINGS;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 120, .y = 280 }; /* Row 5 left: 云端备份 */
    na = mc_ui_handle_event(&app, &ev, 21920, acts, 4);
    assert(na >= 2 && acts[1].type == MC_ACT_CLOUD_BACKUP && acts[1].arg_int == 1);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 240, .y = 280 }; /* Row 5 right: 云端恢复 */
    na = mc_ui_handle_event(&app, &ev, 21940, acts, 4);
    assert(na >= 2 && acts[1].type == MC_ACT_CLOUD_RESTORE);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 80, .y = 230 }; /* Row 4 left: Wi-Fi网络设置 */
    na = mc_ui_handle_event(&app, &ev, 22000, acts, 4);
    assert(app.screen == MC_SCR_WIFI && app.wifi_view == 0 && na >= 2);
    /* Tap "搜附近Wi-Fi" (y=270) -> opens View 1 & triggers MC_ACT_WIFI_SCAN */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 160, .y = 270 };
    na = mc_ui_handle_event(&app, &ev, 22100, acts, 4);
    assert(app.wifi_view == 1 && na >= 1 && acts[0].type == MC_ACT_WIFI_SCAN);
    mc_hw_wifi_start_scan();
    app.wifi_op_state = mc_hw_wifi_get_op(app.wifi_op_msg, sizeof(app.wifi_op_msg),
                                          app.wifi_scans, MC_MAX_WIFI_SCAN, &app.wifi_scan_count);
    assert(app.wifi_scan_count >= 3);
    /* Tap row 1 ("Phone_Hotspot", secured, y=73+50=123..168) -> enters View 2 (123 numpad) */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 120, .y = 145 };
    mc_ui_handle_event(&app, &ev, 22200, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 120, .y = 145 };
    mc_ui_handle_event(&app, &ev, 22230, acts, 4);
    assert(app.wifi_view == 2 && app.wifi_kb_mode == 0 && strcmp(app.wifi_target_ssid, "Phone_Hotspot") == 0);
    /* Type '1' on numpad (x=50, y=95), switch to abc (x=97, y=290), type 'q' (x=18, y=105),
     * switch to ABC (x=97, y=290), type 'A' (x=20, y=165), backspace once, then tap "连接" (x=250, y=290)! */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 50, .y = 95 };
    mc_ui_handle_event(&app, &ev, 22300, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 97, .y = 290 };
    mc_ui_handle_event(&app, &ev, 22320, acts, 4);
    assert(app.wifi_kb_mode == 1);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 18, .y = 105 };
    mc_ui_handle_event(&app, &ev, 22340, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 97, .y = 290 };
    mc_ui_handle_event(&app, &ev, 22360, acts, 4);
    assert(app.wifi_kb_mode == 2);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 20, .y = 165 };
    mc_ui_handle_event(&app, &ev, 22380, acts, 4);
    assert(strcmp(app.wifi_pass, "1qA") == 0);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 280, .y = 50 }; /* Backspace */
    mc_ui_handle_event(&app, &ev, 22400, acts, 4);
    assert(strcmp(app.wifi_pass, "1q") == 0);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 250, .y = 290 }; /* Connect! */
    na = mc_ui_handle_event(&app, &ev, 22420, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_WIFI_CONNECT_NEW && strcmp(acts[0].arg_str, "Phone_Hotspot") == 0 && strcmp(acts[0].arg_str2, "1q") == 0);

    /* Woodfish tightened style-pill hit zone: side tap (x=30, y=270) knocks instead of flipping style! */
    app.screen = MC_SCR_WOODFISH;
    app.col.stats.woodfish_style = 1; /* bowl */
    int wt = app.col.stats.woodfish_today;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 30, .y = 270 };
    mc_ui_handle_event(&app, &ev, 12500, acts, 4);
    assert(app.col.stats.woodfish_style == 1 && app.col.stats.woodfish_today == wt + 1);

    /* English Phonics richer Stage 0 + Auto-Unlock after 6 correct answers + Reward Loop! */
    app.screen = MC_SCR_ENGLISH;
    app.col.stats.eng_stage = 0;
    app.col.stats.eng_correct_cnt = 0;
    app.col.stats.learn_stars = 0;
    app.col.stats.learn_streak = 0;
    app.col.stats.bonus_eggs = 0;
    app.learn.q_idx = 0;
    mc_learn_next_question(&app, 13000);
    assert(strcmp(MC_ENG_ITEMS[app.learn.eng_item_id].answer, "m") == 0);
    assert(mc_learn_match_stt(&app, "嗯 M") == app.learn.correct_slot);

    for (int s = 0; s < 6; s++) {
        mc_learn_next_question(&app, 13200 + (uint64_t)s * 100);
        int bx = 50 + app.learn.correct_slot * 101;
        ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = bx, .y = 260 };
        mc_ui_handle_event(&app, &ev, 13250 + (uint64_t)s * 100, acts, 4);
        assert(app.learn.answered_ok);
    }
    assert(app.col.stats.learn_stars == 6);
    assert(app.col.stats.eng_stage == 1); /* Auto-unlocked Stage 1 after 6 correct! */
    assert(app.col.stats.bonus_eggs >= 2);
    assert(mc_storage_skin_unlocked(&app.col, 1)); /* Rocket Chick unlocked at 5 stars! */
    assert(!mc_storage_skin_unlocked(&app.col, 2)); /* Winged Dino still locked until 10 stars */

    /* Math 4-Mode Upgraded Curriculum: <=10 Visual + <=20 Carry/Borrow + Compare/Pattern + Story/Mul-Div */
    app.screen = MC_SCR_MATH;
    app.learn.sub_mode = 0;
    for (int q = 0; q < 20; q++) {
        mc_learn_next_question(&app, 14000 + (uint64_t)q * 77);
        assert(app.learn.math_ans >= 1 && app.learn.math_ans <= 10);
    }
    app.learn.sub_mode = 1;
    mc_learn_next_question(&app, 16000);
    assert(app.learn.math_ans >= 2 && app.learn.math_ans <= 20);
    app.learn.sub_mode = 3;
    mc_learn_next_question(&app, 16100);
    assert(app.learn.math_op == MC_MATH_OP_MUL || app.learn.math_op == MC_MATH_OP_DIV || app.learn.math_op == MC_MATH_OP_STORY);

    /* Hanzi & QR Code encoder verification */
    app.screen = MC_SCR_HANZI;
    mc_learn_next_question(&app, 17000);
    assert(mc_learn_match_stt(&app, app.learn.choices[app.learn.correct_slot]) == app.learn.correct_slot);

    McQrCode qr;
    assert(mc_qr_encode("https://github.com/fantasy19hit-lab/pocket-e1", &qr));
    assert(qr.valid && qr.size == 33);
    /* Version 7-L (45x45) long URL encoding (130+ bytes)! */
    assert(mc_qr_encode("https://example.com/pocket-e1/setup?device=demo-e1-01&token=A1B2C3D4E5F60718293A4B5C6D7E8F90_demo_payload_1764900000000", &qr));
    assert(qr.valid && qr.size == 45);

    /* User-Configurable Radio (radio.conf) & 10 Original Detective Cases */
    {
        FILE *rf = fopen("/tmp/test_mc_radio.conf", "w");
        assert(rf != NULL);
        fputs("# comment line\n"
              "示例轻音乐台|音乐|https://radio.example.com/piano.mp3\n"
              "坏协议忽略|测试|file:///etc/passwd\n"
              "自然白噪音|自然|https://radio.example.com/rain.m3u8\n", rf);
        fclose(rf);
        assert(mc_radio_load_conf("/tmp/test_mc_radio.conf", &app.radio) == 2);
        assert(strcmp(app.radio.items[0].name, "示例轻音乐台") == 0);
        assert(strcmp(app.radio.items[1].tag, "自然") == 0);
    }
    assert(MC_DET_CASE_COUNT == 10);
    app.screen = MC_SCR_RADIO;
    app.radio_tab = 0;
    ev = (McEvent){ .type = MC_EV_KEY_REC_DOWN };
    na = mc_ui_handle_event(&app, &ev, 18000, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_MEDIA_PLAY);

    app.screen = MC_SCR_STORY;
    app.story_tab = 0; app.det_case_idx = 3; app.det_solved = false; /* Case 4: Honey cake (idx 0) */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 50, .y = 260 };
    mc_ui_handle_event(&app, &ev, 18500, acts, 4);
    assert(app.det_solved);

    /* Story 4-View Browser (Album Home -> -20/+20 Episode Picker -> Recent History -> Seekable Player) */
    mc_stories_ensure(&app.stories);
    app.story_tab = 1;
    app.stories.count = 0;
    for (int i = 0; i < 60; i++) {
        McStoryTrack *tr = &app.stories.items[app.stories.count++];
        memset(tr, 0, sizeof(*tr));
        snprintf(tr->album, sizeof(tr->album), "01_科学探案 1");
        snprintf(tr->title, sizeof(tr->title), "%03d 森林探案第%d集", i + 1, i + 1);
        snprintf(tr->path, sizeof(tr->path), "/tmp/st_s1_%03d.mp3", i + 1);
        tr->duration_sec = 200;
    }
    for (int i = 0; i < 12; i++) {
        McStoryTrack *tr = &app.stories.items[app.stories.count++];
        memset(tr, 0, sizeof(*tr));
        snprintf(tr->album, sizeof(tr->album), "02_深海奇遇 1");
        snprintf(tr->title, sizeof(tr->title), "%03d 深海奇遇第%d集", i + 1, i + 1);
        snprintf(tr->path, sizeof(tr->path), "/tmp/st_s2_%03d.mp3", i + 1);
        tr->duration_sec = 240;
    }
    mc_stories_rebuild_albums(&app.stories);
    assert(app.stories.album_count == 2);
    assert(strcmp(app.stories.albums[0].disp_name, "科学探案 1") == 0 && app.stories.albums[0].count == 60);
    assert(strcmp(app.stories.albums[1].disp_name, "深海奇遇 1") == 0 && app.stories.albums[1].start_idx == 60 && app.stories.albums[1].count == 12);

    /* View 0: tap Album 0 (row 0: y=110..148) -> enters View 1 on page 0 */
    app.story_view = 0; app.story_alb_page = 0; app.media_playing = false;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 120, .y = 128 };
    mc_ui_handle_event(&app, &ev, 18520, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 120, .y = 128 };
    mc_ui_handle_event(&app, &ev, 18540, acts, 4);
    assert(app.story_view == 1 && app.story_alb_idx == 0 && app.story_ep_page == 0);

    /* View 1: tap >> (+20 episodes = +5 pages: x=280, y=296) -> page 0 to 5, then << (x=36, y=296) -> page 0 */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 280, .y = 296 };
    mc_ui_handle_event(&app, &ev, 18550, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 280, .y = 296 };
    mc_ui_handle_event(&app, &ev, 18560, acts, 4);
    assert(app.story_ep_page == 5);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 36, .y = 296 };
    mc_ui_handle_event(&app, &ev, 18565, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 36, .y = 296 };
    mc_ui_handle_event(&app, &ev, 18570, acts, 4);
    assert(app.story_ep_page == 0);

    /* Jump to page 5 again and tap row 2 (episode index 22) -> enters View 3, starts playing, logs history! */
    app.story_ep_page = 5;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 140, .y = 212 };
    mc_ui_handle_event(&app, &ev, 18575, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 140, .y = 212 };
    na = mc_ui_handle_event(&app, &ev, 18585, acts, 4);
    assert(app.story_view == 3 && app.story_idx == 22 && na >= 1 && acts[0].type == MC_ACT_MEDIA_PLAY);
    assert(app.col.story_hist_count == 1 && strcmp(app.col.story_hist[0].path, "/tmp/st_s1_023.mp3") == 0);

    /* View 3: Tap middle of progress bar (x=160, y=220) -> seeks to 100s & updates history! */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 160, .y = 220 };
    na = mc_ui_handle_event(&app, &ev, 18600, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_MEDIA_PLAY && acts[0].arg_int == 100);
    assert(app.col.story_hist[0].pos_sec == 100);

    /* View 3 -> Smart Back via STOP (3 -> 1 -> 0) and verify re-entering Album 0 auto-lands on ep 22's page (page 5)! */
    ev = (McEvent){ .type = MC_EV_KEY_STOP_DOWN };
    mc_ui_handle_event(&app, &ev, 18620, acts, 4);
    assert(app.story_view == 1 && app.story_ep_page == 5);
    mc_ui_handle_event(&app, &ev, 18640, acts, 4);
    assert(app.story_view == 0);
    /* Tap "接着听 >" (x=100, y=90) while not playing -> resumes ep 22 at saved 100s! */
    app.media_playing = false;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 100, .y = 90 };
    mc_ui_handle_event(&app, &ev, 18660, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 100, .y = 90 };
    na = mc_ui_handle_event(&app, &ev, 18675, acts, 4);
    assert(app.story_view == 3 && app.story_idx == 22 && na >= 1 && acts[0].type == MC_ACT_MEDIA_PLAY && acts[0].arg_int == 100);

    /* Tap "最近听" from View 3 top-right (x=255, y=90) -> View 2, tap row 0 -> resumes 100s in View 3! */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 255, .y = 90 };
    mc_ui_handle_event(&app, &ev, 18685, acts, 4);
    assert(app.story_view == 2);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 140, .y = 128 };
    mc_ui_handle_event(&app, &ev, 18690, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 140, .y = 128 };
    na = mc_ui_handle_event(&app, &ev, 18695, acts, 4);
    assert(app.story_view == 3 && na >= 1 && acts[0].type == MC_ACT_MEDIA_PLAY && acts[0].arg_int == 100);

    /* View 3: Tap "重听" pill (x=262, y=188) -> restarts cleanly from 0s! */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 262, .y = 188 };
    na = mc_ui_handle_event(&app, &ev, 18700, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_MEDIA_PLAY && acts[0].arg_int == 0);
    assert(app.col.story_hist[0].pos_sec == 0);

    /* Verify story_history.tsv persistence across reboot & per-album auto-resume! */
    mc_storage_record_story_hist(&app.col, "/tmp/st_s1_023.mp3", "01_科学探案 1", "023 森林探案第23集", 137, 200);
    McCollection hist_reload;
    mc_storage_init(&hist_reload, "/tmp/test_mc_storage_unit");
    mc_storage_load(&hist_reload);
    assert(hist_reload.story_hist_count == 1 && hist_reload.story_hist[0].pos_sec == 137);
    assert(mc_storage_find_album_hist(&hist_reload, "01_科学探案 1") == 0);

    /* Optional external GB2312 CJK font pack (skipped cleanly if not generated yet) */
    (void)mc_ui_load_ext_font("assets/font_cjk24.bin");

    app.screen = MC_SCR_RADIO;
    app.radio_tab = 1;
    app.music_view = 0; app.music_pl_page = 0; app.music_tr_page = 0;
    app.music.ready = true;
    app.music.playlist_count = 6;
    app.music.playlist_idx = 0;
    app.music.playlists[0] = (McMusicPlaylist){ .id = 1, .name = "全部音乐", .track_count = 30 };
    app.music.playlists[1] = (McMusicPlaylist){ .id = 2, .name = "我喜欢的音乐", .track_count = 33 };
    app.music.playlists[2] = (McMusicPlaylist){ .id = 3, .name = "轻音乐精选", .track_count = 18 };
    app.music.playlists[3] = (McMusicPlaylist){ .id = 4, .name = "睡前晚安曲", .track_count = 20 };
    app.music.playlists[4] = (McMusicPlaylist){ .id = 5, .name = "古典钢琴集", .track_count = 50 };
    app.music.playlists[5] = (McMusicPlaylist){ .id = 6, .name = "自然白噪音", .track_count = 12 };
    app.music.track_count = 6;
    app.music.track_idx = 0;
    for (int t = 0; t < 6; t++) {
        app.music.tracks[t].id = 3000 + t;
        snprintf(app.music.tracks[t].title, sizeof(app.music.tracks[t].title), "森林晨曲%d", t + 1);
        snprintf(app.music.tracks[t].artist, sizeof(app.music.tracks[t].artist), "轻音乐工坊");
        app.music.tracks[t].duration_sec = 240;
    }

    /* Level 0: swipe up flips playlist page 0 -> 1, swipe down flips back 1 -> 0 */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 160, .y = 240 };
    mc_ui_handle_event(&app, &ev, 19000, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 160, .y = 140 };
    mc_ui_handle_event(&app, &ev, 19060, acts, 4);
    assert(app.music_view == 0 && app.music_pl_page == 1);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 160, .y = 140 };
    mc_ui_handle_event(&app, &ev, 19100, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 160, .y = 240 };
    mc_ui_handle_event(&app, &ev, 19160, acts, 4);
    assert(app.music_view == 0 && app.music_pl_page == 0);

    /* Level 0 -> Level 1: tap row 1 ("我喜欢的音乐", y = 151..190) -> MC_ACT_MUSIC_SELECT_PL(1) */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 120, .y = 168 };
    mc_ui_handle_event(&app, &ev, 19200, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 120, .y = 168 };
    na = mc_ui_handle_event(&app, &ev, 19240, acts, 4);
    assert(app.music_view == 1 && na >= 1 && acts[0].type == MC_ACT_MUSIC_SELECT_PL && acts[0].arg_int == 1);

    /* Level 1 -> Level 2: tap song row 2 (y = 194..233) -> MC_ACT_MUSIC_PLAY(2) & enters Player */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 140, .y = 212 };
    mc_ui_handle_event(&app, &ev, 19300, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 140, .y = 212 };
    na = mc_ui_handle_event(&app, &ev, 19340, acts, 4);
    assert(app.music_view == 2 && na >= 1 && acts[0].type == MC_ACT_MUSIC_PLAY && acts[0].arg_int == 2);
    app.media_playing = true;
    app.music.playing_id = 3002;

    /* Level 2: tap Play Mode pill (x=240, y=88) -> MC_ACT_MUSIC_PLAY_MODE */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 240, .y = 88 };
    na = mc_ui_handle_event(&app, &ev, 19400, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_MUSIC_PLAY_MODE);

    /* Smart Back via top-left "←" (x=24, y=16): Level 2 -> Level 1 -> Level 0 */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 24, .y = 16 };
    na = mc_ui_handle_event(&app, &ev, 19500, acts, 4);
    assert(app.screen == MC_SCR_RADIO && app.music_view == 1 && na == 0);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 24, .y = 16 };
    na = mc_ui_handle_event(&app, &ev, 19550, acts, 4);
    assert(app.screen == MC_SCR_RADIO && app.music_view == 0 && na == 0);
    /* Level 0: tap Rescan button (x=277, y=88) -> MC_ACT_MUSIC_RESCAN */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 277, .y = 88 };
    mc_ui_handle_event(&app, &ev, 19650, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 277, .y = 88 };
    na = mc_ui_handle_event(&app, &ev, 19680, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_MUSIC_RESCAN);

    /* Tap glowing "播>" pill on Level 0 (x=210, y=88) -> jumps right back to Player (Level 2)! */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 210, .y = 88 };
    mc_ui_handle_event(&app, &ev, 20100, acts, 4);
    ev = (McEvent){ .type = MC_EV_TOUCH_UP, .x = 210, .y = 88 };
    mc_ui_handle_event(&app, &ev, 20140, acts, 4);
    assert(app.screen == MC_SCR_RADIO && app.music_view == 2);
    /* STOP key drills cleanly 2 -> 1 -> 0 -> Home */
    ev = (McEvent){ .type = MC_EV_KEY_STOP_DOWN };
    mc_ui_handle_event(&app, &ev, 19700, acts, 4);
    assert(app.screen == MC_SCR_RADIO && app.music_view == 1);
    mc_ui_handle_event(&app, &ev, 19750, acts, 4);
    assert(app.screen == MC_SCR_RADIO && app.music_view == 0);
    mc_ui_handle_event(&app, &ev, 19800, acts, 4);
    assert(app.screen == MC_SCR_HOME);

    /* Local Music Library folder scan + play_mode cycling + Local MP3 Seek! */
    system("rm -rf /tmp/test_mc_music && mkdir -p /tmp/test_mc_music/01_轻音乐 /tmp/test_mc_music/02_冥想集 && "
           "dd if=/dev/zero of='/tmp/test_mc_music/01_轻音乐/01_自然工坊 - 清晨雨声.mp3' bs=1024 count=240 2>/dev/null && "
           "dd if=/dev/zero of='/tmp/test_mc_music/02_冥想集/01_星海乐团 - 深海回响.mp3' bs=1024 count=480 2>/dev/null");
    mc_music_init("/tmp/test_mc_music", "");
    McMusicStatus st;
    mc_music_get_status(&st);
    assert(st.ready && st.playlist_count == 2);
    assert(strcmp(st.playlists[0].name, "轻音乐") == 0 && st.track_count == 1);
    assert(strcmp(st.tracks[0].title, "清晨雨声") == 0 && strcmp(st.tracks[0].artist, "自然工坊") == 0);
    /* Switch local playlist 0 -> 1 instantaneously */
    mc_music_select_playlist(1);
    mc_music_get_status(&st);
    assert(st.playlist_idx == 1 && st.track_count == 1 && strcmp(st.tracks[0].title, "深海回响") == 0);
    mc_music_play_track(0);
    mc_music_get_status(&st);
    assert(st.playing_id > 0 && st.playing_dur_sec > 0);
    /* UI seek tap on progress bar for local track -> MC_ACT_MUSIC_SEEK */
    app.screen = MC_SCR_RADIO; app.radio_tab = 1; app.music_view = 2;
    app.music = st;
    app.music.playing_dur_sec = 2400;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 160, .y = 220 };
    na = mc_ui_handle_event(&app, &ev, 20500, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_MUSIC_SEEK && acts[0].arg_int > 1100 && acts[0].arg_int < 1250);

    assert(st.play_mode == 0);
    mc_music_cycle_play_mode();
    mc_music_get_status(&st);
    assert(st.play_mode == 1);
    mc_music_cycle_play_mode();
    mc_music_get_status(&st);
    assert(st.play_mode == 2);
    mc_music_cycle_play_mode();
    mc_music_get_status(&st);
    assert(st.play_mode == 0);
    system("rm -rf /tmp/test_mc_music /tmp/test_mc_radio.conf");

    /* Direct tap on Home top-right Wi-Fi icon opens Network Settings + One-Tap Wi-Fi On/Off Toggle! */
    app.screen = MC_SCR_HOME; app.hw.wifi_connected = true;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 240, .y = 14 };
    na = mc_ui_handle_event(&app, &ev, 21000, acts, 4);
    assert(app.screen == MC_SCR_WIFI && app.wifi_return_scr == MC_SCR_HOME);
    /* Tap right side of top card (x=256, y=64) -> MC_ACT_WIFI_TOGGLE(0) */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 256, .y = 64 };
    na = mc_ui_handle_event(&app, &ev, 21050, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_WIFI_TOGGLE && acts[0].arg_int == 0);
    /* Back returns cleanly straight to Home */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 24, .y = 14 };
    mc_ui_handle_event(&app, &ev, 21100, acts, 4);
    assert(app.screen == MC_SCR_HOME);

    mc_stories_free(&app.stories);
    printf("[PASS] Story 4-View + History + Local Music + radio.conf + Wi-Fi Scanner + CJK Pack\n");
}

static void test_brightness_and_key_sound(void) {
    remove("/tmp/test_mc_bright_unit/stats.conf");
    mc_hw_init(true);
    McAppState app;
    mc_ui_init(&app, "/tmp/test_mc_bright_unit");

    /* 1. Defaults & 4 eye-care brightness levels */
    assert(app.col.stats.key_sound == 1);
    assert(app.col.stats.brightness_level == 2);
    assert(mc_brightness_value(0) == 28);
    assert(mc_brightness_value(1) == 85);
    assert(mc_brightness_value(2) == 160);
    assert(mc_brightness_value(3) == 235);
    assert(mc_brightness_value(-1) == 160);
    assert(mc_brightness_value(9) == 160);

    /* 2. Dynamic max_brightness proportional scaling & clamping */
    assert(mc_hw_scale_brightness(0, 255) == 0);
    assert(mc_hw_scale_brightness(28, 255) == 28);
    assert(mc_hw_scale_brightness(85, 255) == 85);
    assert(mc_hw_scale_brightness(160, 255) == 160);
    assert(mc_hw_scale_brightness(235, 255) == 235);
    assert(mc_hw_scale_brightness(28, 200) == 22);
    assert(mc_hw_scale_brightness(85, 200) == 67);
    assert(mc_hw_scale_brightness(160, 200) == 125);
    assert(mc_hw_scale_brightness(235, 200) == 184);
    assert(mc_hw_scale_brightness(28, 100) == 11);
    assert(mc_hw_scale_brightness(235, 100) == 92);
    assert(mc_hw_scale_brightness(235, 1023) == 943);
    assert(mc_hw_scale_brightness(28, 0) == 28);     /* <=0 falls back to 255 */
    assert(mc_hw_scale_brightness(160, -10) == 160); /* <=0 falls back to 255 */
    assert(mc_hw_scale_brightness(1, 5) == 1);       /* never black screen when on */

    /* 3. Home topbar quick-toggle cycles dimmer-first: 2->1->0->3->2 with toast & hw update */
    McUiAction acts[4];
    app.screen = MC_SCR_HOME;
    McEvent ev = { .type = MC_EV_TOUCH_DOWN, .x = 170, .y = 14 };
    int na = mc_ui_handle_event(&app, &ev, 1000, acts, 4);
    assert(app.col.stats.brightness_level == 1 && mc_hw_get_brightness() == 85);
    assert(strcmp(app.bright_toast, "柔和室内") == 0 && app.bright_toast_until_ms == 2800);
    assert(na == 1 && acts[0].type == MC_ACT_PLAY_SFX && strcmp(acts[0].arg_str, "click.wav") == 0);

    na = mc_ui_handle_event(&app, &ev, 1100, acts, 4);
    assert(app.col.stats.brightness_level == 0 && mc_hw_get_brightness() == 28);
    assert(strcmp(app.bright_toast, "护眼夜灯") == 0);

    /* 4. Sleep & Wake preserve saved Night-Lamp brightness (28, NOT hardcoded 160!) */
    ev = (McEvent){ .type = MC_EV_KEY_POWER_SHORT };
    mc_ui_handle_event(&app, &ev, 1200, acts, 4);
    assert(!app.hw.screen_on && mc_hw_get_brightness() == 0);
    mc_ui_handle_event(&app, &ev, 1300, acts, 4);
    assert(app.hw.screen_on && mc_hw_get_brightness() == 28);

    mc_ui_handle_event(&app, &ev, 1400, acts, 4);
    assert(!app.hw.screen_on && mc_hw_get_brightness() == 0);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 100, .y = 100 };
    mc_ui_handle_event(&app, &ev, 1500, acts, 4);
    assert(app.hw.screen_on && mc_hw_get_brightness() == 28);

    /* Finish 4-cycle: 0->3->2 */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 170, .y = 14 };
    mc_ui_handle_event(&app, &ev, 1600, acts, 4);
    assert(app.col.stats.brightness_level == 3 && mc_hw_get_brightness() == 235);
    assert(strcmp(app.bright_toast, "户外明亮") == 0);
    mc_ui_handle_event(&app, &ev, 1700, acts, 4);
    assert(app.col.stats.brightness_level == 2 && mc_hw_get_brightness() == 160);
    assert(strcmp(app.bright_toast, "标准日常") == 0);

    /* 5. Parent Settings 6-row controls: Brightness (-/+/center) & Key Sound toggle + MARK wrap */
    app.screen = MC_SCR_SETTINGS; app.parent_unlocked = false; app.settings_sel = 0;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 155, .y = 50 }; /* Row 0 '-' */
    mc_ui_handle_event(&app, &ev, 2000, acts, 4);
    assert(app.col.stats.brightness_level == 1 && mc_hw_get_brightness() == 85);
    mc_ui_handle_event(&app, &ev, 2050, acts, 4);
    assert(app.col.stats.brightness_level == 0 && mc_hw_get_brightness() == 28);
    mc_ui_handle_event(&app, &ev, 2100, acts, 4); /* Clamped at 0 */
    assert(app.col.stats.brightness_level == 0 && mc_hw_get_brightness() == 28);

    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 280, .y = 50 }; /* Row 0 '+' */
    mc_ui_handle_event(&app, &ev, 2150, acts, 4);
    assert(app.col.stats.brightness_level == 1);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 218, .y = 50 }; /* Row 0 center cycle */
    mc_ui_handle_event(&app, &ev, 2200, acts, 4);
    assert(app.col.stats.brightness_level == 2);
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 280, .y = 50 }; /* '+' -> 3 */
    mc_ui_handle_event(&app, &ev, 2250, acts, 4);
    assert(app.col.stats.brightness_level == 3 && mc_hw_get_brightness() == 235);
    mc_ui_handle_event(&app, &ev, 2300, acts, 4); /* Clamped at 3 */
    assert(app.col.stats.brightness_level == 3);

    /* Physical MARK cycles 0..5 -> 0 */
    app.settings_sel = 0;
    for (int k = 0; k < 6; k++) {
        ev = (McEvent){ .type = MC_EV_KEY_MARK_DOWN };
        mc_ui_handle_event(&app, &ev, 2400 + (uint64_t)k * 30, acts, 4);
        ev.type = MC_EV_KEY_MARK_UP;
        mc_ui_handle_event(&app, &ev, 2410 + (uint64_t)k * 30, acts, 4);
    }
    assert(app.settings_sel == 0);

    /* Set Night Lamp (0) and toggle Key Sound OFF (Row 1, y=95) -> immediately silent! */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 218, .y = 50 }; /* 3 -> 0 */
    mc_ui_handle_event(&app, &ev, 2600, acts, 4);
    assert(app.col.stats.brightness_level == 0 && mc_hw_get_brightness() == 28);

    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 250, .y = 95 }; /* Row 1: 按键音 OFF */
    na = mc_ui_handle_event(&app, &ev, 2650, acts, 4);
    assert(app.col.stats.key_sound == 0 && na == 0);

    /* 6. Persistence across reload of stats.conf */
    McCollection reloaded;
    mc_storage_init(&reloaded, "/tmp/test_mc_bright_unit");
    mc_storage_load(&reloaded);
    assert(reloaded.stats.brightness_level == 0);
    assert(reloaded.stats.key_sound == 0);

    /* 7. Key sound muted: click.wav & vol_max.wav suppressed, voices & non-click audio intact! */
    app.screen = MC_SCR_HOME;
    app.hw.volume_pct = 70;
    ev = (McEvent){ .type = MC_EV_KEY_VOL_UP };
    na = mc_ui_handle_event(&app, &ev, 3000, acts, 4);
    assert(na == 1 && acts[0].type == MC_ACT_SET_VOLUME && acts[0].arg_int == 80); /* NO vol_max.wav! */
    app.hw.volume_pct = 80;
    ev = (McEvent){ .type = MC_EV_KEY_VOL_DOWN };
    na = mc_ui_handle_event(&app, &ev, 3050, acts, 4);
    assert(na == 1 && acts[0].type == MC_ACT_SET_VOLUME && acts[0].arg_int == 70); /* NO click.wav! */

    /* Entering Hatch from Page 1 degrades PLAY_SFX_AND_VOICE("click.wav", "v_mode_hatch.wav") -> PLAY_VOICE("v_mode_hatch.wav") */
    app.home_page = 1;
    app.home_sel = 0;
    ev = (McEvent){ .type = MC_EV_KEY_REC_DOWN };
    na = mc_ui_handle_event(&app, &ev, 3100, acts, 4);
    assert(app.screen == MC_SCR_HATCH && na == 1 &&
           acts[0].type == MC_ACT_PLAY_VOICE && strcmp(acts[0].arg_str, "v_mode_hatch.wav") == 0);

    /* Back to Home degrades to PLAY_VOICE("v_home.wav") */
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 24, .y = 14 };
    na = mc_ui_handle_event(&app, &ev, 3150, acts, 4);
    assert(app.screen == MC_SCR_HOME && na == 1 &&
           acts[0].type == MC_ACT_PLAY_VOICE && strcmp(acts[0].arg_str, "v_home.wav") == 0);

    /* 3s MARK+STOP timer degrades to PLAY_VOICE("v_mode_settings.wav") */
    ev = (McEvent){ .type = MC_EV_KEY_MARK_DOWN }; mc_ui_handle_event(&app, &ev, 4000, acts, 4);
    ev = (McEvent){ .type = MC_EV_KEY_STOP_DOWN }; mc_ui_handle_event(&app, &ev, 4020, acts, 4);
    na = mc_ui_tick_timers(&app, 7100, acts, 4);
    assert(app.screen == MC_SCR_SETTINGS && na == 1 &&
           acts[0].type == MC_ACT_PLAY_VOICE && strcmp(acts[0].arg_str, "v_mode_settings.wav") == 0);
    ev = (McEvent){ .type = MC_EV_KEY_MARK_UP }; mc_ui_handle_event(&app, &ev, 7120, acts, 4);
    ev = (McEvent){ .type = MC_EV_KEY_STOP_UP }; mc_ui_handle_event(&app, &ev, 7130, acts, 4);

    /* Non-click audio MUST remain 100% unaffected when key_sound == 0 */
    app.screen = MC_SCR_NOTE; app.note_mode = 0; app.note_inst = 0; app.note_song = 0;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 50, .y = 200 };
    na = mc_ui_handle_event(&app, &ev, 7200, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_SYNTH_NOTE);

    app.screen = MC_SCR_WOODFISH;
    ev = (McEvent){ .type = MC_EV_KEY_REC_DOWN };
    na = mc_ui_handle_event(&app, &ev, 7300, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_SYNTH_NOTE);

    app.screen = MC_SCR_RADIO; app.radio_tab = 0;
    app.radio.count = 1;
    snprintf(app.radio.items[0].name, sizeof(app.radio.items[0].name), "示例电台");
    snprintf(app.radio.items[0].tag, sizeof(app.radio.items[0].tag), "音乐");
    snprintf(app.radio.items[0].url, sizeof(app.radio.items[0].url), "https://radio.example.com/live.mp3");
    ev = (McEvent){ .type = MC_EV_KEY_REC_DOWN };
    na = mc_ui_handle_event(&app, &ev, 7400, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_MEDIA_PLAY);

    app.screen = MC_SCR_ENGLISH; app.learn.answered_ok = false;
    mc_learn_next_question(&app, 7500);
    int ok_x = 50 + app.learn.correct_slot * 101;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = ok_x, .y = 260 };
    na = mc_ui_handle_event(&app, &ev, 7550, acts, 4);
    assert(na >= 1 && acts[0].type == MC_ACT_PLAY_SFX_AND_VOICE &&
           strcmp(acts[0].arg_str, "learn_ok.wav") == 0);

    /* Toggle Key Sound back ON in Settings -> plays confirmation click.wav! */
    app.screen = MC_SCR_SETTINGS; app.parent_unlocked = false;
    ev = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = 250, .y = 95 };
    na = mc_ui_handle_event(&app, &ev, 7600, acts, 4);
    assert(app.col.stats.key_sound == 1 && na == 1 &&
           acts[0].type == MC_ACT_PLAY_SFX && strcmp(acts[0].arg_str, "click.wav") == 0);

    mc_stories_free(&app.stories);
    printf("[PASS] 4-level eye-care brightness, max_brightness scaling, wake restore & key-sound mute isolation\n");
}

int main(void) {
    test_doa_4_directions();
    test_stealth_levels();
    test_mob_classification_and_cry();
    test_smart_eviction_and_dex_tabs();
    test_storage_and_ui_flow();
    test_brightness_and_key_sound();
    printf("ALL CORE TESTS PASSED!\n");
    return 0;
}
