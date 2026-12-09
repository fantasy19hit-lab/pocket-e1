#define _POSIX_C_SOURCE 200809L
/* Thin C bridge exposing the exact same E1 UI/DSP/Storage engine as a shared lib for the browser simulator. */
#include "mc_dsp.h"
#include "mc_hw.h"
#include "mc_storage.h"
#include "mc_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static McAppState g_app;
static uint32_t g_fb[MC_FB_W * MC_FB_H];
static char g_last_sfx[128] = {0};
static char g_last_wav[256] = {0};
static int g_want_capture = 0;
static int g_want_ai_cmd = 0; /* 1=start, 2=stop, 3=abort */
static int g_led_color = 4;
static int g_led_pwm = 100;
static uint64_t g_last_tick_ms = 0;

void sim_init(const char *data_dir) {
    mc_hw_init(true);
    mc_ui_init(&g_app, data_dir);
    g_app.hw.battery_pct = 94;
    g_app.hw.wifi_connected = true;
    snprintf(g_app.hw.wifi_ip, sizeof(g_app.hw.wifi_ip), "Web模拟");
    g_app.ai.state = MC_AI_READY;
    snprintf(g_app.ai.status_msg, sizeof(g_app.ai.status_msg), "点我说话");
    snprintf(g_last_sfx, sizeof(g_last_sfx), "voice/v_welcome.wav");
    g_last_tick_ms = mc_now_ms();
}

static void handle_actions(const McUiAction *acts, int na) {
    for (int i = 0; i < na; i++) {
        if (acts[i].type == MC_ACT_PLAY_SFX) {
            snprintf(g_last_sfx, sizeof(g_last_sfx), "%s", acts[i].arg_str);
        } else if (acts[i].type == MC_ACT_PLAY_VOICE) {
            snprintf(g_last_sfx, sizeof(g_last_sfx), "voice/%s", acts[i].arg_str);
        } else if (acts[i].type == MC_ACT_PLAY_SFX_AND_VOICE) {
            snprintf(g_last_sfx, sizeof(g_last_sfx), "voice/%s", acts[i].arg_str2);
        } else if (acts[i].type == MC_ACT_PLAY_VOICE_AND_WAV) {
            snprintf(g_last_sfx, sizeof(g_last_sfx), "voice/%s", acts[i].arg_str);
            snprintf(g_last_wav, sizeof(g_last_wav), "%s", acts[i].arg_str2);
        } else if (acts[i].type == MC_ACT_PLAY_WAV) {
            snprintf(g_last_wav, sizeof(g_last_wav), "%s", acts[i].arg_str);
        } else if (acts[i].type == MC_ACT_START_CAPTURE || acts[i].type == MC_ACT_START_MIMIC) {
            g_want_capture = 1;
        } else if (acts[i].type == MC_ACT_SYNTH_NOTE) {
            if (acts[i].arg_int == 4) snprintf(g_last_sfx, sizeof(g_last_sfx), "woodfish.wav");
            else if (acts[i].arg_int == 5) snprintf(g_last_sfx, sizeof(g_last_sfx), "bowl.wav");
            else snprintf(g_last_sfx, sizeof(g_last_sfx), "click.wav");
        } else if (acts[i].type == MC_ACT_MEDIA_PLAY) {
            g_app.media_playing = true;
            g_app.media_paused = false;
        } else if (acts[i].type == MC_ACT_MEDIA_TOGGLE_PAUSE) {
            g_app.media_paused = !g_app.media_paused;
        } else if (acts[i].type == MC_ACT_MEDIA_STOP) {
            g_app.media_playing = false;
            g_app.media_paused = false;
        } else if (acts[i].type == MC_ACT_MUSIC_RESCAN) {
            mc_music_rescan();
            mc_music_get_status(&g_app.music);
        } else if (acts[i].type == MC_ACT_MUSIC_SELECT_PL) {
            mc_music_select_playlist(acts[i].arg_int);
            mc_music_get_status(&g_app.music);
        } else if (acts[i].type == MC_ACT_MUSIC_PLAY) {
            mc_music_play_track(acts[i].arg_int);
            mc_music_get_status(&g_app.music);
            g_app.media_playing = true;
            g_app.media_paused = false;
        } else if (acts[i].type == MC_ACT_MUSIC_STEP) {
            mc_music_play_next(acts[i].arg_int);
            mc_music_get_status(&g_app.music);
        } else if (acts[i].type == MC_ACT_MUSIC_PLAY_MODE) {
            mc_music_cycle_play_mode();
            mc_music_get_status(&g_app.music);
        } else if (acts[i].type == MC_ACT_AI_START) {
            g_want_ai_cmd = 1;
            g_app.ai.state = MC_AI_LISTENING;
            snprintf(g_app.ai.status_msg, sizeof(g_app.ai.status_msg), "我在听");
        } else if (acts[i].type == MC_ACT_AI_STOP) {
            g_want_ai_cmd = 2;
            g_app.ai.state = MC_AI_THINKING;
            snprintf(g_app.ai.status_msg, sizeof(g_app.ai.status_msg), "想一想");
        } else if (acts[i].type == MC_ACT_AI_ABORT) {
            g_want_ai_cmd = 3;
            g_app.ai.state = MC_AI_READY;
            snprintf(g_app.ai.status_msg, sizeof(g_app.ai.status_msg), "点我说话");
        } else if (acts[i].type == MC_ACT_SET_VOLUME) {
            int v = acts[i].arg_int;
            if (v < 0) v = 0;
            if (v > 80) v = 80;
            g_app.hw.volume_pct = v;
        }
    }
}

void sim_event(int ev_type, int x, int y) {
    g_last_sfx[0] = '\0';
    g_last_wav[0] = '\0';
    g_want_capture = 0;
    g_want_ai_cmd = 0;
    McEvent ev = { .type = (McEventType)ev_type, .x = x, .y = y, .value = 0 };
    McUiAction acts[4];
    int na = mc_ui_handle_event(&g_app, &ev, mc_now_ms(), acts, 4);
    handle_actions(acts, na);
}

void sim_radar_pulse(float angle_deg, float level_norm) {
    if (level_norm < 0.0f) level_norm = 0.0f;
    if (level_norm > 1.0f) level_norm = 1.0f;
    g_app.radar.angle_deg = angle_deg;
    g_app.radar.sector = ((int)floorf((angle_deg + 22.5f) / 45.0f)) & 7;
    g_app.radar.confidence = level_norm > 0.12f ? 0.92f : 0.05f;
    g_app.radar.level_norm = level_norm;
    g_app.radar.sector_heat[g_app.radar.sector] = fminf(1.0f, level_norm + 0.35f);
    g_app.radar.stealth_state = (level_norm > 0.65f) ? 2 : (level_norm > 0.32f) ? 1 : 0;
    if (g_app.screen == MC_SCR_RADAR && g_app.radar_submode == 1 && g_app.stealth_phase == MC_ST_PLAYING && g_app.radar.stealth_state == 2) {
        uint64_t now = mc_now_ms();
        if (now >= g_app.stealth_hit_until_ms) {
            g_app.stealth_hearts--;
            g_app.stealth_hit_until_ms = now + 1800;
            g_app.flash_color = 0xFFFF4252u;
            g_app.flash_until_ms = now + 260;
            if (g_app.stealth_hearts <= 0) {
                g_app.stealth_hearts = 0;
                g_app.stealth_phase = MC_ST_LOSE;
                snprintf(g_last_sfx, sizeof(g_last_sfx), "voice/v_stealth_alert.wav");
            } else {
                snprintf(g_last_sfx, sizeof(g_last_sfx), "voice/v_stealth_hit.wav");
            }
        }
    } else if (g_app.screen == MC_SCR_RADAR && g_app.radar_submode == 0 && level_norm > 0.25f) {
        snprintf(g_last_sfx, sizeof(g_last_sfx), "sonar.wav");
    }
}

void sim_set_ai_state(int state, const char *msg) {
    g_app.ai.state = (McAiState)state;
    if (msg) snprintf(g_app.ai.status_msg, sizeof(g_app.ai.status_msg), "%s", msg);
}

int sim_finish_capture(const int16_t *pcm16k, int nsamples,
                       const char *tag0, float prob0, const char *tag1, float prob1) {
    uint64_t now = mc_now_ms();
    int next_id = mc_storage_next_capture_id(&g_app.col);
    char raw_wav[320], cry_wav[320];
    snprintf(raw_wav, sizeof(raw_wav), "%s/captures/raw_%04d.wav", g_app.col.base_dir, next_id);
    snprintf(cry_wav, sizeof(cry_wav), "%s/captures/cry_%04d.wav", g_app.col.base_dir, next_id);
    mc_write_wav_mono16(raw_wav, pcm16k, (size_t)nsamples, 16000);
    mc_extract_features(pcm16k, (size_t)nsamples, 16000, &g_app.last_feat);

    McTagEvent tags[2];
    int ntags = 0;
    if (tag0 && tag0[0]) { snprintf(tags[ntags].label, sizeof(tags[ntags].label), "%.63s", tag0); tags[ntags].prob = prob0; ntags++; }
    if (tag1 && tag1[0]) { snprintf(tags[ntags].label, sizeof(tags[ntags].label), "%.63s", tag1); tags[ntags].prob = prob1; ntags++; }

    if (g_app.screen == MC_SCR_DEX_DETAIL && g_app.mimic_recording) {
        g_app.mimic_recording = false;
        mc_make_mob_cry_wav(pcm16k, (size_t)nsamples, 16000, g_app.detail_mob, MC_VAR_NORMAL, cry_wav);
        mc_storage_update_mob_cry(&g_app.col, g_app.detail_mob, raw_wav, cry_wav);
        snprintf(g_last_wav, sizeof(g_last_wav), "%s", cry_wav);
        return g_app.detail_mob;
    }

    int hw = g_app.hatch_world;
    if (hw < 0 || hw > 3) hw = 0;
    mc_classify_mob_world(tags, ntags, &g_app.last_feat, g_app.col.count, g_app.col.has_dragon, hw, &g_app.last_hatch);
    mc_storage_apply_daily_and_shiny_world(&g_app.col, &g_app.last_hatch, (uint32_t)now, hw);
    mc_make_mob_cry_wav(pcm16k, (size_t)nsamples, 16000, g_app.last_hatch.mob_index, g_app.last_hatch.variant, cry_wav);
    mc_storage_add(&g_app.col, &g_app.last_hatch, raw_wav, cry_wav, &g_app.last_entry);

    g_app.screen = MC_SCR_HATCH;
    g_app.hatch_phase = MC_HATCH_ANIM;
    g_app.hatch_start_ms = now;
    snprintf(g_last_sfx, sizeof(g_last_sfx), "egg_shake.wav");
    return g_app.last_hatch.mob_index;
}

void sim_tick_and_render(uint8_t *rgba_out_320x320x4) {
    uint64_t now = mc_now_ms();
    uint32_t dt_ms = (g_last_tick_ms > 0 && now >= g_last_tick_ms && now - g_last_tick_ms < 500)
                     ? (uint32_t)(now - g_last_tick_ms) : 65u;
    g_last_tick_ms = now;

    /* Decay radar smoothly */
    for (int s = 0; s < 8; s++) g_app.radar.sector_heat[s] *= 0.94f;
    g_app.radar.confidence *= 0.97f;
    g_app.radar.level_norm *= 0.94f;
    if (g_app.radar.level_norm < 0.22f) g_app.radar.stealth_state = 0;

    /* Echo Stealth 15s survival countdown */
    if (g_app.screen == MC_SCR_RADAR && g_app.radar_submode == 1 && g_app.stealth_phase == MC_ST_PLAYING) {
        g_app.stealth_elapsed_ms += dt_ms;
        if (g_app.stealth_elapsed_ms >= 15000) {
            g_app.stealth_elapsed_ms = 15000;
            g_app.stealth_phase = MC_ST_WIN;
            g_app.flash_color = 0xFFFFD23Fu;
            g_app.flash_until_ms = now + 350;
            if (g_app.col.unlocked_count[16] == 0) {
                McHatchResult wh;
                memset(&wh, 0, sizeof(wh));
                wh.mob_index = 16;
                wh.variant = MC_VAR_NORMAL;
                wh.power = 95;
                snprintf(wh.zh_clue, sizeof(wh.zh_clue), "躲猫猫胜利");
                mc_storage_add(&g_app.col, &wh, "", "", NULL);
            }
            snprintf(g_last_sfx, sizeof(g_last_sfx), "voice/v_stealth_win.wav");
        }
    }

    if (g_app.screen == MC_SCR_HATCH && g_app.hatch_phase == MC_HATCH_ANIM && now >= g_app.hatch_start_ms + 1350) {
        g_app.hatch_phase = MC_HATCH_REVEAL;
        g_app.mob_bounce_until_ms = now + 320;
        int m = g_app.last_hatch.mob_index;
        if (m < 0 || m >= MC_MOB_COUNT) m = 0;
        g_app.flash_color = (m == 1 || g_app.last_hatch.variant == MC_VAR_ENCHANTED) ? 0xFFFFD23Fu : 0xFFFFFFFFu;
        g_app.flash_until_ms = now + 320;
        snprintf(g_last_sfx, sizeof(g_last_sfx), "voice/v_mob_%02d.wav", m);
        snprintf(g_last_wav, sizeof(g_last_wav), "%s", g_app.last_entry.cry_wav);
    }

    McUiAction tacts[4];
    int nta = mc_ui_tick_timers(&g_app, now, tacts, 4);
    handle_actions(tacts, nta);
    mc_ui_update(&g_app, now);

    /* Update simulated LED color */
    if (g_app.screen == MC_SCR_RADAR && g_app.radar_submode == 1) {
        g_led_color = (g_app.radar.stealth_state == 2) ? 1 : (g_app.radar.stealth_state == 1) ? 3 : 2;
    } else if (g_app.screen == MC_SCR_HATCH && g_app.hatch_phase >= MC_HATCH_ANIM) {
        int m = g_app.last_hatch.mob_index;
        g_led_color = (g_app.last_hatch.variant == MC_VAR_ENCHANTED) ? 5 : MC_MOBS[m].led_color;
    } else if (g_app.screen == MC_SCR_AI) {
        g_led_color = (g_app.ai.state == MC_AI_LISTENING) ? 2 : (g_app.ai.state == MC_AI_THINKING) ? 5 : 4;
    } else {
        g_led_color = 4;
    }
    g_led_pwm = 130 + (int)(80.0f * (0.5f + 0.5f * sinf((float)now * 0.005f)));

    mc_ui_render(&g_app, g_fb, now);
    /* Convert 0xAARRGGBB -> browser RGBA bytes */
    for (int i = 0; i < MC_FB_W * MC_FB_H; i++) {
        uint32_t c = g_fb[i];
        rgba_out_320x320x4[i * 4 + 0] = (uint8_t)((c >> 16) & 0xFF);
        rgba_out_320x320x4[i * 4 + 1] = (uint8_t)((c >> 8) & 0xFF);
        rgba_out_320x320x4[i * 4 + 2] = (uint8_t)(c & 0xFF);
        rgba_out_320x320x4[i * 4 + 3] = 255;
    }
}

const char *sim_take_sfx(void) { static char out[128]; snprintf(out, sizeof(out), "%s", g_last_sfx); g_last_sfx[0] = '\0'; return out; }
const char *sim_take_wav(void) { static char out[256]; snprintf(out, sizeof(out), "%s", g_last_wav); g_last_wav[0] = '\0'; return out; }
int sim_take_capture(void) { int v = g_want_capture; g_want_capture = 0; return v; }
int sim_take_ai_cmd(void) { int v = g_want_ai_cmd; g_want_ai_cmd = 0; return v; }
int sim_get_led_color(void) { return g_led_color; }
int sim_get_led_pwm(void) { return g_led_pwm; }
int sim_get_chat_mob(void) { return g_app.chat_mob_context; }
const char *sim_get_chat_mob_name(void) {
    int m = g_app.chat_mob_context;
    return (m >= 0 && m < MC_MOB_COUNT) ? MC_MOBS[m].zh_name : "";
}
