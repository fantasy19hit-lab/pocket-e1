#ifndef MC_ISLAND_H
#define MC_ISLAND_H

#include <stdbool.h>
#include <stdint.h>

/* --------------------------------------------------------------------------
 * Pocket-E1 Island Camping — 2D Top-Down Pixel Survival & Cozy Camping Game
 * Designed for young kids on Sogou E1 (320x320 0xAARRGGBB framebuffer).
 * Self-contained module with zero dependency on mc_ui.h / mc_font.h.
 * -------------------------------------------------------------------------- */

#define MC_ISL_FB_W          320
#define MC_ISL_FB_H          320
#define MC_ISL_MAP_W         20
#define MC_ISL_MAP_H         16
#define MC_ISL_TILE_PX       32   /* 16x16 sprite scaled 2x */

#define MC_ISL_HUD_H         36   /* Top status HUD: y = 0..35 */
#define MC_ISL_VIEW_Y        36   /* 2D map viewport: y = 36..257 (222px) */
#define MC_ISL_VIEW_H        222
#define MC_ISL_BAR_Y         258  /* Bottom wooden action bar: y = 258..319 (62px) */
#define MC_ISL_BAR_H         62

#define MC_ISL_DAY_MS        90000u /* 90 seconds per cozy day/night cycle */
#define MC_ISL_MAX_CRITTERS  14
#define MC_ISL_MAX_PATH      64
#define MC_ISL_MAX_PARTICLES 20

typedef enum {
    MC_ISL_MODE_SURVIVAL = 0, /* Hunger, thirst, energy, day/night, rain, raft goal */
    MC_ISL_MODE_CREATIVE = 1, /* Peaceful exploration & free island building */
} McIslandMode;

typedef enum {
    MC_ISL_VIEW_MENU = 0,     /* Mode selector (Survival / Creative + New Island) */
    MC_ISL_VIEW_PLAY,         /* Main 2D top-down exploration */
    MC_ISL_VIEW_BAG,          /* Eat / drink / roast / call learning airdrop */
    MC_ISL_VIEW_BUILD,        /* Campfire, Shelter, Cabin, Flower, Fruit Tree, Raft */
    MC_ISL_VIEW_MINIGAME,     /* Fishing / Crab catching timing bar */
    MC_ISL_VIEW_RESULT,       /* Raft victory OR gentle survival sleep summary */
} McIslandView;

typedef enum {
    MC_ISL_TERR_DEEP_WATER = 0,
    MC_ISL_TERR_SHALLOW_WATER,
    MC_ISL_TERR_SAND,
    MC_ISL_TERR_GRASS,
    MC_ISL_TERR_GRASS_FLOWER,
    MC_ISL_TERR_STREAM,
    MC_ISL_TERR_ROCK_SLOPE,
} McIslandTerrain;

typedef enum {
    MC_ISL_OBJ_NONE = 0,
    MC_ISL_OBJ_PALM_TREE,
    MC_ISL_OBJ_FRUIT_TREE,
    MC_ISL_OBJ_WOOD_PILE,
    MC_ISL_OBJ_STONE_ORE,
    MC_ISL_OBJ_SHELL_BOTTLE,
    MC_ISL_OBJ_FLOWER_BUSH,
    MC_ISL_OBJ_CAMPFIRE_OFF,
    MC_ISL_OBJ_CAMPFIRE_ON,
    MC_ISL_OBJ_SHELTER,
    MC_ISL_OBJ_CABIN,
    MC_ISL_OBJ_RAFT,
    MC_ISL_OBJ_AIRDROP,
} McIslandObj;

typedef enum {
    MC_ISL_WEATHER_SUNNY = 0,
    MC_ISL_WEATHER_RAIN  = 1,
} McIslandWeather;

typedef enum {
    MC_ISL_CRITTER_NONE = 0,
    MC_ISL_CRITTER_FISH = 1,
    MC_ISL_CRITTER_CRAB = 2,
} McIslandCritterKind;

typedef enum {
    MC_ISL_BUILD_CAMPFIRE = 0, /* 2 wood, 1 stone */
    MC_ISL_BUILD_SHELTER  = 1, /* 4 wood, 2 leaf  */
    MC_ISL_BUILD_CABIN    = 2, /* 8 wood, 4 stone */
    MC_ISL_BUILD_FLOWER   = 3, /* 1 fruit (free in creative) */
    MC_ISL_BUILD_TREE     = 4, /* 2 fruit (free in creative) */
    MC_ISL_BUILD_RAFT     = 5, /* 12 wood, 6 stone */
    MC_ISL_BUILD_COUNT    = 6,
} McIslandBuildId;

/* Decoupled physical key codes (maps cleanly to McEventType in mc_hw.h) */
typedef enum {
    MC_ISL_KEY_REC = 1,       /* Main front button: interact / catch / confirm */
    MC_ISL_KEY_MARK,          /* Side mark button: toggle build / switch menu mode */
    MC_ISL_KEY_STOP,          /* Side stop button: close panel / back / exit home */
    MC_ISL_KEY_VOL_UP,        /* Optional quick selection up */
    MC_ISL_KEY_VOL_DOWN,      /* Optional quick selection down */
} McIslandKey;

typedef struct {
    int wood;
    int stone;
    int leaf;
    int fruit;
    int fish_raw;
    int crab_raw;
    int fish_cooked;
    int water_bottle;
} McIslandInv;

typedef struct {
    bool     valid;
    int      mode;              /* McIslandMode */
    uint32_t seed;
    int      day;               /* Starts at 1 */
    uint32_t day_ms;            /* 0 .. MC_ISL_DAY_MS - 1 */
    int      weather;           /* McIslandWeather */
    int      food;              /* 0..100 */
    int      water;             /* 0..100 */
    int      energy;            /* 0..100 */
    int      player_tx;
    int      player_ty;
    McIslandInv inv;
    bool     has_raft;
    bool     raft_celebrated;
    bool     camping_over;      /* Gentle sleep-out end in survival */
    uint8_t  terrain[MC_ISL_MAP_H][MC_ISL_MAP_W];
    uint8_t  obj[MC_ISL_MAP_H][MC_ISL_MAP_W];
} McIslandSlot;

typedef struct {
    bool     active;
    uint8_t  kind;              /* McIslandCritterKind */
    int      tx, ty;
    float    x_f, y_f;
    float    from_x, from_y;
    uint64_t move_start_ms;
    uint64_t next_move_ms;
    uint64_t respawn_at_ms;
} McIslandCritter;

typedef struct {
    bool     active;
    float    x, y;              /* World-space pixels */
    float    vx, vy;
    uint32_t color;
    uint64_t born_ms;
    uint32_t life_ms;
} McIslandParticle;

/* Output feedback events for host integration (audio, LED, haptic, airdrop, exit) */
typedef struct {
    char sfx[48];               /* e.g. "click.wav", "fly_score.wav", "fireworks.wav" */
    char voice[48];             /* e.g. "v_island_fish_ok.wav" */
    int  vibrate_ms;            /* >0 triggers haptic motor */
    bool led_set;
    int  led_color;             /* 0..6 matching mc_hw_led_set */
    int  led_pwm;               /* 0..255 */
    bool request_learning_airdrop; /* Host can launch 2-question learning quiz then call grant_airdrop */
    bool request_exit_home;     /* Return to Pocket-E1 home screen */
    bool state_dirty;           /* Persistent save updated / recommended */
} McIslandEvents;

/* Optional UTF-8 text draw hook so mc_ui.c can render native CJK fonts while
 * standalone tests can run with NULL or custom bitmap/font callback.
 * size_tier: 0=small(24px), 1=medium(28px), 2=hero(36px).
 */
typedef void (*McIslandDrawTextFn)(uint32_t *fb, int x, int y, const char *utf8,
                                   uint32_t color, int size_tier, bool centered, void *user);

typedef struct {
    char         data_dir[224];
    McIslandView view;
    McIslandMode active_mode;
    int          menu_sel;      /* 0=Survival, 1=Creative */

    /* Persistent dual-mode slots + lifetime honors */
    McIslandSlot slots[2];
    int          best_days;
    int          total_fish;
    int          total_crabs;
    int          total_rafts;

    /* Live world runtime state (mirrors slots[active_mode]) */
    McIslandSlot cur;
    McIslandCritter critters[MC_ISL_MAX_CRITTERS];
    int          critter_count;

    /* Smooth player motion & BFS pathfinding */
    float        px_f, py_f;    /* Tile coordinates as floats */
    float        step_from_x, step_from_y;
    uint64_t     step_start_ms;
    bool         stepping;
    bool         facing_left;
    int          path_x[MC_ISL_MAX_PATH];
    int          path_y[MC_ISL_MAX_PATH];
    int          path_len;
    int          path_idx;
    int          pending_act;   /* 0=none, 1=tile_obj, 2=critter, 3=stream */
    int          pending_tx;
    int          pending_ty;
    int          pending_critter_idx;

    /* Smooth camera (world pixel top-left) */
    float        cam_x, cam_y;

    /* Fishing / Crabbing timing mini-game */
    int          mg_kind;       /* MC_ISL_CRITTER_FISH or MC_ISL_CRITTER_CRAB */
    int          mg_critter_idx;
    float        mg_cursor;     /* 0.0 .. 1.0 */
    float        mg_dir;        /* +1.0 or -1.0 */
    float        mg_speed;      /* units per second */
    float        mg_zone_start;
    float        mg_zone_end;
    int          mg_result;     /* 0=active, 1=success, -1=miss */
    uint64_t     mg_result_until_ms;

    /* Airdrop parachute drop animation */
    bool         airdrop_anim;
    int          airdrop_tx, airdrop_ty;
    uint64_t     airdrop_start_ms;
    bool         airdrop_pending_quiz;

    /* Survival stat decay accumulators & tick tracking */
    uint64_t     last_tick_ms;
    float        food_acc;
    float        water_acc;
    float        energy_acc;
    bool         low_warned;
    uint32_t     rng_state;

    /* Visual toast & particles */
    char         toast[64];
    uint64_t     toast_until_ms;
    McIslandParticle particles[MC_ISL_MAX_PARTICLES];

    /* Result screen flag: true = Raft Victory, false = Sleep-out */
    bool         result_victory;

    /* Optional text callback */
    McIslandDrawTextFn text_fn;
    void              *text_user;
} McIslandState;

/* Lifecycle & Persistence (<data_dir>/island.conf via atomic rename) */
void mc_island_init(McIslandState *st, const char *data_dir);
bool mc_island_load(McIslandState *st);
bool mc_island_save(const McIslandState *st);

/* Optional UTF-8 text rendering hook */
void mc_island_set_text_cb(McIslandState *st, McIslandDrawTextFn fn, void *user);

/* Start a fresh random 20x16 island for given mode and seed (seed==0 picks default) */
void mc_island_new_game(McIslandState *st, McIslandMode mode, uint32_t seed, uint64_t now_ms);

/* Enter a mode from menu (resumes saved slot if valid, otherwise generates a new island) */
void mc_island_enter_mode(McIslandState *st, McIslandMode mode, uint64_t now_ms, McIslandEvents *out_ev);

/* Periodic update (movement, critters, day/night, weather, survival meters, mini-game) */
void mc_island_tick(McIslandState *st, uint64_t now_ms, McIslandEvents *out_ev);

/* Touch input (320x320 screen coordinates) */
void mc_island_handle_tap(McIslandState *st, int x, int y, uint64_t now_ms, McIslandEvents *out_ev);

/* Physical key input (McIslandKey) */
void mc_island_handle_key(McIslandState *st, int key_id, uint64_t now_ms, McIslandEvents *out_ev);

/* Grant learning reward airdrop: drops animated supply crate (2 cooked fish + 2 water + 3 wood) */
void mc_island_grant_airdrop(McIslandState *st, uint64_t now_ms);

/* Pure 320x320 0xAARRGGBB software pixel renderer */
void mc_island_render_world(const McIslandState *st, uint32_t *fb, uint64_t now_ms);

/* Helpers useful for host integration / testing */
bool mc_island_can_request_airdrop(const McIslandState *st);
bool mc_island_is_night(const McIslandState *st);
bool mc_island_has_nearby_shelter(const McIslandState *st);
bool mc_island_has_nearby_fire(const McIslandState *st);

#endif /* MC_ISLAND_H */
