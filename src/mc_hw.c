#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "mc_hw.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifdef __linux__
#include <alsa/asoundlib.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/ioctl.h>
#endif

static bool g_sim = false;
static bool g_screen_on = true;
static int g_screen_brightness = 160; /* logical 0..255 */
static int g_max_brightness = 255;    /* dynamically read from /sys/class/backlight/backlight/max_brightness */
static volatile uint64_t g_vibr_off_ms = 0;
static uint64_t g_vibr_last_tap_ms = 0;
static volatile float g_speaker_env = 0.0f;
static volatile uint64_t g_last_sound_ms = 0;
static volatile McHwBtPcmFn g_bt_get_pcm_cb = NULL;
static volatile McHwBtErrFn g_bt_err_cb = NULL;

void mc_hw_set_bt_audio_cb(McHwBtPcmFn get_pcm_fn, McHwBtErrFn on_err_fn) {
    g_bt_get_pcm_cb = get_pcm_fn;
    g_bt_err_cb = on_err_fn;
}

uint64_t mc_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)(ts.tv_nsec / 1000000l);
}

#ifdef __linux__
static int g_fb_fd = -1;
static struct fb_fix_screeninfo g_fi;
static struct fb_var_screeninfo g_vi;
static int g_ev_fds[4] = { -1, -1, -1, -1 }; /* 0=touch, 1=pwr, 2=hp, 3=keys */
static int g_touch_x = 160, g_touch_y = 160;
static int g_touch_min_x = 0, g_touch_max_x = 319;
static int g_touch_min_y = 0, g_touch_max_y = 319;
static bool g_touch_down = false;
static bool g_touch_want_down = false;
static uint64_t g_pwr_down_ms = 0;
static bool g_pwr_long_fired = false;

/* Keycodes verified on E1 ZhiyinOS 1.2.3 adc-keys (overridable via env/config) */
static int g_kc_rec = 2;     /* KEY_1 */
static int g_kc_mark = 3;    /* KEY_2 */
static int g_kc_stop = 4;    /* KEY_3 */
static int g_kc_volup = 5;   /* KEY_4 */
static int g_kc_voldn = 6;   /* KEY_5 */

static snd_pcm_t *g_cap_pcm = NULL;

/* =========================================================================
 * UNIFIED SINGLE-ALSA 4-TRACK SOFTWARE MIXER (48kHz stereo, 512-frame = 10.6ms period)
 * Track 1: 8-voice zero-latency polyphonic synth (Note Block 0..3 + Woodfish/Bowl 4..5)
 * Track 2: 3-slot sequential WAV voice/SFX player
 * Track 3: AI voice 24kHz->48kHz jitter-buffered ring stream (340ms pre-buffer!)
 * Track 4: Non-blocking ffmpeg streaming decoder (Radio, Local Music, Local Stories)
 * Master : Real logarithmic software gain (0%..100%) applied across ALL 4 tracks!
 * ========================================================================= */
#define MIX_PERIOD_FRAMES 512
#define MIX_MAX_VOICES    8
#define STREAM_RING_CAP   144000u  /* 3.0 seconds @ 48kHz stereo */
#define STREAM_PREBUF     16320u   /* 340 ms jitter buffer watermark */
#define MEDIA_RING_CAP    96000u   /* 2.0 seconds @ 48kHz stereo */
#define MEDIA_PREBUF      14400u   /* 300 ms stream pre-buffer watermark */

typedef struct {
    bool active;
    int inst;        /* 0=Marimba, 1=Piano, 2=8bit, 3=Drum, 4=Woodfish, 5=Bowl */
    float freq;
    float vol;
    float phase;
    float phase2;
    float phase3;
    float age_sec;
    float dur_sec;
    float prev_wn;
    uint32_t rng;
} MixVoice;

static pthread_mutex_t g_mix_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  g_mix_cv = PTHREAD_COND_INITIALIZER;
static pthread_t       g_mix_th;
static bool            g_mix_th_ok = false;
static bool            g_mix_quit = false;

/* Real perceptual logarithmic master volume (fixes bypassed hw:0,0 ALSA softvol!) */
static float           g_master_target_gain = 0.218f; /* default 50% -> pow(0.5, 2.2) */
static float           g_master_cur_gain = 0.218f;

/* Track 1: Synth voices */
static MixVoice        g_voices[MIX_MAX_VOICES];

/* Track 2: 3-slot WAV queue (supports 48kHz or 24kHz, mono or stereo 16-bit PCM) */
static char            g_wav_q[3][256];
static int             g_wav_q_cnt = 0;
static FILE           *g_wav_fp = NULL;
static int             g_wav_ch = 2;
static uint32_t        g_wav_rate = 48000;
static uint32_t        g_wav_rem_frames = 0;
static float           g_wav_prev_l = 0.0f;
static float           g_wav_prev_r = 0.0f;
static bool            g_wav_has_prev = false;
static bool            g_wav_abort = false;
static volatile bool   g_play_busy = false;
static volatile uint64_t g_play_last_end_ms = 0;

/* Track 3: AI voice jitter-buffered ring buffer (48kHz stereo interleaved int16) */
static int16_t        *g_sring = NULL; /* STREAM_RING_CAP * 2 int16s */
static uint32_t        g_sring_rd = 0;
static uint32_t        g_sring_wr = 0;
static uint32_t        g_sring_cnt = 0;
static bool            g_stream_open = false;
static bool            g_stream_eof = false;
static bool            g_stream_playing = false;
static volatile bool   g_stream_active = false;

/* Track 4: Non-blocking ffmpeg streaming media decoder */
static int16_t        *g_mring = NULL; /* MEDIA_RING_CAP * 2 int16s */
static uint32_t        g_mring_rd = 0;
static uint32_t        g_mring_wr = 0;
static uint32_t        g_mring_cnt = 0;
static pthread_t       g_media_th;
static bool            g_media_th_ok = false;
static volatile pid_t  g_media_pid = -1;
static volatile int    g_media_pipe_fd = -1;
static volatile bool   g_media_abort = false;
static volatile bool   g_media_active = false;
static volatile bool   g_media_paused = false;
static volatile bool   g_media_buffering = false;
static volatile bool   g_media_error = false;
static volatile bool   g_media_ended = false;
static bool            g_media_eof = false;
static bool            g_media_started_audio = false;
static int             g_media_start_sec = 0;
static uint64_t        g_media_frames_played = 0;
static float           g_media_duck_gain = 1.0f;
static char            g_media_url[512];

static void write_proc_int(const char *path, int v) {
    if (g_sim) return;
    int fd = open(path, O_WRONLY);
    if (fd < 0) return;
    char buf[24];
    int n = snprintf(buf, sizeof(buf), "%d\n", v);
    if (n > 0) (void)write(fd, buf, (size_t)n);
    close(fd);
}

static const char *playback_dev_name(void) {
    const char *e = getenv("MC_PLAYBACK_DEV");
    return (e && e[0]) ? e : "hw:0,0";
}

static const char *capture_dev_name(void) {
    const char *e = getenv("MC_CAPTURE_DEV");
    return (e && e[0]) ? e : "hw:2,0";
}

static snd_pcm_t *open_alsa_playback_48k_s16(const char *bt_pcm, bool *out_using_bt) {
    snd_pcm_t *pcm = NULL;
    bool using_bt = false;
    if (out_using_bt) *out_using_bt = false;

    if (bt_pcm && bt_pcm[0]) {
        if (snd_pcm_open(&pcm, bt_pcm, SND_PCM_STREAM_PLAYBACK, 0) >= 0) {
            using_bt = true;
        } else {
            McHwBtErrFn err_cb = g_bt_err_cb;
            if (err_cb) err_cb();
            pcm = NULL;
        }
    }
    if (!pcm) {
        if (snd_pcm_open(&pcm, playback_dev_name(), SND_PCM_STREAM_PLAYBACK, 0) < 0) {
            if (snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, 0) < 0) return NULL;
        }
        using_bt = false;
    }

    snd_pcm_hw_params_t *hw = NULL;
    snd_pcm_hw_params_alloca(&hw);
    snd_pcm_hw_params_any(pcm, hw);
    snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(pcm, hw, SND_PCM_FORMAT_S16_LE);
    snd_pcm_hw_params_set_channels(pcm, hw, 2);
    unsigned int rate = 48000;
    snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, NULL);
    /* Bluetooth A2DP SBC benefits from generous 170ms ring to eliminate 2.4GHz crackles */
    snd_pcm_uframes_t period = using_bt ? 1024 : MIX_PERIOD_FRAMES;
    snd_pcm_uframes_t buffer = using_bt ? 8192 : (MIX_PERIOD_FRAMES * 6);
    snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, NULL);
    snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buffer);
    if (snd_pcm_hw_params(pcm, hw) < 0) {
        snd_pcm_close(pcm);
        if (using_bt) {
            McHwBtErrFn err_cb = g_bt_err_cb;
            if (err_cb) err_cb();
            return open_alsa_playback_48k_s16(NULL, out_using_bt);
        }
        return NULL;
    }
    snd_pcm_prepare(pcm);
    if (out_using_bt) *out_using_bt = using_bt;
    return pcm;
}

static bool mix_any_work_locked(void) {
    if (g_wav_fp != NULL || g_wav_q_cnt > 0) return true;
    if (g_stream_open || g_sring_cnt > 0) return true;
    if (g_media_active && !g_media_paused && (g_mring_cnt > 0 || !g_media_eof)) return true;
    for (int i = 0; i < MIX_MAX_VOICES; i++) {
        if (g_voices[i].active) return true;
    }
    return false;
}

static void wav_open_next_locked(void) {
    if (g_wav_fp) { fclose(g_wav_fp); g_wav_fp = NULL; }
    g_wav_rem_frames = 0;
    g_wav_has_prev = false;
    while (g_wav_q_cnt > 0) {
        char path[256];
        snprintf(path, sizeof(path), "%s", g_wav_q[0]);
        for (int i = 1; i < g_wav_q_cnt; i++) {
            snprintf(g_wav_q[i - 1], sizeof(g_wav_q[i - 1]), "%s", g_wav_q[i]);
        }
        g_wav_q_cnt--;
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        uint8_t riff[12];
        if (fread(riff, 1, 12, f) != 12 || memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) {
            fclose(f);
            continue;
        }
        int ch = 0, bits = 0, fmt_tag = 0;
        uint32_t rate = 0, data_bytes = 0;
        bool found_fmt = false, found_data = false;
        for (int ci = 0; ci < 16; ci++) {
            uint8_t chdr[8];
            if (fread(chdr, 1, 8, f) != 8) break;
            uint32_t csz = (uint32_t)chdr[4] | ((uint32_t)chdr[5] << 8) |
                           ((uint32_t)chdr[6] << 16) | ((uint32_t)chdr[7] << 24);
            if (memcmp(chdr, "fmt ", 4) == 0 && csz >= 16) {
                uint8_t fmt[16];
                if (fread(fmt, 1, 16, f) != 16) break;
                fmt_tag = fmt[0] | (fmt[1] << 8);
                ch = fmt[2] | (fmt[3] << 8);
                rate = (uint32_t)fmt[4] | ((uint32_t)fmt[5] << 8) |
                       ((uint32_t)fmt[6] << 16) | ((uint32_t)fmt[7] << 24);
                bits = fmt[14] | (fmt[15] << 8);
                found_fmt = true;
                long skip = (long)(csz - 16u + (csz & 1u));
                if (skip > 0 && fseek(f, skip, SEEK_CUR) != 0) break;
            } else if (memcmp(chdr, "data", 4) == 0) {
                data_bytes = csz;
                found_data = true;
                break;
            } else {
                long skip = (long)(csz + (csz & 1u));
                if (skip < 0 || fseek(f, skip, SEEK_CUR) != 0) break;
            }
        }
        if (!found_fmt || !found_data || fmt_tag != 1 || bits != 16 ||
            ch < 1 || ch > 2 || (rate != 48000u && rate != 24000u) ||
            data_bytes < (uint32_t)(ch * 2)) {
            fclose(f);
            continue;
        }
        g_wav_fp = f;
        g_wav_ch = ch;
        g_wav_rate = rate;
        g_wav_rem_frames = data_bytes / (uint32_t)(ch * 2);
        g_wav_prev_l = 0.0f;
        g_wav_prev_r = 0.0f;
        g_wav_has_prev = false;
        g_play_busy = true;
        return;
    }
    if (g_play_busy) {
        g_play_busy = false;
        g_play_last_end_ms = mc_now_ms();
    }
}

static float synth_step_voice(MixVoice *v) {
    const float sr = 48000.0f;
    const float dt = 1.0f / sr;
    float t = v->age_sec;
    v->age_sec += dt;
    if (v->age_sec >= v->dur_sec) {
        v->active = false;
        return 0.0f;
    }
    float out = 0.0f;
    float atk = (t < 0.0025f) ? (t / 0.0025f) : 1.0f;
    if (v->inst == 0) {
        /* MC Marimba / Wood Note Block */
        v->phase += v->freq * dt;
        v->phase2 += (v->freq * 3.98f) * dt;
        float env = atk * expf(-9.5f * t);
        float p1 = sinf(6.2831853f * v->phase);
        float p2 = sinf(6.2831853f * v->phase2) * expf(-24.0f * t) * 0.35f;
        out = (p1 + p2) * env;
    } else if (v->inst == 1) {
        /* Warm Harp / Piano */
        v->phase += v->freq * dt;
        v->phase2 += (v->freq * 2.0f) * dt;
        v->phase3 += (v->freq * 3.0f) * dt;
        float env = atk * expf(-4.8f * t);
        out = (0.62f * sinf(6.2831853f * v->phase) +
               0.26f * sinf(6.2831853f * v->phase2) * expf(-6.0f * t) +
               0.12f * sinf(6.2831853f * v->phase3) * expf(-11.0f * t)) * env;
    } else if (v->inst == 2) {
        /* 8-bit Pixel Chiptune */
        v->phase += v->freq * dt;
        float ph = v->phase - floorf(v->phase);
        float sq = (ph < 0.25f) ? 1.0f : -1.0f;
        float env = atk * expf(-6.8f * t);
        out = sq * env * 0.55f;
    } else if (v->inst == 3) {
        /* Real 8-Piece Acoustic Drum Kit (pad 0..7 passed via v->freq):
         * 0=Kick(底鼓)  1=Snare(军鼓)   2=ClosedHat(闭镲) 3=OpenHat(开镲)
         * 4=HighTom(高嗵) 5=FloorTom(低嗵) 6=Clap(拍手)     7=Crash(吊镲) */
        int pad = (int)(v->freq + 0.5f);
        if (pad < 0) pad = 0;
        if (pad > 7) pad = 7;
        v->rng = v->rng * 1664525u + 1013904223u;
        float wn = (float)((int32_t)v->rng) / 2147483648.0f;
        float hp = wn - 0.86f * v->prev_wn;
        v->prev_wn = wn;
        if (pad == 0) {
            /* Kick: deep punchy 155Hz->48Hz drop + crisp beater click */
            float f = 48.0f + 110.0f * expf(-38.0f * t);
            v->phase += f * dt;
            float sub = sinf(6.2831853f * v->phase) * expf(-11.5f * t);
            float click = wn * expf(-240.0f * t) * 0.45f;
            out = (sub * 1.15f + click) * atk;
        } else if (pad == 1) {
            /* Snare: 195Hz drum shell + snappy crisp snare wire buzz */
            float f = 175.0f + 55.0f * expf(-30.0f * t);
            v->phase += f * dt;
            float shell = sinf(6.2831853f * v->phase) * expf(-22.0f * t);
            float wire = (0.55f * hp + 0.45f * wn) * expf(-16.0f * t);
            out = (shell * 0.58f + wire * 0.82f) * atk;
        } else if (pad == 2) {
            /* Closed Hi-Hat: ultra-tight metallic tick */
            v->phase += 3420.0f * dt;
            v->phase2 += 5180.0f * dt;
            float sq1 = ((v->phase - floorf(v->phase)) < 0.5f) ? 1.0f : -1.0f;
            float sq2 = ((v->phase2 - floorf(v->phase2)) < 0.5f) ? 1.0f : -1.0f;
            float metal = 0.65f * hp + 0.18f * sq1 + 0.17f * sq2;
            out = metal * expf(-62.0f * t) * atk * 0.85f;
        } else if (pad == 3) {
            /* Open Hi-Hat: bright sustained metallic sizzle */
            v->phase += 3280.0f * dt;
            v->phase2 += 4910.0f * dt;
            v->phase3 += 6720.0f * dt;
            float sq = (((v->phase - floorf(v->phase)) < 0.5f) ? 1.0f : -1.0f) *
                       (((v->phase2 - floorf(v->phase2)) < 0.5f) ? 1.0f : -1.0f);
            float sh = sinf(6.2831853f * v->phase3);
            out = (0.62f * hp + 0.25f * sq + 0.13f * sh) * expf(-7.5f * t) * atk * 0.78f;
        } else if (pad == 4) {
            /* High Tom: resonant warm 255Hz->145Hz pitch bend */
            float f = 145.0f + 110.0f * expf(-16.0f * t);
            v->phase += f * dt;
            v->phase2 += (f * 1.58f) * dt;
            out = (0.82f * sinf(6.2831853f * v->phase) * expf(-10.5f * t) +
                   0.18f * sinf(6.2831853f * v->phase2) * expf(-22.0f * t)) * atk;
        } else if (pad == 5) {
            /* Floor Tom: deep 145Hz->76Hz rumble */
            float f = 76.0f + 70.0f * expf(-14.0f * t);
            v->phase += f * dt;
            v->phase2 += (f * 1.52f) * dt;
            out = (0.88f * sinf(6.2831853f * v->phase) * expf(-8.2f * t) +
                   0.16f * sinf(6.2831853f * v->phase2) * expf(-18.0f * t)) * atk * 1.05f;
        } else if (pad == 6) {
            /* Studio Handclap: 3 micro-slap bursts (0/11/22ms) + crisp room tail */
            float burst = expf(-190.0f * t);
            if (t >= 0.011f) burst += 0.9f * expf(-190.0f * (t - 0.011f));
            if (t >= 0.022f) burst += 1.0f * expf(-24.0f * (t - 0.022f));
            out = (0.72f * hp + 0.28f * wn) * burst * 0.85f;
        } else {
            /* Crash Cymbal: explosive bright wide-band shimmer */
            v->phase += 2760.0f * dt;
            v->phase2 += 4110.0f * dt;
            v->phase3 += 5890.0f * dt;
            float sq1 = ((v->phase - floorf(v->phase)) < 0.5f) ? 1.0f : -1.0f;
            float sq2 = ((v->phase2 - floorf(v->phase2)) < 0.5f) ? 1.0f : -1.0f;
            float sq3 = ((v->phase3 - floorf(v->phase3)) < 0.5f) ? 1.0f : -1.0f;
            float shimmer = 0.58f * hp + 0.16f * sq1 + 0.14f * sq2 + 0.12f * sq3;
            out = shimmer * expf(-3.6f * t) * atk * 0.82f;
        }
    } else if (v->inst == 4) {
        /* Crisp Hollow Temple Woodfish */
        v->phase += 615.0f * dt;
        v->phase2 += 1245.0f * dt;
        v->phase3 += 1920.0f * dt;
        v->rng = v->rng * 1664525u + 1013904223u;
        float wn = (float)((int32_t)v->rng) / 2147483648.0f;
        float body = 0.62f * sinf(6.2831853f * v->phase) * expf(-16.0f * t) +
                     0.34f * sinf(6.2831853f * v->phase2 + 0.4f) * expf(-26.0f * t) +
                     0.18f * sinf(6.2831853f * v->phase3 + 1.1f) * expf(-42.0f * t);
        float tap = wn * expf(-240.0f * t) * 0.30f;
        out = (body + tap) * atk;
    } else {
        /* Serene Singing Bowl with crisp mallet tap so rapid taps are always distinct */
        v->phase += 432.0f * dt;
        v->phase2 += 868.5f * dt;
        v->phase3 += 1728.0f * dt;
        float shim = 1.0f + 0.14f * sinf(6.2831853f * 3.8f * t);
        float b_atk = (t < 0.006f) ? (t / 0.006f) : 1.0f;
        float mallet = 0.24f * sinf(6.2831853f * v->phase3) * expf(-42.0f * t);
        out = (0.52f * sinf(6.2831853f * v->phase) * expf(-2.4f * t) +
               0.28f * sinf(6.2831853f * v->phase2) * expf(-3.6f * t) * shim +
               mallet) * b_atk;
    }
    return out * v->vol;
}

static void *mixer_thread_fn(void *arg) {
    (void)arg;
    snd_pcm_t *pcm = NULL;
    bool using_bt = false;
    uint32_t cur_bt_seq = 0;
    char bt_pcm[96];
    bt_pcm[0] = '\0';
    int idle_periods = 0;
    float mix_l[MIX_PERIOD_FRAMES];
    float mix_r[MIX_PERIOD_FRAMES];
    int16_t out_buf[MIX_PERIOD_FRAMES * 2];
    int16_t wav_in[MIX_PERIOD_FRAMES * 2];

    for (;;) {
        /* Hot-switch ALSA output between Bluetooth A2DP and built-in speaker via route_seq */
        McHwBtPcmFn bt_cb = g_bt_get_pcm_cb;
        if (bt_cb) {
            uint32_t new_seq = 0;
            bt_cb(bt_pcm, sizeof(bt_pcm), &new_seq);
            if (new_seq != cur_bt_seq) {
                cur_bt_seq = new_seq;
                if (pcm != NULL) {
                    snd_pcm_drop(pcm);
                    snd_pcm_close(pcm);
                    pcm = NULL;
                    using_bt = false;
                }
            }
        } else {
            bt_pcm[0] = '\0';
        }

        pthread_mutex_lock(&g_mix_mu);
        while (!g_mix_quit && pcm == NULL && !mix_any_work_locked()) {
            pthread_cond_wait(&g_mix_cv, &g_mix_mu);
        }
        if (g_mix_quit) {
            if (g_wav_fp) { fclose(g_wav_fp); g_wav_fp = NULL; }
            pthread_mutex_unlock(&g_mix_mu);
            break;
        }
        bool has_work = mix_any_work_locked();
        if (!has_work) {
            idle_periods++;
            if (pcm != NULL && idle_periods > 120) { /* ~1.25s silence -> close DAC cleanly */
                pthread_mutex_unlock(&g_mix_mu);
                snd_pcm_drain(pcm);
                snd_pcm_close(pcm);
                pcm = NULL;
                idle_periods = 0;
                continue;
            }
        } else {
            idle_periods = 0;
        }

        memset(mix_l, 0, sizeof(mix_l));
        memset(mix_r, 0, sizeof(mix_r));

        /* Track 4: Non-blocking ffmpeg media stream (Radio / Local Music / Local Stories) */
        if (g_media_active && !g_media_paused && g_mring != NULL) {
            if (!g_media_started_audio && (g_mring_cnt >= MEDIA_PREBUF || g_media_eof)) {
                g_media_started_audio = true;
                g_media_buffering = false;
            }
            if (g_media_started_audio) {
                float duck_target = (g_wav_fp != NULL || g_stream_active) ? 0.20f : 1.0f;
                uint32_t take = (g_mring_cnt < MIX_PERIOD_FRAMES) ? g_mring_cnt : MIX_PERIOD_FRAMES;
                for (uint32_t i = 0; i < take; i++) {
                    g_media_duck_gain += (duck_target - g_media_duck_gain) * 0.002f;
                    uint32_t pos = g_mring_rd * 2u;
                    mix_l[i] += ((float)g_mring[pos] / 32768.0f) * g_media_duck_gain;
                    mix_r[i] += ((float)g_mring[pos + 1u] / 32768.0f) * g_media_duck_gain;
                    g_mring_rd = (g_mring_rd + 1u) % MEDIA_RING_CAP;
                }
                g_mring_cnt -= take;
                g_media_frames_played += take;
                if (g_mring_cnt == 0) {
                    if (g_media_eof) {
                        g_media_active = false;
                        g_media_buffering = false;
                        if (!g_media_error && !g_media_abort) {
                            g_media_ended = true;
                        }
                    } else {
                        g_media_started_audio = false;
                        g_media_buffering = true;
                    }
                }
            }
        }

        /* Track 2: Sequential WAV voice/SFX player */
        if (g_wav_abort) {
            if (g_wav_fp) { fclose(g_wav_fp); g_wav_fp = NULL; }
            g_wav_abort = false;
            if (g_wav_q_cnt == 0 && g_play_busy) {
                g_play_busy = false;
                g_play_last_end_ms = mc_now_ms();
            }
        }
        if (g_wav_fp == NULL && g_wav_q_cnt > 0) {
            wav_open_next_locked();
        }
        if (g_wav_fp != NULL) {
            size_t want = (g_wav_rate == 24000u) ? (MIX_PERIOD_FRAMES / 2) : MIX_PERIOD_FRAMES;
            if (want > g_wav_rem_frames) want = g_wav_rem_frames;
            size_t got = (want > 0) ? fread(wav_in, (size_t)(g_wav_ch * 2), want, g_wav_fp) : 0;
            g_wav_rem_frames -= (uint32_t)got;
            if (g_wav_rate == 24000u) {
                for (size_t i = 0; i < got; i++) {
                    float l = (g_wav_ch == 1) ? ((float)wav_in[i] / 32768.0f) : ((float)wav_in[i * 2] / 32768.0f);
                    float r = (g_wav_ch == 1) ? l : ((float)wav_in[i * 2 + 1] / 32768.0f);
                    float ml = g_wav_has_prev ? (0.5f * (g_wav_prev_l + l)) : l;
                    float mr = g_wav_has_prev ? (0.5f * (g_wav_prev_r + r)) : r;
                    mix_l[i * 2]     += ml;
                    mix_r[i * 2]     += mr;
                    mix_l[i * 2 + 1] += l;
                    mix_r[i * 2 + 1] += r;
                    g_wav_prev_l = l;
                    g_wav_prev_r = r;
                    g_wav_has_prev = true;
                }
            } else {
                for (size_t i = 0; i < got; i++) {
                    float l = (g_wav_ch == 1) ? ((float)wav_in[i] / 32768.0f) : ((float)wav_in[i * 2] / 32768.0f);
                    float r = (g_wav_ch == 1) ? l : ((float)wav_in[i * 2 + 1] / 32768.0f);
                    mix_l[i] += l;
                    mix_r[i] += r;
                }
            }
            if (g_wav_rem_frames == 0 || got < want) {
                wav_open_next_locked();
            }
        }

        /* Track 3: AI voice jitter-buffered 48kHz ring stream (340ms pre-buffer!) */
        if (g_stream_open || g_sring_cnt > 0) {
            if (!g_stream_playing && (g_sring_cnt >= STREAM_PREBUF || g_stream_eof)) {
                g_stream_playing = true;
            }
            if (g_stream_playing && g_sring != NULL) {
                uint32_t take = (g_sring_cnt < MIX_PERIOD_FRAMES) ? g_sring_cnt : MIX_PERIOD_FRAMES;
                for (uint32_t i = 0; i < take; i++) {
                    uint32_t pos = g_sring_rd * 2u;
                    mix_l[i] += (float)g_sring[pos] / 32768.0f;
                    mix_r[i] += (float)g_sring[pos + 1u] / 32768.0f;
                    g_sring_rd = (g_sring_rd + 1u) % STREAM_RING_CAP;
                }
                g_sring_cnt -= take;
                if (g_sring_cnt == 0 && g_stream_eof) {
                    g_stream_open = false;
                    g_stream_playing = false;
                    g_stream_active = false;
                    g_play_last_end_ms = mc_now_ms();
                }
            }
        }

        /* Track 1: Zero-latency polyphonic Note Block / Woodfish synth */
        for (int v = 0; v < MIX_MAX_VOICES; v++) {
            if (!g_voices[v].active) continue;
            for (int i = 0; i < MIX_PERIOD_FRAMES; i++) {
                if (!g_voices[v].active) break;
                float s = synth_step_voice(&g_voices[v]);
                mix_l[i] += s;
                mix_r[i] += s;
            }
        }
        float master_target = g_master_target_gain;
        pthread_mutex_unlock(&g_mix_mu);

        /* Apply real perceptual master software volume + warm soft-saturation (zero Class-D OCP clipping!) */
        float sum_sq = 0.0f;
        for (int i = 0; i < MIX_PERIOD_FRAMES; i++) {
            g_master_cur_gain += (master_target - g_master_cur_gain) * 0.004f;
            float l = mix_l[i] * g_master_cur_gain;
            float r = mix_r[i] * g_master_cur_gain;
            float al = (l < 0.0f) ? -l : l;
            float ar = (r < 0.0f) ? -r : r;
            l = l / (1.0f + 0.45f * al);
            r = r / (1.0f + 0.45f * ar);
            if (l > 0.88f) l = 0.88f; else if (l < -0.88f) l = -0.88f;
            if (r > 0.88f) r = 0.88f; else if (r < -0.88f) r = -0.88f;
            sum_sq += l * l + r * r;
            out_buf[i * 2 + 0] = (int16_t)(l * 31000.0f);
            out_buf[i * 2 + 1] = (int16_t)(r * 31000.0f);
        }

        /* Track real-time speaker acoustic envelope (10.6ms period, ~160ms decay) + precise motor shutoff */
        float blk_rms = sqrtf(sum_sq / (float)(MIX_PERIOD_FRAMES * 2));
        float env = g_speaker_env * 0.90f;
        if (blk_rms > env) env = blk_rms;
        if (env < 0.0005f) env = 0.0f;
        g_speaker_env = env;
        uint64_t mnow = mc_now_ms();
        if (blk_rms > 0.0025f) g_last_sound_ms = mnow;
        if (g_vibr_off_ms > 0 && mnow >= g_vibr_off_ms) {
            g_vibr_off_ms = 0;
            write_proc_int("/proc/motor_vibr", 0);
        }

        if (pcm == NULL) {
            pcm = open_alsa_playback_48k_s16(bt_pcm, &using_bt);
            if (pcm == NULL) {
                struct timespec ts = { 0, 20000000 };
                nanosleep(&ts, NULL);
                continue;
            }
        }
        /* Robust full-period ALSA write loop (handles EPIPE, ESTRPIPE, EAGAIN & BT instant fallback!) */
        snd_pcm_uframes_t written = 0;
        int retries = 0;
        while (written < MIX_PERIOD_FRAMES && retries < 4) {
            snd_pcm_sframes_t wr = snd_pcm_writei(pcm, out_buf + written * 2u, MIX_PERIOD_FRAMES - written);
            if (wr > 0) {
                written += (snd_pcm_uframes_t)wr;
            } else if (wr == -EAGAIN) {
                retries++;
                struct timespec ts = { 0, 2000000 };
                nanosleep(&ts, NULL);
            } else if (wr == -EPIPE) {
                retries++;
                snd_pcm_prepare(pcm);
            } else if (wr == -ESTRPIPE) {
                retries++;
                while (snd_pcm_resume(pcm) == -EAGAIN) {
                    struct timespec ts = { 0, 5000000 };
                    nanosleep(&ts, NULL);
                }
                snd_pcm_prepare(pcm);
            } else {
                snd_pcm_drop(pcm);
                snd_pcm_close(pcm);
                pcm = NULL;
                if (using_bt) {
                    using_bt = false;
                    bt_pcm[0] = '\0';
                    McHwBtErrFn err_cb = g_bt_err_cb;
                    if (err_cb) err_cb();
                }
                break;
            }
        }
    }
    if (pcm != NULL) {
        snd_pcm_drop(pcm);
        snd_pcm_close(pcm);
    }
    return NULL;
}
#endif

int mc_hw_init(bool headless_sim) {
    g_sim = headless_sim;
    g_screen_on = true;
    g_max_brightness = 255;
    g_screen_brightness = 160;
#ifdef __linux__
    if (!g_sim) {
        g_fb_fd = open("/dev/fb0", O_RDWR);
        if (g_fb_fd >= 0) {
            if (ioctl(g_fb_fd, FBIOGET_FSCREENINFO, &g_fi) == 0 &&
                ioctl(g_fb_fd, FBIOGET_VSCREENINFO, &g_vi) == 0) {
                struct fb_var_screeninfo v = g_vi;
                v.xoffset = 0; v.yoffset = 0; v.activate = FB_ACTIVATE_NOW;
                (void)ioctl(g_fb_fd, FBIOPUT_VSCREENINFO, &v);
                (void)ioctl(g_fb_fd, FBIOBLANK, FB_BLANK_UNBLANK);
            }
        }
        FILE *mbf = fopen("/sys/class/backlight/backlight/max_brightness", "r");
        if (mbf) {
            int mb = 0;
            if (fscanf(mbf, "%d", &mb) == 1 && mb > 0) {
                g_max_brightness = mb;
            }
            fclose(mbf);
        }
        write_proc_int("/sys/class/backlight/backlight/brightness",
                       mc_hw_scale_brightness(160, g_max_brightness));
        const char *ev_paths[4] = {
            "/dev/input/event0", "/dev/input/event1", "/dev/input/event2", "/dev/input/event3"
        };
        for (int i = 0; i < 4; i++) {
            g_ev_fds[i] = open(ev_paths[i], O_RDONLY | O_NONBLOCK);
        }
        if (g_ev_fds[0] >= 0) {
            struct input_absinfo ai;
            if (ioctl(g_ev_fds[0], EVIOCGABS(ABS_MT_POSITION_X), &ai) == 0 && ai.maximum > ai.minimum) {
                g_touch_min_x = ai.minimum;
                g_touch_max_x = ai.maximum;
            } else if (ioctl(g_ev_fds[0], EVIOCGABS(ABS_X), &ai) == 0 && ai.maximum > ai.minimum) {
                g_touch_min_x = ai.minimum;
                g_touch_max_x = ai.maximum;
            }
            if (ioctl(g_ev_fds[0], EVIOCGABS(ABS_MT_POSITION_Y), &ai) == 0 && ai.maximum > ai.minimum) {
                g_touch_min_y = ai.minimum;
                g_touch_max_y = ai.maximum;
            } else if (ioctl(g_ev_fds[0], EVIOCGABS(ABS_Y), &ai) == 0 && ai.maximum > ai.minimum) {
                g_touch_min_y = ai.minimum;
                g_touch_max_y = ai.maximum;
            }
        }
        /* Optional keycode override via /userdata/mc-e1/keys.conf */
        FILE *kf = fopen("/userdata/mc-e1/keys.conf", "r");
        if (kf) {
            char line[128];
            while (fgets(line, sizeof(line), kf)) {
                int v;
                if (sscanf(line, "rec=%d", &v) == 1) g_kc_rec = v;
                else if (sscanf(line, "mark=%d", &v) == 1) g_kc_mark = v;
                else if (sscanf(line, "stop=%d", &v) == 1) g_kc_stop = v;
                else if (sscanf(line, "vol_up=%d", &v) == 1) g_kc_volup = v;
                else if (sscanf(line, "vol_down=%d", &v) == 1) g_kc_voldn = v;
            }
            fclose(kf);
        }
        /* Set clean hardware reference gain once so software master volume governs speaker + headphones */
        (void)system("amixer -c 0 sset 'Master' 100% >/dev/null 2>&1; "
                     "amixer -c 0 sset 'DAC HPOUT Left' 24 >/dev/null 2>&1; "
                     "amixer -c 0 sset 'DAC HPOUT Right' 24 >/dev/null 2>&1");
        g_sring = (int16_t *)calloc((size_t)STREAM_RING_CAP * 2u, sizeof(int16_t));
        g_mring = (int16_t *)calloc((size_t)MEDIA_RING_CAP * 2u, sizeof(int16_t));
        if (pthread_create(&g_mix_th, NULL, mixer_thread_fn, NULL) == 0) {
            g_mix_th_ok = true;
        }
    }
#endif
    return 0;
}

void mc_hw_shutdown(void) {
#ifdef __linux__
    mc_hw_media_stop();
    mc_hw_led_set(false, 0, 0);
    mc_hw_key_led(false);
    write_proc_int("/proc/motor_vibr", 0);
    mc_hw_cap_close();
    if (g_mix_th_ok) {
        pthread_mutex_lock(&g_mix_mu);
        g_mix_quit = true;
        g_wav_abort = true;
        g_stream_open = false;
        g_sring_cnt = 0;
        g_media_active = false;
        g_mring_cnt = 0;
        pthread_cond_signal(&g_mix_cv);
        pthread_mutex_unlock(&g_mix_mu);
        pthread_join(g_mix_th, NULL);
        g_mix_th_ok = false;
    }
    free(g_sring); g_sring = NULL;
    free(g_mring); g_mring = NULL;
    for (int i = 0; i < 4; i++) {
        if (g_ev_fds[i] >= 0) { close(g_ev_fds[i]); g_ev_fds[i] = -1; }
    }
    if (g_fb_fd >= 0) { close(g_fb_fd); g_fb_fd = -1; }
#endif
}

void mc_hw_present(const uint32_t *fb_320x320) {
#ifdef __linux__
    if (g_sim || g_fb_fd < 0 || !g_screen_on) return;
    size_t line_bytes = (g_fi.line_length >= MC_FB_W * 4) ? (size_t)g_fi.line_length : (size_t)(MC_FB_W * 4);
    if (line_bytes == MC_FB_W * 4) {
        (void)pwrite(g_fb_fd, fb_320x320, (size_t)(MC_FB_W * MC_FB_H * 4), 0);
    } else {
        for (int y = 0; y < MC_FB_H; y++) {
            (void)pwrite(g_fb_fd, fb_320x320 + y * MC_FB_W, MC_FB_W * 4, (off_t)(y * line_bytes));
        }
    }
#else
    (void)fb_320x320;
#endif
}

int mc_hw_scale_brightness(int logical_0_255, int max_brightness) {
    if (max_brightness <= 0) max_brightness = 255;
    if (logical_0_255 <= 0) return 0;
    if (logical_0_255 > 255) logical_0_255 = 255;
    int64_t scaled = ((int64_t)logical_0_255 * (int64_t)max_brightness + 127) / 255;
    if (scaled < 1) return 1;
    if (scaled > max_brightness) return max_brightness;
    return (int)scaled;
}

void mc_hw_set_screen(bool on, int brightness_0_255) {
    bool was_on = g_screen_on;
    g_screen_on = on;
    if (brightness_0_255 < 0) brightness_0_255 = 0;
    if (brightness_0_255 > 255) brightness_0_255 = 255;
    g_screen_brightness = on ? brightness_0_255 : 0;
#ifdef __linux__
    if (g_sim) return;
    int hw_val = on ? mc_hw_scale_brightness(brightness_0_255, g_max_brightness) : 0;
    write_proc_int("/sys/class/backlight/backlight/brightness", hw_val);
    if (g_fb_fd >= 0 && on != was_on) {
        (void)ioctl(g_fb_fd, FBIOBLANK, on ? FB_BLANK_UNBLANK : FB_BLANK_POWERDOWN);
    }
#else
    (void)was_on;
#endif
}

bool mc_hw_is_screen_on(void) {
    return g_screen_on;
}

int mc_hw_get_brightness(void) {
    return g_screen_brightness;
}

int mc_hw_get_max_brightness(void) {
    return g_max_brightness;
}

void mc_hw_led_set(bool on, int color_0_6, int pwm_0_255) {
#ifdef __linux__
    if (g_sim) return;
    if (!on) {
        write_proc_int("/proc/awled_enable", 0);
        return;
    }
    if (color_0_6 < 0) color_0_6 = 0;
    if (color_0_6 > 6) color_0_6 = 6;
    if (pwm_0_255 < 0) pwm_0_255 = 0;
    if (pwm_0_255 > 255) pwm_0_255 = 255;
    write_proc_int("/proc/awled_pwm", pwm_0_255);
    write_proc_int("/proc/awled_color", color_0_6);
    write_proc_int("/proc/awled_enable", 1);
#else
    (void)on; (void)color_0_6; (void)pwm_0_255;
#endif
}

void mc_hw_key_led(bool on) {
#ifdef __linux__
    write_proc_int("/proc/leds_gpio", on ? 1 : 0);
#else
    (void)on;
#endif
}

void mc_hw_vibrate_ms(int ms) {
    if (ms <= 0) return;
#ifdef __linux__
    if (g_sim) return;
    write_proc_int("/proc/motor_vibr", 1);
#endif
    g_vibr_off_ms = mc_now_ms() + (uint64_t)ms;
}

void mc_hw_vibrate_tap_ms(int ms) {
    if (ms <= 0) return;
    uint64_t now = mc_now_ms();
    /* Throttle rapid tap vibration (>=125ms gap) so motor never locks ON or droops speaker power! */
    if (g_vibr_last_tap_ms > 0 && now < g_vibr_last_tap_ms + 125u) return;
    g_vibr_last_tap_ms = now;
    mc_hw_vibrate_ms(ms);
}

void mc_hw_tick(uint64_t now_ms) {
    if (g_vibr_off_ms > 0 && now_ms >= g_vibr_off_ms) {
        g_vibr_off_ms = 0;
#ifdef __linux__
        write_proc_int("/proc/motor_vibr", 0);
#endif
    }
}

int mc_hw_poll_events(McEvent *out, int max_events, uint64_t now_ms) {
    int count = 0;
#ifdef __linux__
    if (g_sim) return 0;

    /* Check power long press (3000 ms) */
    if (g_pwr_down_ms > 0 && !g_pwr_long_fired && now_ms >= g_pwr_down_ms + 3000 && count < max_events) {
        g_pwr_long_fired = true;
        out[count++] = (McEvent){ .type = MC_EV_KEY_POWER_LONG };
    }

    for (int idx = 0; idx < 4 && count < max_events; idx++) {
        if (g_ev_fds[idx] < 0) continue;
        struct input_event ev;
        while (count < max_events && read(g_ev_fds[idx], &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
            if (idx == 0) {
                /* st1633i capacitive touch (wait for SYN_REPORT so X/Y are always fresh) */
                if (ev.type == EV_ABS) {
                    if (ev.code == ABS_MT_POSITION_X || ev.code == ABS_X) {
                        int span = g_touch_max_x - g_touch_min_x;
                        int px = (span > 0) ? ((ev.value - g_touch_min_x) * (MC_FB_W - 1)) / span : ev.value;
                        if (px < 0) px = 0;
                        if (px >= MC_FB_W) px = MC_FB_W - 1;
                        g_touch_x = px;
                    } else if (ev.code == ABS_MT_POSITION_Y || ev.code == ABS_Y) {
                        int span = g_touch_max_y - g_touch_min_y;
                        int py = (span > 0) ? ((ev.value - g_touch_min_y) * (MC_FB_H - 1)) / span : ev.value;
                        if (py < 0) py = 0;
                        if (py >= MC_FB_H) py = MC_FB_H - 1;
                        g_touch_y = py;
                    } else if (ev.code == ABS_MT_TRACKING_ID) {
                        g_touch_want_down = (ev.value >= 0);
                    }
                } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
                    g_touch_want_down = (ev.value != 0);
                } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                    if (g_touch_want_down && !g_touch_down) {
                        g_touch_down = true;
                        out[count++] = (McEvent){ .type = MC_EV_TOUCH_DOWN, .x = g_touch_x, .y = g_touch_y };
                    } else if (!g_touch_want_down && g_touch_down) {
                        g_touch_down = false;
                        out[count++] = (McEvent){ .type = MC_EV_TOUCH_UP, .x = g_touch_x, .y = g_touch_y };
                    }
                }
            } else if (idx == 1 && ev.type == EV_KEY) {
                if (ev.value == 1) {
                    g_pwr_down_ms = now_ms;
                    g_pwr_long_fired = false;
                } else if (ev.value == 0 && g_pwr_down_ms > 0) {
                    if (!g_pwr_long_fired) {
                        out[count++] = (McEvent){ .type = MC_EV_KEY_POWER_SHORT };
                    }
                    g_pwr_down_ms = 0;
                }
            } else if (idx == 2 && ev.type == EV_SW && ev.code == SW_HEADPHONE_INSERT) {
                out[count++] = (McEvent){ .type = MC_EV_HEADPHONE_CHANGE, .value = ev.value };
            } else if (idx == 3 && ev.type == EV_KEY) {
                if (ev.value == 2) continue; /* ignore auto-repeat */
                if (ev.code == g_kc_rec) {
                    out[count++] = (McEvent){ .type = ev.value ? MC_EV_KEY_REC_DOWN : MC_EV_KEY_REC_UP };
                } else if (ev.code == g_kc_mark) {
                    out[count++] = (McEvent){ .type = ev.value ? MC_EV_KEY_MARK_DOWN : MC_EV_KEY_MARK_UP };
                } else if (ev.code == g_kc_stop) {
                    out[count++] = (McEvent){ .type = ev.value ? MC_EV_KEY_STOP_DOWN : MC_EV_KEY_STOP_UP };
                } else if (ev.code == g_kc_volup && ev.value == 1) {
                    out[count++] = (McEvent){ .type = MC_EV_KEY_VOL_UP };
                } else if (ev.code == g_kc_voldn && ev.value == 1) {
                    out[count++] = (McEvent){ .type = MC_EV_KEY_VOL_DOWN };
                }
            }
        }
    }
#else
    (void)out; (void)max_events; (void)now_ms;
#endif
    return count;
}

void mc_hw_refresh_status(McHwStatus *st) {
    if (!st) return;
#ifdef __linux__
    if (g_sim) {
        st->battery_pct = 92;
        st->wifi_connected = true;
        snprintf(st->wifi_ip, sizeof(st->wifi_ip), "127.0.0.1");
        return;
    }
    FILE *f = fopen("/sys/class/power_supply/battery/capacity", "r");
    if (f) {
        int v = 100;
        if (fscanf(f, "%d", &v) == 1) st->battery_pct = v;
        fclose(f);
    }
    f = fopen("/sys/class/power_supply/battery/status", "r");
    if (f) {
        char buf[32] = {0};
        if (fgets(buf, sizeof(buf), f)) {
            st->charging = (strncmp(buf, "Charging", 8) == 0);
        }
        fclose(f);
    }
    st->wifi_connected = false;
    st->wifi_ip[0] = '\0';
    st->wifi_ssid[0] = '\0';
    struct ifaddrs *ifaddr = NULL;
    if (getifaddrs(&ifaddr) == 0) {
        for (struct ifaddrs *ifa = ifaddr; ifa; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
            if (strcmp(ifa->ifa_name, "wlan0") == 0) {
                struct sockaddr_in *sa = (struct sockaddr_in *)ifa->ifa_addr;
                inet_ntop(AF_INET, &sa->sin_addr, st->wifi_ip, sizeof(st->wifi_ip));
                st->wifi_connected = true;
                break;
            }
        }
        freeifaddrs(ifaddr);
    }
    if (st->wifi_connected) {
        FILE *wp = popen("/usr/sbin/wpa_cli -i wlan0 status 2>/dev/null", "r");
        if (wp) {
            char line[160];
            while (fgets(line, sizeof(line), wp)) {
                if (strncmp(line, "ssid=", 5) == 0) {
                    size_t n = strlen(line + 5);
                    while (n > 0 && (line[5 + n - 1] == '\n' || line[5 + n - 1] == '\r')) n--;
                    if (n >= sizeof(st->wifi_ssid)) n = sizeof(st->wifi_ssid) - 1;
                    memcpy(st->wifi_ssid, line + 5, n);
                    st->wifi_ssid[n] = '\0';
                    break;
                }
            }
            pclose(wp);
        }
    }
#else
    st->battery_pct = 95;
    st->wifi_connected = true;
    snprintf(st->wifi_ip, sizeof(st->wifi_ip), "192.168.1.42");
    snprintf(st->wifi_ssid, sizeof(st->wifi_ssid), "Home_WiFi");
#endif
}

int mc_hw_wifi_list_saved(McWifiNet *out, int max_nets, char *cur_ssid, size_t cur_sz) {
    if (cur_ssid && cur_sz > 0) cur_ssid[0] = '\0';
    if (!out || max_nets <= 0) return 0;
#ifdef __linux__
    if (g_sim) {
        if (cur_ssid && cur_sz > 0) snprintf(cur_ssid, cur_sz, "Home_WiFi");
        out[0].net_id = 0; snprintf(out[0].ssid, sizeof(out[0].ssid), "Home_WiFi"); out[0].active = true;
        if (max_nets > 1) {
            out[1].net_id = 1; snprintf(out[1].ssid, sizeof(out[1].ssid), "Guest_WiFi"); out[1].active = false;
            return 2;
        }
        return 1;
    }
    int cnt = 0;
    FILE *fp = popen("/usr/sbin/wpa_cli -i wlan0 list_networks 2>/dev/null", "r");
    if (fp) {
        char line[256];
        int row = 0;
        while (fgets(line, sizeof(line), fp) && cnt < max_nets) {
            row++;
            if (row == 1) continue; /* header */
            char *t1 = strchr(line, '\t');
            if (!t1) continue;
            *t1 = '\0';
            char *ssid = t1 + 1;
            char *t2 = strchr(ssid, '\t');
            char *flags = NULL;
            if (t2) {
                *t2 = '\0';
                char *t3 = strchr(t2 + 1, '\t');
                if (t3) flags = t3 + 1;
            }
            if (!ssid[0]) continue;
            out[cnt].net_id = atoi(line);
            snprintf(out[cnt].ssid, sizeof(out[cnt].ssid), "%.63s", ssid);
            out[cnt].active = (flags && strstr(flags, "CURRENT") != NULL);
            if (out[cnt].active && cur_ssid && cur_sz > 0) {
                snprintf(cur_ssid, cur_sz, "%s", out[cnt].ssid);
            }
            cnt++;
        }
        pclose(fp);
    }
    return cnt;
#else
    if (cur_ssid && cur_sz > 0) snprintf(cur_ssid, cur_sz, "Home_WiFi");
    out[0].net_id = 0; snprintf(out[0].ssid, sizeof(out[0].ssid), "Home_WiFi"); out[0].active = true;
    if (max_nets > 1) {
        out[1].net_id = 1; snprintf(out[1].ssid, sizeof(out[1].ssid), "Guest_WiFi"); out[1].active = false;
        return 2;
    }
    return 1;
#endif
}

int mc_hw_wifi_select(int net_id) {
#ifdef __linux__
    if (g_sim || net_id < 0 || net_id > 64) return 0;
    char cmd[256];
    snprintf(cmd, sizeof(cmd),
             "/usr/sbin/wpa_cli -i wlan0 select_network %d >/dev/null 2>&1; "
             "/usr/sbin/wpa_cli -i wlan0 save_config >/dev/null 2>&1; "
             "(/sbin/udhcpc -i wlan0 -n -q -t 6 >/dev/null 2>&1 &)",
             net_id);
    return system(cmd);
#else
    (void)net_id;
    return 0;
#endif
}

int mc_hw_wifi_set_enabled(bool enabled) {
#ifdef __linux__
    if (g_sim) return 0;
    if (!enabled) {
        return system("/usr/sbin/wpa_cli -i wlan0 disconnect >/dev/null 2>&1; "
                      "/sbin/ifconfig wlan0 0.0.0.0 >/dev/null 2>&1");
    }
    return system("/usr/sbin/wpa_cli -i wlan0 reconnect >/dev/null 2>&1; "
                  "(/sbin/udhcpc -i wlan0 -n -q -t 6 >/dev/null 2>&1 &)");
#else
    (void)enabled;
    return 0;
#endif
}

/* ---------- Async Safe Wi-Fi Scanner & New-Network Connector (Zero Shell Injection!) ---------- */
static pthread_mutex_t g_wop_mu = PTHREAD_MUTEX_INITIALIZER;
static McWifiOpState g_wop_state = MC_WOP_IDLE;
static char g_wop_msg[64] = "";
static McWifiScanItem g_wop_scan[MC_MAX_WIFI_SCAN];
static int g_wop_scan_cnt = 0;

#ifdef __linux__
static int exec_capture(const char *prog, char *const argv[], char *out, size_t out_sz) {
    if (out && out_sz > 0) out[0] = '\0';
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]); close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        int dn = open("/dev/null", O_WRONLY);
        if (dn >= 0) { dup2(dn, STDERR_FILENO); close(dn); }
        close(pfd[1]);
        execv(prog, argv);
        _exit(127);
    }
    close(pfd[1]);
    size_t used = 0;
    char drain[256];
    for (;;) {
        ssize_t n = read(pfd[0], (out && used + 1 < out_sz) ? (out + used) : drain,
                         (out && used + 1 < out_sz) ? (out_sz - 1 - used) : sizeof(drain));
        if (n <= 0) break;
        if (out && used + 1 < out_sz) used += (size_t)n;
    }
    if (out && out_sz > 0) out[used] = '\0';
    close(pfd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Decode wpa_cli scan_results \xNN escapes back to real UTF-8 SSIDs */
static void unescape_wpa_ssid(const char *src, char *dst, size_t dst_sz) {
    size_t j = 0;
    for (size_t i = 0; src[i] && j + 1 < dst_sz; ) {
        if (src[i] == '\\' && src[i + 1] == 'x' &&
            hex_nibble(src[i + 2]) >= 0 && hex_nibble(src[i + 3]) >= 0) {
            int b = (hex_nibble(src[i + 2]) << 4) | hex_nibble(src[i + 3]);
            if (b != 0) dst[j++] = (char)b;
            i += 4;
        } else if (src[i] == '\\' && src[i + 1]) {
            dst[j++] = src[i + 1];
            i += 2;
        } else {
            dst[j++] = src[i++];
        }
    }
    dst[j] = '\0';
}

static int scan_item_cmp(const void *a, const void *b) {
    const McWifiScanItem *ia = (const McWifiScanItem *)a;
    const McWifiScanItem *ib = (const McWifiScanItem *)b;
    return ib->rssi - ia->rssi; /* Stronger signal first */
}

static void *wifi_scan_thread_fn(void *arg) {
    (void)arg;
    char dummy[64];
    char *av_scan[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "scan", NULL };
    (void)exec_capture("/usr/sbin/wpa_cli", av_scan, dummy, sizeof(dummy));
    struct timespec ts = { 2, 200000000 }; /* 2.2s scan dwell */
    nanosleep(&ts, NULL);

    char *buf = (char *)malloc(16384);
    McWifiScanItem items[MC_MAX_WIFI_SCAN];
    int cnt = 0;
    if (buf) {
        char *av_res[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "scan_results", NULL };
        (void)exec_capture("/usr/sbin/wpa_cli", av_res, buf, 16384);

        McWifiNet saved[MC_MAX_WIFI_NETS];
        int nsaved = mc_hw_wifi_list_saved(saved, MC_MAX_WIFI_NETS, NULL, 0);

        char *line = buf;
        int row = 0;
        while (line && *line) {
            char *nl = strchr(line, '\n');
            if (nl) *nl = '\0';
            size_t ll = strlen(line);
            if (ll > 0 && line[ll - 1] == '\r') line[--ll] = '\0';
            row++;
            if (row > 1) {
                /* Format: bssid \t freq \t signal \t flags \t ssid */
                char *t1 = strchr(line, '\t');
                char *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
                char *t3 = t2 ? strchr(t2 + 1, '\t') : NULL;
                char *t4 = t3 ? strchr(t3 + 1, '\t') : NULL;
                if (t2 && t3 && t4) {
                    int rssi = atoi(t2 + 1);
                    *t4 = '\0';
                    const char *flags = t3 + 1;
                    char ssid[64];
                    unescape_wpa_ssid(t4 + 1, ssid, sizeof(ssid));
                    if (ssid[0]) {
                        bool secured = (strstr(flags, "WPA") != NULL || strstr(flags, "WEP") != NULL);
                        int dup_idx = -1;
                        for (int k = 0; k < cnt; k++) {
                            if (strcmp(items[k].ssid, ssid) == 0) { dup_idx = k; break; }
                        }
                        if (dup_idx >= 0) {
                            if (rssi > items[dup_idx].rssi) items[dup_idx].rssi = rssi;
                        } else if (cnt < MC_MAX_WIFI_SCAN) {
                            snprintf(items[cnt].ssid, sizeof(items[cnt].ssid), "%s", ssid);
                            items[cnt].rssi = rssi;
                            items[cnt].secured = secured;
                            items[cnt].saved_net_id = -1;
                            for (int s = 0; s < nsaved; s++) {
                                if (strcmp(saved[s].ssid, ssid) == 0) {
                                    items[cnt].saved_net_id = saved[s].net_id;
                                    break;
                                }
                            }
                            cnt++;
                        }
                    }
                }
            }
            line = nl ? (nl + 1) : NULL;
        }
        free(buf);
    }
    if (cnt > 1) qsort(items, (size_t)cnt, sizeof(McWifiScanItem), scan_item_cmp);

    pthread_mutex_lock(&g_wop_mu);
    g_wop_scan_cnt = cnt;
    if (cnt > 0) memcpy(g_wop_scan, items, (size_t)cnt * sizeof(McWifiScanItem));
    g_wop_state = MC_WOP_IDLE;
    g_wop_msg[0] = '\0';
    pthread_mutex_unlock(&g_wop_mu);
    return NULL;
}

typedef struct {
    char ssid[64];
    char pass[72];
} WifiConnArg;

static void *wifi_connect_thread_fn(void *arg) {
    WifiConnArg *a = (WifiConnArg *)arg;
    char ssid[64], pass[72];
    snprintf(ssid, sizeof(ssid), "%s", a->ssid);
    snprintf(pass, sizeof(pass), "%s", a->pass);
    free(a);

    char resp[512];
    /* Reuse existing net_id if SSID already saved, otherwise add_network */
    McWifiNet saved[MC_MAX_WIFI_NETS];
    int nsaved = mc_hw_wifi_list_saved(saved, MC_MAX_WIFI_NETS, NULL, 0);
    int nid = -1;
    bool reused = false;
    for (int i = 0; i < nsaved; i++) {
        if (strcmp(saved[i].ssid, ssid) == 0) {
            nid = saved[i].net_id;
            reused = true;
            break;
        }
    }
    if (nid < 0) {
        char *av_add[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "add_network", NULL };
        (void)exec_capture("/usr/sbin/wpa_cli", av_add, resp, sizeof(resp));
        if (isdigit((unsigned char)resp[0])) nid = atoi(resp);
    }
    if (nid < 0) {
        pthread_mutex_lock(&g_wop_mu);
        g_wop_state = MC_WOP_FAIL;
        snprintf(g_wop_msg, sizeof(g_wop_msg), "添加网络失败");
        pthread_mutex_unlock(&g_wop_mu);
        return NULL;
    }

    char nid_s[16];
    snprintf(nid_s, sizeof(nid_s), "%d", nid);

    /* Hex-encode UTF-8 SSID so spaces, quotes, and Chinese SSIDs work with zero escaping! */
    char hex_ssid[140];
    static const char LHEX[] = "0123456789abcdef";
    size_t slen = strlen(ssid);
    if (slen > 63) slen = 63;
    for (size_t i = 0; i < slen; i++) {
        unsigned char c = (unsigned char)ssid[i];
        hex_ssid[i * 2]     = LHEX[(c >> 4) & 0xF];
        hex_ssid[i * 2 + 1] = LHEX[c & 0xF];
    }
    hex_ssid[slen * 2] = '\0';

    char *av_ssid[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "set_network", nid_s, "ssid", hex_ssid, NULL };
    (void)exec_capture("/usr/sbin/wpa_cli", av_ssid, resp, sizeof(resp));
    char *av_scan[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "set_network", nid_s, "scan_ssid", "1", NULL };
    (void)exec_capture("/usr/sbin/wpa_cli", av_scan, resp, sizeof(resp));

    bool cred_ok = false;
    if (!pass[0]) {
        char *av_open[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "set_network", nid_s, "key_mgmt", "NONE", NULL };
        (void)exec_capture("/usr/sbin/wpa_cli", av_open, resp, sizeof(resp));
        cred_ok = (strstr(resp, "OK") != NULL);
    } else {
        /* Quote & escape backslash/double-quote directly for wpa_supplicant ctrl interface */
        char qpass[160];
        size_t qi = 0;
        qpass[qi++] = '"';
        for (size_t i = 0; pass[i] && qi + 3 < sizeof(qpass); i++) {
            if (pass[i] == '"' || pass[i] == '\\') qpass[qi++] = '\\';
            qpass[qi++] = pass[i];
        }
        qpass[qi++] = '"';
        qpass[qi] = '\0';
        char *av_km[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "set_network", nid_s, "key_mgmt", "WPA-PSK", NULL };
        (void)exec_capture("/usr/sbin/wpa_cli", av_km, resp, sizeof(resp));
        char *av_psk[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "set_network", nid_s, "psk", qpass, NULL };
        (void)exec_capture("/usr/sbin/wpa_cli", av_psk, resp, sizeof(resp));
        cred_ok = (strstr(resp, "OK") != NULL);
    }
    if (!cred_ok) {
        if (!reused) {
            char *av_rm[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "remove_network", nid_s, NULL };
            (void)exec_capture("/usr/sbin/wpa_cli", av_rm, resp, sizeof(resp));
        }
        pthread_mutex_lock(&g_wop_mu);
        g_wop_state = MC_WOP_FAIL;
        snprintf(g_wop_msg, sizeof(g_wop_msg), "密码需至少8位");
        pthread_mutex_unlock(&g_wop_mu);
        return NULL;
    }

    char *av_disc[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "disconnect", NULL };
    char *av_z[]    = { "/sbin/ifconfig", "wlan0", "0.0.0.0", NULL };
    char *av_en[]   = { "/usr/sbin/wpa_cli", "-i", "wlan0", "enable_network", nid_s, NULL };
    char *av_sel[]  = { "/usr/sbin/wpa_cli", "-i", "wlan0", "select_network", nid_s, NULL };
    char *av_rec[]  = { "/usr/sbin/wpa_cli", "-i", "wlan0", "reconnect", NULL };
    (void)exec_capture("/usr/sbin/wpa_cli", av_disc, resp, sizeof(resp));
    (void)exec_capture("/sbin/ifconfig", av_z, resp, sizeof(resp));
    (void)exec_capture("/usr/sbin/wpa_cli", av_en, resp, sizeof(resp));
    (void)exec_capture("/usr/sbin/wpa_cli", av_sel, resp, sizeof(resp));
    (void)exec_capture("/usr/sbin/wpa_cli", av_rec, resp, sizeof(resp));

    bool associated = false;
    for (int it = 0; it < 22; it++) {
        struct timespec ts = { 0, 600000000 }; /* 600ms */
        nanosleep(&ts, NULL);
        char *av_st[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "status", NULL };
        (void)exec_capture("/usr/sbin/wpa_cli", av_st, resp, sizeof(resp));
        if (strstr(resp, "wpa_state=COMPLETED") != NULL) {
            associated = true;
            break;
        }
    }

    bool got_ip = false;
    if (associated) {
        char *av_dh[] = { "/sbin/udhcpc", "-i", "wlan0", "-n", "-q", "-t", "6", NULL };
        (void)exec_capture("/sbin/udhcpc", av_dh, resp, sizeof(resp));
        McHwStatus chk;
        memset(&chk, 0, sizeof(chk));
        mc_hw_refresh_status(&chk);
        got_ip = chk.wifi_connected;
    }

    if (associated && got_ip) {
        char *av_sv[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "save_config", NULL };
        (void)exec_capture("/usr/sbin/wpa_cli", av_sv, resp, sizeof(resp));
        pthread_mutex_lock(&g_wop_mu);
        g_wop_state = MC_WOP_OK;
        snprintf(g_wop_msg, sizeof(g_wop_msg), "连接成功!");
        pthread_mutex_unlock(&g_wop_mu);
    } else {
        if (!reused) {
            char *av_rm[] = { "/usr/sbin/wpa_cli", "-i", "wlan0", "remove_network", nid_s, NULL };
            (void)exec_capture("/usr/sbin/wpa_cli", av_rm, resp, sizeof(resp));
        }
        pthread_mutex_lock(&g_wop_mu);
        g_wop_state = MC_WOP_FAIL;
        snprintf(g_wop_msg, sizeof(g_wop_msg), associated ? "获取IP失败" : "连接失败 查密码");
        pthread_mutex_unlock(&g_wop_mu);
    }
    return NULL;
}
#endif

void mc_hw_wifi_start_scan(void) {
    pthread_mutex_lock(&g_wop_mu);
    if (g_wop_state == MC_WOP_SCANNING || g_wop_state == MC_WOP_CONNECTING) {
        pthread_mutex_unlock(&g_wop_mu);
        return;
    }
    g_wop_state = MC_WOP_SCANNING;
    snprintf(g_wop_msg, sizeof(g_wop_msg), "正在搜索...");
    pthread_mutex_unlock(&g_wop_mu);
#ifdef __linux__
    if (g_sim) {
        pthread_mutex_lock(&g_wop_mu);
        g_wop_scan_cnt = 4;
        g_wop_scan[0] = (McWifiScanItem){ .ssid = "Home_WiFi", .rssi = -44, .secured = true,  .saved_net_id = 0 };
        g_wop_scan[1] = (McWifiScanItem){ .ssid = "Phone_Hotspot",   .rssi = -52, .secured = true,  .saved_net_id = -1 };
        g_wop_scan[2] = (McWifiScanItem){ .ssid = "Coffee_Guest", .rssi = -65, .secured = false, .saved_net_id = -1 };
        g_wop_scan[3] = (McWifiScanItem){ .ssid = "CU_Aexk",      .rssi = -76, .secured = true,  .saved_net_id = -1 };
        g_wop_state = MC_WOP_IDLE;
        g_wop_msg[0] = '\0';
        pthread_mutex_unlock(&g_wop_mu);
        return;
    }
    pthread_t th;
    if (pthread_create(&th, NULL, wifi_scan_thread_fn, NULL) == 0) {
        pthread_detach(th);
    } else {
        pthread_mutex_lock(&g_wop_mu);
        g_wop_state = MC_WOP_FAIL;
        snprintf(g_wop_msg, sizeof(g_wop_msg), "搜索启动失败");
        pthread_mutex_unlock(&g_wop_mu);
    }
#else
    pthread_mutex_lock(&g_wop_mu);
    g_wop_scan_cnt = 4;
    g_wop_scan[0] = (McWifiScanItem){ .ssid = "Home_WiFi", .rssi = -44, .secured = true,  .saved_net_id = 0 };
    g_wop_scan[1] = (McWifiScanItem){ .ssid = "Phone_Hotspot",   .rssi = -52, .secured = true,  .saved_net_id = -1 };
    g_wop_scan[2] = (McWifiScanItem){ .ssid = "Coffee_Guest", .rssi = -65, .secured = false, .saved_net_id = -1 };
    g_wop_scan[3] = (McWifiScanItem){ .ssid = "CU_Aexk",      .rssi = -76, .secured = true,  .saved_net_id = -1 };
    g_wop_state = MC_WOP_IDLE;
    g_wop_msg[0] = '\0';
    pthread_mutex_unlock(&g_wop_mu);
#endif
}

void mc_hw_wifi_connect_new(const char *ssid, const char *pass) {
    if (!ssid || !ssid[0]) return;
    pthread_mutex_lock(&g_wop_mu);
    if (g_wop_state == MC_WOP_CONNECTING) {
        pthread_mutex_unlock(&g_wop_mu);
        return;
    }
    g_wop_state = MC_WOP_CONNECTING;
    snprintf(g_wop_msg, sizeof(g_wop_msg), "正在连接...");
    pthread_mutex_unlock(&g_wop_mu);
#ifdef __linux__
    if (g_sim) {
        pthread_mutex_lock(&g_wop_mu);
        g_wop_state = MC_WOP_OK;
        snprintf(g_wop_msg, sizeof(g_wop_msg), "连接成功!");
        pthread_mutex_unlock(&g_wop_mu);
        return;
    }
    WifiConnArg *a = (WifiConnArg *)calloc(1, sizeof(WifiConnArg));
    if (!a) return;
    snprintf(a->ssid, sizeof(a->ssid), "%s", ssid);
    if (pass) snprintf(a->pass, sizeof(a->pass), "%s", pass);
    pthread_t th;
    if (pthread_create(&th, NULL, wifi_connect_thread_fn, a) == 0) {
        pthread_detach(th);
    } else {
        free(a);
        pthread_mutex_lock(&g_wop_mu);
        g_wop_state = MC_WOP_FAIL;
        snprintf(g_wop_msg, sizeof(g_wop_msg), "连接启动失败");
        pthread_mutex_unlock(&g_wop_mu);
    }
#else
    (void)pass;
    pthread_mutex_lock(&g_wop_mu);
    g_wop_state = MC_WOP_OK;
    snprintf(g_wop_msg, sizeof(g_wop_msg), "连接成功!");
    pthread_mutex_unlock(&g_wop_mu);
#endif
}

McWifiOpState mc_hw_wifi_get_op(char *msg_out, size_t msg_sz, McWifiScanItem *scan_out, int max_scan, int *scan_cnt_out) {
    pthread_mutex_lock(&g_wop_mu);
    McWifiOpState st = g_wop_state;
    if (msg_out && msg_sz > 0) snprintf(msg_out, msg_sz, "%s", g_wop_msg);
    if (scan_out && max_scan > 0 && scan_cnt_out) {
        int n = (g_wop_scan_cnt < max_scan) ? g_wop_scan_cnt : max_scan;
        if (n > 0) memcpy(scan_out, g_wop_scan, (size_t)n * sizeof(McWifiScanItem));
        *scan_cnt_out = n;
    }
    pthread_mutex_unlock(&g_wop_mu);
    return st;
}

void mc_hw_wifi_clear_op_status(void) {
    pthread_mutex_lock(&g_wop_mu);
    if (g_wop_state == MC_WOP_OK || g_wop_state == MC_WOP_FAIL) {
        g_wop_state = MC_WOP_IDLE;
        g_wop_msg[0] = '\0';
    }
    pthread_mutex_unlock(&g_wop_mu);
}

void mc_hw_set_volume(int pct, McHwStatus *st) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    if (st) st->volume_pct = pct;
#ifdef __linux__
    /* Perceptual logarithmic curve: 0%=silent, 10%=-44dB whisper, 50%=-13dB comfy, 80%=-4.3dB loud */
    float gain = (pct <= 0) ? 0.0f : (float)pow((double)pct / 100.0, 2.2);
    pthread_mutex_lock(&g_mix_mu);
    g_master_target_gain = gain;
    pthread_mutex_unlock(&g_mix_mu);
#endif
}

void mc_hw_poweroff_device(void) {
#ifdef __linux__
    if (g_sim) return;
    mc_hw_shutdown();
    write_proc_int("/proc/simplae_panel", 0);
    sync();
    (void)system("/sbin/poweroff");
#endif
}

void mc_hw_play_wav_seq3(const char *w1, const char *w2, const char *w3) {
    const char *q[3] = { NULL, NULL, NULL };
    int nq = 0;
    if (w1 && w1[0]) q[nq++] = w1;
    if (w2 && w2[0]) q[nq++] = w2;
    if (w3 && w3[0]) q[nq++] = w3;
    if (nq == 0) return;
#ifdef __linux__
    if (g_sim || !g_mix_th_ok) return;
    pthread_mutex_lock(&g_mix_mu);
    g_wav_abort = true;
    g_wav_q_cnt = nq;
    for (int i = 0; i < nq; i++) {
        snprintf(g_wav_q[i], sizeof(g_wav_q[i]), "%s", q[i]);
    }
    g_play_busy = true;
    pthread_cond_signal(&g_mix_cv);
    pthread_mutex_unlock(&g_mix_mu);
#else
    if (!g_sim) {
        pid_t pid = fork();
        if (pid == 0) {
            execlp("afplay", "afplay", q[0], (char *)NULL);
            _exit(0);
        }
    }
#endif
}

void mc_hw_play_wav_seq(const char *first_wav, const char *second_wav) {
    mc_hw_play_wav_seq3(first_wav, second_wav, NULL);
}

void mc_hw_play_wav(const char *wav_path) {
    mc_hw_play_wav_seq3(wav_path, NULL, NULL);
}

void mc_hw_play_stop(void) {
#ifdef __linux__
    if (g_sim || !g_mix_th_ok) return;
    pthread_mutex_lock(&g_mix_mu);
    g_wav_abort = true;
    g_wav_q_cnt = 0;
    pthread_mutex_unlock(&g_mix_mu);
#endif
}

bool mc_hw_is_playing(void) {
#ifdef __linux__
    return g_play_busy || g_stream_active;
#else
    return false;
#endif
}

uint64_t mc_hw_last_play_end_ms(void) {
#ifdef __linux__
    return g_play_last_end_ms;
#else
    return 0;
#endif
}

float mc_hw_speaker_env(void) {
    return g_speaker_env;
}

uint64_t mc_hw_last_sound_ms(void) {
    return g_last_sound_ms;
}

void mc_hw_synth_note(int inst_0_5, float freq_hz, float vol_0_1) {
#ifdef __linux__
    if (g_sim || !g_mix_th_ok) return;
    if (inst_0_5 < 0) inst_0_5 = 0;
    if (inst_0_5 > 5) inst_0_5 = 5;
    if (vol_0_1 <= 0.0f) vol_0_1 = 0.72f;
    if (vol_0_1 > 1.0f) vol_0_1 = 1.0f;
    float target_freq = (inst_0_5 == 3)
        ? (float)((freq_hz < 0.0f) ? 0 : (freq_hz > 7.0f ? 7 : (int)(freq_hz + 0.5f)))
        : ((freq_hz > 40.0f) ? freq_hz : 440.0f);

    pthread_mutex_lock(&g_mix_mu);
    int slot = -1;
    /* 1. Re-triggering the same note/drum pad steals its own slot -> zero phase cancellation & crisp attacks! */
    for (int i = 0; i < MIX_MAX_VOICES; i++) {
        if (g_voices[i].active && g_voices[i].inst == inst_0_5 &&
            fabsf(g_voices[i].freq - target_freq) < 1.0f) {
            slot = i;
            break;
        }
    }
    /* Acoustic Closed Hi-Hat (pad 2) naturally chokes Open Hi-Hat (pad 3) */
    if (inst_0_5 == 3 && (int)(target_freq + 0.5f) == 2) {
        for (int i = 0; i < MIX_MAX_VOICES; i++) {
            if (g_voices[i].active && g_voices[i].inst == 3 && (int)(g_voices[i].freq + 0.5f) == 3) {
                g_voices[i].active = false;
            }
        }
    }
    /* 2. Cap concurrent voices per instrument so rapid tapping NEVER saturates or drops out! */
    int cap = (inst_0_5 == 5) ? 2 : (inst_0_5 == 4) ? 3 : 4;
    if (slot < 0) {
        int same_cnt = 0;
        int oldest_same = -1;
        float oldest_age = -1.0f;
        for (int i = 0; i < MIX_MAX_VOICES; i++) {
            if (g_voices[i].active && g_voices[i].inst == inst_0_5) {
                same_cnt++;
                if (g_voices[i].age_sec > oldest_age) {
                    oldest_age = g_voices[i].age_sec;
                    oldest_same = i;
                }
            }
        }
        if (same_cnt >= cap && oldest_same >= 0) slot = oldest_same;
    }
    if (slot < 0) {
        slot = 0;
        float max_age = -1.0f;
        for (int i = 0; i < MIX_MAX_VOICES; i++) {
            if (!g_voices[i].active) { slot = i; break; }
            if (g_voices[i].age_sec > max_age) { max_age = g_voices[i].age_sec; slot = i; }
        }
    }
    MixVoice *v = &g_voices[slot];
    memset(v, 0, sizeof(*v));
    v->active = true;
    v->inst = inst_0_5;
    if (inst_0_5 == 3) {
        int pad = (int)(target_freq + 0.5f);
        v->freq = (float)pad;
        static const float DRUM_DUR[8] = { 0.28f, 0.24f, 0.085f, 0.42f, 0.28f, 0.36f, 0.20f, 0.85f };
        v->dur_sec = DRUM_DUR[pad];
        v->vol = vol_0_1 * 0.84f;
    } else {
        v->freq = target_freq;
        v->dur_sec = (inst_0_5 == 5) ? 1.15f : (inst_0_5 == 1) ? 0.72f : (inst_0_5 == 4) ? 0.26f : 0.40f;
        v->vol = (inst_0_5 <= 2) ? (vol_0_1 * 0.76f) : vol_0_1;
    }
    v->rng = (uint32_t)(mc_now_ms() ^ (uint64_t)(slot * 2654435761u));
    pthread_cond_signal(&g_mix_cv);
    pthread_mutex_unlock(&g_mix_mu);
#else
    (void)inst_0_5; (void)freq_hz; (void)vol_0_1;
#endif
}

int mc_hw_stream_open(void) {
#ifdef __linux__
    if (g_sim || !g_mix_th_ok || !g_sring) return 0;
    pthread_mutex_lock(&g_mix_mu);
    g_wav_abort = true;
    g_wav_q_cnt = 0;
    g_sring_rd = 0;
    g_sring_wr = 0;
    g_sring_cnt = 0;
    g_stream_open = true;
    g_stream_eof = false;
    g_stream_playing = false;
    g_stream_active = true;
    pthread_cond_signal(&g_mix_cv);
    pthread_mutex_unlock(&g_mix_mu);
    return 0;
#else
    return 0;
#endif
}

int mc_hw_stream_write_24k(const int16_t *pcm24k, size_t nsamples) {
#ifdef __linux__
    if (g_sim || !g_mix_th_ok || !g_sring || !pcm24k || nsamples == 0) return 0;
    pthread_mutex_lock(&g_mix_mu);
    if (!g_stream_open) {
        pthread_mutex_unlock(&g_mix_mu);
        return 0;
    }
    int written = 0;
    for (size_t i = 0; i < nsamples; i++) {
        int16_t s0 = pcm24k[i];
        int16_t s1 = (i + 1 < nsamples) ? pcm24k[i + 1] : s0;
        int16_t mid = (int16_t)(((int32_t)s0 + (int32_t)s1) / 2);
        if (g_sring_cnt + 2u <= STREAM_RING_CAP) {
            uint32_t p0 = g_sring_wr * 2u;
            g_sring[p0] = s0;
            g_sring[p0 + 1u] = s0;
            g_sring_wr = (g_sring_wr + 1u) % STREAM_RING_CAP;
            uint32_t p1 = g_sring_wr * 2u;
            g_sring[p1] = mid;
            g_sring[p1 + 1u] = mid;
            g_sring_wr = (g_sring_wr + 1u) % STREAM_RING_CAP;
            g_sring_cnt += 2u;
            written += 2;
        }
    }
    pthread_cond_signal(&g_mix_cv);
    pthread_mutex_unlock(&g_mix_mu);
    return written;
#else
    (void)pcm24k; (void)nsamples;
    return 0;
#endif
}

void mc_hw_stream_close(bool drain) {
#ifdef __linux__
    if (g_sim || !g_mix_th_ok) return;
    pthread_mutex_lock(&g_mix_mu);
    if (drain && g_stream_open) {
        g_stream_eof = true;
        if (g_sring_cnt == 0) {
            g_stream_open = false;
            g_stream_playing = false;
            g_stream_active = false;
            g_play_last_end_ms = mc_now_ms();
        }
        pthread_cond_signal(&g_mix_cv);
    } else {
        g_stream_open = false;
        g_stream_eof = false;
        g_stream_playing = false;
        g_sring_rd = 0;
        g_sring_wr = 0;
        g_sring_cnt = 0;
        if (g_stream_active) {
            g_stream_active = false;
            g_play_last_end_ms = mc_now_ms();
        }
    }
    pthread_mutex_unlock(&g_mix_mu);
#else
    (void)drain;
#endif
}

bool mc_hw_stream_is_active(void) {
#ifdef __linux__
    return g_stream_active;
#else
    return false;
#endif
}

#ifdef __linux__
static void *media_reader_fn(void *arg) {
    (void)arg;
    int pfd[2];
    if (pipe(pfd) != 0) {
        pthread_mutex_lock(&g_mix_mu);
        g_media_error = true;
        g_media_eof = true;
        g_media_active = false;
        g_media_buffering = false;
        pthread_mutex_unlock(&g_mix_mu);
        return NULL;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]); close(pfd[1]);
        pthread_mutex_lock(&g_mix_mu);
        g_media_error = true;
        g_media_eof = true;
        g_media_active = false;
        g_media_buffering = false;
        pthread_mutex_unlock(&g_mix_mu);
        return NULL;
    }
    if (pid == 0) {
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) { dup2(devnull, STDERR_FILENO); close(devnull); }
        close(pfd[1]);
        bool is_http = (strncmp(g_media_url, "http://", 7) == 0 ||
                        strncmp(g_media_url, "https://", 8) == 0);
        char ss_buf[32];
        const char *argv[24];
        int argc = 0;
        argv[argc++] = "/usr/bin/ffmpeg";
        argv[argc++] = "-nostdin";
        argv[argc++] = "-loglevel";
        argv[argc++] = "error";
        if (is_http) {
            argv[argc++] = "-reconnect";
            argv[argc++] = "1";
            argv[argc++] = "-reconnect_streamed";
            argv[argc++] = "1";
            argv[argc++] = "-reconnect_delay_max";
            argv[argc++] = "3";
        } else if (g_media_start_sec > 0) {
            snprintf(ss_buf, sizeof(ss_buf), "%d", g_media_start_sec);
            argv[argc++] = "-ss";
            argv[argc++] = ss_buf;
        }
        argv[argc++] = "-i";
        argv[argc++] = g_media_url;
        argv[argc++] = "-vn";
        argv[argc++] = "-f";
        argv[argc++] = "s16le";
        argv[argc++] = "-ac";
        argv[argc++] = "2";
        argv[argc++] = "-ar";
        argv[argc++] = "48000";
        argv[argc++] = "pipe:1";
        argv[argc] = NULL;
        execv("/usr/bin/ffmpeg", (char *const *)argv);
        _exit(127);
    }

    close(pfd[1]);
    g_media_pid = pid;
    g_media_pipe_fd = pfd[0];

    int16_t chunk[2048 * 2]; /* 2048 stereo frames = 8192 bytes */
    uint8_t *raw = (uint8_t *)chunk;
    size_t carry = 0;
    uint64_t total_bytes = 0;

    while (!g_media_abort) {
        /* Backpressure while paused or ring > 75% full */
        pthread_mutex_lock(&g_mix_mu);
        bool full = (g_media_paused || g_mring_cnt > (MEDIA_RING_CAP * 3u) / 4u);
        pthread_mutex_unlock(&g_mix_mu);
        if (full) {
            struct timespec ts = { 0, 15000000 }; /* 15 ms */
            nanosleep(&ts, NULL);
            continue;
        }

        ssize_t n = read(pfd[0], raw + carry, sizeof(chunk) - carry);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        total_bytes += (uint64_t)n;
        size_t total = carry + (size_t)n;
        size_t frames = total / 4u;
        carry = total % 4u;

        if (frames > 0 && g_mring != NULL) {
            size_t pushed = 0;
            while (pushed < frames && !g_media_abort) {
                pthread_mutex_lock(&g_mix_mu);
                uint32_t avail = MEDIA_RING_CAP - g_mring_cnt;
                uint32_t take = (frames - pushed < avail) ? (uint32_t)(frames - pushed) : avail;
                for (uint32_t i = 0; i < take; i++) {
                    uint32_t dst = g_mring_wr * 2u;
                    g_mring[dst] = chunk[(pushed + i) * 2u];
                    g_mring[dst + 1u] = chunk[(pushed + i) * 2u + 1u];
                    g_mring_wr = (g_mring_wr + 1u) % MEDIA_RING_CAP;
                }
                g_mring_cnt += take;
                if (take > 0) pthread_cond_signal(&g_mix_cv);
                pthread_mutex_unlock(&g_mix_mu);
                pushed += take;
                if (pushed < frames) {
                    struct timespec ts = { 0, 10000000 };
                    nanosleep(&ts, NULL);
                }
            }
        }
        if (carry > 0) {
            memmove(raw, raw + frames * 4u, carry);
        }
    }

    int fd_close = g_media_pipe_fd;
    g_media_pipe_fd = -1;
    if (fd_close >= 0) close(fd_close);

    if (g_media_abort && pid > 0) {
        kill(pid, SIGKILL);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    g_media_pid = -1;

    pthread_mutex_lock(&g_mix_mu);
    if (!g_media_abort && total_bytes < 4096) {
        g_media_error = true;
    }
    g_media_eof = true;
    if (g_media_abort || g_mring_cnt == 0) {
        g_media_active = false;
        g_media_buffering = false;
        if (!g_media_abort && !g_media_error && total_bytes >= 4096) {
            g_media_ended = true;
        }
    }
    pthread_cond_signal(&g_mix_cv);
    pthread_mutex_unlock(&g_mix_mu);
    return NULL;
}
#else
static bool g_sim_media_active = false;
static bool g_sim_media_paused = false;
static int  g_sim_media_pos = 0;
#endif

int mc_hw_media_play(const char *url_or_path, int start_sec) {
    if (!url_or_path || !url_or_path[0]) return -1;
    mc_hw_media_stop();
#ifdef __linux__
    if (g_sim || !g_mix_th_ok || !g_mring) return 0;
    snprintf(g_media_url, sizeof(g_media_url), "%s", url_or_path);
    g_media_start_sec = (start_sec > 0) ? start_sec : 0;
    pthread_mutex_lock(&g_mix_mu);
    g_mring_rd = 0;
    g_mring_wr = 0;
    g_mring_cnt = 0;
    g_media_abort = false;
    g_media_paused = false;
    g_media_eof = false;
    g_media_error = false;
    g_media_ended = false;
    g_media_started_audio = false;
    g_media_buffering = true;
    g_media_active = true;
    g_media_frames_played = 0;
    g_media_duck_gain = 1.0f;
    pthread_cond_signal(&g_mix_cv);
    pthread_mutex_unlock(&g_mix_mu);
    if (pthread_create(&g_media_th, NULL, media_reader_fn, NULL) != 0) {
        pthread_mutex_lock(&g_mix_mu);
        g_media_active = false;
        g_media_buffering = false;
        g_media_error = true;
        pthread_mutex_unlock(&g_mix_mu);
        return -1;
    }
    g_media_th_ok = true;
    return 0;
#else
    g_sim_media_active = true;
    g_sim_media_paused = false;
    g_sim_media_pos = (start_sec > 0) ? start_sec : 0;
    return 0;
#endif
}

void mc_hw_media_set_paused(bool paused) {
#ifdef __linux__
    pthread_mutex_lock(&g_mix_mu);
    g_media_paused = paused;
    if (!paused && g_media_active) pthread_cond_signal(&g_mix_cv);
    pthread_mutex_unlock(&g_mix_mu);
#else
    g_sim_media_paused = paused;
#endif
}

bool mc_hw_media_is_paused(void) {
#ifdef __linux__
    return g_media_paused;
#else
    return g_sim_media_paused;
#endif
}

void mc_hw_media_stop(void) {
#ifdef __linux__
    g_media_abort = true;
    pid_t pid = g_media_pid;
    if (pid > 0) kill(pid, SIGKILL);
    if (g_media_th_ok) {
        pthread_join(g_media_th, NULL);
        g_media_th_ok = false;
    }
    pthread_mutex_lock(&g_mix_mu);
    g_mring_rd = 0;
    g_mring_wr = 0;
    g_mring_cnt = 0;
    g_media_active = false;
    g_media_paused = false;
    g_media_buffering = false;
    g_media_eof = true;
    g_media_ended = false;
    pthread_mutex_unlock(&g_mix_mu);
#else
    g_sim_media_active = false;
    g_sim_media_paused = false;
#endif
}

bool mc_hw_media_is_active(void) {
#ifdef __linux__
    return g_media_active;
#else
    return g_sim_media_active;
#endif
}

bool mc_hw_media_is_buffering(void) {
#ifdef __linux__
    return g_media_active && g_media_buffering && !g_media_paused;
#else
    return false;
#endif
}

bool mc_hw_media_has_error(void) {
#ifdef __linux__
    return g_media_error;
#else
    return false;
#endif
}

int mc_hw_media_pos_sec(void) {
#ifdef __linux__
    return g_media_start_sec + (int)(g_media_frames_played / 48000ull);
#else
    return g_sim_media_pos;
#endif
}

bool mc_hw_media_ended(void) {
#ifdef __linux__
    return g_media_ended;
#else
    return false;
#endif
}

int mc_hw_cap_open(void) {
#ifdef __linux__
    if (g_sim) return 0;
    if (g_cap_pcm) return 0;
    if (snd_pcm_open(&g_cap_pcm, capture_dev_name(), SND_PCM_STREAM_CAPTURE, 0) < 0) {
        return -1;
    }
    snd_pcm_hw_params_t *hw = NULL;
    snd_pcm_hw_params_alloca(&hw);
    snd_pcm_hw_params_any(g_cap_pcm, hw);
    snd_pcm_hw_params_set_access(g_cap_pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
    snd_pcm_hw_params_set_format(g_cap_pcm, hw, SND_PCM_FORMAT_S32_LE);
    snd_pcm_hw_params_set_channels(g_cap_pcm, hw, 8);
    unsigned int rate = 48000;
    snd_pcm_hw_params_set_rate_near(g_cap_pcm, hw, &rate, NULL);
    snd_pcm_uframes_t period = 1024;
    snd_pcm_uframes_t buffer = 4096;
    snd_pcm_hw_params_set_period_size_near(g_cap_pcm, hw, &period, NULL);
    snd_pcm_hw_params_set_buffer_size_near(g_cap_pcm, hw, &buffer);
    if (snd_pcm_hw_params(g_cap_pcm, hw) < 0) {
        snd_pcm_close(g_cap_pcm);
        g_cap_pcm = NULL;
        return -1;
    }
    snd_pcm_prepare(g_cap_pcm);
    return 0;
#else
    return 0;
#endif
}

int mc_hw_cap_read_8ch(int32_t *buf_8ch, int nframes) {
#ifdef __linux__
    if (g_sim || !g_cap_pcm) return -1;
    snd_pcm_sframes_t rd = snd_pcm_readi(g_cap_pcm, buf_8ch, (snd_pcm_uframes_t)nframes);
    if (rd == -EPIPE) {
        snd_pcm_prepare(g_cap_pcm);
        rd = snd_pcm_readi(g_cap_pcm, buf_8ch, (snd_pcm_uframes_t)nframes);
    }
    return (int)rd;
#else
    (void)buf_8ch; (void)nframes;
    return -1;
#endif
}

void mc_hw_cap_close(void) {
#ifdef __linux__
    if (!g_cap_pcm) return;
    snd_pcm_close(g_cap_pcm);
    g_cap_pcm = NULL;
#endif
}

int mc_hw_run_audio_tagger(const char *bin_path, const char *model_path, const char *labels_path,
                           const char *wav_path, char labels_out[5][64], float probs_out[5]) {
    if (!bin_path || !model_path || !labels_path || !wav_path) return 0;
    if (access(bin_path, X_OK) != 0 || access(model_path, R_OK) != 0 || access(labels_path, R_OK) != 0) {
        return 0;
    }
    int pipefd[2];
    if (pipe(pipefd) != 0) return 0;
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]); close(pipefd[1]);
        return 0;
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        char arg_model[320], arg_labels[320];
        snprintf(arg_model, sizeof(arg_model), "--ced-model=%s", model_path);
        snprintf(arg_labels, sizeof(arg_labels), "--labels=%s", labels_path);
        execl(bin_path, bin_path,
              "--print-args=false",
              "--num-threads=2",
              "--top-k=5",
              arg_model,
              arg_labels,
              wav_path,
              (char *)NULL);
        _exit(127);
    }
    close(pipefd[1]);
    FILE *fp = fdopen(pipefd[0], "r");
    int found = 0;
    if (fp) {
        char line[512];
        while (fgets(line, sizeof(line), fp) && found < 5) {
            /* Format: AudioEvent(name="Cat", index=81, prob=0.887816) */
            char *nm = strstr(line, "AudioEvent(name=\"");
            if (!nm) continue;
            nm += 17;
            char *endq = strchr(nm, '"');
            char *pr = strstr(line, "prob=");
            if (!endq || !pr) continue;
            size_t nlen = (size_t)(endq - nm);
            if (nlen >= 63) nlen = 63;
            memcpy(labels_out[found], nm, nlen);
            labels_out[found][nlen] = '\0';
            probs_out[found] = strtof(pr + 5, NULL);
            found++;
        }
        fclose(fp);
    } else {
        close(pipefd[0]);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    return found;
}
