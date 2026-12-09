#define _POSIX_C_SOURCE 200809L
#include "../src/mc_learn.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Strict UTF-8 validator: rejects truncated/overlong/surrogate/invalid byte sequences */
static bool is_valid_utf8(const char *s) {
    if (!s) return false;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        if (*p < 0x80u) {
            p++;
        } else if ((*p & 0xE0u) == 0xC0u) {
            if ((p[1] & 0xC0u) != 0x80u) return false;
            uint32_t cp = ((uint32_t)(p[0] & 0x1Fu) << 6) | (uint32_t)(p[1] & 0x3Fu);
            if (cp < 0x80u) return false;
            p += 2;
        } else if ((*p & 0xF0u) == 0xE0u) {
            if ((p[1] & 0xC0u) != 0x80u || (p[2] & 0xC0u) != 0x80u) return false;
            uint32_t cp = ((uint32_t)(p[0] & 0x0Fu) << 12) |
                          ((uint32_t)(p[1] & 0x3Fu) << 6) |
                          (uint32_t)(p[2] & 0x3Fu);
            if (cp < 0x800u || (cp >= 0xD800u && cp <= 0xDFFFu)) return false;
            p += 3;
        } else if ((*p & 0xF8u) == 0xF0u) {
            if ((p[1] & 0xC0u) != 0x80u || (p[2] & 0xC0u) != 0x80u || (p[3] & 0xC0u) != 0x80u) return false;
            uint32_t cp = ((uint32_t)(p[0] & 0x07u) << 18) |
                          ((uint32_t)(p[1] & 0x3Fu) << 12) |
                          ((uint32_t)(p[2] & 0x3Fu) << 6) |
                          (uint32_t)(p[3] & 0x3Fu);
            if (cp < 0x10000u || cp > 0x10FFFFu) return false;
            p += 4;
        } else {
            return false;
        }
    }
    return true;
}

static bool ends_with(const char *s, const char *suf) {
    size_t ls = strlen(s), lf = strlen(suf);
    return ls >= lf && strcmp(s + ls - lf, suf) == 0;
}

static void assert_valid_learn_state(const McLearnState *ln) {
    assert(ln->correct_slot >= 0 && ln->correct_slot <= 2);
    assert(ln->selected_slot == -1);
    assert(!ln->answered_ok);
    assert(ln->prompt_main[0] != '\0');
    assert(ln->prompt_sub[0] != '\0');
    assert(ln->voice_clip[0] != '\0');
    assert(is_valid_utf8(ln->prompt_main));
    assert(is_valid_utf8(ln->prompt_sub));
    assert(is_valid_utf8(ln->voice_clip));
    assert(ends_with(ln->voice_clip, ".wav"));
    for (int i = 0; i < 3; i++) {
        assert(ln->choices[i][0] != '\0');
        assert(is_valid_utf8(ln->choices[i]));
    }
    assert(strcmp(ln->choices[0], ln->choices[1]) != 0);
    assert(strcmp(ln->choices[0], ln->choices[2]) != 0);
    assert(strcmp(ln->choices[1], ln->choices[2]) != 0);
}

static void test_helpers(void) {
    assert(mc_learn_math_mode_count() == 4);
    assert(mc_learn_hanzi_mode_count() == 2);
    for (int m = -4; m < 8; m++) {
        const char *mn = mc_learn_math_mode_name(m);
        assert(mn && mn[0] && is_valid_utf8(mn));
        const char *hn = mc_learn_hanzi_mode_name(m);
        assert(hn && hn[0] && is_valid_utf8(hn));
    }
    assert(mc_learn_eng_stage_item_count(0) == 13);
    assert(mc_learn_eng_stage_item_count(1) == 28);
    assert(mc_learn_eng_stage_item_count(2) == 43);
    assert(mc_learn_eng_stage_item_count(3) == 56);
    for (int s = 0; s < 4; s++) {
        const char *sn = mc_learn_eng_stage_name(s);
        assert(sn && sn[0] && is_valid_utf8(sn));
    }
    printf("[PASS] metadata helpers\n");
}

static void test_math_all_modes(void) {
    static const char *CN_NUMS[21] = {
        "零", "一", "二", "三", "四", "五", "六", "七", "八", "九",
        "十", "十一", "十二", "十三", "十四", "十五", "十六", "十七", "十八", "十九",
        "二十"
    };
    McAppState app;
    memset(&app, 0, sizeof(app));
    app.screen = MC_SCR_MATH;

    /* Mode 0: <=10 visual add/sub (50 questions) */
    app.learn.sub_mode = 0;
    app.learn.q_idx = 0;
    int m0_add = 0, m0_sub = 0;
    int prev_op = -1, prev_a = -1, prev_b = -1;
    for (int q = 0; q < 50; q++) {
        mc_learn_next_question(&app, 10000u + (uint64_t)q * 97u);
        const McLearnState *ln = &app.learn;
        assert_valid_learn_state(ln);
        assert(ln->math_op == MC_MATH_OP_ADD || ln->math_op == MC_MATH_OP_SUB);
        assert(mc_learn_math_is_visual10(ln));
        assert(ln->math_ans >= 1 && ln->math_ans <= 10);
        if (ln->math_op == MC_MATH_OP_ADD) {
            assert(ln->math_a >= 1 && ln->math_a <= 6);
            assert(ln->math_b >= 1 && ln->math_b <= 6);
            assert(ln->math_a + ln->math_b == ln->math_ans);
            assert(strcmp(ln->voice_clip, "v_math_add.wav") == 0);
            m0_add++;
        } else {
            assert(ln->math_a >= 3 && ln->math_a <= 10);
            assert(ln->math_b >= 1 && ln->math_b < ln->math_a);
            assert(ln->math_a - ln->math_b == ln->math_ans);
            assert(strcmp(ln->voice_clip, "v_math_sub.wav") == 0);
            m0_sub++;
        }
        assert(!(ln->math_op == prev_op && ln->math_a == prev_a && ln->math_b == prev_b));
        prev_op = ln->math_op; prev_a = ln->math_a; prev_b = ln->math_b;

        assert(atoi(ln->choices[ln->correct_slot]) == ln->math_ans);
        char num_buf[16];
        snprintf(num_buf, sizeof(num_buf), "%d", ln->math_ans);
        assert(mc_learn_match_stt(&app, num_buf) == ln->correct_slot);
        assert(mc_learn_match_stt(&app, CN_NUMS[ln->math_ans]) == ln->correct_slot);
    }
    assert(m0_add > 10 && m0_sub > 10);
    printf("[PASS] math mode 0 (<=10 add/sub: %d add, %d sub)\n", m0_add, m0_sub);

    /* Mode 1: <=20 carry/borrow add/sub with tips (50 questions) */
    app.learn.sub_mode = 1;
    app.learn.q_idx = 0;
    int m1_add = 0, m1_sub = 0;
    prev_op = -1; prev_a = -1; prev_b = -1;
    for (int q = 0; q < 50; q++) {
        mc_learn_next_question(&app, 20000u + (uint64_t)q * 131u);
        const McLearnState *ln = &app.learn;
        assert_valid_learn_state(ln);
        assert(ln->math_op == MC_MATH_OP_ADD || ln->math_op == MC_MATH_OP_SUB);
        assert(!mc_learn_math_is_visual10(ln));
        if (ln->math_op == MC_MATH_OP_ADD) {
            assert(ln->math_a >= 2 && ln->math_a <= 9);
            assert(ln->math_b >= 2 && ln->math_b <= 9);
            assert(ln->math_ans == ln->math_a + ln->math_b);
            assert(ln->math_ans >= 11 && ln->math_ans <= 18);
            assert(strncmp(ln->prompt_sub, "凑十: ", 8) == 0);
            int p1 = 0, p2 = 0, p3 = 0;
            assert(sscanf(ln->prompt_sub, "凑十: %d+%d+%d", &p1, &p2, &p3) == 3);
            assert(p1 + p2 == 10 && p1 + p2 + p3 == ln->math_ans);
            assert(strcmp(ln->voice_clip, "v_math_add20.wav") == 0);
            m1_add++;
        } else {
            assert(ln->math_a >= 11 && ln->math_a <= 18);
            assert(ln->math_b >= 2 && ln->math_b <= 9);
            assert(ln->math_b > ln->math_a - 10);
            assert(ln->math_ans == ln->math_a - ln->math_b);
            assert(ln->math_ans >= 2 && ln->math_ans <= 9);
            int s1 = 0, s2 = 0;
            assert(sscanf(ln->prompt_sub, "先减%d再减%d", &s1, &s2) == 2);
            assert(ln->math_a - s1 == 10 && s1 + s2 == ln->math_b);
            assert(strcmp(ln->voice_clip, "v_math_sub20.wav") == 0);
            m1_sub++;
        }
        assert(!(ln->math_op == prev_op && ln->math_a == prev_a && ln->math_b == prev_b));
        prev_op = ln->math_op; prev_a = ln->math_a; prev_b = ln->math_b;

        assert(atoi(ln->choices[ln->correct_slot]) == ln->math_ans);
        assert(mc_learn_match_stt(&app, CN_NUMS[ln->math_ans]) == ln->correct_slot);
    }
    assert(m1_add > 10 && m1_sub > 10);
    printf("[PASS] math mode 1 (<=20 carry/borrow: %d add, %d sub)\n", m1_add, m1_sub);

    /* Mode 2: Compare & Sequence (60 questions) */
    app.learn.sub_mode = 2;
    app.learn.q_idx = 0;
    int m2_cmp = 0, m2_seq = 0;
    int seen_gt = 0, seen_lt = 0, seen_eq = 0;
    for (int q = 0; q < 60; q++) {
        mc_learn_next_question(&app, 30000u + (uint64_t)q * 173u);
        const McLearnState *ln = &app.learn;
        assert_valid_learn_state(ln);
        assert(ln->math_op == MC_MATH_OP_CMP || ln->math_op == MC_MATH_OP_SEQ);
        if (ln->math_op == MC_MATH_OP_CMP) {
            m2_cmp++;
            assert(strcmp(ln->choices[0], ">") == 0);
            assert(strcmp(ln->choices[1], "<") == 0);
            assert(strcmp(ln->choices[2], "=") == 0);
            assert(strcmp(ln->prompt_sub, "谁更大呢") == 0);
            assert(strcmp(ln->voice_clip, "v_math_cmp.wav") == 0);
            if (ln->math_a > ln->math_b) {
                assert(ln->math_ans == MC_MATH_CMP_GT && ln->correct_slot == 0);
                assert(mc_learn_match_stt(&app, "大于") == 0);
                assert(mc_learn_match_stt(&app, "大") == 0);
                seen_gt++;
            } else if (ln->math_a < ln->math_b) {
                assert(ln->math_ans == MC_MATH_CMP_LT && ln->correct_slot == 1);
                assert(mc_learn_match_stt(&app, "小于") == 1);
                assert(mc_learn_match_stt(&app, "小") == 1);
                seen_lt++;
            } else {
                assert(ln->math_ans == MC_MATH_CMP_EQ && ln->correct_slot == 2);
                assert(mc_learn_match_stt(&app, "等于") == 2);
                assert(mc_learn_match_stt(&app, "一样大") == 2);
                seen_eq++;
            }
        } else {
            m2_seq++;
            assert(ln->math_ans >= 1 && ln->math_ans <= 20);
            assert(strcmp(ln->prompt_sub, "按规律填数") == 0);
            assert(strcmp(ln->voice_clip, "v_math_seq.wav") == 0);
            assert(atoi(ln->choices[ln->correct_slot]) == ln->math_ans);
            assert(mc_learn_match_stt(&app, CN_NUMS[ln->math_ans]) == ln->correct_slot);
        }
    }
    assert(m2_cmp == 30 && m2_seq == 30);
    assert(seen_gt > 0 && seen_lt > 0 && seen_eq > 0);
    printf("[PASS] math mode 2 (cmp=%d [>:%d <:%d =:%d], seq=%d)\n", m2_cmp, seen_gt, seen_lt, seen_eq, m2_seq);

    /* Mode 3: Group Mul / Equal-Share Div / Adventure Story (60 questions) */
    app.learn.sub_mode = 3;
    app.learn.q_idx = 0;
    int m3_mul = 0, m3_div = 0, m3_story = 0;
    for (int q = 0; q < 60; q++) {
        mc_learn_next_question(&app, 40000u + (uint64_t)q * 199u);
        const McLearnState *ln = &app.learn;
        assert_valid_learn_state(ln);
        assert(ln->math_ans >= 1 && ln->math_ans <= 20);
        assert(atoi(ln->choices[ln->correct_slot]) == ln->math_ans);
        if (ln->math_op == MC_MATH_OP_MUL) {
            assert(ln->math_a * ln->math_b == ln->math_ans);
            assert(strcmp(ln->voice_clip, "v_math_mul.wav") == 0);
            m3_mul++;
        } else if (ln->math_op == MC_MATH_OP_DIV) {
            assert(ln->math_b > 0 && (ln->math_a % ln->math_b) == 0);
            assert(ln->math_a / ln->math_b == ln->math_ans);
            assert(strcmp(ln->prompt_sub, "每人分几个") == 0);
            assert(strcmp(ln->voice_clip, "v_math_div.wav") == 0);
            m3_div++;
        } else if (ln->math_op == MC_MATH_OP_STORY) {
            assert(ln->math_a + ln->math_b == ln->math_ans ||
                   ln->math_a - ln->math_b == ln->math_ans);
            assert(strcmp(ln->voice_clip, "v_math_story.wav") == 0);
            m3_story++;
        } else {
            assert(0 && "unexpected math_op in mode 3");
        }
        assert(mc_learn_match_stt(&app, CN_NUMS[ln->math_ans]) == ln->correct_slot);
    }
    assert(m3_mul == 20 && m3_div == 20 && m3_story == 20);
    printf("[PASS] math mode 3 (mul=%d, div=%d, story=%d)\n", m3_mul, m3_div, m3_story);

    /* Explicit Math STT tests for 0..20, "两", digit boundaries, and comparison phrases */
    app.learn.math_op = MC_MATH_OP_ADD;
    for (int v = 0; v <= 20; v++) {
        int d1 = (v + 1 <= 20) ? (v + 1) : 0;
        int d2 = (v + 2 <= 20) ? (v + 2) : 1;
        snprintf(app.learn.choices[0], sizeof(app.learn.choices[0]), "%d", d1);
        snprintf(app.learn.choices[1], sizeof(app.learn.choices[1]), "%d", v);
        snprintf(app.learn.choices[2], sizeof(app.learn.choices[2]), "%d", d2);
        app.learn.correct_slot = 1;
        assert(mc_learn_match_stt(&app, CN_NUMS[v]) == 1);
        char dbuf[24];
        snprintf(dbuf, sizeof(dbuf), "是%d呀", v);
        assert(mc_learn_match_stt(&app, dbuf) == 1);
    }
    /* Test "两" == 2 and digit boundary isolation ("12" must not match "1" or "2") */
    snprintf(app.learn.choices[0], sizeof(app.learn.choices[0]), "1");
    snprintf(app.learn.choices[1], sizeof(app.learn.choices[1]), "2");
    snprintf(app.learn.choices[2], sizeof(app.learn.choices[2]), "3");
    assert(mc_learn_match_stt(&app, "两个") == 1);
    assert(mc_learn_match_stt(&app, "12") == -1);
    /* Test "二十" vs "十"/"二" preference */
    snprintf(app.learn.choices[0], sizeof(app.learn.choices[0]), "2");
    snprintf(app.learn.choices[1], sizeof(app.learn.choices[1]), "10");
    snprintf(app.learn.choices[2], sizeof(app.learn.choices[2]), "20");
    assert(mc_learn_match_stt(&app, "二十") == 2);
    assert(mc_learn_match_stt(&app, "十") == 1);
    assert(mc_learn_match_stt(&app, "二") == 0);
    printf("[PASS] math STT 0..20 + comparison + boundary isolation\n");
}

static void test_english_56_and_stages(void) {
    assert(MC_ENG_COUNT == 56);

    /* Validate every static English item */
    for (int i = 0; i < MC_ENG_COUNT; i++) {
        const McEngItem *it = &MC_ENG_ITEMS[i];
        assert(it->answer && it->answer[0] && is_valid_utf8(it->answer));
        assert(it->tiles && it->tiles[0] && is_valid_utf8(it->tiles));
        assert(it->cue && it->cue[0] && is_valid_utf8(it->cue));
        assert(it->voice && ends_with(it->voice, ".wav"));
        assert(it->d1 && it->d1[0] && strcmp(it->answer, it->d1) != 0);
        assert(it->d2 && it->d2[0] && strcmp(it->answer, it->d2) != 0);
        assert(strcmp(it->d1, it->d2) != 0);
        assert(it->stt_aliases && it->stt_aliases[0] && is_valid_utf8(it->stt_aliases));
        assert(it->stage <= 3);
        assert(it->prop_icon >= 0 && it->prop_icon <= 5);
        assert(strlen(it->tiles) < 32 && strlen(it->cue) < 32);
        assert(strlen(it->answer) < 16 && strlen(it->d1) < 16 && strlen(it->d2) < 16);
        assert(strlen(it->voice) < 48);
        for (int j = 0; j < i; j++) {
            assert(strcmp(MC_ENG_ITEMS[j].answer, it->answer) != 0);
        }
    }

    /* Check all 24 new words exist in expected stages */
    static const struct { const char *w; uint8_t st; } NEW_WORDS[24] = {
        {"pat",0},{"sit",0},{"pin",0},{"tap",0},
        {"pig",1},{"hen",1},{"fox",1},{"bug",1},{"bat",1},{"map",1},
        {"red",2},{"big",2},{"egg",2},{"jam",2},{"cup",2},{"hat",2},{"bed",2},{"bus",2},
        {"box",3},{"van",3},{"zip",3},{"web",3},{"run",3},{"hop",3},
    };
    for (int k = 0; k < 24; k++) {
        bool found = false;
        for (int i = 0; i < MC_ENG_COUNT; i++) {
            if (strcmp(MC_ENG_ITEMS[i].answer, NEW_WORDS[k].w) == 0) {
                assert(MC_ENG_ITEMS[i].stage == NEW_WORDS[k].st);
                assert(MC_ENG_ITEMS[i].is_blend);
                char expect_v[48];
                snprintf(expect_v, sizeof(expect_v), "v_eng_w_%.20s.wav", NEW_WORDS[k].w);
                assert(strcmp(MC_ENG_ITEMS[i].voice, expect_v) == 0);
                found = true;
                break;
            }
        }
        assert(found);
    }

    McAppState app;
    memset(&app, 0, sizeof(app));
    app.screen = MC_SCR_ENGLISH;

    /* Stage 0 warm-up order: m -> a -> t -> mat */
    app.col.stats.eng_stage = 0;
    app.learn.q_idx = 0;
    const char *warmup[4] = { "m", "a", "t", "mat" };
    for (int i = 0; i < 4; i++) {
        mc_learn_next_question(&app, 50000u + (uint64_t)i * 100u);
        assert_valid_learn_state(&app.learn);
        assert(strcmp(MC_ENG_ITEMS[app.learn.eng_item_id].answer, warmup[i]) == 0);
    }

    /* Test stage filtering across all 4 stages & full 56-item coverage at Stage 3 */
    bool seen_all[MC_ENG_COUNT] = {0};
    for (int stage = 0; stage < 4; stage++) {
        app.col.stats.eng_stage = stage;
        app.learn.q_idx = (stage == 0) ? 4 : 0;
        int iters = (stage == 3) ? 600 : 120;
        for (int q = 0; q < iters; q++) {
            mc_learn_next_question(&app, 60000u + (uint64_t)stage * 10000u + (uint64_t)q * 83u);
            assert_valid_learn_state(&app.learn);
            int eid = app.learn.eng_item_id;
            assert(eid >= 0 && eid < MC_ENG_COUNT);
            assert(MC_ENG_ITEMS[eid].stage <= (uint8_t)stage);
            assert(strcmp(app.learn.choices[app.learn.correct_slot], MC_ENG_ITEMS[eid].answer) == 0);
            if (stage == 3) seen_all[eid] = true;
        }
    }
    for (int i = 0; i < MC_ENG_COUNT; i++) {
        assert(seen_all[i]);
    }

    /* Test STT matching for every single one of the 56 English items + word-boundary check */
    for (int i = 0; i < MC_ENG_COUNT; i++) {
        const McEngItem *it = &MC_ENG_ITEMS[i];
        app.learn.eng_item_id = i;
        app.learn.correct_slot = i % 3;
        snprintf(app.learn.choices[app.learn.correct_slot], 16, "%.15s", it->answer);
        snprintf(app.learn.choices[(i + 1) % 3], 16, "%.15s", it->d1);
        snprintf(app.learn.choices[(i + 2) % 3], 16, "%.15s", it->d2);
        assert(mc_learn_match_stt(&app, it->answer) == app.learn.correct_slot);
    }
    /* Word-boundary check: when answer is "at" and distractor is "sat", saying "sat" matches "sat", NOT "at"! */
    app.learn.eng_item_id = 7; /* "at" */
    assert(strcmp(MC_ENG_ITEMS[7].answer, "at") == 0);
    app.learn.correct_slot = 0;
    snprintf(app.learn.choices[0], 16, "at");
    snprintf(app.learn.choices[1], 16, "sat");
    snprintf(app.learn.choices[2], 16, "mat");
    assert(mc_learn_match_stt(&app, "sat") == 1);
    assert(mc_learn_match_stt(&app, "mat") == 2);
    assert(mc_learn_match_stt(&app, "at") == 0);

    printf("[PASS] english 56 items + 4-stage filter + warmup + STT\n");
}

static void build_fill_answer(const McHanziItem *it, char *out, size_t sz) {
    size_t pos = 0;
    for (const char *p = it->fill_tmpl; *p && pos + 1 < sz; p++) {
        if (*p == ' ') continue;
        if (*p == '_') {
            size_t l = strlen(it->ch);
            assert(pos + l < sz);
            memcpy(out + pos, it->ch, l);
            pos += l;
        } else {
            out[pos++] = *p;
        }
    }
    out[pos] = '\0';
}

static void test_hanzi_84_and_dual_modes(void) {
    assert(MC_HANZI_COUNT == 84);

    /* Validate all 84 static Hanzi entries */
    for (int i = 0; i < MC_HANZI_COUNT; i++) {
        const McHanziItem *it = &MC_HANZI_ITEMS[i];
        assert(it->ch && strlen(it->ch) == 3 && is_valid_utf8(it->ch));
        assert(it->d1 && strlen(it->d1) == 3 && is_valid_utf8(it->d1));
        assert(it->d2 && strlen(it->d2) == 3 && is_valid_utf8(it->d2));
        assert(strcmp(it->ch, it->d1) != 0);
        assert(strcmp(it->ch, it->d2) != 0);
        assert(strcmp(it->d1, it->d2) != 0);
        assert(it->word && it->word[0] && strlen(it->word) < 32 && is_valid_utf8(it->word));
        char expect_v[32];
        snprintf(expect_v, sizeof(expect_v), "v_hz_%02d.wav", i);
        assert(strcmp(it->voice, expect_v) == 0);
        /* Safe sprite index check: -1 (with special_icon 0..9) or 0..MC_MOB_COUNT-1 */
        if (it->mob_sprite < 0) {
            assert(it->mob_sprite == -1);
            assert(it->special_icon >= 0 && it->special_icon <= 9);
        } else {
            assert(it->mob_sprite >= 0 && it->mob_sprite < MC_MOB_COUNT);
        }
        /* Fill-in-the-blank template & hint quality checks */
        assert(it->fill_tmpl && it->fill_tmpl[0] && strlen(it->fill_tmpl) < 32 && is_valid_utf8(it->fill_tmpl));
        assert(it->fill_hint && it->fill_hint[0] && strlen(it->fill_hint) < 32 && is_valid_utf8(it->fill_hint));
        assert(strchr(it->fill_tmpl, '_') != NULL);
        assert(strstr(it->fill_tmpl, it->ch) == NULL); /* Never spoil answer in blank template! */
        assert(strstr(it->fill_hint, it->ch) == NULL); /* Never spoil answer in hint! */
        /* Unique across all 84 characters */
        for (int j = 0; j < i; j++) {
            assert(strcmp(MC_HANZI_ITEMS[j].ch, it->ch) != 0);
        }
    }

    McAppState app;
    memset(&app, 0, sizeof(app));
    app.screen = MC_SCR_HANZI;

    /* Mode 0: 听音找字 (800 samples to verify all 84 chars reachable + zero corruption) */
    app.learn.sub_mode = MC_HANZI_MODE_LISTEN;
    app.learn.q_idx = 0;
    bool seen_m0[MC_HANZI_COUNT] = {0};
    for (int q = 0; q < 800; q++) {
        mc_learn_next_question(&app, 80000u + (uint64_t)q * 71u);
        assert_valid_learn_state(&app.learn);
        int hid = app.learn.hanzi_id;
        assert(hid >= 0 && hid < MC_HANZI_COUNT);
        const McHanziItem *it = &MC_HANZI_ITEMS[hid];
        assert(strcmp(app.learn.prompt_main, it->ch) == 0);
        assert(strcmp(app.learn.prompt_sub, it->word) == 0);
        assert(strcmp(app.learn.voice_clip, it->voice) == 0);
        assert(strcmp(app.learn.choices[app.learn.correct_slot], it->ch) == 0);
        assert(mc_learn_match_stt(&app, it->ch) == app.learn.correct_slot);
        assert(mc_learn_match_stt(&app, it->word) == app.learn.correct_slot);
        seen_m0[hid] = true;
    }
    for (int i = 0; i < MC_HANZI_COUNT; i++) assert(seen_m0[i]);

    /* Mode 1: 组词填空 (800 samples to verify all 84 chars reachable + completed phrase STT!) */
    app.learn.sub_mode = MC_HANZI_MODE_FILL;
    app.learn.q_idx = 0;
    bool seen_m1[MC_HANZI_COUNT] = {0};
    for (int q = 0; q < 800; q++) {
        mc_learn_next_question(&app, 90000u + (uint64_t)q * 73u);
        assert_valid_learn_state(&app.learn);
        int hid = app.learn.hanzi_id;
        assert(hid >= 0 && hid < MC_HANZI_COUNT);
        const McHanziItem *it = &MC_HANZI_ITEMS[hid];
        assert(strcmp(app.learn.prompt_main, it->fill_tmpl) == 0);
        assert(strcmp(app.learn.prompt_sub, it->fill_hint) == 0);
        assert(strcmp(app.learn.voice_clip, "v_hz_fill_mode.wav") == 0);
        assert(strcmp(app.learn.choices[app.learn.correct_slot], it->ch) == 0);
        assert(mc_learn_match_stt(&app, it->ch) == app.learn.correct_slot);
        char full[32];
        build_fill_answer(it, full, sizeof(full));
        assert(is_valid_utf8(full));
        assert(mc_learn_match_stt(&app, full) == app.learn.correct_slot);
        seen_m1[hid] = true;
    }
    for (int i = 0; i < MC_HANZI_COUNT; i++) assert(seen_m1[i]);

    /* Specific anti-distractor regression test: "熊" ("大 _ 猫") with "猫" in slot 0 and "熊" in slot 2 */
    app.learn.sub_mode = MC_HANZI_MODE_FILL;
    app.learn.hanzi_id = 15; /* 熊 */
    app.learn.correct_slot = 2;
    snprintf(app.learn.choices[0], 16, "猫");
    snprintf(app.learn.choices[1], 16, "狼");
    snprintf(app.learn.choices[2], 16, "熊");
    assert(mc_learn_match_stt(&app, "大熊猫") == 2);
    assert(mc_learn_match_stt(&app, "猫") == 0);

    printf("[PASS] hanzi 84 items + listen/fill dual modes + UTF-8 & STT\n");
}

int main(void) {
    test_helpers();
    test_math_all_modes();
    test_english_56_and_stages();
    test_hanzi_84_and_dual_modes();
    printf("=== ALL test_mc_learn TESTS PASSED ===\n");
    return 0;
}
