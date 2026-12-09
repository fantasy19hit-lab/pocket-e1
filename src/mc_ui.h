#ifndef MC_UI_H
#define MC_UI_H

#include "mc_ai.h"
#include "mc_dsp.h"
#include "mc_hw.h"
#include "mc_island.h"
#include "mc_media.h"
#include "mc_pet.h"
#include "mc_sprites.h"
#include "mc_storage.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MC_SCR_HOME = 0,
    MC_SCR_RADAR,
    MC_SCR_HATCH,
    MC_SCR_DEX,
    MC_SCR_DEX_DETAIL,
    MC_SCR_AI,
    MC_SCR_FLY,
    MC_SCR_NOTE,
    MC_SCR_WOODFISH,
    MC_SCR_ENGLISH,
    MC_SCR_MATH,
    MC_SCR_HANZI,
    MC_SCR_RADIO,
    MC_SCR_STORY,
    MC_SCR_ISLAND,
    MC_SCR_SETTINGS,
    MC_SCR_WIFI,
    MC_SCR_BT,
} McScreen;

typedef enum {
    MC_HATCH_IDLE = 0,
    MC_HATCH_RECORDING,
    MC_HATCH_ANIM,
    MC_HATCH_REVEAL,
} McHatchPhase;

typedef enum {
    MC_ST_PLAYING = 0,
    MC_ST_WIN,
    MC_ST_LOSE,
} McStealthPhase;

typedef enum {
    MC_FLY_READY = 0,
    MC_FLY_PLAYING,
    MC_FLY_OVER,
} McFlyPhase;

typedef enum {
    MC_ACT_NONE = 0,
    MC_ACT_START_CAPTURE,      /* hatch smart-VAD capture */
    MC_ACT_START_MIMIC,        /* dex detail monster mimic voice capture (arg_int = mob_index) */
    MC_ACT_STOP_CAPTURE,       /* finish hatch/mimic capture early */
    MC_ACT_PLAY_SFX,           /* arg_str = sfx filename */
    MC_ACT_PLAY_VOICE,         /* arg_str = voice filename in assets/voice/ */
    MC_ACT_PLAY_SFX_AND_VOICE, /* arg_str = sfx filename, arg_str2 = voice filename */
    MC_ACT_PLAY_WAV,           /* arg_str = full wav path */
    MC_ACT_PLAY_VOICE_AND_WAV, /* arg_str = voice filename, arg_str2 = full wav path */
    MC_ACT_STOP_AUDIO,         /* immediately silence playing voice/sfx */
    MC_ACT_SYNTH_NOTE,         /* arg_int = inst (0..5), arg_str = freq string */
    MC_ACT_AI_CONNECT,         /* async background connect */
    MC_ACT_AI_START,           /* arg_int = 0 normal chat, 1 quiz voice ASR */
    MC_ACT_AI_STOP,
    MC_ACT_AI_ABORT,
    MC_ACT_AI_DISCONNECT,
    MC_ACT_MEDIA_PLAY,         /* arg_str = url or local path, arg_int = start_sec */
    MC_ACT_MEDIA_TOGGLE_PAUSE,
    MC_ACT_MEDIA_STOP,
    MC_ACT_MUSIC_SELECT_PL,    /* arg_int = playlist_idx */
    MC_ACT_MUSIC_PLAY,         /* arg_int = track_idx */
    MC_ACT_MUSIC_STEP,         /* arg_int = +1 or -1 */
    MC_ACT_MUSIC_PLAY_MODE,    /* cycle 顺序/随机/单曲 */
    MC_ACT_MUSIC_SEEK,         /* arg_int = target_sec */
    MC_ACT_MUSIC_RESCAN,       /* rescan /mnt/sdcard/Music */
    MC_ACT_STORY_RESCAN,
    MC_ACT_SET_VOLUME,         /* arg_int = pct (0..80) */
    MC_ACT_WIFI_REFRESH,       /* refresh saved Wi-Fi networks */
    MC_ACT_WIFI_SELECT,        /* arg_int = net_id from wpa_cli */
    MC_ACT_WIFI_TOGGLE,        /* arg_int = 0 disconnect Wi-Fi, 1 reconnect Wi-Fi */
    MC_ACT_WIFI_SCAN,          /* async scan nearby 2.4GHz Wi-Fi networks */
    MC_ACT_WIFI_CONNECT_NEW,   /* arg_str = ssid, arg_str2 = password (empty for open) */
    MC_ACT_WIFI_FACTORY_ONCE,  /* kept for enum compatibility */
    MC_ACT_BT_TOGGLE,          /* arg_int = 0 off, 1 on */
    MC_ACT_BT_SCAN,            /* async scan nearby Bluetooth audio devices */
    MC_ACT_BT_CONNECT,         /* arg_str = MAC address */
    MC_ACT_BT_DISCONNECT,
    MC_ACT_BT_FORGET,          /* arg_str = MAC address */
    MC_ACT_CLOUD_BACKUP,       /* arg_int = 1 force manual, 0 throttled auto */
    MC_ACT_CLOUD_RESTORE,      /* manual restore from cloud snapshot */
    MC_ACT_RESTORE_FACTORY,    /* delete /userdata/system/SogouE1 & exit */
    MC_ACT_POWEROFF,
} McUiActionType;

typedef struct {
    McUiActionType type;
    int arg_int;
    char arg_str[256];
    char arg_str2[256];
} McUiAction;

/* Floating pixel firework / note / merit text particle */
#define MC_MAX_PARTICLES 20
typedef struct {
    bool active;
    float x, y;
    float vx, vy;
    uint32_t color;
    uint64_t born_ms;
    uint32_t life_ms;
    char label[16];
} McParticle;

/* Flappy pipe */
typedef struct {
    float x;
    float gap_y;
    bool scored;
} McFlyPipe;

/* Rhythm-Drop ("掉方块" 劲乐团/钢琴块) falling musical block */
#define MC_RHY_MAX_NOTES 10
typedef struct {
    bool active;
    int  lane;       /* 0..3 */
    int  note_key;   /* 0..7 C-major note index */
    float y;         /* 74..290 */
} McRhyNote;

/* Unified Play-to-Learn question state (shared across English / Math / Hanzi) */
typedef struct {
    int  q_idx;           /* question bank index or sequential counter */
    int  sub_mode;        /* Eng: stage 0..3; Math: 0=add/sub, 1=group-mul, 2=mix */
    int  correct_slot;    /* 0..2 */
    int  selected_slot;   /* -1=unanswered, 0..2 */
    bool answered_ok;
    bool is_blend;        /* English: true for CVC blend word like m-a-t -> mat */
    char prompt_main[32]; /* e.g. "m-a-t" or "3 + 4" or "火" */
    char prompt_sub[32];  /* e.g. "小地毯" or "2组 每组3个" */
    char choices[3][16];  /* 3 giant bottom choice labels */
    char voice_clip[48];  /* offline prompt wav */
    int  math_op;         /* 0=add, 1=sub, 2=group-mul */
    int  math_a;          /* left count or groups */
    int  math_b;          /* right count or items per group */
    int  math_ans;        /* numeric answer */
    int  hanzi_id;        /* 0..23 index into Hanzi bank */
    int  eng_item_id;     /* index into English Phonics bank */
    uint64_t q_start_ms;
    uint64_t next_q_at_ms;     /* auto-advance after celebration */
    uint64_t voice_arm_at_ms;  /* schedule online ASR after prompt voice finishes */
    bool voice_listening;
    uint64_t voice_end_ms;     /* 3.2s gentle timeout -> prompt tap, never wrong! */
    uint32_t seen_stt_seq;
    char hint_toast[40];       /* brief gentle hint e.g. "点一下也行!" or "新皮肤解锁!" */
    uint64_t toast_until_ms;
} McLearnState;

typedef struct {
    McScreen screen;
    int home_sel;          /* 0..11 across 3 pages x 2x2 */
    int home_page;         /* 0..2 */

    /* Radar & High-Sensitivity Echo Stealth 15s Survival Mini-Game */
    int radar_submode;     /* 1=躲猫猫(primary), 0=声波雷达(secondary via MARK) */
    McRadarFrame radar;
    McStealthPhase stealth_phase;
    uint32_t stealth_elapsed_ms;
    int stealth_hearts;
    uint64_t stealth_hit_until_ms;
    uint64_t stealth_cal_end_ms;
    float stealth_noise_floor;
    float stealth_meter;

    /* Hatch & Monster Mimic */
    McHatchPhase hatch_phase;
    uint64_t hatch_start_ms;
    float capture_progress;
    uint8_t live_bars[MC_WAVE_BARS];
    McAcousticFeat last_feat;
    McHatchResult last_hatch;
    McCaughtEntry last_entry;
    bool hatch_heard_sound;
    bool mimic_recording;
    int hatch_world;       /* 0=全宇宙蛋, 1=森林蛋, 2=深海蛋, 3=星穹蛋 */
    int just_completed_world; /* -1=none, 0=Forest, 1=Ocean, 2=Starlight, 3=All 36 */

    /* 36-Creature World-Tabbed Dex (All/Forest/Ocean/Starlight x 6 cards per page) */
    int dex_world;         /* 0=全部(36), 1=森林(12), 2=深海(12), 3=星穹(12) */
    int dex_page;
    int dex_sel;
    int detail_mob;

    /* AI Buddy HD Avatar + Continuous Conversation */
    int chat_mob_context;
    char chat_clue[64];
    McAiStatus ai;
    uint64_t ai_press_ms;
    bool ai_tap_listening;
    bool ai_auto_chat;
    uint32_t ai_seen_tts_seq;
    uint64_t ai_auto_listen_at_ms;
    uint64_t ai_listen_start_ms;
    uint64_t ai_think_start_ms;

    /* Game: 飞起来 (Gentle Kid Physics + Shout-Flap / Voice-Fly + Unlockable Skins!) */
    McFlyPhase fly_phase;
    int fly_mode;          /* 0=点+喊(Tap OR Shout flaps!), 1=声控飞(continuous levitation) */
    float fly_y;
    float fly_vy;
    int fly_score;
    McFlyPipe fly_pipes[3];
    uint64_t fly_last_step_ms;
    uint64_t fly_shout_cd_ms;
    float fly_mic_level;
    char fly_toast[48];
    uint64_t fly_toast_until_ms;

    /* Toy: 音符盒 (自由弹 + 掉方块 劲乐团/钢琴块!) */
    int note_mode;         /* 0=自由弹, 1=掉方块 */
    int note_inst;
    int note_song;
    int note_song_step;
    int note_last_key;
    uint64_t note_hit_ms;
    McRhyNote rhy_notes[MC_RHY_MAX_NOTES];
    int rhy_spawn_idx;
    int rhy_score;
    int rhy_combo;
    int rhy_hits;
    int rhy_total;
    bool rhy_done;
    uint64_t rhy_last_step_ms;
    uint64_t rhy_next_spawn_ms;
    uint64_t rhy_lane_flash_ms[4];

    /* Tool: 敲木鱼 (Fixed Bowl Rapid-Tap + Blind Screen-Off Tap) */
    uint64_t wf_last_tap_ms;
    uint64_t wf_bounce_until_ms;
    uint64_t wf_screen_off_ms;

    /* Play-to-Learn (English Phonics, Math, Hanzi) */
    McLearnState learn;

    /* Audio Media: User Radio Streams + Local Music Library */
    int radio_tab;         /* 0=网络电台, 1=本地音乐 */
    int music_view;        /* 0=我的专辑, 1=歌曲列表, 2=播放器 */
    int music_pl_page;     /* 4 playlists per page */
    int music_tr_page;     /* 4 tracks per page */
    bool media_playing;
    bool media_paused;
    bool media_buffering;
    bool media_error;
    int  media_pos_sec;
    McRadioList radio;
    McMusicStatus music;

    /* Story Mode: Detective Mini-Cases + Local 25GB Album/Episode/History Player */
    int story_tab;         /* 0=小侦探, 1=绘本故事 */
    int det_case_idx;      /* 0..MC_DET_CASE_COUNT-1 */
    bool det_solved;
    int det_pick;          /* -1 or 0..2 */
    McStoryLibrary stories;
    int story_idx;
    int story_view;        /* 0=专辑首页, 1=选集, 2=最近听, 3=播放器 */
    int story_alb_idx;     /* active album index in stories.albums[] */
    int story_alb_page;    /* 4 albums per page */
    int story_ep_page;     /* 4 episodes per page */
    int story_hist_page;   /* 4 recent history entries per page */
    uint64_t story_last_save_ms;

    /* Global Volume HUD, Brightness Toast, Fireworks & Parent Settings */
    uint64_t vol_hud_until_ms;
    char bright_toast[32];
    uint64_t bright_toast_until_ms;
    uint64_t fireworks_until_ms;
    McParticle particles[MC_MAX_PARTICLES];

    int settings_sel;      /* 0=Bright, 1=KeySound, 2=LED, 3=Vibr, 4=Vol, 5=Wi-Fi */
    McWifiNet wifi_nets[MC_MAX_WIFI_NETS];
    int wifi_net_count;
    int wifi_sel;
    McScreen wifi_return_scr;
    int wifi_view;             /* 0=网络主页, 1=附近Wi-Fi列表, 2=密码键盘 */
    int wifi_scan_page;        /* 4 scanned Wi-Fi items per page */
    McWifiScanItem wifi_scans[MC_MAX_WIFI_SCAN];
    int wifi_scan_count;
    McWifiOpState wifi_op_state;
    char wifi_op_msg[64];
    char wifi_target_ssid[64];
    char wifi_pass[64];
    int wifi_kb_mode;          /* 0=123, 1=abc, 2=ABC, 3=#! */
    uint64_t wifi_factory_exit_ms;
    bool mark_held;
    bool stop_held;
    bool home_logo_held;
    bool settings_batt_held;
    uint64_t home_combo_ms;
    uint64_t parent_combo_ms;
    bool parent_unlocked;
    bool factory_holding;
    uint64_t factory_hold_ms;
    bool factory_confirm;

    int touch_down_x;
    int touch_down_y;
    bool touch_active;

    uint64_t mob_bounce_until_ms;
    uint64_t last_radar_voice_ms;
    uint64_t last_stealth_voice_ms;

    /* Home 4-Page Layout: Page 0 = Virtual Pet First Screen, Page 1..3 = 12 Apps */
    McPetState pet;
    bool pet_picker_open;
    char pet_toast[48];
    uint64_t pet_toast_until_ms;
    int hatch_visit_cnt;

    /* 2D Cozy Island Camping Game */
    McIslandState island;
    int island_airdrop_quiz_left; /* >0: answer 2 quiz questions to earn island airdrop! */
    bool study_for_pet_rescue;    /* true when launched from runaway pet screen */

    /* Bluetooth Audio & Cloud Backup UI status mirrors */
    bool bt_enabled;
    bool bt_scanning;
    bool bt_busy;
    bool bt_connected;
    char bt_connected_mac[24];
    char bt_connected_name[64];
    char bt_status_msg[64];
    int  bt_dev_count;
    int  bt_dev_page;
    struct {
        char mac[24];
        char name[48];
        bool paired;
        bool connected;
    } bt_devs[16];

    bool cloud_configured;
    bool cloud_busy;
    bool cloud_dirty;
    char cloud_status_msg[48];

    McHwStatus hw;
    McCollection col;
    uint64_t anim_tick;
    uint64_t flash_until_ms;
    uint32_t flash_color;
} McAppState;

void mc_ui_init(McAppState *app, const char *data_dir);

/* Load optional 4,347-glyph external GB2312 24px CJK binary font pack (font_cjk24.bin) */
bool mc_ui_load_ext_font(const char *path);

/* Handle one hardware/sim event; returns number of actions requested (0..4) */
int  mc_ui_handle_event(McAppState *app, const McEvent *ev, uint64_t now_ms, McUiAction *acts, int max_acts);

/* Update timers, Flappy physics, Learning quiz voice/advance, Fireworks & Hold combos */
int  mc_ui_tick_timers(McAppState *app, uint64_t now_ms, McUiAction *acts, int max_acts);

/* Try matching an online STT transcript against the active learning quiz */
int  mc_ui_try_learn_stt(McAppState *app, const char *stt_text, uint64_t now_ms, McUiAction *acts, int max_acts);

/* Trigger celebratory pixel fireworks burst */
void mc_ui_spawn_fireworks(McAppState *app, uint64_t now_ms);

/* LED/anim update */
void mc_ui_update(McAppState *app, uint64_t now_ms);

/* Render current screen into 320x320 0xAARRGGBB framebuffer */
void mc_ui_render(const McAppState *app, uint32_t *fb_320x320, uint64_t now_ms);

/* Export 320x320 framebuffer as PPM */
int  mc_ui_save_ppm(const uint32_t *fb_320x320, const char *path);

#endif /* MC_UI_H */
