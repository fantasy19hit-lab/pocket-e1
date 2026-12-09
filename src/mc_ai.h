#ifndef MC_AI_H
#define MC_AI_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef enum {
    MC_AI_IDLE = 0,
    MC_AI_CONNECTING,
    MC_AI_READY,
    MC_AI_LISTENING,
    MC_AI_THINKING,
    MC_AI_SPEAKING,
    MC_AI_OFFLINE,
    MC_AI_ERROR
} McAiState;

typedef struct {
    char url[256];      /* e.g. wss://your-voice-gateway.example.com/ws */
    char token[256];    /* Bearer token (loaded from 0600 local file, never hardcoded) */
    char ca_file[256];  /* e.g. /etc/sogou/roots.pem */
    bool configured;
} McAiConfig;

typedef struct {
    McAiState state;
    char status_msg[96];
    char subtitle[192];
    char last_stt[192];
    uint32_t stt_seq;        /* increments each time a fresh STT transcript arrives */
    int  current_turn;
    uint32_t played_samples;
    uint32_t tts_done_seq;   /* increments each time a full non-aborted TTS ends */
} McAiStatus;

int  mc_ai_load_config(McAiConfig *cfg, const char *path);
int  mc_ai_init(const McAiConfig *cfg);
void mc_ai_shutdown(void);

int  mc_ai_connect(void);
void mc_ai_connect_async(void);
bool mc_ai_is_connected(void);
void mc_ai_disconnect(void);

/* Quiz mode: capture STT transcript for Learning games without playing chatbot TTS */
void mc_ai_set_quiz_mode(bool on);

/* Manual push-to-talk over Opus-over-WebSocket protocol */
int  mc_ai_start_listen(void);
int  mc_ai_feed_pcm16k(const int16_t *pcm16k, size_t nsamples);
int  mc_ai_stop_listen(void);
int  mc_ai_abort(void);

void mc_ai_get_status(McAiStatus *out);

#endif /* MC_AI_H */
