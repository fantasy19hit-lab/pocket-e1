#ifndef MC_DSP_H
#define MC_DSP_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#define MC_WAVE_BARS 32
#define MC_RADAR_SECTORS 8

typedef struct {
    float mic_x[8];      /* normalized x positions in meters (default E1 geometry, calibratable) */
    float mic_y[8];      /* normalized y positions in meters */
    int   active_mask;   /* bitmask of channels used for DOA (default 0xFF) */
    float energy_thresh;  /* RMS threshold to trigger radar blip (default 0.0055) */
    float stealth_warn;   /* RMS threshold for Stealth yellow alert */
    float stealth_alert;  /* RMS threshold for Stealth red alert */
} McMicConfig;

typedef struct {
    float angle_deg;              /* 0=front(up), 90=right, 180=back(down), 270=left */
    int   sector;                 /* 0..7 */
    float confidence;             /* 0..1 */
    float rms_db;                 /* -60..0 dB */
    float level_norm;             /* 0..1 normalized loudness */
    float ch_rms[8];              /* per-channel RMS for calibration & diagnostics */
    float sector_heat[MC_RADAR_SECTORS]; /* decayed heat per sector for smooth radar */
    int   stealth_state;          /* 0=quiet, 1=warn, 2=alert */
    int   triggered;              /* 1 when a crisp sound pulse just hit */
} McRadarFrame;

typedef struct {
    float rms_db;
    float peak;
    float pitch_hz;          /* estimated fundamental frequency (Hz), 0 if unvoiced/noise */
    float zcr;               /* zero-crossing rate (0..1, crispness/hiss) */
    float centroid_norm;     /* 0..1 spectral brightness proxy */
    int   pulse_count;       /* rhythm / transient count */
    float duration_sec;
    uint8_t bars[MC_WAVE_BARS]; /* 0..100 visual waveform bars */
} McAcousticFeat;

typedef enum {
    MC_VAR_NORMAL = 0,
    MC_VAR_BABY = 1,      /* high pitch */
    MC_VAR_GIANT = 2,     /* very loud / low pitch */
    MC_VAR_ENCHANTED = 3, /* rich/crisp sparkle */
    MC_VAR_SHINY = 4      /* 5% golden shiny rare sparkle! */
} McVariant;

typedef struct {
    int mob_index;         /* 0..MC_MOB_COUNT-1 */
    McVariant variant;
    int power;             /* 10..99 */
    char top_label[64];    /* raw AudioSet label or acoustic fallback */
    char zh_clue[48];      /* child-friendly Chinese sound clue */
    float confidence;
} McHatchResult;

typedef struct {
    char label[64];
    float prob;
} McTagEvent;

void mc_mic_config_default(McMicConfig *cfg);
int  mc_mic_config_load(McMicConfig *cfg, const char *path);

/* Process 8-channel 48kHz interleaved int32 (left-aligned 24-bit) or normalized float frames.
 * nframes should be power-of-two (e.g. 1024). */
void mc_doa_process_i32(const int32_t *interleaved_8ch, int nframes, int sample_rate,
                        const McMicConfig *cfg, McRadarFrame *state);
void mc_doa_process_f32(const float *interleaved_8ch, int nframes, int sample_rate,
                        const McMicConfig *cfg, McRadarFrame *state);

/* Extract acoustic fingerprint from mono 16-bit PCM (e.g. 16kHz or 48kHz). */
void mc_extract_features(const int16_t *pcm, size_t nsamples, int sample_rate, McAcousticFeat *out);

/* Decide which original creature & variant hatches from optional CED-Tiny top-K tags + acoustic features.
 * world_filter: 0=All(36), 1=Forest Valley(12), 2=Deep Bay(12), 3=Starlight Realm(12). */
void mc_classify_mob(const McTagEvent *tags, int ntags, const McAcousticFeat *feat,
                     int total_caught, bool has_dragon, McHatchResult *out);
void mc_classify_mob_world(const McTagEvent *tags, int ntags, const McAcousticFeat *feat,
                           int total_caught, bool has_dragon, int world_filter, McHatchResult *out);

/* Build a stylized mob cry WAV (48kHz stereo 16-bit) from raw recorded mono PCM. */
int  mc_make_mob_cry_wav(const int16_t *mono_in, size_t in_samples, int in_rate,
                         int mob_index, McVariant variant, const char *out_wav_path);

/* Minimal WAV helpers (16-bit PCM). */
int  mc_write_wav_mono16(const char *path, const int16_t *samples, size_t nsamples, int rate);
int  mc_write_wav_stereo16(const char *path, const int16_t *samples, size_t nframes, int rate);
int  mc_read_wav_mono16(const char *path, int16_t **out_pcm, size_t *out_samples, int *out_rate);

#endif /* MC_DSP_H */
