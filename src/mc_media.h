#ifndef MC_MEDIA_H
#define MC_MEDIA_H

#include <stdbool.h>
#include <stdint.h>

/* =========================================================================
 * 1. User-Configurable Internet Radio List (/userdata/mc-e1/radio.conf)
 * ========================================================================= */
#define MC_RADIO_MAX 24

typedef struct {
    char name[64];
    char tag[24];
    char url[256];
} McRadioStation;

typedef struct {
    int count;
    McRadioStation items[MC_RADIO_MAX];
} McRadioList;

/* Loads user-supplied HTTP/HTTPS streams from radio.conf (Name|Tag|URL).
 * Returns station count loaded (0 when file is absent or empty). */
int mc_radio_load_conf(const char *conf_path, McRadioList *out);

/* =========================================================================
 * 2. Standards-Compliant QR Code Encoder (ISO/IEC 18004 v4-L / v5-L / v7-L)
 * ========================================================================= */
#define MC_QR_MAX_SIZE 45

typedef struct {
    int size;                                       /* 33 (v4), 37 (v5), or 45 (v7) */
    uint8_t modules[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE]; /* 1=black, 0=white */
    bool valid;
} McQrCode;

/* Encodes UTF-8/ASCII payload (<= 154 bytes) into a scannable QR matrix. */
bool mc_qr_encode(const char *text, McQrCode *out);

/* =========================================================================
 * 3. Local Music Library & Player (/mnt/sdcard/Music/)
 *    - Subdirectories appear as playlists/albums; root audio files form a default list.
 *    - Supports instant seek on local MP3/WAV/OGG/FLAC/M4A files + play mode cycle.
 * ========================================================================= */
#define MC_MUSIC_MAX_PLAYLISTS 24
#define MC_MUSIC_MAX_TRACKS    600

typedef struct {
    int id;
    char name[96];
    char dir_path[256];
    int track_count;
} McMusicPlaylist;

typedef struct {
    int id;
    char title[96];
    char artist[64];
    char path[320];
    int duration_sec;
} McMusicTrack;

typedef struct {
    bool ready;
    char status_msg[96];
    int playlist_count;
    int playlist_idx;
    McMusicPlaylist playlists[MC_MUSIC_MAX_PLAYLISTS];
    int track_count;
    int track_idx;
    McMusicTrack tracks[MC_MUSIC_MAX_TRACKS];
    int play_mode;         /* 0=顺序, 1=随机, 2=单曲 */
    int playing_id;        /* >0 when a track has been selected/started */
    char playing_title[96];
    char playing_artist[64];
    char playing_path[320];
    int playing_dur_sec;
} McMusicStatus;

void mc_music_init(const char *primary_dir, const char *fallback_dir);
void mc_music_rescan(void);
void mc_music_select_playlist(int idx);
void mc_music_play_track(int idx);
void mc_music_play_next(int delta);       /* delta=0 -> auto-advance honoring 单曲循环 */
void mc_music_cycle_play_mode(void);
void mc_music_seek(int target_sec);
void mc_music_get_status(McMusicStatus *out);

/* =========================================================================
 * 4. Local Story Library Scanner (/mnt/sdcard/Stories/ + fast manifest + albums!)
 * ========================================================================= */
#define MC_MAX_STORIES      2048
#define MC_MAX_STORY_ALBUMS 48

typedef struct {
    char title[96];
    char album[64];
    char path[256];
    int  duration_sec;
} McStoryTrack;

typedef struct {
    char album[64];      /* sort key matching McStoryTrack.album */
    char disp_name[64];  /* clean display name without leading NN_ prefix */
    int  start_idx;      /* first index in McStoryLibrary.items */
    int  count;          /* episodes in this album */
} McStoryAlbum;

typedef struct {
    int count;
    int cap;
    McStoryTrack *items; /* heap-allocated up to MC_MAX_STORIES */
    int album_count;
    McStoryAlbum albums[MC_MAX_STORY_ALBUMS];
} McStoryLibrary;

void mc_stories_ensure(McStoryLibrary *lib);
void mc_stories_free(McStoryLibrary *lib);
void mc_stories_rebuild_albums(McStoryLibrary *lib);
int  mc_stories_scan(McStoryLibrary *lib, const char *primary_dir, const char *fallback_dir);
int  mc_stories_find_path(const McStoryLibrary *lib, const char *path);
int  mc_stories_find_album_for_idx(const McStoryLibrary *lib, int track_idx);

/* =========================================================================
 * 5. Built-in 100% Original Science & Logic Detective Mini-Cases
 * ========================================================================= */
#define MC_DET_CASE_COUNT 10

typedef struct {
    const char *title;
    const char *clue_summary;
    const char *voice_intro;
    const char *voice_solved;
    const char *choices[3];
    int correct_idx;
    int sprite_mob[3]; /* sprite index for each choice icon */
} McDetectiveCase;

extern const McDetectiveCase MC_DET_CASES[MC_DET_CASE_COUNT];

#endif /* MC_MEDIA_H */
