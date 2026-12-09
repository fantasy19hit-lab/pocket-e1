#define _POSIX_C_SOURCE 200809L
#include "mc_media.h"
#include "mc_hw.h"

#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

/* =========================================================================
 * 1. User-Configurable Internet Radio List (/userdata/mc-e1/radio.conf)
 *    Format per line: Name|Tag|https://stream.example.com/live.mp3
 * ========================================================================= */
static void trim_ws(char *s) {
    if (!s) return;
    char *start = s;
    while (*start && (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n')) start++;
    if (start != s) memmove(s, start, strlen(start) + 1);
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) {
        s[--n] = '\0';
    }
}

int mc_radio_load_conf(const char *conf_path, McRadioList *out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!conf_path || !conf_path[0]) return 0;
    FILE *f = fopen(conf_path, "r");
    if (!f) return 0;

    char line[512];
    while (out->count < MC_RADIO_MAX && fgets(line, sizeof(line), f)) {
        trim_ws(line);
        if (!line[0] || line[0] == '#') continue;
        char *p1 = strchr(line, '|');
        if (!p1) continue;
        *p1++ = '\0';
        char *p2 = strchr(p1, '|');
        if (!p2) continue;
        *p2++ = '\0';

        trim_ws(line);
        trim_ws(p1);
        trim_ws(p2);
        if (!line[0]) continue;
        if (strncmp(p2, "http://", 7) != 0 && strncmp(p2, "https://", 8) != 0) continue;

        /* Reject control characters in URL */
        bool bad = false;
        for (const char *c = p2; *c; c++) {
            if ((unsigned char)*c < 0x21u || *c == '\'' || *c == '"' || *c == '`') {
                bad = true;
                break;
            }
        }
        if (bad) continue;

        McRadioStation *st = &out->items[out->count];
        snprintf(st->name, sizeof(st->name), "%.63s", line);
        snprintf(st->tag, sizeof(st->tag), "%.23s", p1[0] ? p1 : "电台");
        snprintf(st->url, sizeof(st->url), "%.255s", p2);
        out->count++;
    }
    fclose(f);
    return out->count;
}

/* =========================================================================
 * 2. Built-in 100% Original Interactive Science & Logic Detective Mini-Cases (10 Cases!)
 * ========================================================================= */
const McDetectiveCase MC_DET_CASES[MC_DET_CASE_COUNT] = {
    {
        "消失的红宝石",
        "通风口有红羽毛",
        "v_det_1a",
        "v_det_1b",
        { "七彩鹦鹉", "苔原石像", "灰灰小狼" },
        0,
        { 8, 0, 11 }
    },
    {
        "深夜的蓝脚印",
        "蓝色音符和苹果核",
        "v_det_2a",
        "v_det_2b",
        { "竹林熊猫", "音符精灵", "火花芽" },
        1,
        { 13, 9, 6 }
    },
    {
        "阁楼里的叮当声",
        "大风吹动了窗户",
        "v_det_3a",
        "v_det_3b",
        { "白骨骑士", "云朵精灵", "小风铃" },
        2,
        { 19, 21, 23 }
    },
    {
        "失踪草莓蛋糕",
        "桌边留下蜂蜜和小翅膀",
        "v_det_4a",
        "v_det_4b",
        { "嗡嗡蜜蜂", "橘子小猫", "粉粉小猪" },
        0,
        { 23, 28, 3 }
    },
    {
        "灯塔里的荧光",
        "走廊漂浮青色水泡",
        "v_det_5a",
        "v_det_5b",
        { "冰晶企鹅", "发光水母", "珊瑚海龟" },
        1,
        { 33, 30, 29 }
    },
    {
        "草地上的暖脚印",
        "草坪暖呼呼还有火星",
        "v_det_6a",
        "v_det_6b",
        { "荷叶青蛙", "云朵绵羊", "炽焰火灵" },
        2,
        { 24, 5, 14 }
    },
    {
        "会转圈的齿轮",
        "发条咔哒咔哒响",
        "v_det_7a",
        "v_det_7b",
        { "发条机甲", "橡果旅人", "水泡龙" },
        0,
        { 18, 2, 10 }
    },
    {
        "竹笋失踪之谜",
        "大黑脚印和树下呼噜",
        "v_det_8a",
        "v_det_8b",
        { "机灵小狐", "竹林熊猫", "雪白熊宝" },
        1,
        { 12, 13, 26 }
    },
    {
        "消失冰块雕像",
        "大太阳晒了一上午",
        "v_det_9a",
        "v_det_9b",
        { "雪球雪人", "橘子小猫", "晒化了" },
        2,
        { 22, 28, 10 }
    },
    {
        "深海里的亮光",
        "漆黑海底飘着小灯笼",
        "v_det_10a",
        "v_det_10b",
        { "灯笼鱼", "刺球河豚", "海浪海豚" },
        0,
        { 31, 32, 25 }
    },
};

/* =========================================================================
 * 3. Standards-Compliant QR Code Encoder (ISO/IEC 18004 v4-L, v5-L, v7-L)
 *    - v4-L: 33x33, 1 RS block (80 data + 20 EC), <= 78 bytes
 *    - v5-L: 37x37, 1 RS block (108 data + 26 EC), <= 106 bytes
 *    - v7-L: 45x45, 2 RS blocks (2x78 data + 2x20 EC, BCH ver info 0x07C94), <= 154 bytes
 *      Supports long URLs up to 154 bytes (ISO/IEC 18004 v4-L / v5-L / v7-L)!
 * ========================================================================= */
static uint8_t gf_mul(uint8_t a, uint8_t b) {
    uint8_t p = 0;
    for (int i = 0; i < 8; i++) {
        if (b & 1) p ^= a;
        bool hi = (a & 0x80) != 0;
        a <<= 1;
        if (hi) a ^= 0x1D; /* x^8 + x^4 + x^3 + x^2 + 1 = 0x11D */
        b >>= 1;
    }
    return p;
}

static void rs_compute_ec(const uint8_t *data, int data_len, uint8_t *ec, int ec_len) {
    uint8_t gen[32];
    memset(gen, 0, sizeof(gen));
    gen[0] = 1;
    uint8_t root = 1;
    for (int i = 0; i < ec_len; i++) {
        for (int j = i + 1; j >= 1; j--) {
            gen[j] = gen[j - 1] ^ gf_mul(gen[j], root);
        }
        gen[0] = gf_mul(gen[0], root);
        root = gf_mul(root, 2);
    }
    memset(ec, 0, (size_t)ec_len);
    for (int i = 0; i < data_len; i++) {
        uint8_t factor = data[i] ^ ec[0];
        memmove(ec, ec + 1, (size_t)(ec_len - 1));
        ec[ec_len - 1] = 0;
        for (int j = 0; j < ec_len; j++) {
            ec[j] ^= gf_mul(gen[ec_len - 1 - j], factor);
        }
    }
}

static void qr_set_func(uint8_t mod[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE],
                        uint8_t is_func[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE],
                        int sz, int x, int y, uint8_t v) {
    if (x < 0 || y < 0 || x >= sz || y >= sz) return;
    mod[y][x] = v ? 1 : 0;
    is_func[y][x] = 1;
}

static void qr_draw_finder(uint8_t mod[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE],
                           uint8_t is_func[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE],
                           int sz, int cx, int cy) {
    for (int dy = -4; dy <= 4; dy++) {
        for (int dx = -4; dx <= 4; dx++) {
            int x = cx + dx, y = cy + dy;
            if (x < 0 || y < 0 || x >= sz || y >= sz) continue;
            int adx = dx < 0 ? -dx : dx;
            int ady = dy < 0 ? -dy : dy;
            int dist = adx > ady ? adx : ady;
            uint8_t black = (dist != 2 && dist != 4) ? 1 : 0;
            qr_set_func(mod, is_func, sz, x, y, black);
        }
    }
}

static void qr_draw_align(uint8_t mod[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE],
                          uint8_t is_func[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE],
                          int sz, int cx, int cy) {
    for (int dy = -2; dy <= 2; dy++) {
        for (int dx = -2; dx <= 2; dx++) {
            int adx = dx < 0 ? -dx : dx;
            int ady = dy < 0 ? -dy : dy;
            int dist = adx > ady ? adx : ady;
            qr_set_func(mod, is_func, sz, cx + dx, cy + dy, (dist != 1) ? 1 : 0);
        }
    }
}

static void qr_draw_format(uint8_t mod[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE],
                           uint8_t is_func[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE],
                           int sz, int mask) {
    /* Standard ISO/IEC 18004 format bits for EC level L (01) + mask 0..7 */
    static const uint16_t FMT_L[8] = {
        0x77C4, 0x72F3, 0x7DAA, 0x789D, 0x662F, 0x6318, 0x6C41, 0x6976
    };
    uint16_t bits = FMT_L[mask & 7];
    /* Top-left copy */
    for (int i = 0; i <= 5; i++) qr_set_func(mod, is_func, sz, 8, i, (bits >> i) & 1);
    qr_set_func(mod, is_func, sz, 8, 7, (bits >> 6) & 1);
    qr_set_func(mod, is_func, sz, 8, 8, (bits >> 7) & 1);
    qr_set_func(mod, is_func, sz, 7, 8, (bits >> 8) & 1);
    for (int i = 9; i < 15; i++) qr_set_func(mod, is_func, sz, 14 - i, 8, (bits >> i) & 1);
    /* Bottom-left & top-right copy */
    for (int i = 0; i < 8; i++) qr_set_func(mod, is_func, sz, sz - 1 - i, 8, (bits >> i) & 1);
    for (int i = 8; i < 15; i++) qr_set_func(mod, is_func, sz, 8, sz - 15 + i, (bits >> i) & 1);
    qr_set_func(mod, is_func, sz, 8, sz - 8, 1); /* Dark module */
}

static void qr_draw_version7(uint8_t mod[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE],
                             uint8_t is_func[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE], int sz) {
    /* Exact ISO/IEC 18004 18-bit BCH(18,6) version info for Version 7: 0x07C94 */
    const uint32_t vbits = 0x07C94u;
    for (int i = 0; i < 18; i++) {
        uint8_t bit = (uint8_t)((vbits >> i) & 1u);
        int a = sz - 11 + (i % 3);
        int b = i / 3;
        qr_set_func(mod, is_func, sz, b, a, bit); /* Bottom-left 6x3 */
        qr_set_func(mod, is_func, sz, a, b, bit); /* Top-right 3x6 */
    }
}

static bool qr_mask_bit(int mask, int r, int c) {
    switch (mask & 7) {
        case 0: return ((r + c) % 2) == 0;
        case 1: return (r % 2) == 0;
        case 2: return (c % 3) == 0;
        case 3: return ((r + c) % 3) == 0;
        case 4: return (((r / 2) + (c / 3)) % 2) == 0;
        case 5: return ((r * c) % 2 + (r * c) % 3) == 0;
        case 6: return ((((r * c) % 2) + ((r * c) % 3)) % 2) == 0;
        default: return ((((r + c) % 2) + ((r * c) % 3)) % 2) == 0;
    }
}

static int qr_penalty(const uint8_t m[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE], int sz) {
    int pen = 0;
    for (int r = 0; r < sz; r++) {
        int run = 1;
        for (int c = 1; c < sz; c++) {
            if (m[r][c] == m[r][c - 1]) {
                run++;
                if (run == 5) pen += 3;
                else if (run > 5) pen += 1;
            } else run = 1;
        }
    }
    for (int c = 0; c < sz; c++) {
        int run = 1;
        for (int r = 1; r < sz; r++) {
            if (m[r][c] == m[r - 1][c]) {
                run++;
                if (run == 5) pen += 3;
                else if (run > 5) pen += 1;
            } else run = 1;
        }
    }
    for (int r = 0; r < sz - 1; r++) {
        for (int c = 0; c < sz - 1; c++) {
            uint8_t v = m[r][c];
            if (v == m[r][c + 1] && v == m[r + 1][c] && v == m[r + 1][c + 1]) pen += 3;
        }
    }
    return pen;
}

bool mc_qr_encode(const char *text, McQrCode *out) {
    if (!text || !out) return false;
    memset(out, 0, sizeof(*out));
    size_t len = strlen(text);
    if (len == 0 || len > 154) return false;

    int ver = (len <= 78) ? 4 : (len <= 106) ? 5 : 7;
    int sz = (ver == 4) ? 33 : (ver == 5) ? 37 : 45;
    int blocks = (ver == 7) ? 2 : 1;
    int blk_data = (ver == 4) ? 80 : (ver == 5) ? 108 : 78;
    int blk_ec = (ver == 4) ? 20 : (ver == 5) ? 26 : 20;
    int total_data = blocks * blk_data;

    /* Pack Byte mode bit stream: 0100 (4b) + len (8b) + payload + terminator + 0xEC/0x11 pad */
    uint8_t raw_data[160];
    memset(raw_data, 0, sizeof(raw_data));
    int bit_pos = 0;
    #define PUSH_BITS(val, nbits) do { \
        for (int _b = (nbits) - 1; _b >= 0; _b--) { \
            if (((val) >> _b) & 1) raw_data[bit_pos >> 3] |= (uint8_t)(1u << (7 - (bit_pos & 7))); \
            bit_pos++; \
        } \
    } while (0)
    PUSH_BITS(0x4, 4);
    PUSH_BITS((int)len, 8);
    for (size_t i = 0; i < len; i++) PUSH_BITS((uint8_t)text[i], 8);
    int rem = total_data * 8 - bit_pos;
    if (rem > 4) rem = 4;
    for (int i = 0; i < rem; i++) bit_pos++;
    while (bit_pos & 7) bit_pos++;
    int byte_pos = bit_pos >> 3;
    const uint8_t pad[2] = { 0xEC, 0x11 };
    int pi = 0;
    while (byte_pos < total_data) {
        raw_data[byte_pos++] = pad[pi & 1];
        pi++;
    }
    #undef PUSH_BITS

    /* Compute Reed-Solomon EC codewords & interleave across blocks */
    uint8_t cw[208];
    memset(cw, 0, sizeof(cw));
    if (blocks == 1) {
        memcpy(cw, raw_data, (size_t)blk_data);
        rs_compute_ec(raw_data, blk_data, cw + blk_data, blk_ec);
    } else {
        uint8_t ec0[32], ec1[32];
        rs_compute_ec(raw_data, blk_data, ec0, blk_ec);
        rs_compute_ec(raw_data + blk_data, blk_data, ec1, blk_ec);
        int pos = 0;
        for (int i = 0; i < blk_data; i++) {
            cw[pos++] = raw_data[i];
            cw[pos++] = raw_data[blk_data + i];
        }
        for (int i = 0; i < blk_ec; i++) {
            cw[pos++] = ec0[i];
            cw[pos++] = ec1[i];
        }
    }
    int total_bits = blocks * (blk_data + blk_ec) * 8;

    /* Build base function modules */
    uint8_t base[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE], is_func[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE];
    memset(base, 0, sizeof(base));
    memset(is_func, 0, sizeof(is_func));
    /* Timing patterns */
    for (int i = 0; i < sz; i++) {
        qr_set_func(base, is_func, sz, 6, i, (i % 2 == 0) ? 1 : 0);
        qr_set_func(base, is_func, sz, i, 6, (i % 2 == 0) ? 1 : 0);
    }
    /* Finder patterns */
    qr_draw_finder(base, is_func, sz, 3, 3);
    qr_draw_finder(base, is_func, sz, sz - 4, 3);
    qr_draw_finder(base, is_func, sz, 3, sz - 4);
    /* Alignment patterns */
    if (ver == 4) {
        qr_draw_align(base, is_func, sz, 26, 26);
    } else if (ver == 5) {
        qr_draw_align(base, is_func, sz, 30, 30);
    } else {
        static const int A7[3] = { 6, 22, 38 };
        for (int ry = 0; ry < 3; ry++) {
            for (int rx = 0; rx < 3; rx++) {
                if ((rx == 0 && ry == 0) || (rx == 2 && ry == 0) || (rx == 0 && ry == 2)) continue;
                qr_draw_align(base, is_func, sz, A7[rx], A7[ry]);
            }
        }
        qr_draw_version7(base, is_func, sz);
    }
    /* Reserve format info cells */
    qr_draw_format(base, is_func, sz, 0);

    /* Place data + EC bits in standard zig-zag order */
    int bi = 0;
    for (int right = sz - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < sz; vert++) {
            for (int j = 0; j < 2; j++) {
                int x = right - j;
                bool upward = (((right + 1) & 2) == 0);
                int y = upward ? (sz - 1 - vert) : vert;
                if (!is_func[y][x]) {
                    uint8_t bit = 0;
                    if (bi < total_bits) {
                        bit = (cw[bi >> 3] >> (7 - (bi & 7))) & 1;
                        bi++;
                    }
                    base[y][x] = bit;
                }
            }
        }
    }

    /* Evaluate all 8 masks and pick the cleanest */
    int best_mask = 0;
    int best_pen = 1 << 30;
    uint8_t cand[MC_QR_MAX_SIZE][MC_QR_MAX_SIZE];
    for (int m = 0; m < 8; m++) {
        memcpy(cand, base, sizeof(cand));
        for (int y = 0; y < sz; y++) {
            for (int x = 0; x < sz; x++) {
                if (!is_func[y][x] && qr_mask_bit(m, y, x)) cand[y][x] ^= 1;
            }
        }
        qr_draw_format(cand, is_func, sz, m);
        int p = qr_penalty(cand, sz);
        if (p < best_pen) {
            best_pen = p;
            best_mask = m;
            memcpy(out->modules, cand, sizeof(cand));
        }
    }
    (void)best_mask;
    out->size = sz;
    out->valid = true;
    return true;
}

/* =========================================================================
 * 4. Local Story Scanner (/mnt/sdcard/Stories/ with natural numeric sort)
 * ========================================================================= */
static bool is_audio_ext(const char *name) {
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    char ext[16];
    size_t i = 0;
    for (const char *p = dot + 1; *p && i + 1 < sizeof(ext); p++) {
        ext[i++] = (char)tolower((unsigned char)*p);
    }
    ext[i] = '\0';
    return strcmp(ext, "mp3") == 0 || strcmp(ext, "m4a") == 0 ||
           strcmp(ext, "wav") == 0 || strcmp(ext, "aac") == 0 ||
           strcmp(ext, "ogg") == 0 || strcmp(ext, "flac") == 0;
}

static int nat_cmp(const char *a, const char *b) {
    while (*a && *b) {
        if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
            unsigned long va = 0, vb = 0;
            while (isdigit((unsigned char)*a)) va = va * 10 + (unsigned long)(*a++ - '0');
            while (isdigit((unsigned char)*b)) vb = vb * 10 + (unsigned long)(*b++ - '0');
            if (va != vb) return (va < vb) ? -1 : 1;
        } else {
            unsigned char ca = (unsigned char)tolower((unsigned char)*a++);
            unsigned char cb = (unsigned char)tolower((unsigned char)*b++);
            if (ca != cb) return (ca < cb) ? -1 : 1;
        }
    }
    return (unsigned char)*a - (unsigned char)*b;
}

static int story_cmp(const void *pa, const void *pb) {
    const McStoryTrack *a = (const McStoryTrack *)pa;
    const McStoryTrack *b = (const McStoryTrack *)pb;
    int ac = nat_cmp(a->album, b->album);
    if (ac != 0) return ac;
    return nat_cmp(a->title, b->title);
}

static void strip_ext_copy(const char *name, char *dst, size_t sz) {
    if (sz == 0) return;
    snprintf(dst, sz, "%.*s", (int)(sz - 1), name);
    char *dot = strrchr(dst, '.');
    if (dot && dot != dst) *dot = '\0';
}

/* Instant zero-subprocess audio duration estimator for MP3 / WAV / fallback */
static int estimate_audio_duration_sec(const char *path, off_t fsize) {
    if (!path || fsize <= 0) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return (int)(fsize / 8000);
    uint8_t buf[4096];
    size_t got = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    if (got >= 44 && memcmp(buf, "RIFF", 4) == 0 && memcmp(buf + 8, "WAVE", 4) == 0) {
        uint32_t byte_rate = (uint32_t)buf[28] | ((uint32_t)buf[29] << 8) |
                             ((uint32_t)buf[30] << 16) | ((uint32_t)buf[31] << 24);
        if (byte_rate > 0 && fsize > 44) return (int)((fsize - 44) / (off_t)byte_rate);
    }
    size_t off = 0;
    if (got >= 10 && memcmp(buf, "ID3", 3) == 0) {
        size_t id3_sz = ((size_t)(buf[6] & 0x7F) << 21) | ((size_t)(buf[7] & 0x7F) << 14) |
                        ((size_t)(buf[8] & 0x7F) << 7)  |  (size_t)(buf[9] & 0x7F);
        off = 10 + id3_sz;
        if (off >= got) {
            FILE *f2 = fopen(path, "rb");
            if (f2 && fseek(f2, (long)off, SEEK_SET) == 0) {
                got = fread(buf, 1, sizeof(buf), f2);
                off = 0;
            }
            if (f2) fclose(f2);
        }
    }
    /* Scan for first valid MPEG Layer III frame sync (0xFF 0xE0..0xFF) */
    static const int BR_V1_L3[16] = { 0,32,40,48,56,64,80,96,112,128,160,192,224,256,320,0 };
    static const int BR_V2_L3[16] = { 0, 8,16,24,32,40,48,56, 64, 80, 96,112,128,144,160,0 };
    for (size_t i = off; i + 4 <= got; i++) {
        if (buf[i] == 0xFF && (buf[i + 1] & 0xE0) == 0xE0) {
            int ver_bits = (buf[i + 1] >> 3) & 3;
            int layer = (buf[i + 1] >> 1) & 3;
            int br_idx = (buf[i + 2] >> 4) & 0xF;
            int sr_idx = (buf[i + 2] >> 2) & 3;
            if (ver_bits != 1 && layer == 1 && br_idx > 0 && br_idx < 15 && sr_idx < 3) {
                int kbps = (ver_bits == 3) ? BR_V1_L3[br_idx] : BR_V2_L3[br_idx];
                if (kbps > 0) {
                    off_t audio_bytes = (fsize > (off_t)(off + i)) ? (fsize - (off_t)(off + i)) : fsize;
                    int sec = (int)((audio_bytes * 8ll) / ((long long)kbps * 1000ll));
                    return (sec > 0) ? sec : 1;
                }
            }
        }
    }
    int fb = (int)(fsize / 8000); /* ~64kbps default fallback */
    return (fb > 0) ? fb : 1;
}

void mc_stories_ensure(McStoryLibrary *lib) {
    if (!lib) return;
    if (!lib->items) {
        lib->items = (McStoryTrack *)calloc(MC_MAX_STORIES, sizeof(McStoryTrack));
        lib->cap = lib->items ? MC_MAX_STORIES : 0;
    }
}

void mc_stories_free(McStoryLibrary *lib) {
    if (!lib) return;
    free(lib->items);
    lib->items = NULL;
    lib->count = 0;
    lib->cap = 0;
    lib->album_count = 0;
}

static void strip_num_prefix(const char *src, char *dst, size_t sz) {
    if (!src) { if (sz > 0) dst[0] = '\0'; return; }
    const char *p = src;
    while (isdigit((unsigned char)*p)) p++;
    if (p > src && (*p == '_' || *p == '-')) src = p + 1;
    snprintf(dst, sz, "%s", src);
}

void mc_stories_rebuild_albums(McStoryLibrary *lib) {
    if (!lib || !lib->items) return;
    lib->album_count = 0;
    for (int i = 0; i < lib->count; i++) {
        const char *alb = lib->items[i].album[0] ? lib->items[i].album : "本地故事";
        if (lib->album_count > 0 && strcmp(lib->albums[lib->album_count - 1].album, alb) == 0) {
            lib->albums[lib->album_count - 1].count++;
        } else if (lib->album_count < MC_MAX_STORY_ALBUMS) {
            McStoryAlbum *a = &lib->albums[lib->album_count++];
            memset(a, 0, sizeof(*a));
            snprintf(a->album, sizeof(a->album), "%.63s", alb);
            strip_num_prefix(alb, a->disp_name, sizeof(a->disp_name));
            a->start_idx = i;
            a->count = 1;
        }
    }
}

static int load_story_manifest_dir(McStoryLibrary *lib, const char *dir) {
    char idx_path[320];
    snprintf(idx_path, sizeof(idx_path), "%.250s/index.tsv", dir);
    FILE *f = fopen(idx_path, "r");
    if (!f) return 0;
    int added = 0;
    char line[512];
    while (fgets(line, sizeof(line), f) && lib->count < lib->cap) {
        if (line[0] != 'E' || line[1] != '\t') continue;
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        /* Format: E\t<album_key>\t<dur_sec>\t<filename>\t<clean_title> */
        char *f1 = line + 2;
        char *t1 = strchr(f1, '\t'); if (!t1) continue; *t1 = '\0';
        char *f2 = t1 + 1;
        char *t2 = strchr(f2, '\t'); if (!t2) continue; *t2 = '\0';
        char *f3 = t2 + 1;
        char *t3 = strchr(f3, '\t'); if (!t3) continue; *t3 = '\0';
        char *f4 = t3 + 1;
        if (!f3[0] || !f4[0]) continue;
        char full[256];
        snprintf(full, sizeof(full), "%.190s/%.60s", dir, f3);
        if (access(full, R_OK) != 0) continue;
        McStoryTrack *tr = &lib->items[lib->count++];
        memset(tr, 0, sizeof(*tr));
        snprintf(tr->album, sizeof(tr->album), "%.63s", f1);
        tr->duration_sec = atoi(f2);
        snprintf(tr->path, sizeof(tr->path), "%.255s", full);
        snprintf(tr->title, sizeof(tr->title), "%.95s", f4);
        added++;
    }
    fclose(f);
    return added;
}

static void scan_manifest_subdirs(McStoryLibrary *lib, const char *dir) {
    if (!lib || !dir || !dir[0]) return;
    DIR *dp = opendir(dir);
    if (!dp) return;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL && lib->count < lib->cap) {
        if (de->d_name[0] == '.') continue;
        char full[256];
        snprintf(full, sizeof(full), "%.180s/%.70s", dir, de->d_name);
        struct stat st;
        if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
            (void)load_story_manifest_dir(lib, full);
        }
    }
    closedir(dp);
}

static void scan_dir_depth(McStoryLibrary *lib, const char *dir, const char *album, int depth) {
    if (!lib || !lib->items || !dir || !dir[0] || depth > 2 || lib->count >= lib->cap) return;
    /* Skip manifest-backed directories (already loaded in <10ms!) */
    if (depth == 1) {
        char idx_chk[300];
        snprintf(idx_chk, sizeof(idx_chk), "%.250s/index.tsv", dir);
        if (access(idx_chk, R_OK) == 0) return;
    }
    DIR *dp = opendir(dir);
    if (!dp) return;
    struct dirent *de;
    while ((de = readdir(dp)) != NULL && lib->count < lib->cap) {
        if (de->d_name[0] == '.') continue;
        char full[256];
        snprintf(full, sizeof(full), "%.180s/%.70s", dir, de->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            scan_dir_depth(lib, full, de->d_name, depth + 1);
        } else if (S_ISREG(st.st_mode) && is_audio_ext(de->d_name)) {
            McStoryTrack *t = &lib->items[lib->count++];
            memset(t, 0, sizeof(*t));
            strip_ext_copy(de->d_name, t->title, sizeof(t->title));
            snprintf(t->album, sizeof(t->album), "%.63s", (album && album[0]) ? album : "本地故事");
            snprintf(t->path, sizeof(t->path), "%.255s", full);
            t->duration_sec = estimate_audio_duration_sec(full, st.st_size);
        }
    }
    closedir(dp);
}

int mc_stories_scan(McStoryLibrary *lib, const char *primary_dir, const char *fallback_dir) {
    if (!lib) return 0;
    mc_stories_ensure(lib);
    if (!lib->items) return 0;
    lib->count = 0;
    lib->album_count = 0;

    /* 1. Fast-load pre-indexed story collections first (e.g. Mike Fox Seasons 1..7 in <10ms!) */
    if (primary_dir && primary_dir[0]) scan_manifest_subdirs(lib, primary_dir);
    int manifest_cnt = lib->count;

    /* 2. Scan remaining standard picture-book folders & sort them cleanly after manifest albums */
    if (primary_dir && primary_dir[0]) scan_dir_depth(lib, primary_dir, "", 0);
    if (fallback_dir && fallback_dir[0] && lib->count < lib->cap) {
        scan_dir_depth(lib, fallback_dir, "", 0);
    }
    int folder_cnt = lib->count - manifest_cnt;
    if (folder_cnt > 1) {
        qsort(lib->items + manifest_cnt, (size_t)folder_cnt, sizeof(McStoryTrack), story_cmp);
    }
    mc_stories_rebuild_albums(lib);
    return lib->count;
}

int mc_stories_find_path(const McStoryLibrary *lib, const char *path) {
    if (!lib || !lib->items || !path || !path[0]) return -1;
    for (int i = 0; i < lib->count; i++) {
        if (strcmp(lib->items[i].path, path) == 0) return i;
    }
    return -1;
}

int mc_stories_find_album_for_idx(const McStoryLibrary *lib, int track_idx) {
    if (!lib || track_idx < 0 || track_idx >= lib->count) return 0;
    for (int a = 0; a < lib->album_count; a++) {
        if (track_idx >= lib->albums[a].start_idx &&
            track_idx < lib->albums[a].start_idx + lib->albums[a].count) {
            return a;
        }
    }
    return 0;
}


/* =========================================================================
 * 5. Local Music Library & Player (/mnt/sdcard/Music/)
 *    - Zero third-party platform APIs or proprietary protocols.
 *    - Subfolders become playlists; root audio files form a default playlist.
 *    - Supports instant progress-bar seek & 顺序/随机/单曲 play modes.
 * ========================================================================= */
static pthread_mutex_t g_music_mu = PTHREAD_MUTEX_INITIALIZER;
static McMusicStatus g_music;
static char g_music_primary[256] = "/mnt/sdcard/Music";
static char g_music_fallback[256] = "/userdata/mc-e1/music";

static bool music_is_audio_ext(const char *name) {
    if (!name) return false;
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    char ext[12] = {0};
    for (int i = 0; i < 10 && dot[i + 1]; i++) {
        ext[i] = (char)tolower((unsigned char)dot[i + 1]);
    }
    return strcmp(ext, "mp3") == 0 || strcmp(ext, "wav") == 0 ||
           strcmp(ext, "ogg") == 0 || strcmp(ext, "flac") == 0 ||
           strcmp(ext, "m4a") == 0 || strcmp(ext, "aac") == 0;
}

static int music_cmp_str(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

static int music_cmp_track(const void *a, const void *b) {
    const McMusicTrack *ta = (const McMusicTrack *)a;
    const McMusicTrack *tb = (const McMusicTrack *)b;
    return strcmp(ta->path, tb->path);
}

static int music_estimate_duration_sec(const char *path) {
    struct stat st;
    if (!path || stat(path, &st) != 0 || st.st_size <= 0) return 0;
    const char *dot = strrchr(path, '.');
    if (dot && (strcasecmp(dot, ".wav") == 0)) {
        /* Assume typical 44.1/48kHz stereo or 24kHz mono rough estimate if header unread */
        int sec = (int)(st.st_size / 48000LL);
        return sec > 0 ? sec : 1;
    }
    /* Typical 192 kbps MP3 (~24 KB/s) conservative estimate when no manifest duration */
    int sec = (int)(st.st_size / 24000LL);
    return sec > 0 ? sec : 1;
}

static void music_parse_filename(const char *fname, const char *folder_name,
                                 char *title_out, size_t title_sz,
                                 char *artist_out, size_t artist_sz) {
    char base[260];
    snprintf(base, sizeof(base), "%.255s", fname);
    char *dot = strrchr(base, '.');
    if (dot) *dot = '\0';

    /* Strip leading numeric track prefix like "01_" or "01 - " */
    char *s = base;
    if (isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) &&
        (s[2] == '_' || s[2] == '-' || s[2] == '.')) {
        s += 3;
        while (*s == ' ') s++;
    }

    char *sep = strstr(s, " - ");
    if (sep && sep > s && sep[3]) {
        *sep = '\0';
        snprintf(artist_out, artist_sz, "%.*s", (int)(artist_sz - 1), s);
        snprintf(title_out, title_sz, "%.*s", (int)(title_sz - 1), sep + 3);
    } else {
        snprintf(title_out, title_sz, "%.*s", (int)(title_sz - 1), s[0] ? s : fname);
        snprintf(artist_out, artist_sz, "%.*s", (int)(artist_sz - 1),
                 (folder_name && folder_name[0]) ? folder_name : "本地音乐");
    }
}

static int music_scan_dir_tracks(const char *dir_path, const char *folder_name,
                                 int id_base, McMusicTrack *out, int max_out) {
    if (!dir_path || !dir_path[0] || !out || max_out <= 0) return 0;
    DIR *d = opendir(dir_path);
    if (!d) return 0;

    int cnt = 0;
    struct dirent *de;
    while (cnt < max_out && (de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        if (!music_is_audio_ext(de->d_name)) continue;
        char full[520];
        snprintf(full, sizeof(full), "%.255s/%.255s", dir_path, de->d_name);
        struct stat st;
        if (stat(full, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 1024) continue;

        McMusicTrack *tr = &out[cnt];
        memset(tr, 0, sizeof(*tr));
        tr->id = id_base + cnt + 1;
        snprintf(tr->path, sizeof(tr->path), "%.319s", full);
        music_parse_filename(de->d_name, folder_name,
                             tr->title, sizeof(tr->title),
                             tr->artist, sizeof(tr->artist));
        tr->duration_sec = music_estimate_duration_sec(full);
        cnt++;
    }
    closedir(d);

    if (cnt > 1) {
        qsort(out, (size_t)cnt, sizeof(McMusicTrack), music_cmp_track);
        for (int i = 0; i < cnt; i++) out[i].id = id_base + i + 1;
    }
    return cnt;
}

static int music_count_audio_in_dir(const char *dir_path) {
    DIR *d = opendir(dir_path);
    if (!d) return 0;
    int cnt = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        if (!music_is_audio_ext(de->d_name)) continue;
        char full[520];
        snprintf(full, sizeof(full), "%.255s/%.255s", dir_path, de->d_name);
        struct stat st;
        if (stat(full, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 1024) cnt++;
    }
    closedir(d);
    return cnt;
}

static void music_rescan_locked(void) {
    const char *root = NULL;
    struct stat st;
    if (g_music_primary[0] && stat(g_music_primary, &st) == 0 && S_ISDIR(st.st_mode)) {
        root = g_music_primary;
    } else if (g_music_fallback[0] && stat(g_music_fallback, &st) == 0 && S_ISDIR(st.st_mode)) {
        root = g_music_fallback;
    }

    int saved_mode = g_music.play_mode;
    int saved_playing_id = g_music.playing_id;
    char saved_title[96], saved_artist[64], saved_path[320];
    int saved_dur = g_music.playing_dur_sec;
    snprintf(saved_title, sizeof(saved_title), "%s", g_music.playing_title);
    snprintf(saved_artist, sizeof(saved_artist), "%s", g_music.playing_artist);
    snprintf(saved_path, sizeof(saved_path), "%s", g_music.playing_path);

    memset(&g_music, 0, sizeof(g_music));
    g_music.play_mode = saved_mode;

    if (!root) {
        g_music.ready = false;
        snprintf(g_music.status_msg, sizeof(g_music.status_msg), "请放歌曲到 /Music");
        return;
    }

    /* 1. Root-level audio files -> default playlist */
    int root_cnt = music_count_audio_in_dir(root);
    if (root_cnt > 0 && g_music.playlist_count < MC_MUSIC_MAX_PLAYLISTS) {
        McMusicPlaylist *pl = &g_music.playlists[g_music.playlist_count];
        pl->id = g_music.playlist_count + 1;
        snprintf(pl->name, sizeof(pl->name), "全部音乐");
        snprintf(pl->dir_path, sizeof(pl->dir_path), "%s", root);
        pl->track_count = root_cnt;
        g_music.playlist_count++;
    }

    /* 2. Subdirectories -> individual album/playlist folders (sorted) */
    DIR *d = opendir(root);
    if (d) {
        char subnames[MC_MUSIC_MAX_PLAYLISTS][96];
        int scnt = 0;
        struct dirent *de;
        while (scnt < MC_MUSIC_MAX_PLAYLISTS && (de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.') continue;
            char sub[520];
            snprintf(sub, sizeof(sub), "%.255s/%.255s", root, de->d_name);
            struct stat sst;
            if (stat(sub, &sst) == 0 && S_ISDIR(sst.st_mode)) {
                snprintf(subnames[scnt], sizeof(subnames[scnt]), "%.95s", de->d_name);
                scnt++;
            }
        }
        closedir(d);

        if (scnt > 1) qsort(subnames, (size_t)scnt, sizeof(subnames[0]), music_cmp_str);
        for (int i = 0; i < scnt && g_music.playlist_count < MC_MUSIC_MAX_PLAYLISTS; i++) {
            char sub[520];
            snprintf(sub, sizeof(sub), "%.255s/%.95s", root, subnames[i]);
            int tcnt = music_count_audio_in_dir(sub);
            if (tcnt <= 0) continue;
            McMusicPlaylist *pl = &g_music.playlists[g_music.playlist_count];
            pl->id = g_music.playlist_count + 1;
            const char *disp = subnames[i];
            if (isdigit((unsigned char)disp[0]) && isdigit((unsigned char)disp[1]) &&
                (disp[2] == '_' || disp[2] == '-')) {
                disp += 3;
            }
            snprintf(pl->name, sizeof(pl->name), "%.95s", disp[0] ? disp : subnames[i]);
            snprintf(pl->dir_path, sizeof(pl->dir_path), "%.255s", sub);
            pl->track_count = tcnt;
            g_music.playlist_count++;
        }
    }

    if (g_music.playlist_count <= 0) {
        g_music.ready = false;
        snprintf(g_music.status_msg, sizeof(g_music.status_msg), "请放歌曲到 /Music");
        return;
    }

    g_music.ready = true;
    g_music.playlist_idx = 0;
    g_music.track_count = music_scan_dir_tracks(
        g_music.playlists[0].dir_path, g_music.playlists[0].name,
        1000, g_music.tracks, MC_MUSIC_MAX_TRACKS);
    g_music.track_idx = 0;
    snprintf(g_music.status_msg, sizeof(g_music.status_msg), "本地音乐就绪");

    if (saved_playing_id > 0 && saved_path[0]) {
        g_music.playing_id = saved_playing_id;
        snprintf(g_music.playing_title, sizeof(g_music.playing_title), "%s", saved_title);
        snprintf(g_music.playing_artist, sizeof(g_music.playing_artist), "%s", saved_artist);
        snprintf(g_music.playing_path, sizeof(g_music.playing_path), "%s", saved_path);
        g_music.playing_dur_sec = saved_dur;
    }
}

void mc_music_init(const char *primary_dir, const char *fallback_dir) {
    pthread_mutex_lock(&g_music_mu);
    if (primary_dir) snprintf(g_music_primary, sizeof(g_music_primary), "%s", primary_dir);
    if (fallback_dir) snprintf(g_music_fallback, sizeof(g_music_fallback), "%s", fallback_dir);
    music_rescan_locked();
    pthread_mutex_unlock(&g_music_mu);
}

void mc_music_rescan(void) {
    pthread_mutex_lock(&g_music_mu);
    music_rescan_locked();
    pthread_mutex_unlock(&g_music_mu);
}

void mc_music_select_playlist(int idx) {
    pthread_mutex_lock(&g_music_mu);
    if (idx < 0 || idx >= g_music.playlist_count) {
        pthread_mutex_unlock(&g_music_mu);
        return;
    }
    g_music.playlist_idx = idx;
    g_music.track_count = music_scan_dir_tracks(
        g_music.playlists[idx].dir_path, g_music.playlists[idx].name,
        (idx + 1) * 1000, g_music.tracks, MC_MUSIC_MAX_TRACKS);
    g_music.track_idx = 0;
    pthread_mutex_unlock(&g_music_mu);
}

void mc_music_play_track(int idx) {
    char path[320] = {0};
    pthread_mutex_lock(&g_music_mu);
    if (g_music.track_count > 0) {
        int ti = ((idx % g_music.track_count) + g_music.track_count) % g_music.track_count;
        const McMusicTrack *tr = &g_music.tracks[ti];
        g_music.track_idx = ti;
        g_music.playing_id = tr->id;
        snprintf(g_music.playing_title, sizeof(g_music.playing_title), "%s", tr->title);
        snprintf(g_music.playing_artist, sizeof(g_music.playing_artist), "%s", tr->artist);
        snprintf(g_music.playing_path, sizeof(g_music.playing_path), "%s", tr->path);
        g_music.playing_dur_sec = tr->duration_sec;
        snprintf(path, sizeof(path), "%s", tr->path);
    }
    pthread_mutex_unlock(&g_music_mu);
    if (path[0]) {
        (void)mc_hw_media_play(path, 0);
    }
}

void mc_music_seek(int target_sec) {
    if (target_sec < 0) target_sec = 0;
    char path[320] = {0};
    pthread_mutex_lock(&g_music_mu);
    snprintf(path, sizeof(path), "%s", g_music.playing_path);
    pthread_mutex_unlock(&g_music_mu);
    if (path[0]) {
        (void)mc_hw_media_play(path, target_sec);
    }
}

void mc_music_cycle_play_mode(void) {
    pthread_mutex_lock(&g_music_mu);
    g_music.play_mode = (g_music.play_mode + 1) % 3;
    pthread_mutex_unlock(&g_music_mu);
}

void mc_music_play_next(int delta) {
    int next_idx = 0;
    pthread_mutex_lock(&g_music_mu);
    int n = g_music.track_count;
    if (n > 0) {
        if (delta == 0 && g_music.play_mode == 2) {
            next_idx = g_music.track_idx % n;
        } else if (g_music.play_mode == 1 && n > 1) {
            int r = (int)((mc_now_ms() * 1103515245ull + (uint64_t)g_music.track_idx * 17u + 13u) % (uint64_t)(n - 1));
            next_idx = (r >= g_music.track_idx) ? (r + 1) : r;
        } else {
            int step = (delta == 0) ? 1 : delta;
            next_idx = ((g_music.track_idx + step) % n + n) % n;
        }
    }
    pthread_mutex_unlock(&g_music_mu);
    mc_music_play_track(next_idx);
}

void mc_music_get_status(McMusicStatus *out) {
    if (!out) return;
    pthread_mutex_lock(&g_music_mu);
    *out = g_music;
    pthread_mutex_unlock(&g_music_mu);
}
