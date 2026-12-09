#define _POSIX_C_SOURCE 200809L
#include "mc_dsp.h"
#include "mc_sprites.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---------- Minimal in-place Radix-2 FFT (no external libs needed) ---------- */
static void fft_radix2(float *re, float *im, int n, int inverse) {
    int j = 0;
    for (int i = 1; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float tr = re[i]; re[i] = re[j]; re[j] = tr;
            float ti = im[i]; im[i] = im[j]; im[j] = ti;
        }
    }
    for (int len = 2; len <= n; len <<= 1) {
        float ang = (float)(2.0 * M_PI / len * (inverse ? 1.0 : -1.0));
        float wlen_r = cosf(ang), wlen_i = sinf(ang);
        for (int i = 0; i < n; i += len) {
            float wr = 1.0f, wi = 0.0f;
            int half = len >> 1;
            for (int k = 0; k < half; k++) {
                float ur = re[i + k], ui = im[i + k];
                float vr = re[i + k + half] * wr - im[i + k + half] * wi;
                float vi = re[i + k + half] * wi + im[i + k + half] * wr;
                re[i + k] = ur + vr;
                im[i + k] = ui + vi;
                re[i + k + half] = ur - vr;
                im[i + k + half] = ui - vi;
                float nwr = wr * wlen_r - wi * wlen_i;
                wi = wr * wlen_i + wi * wlen_r;
                wr = nwr;
            }
        }
    }
    if (inverse) {
        float inv_n = 1.0f / (float)n;
        for (int i = 0; i < n; i++) {
            re[i] *= inv_n;
            im[i] *= inv_n;
        }
    }
}

void mc_mic_config_default(McMicConfig *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    /* Default E1 physical geometry estimate (meters):
     * ch6/ch7: top stereo Harman directional mics (~2.4cm apart on top edge)
     * ch0..ch5: 6 front/body omnidirectional mics arranged in two vertical columns
     * Overridable via /userdata/mc-e1/mic_cal.conf after the 10-min hardware probe! */
    float def_x[8] = { -0.015f,  0.015f, -0.015f,  0.015f, -0.015f,  0.015f, -0.012f,  0.012f };
    float def_y[8] = {  0.028f,  0.028f,  0.000f,  0.000f, -0.028f, -0.028f,  0.052f,  0.052f };
    for (int i = 0; i < 8; i++) {
        cfg->mic_x[i] = def_x[i];
        cfg->mic_y[i] = def_y[i];
    }
    cfg->active_mask = 0xFF;
    /* Calibrated to real Sogou E1 hw:2,0 PDM mic levels (room noise ~0.001, whisper ~0.006, talk ~0.018+) */
    cfg->energy_thresh = 0.0055f;
    cfg->stealth_warn = 0.0055f;
    cfg->stealth_alert = 0.0155f;
}

int mc_mic_config_load(McMicConfig *cfg, const char *path) {
    mc_mic_config_default(cfg);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\n') continue;
        int ch;
        float x, y, v;
        if (sscanf(line, "mic%d = %f %f", &ch, &x, &y) == 3 && ch >= 0 && ch < 8) {
            cfg->mic_x[ch] = x;
            cfg->mic_y[ch] = y;
        } else if (sscanf(line, "active_mask = %i", &ch) == 1) {
            cfg->active_mask = ch & 0xFF;
        } else if (sscanf(line, "energy_thresh = %f", &v) == 1) {
            cfg->energy_thresh = v;
        } else if (sscanf(line, "stealth_warn = %f", &v) == 1) {
            cfg->stealth_warn = v;
        } else if (sscanf(line, "stealth_alert = %f", &v) == 1) {
            cfg->stealth_alert = v;
        }
    }
    fclose(f);
    return 0;
}

/* Compute sub-sample TDOA (seconds) between two channels using GCC-PHAT */
static float gcc_phat_tau(const float *sig_a, const float *sig_b, int n, int sr,
                          float max_tau, float *peak_conf) {
    if (n > 2048) n = 2048;
    float ar[2048], ai[2048], br[2048], bi[2048];
    for (int i = 0; i < n; i++) {
        float win = 0.5f - 0.5f * cosf((float)(2.0 * M_PI * i / (n - 1)));
        ar[i] = sig_a[i] * win;
        ai[i] = 0.0f;
        br[i] = sig_b[i] * win;
        bi[i] = 0.0f;
    }
    fft_radix2(ar, ai, n, 0);
    fft_radix2(br, bi, n, 0);

    /* Cross-spectrum A * conj(B) normalized by magnitude (PHAT) */
    for (int i = 0; i < n; i++) {
        float cr = ar[i] * br[i] + ai[i] * bi[i];
        float ci = ai[i] * br[i] - ar[i] * bi[i];
        float mag = sqrtf(cr * cr + ci * ci) + 1e-9f;
        /* Band-limit emphasis (300 Hz .. 6000 Hz) for crisp claps/voices */
        int k = (i <= n / 2) ? i : (n - i);
        float freq = (float)k * (float)sr / (float)n;
        float w = (freq >= 250.0f && freq <= 7500.0f) ? 1.0f : 0.15f;
        ar[i] = (cr / mag) * w;
        ai[i] = (ci / mag) * w;
    }
    fft_radix2(ar, ai, n, 1);

    int max_lag = (int)ceilf(max_tau * (float)sr) + 1;
    if (max_lag > n / 4) max_lag = n / 4;
    if (max_lag < 1) max_lag = 1;

    float best_v = -1e9f;
    int best_lag = 0;
    float sum_sq = 0.0f;
    for (int lag = -max_lag; lag <= max_lag; lag++) {
        int idx = (lag < 0) ? (n + lag) : lag;
        float v = ar[idx];
        sum_sq += v * v;
        if (v > best_v) {
            best_v = v;
            best_lag = lag;
        }
    }
    /* Parabolic interpolation for sub-sample precision */
    int idx_m = (best_lag - 1 < 0) ? (n + best_lag - 1) : (best_lag - 1);
    int idx_0 = (best_lag < 0) ? (n + best_lag) : best_lag;
    int idx_p = (best_lag + 1 < 0) ? (n + best_lag + 1) : ((best_lag + 1) % n);
    float y_m = ar[idx_m], y_0 = ar[idx_0], y_p = ar[idx_p];
    float denom = (y_m - 2.0f * y_0 + y_p);
    float delta = (fabsf(denom) > 1e-9f) ? (0.5f * (y_m - y_p) / denom) : 0.0f;
    if (delta < -0.5f) delta = -0.5f;
    if (delta > 0.5f) delta = 0.5f;

    float rms_corr = sqrtf(sum_sq / (float)(2 * max_lag + 1) + 1e-12f);
    float conf = (best_v / (rms_corr * 2.5f));
    if (conf < 0.0f) conf = 0.0f;
    if (conf > 1.0f) conf = 1.0f;
    if (peak_conf) *peak_conf = conf;

    return ((float)best_lag + delta) / (float)sr;
}

void mc_doa_process_f32(const float *interleaved_8ch, int nframes, int sample_rate,
                        const McMicConfig *cfg, McRadarFrame *state) {
    if (nframes > 2048) nframes = 2048;
    /* Round down to power of two */
    int n = 1;
    while ((n << 1) <= nframes) n <<= 1;
    if (n < 256) return;

    float ch[8][2048];
    float rms_max = 0.0f;
    for (int c = 0; c < 8; c++) {
        double acc = 0.0;
        for (int i = 0; i < n; i++) {
            float v = interleaved_8ch[i * 8 + c];
            ch[c][i] = v;
            acc += (double)v * (double)v;
        }
        state->ch_rms[c] = (float)sqrt(acc / (double)n);
        if ((cfg->active_mask & (1 << c)) && state->ch_rms[c] > rms_max) {
            rms_max = state->ch_rms[c];
        }
    }

    float rms_db = 20.0f * log10f(rms_max + 1e-6f);
    if (rms_db < -60.0f) rms_db = -60.0f;
    state->rms_db = rms_db;
    float norm = (rms_db + 55.0f) / 48.0f;
    if (norm < 0.0f) norm = 0.0f;
    if (norm > 1.0f) norm = 1.0f;
    state->level_norm = norm;

    /* Stealth traffic-light state */
    if (rms_max >= cfg->stealth_alert) state->stealth_state = 2;
    else if (rms_max >= cfg->stealth_warn) state->stealth_state = 1;
    else state->stealth_state = 0;

    /* Decay existing sector heat smoothly */
    for (int s = 0; s < MC_RADAR_SECTORS; s++) {
        state->sector_heat[s] *= 0.86f;
    }

    state->triggered = 0;
    if (rms_max < cfg->energy_thresh) {
        state->confidence *= 0.82f;
        return;
    }

    /* Evaluate SRP-like 2D directional score across 36 candidate angles (every 10 deg)
     * using GCC-PHAT delays across up to 6 diverse active microphone pairs. */
    static const int pairs[6][2] = {
        {6, 7}, /* top stereo pair (X axis) */
        {0, 1}, /* front-top left/right (X axis) */
        {4, 5}, /* front-bottom left/right (X axis) */
        {0, 4}, /* left column top/bottom (Y axis) */
        {1, 5}, /* right column top/bottom (Y axis) */
        {0, 5}, /* diagonal pair */
    };
    const float speed_of_sound = 343.0f;
    float tau_meas[6];
    float tau_conf[6];
    int valid_pairs = 0;

    for (int p = 0; p < 6; p++) {
        int a = pairs[p][0], b = pairs[p][1];
        tau_conf[p] = 0.0f;
        tau_meas[p] = 0.0f;
        if (!(cfg->active_mask & (1 << a)) || !(cfg->active_mask & (1 << b))) continue;
        if (state->ch_rms[a] < cfg->energy_thresh * 0.25f ||
            state->ch_rms[b] < cfg->energy_thresh * 0.25f) continue;
        float dx = cfg->mic_x[b] - cfg->mic_x[a];
        float dy = cfg->mic_y[b] - cfg->mic_y[a];
        float dist = sqrtf(dx * dx + dy * dy);
        if (dist < 0.004f) continue;
        float max_tau = dist / speed_of_sound;
        tau_meas[p] = gcc_phat_tau(ch[a], ch[b], n, sample_rate, max_tau, &tau_conf[p]);
        valid_pairs++;
    }

    if (valid_pairs == 0) return;

    float best_score = -1e9f;
    float best_angle = state->angle_deg;
    float total_conf = 0.0f;
    for (int p = 0; p < 6; p++) total_conf += tau_conf[p];
    total_conf /= (float)valid_pairs;

    for (int deg = 0; deg < 360; deg += 5) {
        /* 0 deg = front (+Y), 90 deg = right (+X), 180 deg = back (-Y), 270 deg = left (-X) */
        float rad = (float)deg * (float)(M_PI / 180.0);
        float ux = sinf(rad), uy = cosf(rad);
        float score = 0.0f;
        for (int p = 0; p < 6; p++) {
            if (tau_conf[p] <= 0.01f) continue;
            int a = pairs[p][0], b = pairs[p][1];
            /* If source is in direction (ux, uy), wave reaches the mic further along u FIRST:
             * tau_ab = t_a - t_b = ((mic_b - mic_a) . u) / c */
            float dx = cfg->mic_x[b] - cfg->mic_x[a];
            float dy = cfg->mic_y[b] - cfg->mic_y[a];
            float expected_tau = (dx * ux + dy * uy) / speed_of_sound;
            float err = (tau_meas[p] - expected_tau) * (float)sample_rate;
            score += tau_conf[p] * expf(-0.5f * err * err / 1.5f);
        }
        /* Slight energy-gradient tie-breaker between top/bottom and left/right */
        float lr_bias = (state->ch_rms[7] + state->ch_rms[1] + state->ch_rms[5])
                      - (state->ch_rms[6] + state->ch_rms[0] + state->ch_rms[4]);
        float fb_bias = (state->ch_rms[6] + state->ch_rms[7])
                      - (state->ch_rms[4] + state->ch_rms[5]);
        float e_scale = rms_max + 1e-6f;
        score += 0.25f * ((lr_bias / e_scale) * ux + (fb_bias / e_scale) * uy);

        if (score > best_score) {
            best_score = score;
            best_angle = (float)deg;
        }
    }

    /* Circular exponential smoothing */
    float prev_rad = state->angle_deg * (float)(M_PI / 180.0);
    float new_rad = best_angle * (float)(M_PI / 180.0);
    float alpha = 0.45f + 0.35f * total_conf;
    float sx = (1.0f - alpha) * sinf(prev_rad) + alpha * sinf(new_rad);
    float sy = (1.0f - alpha) * cosf(prev_rad) + alpha * cosf(new_rad);
    float smooth_deg = atan2f(sx, sy) * (float)(180.0 / M_PI);
    if (smooth_deg < 0.0f) smooth_deg += 360.0f;

    state->angle_deg = smooth_deg;
    state->confidence = total_conf;
    state->sector = ((int)floorf((smooth_deg + 22.5f) / 45.0f)) & 7;
    state->sector_heat[state->sector] = fminf(1.0f, state->sector_heat[state->sector] + 0.55f + 0.45f * norm);
    state->triggered = 1;
}

void mc_doa_process_i32(const int32_t *interleaved_8ch, int nframes, int sample_rate,
                        const McMicConfig *cfg, McRadarFrame *state) {
    if (nframes > 2048) nframes = 2048;
    float tmp[2048 * 8];
    const float inv = 1.0f / 2147483648.0f;
    for (int i = 0; i < nframes * 8; i++) {
        tmp[i] = (float)interleaved_8ch[i] * inv;
    }
    mc_doa_process_f32(tmp, nframes, sample_rate, cfg, state);
}

/* ---------- Acoustic Fingerprint Extraction (YIN pitch + RMS + ZCR + pulses) ---------- */
static float estimate_yin_pitch(const int16_t *pcm, size_t n, int sr) {
    /* Analyze the loudest 2048-sample window for clean pitch */
    int win = (sr >= 32000) ? 2048 : 1024;
    if ((size_t)win > n) return 0.0f;
    size_t best_pos = 0;
    double best_e = 0.0;
    size_t step = (size_t)win / 2;
    for (size_t p = 0; p + (size_t)win <= n; p += step) {
        double e = 0.0;
        for (int i = 0; i < win; i += 2) {
            double v = pcm[p + i];
            e += v * v;
        }
        if (e > best_e) {
            best_e = e;
            best_pos = p;
        }
    }
    if (best_e < 1e6) return 0.0f;

    int tau_min = sr / 1400; /* 1400 Hz max */
    int tau_max = sr / 75;   /* 75 Hz min */
    if (tau_min < 2) tau_min = 2;
    if (tau_max >= win / 2) tau_max = win / 2 - 1;

    float d[1024];
    float cmnd[1024];
    if (tau_max >= 1024) tau_max = 1023;
    float running = 0.0f;
    cmnd[0] = 1.0f;
    for (int tau = 1; tau <= tau_max; tau++) {
        float sum = 0.0f;
        int lim = win - tau;
        for (int i = 0; i < lim; i += 2) {
            float diff = (float)(pcm[best_pos + i] - pcm[best_pos + i + tau]) / 32768.0f;
            sum += diff * diff;
        }
        d[tau] = sum;
        running += sum;
        cmnd[tau] = (running > 1e-9f) ? (d[tau] * (float)tau / running) : 1.0f;
    }

    int best_tau = -1;
    float best_val = 0.35f;
    for (int tau = tau_min; tau <= tau_max; tau++) {
        if (cmnd[tau] < best_val) {
            while (tau + 1 <= tau_max && cmnd[tau + 1] < cmnd[tau]) tau++;
            best_tau = tau;
            best_val = cmnd[tau];
            break;
        }
    }
    if (best_tau <= 0) return 0.0f;
    return (float)sr / (float)best_tau;
}

void mc_extract_features(const int16_t *pcm, size_t nsamples, int sample_rate, McAcousticFeat *out) {
    memset(out, 0, sizeof(*out));
    if (!pcm || nsamples == 0 || sample_rate <= 0) return;

    double sum_sq = 0.0;
    int32_t peak_i = 0;
    size_t zc = 0;
    int prev_sign = (pcm[0] >= 0) ? 1 : -1;

    for (size_t i = 0; i < nsamples; i++) {
        int32_t s = pcm[i];
        int32_t a = s < 0 ? -s : s;
        if (a > peak_i) peak_i = a;
        double fn = (double)s / 32768.0;
        sum_sq += fn * fn;
        int sg = (s >= 0) ? 1 : -1;
        if (sg != prev_sign) { zc++; prev_sign = sg; }
    }

    float rms = (float)sqrt(sum_sq / (double)nsamples);
    out->rms_db = 20.0f * log10f(rms + 1e-6f);
    if (out->rms_db < -60.0f) out->rms_db = -60.0f;
    out->peak = (float)peak_i / 32768.0f;
    out->zcr = (float)zc / (float)nsamples;
    out->centroid_norm = fminf(1.0f, out->zcr * 4.5f);
    out->duration_sec = (float)nsamples / (float)sample_rate;
    out->pitch_hz = estimate_yin_pitch(pcm, nsamples, sample_rate);

    /* 32 waveform bars + pulse detection */
    size_t chunk = nsamples / MC_WAVE_BARS;
    if (chunk < 1) chunk = 1;
    float env[MC_WAVE_BARS];
    float env_max = 1e-5f;
    for (int b = 0; b < MC_WAVE_BARS; b++) {
        size_t s0 = (size_t)b * chunk;
        size_t s1 = s0 + chunk;
        if (s1 > nsamples) s1 = nsamples;
        double acc = 0.0;
        for (size_t i = s0; i < s1; i++) {
            double fn = (double)pcm[i] / 32768.0;
            acc += fn * fn;
        }
        env[b] = (float)sqrt(acc / (double)(s1 - s0 + 1));
        if (env[b] > env_max) env_max = env[b];
    }

    int pulses = 0;
    bool high = false;
    float pthresh = fmaxf(0.02f, env_max * 0.45f);
    for (int b = 0; b < MC_WAVE_BARS; b++) {
        int bar = (int)(sqrtf(env[b] / env_max) * 100.0f);
        if (bar < 4) bar = 4;
        if (bar > 100) bar = 100;
        out->bars[b] = (uint8_t)bar;
        if (!high && env[b] > pthresh) {
            high = true;
            pulses++;
        } else if (high && env[b] < pthresh * 0.5f) {
            high = false;
        }
    }
    out->pulse_count = pulses;
}

/* ---------- 527-class AudioSet + Acoustic Feature -> 36 Original Creatures Mapper ---------- */
static bool icontains(const char *haystack, const char *needle) {
    if (!haystack || !needle) return false;
    size_t nl = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nl && p[i] && tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return true;
    }
    return false;
}

/* Creature indices matching MC_MOBS order in mc_sprites.h (36 original creatures: 12 Forest + 12 Ocean + 12 Starlight) */
enum {
    MOB_MOSS_TITAN = 0,
    MOB_CRYSTAL_DRAGON = 1,
    MOB_ACORN_FOLK = 2,
    MOB_PINK_PIGLET = 3,
    MOB_SPOTTED_COW = 4,
    MOB_FLUFFY_SHEEP = 5,
    MOB_SPARK_SPROUT = 6,
    MOB_NIGHT_SHADE = 7,
    MOB_RAINBOW_PARROT = 8,
    MOB_NOTE_SPRITE = 9,
    MOB_BUBBLE_NEWT = 10,
    MOB_TIMBER_WOLF = 11,
    MOB_CLEVER_FOX = 12,
    MOB_BAMBOO_PANDA = 13,
    MOB_FLAME_SPIRIT = 14,
    MOB_JELLY_BOUNCE = 15,
    MOB_ECHO_SENTINEL = 16,
    MOB_SUNNY_CHICK = 17,
    MOB_CLOCK_MECHA = 18,
    MOB_BONE_KNIGHT = 19,
    MOB_DREAM_SPIDER = 20,
    MOB_CLOUD_WISP = 21,
    MOB_FROST_SNOWMAN = 22,
    MOB_HONEY_BEE = 23,
    MOB_LILY_FROG = 24,
    MOB_WAVE_DOLPHIN = 25,
    MOB_ARCTIC_BEAR = 26,
    MOB_ALPINE_GOAT = 27,
    MOB_ORANGE_CAT = 28,
    MOB_CORAL_TURTLE = 29,
    MOB_GLOW_JELLY = 30,
    MOB_DEEP_ANGLER = 31,
    MOB_PUFFER_BALL = 32,
    MOB_ICE_PENGUIN = 33,
    MOB_PEARL_WHALE = 34,
    MOB_STAR_UFO = 35
};

static int pick_pool_world(const int *arr, size_t n, uint32_t h, int target_w) {
    if (n == 0) return 0;
    if (target_w < 0) return arr[h % n];
    int filt[36];
    size_t nf = 0;
    for (size_t i = 0; i < n && nf < 36; i++) {
        int m = arr[i];
        if (m >= 0 && m < MC_MOB_COUNT && MC_MOBS[m].world == target_w) {
            filt[nf++] = m;
        }
    }
    if (nf > 0) return filt[h % nf];
    return -1;
}

#define MC_PICK_W(arr, h, tw) pick_pool_world((arr), sizeof(arr) / sizeof((arr)[0]), (h), (tw))

static int pick_any_in_world(int target_w, const McAcousticFeat *feat, uint32_t h) {
    int cands[MC_MOB_COUNT];
    int nc = 0;
    bool want_boss = (feat->rms_db > -12.0f);
    bool want_cute = (feat->pitch_hz > 340.0f);
    for (int m = 0; m < MC_MOB_COUNT; m++) {
        if (MC_MOBS[m].world != target_w) continue;
        if (want_boss && MC_MOBS[m].rarity >= 2) cands[nc++] = m;
        else if (want_cute && MC_MOBS[m].cry_pitch >= 1.25f) cands[nc++] = m;
    }
    if (nc == 0) {
        for (int m = 0; m < MC_MOB_COUNT; m++) {
            if (MC_MOBS[m].world == target_w) cands[nc++] = m;
        }
    }
    return (nc > 0) ? cands[h % (uint32_t)nc] : 0;
}

void mc_classify_mob_world(const McTagEvent *tags, int ntags, const McAcousticFeat *feat,
                           int total_caught, bool has_dragon, int world_filter, McHatchResult *out) {
    memset(out, 0, sizeof(*out));
    out->mob_index = -1;
    snprintf(out->top_label, sizeof(out->top_label), "Ambient sound");
    snprintf(out->zh_clue, sizeof(out->zh_clue), "神秘环境音");
    out->confidence = 0.5f;

    int target_w = (world_filter >= 1 && world_filter <= 3) ? (world_filter - 1) : -1;
    uint32_t mix_h = (uint32_t)(total_caught * 7 + feat->pulse_count * 13 +
                                (int)(fabsf(feat->rms_db) * 5.0f) + (int)(feat->pitch_hz * 0.1f));

    /* 1. Try matching optional CED-Tiny AudioSet tags (top-K) across all 36 creatures */
    for (int i = 0; i < ntags; i++) {
        const char *lb = tags[i].label;
        float pr = tags[i].prob;
        if (pr < 0.08f) continue;

        int picked = -1;
        const char *clue = "环境音";

        if (icontains(lb, "thunder") || icontains(lb, "roar") || icontains(lb, "explosion") ||
            icontains(lb, "aircraft") || icontains(lb, "jet") || icontains(lb, "growl")) {
            static const int rp[] = {
                MOB_CRYSTAL_DRAGON, MOB_PEARL_WHALE, MOB_MOSS_TITAN,
                MOB_ARCTIC_BEAR, MOB_FLAME_SPIRIT, MOB_ECHO_SENTINEL, MOB_STAR_UFO
            };
            if (!has_dragon && (target_w < 0 || target_w == 2)) {
                picked = MOB_CRYSTAL_DRAGON;
            } else {
                picked = MC_PICK_W(rp, mix_h, target_w);
            }
            clue = "轰鸣巨响";
        } else if (icontains(lb, "car") || icontains(lb, "vehicle") || icontains(lb, "traffic") ||
                   icontains(lb, "motor") || icontains(lb, "honk")) {
            static const int vp[] = {
                MOB_STAR_UFO, MOB_CLOCK_MECHA, MOB_MOSS_TITAN, MOB_PEARL_WHALE, MOB_DEEP_ANGLER
            };
            picked = MC_PICK_W(vp, mix_h, target_w);
            clue = "马达交通声";
        } else if (icontains(lb, "bell") || icontains(lb, "clang") || icontains(lb, "hammer") ||
                   icontains(lb, "metal") || icontains(lb, "engine") || icontains(lb, "door") ||
                   icontains(lb, "knock") || icontains(lb, "machin") || icontains(lb, "gong") ||
                   icontains(lb, "drum")) {
            static const int mp[] = {
                MOB_MOSS_TITAN, MOB_CLOCK_MECHA, MOB_BONE_KNIGHT, MOB_ARCTIC_BEAR, MOB_CORAL_TURTLE
            };
            picked = MC_PICK_W(mp, mix_h, target_w);
            clue = "敲击金属声";
        } else if (icontains(lb, "hiss") || icontains(lb, "whisper") || icontains(lb, "wind") ||
                   icontains(lb, "steam") || icontains(lb, "zipper") || icontains(lb, "breath") ||
                   icontains(lb, "spray") || icontains(lb, "sigh")) {
            static const int p[] = {
                MOB_SPARK_SPROUT, MOB_DREAM_SPIDER, MOB_CLOUD_WISP, MOB_FROST_SNOWMAN,
                MOB_GLOW_JELLY, MOB_CLEVER_FOX
            };
            picked = MC_PICK_W(p, mix_h, target_w); clue = "嘶嘶气流声";
        } else if (icontains(lb, "bird") || icontains(lb, "chirp") || icontains(lb, "tweet") ||
                   icontains(lb, "whistl") || icontains(lb, "crow") || icontains(lb, "owl")) {
            static const int bp[] = {
                MOB_RAINBOW_PARROT, MOB_SUNNY_CHICK, MOB_WAVE_DOLPHIN, MOB_ICE_PENGUIN, MOB_NOTE_SPRITE
            };
            picked = MC_PICK_W(bp, mix_h, target_w); clue = "清脆鸣叫声";
        } else if (icontains(lb, "music") || icontains(lb, "piano") || icontains(lb, "guitar") ||
                   icontains(lb, "sing") || icontains(lb, "capella") || icontains(lb, "chime") ||
                   icontains(lb, "flute") || icontains(lb, "violin") || icontains(lb, "harp")) {
            static const int msp[] = {
                MOB_NOTE_SPRITE, MOB_CLOUD_WISP, MOB_STAR_UFO, MOB_GLOW_JELLY,
                MOB_WAVE_DOLPHIN, MOB_RAINBOW_PARROT
            };
            picked = MC_PICK_W(msp, mix_h, target_w); clue = "动听旋律声";
        } else if (icontains(lb, "water") || icontains(lb, "rain") || icontains(lb, "splash") ||
                   icontains(lb, "stream") || icontains(lb, "drip") || icontains(lb, "pour") ||
                   icontains(lb, "ocean") || icontains(lb, "faucet") || icontains(lb, "bubble")) {
            static const int wp[] = {
                MOB_BUBBLE_NEWT, MOB_WAVE_DOLPHIN, MOB_CORAL_TURTLE, MOB_GLOW_JELLY,
                MOB_DEEP_ANGLER, MOB_PUFFER_BALL, MOB_ICE_PENGUIN, MOB_PEARL_WHALE, MOB_LILY_FROG
            };
            picked = MC_PICK_W(wp, mix_h, target_w); clue = "水流雨滴声";
        } else if (icontains(lb, "dog") || icontains(lb, "bark") || icontains(lb, "bow-wow") ||
                   icontains(lb, "howl") || icontains(lb, "wolf")) {
            static const int dp[] = {
                MOB_TIMBER_WOLF, MOB_ARCTIC_BEAR, MOB_CLEVER_FOX, MOB_NIGHT_SHADE
            };
            picked = MC_PICK_W(dp, mix_h, target_w); clue = "汪汪叫声";
        } else if (icontains(lb, "cat") || icontains(lb, "meow") || icontains(lb, "purr")) {
            static const int cp[] = {
                MOB_ORANGE_CAT, MOB_CLEVER_FOX, MOB_BUBBLE_NEWT, MOB_CLOUD_WISP
            };
            picked = MC_PICK_W(cp, mix_h, target_w); clue = "喵喵声";
        } else if (icontains(lb, "bee") || icontains(lb, "insect") || icontains(lb, "cricket") ||
                   icontains(lb, "buzz") || icontains(lb, "mosquito") || icontains(lb, "fly")) {
            static const int ip[] = {
                MOB_HONEY_BEE, MOB_DREAM_SPIDER, MOB_STAR_UFO, MOB_PUFFER_BALL
            };
            picked = MC_PICK_W(ip, mix_h, target_w); clue = "嗡嗡虫鸣声";
        } else if (icontains(lb, "frog") || icontains(lb, "croak")) {
            static const int fgp[] = {
                MOB_LILY_FROG, MOB_CORAL_TURTLE, MOB_JELLY_BOUNCE, MOB_BAMBOO_PANDA
            };
            picked = MC_PICK_W(fgp, mix_h, target_w); clue = "呱呱蛙鸣声";
        } else if (icontains(lb, "pig") || icontains(lb, "oink") || icontains(lb, "grunt") ||
                   icontains(lb, "snort")) {
            static const int pp[] = {
                MOB_PINK_PIGLET, MOB_BAMBOO_PANDA, MOB_ARCTIC_BEAR, MOB_CLOCK_MECHA
            };
            picked = MC_PICK_W(pp, mix_h, target_w); clue = "哼哼声";
        } else if (icontains(lb, "cow") || icontains(lb, "moo") || icontains(lb, "cattle") ||
                   icontains(lb, "horn") || icontains(lb, "foghorn")) {
            static const int cwp[] = {
                MOB_SPOTTED_COW, MOB_PEARL_WHALE, MOB_MOSS_TITAN, MOB_CRYSTAL_DRAGON
            };
            picked = MC_PICK_W(cwp, mix_h, target_w); clue = "低沉长音";
        } else if (icontains(lb, "sheep") || icontains(lb, "bleat") || icontains(lb, "goat")) {
            static const int shp[] = {
                MOB_FLUFFY_SHEEP, MOB_ALPINE_GOAT, MOB_CLOUD_WISP
            };
            picked = MC_PICK_W(shp, mix_h, target_w); clue = "咩咩声";
        } else if (icontains(lb, "chicken") || icontains(lb, "rooster") || icontains(lb, "cluck") ||
                   icontains(lb, "typing") || icontains(lb, "keyboard") || icontains(lb, "tick")) {
            static const int tp[] = {
                MOB_SUNNY_CHICK, MOB_BONE_KNIGHT, MOB_CLOCK_MECHA, MOB_ICE_PENGUIN
            };
            picked = MC_PICK_W(tp, mix_h, target_w); clue = "嗒嗒轻敲声";
        } else if (icontains(lb, "clap") || icontains(lb, "applause") || icontains(lb, "snap") ||
                   icontains(lb, "slap") || icontains(lb, "tap") || icontains(lb, "bounce")) {
            static const int cp[] = {
                MOB_JELLY_BOUNCE, MOB_LILY_FROG, MOB_PUFFER_BALL, MOB_ACORN_FOLK, MOB_SPARK_SPROUT
            };
            picked = MC_PICK_W(cp, mix_h, target_w); clue = "拍手节奏声";
        } else if (icontains(lb, "fire") || icontains(lb, "crackle") || icontains(lb, "sizzl") ||
                   icontains(lb, "fry") || icontains(lb, "crumpl")) {
            static const int fp[] = {
                MOB_FLAME_SPIRIT, MOB_SPARK_SPROUT, MOB_DEEP_ANGLER, MOB_ORANGE_CAT
            };
            picked = MC_PICK_W(fp, mix_h, target_w); clue = "噼啪火焰声";
        } else if (icontains(lb, "siren") || icontains(lb, "alarm") || icontains(lb, "beep") ||
                   icontains(lb, "hum") || icontains(lb, "ringtone")) {
            static const int sp[] = {
                MOB_NIGHT_SHADE, MOB_STAR_UFO, MOB_DEEP_ANGLER, MOB_GLOW_JELLY, MOB_HONEY_BEE
            };
            picked = MC_PICK_W(sp, mix_h, target_w); clue = "电子嗡鸣声";
        } else if (icontains(lb, "groan") || icontains(lb, "moan") || icontains(lb, "snore")) {
            static const int gp[] = {
                MOB_CLOCK_MECHA, MOB_ECHO_SENTINEL, MOB_ARCTIC_BEAR, MOB_BAMBOO_PANDA
            };
            picked = MC_PICK_W(gp, mix_h, target_w); clue = "呜呜低吼声";
        } else if (icontains(lb, "laugh") || icontains(lb, "giggle") || icontains(lb, "snicker") ||
                   icontains(lb, "sneeze") || icontains(lb, "chew") || icontains(lb, "crunch")) {
            static const int lp[] = {
                MOB_BAMBOO_PANDA, MOB_FROST_SNOWMAN, MOB_PUFFER_BALL,
                MOB_NOTE_SPRITE, MOB_SUNNY_CHICK, MOB_JELLY_BOUNCE
            };
            picked = MC_PICK_W(lp, mix_h, target_w); clue = "欢快笑声";
        } else if (icontains(lb, "speech") || icontains(lb, "voice") || icontains(lb, "talk") ||
                   icontains(lb, "child") || icontains(lb, "shout") || icontains(lb, "cry")) {
            if (feat->rms_db > -11.0f && feat->pitch_hz > 0 && feat->pitch_hz < 185.0f) {
                static const int loud_low[] = {
                    MOB_CRYSTAL_DRAGON, MOB_PEARL_WHALE, MOB_MOSS_TITAN,
                    MOB_ARCTIC_BEAR, MOB_ECHO_SENTINEL
                };
                picked = MC_PICK_W(loud_low, mix_h, target_w); clue = "洪亮吼声";
            } else if (feat->rms_db > -13.0f && feat->pulse_count >= 4) {
                static const int loud_rhy[] = {
                    MOB_MOSS_TITAN, MOB_CLOCK_MECHA, MOB_BONE_KNIGHT,
                    MOB_FLAME_SPIRIT, MOB_ALPINE_GOAT, MOB_DEEP_ANGLER
                };
                picked = MC_PICK_W(loud_rhy, mix_h, target_w); clue = "铿锵节奏声";
            } else if (feat->pitch_hz > 360.0f) {
                static const int hi_p[] = {
                    MOB_FLUFFY_SHEEP, MOB_HONEY_BEE, MOB_ORANGE_CAT, MOB_RAINBOW_PARROT,
                    MOB_GLOW_JELLY, MOB_PUFFER_BALL, MOB_ICE_PENGUIN, MOB_NOTE_SPRITE, MOB_STAR_UFO
                };
                picked = MC_PICK_W(hi_p, mix_h, target_w); clue = "清亮人声";
            } else if (feat->pitch_hz > 0 && feat->pitch_hz < 170.0f) {
                static const int lo_p[] = {
                    MOB_SPOTTED_COW, MOB_TIMBER_WOLF, MOB_PEARL_WHALE, MOB_DEEP_ANGLER,
                    MOB_NIGHT_SHADE, MOB_CLOCK_MECHA
                };
                picked = MC_PICK_W(lo_p, mix_h, target_w); clue = "浑厚低音";
            } else if (feat->pulse_count >= 4) {
                static const int fast_p[] = {
                    MOB_PINK_PIGLET, MOB_LILY_FROG, MOB_SUNNY_CHICK, MOB_CORAL_TURTLE,
                    MOB_JELLY_BOUNCE, MOB_BONE_KNIGHT
                };
                picked = MC_PICK_W(fast_p, mix_h, target_w); clue = "欢快说话声";
            } else {
                static const int mid_p[] = {
                    MOB_ACORN_FOLK, MOB_BAMBOO_PANDA, MOB_CLEVER_FOX, MOB_FROST_SNOWMAN,
                    MOB_BUBBLE_NEWT, MOB_WAVE_DOLPHIN, MOB_CLOUD_WISP, MOB_SPARK_SPROUT
                };
                picked = MC_PICK_W(mid_p, mix_h, target_w); clue = "清晰人声";
            }
        }

        if (picked >= 0) {
            out->mob_index = picked;
            snprintf(out->top_label, sizeof(out->top_label), "%s", lb);
            snprintf(out->zh_clue, sizeof(out->zh_clue), "%s", clue);
            out->confidence = pr;
            break;
        }
    }

    /* 2. Pure acoustic fallback (covers all 36 original creatures across all 3 worlds!) */
    if (out->mob_index < 0) {
        if (feat->zcr > 0.22f && feat->pitch_hz < 10.0f) {
            static const int p_hiss[] = {
                MOB_SPARK_SPROUT, MOB_DREAM_SPIDER, MOB_CLOUD_WISP,
                MOB_FROST_SNOWMAN, MOB_GLOW_JELLY, MOB_CLEVER_FOX, MOB_HONEY_BEE
            };
            out->mob_index = MC_PICK_W(p_hiss, mix_h, target_w);
            snprintf(out->zh_clue, sizeof(out->zh_clue), "嘶嘶气流声");
        } else if (feat->rms_db > -10.5f && feat->pulse_count <= 2) {
            static const int p_boss[] = {
                MOB_CRYSTAL_DRAGON, MOB_PEARL_WHALE, MOB_MOSS_TITAN,
                MOB_ARCTIC_BEAR, MOB_FLAME_SPIRIT, MOB_STAR_UFO
            };
            out->mob_index = MC_PICK_W(p_boss, mix_h, target_w);
            snprintf(out->zh_clue, sizeof(out->zh_clue), "震撼巨响");
        } else if (feat->rms_db > -16.0f && feat->pulse_count >= 3 && feat->pitch_hz < 220.0f) {
            static const int p_heavy[] = {
                MOB_MOSS_TITAN, MOB_CLOCK_MECHA, MOB_BONE_KNIGHT,
                MOB_DEEP_ANGLER, MOB_ARCTIC_BEAR, MOB_TIMBER_WOLF
            };
            out->mob_index = MC_PICK_W(p_heavy, mix_h, target_w);
            snprintf(out->zh_clue, sizeof(out->zh_clue), "沉稳敲击声");
        } else if (feat->pitch_hz > 550.0f) {
            static const int p_hi[] = {
                MOB_RAINBOW_PARROT, MOB_HONEY_BEE, MOB_WAVE_DOLPHIN,
                MOB_GLOW_JELLY, MOB_PUFFER_BALL, MOB_STAR_UFO, MOB_NOTE_SPRITE
            };
            out->mob_index = MC_PICK_W(p_hi, mix_h, target_w);
            snprintf(out->zh_clue, sizeof(out->zh_clue), "清脆高音");
        } else if (feat->pitch_hz > 320.0f) {
            static const int p_midhi[] = {
                MOB_NOTE_SPRITE, MOB_SUNNY_CHICK, MOB_ORANGE_CAT, MOB_ALPINE_GOAT,
                MOB_FROST_SNOWMAN, MOB_ICE_PENGUIN, MOB_CLOUD_WISP
            };
            out->mob_index = MC_PICK_W(p_midhi, mix_h, target_w);
            snprintf(out->zh_clue, sizeof(out->zh_clue), "轻快旋律声");
        } else if (feat->pulse_count >= 4) {
            static const int p_rhy[] = {
                MOB_JELLY_BOUNCE, MOB_LILY_FROG, MOB_CORAL_TURTLE,
                MOB_PINK_PIGLET, MOB_BONE_KNIGHT, MOB_SPARK_SPROUT
            };
            out->mob_index = MC_PICK_W(p_rhy, mix_h, target_w);
            snprintf(out->zh_clue, sizeof(out->zh_clue), "跳动节奏声");
        } else if (feat->rms_db < -34.0f) {
            static const int p_deep[] = {
                MOB_ECHO_SENTINEL, MOB_NIGHT_SHADE, MOB_DEEP_ANGLER,
                MOB_CORAL_TURTLE, MOB_BUBBLE_NEWT, MOB_BAMBOO_PANDA
            };
            out->mob_index = MC_PICK_W(p_deep, mix_h, target_w);
            snprintf(out->zh_clue, sizeof(out->zh_clue), "幽深静谧声");
        } else {
            static const int farm_pool[] = {
                MOB_ACORN_FOLK, MOB_PINK_PIGLET, MOB_SPOTTED_COW, MOB_FLUFFY_SHEEP,
                MOB_BAMBOO_PANDA, MOB_CLEVER_FOX, MOB_TIMBER_WOLF, MOB_ORANGE_CAT,
                MOB_BUBBLE_NEWT, MOB_LILY_FROG, MOB_WAVE_DOLPHIN, MOB_CORAL_TURTLE,
                MOB_PUFFER_BALL, MOB_ICE_PENGUIN, MOB_JELLY_BOUNCE, MOB_CLOCK_MECHA,
                MOB_DREAM_SPIDER, MOB_CLOUD_WISP
            };
            out->mob_index = MC_PICK_W(farm_pool, mix_h, target_w);
            snprintf(out->zh_clue, sizeof(out->zh_clue), "日常声音");
        }
    }

    if (out->mob_index < 0 || out->mob_index >= MC_MOB_COUNT ||
        (target_w >= 0 && MC_MOBS[out->mob_index].world != target_w)) {
        out->mob_index = (target_w >= 0) ? pick_any_in_world(target_w, feat, mix_h) : 0;
    }

    /* 3. Special excitement guarantee:
     * After catching >= 5 creatures without Crystal Dragon yet, a loud sound summons it! */
    if (!has_dragon && (target_w < 0 || target_w == 2) && total_caught >= 5 && (total_caught % 6 == 5) && feat->rms_db > -18.0f) {
        out->mob_index = MOB_CRYSTAL_DRAGON;
        snprintf(out->zh_clue, sizeof(out->zh_clue), "星穹裂隙共鸣");
    }

    /* 4. Power (10..99) & Acoustic Variant */
    int power = (int)((feat->rms_db + 52.0f) * 1.9f + feat->pulse_count * 3.0f);
    if (power < 12) power = 12;
    if (power > 99) power = 99;
    out->power = power;

    if (feat->centroid_norm > 0.58f && feat->pulse_count >= 3) {
        out->variant = MC_VAR_ENCHANTED;
    } else if (feat->pitch_hz >= 420.0f) {
        out->variant = MC_VAR_BABY;
    } else if (feat->rms_db >= -13.0f) {
        out->variant = MC_VAR_GIANT;
    } else {
        out->variant = MC_VAR_NORMAL;
    }
}

void mc_classify_mob(const McTagEvent *tags, int ntags, const McAcousticFeat *feat,
                     int total_caught, bool has_dragon, McHatchResult *out) {
    mc_classify_mob_world(tags, ntags, feat, total_caught, has_dragon, 0, out);
}

/* ---------- Stylized Creature Cry Synthesizer from Real Recording ---------- */
int mc_make_mob_cry_wav(const int16_t *mono_in, size_t in_samples, int in_rate,
                        int mob_index, McVariant variant, const char *out_wav_path) {
    if (!mono_in || in_samples < 64 || in_rate <= 0) return -1;
    if (mob_index < 0 || mob_index >= MC_MOB_COUNT) mob_index = 0;

    /* Find loudest ~2.3s highlight slice so full sentences in Monster Mimic stay intact! */
    size_t slice_len = (size_t)(in_rate * 2.3f);
    if (slice_len > in_samples) slice_len = in_samples;
    size_t best_start = 0;
    if (in_samples > slice_len) {
        double best_e = -1.0;
        size_t stride = (size_t)(in_rate / 10);
        if (stride < 1) stride = 1;
        for (size_t s = 0; s + slice_len <= in_samples; s += stride) {
            double e = 0.0;
            for (size_t i = 0; i < slice_len; i += 8) {
                double v = mono_in[s + i];
                e += v * v;
            }
            if (e > best_e) { best_e = e; best_start = s; }
        }
    }

    const McMobDef *mob = &MC_MOBS[mob_index];
    float pitch = mob->cry_pitch;
    if (variant == MC_VAR_BABY) pitch *= 1.24f;
    else if (variant == MC_VAR_GIANT) pitch *= 0.82f;

    int out_rate = 48000;
    double step = ((double)in_rate / (double)out_rate) * (double)pitch;
    size_t out_frames = (size_t)((double)slice_len / step);
    if (out_frames < 12000) out_frames = 12000;
    if (out_frames > (size_t)(out_rate * 2.2)) out_frames = (size_t)(out_rate * 2.2);

    float *buf = (float *)calloc(out_frames, sizeof(float));
    if (!buf) return -1;

    /* Resample with linear interpolation + peak normalize */
    float peak = 1e-4f;
    for (size_t i = 0; i < out_frames; i++) {
        double pos = (double)i * step;
        size_t idx = (size_t)pos;
        if (idx + 1 >= slice_len) break;
        float frac = (float)(pos - (double)idx);
        float s0 = (float)mono_in[best_start + idx] / 32768.0f;
        float s1 = (float)mono_in[best_start + idx + 1] / 32768.0f;
        float v = s0 + (s1 - s0) * frac;
        buf[i] = v;
        if (fabsf(v) > peak) peak = fabsf(v);
    }
    float gain = fminf(24.0f, 0.78f / peak);
    for (size_t i = 0; i < out_frames; i++) buf[i] *= gain;

    /* Apply signature FX per mob (tuned to sound crisp & hilarious on E1 small speaker!) */
    uint32_t rng = 0x12345678u ^ (uint32_t)(mob_index * 2654435761u);
    float prev_noise = 0.0f;
    for (size_t i = 0; i < out_frames; i++) {
        float t = (float)i / (float)out_rate;
        float v = buf[i];
        switch (mob->cry_fx) {
            case MC_FX_METAL:
                /* Metallic comb echo (Moss Titan) */
                if (i >= 420) v = 0.75f * v + 0.42f * buf[i - 420];
                if (i >= 960) v += 0.25f * buf[i - 960];
                v += 0.08f * sinf((float)(2.0 * M_PI * 440.0 * t)) * expf(-4.5f * t);
                break;
            case MC_FX_DRAGON:
            case MC_FX_SENTINEL:
                /* Deep cavern dual-echo + subtle ring modulation */
                v *= (0.78f + 0.22f * sinf((float)(2.0 * M_PI * 38.0 * t)));
                if (i >= 4800) v += 0.42f * buf[i - 4800];
                if (i >= 9600) v += 0.26f * buf[i - 9600];
                break;
            case MC_FX_HISS: {
                /* Spark Sprout signature trailing high-passed fizzle! */
                rng = rng * 1664525u + 1013904223u;
                float wn = ((float)((int32_t)rng) / 2147483648.0f);
                float hp = wn - 0.75f * prev_noise;
                prev_noise = wn;
                float hiss_env = (t > 0.35f) ? fminf(1.0f, (t - 0.35f) * 1.4f) : 0.0f;
                v = 0.65f * v + 0.42f * hp * hiss_env;
                break;
            }
            case MC_FX_BOING:
            case MC_FX_BUBBLE:
                /* Playful vibrato wobble */
                v *= (0.72f + 0.28f * sinf((float)(2.0 * M_PI * 18.0 * t)));
                break;
            case MC_FX_CHIME:
                /* Sparkle harmonic overlay */
                if (i >= 2400) v += 0.30f * buf[i - 2400];
                v += 0.07f * sinf((float)(2.0 * M_PI * 1046.5 * t)) * expf(-3.5f * t);
                break;
            case MC_FX_COSMIC:
                /* Cosmic teleport warble */
                v *= (0.65f + 0.35f * sinf((float)(2.0 * M_PI * 62.0 * t)));
                break;
            default:
                if (variant == MC_VAR_ENCHANTED && i >= 3200) {
                    v += 0.28f * buf[i - 3200];
                }
                break;
        }
        /* Smooth fade in/out */
        float fade = 1.0f;
        if (i < 480) fade = (float)i / 480.0f;
        else if (i + 1440 > out_frames) fade = (float)(out_frames - i) / 1440.0f;
        v *= fade;
        if (v > 0.95f) v = 0.95f;
        if (v < -0.95f) v = -0.95f;
        buf[i] = v;
    }

    int16_t *stereo = (int16_t *)malloc(out_frames * 2 * sizeof(int16_t));
    if (!stereo) { free(buf); return -1; }
    for (size_t i = 0; i < out_frames; i++) {
        int16_t s = (int16_t)(buf[i] * 30000.0f);
        stereo[i * 2] = s;
        stereo[i * 2 + 1] = s;
    }
    int rc = mc_write_wav_stereo16(out_wav_path, stereo, out_frames, out_rate);
    free(stereo);
    free(buf);
    return rc;
}

/* ---------- Minimal WAV I/O ---------- */
static void put_u32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF); p[3] = (uint8_t)((v >> 24) & 0xFF);
}
static void put_u16le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static int write_wav_pcm16(const char *path, const int16_t *data, size_t nframes, int ch, int rate) {
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    uint32_t data_bytes = (uint32_t)(nframes * (size_t)ch * 2u);
    uint8_t hdr[44];
    memcpy(hdr, "RIFF", 4);
    put_u32le(hdr + 4, 36u + data_bytes);
    memcpy(hdr + 8, "WAVEfmt ", 8);
    put_u32le(hdr + 16, 16u);
    put_u16le(hdr + 20, 1u);
    put_u16le(hdr + 22, (uint16_t)ch);
    put_u32le(hdr + 24, (uint32_t)rate);
    put_u32le(hdr + 28, (uint32_t)(rate * ch * 2));
    put_u16le(hdr + 32, (uint16_t)(ch * 2));
    put_u16le(hdr + 34, 16u);
    memcpy(hdr + 36, "data", 4);
    put_u32le(hdr + 40, data_bytes);
    int ok = (fwrite(hdr, 1, 44, f) == 44 && fwrite(data, 1, data_bytes, f) == data_bytes);
    fclose(f);
    return ok ? 0 : -1;
}

int mc_write_wav_mono16(const char *path, const int16_t *samples, size_t nsamples, int rate) {
    return write_wav_pcm16(path, samples, nsamples, 1, rate);
}

int mc_write_wav_stereo16(const char *path, const int16_t *samples, size_t nframes, int rate) {
    return write_wav_pcm16(path, samples, nframes, 2, rate);
}

int mc_read_wav_mono16(const char *path, int16_t **out_pcm, size_t *out_samples, int *out_rate) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    uint8_t riff[12];
    if (fread(riff, 1, 12, f) != 12 || memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) {
        fclose(f);
        return -1;
    }
    int channels = 1, rate = 16000, bits = 16;
    uint8_t *raw = NULL;
    size_t raw_len = 0;
    while (!feof(f)) {
        uint8_t chdr[8];
        if (fread(chdr, 1, 8, f) != 8) break;
        uint32_t sz = (uint32_t)chdr[4] | ((uint32_t)chdr[5] << 8) | ((uint32_t)chdr[6] << 16) | ((uint32_t)chdr[7] << 24);
        if (memcmp(chdr, "fmt ", 4) == 0 && sz >= 16) {
            uint8_t fb[16];
            if (fread(fb, 1, 16, f) != 16) break;
            channels = fb[2] | (fb[3] << 8);
            rate = (int)((uint32_t)fb[4] | ((uint32_t)fb[5] << 8) | ((uint32_t)fb[6] << 16) | ((uint32_t)fb[7] << 24));
            bits = fb[14] | (fb[15] << 8);
            if (sz > 16) fseek(f, (long)(sz - 16), SEEK_CUR);
        } else if (memcmp(chdr, "data", 4) == 0) {
            long pos = ftell(f);
            fseek(f, 0, SEEK_END);
            long avail = ftell(f) - pos;
            fseek(f, pos, SEEK_SET);
            /* Handle Sogou stock WAV quirk where header data_size is 44 bytes larger than actual bytes! */
            raw_len = (avail > 0 && (size_t)avail < (size_t)sz) ? (size_t)avail : (size_t)sz;
            raw = (uint8_t *)malloc(raw_len);
            if (!raw) { fclose(f); return -1; }
            raw_len = fread(raw, 1, raw_len, f);
            break;
        } else {
            fseek(f, (long)(sz + (sz & 1u)), SEEK_CUR);
        }
    }
    fclose(f);
    if (!raw || bits != 16 || channels < 1) { free(raw); return -1; }
    size_t frames = raw_len / (size_t)(channels * 2);
    int16_t *mono = (int16_t *)malloc(frames * sizeof(int16_t));
    if (!mono) { free(raw); return -1; }
    const int16_t *src = (const int16_t *)raw;
    for (size_t i = 0; i < frames; i++) {
        int32_t sum = 0;
        for (int c = 0; c < channels; c++) sum += src[i * (size_t)channels + (size_t)c];
        mono[i] = (int16_t)(sum / channels);
    }
    free(raw);
    *out_pcm = mono;
    *out_samples = frames;
    *out_rate = rate;
    return 0;
}
