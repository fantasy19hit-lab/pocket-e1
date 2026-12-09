#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "mc_bt.h"
#include "mc_cloud.h"
#include "mc_ai.h"
#include "mc_dsp.h"
#include "mc_hw.h"
#include "mc_island.h"
#include "mc_learn.h"
#include "mc_media.h"
#include "mc_pet.h"
#include "mc_storage.h"
#include "mc_ui.h"

#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static volatile bool g_quit = false;
static McCloudSync g_cloud;
static void on_sig(int s) { (void)s; g_quit = true; }

static void bt_get_pcm_adapter(char *out_pcm, size_t n, uint32_t *out_seq) {
    (void)mc_bt_get_active_pcm(out_pcm, n, out_seq);
}

typedef struct {
    char data_dir[256];       /* /mnt/sdcard/mc-e1 */
    char stories_dir[256];    /* /mnt/sdcard/Stories */
    char stories_fb_dir[256]; /* /userdata/mc-e1/stories */
    char sfx_dir[256];        /* /userdata/mc-e1/sfx */
    char voice_dir[256];      /* /userdata/mc-e1/voice */
    char tagger_bin[256];     /* /userdata/mc-e1/bin/sherpa-onnx-offline-audio-tagging */
    char model_path[256];     /* /userdata/mc-e1/model/model.int8.onnx */
    char labels_path[256];    /* /userdata/mc-e1/model/class_labels_indices.csv */
    char mic_conf[256];       /* /userdata/mc-e1/mic_cal.conf */
    char ai_conf[256];        /* /userdata/mc-e1/ai_voice.conf */
    char radio_conf[256];     /* /userdata/mc-e1/radio.conf */
    char bt_conf[256];        /* /userdata/mc-e1/bt.conf */
    char sync_conf[256];      /* /userdata/mc-e1/sync.conf */
    char music_dir[256];      /* /mnt/sdcard/Music */
    char music_fb_dir[256];   /* /userdata/mc-e1/music */
    char ext_font[256];       /* /userdata/mc-e1/font_cjk24.bin */
} McPaths;

static void paths_default(McPaths *p) {
    const char *base = getenv("MC_APP_DIR");
    if (!base || !base[0]) base = "/userdata/mc-e1";
    const char *data = getenv("MC_DATA_DIR");
    if (!data || !data[0]) data = "/mnt/sdcard/mc-e1";
    const char *sdir = getenv("MC_STORIES_DIR");
    if (!sdir || !sdir[0]) sdir = "/mnt/sdcard/Stories";
    snprintf(p->data_dir, sizeof(p->data_dir), "%s", data);
    snprintf(p->stories_dir, sizeof(p->stories_dir), "%s", sdir);
    snprintf(p->stories_fb_dir, sizeof(p->stories_fb_dir), "%s/stories", base);
    snprintf(p->sfx_dir, sizeof(p->sfx_dir), "%s/sfx", base);
    snprintf(p->voice_dir, sizeof(p->voice_dir), "%s/voice", base);
    snprintf(p->tagger_bin, sizeof(p->tagger_bin), "%s/bin/sherpa-onnx-offline-audio-tagging", base);
    snprintf(p->model_path, sizeof(p->model_path), "%s/model/model.int8.onnx", base);
    snprintf(p->labels_path, sizeof(p->labels_path), "%s/model/class_labels_indices.csv", base);
    snprintf(p->mic_conf, sizeof(p->mic_conf), "%s/mic_cal.conf", base);
    snprintf(p->ai_conf, sizeof(p->ai_conf), "%s/ai_voice.conf", base);
    const char *mdir = getenv("MC_MUSIC_DIR");
    if (!mdir || !mdir[0]) mdir = "/mnt/sdcard/Music";
    snprintf(p->radio_conf, sizeof(p->radio_conf), "%s/radio.conf", base);
    snprintf(p->bt_conf, sizeof(p->bt_conf), "%s/bt.conf", base);
    snprintf(p->sync_conf, sizeof(p->sync_conf), "%s/sync.conf", base);
    snprintf(p->music_dir, sizeof(p->music_dir), "%s", mdir);
    snprintf(p->music_fb_dir, sizeof(p->music_fb_dir), "%s/music", base);
    snprintf(p->ext_font, sizeof(p->ext_font), "%s/font_cjk24.bin", base);
}

static bool is_key_click_sfx(const char *name) {
    return name && (strcmp(name, "click.wav") == 0 || strcmp(name, "vol_max.wav") == 0);
}

static void play_sfx(const McPaths *p, const char *name) {
    if (!name || !name[0]) return;
    char full[320];
    snprintf(full, sizeof(full), "%s/%s", p->sfx_dir, name);
    mc_hw_play_wav(full);
}

static void play_voice(const McPaths *p, const char *name) {
    if (!name || !name[0]) return;
    char full[320];
    snprintf(full, sizeof(full), "%s/%s", p->voice_dir, name);
    mc_hw_play_wav(full);
}

static void play_sfx_and_voice(const McPaths *p, const char *sfx, const char *voice) {
    char f1[320] = {0}, f2[320] = {0};
    if (sfx && sfx[0]) snprintf(f1, sizeof(f1), "%s/%s", p->sfx_dir, sfx);
    if (voice && voice[0]) snprintf(f2, sizeof(f2), "%s/%s", p->voice_dir, voice);
    mc_hw_play_wav_seq(f1, f2);
}

static void play_voice_and_wav(const McPaths *p, const char *voice, const char *wav_full) {
    char f1[320] = {0};
    if (voice && voice[0]) snprintf(f1, sizeof(f1), "%s/%s", p->voice_dir, voice);
    mc_hw_play_wav_seq(f1, wav_full);
}

static void play_reveal_trio(const McPaths *p, const char *sfx, const char *voice, const char *cry_wav_full) {
    char f1[320] = {0}, f2[320] = {0};
    if (sfx && sfx[0]) snprintf(f1, sizeof(f1), "%s/%s", p->sfx_dir, sfx);
    if (voice && voice[0]) snprintf(f2, sizeof(f2), "%s/%s", p->voice_dir, voice);
    mc_hw_play_wav_seq3(f1, f2, cry_wav_full);
}

/* ---------- Shared Audio Capture Thread (Radar/Stealth + Smart-VAD Hatch + Hybrid AI Voice) ---------- */
typedef enum {
    CAP_IDLE = 0,
    CAP_RADAR,
    CAP_HATCH_REC,
    CAP_AI_PTT,
} CapMode;

static pthread_mutex_t g_cap_mu = PTHREAD_MUTEX_INITIALIZER;
static CapMode g_cap_mode = CAP_IDLE;
static uint64_t g_cap_mute_until_ms = 0;
static McMicConfig g_mic_cfg;
static McRadarFrame g_radar_shared;

/* Smart-VAD Hatch capture buffer & state */
static int16_t g_hatch_buf[16000 * 4];
static size_t g_hatch_samples = 0;
static bool g_hatch_done = false;
static bool g_hatch_heard_shared = false;
static bool g_hatch_timeout_silent = false;
static uint64_t g_hatch_rec_open_ms = 0;
static uint64_t g_hatch_first_sound_ms = 0;
static uint64_t g_hatch_last_sound_ms = 0;
static uint8_t g_live_bars_shared[MC_WAVE_BARS];
static float g_capture_prog_shared = 0.0f;

/* Hybrid & Continuous AI Voice Dynamic Room-Floor VAD auto-stop state */
static bool g_ai_tap_mode_shared = false;
static bool g_ai_quiz_mode_shared = false;
static bool g_ai_heard_speech = false;
static bool g_ai_auto_stop_req = false;
static bool g_ai_silent_timeout_req = false;
static float g_ai_noise_floor = 0.0020f;
static uint64_t g_ai_start_ms = 0;
static uint64_t g_ai_last_voice_ms = 0;
static int g_mimic_target_mob = -1;
static volatile bool g_cap_fly_mode = false;

static void *cap_thread_fn(void *arg) {
    (void)arg;
    int32_t raw8[1024 * 8];
    int16_t mono16[342];
    bool open = false;

    while (!g_quit) {
        pthread_mutex_lock(&g_cap_mu);
        CapMode mode = g_cap_mode;
        uint64_t mute_until = g_cap_mute_until_ms;
        pthread_mutex_unlock(&g_cap_mu);

        if (mode == CAP_IDLE) {
            if (open) { mc_hw_cap_close(); open = false; }
            usleep(25000);
            continue;
        }
        if (!open) {
            if (mc_hw_cap_open() == 0) {
                open = true;
                for (int skip = 0; skip < 2; skip++) {
                    (void)mc_hw_cap_read_8ch(raw8, 1024);
                }
            } else {
                usleep(100000);
                continue;
            }
        }

        int got = mc_hw_cap_read_8ch(raw8, 1024);
        if (got <= 0) {
            usleep(10000);
            continue;
        }

        uint64_t now = mc_now_ms();

        if (mode == CAP_RADAR) {
            /* Hardware Acoustic Echo Gate:
             * - In Radar/Stealth: mute during playback + 350ms room decay.
             * - In Flappy ("飞起来"): mute during ANY speaker output + 190ms shell ring-down so
             *   fly_flap.wav / fly_score.wav / v_mode_fly.wav can NEVER self-trigger a bounce even at 80% max vol! */
            uint64_t guard_ms = g_cap_fly_mode ? 190u : 350u;
            uint64_t last_snd = mc_hw_last_sound_ms();
            uint64_t last_wav = mc_hw_last_play_end_ms();
            uint64_t ref_end = (last_snd > last_wav) ? last_snd : last_wav;
            if (mc_hw_is_playing() || (ref_end > 0 && now < ref_end + guard_ms)) {
                pthread_mutex_lock(&g_cap_mu);
                for (int s = 0; s < 8; s++) {
                    g_radar_shared.sector_heat[s] *= 0.85f;
                    g_radar_shared.ch_rms[s] = 0.0f;
                }
                g_radar_shared.confidence *= 0.80f;
                g_radar_shared.level_norm *= 0.55f;
                g_radar_shared.triggered = 0;
                g_radar_shared.stealth_state = 0;
                pthread_mutex_unlock(&g_cap_mu);
                continue;
            }

            McRadarFrame tmp;
            pthread_mutex_lock(&g_cap_mu);
            tmp = g_radar_shared;
            pthread_mutex_unlock(&g_cap_mu);

            mc_doa_process_i32(raw8, got, 48000, &g_mic_cfg, &tmp);

            pthread_mutex_lock(&g_cap_mu);
            g_radar_shared = tmp;
            pthread_mutex_unlock(&g_cap_mu);
        } else if (mode == CAP_HATCH_REC || mode == CAP_AI_PTT) {
            if (mc_hw_is_playing() || now < mute_until) {
                continue;
            }

            /* Downsample main Harman mics (ch6 & ch7) 48kHz -> 16kHz mono with 4x clean E1 gain boost! */
            int out_n = got / 3;
            double block_e = 0.0;
            for (int i = 0; i < out_n; i++) {
                int64_t acc = 0;
                for (int k = 0; k < 3; k++) {
                    int f = i * 3 + k;
                    int32_t l = raw8[f * 8 + 6] >> 14; /* 4x gain over >>16 for real E1 PDM levels */
                    int32_t r = raw8[f * 8 + 7] >> 14;
                    acc += (l + r) / 2;
                }
                int32_t v = (int32_t)(acc / 3);
                if (v > 32767) v = 32767;
                if (v < -32768) v = -32768;
                mono16[i] = (int16_t)v;
                block_e += (double)v * (double)v;
            }
            float rms = (float)sqrt(block_e / (double)(out_n + 1)) / 32768.0f;

            if (mode == CAP_AI_PTT) {
                (void)mc_ai_feed_pcm16k(mono16, (size_t)out_n);
                pthread_mutex_lock(&g_cap_mu);
                /* Patient room-floor VAD: freeze noise floor once user starts talking + 1.55s trailing pause
                 * so the AI voice buddy NEVER cuts you off mid-sentence! */
                float speech_thr = fmaxf(0.0055f, g_ai_noise_floor * 2.4f);
                float quiet_thr  = fmaxf(0.0030f, g_ai_noise_floor * 1.40f);
                if (rms > speech_thr) {
                    g_ai_heard_speech = true;
                    g_ai_last_voice_ms = now;
                } else if (g_ai_heard_speech && rms > quiet_thr) {
                    g_ai_last_voice_ms = now;
                } else if (!g_ai_heard_speech) {
                    g_ai_noise_floor = g_ai_noise_floor * 0.90f + rms * 0.10f;
                    if (g_ai_noise_floor < 0.0008f) g_ai_noise_floor = 0.0008f;
                    if (g_ai_noise_floor > 0.0040f) g_ai_noise_floor = 0.0040f;
                }
                if (g_ai_tap_mode_shared) {
                    uint64_t trail_ms = g_ai_quiz_mode_shared ? 700u : 1550u;
                    uint64_t min_ms   = g_ai_quiz_mode_shared ? 350u : 800u;
                    bool quiet_end = g_ai_heard_speech && (now >= g_ai_last_voice_ms + trail_ms) && (now >= g_ai_start_ms + min_ms);
                    bool max_end = g_ai_heard_speech && (now >= g_ai_start_ms + (g_ai_quiz_mode_shared ? 3600u : 15000u));
                    bool no_speech_sleep = !g_ai_heard_speech && (now >= g_ai_start_ms + (g_ai_quiz_mode_shared ? 3200u : 10000u));
                    if (quiet_end || max_end) {
                        g_ai_auto_stop_req = true;
                        g_cap_mode = CAP_IDLE;
                    } else if (no_speech_sleep) {
                        g_ai_silent_timeout_req = true;
                        g_cap_mode = CAP_IDLE;
                    }
                }
                pthread_mutex_unlock(&g_cap_mu);
            } else {
                uint8_t bar = (uint8_t)fminf(100.0f, fmaxf(6.0f, sqrtf(rms) * 185.0f));
                pthread_mutex_lock(&g_cap_mu);
                if (g_hatch_rec_open_ms == 0) g_hatch_rec_open_ms = now;

                bool loud = (rms > 0.018f);
                if (loud) {
                    if (!g_hatch_heard_shared) {
                        g_hatch_heard_shared = true;
                        g_hatch_first_sound_ms = now;
                    }
                    g_hatch_last_sound_ms = now;
                }

                /* Accumulate once sound begins (keep a short 0.15s rolling lead-in before onset!) */
                size_t max_sam = 16000 * 3; /* 3.0 seconds max */
                if (g_hatch_heard_shared) {
                    for (int i = 0; i < out_n && g_hatch_samples < max_sam; i++) {
                        g_hatch_buf[g_hatch_samples++] = mono16[i];
                    }
                    float prog = (float)g_hatch_samples / (float)max_sam;
                    if (prog > 1.0f) prog = 1.0f;
                    g_capture_prog_shared = prog;

                    /* Smart auto-stop: >= 1.1s after first sound AND 0.75s trailing silence, OR 3.0s full! */
                    bool done_quiet = (now >= g_hatch_first_sound_ms + 1100) && (now >= g_hatch_last_sound_ms + 750);
                    if (done_quiet || g_hatch_samples >= max_sam) {
                        g_hatch_done = true;
                        g_cap_mode = CAP_IDLE;
                    }
                } else {
                    /* Keep ~2400 samples (~150ms) rolling pre-trigger buffer so attack of first clap is captured! */
                    size_t lead = 2400;
                    if (g_hatch_samples + (size_t)out_n <= lead) {
                        memcpy(g_hatch_buf + g_hatch_samples, mono16, (size_t)out_n * sizeof(int16_t));
                        g_hatch_samples += (size_t)out_n;
                    } else if ((size_t)out_n < lead) {
                        size_t keep = lead - (size_t)out_n;
                        memmove(g_hatch_buf, g_hatch_buf + (g_hatch_samples - keep), keep * sizeof(int16_t));
                        memcpy(g_hatch_buf + keep, mono16, (size_t)out_n * sizeof(int16_t));
                        g_hatch_samples = lead;
                    }
                    g_capture_prog_shared = 0.08f;
                    /* Wait up to 4.0s for kid to make a sound */
                    if (now >= g_hatch_rec_open_ms + 4000) {
                        g_hatch_timeout_silent = true;
                        g_hatch_done = true;
                        g_cap_mode = CAP_IDLE;
                    }
                }

                memmove(&g_live_bars_shared[0], &g_live_bars_shared[1], MC_WAVE_BARS - 1);
                g_live_bars_shared[MC_WAVE_BARS - 1] = bar;
                pthread_mutex_unlock(&g_cap_mu);
            }
        }
    }
    if (open) mc_hw_cap_close();
    return NULL;
}

/* ---------- Headless Preview Generator (18 clean 320x320 UI screens for visual QA & showcase!) ---------- */
static int render_all_previews(const char *out_dir) {
    mkdir(out_dir, 0755);
    if (!mc_ui_load_ext_font("assets/font_cjk24.bin")) {
        (void)mc_ui_load_ext_font("/userdata/mc-e1/font_cjk24.bin");
    }
    uint32_t fb[MC_FB_W * MC_FB_H];
    McAppState app;
    mc_ui_init(&app, "/tmp/pocket-e1-preview-data");
    app.hw.battery_pct = 88;
    app.hw.wifi_connected = true;
    snprintf(app.hw.wifi_ip, sizeof(app.hw.wifi_ip), "192.168.1.42");
    snprintf(app.hw.wifi_ssid, sizeof(app.hw.wifi_ssid), "Home_WiFi");
    app.hw.volume_pct = 50;
    app.col.stats.woodfish_today = 88;
    app.col.stats.woodfish_total = 1288;
    app.col.stats.fly_best = 12;
    app.col.stats.learn_stars = 16;
    app.col.stats.learn_streak = 2;
    app.col.stats.bonus_eggs = 3;
    app.col.stats.fly_skin = 1; /* Rocket Chick unlocked! */

    /* Unlock all 36 original creatures with 3 golden shinies for rich preview screens */
    app.col.count = 0;
    for (int m = 0; m < MC_MOB_COUNT; m++) {
        McHatchResult hr;
        memset(&hr, 0, sizeof(hr));
        hr.mob_index = m;
        hr.variant = (m == 0 || m == 34 || m == 1) ? MC_VAR_SHINY : ((m % 5 == 0) ? MC_VAR_ENCHANTED : MC_VAR_NORMAL);
        hr.power = 72 + (m % 5) * 6;
        snprintf(hr.zh_clue, sizeof(hr.zh_clue), "声纹捕蛋");
        mc_storage_add(&app.col, &hr, "", "", NULL);
    }

    char path[320];
    /* 00. Home Page 0: Virtual Pet Room (Sunny Chick Teen) */
    mc_pet_start_new(&app.pet, MC_PET_CHICK, 1765000000LL, 1000, NULL);
    app.pet.stage = MC_PET_STAGE_TEEN;
    app.pet.days_alive = 4;
    app.pet.hunger = 84;
    app.pet.mood = 92;
    app.pet.clean = 88;
    app.pet.treats = 5;
    app.pet.growth_xp = 175;
    app.pet.status = MC_PET_STAT_HAPPY;
    app.screen = MC_SCR_HOME; app.home_page = 0; app.pet_picker_open = false;
    mc_ui_render(&app, fb, 1000);
    snprintf(path, sizeof(path), "%s/00_pet_room.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 01. Virtual Pet 6-Species Picker Overlay */
    app.pet_picker_open = true;
    mc_ui_render(&app, fb, 1010);
    snprintf(path, sizeof(path), "%s/01_pet_picker.ppm", out_dir);
    mc_ui_save_ppm(fb, path);
    app.pet_picker_open = false;

    /* 02. Home Page 1 (Sound Hatch / Creature Dex / AI Buddy / Voice Flyer) */
    app.screen = MC_SCR_HOME; app.home_page = 1; app.home_sel = 2;
    mc_ui_render(&app, fb, 1020);
    snprintf(path, sizeof(path), "%s/02_home_p1.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 03. Home Page 2 (Phonics / Math / Hanzi / Synth & Rhythm) */
    app.home_page = 2; app.home_sel = 4;
    mc_ui_render(&app, fb, 1050);
    snprintf(path, sizeof(path), "%s/03_home_p2.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 04. Home Page 3 (Woodfish / Island Camping / Radio & Music / Stories) */
    app.home_page = 3; app.home_sel = 9;
    mc_ui_render(&app, fb, 1100);
    snprintf(path, sizeof(path), "%s/04_home_p3.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 05. Sound Hatch with 3-World Egg Selector (Starlight Egg!) */
    app.screen = MC_SCR_HATCH; app.hatch_phase = MC_HATCH_IDLE; app.hatch_world = 3;
    mc_ui_render(&app, fb, 1150);
    snprintf(path, sizeof(path), "%s/05_hatch_egg.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 06. World-Tabbed Dex: Forest Valley */
    app.screen = MC_SCR_DEX; app.dex_world = 1; app.dex_page = 0; app.dex_sel = 0;
    mc_ui_render(&app, fb, 1200);
    snprintf(path, sizeof(path), "%s/06_dex_forest.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 07. World-Tabbed Dex: Deep Bay */
    app.dex_world = 2; app.dex_page = 1; app.dex_sel = 5;
    mc_ui_render(&app, fb, 1250);
    snprintf(path, sizeof(path), "%s/07_dex_ocean.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 08. World-Tabbed Dex: Starlight Realm */
    app.dex_world = 3; app.dex_page = 0; app.dex_sel = 0;
    mc_ui_render(&app, fb, 1300);
    snprintf(path, sizeof(path), "%s/08_dex_starlight.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 09. AI Buddy HD Circular Robot Avatar (Listening!) */
    app.screen = MC_SCR_AI; app.ai.state = MC_AI_LISTENING; app.ai_auto_chat = true;
    mc_ui_render(&app, fb, 1350);
    snprintf(path, sizeof(path), "%s/09_ai_buddy.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 10. Voice-Controlled Flappy Rocket Chick */
    app.screen = MC_SCR_FLY; app.fly_phase = MC_FLY_PLAYING; app.fly_mode = 1;
    app.fly_y = 136.0f; app.fly_score = 7; app.fly_mic_level = 0.62f;
    app.fly_pipes[0].x = 186.0f; app.fly_pipes[0].gap_y = 152.0f;
    app.fly_pipes[1].x = 364.0f; app.fly_pipes[1].gap_y = 138.0f;
    mc_ui_render(&app, fb, 1400);
    snprintf(path, sizeof(path), "%s/10_voice_flyer.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 11. 2D Cozy Island Camping Survival World */
    app.screen = MC_SCR_ISLAND;
    mc_island_new_game(&app.island, MC_ISL_MODE_SURVIVAL, 20261206u, 1450);
    app.island.view = MC_ISL_VIEW_PLAY;
    mc_ui_render(&app, fb, 1500);
    snprintf(path, sizeof(path), "%s/11_island_camping.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 12. Note Block: Rhythm-Drop Falling Tiles Game */
    app.screen = MC_SCR_NOTE; app.note_mode = 1; app.note_inst = 0; app.note_song = 4;
    app.rhy_score = 120; app.rhy_combo = 8; app.rhy_done = false;
    memset(app.rhy_notes, 0, sizeof(app.rhy_notes));
    app.rhy_notes[0] = (McRhyNote){ .active = true, .lane = 0, .note_key = 0, .y = 224.0f };
    app.rhy_notes[1] = (McRhyNote){ .active = true, .lane = 1, .note_key = 3, .y = 166.0f };
    app.rhy_notes[2] = (McRhyNote){ .active = true, .lane = 2, .note_key = 4, .y = 112.0f };
    app.rhy_lane_flash_ms[0] = 1650;
    mc_ui_render(&app, fb, 1550);
    snprintf(path, sizeof(path), "%s/12_note_rhythm.ppm", out_dir);
    mc_ui_save_ppm(fb, path);
    app.note_mode = 0;

    /* 13. English Phonics Blending */
    app.screen = MC_SCR_ENGLISH; app.col.stats.eng_stage = 0; app.learn.q_idx = 4;
    mc_learn_next_question(&app, 1600);
    app.learn.voice_listening = true;
    mc_ui_render(&app, fb, 1650);
    snprintf(path, sizeof(path), "%s/13_learn_phonics.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 14. Visual Math (<=20 Make-10 Helper) */
    app.screen = MC_SCR_MATH; app.learn.sub_mode = 1; app.learn.q_idx = 1;
    mc_learn_next_question(&app, 1700);
    mc_ui_render(&app, fb, 1750);
    snprintf(path, sizeof(path), "%s/14_learn_math.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 15. Local Music Player + Equalizer */
    app.screen = MC_SCR_RADIO; app.radio_tab = 1;
    app.music.ready = true;
    app.music.playlist_count = 4;
    app.music.playlist_idx = 0;
    app.music.playlists[0] = (McMusicPlaylist){ .id = 1, .name = "全部音乐", .track_count = 30 };
    app.music.playlists[1] = (McMusicPlaylist){ .id = 2, .name = "清晨轻音乐", .track_count = 24 };
    app.music.playlists[2] = (McMusicPlaylist){ .id = 3, .name = "古典钢琴精选", .track_count = 36 };
    app.music.playlists[3] = (McMusicPlaylist){ .id = 4, .name = "户外露营民谣", .track_count = 18 };
    app.music.track_count = 2;
    app.music.track_idx = 0;
    app.music.tracks[0] = (McMusicTrack){ .id = 1001, .title = "森林晨曲", .artist = "自然白噪音", .duration_sec = 248 };
    app.music.tracks[1] = (McMusicTrack){ .id = 1002, .title = "海浪钢琴诗", .artist = "轻音乐工坊", .duration_sec = 215 };
    app.music.playing_id = 1001;
    snprintf(app.music.playing_title, sizeof(app.music.playing_title), "森林晨曲");
    snprintf(app.music.playing_artist, sizeof(app.music.playing_artist), "自然白噪音");
    app.music.playing_dur_sec = 248;
    app.music.play_mode = 1;
    app.media_playing = true; app.media_paused = false; app.media_pos_sec = 94;
    app.music_view = 2;
    mc_ui_render(&app, fb, 1800);
    snprintf(path, sizeof(path), "%s/15_music_player.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 16. Story Mode: Original Science Detective Mini-Case */
    app.screen = MC_SCR_STORY; app.story_tab = 0; app.det_case_idx = 0; app.det_solved = false; app.det_pick = -1;
    mc_ui_render(&app, fb, 1850);
    snprintf(path, sizeof(path), "%s/16_story_detective.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    /* 17. Settings & Bluetooth Speaker Manager */
    app.screen = MC_SCR_BT;
    app.bt_enabled = true;
    app.bt_connected = true;
    snprintf(app.bt_connected_name, sizeof(app.bt_connected_name), "客厅蓝牙音箱");
    app.bt_dev_count = 3;
    snprintf(app.bt_devs[0].name, sizeof(app.bt_devs[0].name), "客厅蓝牙音箱");
    app.bt_devs[0].paired = true; app.bt_devs[0].connected = true;
    snprintf(app.bt_devs[1].name, sizeof(app.bt_devs[1].name), "车载蓝牙音频");
    app.bt_devs[1].paired = true; app.bt_devs[1].connected = false;
    snprintf(app.bt_devs[2].name, sizeof(app.bt_devs[2].name), "便携小音箱");
    app.bt_devs[2].paired = false; app.bt_devs[2].connected = false;
    mc_ui_render(&app, fb, 1900);
    snprintf(path, sizeof(path), "%s/17_bt_audio.ppm", out_dir);
    mc_ui_save_ppm(fb, path);

    mc_stories_free(&app.stories);
    printf("Rendered 18 full 320x320 UI previews into %s\n", out_dir);
    return 0;
}

static void start_vad_capture(McAppState *app, uint64_t now, int mimic_mob) {
    mc_hw_play_stop();
    if (app->hw.vibr_enabled) mc_hw_vibrate_ms(60);
    pthread_mutex_lock(&g_cap_mu);
    g_mimic_target_mob = mimic_mob;
    g_hatch_samples = 0;
    g_hatch_done = false;
    g_hatch_heard_shared = false;
    g_hatch_timeout_silent = false;
    g_hatch_rec_open_ms = 0;
    g_hatch_first_sound_ms = 0;
    g_hatch_last_sound_ms = 0;
    g_capture_prog_shared = 0.08f;
    memset(g_live_bars_shared, 8, sizeof(g_live_bars_shared));
    g_cap_mute_until_ms = now + 220;
    g_cap_mode = CAP_HATCH_REC;
    pthread_mutex_unlock(&g_cap_mu);
}

static void start_ai_listening_now(McAppState *app, uint64_t now, bool quiz_mode) {
    mc_hw_play_stop();
    mc_ai_set_quiz_mode(quiz_mode);
    if (app->hw.wifi_connected && mc_ai_start_listen() == 0) {
        if (!quiz_mode && app->hw.vibr_enabled) mc_hw_vibrate_ms(35);
        app->ai_tap_listening = true;
        app->ai_listen_start_ms = now;
        pthread_mutex_lock(&g_cap_mu);
        g_cap_mute_until_ms = now + 160;
        g_ai_tap_mode_shared = true;
        g_ai_quiz_mode_shared = quiz_mode;
        g_ai_heard_speech = false;
        g_ai_auto_stop_req = false;
        g_ai_silent_timeout_req = false;
        g_ai_noise_floor = 0.0020f;
        g_ai_start_ms = now;
        g_ai_last_voice_ms = now;
        g_cap_mode = CAP_AI_PTT;
        pthread_mutex_unlock(&g_cap_mu);
    }
}

static void execute_actions(const McPaths *paths, McAppState *app, const McUiAction *acts, int na, uint64_t now) {
    for (int a = 0; a < na; a++) {
        switch (acts[a].type) {
            case MC_ACT_STOP_AUDIO:
                mc_hw_play_stop();
                break;
            case MC_ACT_PLAY_SFX:
                if (app->col.stats.key_sound || !is_key_click_sfx(acts[a].arg_str)) {
                    play_sfx(paths, acts[a].arg_str);
                }
                break;
            case MC_ACT_PLAY_VOICE:
                play_voice(paths, acts[a].arg_str);
                break;
            case MC_ACT_PLAY_SFX_AND_VOICE:
                if (!app->col.stats.key_sound && is_key_click_sfx(acts[a].arg_str)) {
                    play_voice(paths, acts[a].arg_str2);
                } else {
                    play_sfx_and_voice(paths, acts[a].arg_str, acts[a].arg_str2);
                }
                break;
            case MC_ACT_PLAY_WAV:
                mc_hw_play_wav(acts[a].arg_str);
                break;
            case MC_ACT_PLAY_VOICE_AND_WAV:
                play_voice_and_wav(paths, acts[a].arg_str, acts[a].arg_str2);
                break;
            case MC_ACT_SYNTH_NOTE:
                mc_hw_synth_note(acts[a].arg_int, strtof(acts[a].arg_str, NULL), 0.78f);
                break;
            case MC_ACT_MEDIA_PLAY:
                mc_hw_play_stop();
                (void)mc_hw_media_play(acts[a].arg_str, acts[a].arg_int);
                break;
            case MC_ACT_MEDIA_TOGGLE_PAUSE:
                mc_hw_media_set_paused(!mc_hw_media_is_paused());
                break;
            case MC_ACT_MEDIA_STOP:
                mc_hw_media_stop();
                break;
            case MC_ACT_MUSIC_SELECT_PL:
                mc_music_select_playlist(acts[a].arg_int);
                break;
            case MC_ACT_MUSIC_PLAY:
                mc_music_play_track(acts[a].arg_int);
                break;
            case MC_ACT_MUSIC_STEP:
                mc_music_play_next(acts[a].arg_int);
                break;
            case MC_ACT_MUSIC_PLAY_MODE:
                mc_music_cycle_play_mode();
                break;
            case MC_ACT_MUSIC_SEEK:
                mc_music_seek(acts[a].arg_int);
                break;
            case MC_ACT_MUSIC_RESCAN:
                mc_music_rescan();
                break;
            case MC_ACT_STORY_RESCAN: {
                mc_stories_scan(&app->stories, paths->stories_dir, paths->stories_fb_dir);
                int idx = mc_stories_find_path(&app->stories, app->col.stats.story_last_path);
                app->story_idx = (idx >= 0) ? idx : 0;
                app->story_alb_idx = mc_stories_find_album_for_idx(&app->stories, app->story_idx);
                break;
            }
            case MC_ACT_START_CAPTURE:
                start_vad_capture(app, now, -1);
                break;
            case MC_ACT_START_MIMIC:
                start_vad_capture(app, now, acts[a].arg_int);
                break;
            case MC_ACT_STOP_CAPTURE:
                pthread_mutex_lock(&g_cap_mu);
                if (g_cap_mode == CAP_HATCH_REC && g_hatch_heard_shared) {
                    g_hatch_done = true;
                    g_cap_mode = CAP_IDLE;
                }
                pthread_mutex_unlock(&g_cap_mu);
                break;
            case MC_ACT_AI_CONNECT:
                if (app->hw.wifi_connected) mc_ai_connect_async();
                break;
            case MC_ACT_AI_START:
                start_ai_listening_now(app, now, acts[a].arg_int != 0);
                break;
            case MC_ACT_AI_STOP:
                pthread_mutex_lock(&g_cap_mu);
                g_cap_mode = CAP_IDLE;
                g_ai_tap_mode_shared = false;
                g_ai_auto_stop_req = false;
                g_ai_silent_timeout_req = false;
                pthread_mutex_unlock(&g_cap_mu);
                (void)mc_ai_stop_listen();
                break;
            case MC_ACT_AI_ABORT:
                pthread_mutex_lock(&g_cap_mu);
                g_cap_mode = CAP_IDLE;
                g_ai_tap_mode_shared = false;
                g_ai_quiz_mode_shared = false;
                g_ai_auto_stop_req = false;
                g_ai_silent_timeout_req = false;
                pthread_mutex_unlock(&g_cap_mu);
                mc_ai_set_quiz_mode(false);
                (void)mc_ai_abort();
                break;
            case MC_ACT_AI_DISCONNECT:
                pthread_mutex_lock(&g_cap_mu);
                g_cap_mode = CAP_IDLE;
                g_ai_tap_mode_shared = false;
                pthread_mutex_unlock(&g_cap_mu);
                mc_ai_disconnect();
                break;
            case MC_ACT_SET_VOLUME: {
                int v = acts[a].arg_int;
                if (v > 80) v = 80;
                if (v < 0) v = 0;
                mc_hw_set_volume(v, &app->hw);
                break;
            }
            case MC_ACT_WIFI_REFRESH:
                mc_hw_refresh_status(&app->hw);
                app->wifi_net_count = mc_hw_wifi_list_saved(app->wifi_nets, MC_MAX_WIFI_NETS,
                                                            app->hw.wifi_ssid, sizeof(app->hw.wifi_ssid));
                break;
            case MC_ACT_WIFI_SELECT:
                (void)mc_hw_wifi_select(acts[a].arg_int);
                mc_hw_refresh_status(&app->hw);
                app->wifi_net_count = mc_hw_wifi_list_saved(app->wifi_nets, MC_MAX_WIFI_NETS,
                                                            app->hw.wifi_ssid, sizeof(app->hw.wifi_ssid));
                break;
            case MC_ACT_WIFI_TOGGLE: {
                bool on = (acts[a].arg_int != 0);
                (void)mc_hw_wifi_set_enabled(on);
                mc_hw_refresh_status(&app->hw);
                if (!on) {
                    app->hw.wifi_connected = false;
                    app->hw.wifi_ip[0] = '\0';
                    app->hw.wifi_ssid[0] = '\0';
                    mc_ai_disconnect();
                }
                app->wifi_net_count = mc_hw_wifi_list_saved(app->wifi_nets, MC_MAX_WIFI_NETS,
                                                            app->hw.wifi_ssid, sizeof(app->hw.wifi_ssid));
                break;
            }
            case MC_ACT_WIFI_SCAN:
                mc_hw_wifi_start_scan();
                break;
            case MC_ACT_WIFI_CONNECT_NEW:
                mc_hw_wifi_connect_new(acts[a].arg_str, acts[a].arg_str2);
                break;
            case MC_ACT_WIFI_FACTORY_ONCE: {
                FILE *ff = fopen("/userdata/mc-e1/.boot_factory_once", "w");
                if (ff) { fputs("1\n", ff); fclose(ff); }
                sync();
                g_quit = true;
                break;
            }
            case MC_ACT_BT_TOGGLE: {
                bool on = (acts[a].arg_int != 0);
                mc_bt_set_enabled(on);
                if (on) {
                    mc_bt_start_scan();
                    play_voice(paths, "v_bt_on.wav");
                }
                break;
            }
            case MC_ACT_BT_SCAN:
                mc_bt_start_scan();
                break;
            case MC_ACT_BT_CONNECT:
                if (acts[a].arg_str[0]) mc_bt_connect(acts[a].arg_str);
                break;
            case MC_ACT_BT_DISCONNECT:
                mc_bt_disconnect();
                break;
            case MC_ACT_BT_FORGET:
                if (acts[a].arg_str[0]) mc_bt_forget(acts[a].arg_str);
                break;
            case MC_ACT_CLOUD_BACKUP:
                (void)mc_cloud_request_backup(&g_cloud, acts[a].arg_int != 0);
                break;
            case MC_ACT_CLOUD_RESTORE:
                (void)mc_cloud_request_restore(&g_cloud);
                break;
            case MC_ACT_RESTORE_FACTORY:
                unlink("/userdata/system/SogouE1");
                g_quit = true;
                break;
            case MC_ACT_POWEROFF:
                mc_hw_poweroff_device();
                g_quit = true;
                break;
            default:
                break;
        }
    }
}

/* ---------- Main Device Loop ---------- */
int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--render-previews") == 0 && i + 1 < argc) {
            return render_all_previews(argv[i + 1]);
        }
    }

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    McPaths paths;
    paths_default(&paths);
    mc_mic_config_load(&g_mic_cfg, paths.mic_conf);

    mc_hw_init(false);
    McAppState app;
    mc_ui_init(&app, paths.data_dir);
    mc_hw_set_screen(true, mc_brightness_value(app.col.stats.brightness_level));
    mc_hw_refresh_status(&app.hw);
    mc_hw_set_volume(app.hw.volume_pct, &app.hw);
    if (!mc_ui_load_ext_font(paths.ext_font)) {
        (void)mc_ui_load_ext_font("assets/font_cjk24.bin");
    }

    McAiConfig ai_cfg;
    mc_ai_load_config(&ai_cfg, paths.ai_conf);
    mc_ai_init(&ai_cfg);
    (void)mc_radio_load_conf(paths.radio_conf, &app.radio);
    mc_music_init(paths.music_dir, paths.music_fb_dir);
    mc_hw_set_bt_audio_cb(bt_get_pcm_adapter, mc_bt_notify_pcm_error);
    (void)mc_bt_init(paths.bt_conf);
    (void)mc_cloud_init(&g_cloud, paths.sync_conf, paths.data_dir);
    mc_stories_scan(&app.stories, paths.stories_dir, paths.stories_fb_dir);
    {
        int sidx = mc_stories_find_path(&app.stories, app.col.stats.story_last_path);
        if (sidx >= 0) app.story_idx = sidx;
    }
    /* Pre-connect AI Voice in background at boot so opening AI Buddy has ZERO UI lag! */
    if (app.hw.wifi_connected) mc_ai_connect_async();

    pthread_t cap_th;
    bool cap_th_ok = (pthread_create(&cap_th, NULL, cap_thread_fn, NULL) == 0);

    uint32_t fb[MC_FB_W * MC_FB_H];
    uint64_t last_status_ms = 0;
    uint64_t last_loop_ms = mc_now_ms();
    uint64_t last_stealth_warn_ms = 0;
    uint32_t seen_cloud_backup_seq = 0;
    uint32_t seen_cloud_restore_seq = 0;
    bool prev_bt_connected = false;
    bool boot_cloud_kicked = false;

    play_sfx_and_voice(&paths, "sonar.wav", "v_welcome.wav");

    while (!g_quit) {
        uint64_t now = mc_now_ms();
        uint32_t dt_ms = (now >= last_loop_ms && now - last_loop_ms < 500) ? (uint32_t)(now - last_loop_ms) : 35u;
        last_loop_ms = now;

        mc_hw_tick(now);

        if (now >= last_status_ms + 3000) {
            mc_hw_refresh_status(&app.hw);
            if (app.hw.wifi_connected && !mc_ai_is_connected()) {
                mc_ai_connect_async();
            }
            last_status_ms = now;
        }

        mc_ai_get_status(&app.ai);
        mc_music_get_status(&app.music);
        {
            McBtStatus bts;
            mc_bt_get_status(&bts);
            app.bt_enabled = bts.enabled;
            app.bt_scanning = bts.scanning;
            app.bt_busy = bts.busy;
            app.bt_connected = bts.connected;
            snprintf(app.bt_connected_mac, sizeof(app.bt_connected_mac), "%.23s", bts.connected_mac);
            snprintf(app.bt_connected_name, sizeof(app.bt_connected_name), "%.63s", bts.connected_name);
            snprintf(app.bt_status_msg, sizeof(app.bt_status_msg), "%.63s", bts.status_msg);
            app.bt_dev_count = (bts.device_count > 16) ? 16 : bts.device_count;
            for (int bi = 0; bi < app.bt_dev_count; bi++) {
                snprintf(app.bt_devs[bi].mac, sizeof(app.bt_devs[bi].mac), "%.23s", bts.devices[bi].mac);
                snprintf(app.bt_devs[bi].name, sizeof(app.bt_devs[bi].name), "%.47s", bts.devices[bi].name);
                app.bt_devs[bi].paired = bts.devices[bi].paired;
                app.bt_devs[bi].connected = bts.devices[bi].connected;
            }
            if (!prev_bt_connected && bts.connected) {
                play_sfx_and_voice(&paths, "learn_ok.wav", "v_bt_connected.wav");
            }
            prev_bt_connected = bts.connected;

            McCloudStatus cls;
            mc_cloud_get_status(&g_cloud, &cls);
            app.cloud_configured = cls.configured;
            app.cloud_busy = cls.busy;
            snprintf(app.cloud_status_msg, sizeof(app.cloud_status_msg), "%.47s", cls.status_msg);
            if (cls.backup_seq != seen_cloud_backup_seq) {
                seen_cloud_backup_seq = cls.backup_seq;
                if (app.screen == MC_SCR_SETTINGS) {
                    play_sfx_and_voice(&paths, "learn_ok.wav", "v_cloud_ok.wav");
                }
            }
            if (cls.restored_seq != seen_cloud_restore_seq) {
                seen_cloud_restore_seq = cls.restored_seq;
                mc_storage_load(&app.col);
                mc_pet_load(&app.pet);
                mc_island_load(&app.island);
                app.hw.volume_pct = app.col.stats.volume_pct;
                if (app.hw.volume_pct > 80) app.hw.volume_pct = 80;
                mc_hw_set_volume(app.hw.volume_pct, &app.hw);
                mc_hw_set_screen(app.hw.screen_on, mc_brightness_value(app.col.stats.brightness_level));
                play_sfx_and_voice(&paths, "fireworks.wav", "v_cloud_restored.wav");
            }
            if (app.hw.wifi_connected && cls.configured && !cls.busy && (int64_t)time(NULL) > MC_CLOUD_MIN_VALID_EPOCH) {
                if (!boot_cloud_kicked || app.cloud_dirty) {
                    boot_cloud_kicked = true;
                    if (mc_cloud_request_backup(&g_cloud, false)) {
                        app.cloud_dirty = false;
                    }
                }
            }
        }
        {
            McWifiOpState prev_wop = app.wifi_op_state;
            app.wifi_op_state = mc_hw_wifi_get_op(app.wifi_op_msg, sizeof(app.wifi_op_msg),
                                                  app.wifi_scans, MC_MAX_WIFI_SCAN, &app.wifi_scan_count);
            if (prev_wop != MC_WOP_OK && app.wifi_op_state == MC_WOP_OK) {
                mc_hw_refresh_status(&app.hw);
                app.wifi_net_count = mc_hw_wifi_list_saved(app.wifi_nets, MC_MAX_WIFI_NETS,
                                                           app.hw.wifi_ssid, sizeof(app.hw.wifi_ssid));
                if (app.screen == MC_SCR_WIFI && app.wifi_view != 0) app.wifi_view = 0;
                play_sfx(&paths, "learn_ok.wav");
                if (app.hw.vibr_enabled) mc_hw_vibrate_ms(80);
            } else if (prev_wop != MC_WOP_FAIL && app.wifi_op_state == MC_WOP_FAIL) {
                play_sfx(&paths, "learn_wrong.wav");
                if (app.hw.vibr_enabled) mc_hw_vibrate_ms(100);
            }
        }
        app.media_playing = mc_hw_media_is_active();
        app.media_paused = mc_hw_media_is_paused();
        app.media_buffering = mc_hw_media_is_buffering();
        app.media_error = mc_hw_media_has_error();
        app.media_pos_sec = mc_hw_media_pos_sec();

        /* Auto-save local story position + history every 10s + auto-advance next story/song on end! */
        if (app.screen == MC_SCR_STORY && app.story_tab == 1 && app.stories.count > 0 && app.stories.items) {
            if (app.media_playing && !app.media_paused && now >= app.story_last_save_ms + 10000) {
                int si = app.story_idx % app.stories.count;
                const McStoryTrack *tr = &app.stories.items[si];
                mc_storage_record_story_hist(&app.col, tr->path, tr->album, tr->title, app.media_pos_sec, tr->duration_sec);
                app.story_last_save_ms = now;
            }
            if (mc_hw_media_ended()) {
                app.story_idx = (app.story_idx + 1) % app.stories.count;
                app.story_alb_idx = mc_stories_find_album_for_idx(&app.stories, app.story_idx);
                const McStoryTrack *tr = &app.stories.items[app.story_idx];
                mc_storage_record_story_hist(&app.col, tr->path, tr->album, tr->title, 0, tr->duration_sec);
                (void)mc_hw_media_play(tr->path, 0);
            }
        } else if (app.screen == MC_SCR_RADIO && app.radio_tab == 1 &&
                   app.music.ready && app.music.track_count > 0 && mc_hw_media_ended()) {
            mc_music_play_next(0);
        }

        /* Handle AI Voice VAD auto-stop & silence sleep */
        bool ai_auto_stop = false;
        bool ai_silent_sleep = false;
        g_cap_fly_mode = (app.screen == MC_SCR_FLY);
        pthread_mutex_lock(&g_cap_mu);
        if (g_ai_auto_stop_req) { g_ai_auto_stop_req = false; ai_auto_stop = true; }
        if (g_ai_silent_timeout_req) { g_ai_silent_timeout_req = false; ai_silent_sleep = true; }

        bool on_learn = (app.screen == MC_SCR_ENGLISH || app.screen == MC_SCR_MATH || app.screen == MC_SCR_HANZI);
        if (app.screen == MC_SCR_RADAR || app.screen == MC_SCR_FLY) {
            if (g_cap_mode != CAP_RADAR) g_cap_mode = CAP_RADAR;
            app.radar = g_radar_shared;
        } else if ((app.screen == MC_SCR_HATCH && app.hatch_phase == MC_HATCH_RECORDING) ||
                   (app.screen == MC_SCR_DEX_DETAIL && app.mimic_recording)) {
            memcpy(app.live_bars, g_live_bars_shared, sizeof(app.live_bars));
            app.capture_progress = g_capture_prog_shared;
            app.hatch_heard_sound = g_hatch_heard_shared;
            if (g_hatch_done) {
                g_hatch_done = false;
                bool silent = g_hatch_timeout_silent;
                size_t nsam = g_hatch_samples;
                int mimic_mob = g_mimic_target_mob;
                pthread_mutex_unlock(&g_cap_mu);

                if (mimic_mob >= 0) {
                    app.mimic_recording = false;
                    if (silent || nsam < 4000) {
                        play_voice(&paths, "v_too_quiet.wav");
                    } else {
                        char raw_wav[320], cry_wav[320];
                        snprintf(raw_wav, sizeof(raw_wav), "%s/captures/mimic_raw_%02d.wav", paths.data_dir, mimic_mob);
                        snprintf(cry_wav, sizeof(cry_wav), "%s/captures/mimic_cry_%02d.wav", paths.data_dir, mimic_mob);
                        mc_write_wav_mono16(raw_wav, g_hatch_buf, nsam, 16000);
                        mc_make_mob_cry_wav(g_hatch_buf, nsam, 16000, mimic_mob, MC_VAR_NORMAL, cry_wav);
                        mc_storage_update_mob_cry(&app.col, mimic_mob, raw_wav, cry_wav);
                        app.mob_bounce_until_ms = now + 400;
                        if (app.hw.vibr_enabled) mc_hw_vibrate_ms(80);
                        mc_hw_play_wav(cry_wav);
                    }
                    pthread_mutex_lock(&g_cap_mu);
                } else if (silent || nsam < 4000) {
                    app.hatch_phase = MC_HATCH_IDLE;
                    play_voice(&paths, "v_too_quiet.wav");
                    pthread_mutex_lock(&g_cap_mu);
                } else {
                    mc_extract_features(g_hatch_buf, nsam, 16000, &app.last_feat);
                    int next_id = mc_storage_next_capture_id(&app.col);
                    char raw_wav[320], cry_wav[320];
                    snprintf(raw_wav, sizeof(raw_wav), "%s/captures/raw_%04d.wav", paths.data_dir, next_id);
                    snprintf(cry_wav, sizeof(cry_wav), "%s/captures/cry_%04d.wav", paths.data_dir, next_id);
                    mc_write_wav_mono16(raw_wav, g_hatch_buf, nsam, 16000);

                    char tag_names[5][64];
                    float tag_probs[5];
                    int ntags = mc_hw_run_audio_tagger(paths.tagger_bin, paths.model_path, paths.labels_path,
                                                       raw_wav, tag_names, tag_probs);
                    McTagEvent tags[5];
                    for (int t = 0; t < ntags; t++) {
                        snprintf(tags[t].label, sizeof(tags[t].label), "%.63s", tag_names[t]);
                        tags[t].prob = tag_probs[t];
                    }
                    int hw = app.hatch_world;
                    if (hw < 0 || hw > 3) hw = 0;
                    int target_w = (hw >= 1 && hw <= 3) ? (hw - 1) : -1;

                    mc_classify_mob_world(tags, ntags, &app.last_feat, app.col.count, app.col.has_dragon, hw, &app.last_hatch);
                    mc_storage_apply_daily_and_shiny_world(&app.col, &app.last_hatch, (uint32_t)now, hw);

                    /* Balanced long-term freshness boost (18%): ordinary hatches stay exploratory while study gold eggs drive fast discovery! */
                    if (app.col.unlocked_count[app.last_hatch.mob_index] > 0 && (((uint32_t)now ^ (uint32_t)(next_id * 37)) % 100u) < 18u) {
                        int locked_w[MC_MOB_COUNT], nlw = 0;
                        int locked_all[MC_MOB_COUNT], nla = 0;
                        for (int m = 0; m < MC_MOB_COUNT; m++) {
                            if (app.col.unlocked_count[m] == 0) {
                                locked_all[nla++] = m;
                                if (target_w >= 0 && MC_MOBS[m].world == target_w) locked_w[nlw++] = m;
                            }
                        }
                        if (nlw > 0) app.last_hatch.mob_index = locked_w[(uint32_t)(now / 7u) % (uint32_t)nlw];
                        else if (nla > 0) app.last_hatch.mob_index = locked_all[(uint32_t)(now / 7u) % (uint32_t)nla];
                    }
                    /* Bonus Mystery Gold Egg earned from Play-to-Learn: 100% NEW creature (favoring chosen world) + 25% Shiny!
                     * Once all 36 creatures are unlocked, Gold Egg gives 50% guaranteed missing Shiny Gold Star hunt! */
                    if (mc_storage_consume_bonus_egg(&app.col)) {
                        int locked_w[MC_MOB_COUNT], nlw = 0;
                        int locked_all[MC_MOB_COUNT], nla = 0;
                        int no_shiny_w[MC_MOB_COUNT], nsw = 0;
                        int no_shiny_all[MC_MOB_COUNT], nsa = 0;
                        for (int m = 0; m < MC_MOB_COUNT; m++) {
                            if (app.col.unlocked_count[m] == 0) {
                                locked_all[nla++] = m;
                                if (target_w >= 0 && MC_MOBS[m].world == target_w) locked_w[nlw++] = m;
                            }
                            if (!app.col.has_shiny[m]) {
                                no_shiny_all[nsa++] = m;
                                if (target_w >= 0 && MC_MOBS[m].world == target_w) no_shiny_w[nsw++] = m;
                            }
                        }
                        if (nlw > 0 || nla > 0) {
                            if (app.col.unlocked_count[app.last_hatch.mob_index] > 0) {
                                if (nlw > 0) app.last_hatch.mob_index = locked_w[(uint32_t)now % (uint32_t)nlw];
                                else app.last_hatch.mob_index = locked_all[(uint32_t)now % (uint32_t)nla];
                            }
                            if (((uint32_t)now % 4u) == 0u) {
                                app.last_hatch.variant = MC_VAR_SHINY;
                                if (app.last_hatch.power < 95) app.last_hatch.power = 99;
                            }
                        } else if ((nsw > 0 || nsa > 0) && (((uint32_t)now % 2u) == 0u)) {
                            app.last_hatch.mob_index = (nsw > 0) ? no_shiny_w[(uint32_t)now % (uint32_t)nsw]
                                                                 : no_shiny_all[(uint32_t)now % (uint32_t)nsa];
                            app.last_hatch.variant = MC_VAR_SHINY;
                            app.last_hatch.power = 99;
                        }
                    }

                    int prev_unique = app.col.unique_unlocked;
                    int hatched_w = (app.last_hatch.mob_index >= 0 && app.last_hatch.mob_index < MC_MOB_COUNT)
                                    ? MC_MOBS[app.last_hatch.mob_index].world : 0;
                    int prev_w_unl = (hatched_w >= 0 && hatched_w < MC_WORLD_COUNT) ? app.col.world_unlocked[hatched_w] : 0;

                    mc_make_mob_cry_wav(g_hatch_buf, nsam, 16000, app.last_hatch.mob_index, app.last_hatch.variant, cry_wav);
                    mc_storage_add(&app.col, &app.last_hatch, raw_wav, cry_wav, &app.last_entry);
                    app.cloud_dirty = true;

                    app.just_completed_world = -1;
                    if (prev_unique < MC_MOB_COUNT && app.col.unique_unlocked >= MC_MOB_COUNT) {
                        app.just_completed_world = 3; /* All 36 collected! */
                    } else if (hatched_w >= 0 && hatched_w < MC_WORLD_COUNT &&
                               prev_w_unl < app.col.world_total[hatched_w] &&
                               app.col.world_unlocked[hatched_w] >= app.col.world_total[hatched_w]) {
                        app.just_completed_world = hatched_w; /* Single world completed! */
                    }

                    app.hatch_phase = MC_HATCH_ANIM;
                    app.hatch_start_ms = now;
                    play_sfx_and_voice(&paths, "egg_shake.wav", "v_hatching.wav");
                    if (app.hw.vibr_enabled) mc_hw_vibrate_ms(95);
                    pthread_mutex_lock(&g_cap_mu);
                }
            }
        } else if (!((app.screen == MC_SCR_AI && app.ai.state == MC_AI_LISTENING) ||
                     (on_learn && app.learn.voice_listening))) {
            if (g_cap_mode != CAP_IDLE) g_cap_mode = CAP_IDLE;
        }
        pthread_mutex_unlock(&g_cap_mu);

        /* Online Learning Quiz STT match */
        if (on_learn && app.ai.stt_seq != app.learn.seen_stt_seq) {
            app.learn.seen_stt_seq = app.ai.stt_seq;
            McUiAction lacts[4];
            int nla = mc_ui_try_learn_stt(&app, app.ai.last_stt, now, lacts, 4);
            if (nla > 0) execute_actions(&paths, &app, lacts, nla, now);
        }
        if (ai_auto_stop && on_learn) {
            app.learn.voice_listening = false;
            (void)mc_ai_stop_listen();
        }
        if (ai_silent_sleep && on_learn) {
            app.learn.voice_listening = false;
            (void)mc_ai_abort();
        }

        /* Half-duplex Continuous AI Buddy Orchestration */
        if (ai_auto_stop && app.screen == MC_SCR_AI) {
            app.ai_tap_listening = false;
            play_sfx(&paths, "ai_end.wav");
            (void)mc_ai_stop_listen();
        }
        if (ai_silent_sleep && app.screen == MC_SCR_AI) {
            app.ai_tap_listening = false;
            app.ai_auto_chat = false;
            (void)mc_ai_abort();
        }
        if (app.screen == MC_SCR_AI && app.ai_auto_chat) {
            if (app.ai.tts_done_seq != app.ai_seen_tts_seq) {
                app.ai_seen_tts_seq = app.ai.tts_done_seq;
                app.ai_auto_listen_at_ms = now + 400;
            }
            if (app.ai_auto_listen_at_ms > 0) {
                if (mc_hw_stream_is_active() || mc_hw_is_playing()) {
                    app.ai_auto_listen_at_ms = now + 380;
                } else if (now >= app.ai_auto_listen_at_ms && app.ai.state == MC_AI_READY) {
                    app.ai_auto_listen_at_ms = 0;
                    start_ai_listening_now(&app, now, false);
                }
            }
        }

        /* Voice-Fly / Shout-Flap real-time level with 3-Layer Self-Audio Echo Cancellation! */
        if (app.screen == MC_SCR_FLY) {
            uint64_t last_snd = mc_hw_last_sound_ms();
            uint64_t last_wav = mc_hw_last_play_end_ms();
            uint64_t ref_end = (last_snd > last_wav) ? last_snd : last_wav;
            if (mc_hw_is_playing() || (ref_end > 0 && now < ref_end + 190u)) {
                app.fly_mic_level *= 0.45f;
            } else {
                float peak = 0.0f;
                for (int c = 0; c < 8; c++) {
                    if (app.radar.ch_rms[c] > peak) peak = app.radar.ch_rms[c];
                }
                /* Subtract residual speaker acoustic echo tail before normalizing */
                float adj = peak - mc_hw_speaker_env() * 0.045f;
                float norm = (adj - 0.0010f) / 0.0072f;
                if (norm < 0.0f) norm = 0.0f;
                if (norm > 1.0f) norm = 1.0f;
                float alpha = (norm > app.fly_mic_level) ? 0.78f : 0.42f;
                app.fly_mic_level = app.fly_mic_level * (1.0f - alpha) + norm * alpha;
            }
        }

        /* Radar & High-Sensitivity Echo Stealth 15s Survival Mini-Game with Auto Room-Floor Calibration! */
        if (app.screen == MC_SCR_RADAR) {
            bool mic_active = (!mc_hw_is_playing() && now > mc_hw_last_play_end_ms() + 350);
            if (app.radar_submode == 0) {
                if (mic_active && app.radar.triggered && app.radar.confidence > 0.42f &&
                    app.radar.level_norm > 0.22f && now > app.last_radar_voice_ms + 2800) {
                    int sec = app.radar.sector & 7;
                    const char *dv = "v_dir_front.wav";
                    if (sec == 1 || sec == 2 || sec == 3) dv = "v_dir_right.wav";
                    else if (sec == 4) dv = "v_dir_back.wav";
                    else if (sec == 5 || sec == 6 || sec == 7) dv = "v_dir_left.wav";
                    play_voice(&paths, dv);
                    app.last_radar_voice_ms = now;
                }
            } else if (app.stealth_phase == MC_ST_PLAYING && mic_active) {
                float rms = 0.0f;
                for (int c = 0; c < 8; c++) rms += app.radar.ch_rms[c];
                rms /= 8.0f;

                /* First 550ms: auto-calibrate ambient room noise floor */
                if (now < app.stealth_cal_end_ms) {
                    app.stealth_noise_floor = app.stealth_noise_floor * 0.75f + rms * 0.25f;
                    if (app.stealth_noise_floor < 0.0008f) app.stealth_noise_floor = 0.0008f;
                    if (app.stealth_noise_floor > 0.006f) app.stealth_noise_floor = 0.006f;
                }
                float warn_thr = fmaxf(0.0045f, app.stealth_noise_floor * 2.8f);
                float alert_thr = fmaxf(0.014f, app.stealth_noise_floor * 7.0f);
                float meter = rms / alert_thr;
                if (meter > 1.0f) meter = 1.0f;
                app.stealth_meter = app.stealth_meter * 0.55f + meter * 0.45f;
                app.radar.stealth_state = (rms >= alert_thr) ? 2 : (rms >= warn_thr) ? 1 : 0;

                app.stealth_elapsed_ms += dt_ms;
                if (app.radar.stealth_state == 2 && now >= app.stealth_hit_until_ms && now >= app.stealth_cal_end_ms) {
                    app.stealth_hearts--;
                    app.stealth_hit_until_ms = now + 1800;
                    app.flash_color = 0xFFFF4252u;
                    app.flash_until_ms = now + 260;
                    if (app.hw.vibr_enabled) mc_hw_vibrate_ms(220);
                    if (app.stealth_hearts <= 0) {
                        app.stealth_hearts = 0;
                        app.stealth_phase = MC_ST_LOSE;
                        play_sfx_and_voice(&paths, "stealth_alert.wav", "v_stealth_alert.wav");
                    } else {
                        play_sfx_and_voice(&paths, "stealth_alert.wav", "v_stealth_hit.wav");
                    }
                } else if (app.radar.stealth_state == 1 && now > last_stealth_warn_ms + 1600 && now >= app.stealth_cal_end_ms) {
                    play_sfx(&paths, "stealth_warn.wav");
                    last_stealth_warn_ms = now;
                } else if (app.stealth_elapsed_ms >= 15000) {
                    app.stealth_elapsed_ms = 15000;
                    app.stealth_phase = MC_ST_WIN;
                    app.flash_color = 0xFFFFD23Fu;
                    app.flash_until_ms = now + 350;
                    mc_ui_spawn_fireworks(&app, now);
                    if (app.hw.vibr_enabled) mc_hw_vibrate_ms(260);
                    if (app.col.unlocked_count[16] == 0) {
                        McHatchResult wh;
                        memset(&wh, 0, sizeof(wh));
                        wh.mob_index = 16;
                        wh.variant = MC_VAR_NORMAL;
                        wh.power = 95;
                        snprintf(wh.zh_clue, sizeof(wh.zh_clue), "躲猫猫胜利");
                        mc_storage_add(&app.col, &wh, "", "", NULL);
                    }
                    play_sfx_and_voice(&paths, "fireworks.wav", "v_stealth_win.wav");
                }
            }
        }

        /* Hatching animation -> AUTOMATIC 3-Step Magic Reveal (+ Shiny Fireworks!) */
        if (app.screen == MC_SCR_HATCH && app.hatch_phase == MC_HATCH_ANIM && now >= app.hatch_start_ms + 1350) {
            app.hatch_phase = MC_HATCH_REVEAL;
            app.mob_bounce_until_ms = now + 320;
            int m = app.last_hatch.mob_index;
            if (m < 0 || m >= MC_MOB_COUNT) m = 0;
            bool shiny = (app.last_hatch.variant == MC_VAR_SHINY);
            app.flash_color = (shiny || m == 1 || m == 16 || m == 34 || m == 35 || app.last_hatch.variant == MC_VAR_ENCHANTED) ? 0xFFFFD23Fu : 0xFFFFFFFFu;
            app.flash_until_ms = now + 320;
            if (app.just_completed_world >= 0) {
                static const char *DONE_VOICES[4] = {
                    "v_world_done_0.wav",
                    "v_world_done_1.wav",
                    "v_world_done_2.wav",
                    "v_all_done.wav"
                };
                int cw = app.just_completed_world;
                app.just_completed_world = -1;
                if (cw > 3) cw = 3;
                mc_ui_spawn_fireworks(&app, now);
                if (app.hw.vibr_enabled) mc_hw_vibrate_ms(320);
                play_reveal_trio(&paths, "fireworks.wav", DONE_VOICES[cw], app.last_entry.cry_wav);
            } else if (shiny) {
                mc_ui_spawn_fireworks(&app, now);
                if (app.hw.vibr_enabled) mc_hw_vibrate_ms(280);
                play_reveal_trio(&paths, "fireworks.wav", "v_shiny.wav", app.last_entry.cry_wav);
            } else {
                const char *sfx = "hatch.wav";
                if (m == 1 || m == 16 || m == 34 || m == 35) {
                    sfx = "dragon.wav";
                    if (app.hw.vibr_enabled) mc_hw_vibrate_ms(300);
                } else if (m == 6) {
                    sfx = "spark.wav";
                    if (app.hw.vibr_enabled) mc_hw_vibrate_ms(180);
                } else if (m == 0) {
                    sfx = "titan.wav";
                    if (app.hw.vibr_enabled) mc_hw_vibrate_ms(180);
                } else if (m == 2) {
                    sfx = "chatter.wav";
                } else if (app.last_hatch.variant == MC_VAR_ENCHANTED || MC_MOBS[m].rarity >= 2) {
                    sfx = "rare.wav";
                    if (app.hw.vibr_enabled) mc_hw_vibrate_ms(160);
                } else {
                    if (app.hw.vibr_enabled) mc_hw_vibrate_ms(100);
                }
                char vmob[32];
                snprintf(vmob, sizeof(vmob), "v_mob_%02d.wav", m);
                play_reveal_trio(&paths, sfx, vmob, app.last_entry.cry_wav);
            }
        }

        /* Timers, Flappy physics, Meditation fade, Fireworks & Parent combos */
        McUiAction tacts[4];
        int nta = mc_ui_tick_timers(&app, now, tacts, 4);
        if (nta > 0) execute_actions(&paths, &app, tacts, nta, now);

        /* Poll inputs & execute UI actions */
        McEvent evs[8];
        int nev = mc_hw_poll_events(evs, 8, now);
        for (int i = 0; i < nev; i++) {
            McUiAction acts[4];
            int na = mc_ui_handle_event(&app, &evs[i], now, acts, 4);
            execute_actions(&paths, &app, acts, na, now);
        }

        mc_ui_update(&app, now);
        if (app.hw.screen_on) {
            mc_ui_render(&app, fb, now);
            mc_hw_present(fb);
        }

        usleep((app.screen == MC_SCR_NOTE && app.note_mode == 1) ? 22000 :
               (app.screen == MC_SCR_FLY || app.screen == MC_SCR_ISLAND) ? 30000 : 40000);
    }

    if (cap_th_ok) pthread_join(cap_th, NULL);
    mc_pet_save(&app.pet);
    mc_island_save(&app.island);
    mc_cloud_shutdown(&g_cloud);
    mc_bt_shutdown();
    mc_stories_free(&app.stories);
    mc_ai_shutdown();
    mc_hw_shutdown();
    return 0;
}
