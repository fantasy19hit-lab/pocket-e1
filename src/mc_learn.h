#ifndef MC_LEARN_H
#define MC_LEARN_H

#include "mc_ui.h"
#include <stdbool.h>
#include <stdint.h>

#define MC_ENG_COUNT        56
#define MC_HANZI_COUNT      84
#define MC_ENG_STAGE_COUNT  4
#define MC_MATH_MODE_COUNT  4
#define MC_HANZI_MODE_COUNT 2

typedef enum {
    MC_FX_GOLD = 0,
    MC_FX_FIRE,
    MC_FX_RAIN,
    MC_FX_BOLT,
    MC_FX_WIND,
    MC_FX_SNOW,
    MC_FX_LEAF,
} McHanziFx;

typedef enum {
    MC_MATH_OP_ADD   = 0,  /* <=10 visual add (mode 0) or <=20 carry add (mode 1) */
    MC_MATH_OP_SUB   = 1,  /* <=10 visual sub (mode 0) or <=20 borrow sub (mode 1) */
    MC_MATH_OP_MUL   = 2,  /* visual grouped multiplication (mode 3) */
    MC_MATH_OP_CMP   = 3,  /* compare numbers/expressions: >, <, = (mode 2) */
    MC_MATH_OP_SEQ   = 4,  /* pattern sequence fill-in: 2, 4, 6, ? (mode 2) */
    MC_MATH_OP_DIV   = 5,  /* equal sharing intro: 6个分2人 (mode 3) */
    MC_MATH_OP_STORY = 6,  /* adventure story add/sub (mode 3) */
} McMathOp;

#define MC_MATH_CMP_LT (-1)
#define MC_MATH_CMP_EQ   0
#define MC_MATH_CMP_GT   1

typedef enum {
    MC_HANZI_MODE_LISTEN = 0, /* 听音找字 */
    MC_HANZI_MODE_FILL   = 1, /* 组词填空 */
} McHanziMode;

typedef struct {
    const char *answer;       /* e.g. "m", "a", "t", "mat" */
    const char *tiles;        /* e.g. "m" or "m-a-t" */
    const char *cue;          /* short kid-friendly cue e.g. "嗯" or "小地毯" */
    const char *voice;        /* wav filename in assets/voice/ */
    const char *d1;           /* distractor 1 */
    const char *d2;           /* distractor 2 */
    const char *stt_aliases;  /* pipe-separated fuzzy ASR tokens */
    uint8_t stage;            /* 0=基础6音, 1=进阶词, 2=扩展音, 3=26字母全开 */
    bool is_blend;
    int prop_icon;            /* 0=abc, 1=mat, 2=apple, 3=sun, 4=cat, 5=dog */
} McEngItem;

typedef struct {
    const char *ch;           /* single Hanzi UTF-8 */
    const char *word;         /* 2-3 char word cue */
    const char *voice;        /* wav filename in assets/voice/ */
    const char *d1;
    const char *d2;
    McHanziFx fx;
    int mob_sprite;           /* >=0 uses MC_MOBS[mob_sprite] (0..35), <0 uses special icon */
    int special_icon;         /* 0=fire, 1=rain, 2=bolt, 3=sun, 4=tree, 5=fish, 6=star, 7=gem, 8=wave, 9=fly */
    const char *fill_tmpl;    /* mode 1 组词填空 template, e.g. "大 _ 猫" */
    const char *fill_hint;    /* mode 1 kid-friendly clue, e.g. "黑白爱吃竹" */
} McHanziItem;

extern const McEngItem   MC_ENG_ITEMS[MC_ENG_COUNT];
extern const McHanziItem MC_HANZI_ITEMS[MC_HANZI_COUNT];

/* Generate next question for MC_SCR_ENGLISH / MC_SCR_MATH / MC_SCR_HANZI */
void mc_learn_next_question(McAppState *app, uint64_t now_ms);

/* Match an online STT transcript against the 3 choices; returns 0..2 or -1 */
int  mc_learn_match_stt(const McAppState *app, const char *stt_text);

/* UI helper metadata accessors for mc_ui.c */
int         mc_learn_math_mode_count(void);
const char *mc_learn_math_mode_name(int mode);
int         mc_learn_hanzi_mode_count(void);
const char *mc_learn_hanzi_mode_name(int mode);
const char *mc_learn_eng_stage_name(int stage);
int         mc_learn_eng_stage_item_count(int stage);
bool        mc_learn_math_is_visual10(const McLearnState *ln);

#endif /* MC_LEARN_H */
