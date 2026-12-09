#ifndef MC_HW_H
#define MC_HW_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define MC_FB_W 320
#define MC_FB_H 320

typedef enum {
    MC_EV_NONE = 0,
    MC_EV_KEY_REC_DOWN,
    MC_EV_KEY_REC_UP,
    MC_EV_KEY_MARK_DOWN,
    MC_EV_KEY_MARK_UP,
    MC_EV_KEY_STOP_DOWN,
    MC_EV_KEY_STOP_UP,
    MC_EV_KEY_VOL_UP,
    MC_EV_KEY_VOL_DOWN,
    MC_EV_KEY_POWER_SHORT,
    MC_EV_KEY_POWER_LONG,
    MC_EV_TOUCH_DOWN,
    MC_EV_TOUCH_UP,
    MC_EV_HEADPHONE_CHANGE,
} McEventType;

typedef struct {
    McEventType type;
    int x, y;
    int value;
} McEvent;

typedef struct {
    int  battery_pct;     /* 0..100 */
    bool charging;
    bool wifi_connected;
    char wifi_ip[32];
    char wifi_ssid[64];
    bool headphone_in;
    int  volume_pct;      /* 0..100 */
    bool screen_on;
    bool led_enabled;
    bool vibr_enabled;
} McHwStatus;

#define MC_MAX_WIFI_NETS 8
#define MC_MAX_WIFI_SCAN 16
typedef struct {
    int  net_id;
    char ssid[64];
    bool active;
} McWifiNet;

typedef struct {
    char ssid[64];
    int  rssi;
    bool secured;
    int  saved_net_id; /* >=0 if already saved in wpa_supplicant, else -1 */
} McWifiScanItem;

typedef enum {
    MC_WOP_IDLE = 0,
    MC_WOP_SCANNING,
    MC_WOP_CONNECTING,
    MC_WOP_OK,
    MC_WOP_FAIL,
} McWifiOpState;

int  mc_hw_init(bool headless_sim);
void mc_hw_shutdown(void);

/* Display (320x320 0xAARRGGBB framebuffer -> /dev/fb0 on Linux) */
void mc_hw_present(const uint32_t *fb_320x320);
void mc_hw_set_screen(bool on, int brightness_0_255);
bool mc_hw_is_screen_on(void);
int  mc_hw_scale_brightness(int logical_0_255, int max_brightness);
int  mc_hw_get_brightness(void);
int  mc_hw_get_max_brightness(void);

/* Full-color LED + key LED + vibration motor */
void mc_hw_led_set(bool on, int color_0_6, int pwm_0_255);
void mc_hw_key_led(bool on);
void mc_hw_vibrate_ms(int ms);
void mc_hw_vibrate_tap_ms(int ms); /* throttled crisp haptic tap for rapid Note Block / Rhythm hits */
void mc_hw_tick(uint64_t now_ms); /* auto-stops vibration timers etc. */

/* Input polling (non-blocking) */
int  mc_hw_poll_events(McEvent *out, int max_events, uint64_t now_ms);

/* System status, Wi-Fi management & volume */
void mc_hw_refresh_status(McHwStatus *st);
int  mc_hw_wifi_list_saved(McWifiNet *out, int max_nets, char *cur_ssid, size_t cur_sz);
int  mc_hw_wifi_select(int net_id);
int  mc_hw_wifi_set_enabled(bool enabled);
void mc_hw_wifi_start_scan(void);
void mc_hw_wifi_connect_new(const char *ssid, const char *pass);
McWifiOpState mc_hw_wifi_get_op(char *msg_out, size_t msg_sz, McWifiScanItem *scan_out, int max_scan, int *scan_cnt_out);
void mc_hw_wifi_clear_op_status(void);
void mc_hw_set_volume(int pct, McHwStatus *st);
void mc_hw_poweroff_device(void);

/* Optional Bluetooth A2DP ALSA output router hooks (zero link dependency on mc_bt.c!) */
typedef void (*McHwBtPcmFn)(char *out_pcm, size_t n, uint32_t *out_seq);
typedef void (*McHwBtErrFn)(void);
void mc_hw_set_bt_audio_cb(McHwBtPcmFn get_pcm_fn, McHwBtErrFn on_err_fn);

/* Audio playback (unified single-ALSA 4-track software mixer on E1) */
void mc_hw_play_wav(const char *wav_path);
void mc_hw_play_wav_seq(const char *first_wav, const char *second_wav);
void mc_hw_play_wav_seq3(const char *w1, const char *w2, const char *w3);
void mc_hw_play_stop(void);
bool mc_hw_is_playing(void);
uint64_t mc_hw_last_play_end_ms(void);
float mc_hw_speaker_env(void);       /* real-time post-volume speaker RMS envelope (0..1) for AEC */
uint64_t mc_hw_last_sound_ms(void);  /* timestamp of most recent non-silent audio output across all 4 tracks */

/* Track 1: Zero-latency polyphonic synth for Note Block (inst 0..3) & Woodfish/Bowl (inst 4..5) */
void mc_hw_synth_note(int inst_0_5, float freq_hz, float vol_0_1);

/* Track 3: Jitter-buffered streaming PCM for real-time AI voice replies (340ms pre-buffer!) */
int  mc_hw_stream_open(void);
int  mc_hw_stream_write_24k(const int16_t *pcm24k, size_t nsamples);
void mc_hw_stream_close(bool drain);
bool mc_hw_stream_is_active(void);

/* Track 4: Non-blocking ffmpeg streaming decoder (Radio, Local Music, Local Stories) */
int  mc_hw_media_play(const char *url_or_path, int start_sec);
void mc_hw_media_set_paused(bool paused);
bool mc_hw_media_is_paused(void);
void mc_hw_media_stop(void);
bool mc_hw_media_is_active(void);
bool mc_hw_media_is_buffering(void);
bool mc_hw_media_has_error(void);
int  mc_hw_media_pos_sec(void);
bool mc_hw_media_ended(void);

/* Audio capture: 8-channel 48kHz PDM array (hw:2,0) */
int  mc_hw_cap_open(void);
/* Reads up to nframes of 8ch S32_LE interleaved data. Returns frames read or <0. */
int  mc_hw_cap_read_8ch(int32_t *buf_8ch, int nframes);
void mc_hw_cap_close(void);

/* Offline CED-Tiny tagging helper via sherpa-onnx static binary */
int  mc_hw_run_audio_tagger(const char *bin_path, const char *model_path, const char *labels_path,
                            const char *wav_path, char labels_out[5][64], float probs_out[5]);

uint64_t mc_now_ms(void);

#endif /* MC_HW_H */
