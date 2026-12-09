#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "mc_bt.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if defined(__linux__) && !defined(MC_HOST_SIM)
#include <dirent.h>
#include <poll.h>
#include <sys/wait.h>
#define MC_BT_REAL_LINUX 1
#else
#define MC_BT_REAL_LINUX 0
#endif

/* =========================================================================
 * UTF-8 Safe String Helpers (no -Wformat-truncation, never splits multi-byte)
 * ========================================================================= */

static void bt_copy_utf8(char *dst, size_t dst_sz, const char *src) {
    if (!dst || dst_sz == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t max_len = dst_sz - 1;
    size_t len = strlen(src);
    if (len <= max_len) {
        memcpy(dst, src, len + 1);
        return;
    }
    /* Backtrack past UTF-8 continuation bytes (10xxxxxx).
     * src[cut] is guaranteed to be a UTF-8 leading byte or ASCII, so
     * src[0 .. cut-1] always ends cleanly on a character boundary. */
    size_t cut = max_len;
    while (cut > 0 && (((unsigned char)src[cut] & 0xC0u) == 0x80u)) {
        cut--;
    }
    memcpy(dst, src, cut);
    dst[cut] = '\0';
}

static void bt_set_prefixed_msg(char *dst, size_t dst_sz, const char *prefix, const char *detail) {
    if (!dst || dst_sz == 0) return;
    size_t plen = prefix ? strlen(prefix) : 0;
    if (plen >= dst_sz) {
        bt_copy_utf8(dst, dst_sz, prefix);
        return;
    }
    if (plen > 0) memcpy(dst, prefix, plen);
    dst[plen] = '\0';
    if (detail && detail[0] && dst_sz - plen > 1) {
        bt_copy_utf8(dst + plen, dst_sz - plen, detail);
    }
}

static void bt_trim_inplace(char *s) {
    if (!s) return;
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' ||
                       s[len - 1] == ' '  || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
    size_t start = 0;
    while (s[start] == ' ' || s[start] == '\t') start++;
    if (start > 0) memmove(s, s + start, len - start + 1);
}

static bool bt_strcasestr_ascii(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] != '\0' &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return true;
    }
    return false;
}

/* =========================================================================
 * Pure Parsing, Filtering, Sorting & Persistence Helpers
 * ========================================================================= */

bool mc_bt_normalize_mac(const char *in, char out_mac[24]) {
    if (out_mac) out_mac[0] = '\0';
    if (!in) return false;
    while (*in == ' ' || *in == '\t') in++;

    char norm[18];
    int pos = 0;
    for (int grp = 0; grp < 6; grp++) {
        unsigned char c0 = (unsigned char)in[0];
        unsigned char c1 = (unsigned char)in[1];
        if (!isxdigit(c0) || !isxdigit(c1)) return false;
        norm[pos++] = (char)toupper(c0);
        norm[pos++] = (char)toupper(c1);
        in += 2;
        if (grp < 5) {
            if (*in != ':' && *in != '-') return false;
            norm[pos++] = ':';
            in++;
        }
    }
    while (*in == ' ' || *in == '\t' || *in == '\r' || *in == '\n') in++;
    if (*in != '\0') return false;
    norm[pos] = '\0';

    if (out_mac) {
        memcpy(out_mac, norm, (size_t)pos + 1);
    }
    return true;
}

void mc_bt_format_alsa_pcm(const char *mac, char *out_pcm, size_t out_sz) {
    if (!out_pcm || out_sz == 0) return;
    out_pcm[0] = '\0';
    char norm[24];
    if (!mc_bt_normalize_mac(mac, norm)) return;
    /* Verified on E1 BlueALSA 1.3.1 (/usr/share/alsa/alsa.conf.d/20-bluealsa.conf):
     * pcm.bluealsa itself is already `type plug` wrapping `slave.pcm { type bluealsa }`.
     * Never prepend an extra `plug:` (causes ALSA parse_args error on E1!). */
    snprintf(out_pcm, out_sz, "bluealsa:HCI=hci0,DEV=%s,PROFILE=a2dp", norm);
}

size_t mc_bt_strip_ansi(const char *in, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return 0;
    if (!in) {
        out[0] = '\0';
        return 0;
    }
    size_t w = 0;
    const unsigned char *p = (const unsigned char *)in;
    while (*p && w + 1 < out_sz) {
        if (*p == 0x1Bu) {
            p++;
            if (*p == '[') {
                /* CSI sequence: ESC [ <params 0x30-0x3F>* <interm 0x20-0x2F>* <final 0x40-0x7E> */
                p++;
                while (*p && !(*p >= 0x40u && *p <= 0x7Eu)) p++;
                if (*p) p++;
            } else if (*p == ']') {
                /* OSC sequence: terminated by BEL or ESC \ */
                p++;
                while (*p && *p != 0x07u) {
                    if (*p == 0x1Bu && p[1] == '\\') {
                        p += 2;
                        break;
                    }
                    p++;
                }
                if (*p == 0x07u) p++;
            } else if (*p) {
                p++;
            }
            continue;
        }
        if (*p == '\r' || *p == 0x01u || *p == 0x02u) {
            p++;
            continue;
        }
        if (*p < 0x20u && *p != '\n' && *p != '\t') {
            p++;
            continue;
        }
        out[w++] = (char)*p++;
    }
    out[w] = '\0';
    return w;
}

bool mc_bt_is_unnamed_mac_name(const char *mac, const char *name) {
    if (!name) return true;
    char trimmed[96];
    bt_copy_utf8(trimmed, sizeof(trimmed), name);
    bt_trim_inplace(trimmed);
    if (trimmed[0] == '\0') return true;

    /* Pure raw MAC string (e.g. "02-00-00-00-00-01" or "02:00:00:00:00:01") */
    char parsed[24];
    if (mc_bt_normalize_mac(trimmed, parsed)) return true;

    /* Compare stripped hex digits against device MAC just in case */
    if (mac && mac[0]) {
        char mhex[16], nhex[16];
        int mi = 0, ni = 0;
        for (const char *p = mac; *p && mi < 15; p++) {
            if (isxdigit((unsigned char)*p)) mhex[mi++] = (char)toupper((unsigned char)*p);
        }
        for (const char *p = trimmed; *p && ni < 15; p++) {
            if (isxdigit((unsigned char)*p)) nhex[ni++] = (char)toupper((unsigned char)*p);
            else if (*p != ':' && *p != '-' && *p != '_' && *p != ' ') return false;
        }
        if (mi == 12 && ni == 12 && memcmp(mhex, nhex, 12) == 0) return true;
    }
    return false;
}

static bool bt_name_looks_audio(const char *name) {
    if (!name || !name[0]) return false;
    static const char *const zh_kw[] = {
        "音箱", "音响", "耳机", "车载", "声霸", "功放",
        "小爱", "小度", "天猫精灵", "漫步者", "哈曼", "马歇尔", "蓝牙音频"
    };
    for (size_t i = 0; i < sizeof(zh_kw) / sizeof(zh_kw[0]); i++) {
        if (strstr(name, zh_kw[i]) != NULL) return true;
    }
    static const char *const en_kw[] = {
        "speaker", "soundbar", "soundcore", "audio", "headset", "headphone",
        "earbud", "airpods", "freebuds", "buds", "pods", "jbl", "bose",
        "sony", "marshall", "edifier", "harman", "beats", "homepod",
        "wh-", "wf-", "sennheiser", "anker", "b&o", "beosound", "car audio"
    };
    for (size_t i = 0; i < sizeof(en_kw) / sizeof(en_kw[0]); i++) {
        if (bt_strcasestr_ascii(name, en_kw[i])) return true;
    }
    return false;
}

static int bt_find_dev_idx(const McBtDevice *devs, int count, const char *mac) {
    for (int i = 0; i < count; i++) {
        if (strcmp(devs[i].mac, mac) == 0) return i;
    }
    return -1;
}

static bool bt_parse_device_line(const char *line, char out_mac[24], char *out_name, size_t name_sz) {
    if (!line || !out_mac || !out_name || name_sz == 0) return false;
    out_mac[0] = '\0';
    out_name[0] = '\0';

    /* Ignore [CHG] / [DEL] event lines so attribute updates aren't mistaken for names */
    if (strstr(line, "[CHG]") != NULL || strstr(line, "[DEL]") != NULL) return false;

    const char *p = strstr(line, "Device ");
    if (!p) return false;
    /* Ensure "Device " begins at start of line or after whitespace/prompt */
    if (p > line && p[-1] != ' ' && p[-1] != '\t' && p[-1] != '#' && p[-1] != ']') {
        return false;
    }
    p += 7;
    while (*p == ' ' || *p == '\t') p++;

    /* Extract 17-char MAC token */
    char mac_tok[24];
    int mi = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\n' && mi < 23) {
        mac_tok[mi++] = *p++;
    }
    mac_tok[mi] = '\0';
    if (!mc_bt_normalize_mac(mac_tok, out_mac)) return false;

    while (*p == ' ' || *p == '\t') p++;
    /* Ignore bluetoothctl info header lines like "Device XX:XX:... (public)" */
    if (strcmp(p, "(public)") == 0 || strcmp(p, "(random)") == 0) return false;

    bt_copy_utf8(out_name, name_sz, p);
    bt_trim_inplace(out_name);
    return true;
}

static int bt_dev_cmp(const void *a, const void *b) {
    const McBtDevice *da = (const McBtDevice *)a;
    const McBtDevice *db = (const McBtDevice *)b;
    if (da->connected != db->connected) return da->connected ? -1 : 1;
    if (da->paired != db->paired)       return da->paired ? -1 : 1;
    if (da->is_audio != db->is_audio)   return da->is_audio ? -1 : 1;
    if (da->rssi != db->rssi)           return (da->rssi > db->rssi) ? -1 : 1;
    int nc = strcmp(da->name, db->name);
    if (nc != 0) return nc;
    return strcmp(da->mac, db->mac);
}

void mc_bt_sort_devices(McBtDevice *devs, int count) {
    if (!devs || count <= 1) return;
    qsort(devs, (size_t)count, sizeof(McBtDevice), bt_dev_cmp);
}

static void bt_ingest_device_blob(const char *blob, bool mark_paired,
                                  McBtDevice *pool, int *pool_cnt, int pool_cap) {
    if (!blob || !blob[0]) return;
    size_t blen = strlen(blob);
    char *clean = (char *)malloc(blen + 1);
    if (!clean) return;
    mc_bt_strip_ansi(blob, clean, blen + 1);

    char *p = clean;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        bt_trim_inplace(p);

        char mac[24];
        char name[64];
        if (bt_parse_device_line(p, mac, name, sizeof(name))) {
            int idx = bt_find_dev_idx(pool, *pool_cnt, mac);
            if (idx >= 0) {
                if (mark_paired) pool[idx].paired = true;
                if (!mc_bt_is_unnamed_mac_name(mac, name) &&
                    (mc_bt_is_unnamed_mac_name(mac, pool[idx].name) || !pool[idx].name[0])) {
                    bt_copy_utf8(pool[idx].name, sizeof(pool[idx].name), name);
                }
                if (bt_name_looks_audio(pool[idx].name)) pool[idx].is_audio = true;
            } else if (*pool_cnt < pool_cap) {
                McBtDevice *d = &pool[(*pool_cnt)++];
                memset(d, 0, sizeof(*d));
                bt_copy_utf8(d->mac, sizeof(d->mac), mac);
                bt_copy_utf8(d->name, sizeof(d->name), name);
                d->paired = mark_paired;
                d->connected = false;
                d->is_audio = bt_name_looks_audio(d->name);
                d->rssi = MC_BT_RSSI_UNKNOWN;
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    free(clean);
}

int mc_bt_parse_devices_output(const char *devices_out, const char *paired_out,
                               McBtDevice *out_devs, int max_devs) {
    if (!out_devs || max_devs <= 0) return 0;

    enum { POOL_CAP = 64 };
    McBtDevice pool[POOL_CAP];
    int pool_cnt = 0;

    /* Ingest paired first so paired devices always claim slots even in crowded rooms */
    bt_ingest_device_blob(paired_out, true, pool, &pool_cnt, POOL_CAP);
    bt_ingest_device_blob(devices_out, false, pool, &pool_cnt, POOL_CAP);

    /* Filter out unnamed unpaired noise devices; keep paired devices even if unnamed */
    int kept = 0;
    for (int i = 0; i < pool_cnt; i++) {
        bool unnamed = mc_bt_is_unnamed_mac_name(pool[i].mac, pool[i].name);
        if (unnamed && !pool[i].paired && !pool[i].connected) {
            continue;
        }
        if (unnamed && !pool[i].name[0]) {
            bt_copy_utf8(pool[i].name, sizeof(pool[i].name), pool[i].mac);
        }
        if (kept != i) pool[kept] = pool[i];
        kept++;
    }

    mc_bt_sort_devices(pool, kept);
    int ret = (kept < max_devs) ? kept : max_devs;
    for (int i = 0; i < ret; i++) {
        out_devs[i] = pool[i];
    }
    return ret;
}

static bool bt_parse_rssi_val(const char *s, int *out_rssi) {
    if (!s || !out_rssi) return false;
    while (*s == ' ' || *s == '\t') s++;
    /* Handle both "RSSI: -66" and BlueZ 5.55+ "RSSI: 0xffffffbe (-66)" */
    const char *lp = strchr(s, '(');
    if (lp) s = lp + 1;
    char *end = NULL;
    long v = strtol(s, &end, 10);
    if (end == s || v < -126 || v > 20) return false;
    *out_rssi = (int)v;
    return true;
}

bool mc_bt_parse_device_info(const char *info_out, McBtDevice *dev) {
    if (!info_out || !info_out[0] || !dev) return false;
    size_t len = strlen(info_out);
    char *clean = (char *)malloc(len + 1);
    if (!clean) return false;
    mc_bt_strip_ansi(info_out, clean, len + 1);

    bool found_header = false;
    char parsed_name[64] = "";
    char parsed_alias[64] = "";

    char *p = clean;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        bt_trim_inplace(p);

        if (strncmp(p, "Device ", 7) == 0) {
            char mac_tok[24];
            int mi = 0;
            const char *q = p + 7;
            while (*q && *q != ' ' && *q != '\t' && mi < 23) mac_tok[mi++] = *q++;
            mac_tok[mi] = '\0';
            char norm[24];
            if (mc_bt_normalize_mac(mac_tok, norm)) {
                found_header = true;
                if (!dev->mac[0]) bt_copy_utf8(dev->mac, sizeof(dev->mac), norm);
            }
        } else if (strncmp(p, "Name:", 5) == 0) {
            char val[64];
            bt_copy_utf8(val, sizeof(val), p + 5);
            bt_trim_inplace(val);
            if (val[0]) bt_copy_utf8(parsed_name, sizeof(parsed_name), val);
        } else if (strncmp(p, "Alias:", 6) == 0) {
            char val[64];
            bt_copy_utf8(val, sizeof(val), p + 6);
            bt_trim_inplace(val);
            if (val[0]) bt_copy_utf8(parsed_alias, sizeof(parsed_alias), val);
        } else if (strncmp(p, "Paired:", 7) == 0) {
            dev->paired = bt_strcasestr_ascii(p + 7, "yes");
        } else if (strncmp(p, "Connected:", 10) == 0) {
            dev->connected = bt_strcasestr_ascii(p + 10, "yes");
        } else if (strncmp(p, "RSSI:", 5) == 0) {
            int rssi = MC_BT_RSSI_UNKNOWN;
            if (bt_parse_rssi_val(p + 5, &rssi)) dev->rssi = rssi;
        } else if (strncmp(p, "Icon:", 5) == 0) {
            if (bt_strcasestr_ascii(p + 5, "audio") ||
                bt_strcasestr_ascii(p + 5, "headset") ||
                bt_strcasestr_ascii(p + 5, "headphone") ||
                bt_strcasestr_ascii(p + 5, "speaker")) {
                dev->is_audio = true;
            }
        } else if (strncmp(p, "Class:", 6) == 0) {
            unsigned long cod = strtoul(p + 6, NULL, 0);
            unsigned long major = (cod >> 8) & 0x1Ful;
            bool svc_audio = (cod & 0x200000ul) != 0;
            bool svc_render = (cod & 0x040000ul) != 0;
            if (major == 0x04ul || (svc_audio && svc_render)) {
                dev->is_audio = true;
            }
        } else if (strncmp(p, "UUID:", 5) == 0) {
            if (bt_strcasestr_ascii(p + 5, "0000110b") ||
                bt_strcasestr_ascii(p + 5, "Audio Sink") ||
                bt_strcasestr_ascii(p + 5, "00001108") ||
                bt_strcasestr_ascii(p + 5, "0000111e")) {
                dev->is_audio = true;
            }
        }

        if (!nl) break;
        p = nl + 1;
    }

    if (parsed_name[0] && !mc_bt_is_unnamed_mac_name(dev->mac, parsed_name)) {
        bt_copy_utf8(dev->name, sizeof(dev->name), parsed_name);
    } else if (parsed_alias[0] && !mc_bt_is_unnamed_mac_name(dev->mac, parsed_alias)) {
        bt_copy_utf8(dev->name, sizeof(dev->name), parsed_alias);
    }
    if (bt_name_looks_audio(dev->name)) {
        dev->is_audio = true;
    }

    free(clean);
    return found_header;
}

int mc_bt_apply_scan_rssi(const char *scan_log, McBtDevice *devs, int count) {
    if (!scan_log || !devs || count <= 0) return 0;
    size_t len = strlen(scan_log);
    char *clean = (char *)malloc(len + 1);
    if (!clean) return 0;
    mc_bt_strip_ansi(scan_log, clean, len + 1);

    int updated = 0;
    char *p = clean;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';

        const char *dp = strstr(p, "Device ");
        const char *rp = dp ? strstr(dp, "RSSI:") : NULL;
        if (dp && rp) {
            char mac_tok[24];
            int mi = 0;
            const char *q = dp + 7;
            while (*q && *q != ' ' && *q != '\t' && mi < 23) mac_tok[mi++] = *q++;
            mac_tok[mi] = '\0';
            char norm[24];
            int rssi = MC_BT_RSSI_UNKNOWN;
            if (mc_bt_normalize_mac(mac_tok, norm) && bt_parse_rssi_val(rp + 5, &rssi)) {
                int idx = bt_find_dev_idx(devs, count, norm);
                if (idx >= 0) {
                    devs[idx].rssi = rssi;
                    updated++;
                }
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    free(clean);
    return updated;
}

int mc_bt_conf_load(const char *conf_path, bool *out_enabled,
                    char *out_mac, size_t mac_sz,
                    char *out_name, size_t name_sz) {
    if (out_enabled) *out_enabled = false;
    if (out_mac && mac_sz > 0) out_mac[0] = '\0';
    if (out_name && name_sz > 0) out_name[0] = '\0';
    if (!conf_path || !conf_path[0]) return -1;

    FILE *f = fopen(conf_path, "r");
    if (!f) return -1;

    char line[256];
    while (fgets(line, sizeof(line), f)) {
        bt_trim_inplace(line);
        if (line[0] == '\0' || line[0] == '#') continue;
        if (strncmp(line, "enabled=", 8) == 0) {
            if (out_enabled) *out_enabled = (atoi(line + 8) != 0);
        } else if (strncmp(line, "last_mac=", 9) == 0) {
            char norm[24];
            if (mc_bt_normalize_mac(line + 9, norm) && out_mac && mac_sz > 0) {
                bt_copy_utf8(out_mac, mac_sz, norm);
            }
        } else if (strncmp(line, "last_name=", 10) == 0) {
            if (out_name && name_sz > 0) {
                bt_copy_utf8(out_name, name_sz, line + 10);
            }
        }
    }
    fclose(f);
    return 0;
}

int mc_bt_conf_save(const char *conf_path, bool enabled,
                    const char *mac, const char *name) {
    if (!conf_path || !conf_path[0]) return -1;
    char norm[24] = "";
    if (mac && mac[0]) {
        if (!mc_bt_normalize_mac(mac, norm)) norm[0] = '\0';
    }
    char clean_name[64] = "";
    if (name && name[0]) {
        bt_copy_utf8(clean_name, sizeof(clean_name), name);
        for (char *p = clean_name; *p; p++) {
            if (*p == '\r' || *p == '\n') *p = ' ';
        }
        bt_trim_inplace(clean_name);
    }

    char tmp_path[300];
    int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", conf_path);
    if (tn < 0 || (size_t)tn >= sizeof(tmp_path)) return -1;

    FILE *f = fopen(tmp_path, "w");
    if (!f) return -1;
    fprintf(f, "enabled=%d\n", enabled ? 1 : 0);
    if (norm[0]) fprintf(f, "last_mac=%s\n", norm);
    if (clean_name[0]) fprintf(f, "last_name=%s\n", clean_name);
    if (fflush(f) != 0) {
        fclose(f);
        unlink(tmp_path);
        return -1;
    }
    int fd = fileno(f);
    if (fd >= 0) (void)fsync(fd);
    if (fclose(f) != 0) {
        unlink(tmp_path);
        return -1;
    }
    if (rename(tmp_path, conf_path) != 0) {
        unlink(tmp_path);
        return -1;
    }
    return 0;
}

/* =========================================================================
 * Internal State Machine & Threading
 * ========================================================================= */

typedef enum {
    BT_CMD_NONE = 0,
    BT_CMD_ENABLE,
    BT_CMD_DISABLE,
    BT_CMD_SCAN,
    BT_CMD_CONNECT,
    BT_CMD_DISCONNECT,
    BT_CMD_FORGET,
    BT_CMD_VERIFY_LINK,
} BtCmdType;

typedef struct {
    bool            initialized;
    char            conf_path[256];
    char            last_mac[24];
    char            last_name[64];
    McBtStatus      st;

    BtCmdType       pending_cmd;
    char            pending_mac[24];
    bool            scan_cancel;
    bool            quit;

#if MC_BT_REAL_LINUX
    pthread_t       worker;
    bool            worker_ok;
    pthread_cond_t  cv;
    bool            cv_ok;
#endif
} BtManager;

static pthread_mutex_t g_bt_mu = PTHREAD_MUTEX_INITIALIZER;
static BtManager       g_bt;

static void bt_clear_active_route_locked(const char *msg) {
    bool changed = g_bt.st.connected || (g_bt.st.alsa_pcm[0] != '\0');
    g_bt.st.connected = false;
    g_bt.st.connected_mac[0] = '\0';
    g_bt.st.connected_name[0] = '\0';
    g_bt.st.alsa_pcm[0] = '\0';
    for (int i = 0; i < g_bt.st.device_count; i++) {
        g_bt.st.devices[i].connected = false;
    }
    if (changed) {
        g_bt.st.route_seq++;
    }
    if (msg && msg[0]) {
        bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), msg);
    }
}

static void bt_activate_route_locked(const char *mac, const char *name) {
    char pcm[96];
    mc_bt_format_alsa_pcm(mac, pcm, sizeof(pcm));
    if (!pcm[0]) return;

    bool changed = (!g_bt.st.connected) || (strcmp(g_bt.st.alsa_pcm, pcm) != 0);
    g_bt.st.connected = true;
    bt_copy_utf8(g_bt.st.connected_mac, sizeof(g_bt.st.connected_mac), mac);
    bt_copy_utf8(g_bt.st.connected_name, sizeof(g_bt.st.connected_name),
                 (name && name[0]) ? name : mac);
    bt_copy_utf8(g_bt.st.alsa_pcm, sizeof(g_bt.st.alsa_pcm), pcm);
    bt_copy_utf8(g_bt.last_mac, sizeof(g_bt.last_mac), mac);
    bt_copy_utf8(g_bt.last_name, sizeof(g_bt.last_name), g_bt.st.connected_name);

    bool found = false;
    for (int i = 0; i < g_bt.st.device_count; i++) {
        if (strcmp(g_bt.st.devices[i].mac, mac) == 0) {
            g_bt.st.devices[i].connected = true;
            g_bt.st.devices[i].paired = true;
            g_bt.st.devices[i].is_audio = true;
            if (name && name[0] && !mc_bt_is_unnamed_mac_name(mac, name)) {
                bt_copy_utf8(g_bt.st.devices[i].name, sizeof(g_bt.st.devices[i].name), name);
            }
            found = true;
        } else {
            g_bt.st.devices[i].connected = false;
        }
    }
    if (!found && g_bt.st.device_count < MC_BT_MAX_DEVICES) {
        McBtDevice *d = &g_bt.st.devices[g_bt.st.device_count++];
        memset(d, 0, sizeof(*d));
        bt_copy_utf8(d->mac, sizeof(d->mac), mac);
        bt_copy_utf8(d->name, sizeof(d->name), g_bt.st.connected_name);
        d->paired = true;
        d->connected = true;
        d->is_audio = true;
        d->rssi = MC_BT_RSSI_UNKNOWN;
    }
    mc_bt_sort_devices(g_bt.st.devices, g_bt.st.device_count);
    bt_set_prefixed_msg(g_bt.st.status_msg, sizeof(g_bt.st.status_msg),
                        "已连: ", g_bt.st.connected_name);
    if (changed) {
        g_bt.st.route_seq++;
    }
}

static void bt_save_conf_from_state_locked(void) {
    char path[256];
    char mac[24];
    char name[64];
    bool en = g_bt.st.enabled;
    bt_copy_utf8(path, sizeof(path), g_bt.conf_path);
    bt_copy_utf8(mac, sizeof(mac), g_bt.last_mac);
    bt_copy_utf8(name, sizeof(name), g_bt.last_name);
    (void)mc_bt_conf_save(path, en, mac, name);
}

/* =========================================================================
 * Real E1 Linux Implementation (RTL8723DS + BlueZ 5.50 + BlueALSA 1.3.1)
 * ========================================================================= */

#if MC_BT_REAL_LINUX

static uint64_t bt_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ull + (uint64_t)(ts.tv_nsec / 1000000l);
}

static void bt_sleep_ms(int ms) {
    if (ms <= 0) return;
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000l;
    nanosleep(&ts, NULL);
}

static bool bt_should_abort_work(void) {
    pthread_mutex_lock(&g_bt_mu);
    bool stop = g_bt.quit || (g_bt.pending_cmd == BT_CMD_DISABLE);
    pthread_mutex_unlock(&g_bt_mu);
    return stop;
}

static bool bt_should_abort_scan(void) {
    pthread_mutex_lock(&g_bt_mu);
    bool stop = g_bt.quit || g_bt.scan_cancel || (g_bt.pending_cmd != BT_CMD_NONE);
    pthread_mutex_unlock(&g_bt_mu);
    return stop;
}

static void bt_write_sysfs(const char *path, const char *val) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) return;
    ssize_t wr = write(fd, val, strlen(val));
    (void)wr;
    close(fd);
}

static bool bt_file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static int bt_find_pids_by_name(const char *proc_name, pid_t *out_pids, int max_pids) {
    DIR *dir = opendir("/proc");
    if (!dir) return 0;
    int cnt = 0;
    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && cnt < max_pids) {
        if (!isdigit((unsigned char)ent->d_name[0])) continue;
        char *end = NULL;
        long pid = strtol(ent->d_name, &end, 10);
        if (!end || *end != '\0' || pid <= 1) continue;

        char pbuf[64];
        snprintf(pbuf, sizeof(pbuf), "/proc/%ld/comm", pid);
        FILE *f = fopen(pbuf, "r");
        if (!f) continue;
        char comm[64] = "";
        bool match = false;
        if (fgets(comm, sizeof(comm), f)) {
            bt_trim_inplace(comm);
            if (strcmp(comm, proc_name) == 0) match = true;
        }
        fclose(f);

        if (!match) {
            snprintf(pbuf, sizeof(pbuf), "/proc/%ld/cmdline", pid);
            f = fopen(pbuf, "r");
            if (f) {
                char cmd[128] = "";
                size_t n = fread(cmd, 1, sizeof(cmd) - 1, f);
                cmd[n] = '\0';
                fclose(f);
                const char *base = strrchr(cmd, '/');
                base = base ? (base + 1) : cmd;
                if (strcmp(base, proc_name) == 0) match = true;
            }
        }
        if (match) out_pids[cnt++] = (pid_t)pid;
    }
    closedir(dir);
    return cnt;
}

static bool bt_is_proc_running(const char *proc_name) {
    pid_t pid;
    return bt_find_pids_by_name(proc_name, &pid, 1) > 0;
}

static void bt_kill_proc_by_name(const char *proc_name) {
    pid_t pids[16];
    int n = bt_find_pids_by_name(proc_name, pids, 16);
    if (n <= 0) return;
    for (int i = 0; i < n; i++) (void)kill(pids[i], SIGTERM);
    for (int w = 0; w < 6; w++) {
        bt_sleep_ms(80);
        if (!bt_is_proc_running(proc_name)) return;
    }
    n = bt_find_pids_by_name(proc_name, pids, 16);
    for (int i = 0; i < n; i++) (void)kill(pids[i], SIGKILL);
    bt_sleep_ms(60);
}

/* Double-fork + setsid daemon launcher: survives parent shell/session SIGHUP,
 * never leaks parent FDs, and never leaves zombie processes. */
static bool bt_spawn_daemon(const char *prog, char *const argv[]) {
    if (!bt_file_exists(prog)) return false;
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        (void)setsid();
        pid_t pid2 = fork();
        if (pid2 < 0) _exit(127);
        if (pid2 > 0) _exit(0);

        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            dup2(dn, STDOUT_FILENO);
            dup2(dn, STDERR_FILENO);
            if (dn > 2) close(dn);
        }
        for (int fd = 3; fd < 64; fd++) close(fd);
        execv(prog, argv);
        _exit(127);
    }
    int st = 0;
    (void)waitpid(pid, &st, 0);
    return true;
}

/* Safe write to a pipe fd with thread-local SIGPIPE suppression */
static void bt_write_pipe_safe(int fd, const char *data, size_t len) {
    if (fd < 0 || !data || len == 0) return;
    sigset_t pipe_set, old_set;
    sigemptyset(&pipe_set);
    sigaddset(&pipe_set, SIGPIPE);
    bool masked = (pthread_sigmask(SIG_BLOCK, &pipe_set, &old_set) == 0);
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(fd, data + sent, len - sent);
        if (n > 0) {
            sent += (size_t)n;
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
    if (masked) {
        struct timespec zero = { 0, 0 };
        (void)sigtimedwait(&pipe_set, NULL, &zero);
        (void)pthread_sigmask(SIG_SETMASK, &old_set, NULL);
    }
}

/* Executes prog with argv[] directly (zero shell injection) and hard wall-clock timeout.
 * Guards against BlueZ 5.50 `bluetoothctl` hanging indefinitely if bluetoothd dies. */
static int bt_exec_timeout(const char *prog, char *const argv[], const char *stdin_data,
                           int timeout_ms, char *out, size_t out_sz) {
    if (out && out_sz > 0) out[0] = '\0';
    int out_pipe[2] = { -1, -1 };
    int in_pipe[2]  = { -1, -1 };
    if (pipe(out_pipe) != 0) return -1;
    if (stdin_data && pipe(in_pipe) != 0) {
        close(out_pipe[0]); close(out_pipe[1]);
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(out_pipe[0]); close(out_pipe[1]);
        if (stdin_data) { close(in_pipe[0]); close(in_pipe[1]); }
        return -1;
    }
    if (pid == 0) {
        close(out_pipe[0]);
        dup2(out_pipe[1], STDOUT_FILENO);
        dup2(out_pipe[1], STDERR_FILENO);
        close(out_pipe[1]);

        if (stdin_data) {
            close(in_pipe[1]);
            dup2(in_pipe[0], STDIN_FILENO);
            close(in_pipe[0]);
        } else {
            int dn = open("/dev/null", O_RDONLY);
            if (dn >= 0) { dup2(dn, STDIN_FILENO); if (dn > 2) close(dn); }
        }
        for (int fd = 3; fd < 64; fd++) close(fd);
        execv(prog, argv);
        _exit(127);
    }

    close(out_pipe[1]);
    if (stdin_data) {
        close(in_pipe[0]);
        bt_write_pipe_safe(in_pipe[1], stdin_data, strlen(stdin_data));
        close(in_pipe[1]);
    }

    int fl = fcntl(out_pipe[0], F_GETFL, 0);
    if (fl >= 0) (void)fcntl(out_pipe[0], F_SETFL, fl | O_NONBLOCK);

    uint64_t deadline = bt_now_ms() + (uint64_t)(timeout_ms > 0 ? timeout_ms : 3000);
    size_t used = 0;
    char drain[512];
    bool timed_out = false;

    for (;;) {
        uint64_t now = bt_now_ms();
        if (now >= deadline) {
            timed_out = true;
            break;
        }
        int rem = (int)(deadline - now);
        if (rem > 200) rem = 200;

        struct pollfd pfd;
        pfd.fd = out_pipe[0];
        pfd.events = POLLIN | POLLHUP;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, rem);
        if (pr > 0) {
            for (;;) {
                char *dst = (out && used + 1 < out_sz) ? (out + used) : drain;
                size_t cap = (out && used + 1 < out_sz) ? (out_sz - 1 - used) : sizeof(drain);
                ssize_t n = read(out_pipe[0], dst, cap);
                if (n > 0) {
                    if (out && dst != drain) used += (size_t)n;
                } else if (n == 0) {
                    goto done_read;
                } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                    break;
                } else {
                    goto done_read;
                }
            }
            if (pfd.revents & POLLHUP) goto done_read;
        }
    }

done_read:
    if (out && out_sz > 0) out[used] = '\0';
    close(out_pipe[0]);

    int st = 0;
    if (timed_out) {
        (void)kill(pid, SIGTERM);
        bt_sleep_ms(120);
        if (waitpid(pid, &st, WNOHANG) == 0) {
            (void)kill(pid, SIGKILL);
            (void)waitpid(pid, &st, 0);
        }
        return -ETIMEDOUT;
    }

    /* Wait briefly for clean exit after stdout closed */
    for (int i = 0; i < 20; i++) {
        pid_t w = waitpid(pid, &st, WNOHANG);
        if (w == pid) {
            return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        }
        bt_sleep_ms(25);
    }
    (void)kill(pid, SIGKILL);
    (void)waitpid(pid, &st, 0);
    return -1;
}

static int bt_run_bluetoothctl(const char *subcmd, const char *arg1, int timeout_ms,
                               char *out, size_t out_sz) {
    if (!bt_is_proc_running("bluetoothd")) {
        if (out && out_sz > 0) out[0] = '\0';
        return -ENODEV;
    }
    char *argv[4];
    int i = 0;
    argv[i++] = (char *)"bluetoothctl";
    if (subcmd) argv[i++] = (char *)subcmd;
    if (arg1)   argv[i++] = (char *)arg1;
    argv[i] = NULL;
    return bt_exec_timeout("/usr/bin/bluetoothctl", argv, NULL, timeout_ms, out, out_sz);
}

static bool bt_stack_ensure_up(void) {
    /* 1. Ensure hci0 UART firmware (RTL8723DS) is attached */
    if (!bt_file_exists("/sys/class/bluetooth/hci0") || !bt_is_proc_running("rtk_hciattach")) {
        bt_kill_proc_by_name("rtk_hciattach");
        /* Only toggle rfkill0 (bt_default); rfkill1/2 are Wi-Fi and remain untouched */
        bt_write_sysfs("/sys/class/rfkill/rfkill0/state", "0\n");
        for (int i = 0; i < 10 && !bt_should_abort_work(); i++) bt_sleep_ms(100);
        if (bt_should_abort_work()) return false;
        bt_write_sysfs("/sys/class/rfkill/rfkill0/state", "1\n");
        for (int i = 0; i < 10 && !bt_should_abort_work(); i++) bt_sleep_ms(100);
        if (bt_should_abort_work()) return false;

        if (!bt_file_exists("/sys/module/hci_uart")) {
            char *ins_argv[] = { (char *)"insmod", (char *)"/usr/lib/modules/hci_uart.ko", NULL };
            const char *ins_bin = bt_file_exists("/sbin/insmod") ? "/sbin/insmod" : "/usr/sbin/insmod";
            (void)bt_exec_timeout(ins_bin, ins_argv, NULL, 3000, NULL, 0);
        }

        char *rtk_argv[] = {
            (char *)"rtk_hciattach", (char *)"-n", (char *)"-s", (char *)"115200",
            (char *)"/dev/ttyS4", (char *)"rtk_h5", NULL
        };
        if (!bt_spawn_daemon("/usr/bin/rtk_hciattach", rtk_argv)) return false;

        bool hci_ok = false;
        for (int i = 0; i < 40 && !bt_should_abort_work(); i++) {
            if (bt_file_exists("/sys/class/bluetooth/hci0")) {
                hci_ok = true;
                break;
            }
            bt_sleep_ms(250);
        }
        if (!hci_ok) return false;
    }

    char *up_argv[] = { (char *)"hciconfig", (char *)"hci0", (char *)"up", NULL };
    (void)bt_exec_timeout("/usr/bin/hciconfig", up_argv, NULL, 3000, NULL, 0);

    /* 2. Ensure BlueZ 5.50 daemon is running */
    if (!bt_is_proc_running("bluetoothd")) {
        char *btd_argv[] = { (char *)"bluetoothd", (char *)"-n", NULL };
        if (!bt_spawn_daemon("/usr/libexec/bluetooth/bluetoothd", btd_argv)) return false;
        for (int i = 0; i < 16 && !bt_should_abort_work(); i++) {
            bt_sleep_ms(200);
            char show_buf[512];
            if (bt_run_bluetoothctl("show", NULL, 1500, show_buf, sizeof(show_buf)) == 0 &&
                strstr(show_buf, "Controller ") != NULL) {
                break;
            }
        }
    }
    if (!bt_is_proc_running("bluetoothd")) return false;

    /* 3. Ensure NoInputNoOutput pairing agent is active for speaker/headset auto-pairing */
    if (!bt_is_proc_running("bt-agent") && bt_file_exists("/usr/bin/bt-agent")) {
        char *ag_argv[] = { (char *)"bt-agent", (char *)"-c", (char *)"NoInputNoOutput", NULL };
        (void)bt_spawn_daemon("/usr/bin/bt-agent", ag_argv);
        bt_sleep_ms(200);
    }

    /* 4. Ensure BlueALSA 1.3.1 A2DP Source is running.
     * CRITICAL E1 FIX: stale /var/run/bluealsa/hci0 causes EADDRINUSE on restart! */
    if (!bt_is_proc_running("bluealsa")) {
        (void)unlink("/var/run/bluealsa/hci0");
        char *ba_argv[] = {
            (char *)"bluealsa", (char *)"-i", (char *)"hci0",
            (char *)"-p", (char *)"a2dp-source",
            (char *)"--a2dp-keep-alive=5", NULL
        };
        if (!bt_spawn_daemon("/usr/bin/bluealsa", ba_argv)) return false;
        for (int i = 0; i < 15 && !bt_should_abort_work(); i++) {
            if (bt_file_exists("/var/run/bluealsa/hci0")) break;
            bt_sleep_ms(150);
        }
    }

    /* 5. Power on controller */
    (void)bt_run_bluetoothctl("power", "on", 3000, NULL, 0);
    return bt_is_proc_running("bluetoothd") && bt_is_proc_running("bluealsa");
}

static void bt_stack_teardown(const char *old_mac) {
    if (bt_is_proc_running("bluetoothd")) {
        (void)bt_run_bluetoothctl("scan", "off", 1500, NULL, 0);
        if (old_mac && old_mac[0]) {
            (void)bt_run_bluetoothctl("disconnect", old_mac, 2000, NULL, 0);
        }
    }
    bt_kill_proc_by_name("bt-agent");
    bt_kill_proc_by_name("bluealsa");
    bt_kill_proc_by_name("bluetoothd");
    bt_kill_proc_by_name("rtk_hciattach");
    (void)unlink("/var/run/bluealsa/hci0");
    /* Turn off Bluetooth radio rfkill0 only -> zero Wi-Fi impact & max battery life */
    bt_write_sysfs("/sys/class/rfkill/rfkill0/state", "0\n");
}

static bool bt_check_bluealsa_a2dp_ready(void) {
    if (!bt_file_exists("/var/run/bluealsa/hci0") || !bt_is_proc_running("bluealsa")) {
        return false;
    }
    char buf[1024];
    char *argv[] = { (char *)"amixer", (char *)"-D", (char *)"bluealsa", (char *)"scontrols", NULL };
    int rc = bt_exec_timeout("/usr/bin/amixer", argv, NULL, 2000, buf, sizeof(buf));
    if (rc != 0) return false;
    return (strstr(buf, "A2DP") != NULL);
}

static bool bt_query_device_info_linux(const char *mac, McBtDevice *dev) {
    char buf[2048];
    if (bt_run_bluetoothctl("info", mac, 2000, buf, sizeof(buf)) != 0) return false;
    return mc_bt_parse_device_info(buf, dev);
}

static void bt_refresh_devices_linux(const char *scan_log) {
    char devs_buf[8192];
    char paired_buf[4096];
    devs_buf[0] = '\0';
    paired_buf[0] = '\0';

    (void)bt_run_bluetoothctl("devices", NULL, 2500, devs_buf, sizeof(devs_buf));
    (void)bt_run_bluetoothctl("paired-devices", NULL, 2500, paired_buf, sizeof(paired_buf));

    enum { ENRICH_MAX = 24 };
    McBtDevice parsed[ENRICH_MAX];
    int cnt = mc_bt_parse_devices_output(devs_buf, paired_buf, parsed, ENRICH_MAX);
    if (scan_log && scan_log[0] && cnt > 0) {
        (void)mc_bt_apply_scan_rssi(scan_log, parsed, cnt);
    }

    /* Enrich up to ENRICH_MAX entries with Class/Icon/UUID/Connected info */
    for (int i = 0; i < cnt && !bt_should_abort_work(); i++) {
        (void)bt_query_device_info_linux(parsed[i].mac, &parsed[i]);
    }
    mc_bt_sort_devices(parsed, cnt);

    int keep = (cnt < MC_BT_MAX_DEVICES) ? cnt : MC_BT_MAX_DEVICES;
    pthread_mutex_lock(&g_bt_mu);
    g_bt.st.device_count = keep;
    for (int i = 0; i < keep; i++) {
        g_bt.st.devices[i] = parsed[i];
    }
    /* Re-sync connected flag with active ALSA route truth */
    if (g_bt.st.connected && g_bt.st.connected_mac[0]) {
        bool still_conn = false;
        for (int i = 0; i < keep; i++) {
            if (strcmp(g_bt.st.devices[i].mac, g_bt.st.connected_mac) == 0 &&
                g_bt.st.devices[i].connected) {
                still_conn = true;
                break;
            }
        }
        if (!still_conn) {
            bt_clear_active_route_locked("已断开，切回喇叭");
        }
    }
    pthread_mutex_unlock(&g_bt_mu);
}

static bool bt_do_connect_linux(const char *mac, bool is_auto_reconnect) {
    char norm[24];
    if (!mc_bt_normalize_mac(mac, norm)) return false;

    if (!bt_stack_ensure_up()) {
        pthread_mutex_lock(&g_bt_mu);
        g_bt.st.busy = false;
        bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "蓝牙启动失败");
        pthread_mutex_unlock(&g_bt_mu);
        return false;
    }

    /* Disconnect any other currently connected device cleanly first */
    char prev_mac[24] = "";
    pthread_mutex_lock(&g_bt_mu);
    if (g_bt.st.connected && g_bt.st.connected_mac[0] &&
        strcmp(g_bt.st.connected_mac, norm) != 0) {
        bt_copy_utf8(prev_mac, sizeof(prev_mac), g_bt.st.connected_mac);
        bt_clear_active_route_locked("正在切换设备...");
    }
    pthread_mutex_unlock(&g_bt_mu);
    if (prev_mac[0]) {
        (void)bt_run_bluetoothctl("disconnect", prev_mac, 2500, NULL, 0);
    }

    /* Check pairing status */
    McBtDevice info;
    memset(&info, 0, sizeof(info));
    bt_copy_utf8(info.mac, sizeof(info.mac), norm);
    info.rssi = MC_BT_RSSI_UNKNOWN;
    (void)bt_query_device_info_linux(norm, &info);

    if (is_auto_reconnect && !info.paired) {
        return false;
    }

    if (!info.paired) {
        pthread_mutex_lock(&g_bt_mu);
        bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "正在配对...");
        pthread_mutex_unlock(&g_bt_mu);

        char pair_out[1024];
        (void)bt_run_bluetoothctl("pair", norm, 12000, pair_out, sizeof(pair_out));
        if (bt_should_abort_work()) return false;
    }

    (void)bt_run_bluetoothctl("trust", norm, 3500, NULL, 0);

    pthread_mutex_lock(&g_bt_mu);
    bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "正在连接音频...");
    pthread_mutex_unlock(&g_bt_mu);

    char conn_out[1024];
    (void)bt_run_bluetoothctl("connect", norm, 10000, conn_out, sizeof(conn_out));
    if (bt_should_abort_work()) return false;

    /* Poll up to 4.5s for both BlueZ Connected:yes AND BlueALSA A2DP transport readiness */
    bool link_connected = false;
    bool a2dp_ready = false;
    bool retried_connect = false;
    uint64_t t0 = bt_now_ms();
    while (bt_now_ms() - t0 < 4500ull && !bt_should_abort_work()) {
        (void)bt_query_device_info_linux(norm, &info);
        link_connected = info.connected;
        if (link_connected && bt_check_bluealsa_a2dp_ready()) {
            a2dp_ready = true;
            break;
        }
        if (link_connected && !retried_connect && bt_now_ms() - t0 > 1800ull) {
            retried_connect = true;
            (void)bt_run_bluetoothctl("connect", norm, 4000, NULL, 0);
        }
        bt_sleep_ms(300);
    }

    if (a2dp_ready) {
        pthread_mutex_lock(&g_bt_mu);
        g_bt.st.busy = false;
        bt_activate_route_locked(norm, info.name[0] ? info.name : norm);
        bt_save_conf_from_state_locked();
        pthread_mutex_unlock(&g_bt_mu);
        bt_refresh_devices_linux(NULL);
        return true;
    }

    /* Link opened without A2DP sink -> disconnect to keep built-in speaker active */
    if (link_connected) {
        (void)bt_run_bluetoothctl("disconnect", norm, 2500, NULL, 0);
    }

    pthread_mutex_lock(&g_bt_mu);
    g_bt.st.busy = false;
    if (!is_auto_reconnect) {
        bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg),
                     link_connected ? "不支持音频外放" : "连接失败，请重连");
    } else {
        bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "蓝牙已开启，未连接");
    }
    pthread_mutex_unlock(&g_bt_mu);
    bt_refresh_devices_linux(NULL);
    return false;
}

/* Interruptible 12s BR/EDR-first scan that streams live RSSI and refreshes UI every ~2s */
static void bt_do_scan_linux(void) {
    if (!bt_stack_ensure_up()) {
        pthread_mutex_lock(&g_bt_mu);
        g_bt.st.scanning = false;
        g_bt.st.busy = false;
        bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "蓝牙启动失败");
        pthread_mutex_unlock(&g_bt_mu);
        return;
    }

    int in_p[2], out_p[2];
    if (pipe(in_p) != 0) return;
    if (pipe(out_p) != 0) {
        close(in_p[0]); close(in_p[1]);
        return;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(in_p[0]); close(in_p[1]);
        close(out_p[0]); close(out_p[1]);
        return;
    }
    if (pid == 0) {
        close(in_p[1]);
        close(out_p[0]);
        dup2(in_p[0], STDIN_FILENO);
        dup2(out_p[1], STDOUT_FILENO);
        dup2(out_p[1], STDERR_FILENO);
        close(in_p[0]);
        close(out_p[1]);
        for (int fd = 3; fd < 64; fd++) close(fd);
        char *argv[] = { (char *)"bluetoothctl", NULL };
        execv("/usr/bin/bluetoothctl", argv);
        _exit(127);
    }

    close(in_p[0]);
    close(out_p[1]);
    int fl = fcntl(out_p[0], F_GETFL, 0);
    if (fl >= 0) (void)fcntl(out_p[0], F_SETFL, fl | O_NONBLOCK);

    /* Prefer Classic BR/EDR discovery so BLE smart bulbs don't flood the 16-slot list */
    const char *start_cmds = "menu scan\ntransport bredr\nback\nscan on\n";
    bt_write_pipe_safe(in_p[1], start_cmds, strlen(start_cmds));

    char *scan_log = (char *)calloc(1, 16384);
    size_t log_used = 0;
    bool fell_back_auto = false;

    uint64_t t_start = bt_now_ms();
    uint64_t last_refresh = t_start;
    uint64_t end_ms = t_start + (uint64_t)MC_BT_SCAN_SEC * 1000ull;

    while (bt_now_ms() < end_ms && !bt_should_abort_scan()) {
        struct pollfd pfd;
        pfd.fd = out_p[0];
        pfd.events = POLLIN | POLLHUP;
        pfd.revents = 0;
        int pr = poll(&pfd, 1, 200);
        if (pr > 0) {
            char tmp[512];
            for (;;) {
                ssize_t n = read(out_p[0], tmp, sizeof(tmp));
                if (n > 0) {
                    if (scan_log && log_used + 1 < 16384) {
                        size_t take = (size_t)n;
                        if (log_used + take >= 16384) take = 16383 - log_used;
                        memcpy(scan_log + log_used, tmp, take);
                        log_used += take;
                        scan_log[log_used] = '\0';
                    }
                } else {
                    break;
                }
            }
            if (!fell_back_auto && scan_log && strstr(scan_log, "Failed to set discovery filter")) {
                fell_back_auto = true;
                const char *fb = "scan on\n";
                bt_write_pipe_safe(in_p[1], fb, strlen(fb));
            }
            if (pfd.revents & POLLHUP) break;
        }

        uint64_t now = bt_now_ms();
        if (now - last_refresh >= 2000ull) {
            last_refresh = now;
            bt_refresh_devices_linux(scan_log);
        }
    }

    /* Cleanly stop discovery */
    const char *stop_cmds = "scan off\nquit\n";
    bt_write_pipe_safe(in_p[1], stop_cmds, strlen(stop_cmds));
    close(in_p[1]);
    close(out_p[0]);

    int st = 0;
    bool exited = false;
    for (int i = 0; i < 10; i++) {
        if (waitpid(pid, &st, WNOHANG) == pid) {
            exited = true;
            break;
        }
        bt_sleep_ms(50);
    }
    if (!exited) {
        (void)kill(pid, SIGKILL);
        (void)waitpid(pid, &st, 0);
    }

    (void)bt_run_bluetoothctl("scan", "off", 1500, NULL, 0);

    pthread_mutex_lock(&g_bt_mu);
    bool preempted = g_bt.quit || (g_bt.pending_cmd != BT_CMD_NONE);
    pthread_mutex_unlock(&g_bt_mu);

    if (!preempted) {
        bt_refresh_devices_linux(scan_log);
    }
    free(scan_log);

    pthread_mutex_lock(&g_bt_mu);
    g_bt.st.scanning = false;
    g_bt.scan_cancel = false;
    if (!preempted && !g_bt.quit && g_bt.pending_cmd == BT_CMD_NONE) {
        if (g_bt.st.connected && g_bt.st.connected_name[0]) {
            bt_set_prefixed_msg(g_bt.st.status_msg, sizeof(g_bt.st.status_msg),
                                "已连: ", g_bt.st.connected_name);
        } else if (g_bt.st.enabled) {
            if (g_bt.st.device_count > 0) {
                snprintf(g_bt.st.status_msg, sizeof(g_bt.st.status_msg),
                         "找到 %d 个设备", g_bt.st.device_count);
            } else {
                bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "未找到蓝牙音箱");
            }
        }
    }
    pthread_mutex_unlock(&g_bt_mu);
}

static void bt_verify_active_link_linux(void) {
    char mac[24] = "";
    pthread_mutex_lock(&g_bt_mu);
    bool should_check = g_bt.st.enabled && g_bt.st.connected && g_bt.st.connected_mac[0];
    if (should_check) bt_copy_utf8(mac, sizeof(mac), g_bt.st.connected_mac);
    pthread_mutex_unlock(&g_bt_mu);
    if (!should_check) return;

    McBtDevice info;
    memset(&info, 0, sizeof(info));
    bt_copy_utf8(info.mac, sizeof(info.mac), mac);
    info.rssi = MC_BT_RSSI_UNKNOWN;
    bool ok = bt_is_proc_running("bluealsa") &&
              bt_query_device_info_linux(mac, &info) &&
              info.connected;
    if (!ok) {
        pthread_mutex_lock(&g_bt_mu);
        if (g_bt.st.connected && strcmp(g_bt.st.connected_mac, mac) == 0) {
            bt_clear_active_route_locked("音箱已断开，切回喇叭");
        }
        pthread_mutex_unlock(&g_bt_mu);
    }
}

static void *bt_worker_thread_fn(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&g_bt_mu);
        while (!g_bt.quit && g_bt.pending_cmd == BT_CMD_NONE) {
            if (g_bt.st.enabled && g_bt.st.connected) {
                /* Periodic 3s link health check when connected so sudden speaker power-off
                 * switches cleanly back to built-in speaker even while idle. */
                struct timespec ts;
                clock_gettime(CLOCK_MONOTONIC, &ts);
                ts.tv_sec += 3;
                int wr = pthread_cond_timedwait(&g_bt.cv, &g_bt_mu, &ts);
                if (wr == ETIMEDOUT && !g_bt.quit && g_bt.pending_cmd == BT_CMD_NONE) {
                    g_bt.pending_cmd = BT_CMD_VERIFY_LINK;
                    break;
                }
            } else {
                pthread_cond_wait(&g_bt.cv, &g_bt_mu);
            }
        }
        if (g_bt.quit) {
            pthread_mutex_unlock(&g_bt_mu);
            break;
        }
        BtCmdType cmd = g_bt.pending_cmd;
        char target_mac[24];
        bt_copy_utf8(target_mac, sizeof(target_mac), g_bt.pending_mac);
        g_bt.pending_cmd = BT_CMD_NONE;
        g_bt.pending_mac[0] = '\0';
        pthread_mutex_unlock(&g_bt_mu);

        if (cmd == BT_CMD_ENABLE) {
            if (bt_stack_ensure_up()) {
                bt_refresh_devices_linux(NULL);
                char auto_mac[24] = "";
                pthread_mutex_lock(&g_bt_mu);
                if (g_bt.last_mac[0]) {
                    bt_copy_utf8(auto_mac, sizeof(auto_mac), g_bt.last_mac);
                } else {
                    for (int i = 0; i < g_bt.st.device_count; i++) {
                        if (g_bt.st.devices[i].paired && g_bt.st.devices[i].is_audio) {
                            bt_copy_utf8(auto_mac, sizeof(auto_mac), g_bt.st.devices[i].mac);
                            break;
                        }
                    }
                }
                pthread_mutex_unlock(&g_bt_mu);

                bool reconnected = false;
                if (auto_mac[0] && !bt_should_abort_work()) {
                    pthread_mutex_lock(&g_bt_mu);
                    bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "自动重连上次音箱...");
                    pthread_mutex_unlock(&g_bt_mu);
                    reconnected = bt_do_connect_linux(auto_mac, true);
                }
                pthread_mutex_lock(&g_bt_mu);
                g_bt.st.busy = false;
                if (!reconnected && g_bt.st.enabled && !g_bt.st.connected) {
                    bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "蓝牙已开启，未连接");
                }
                pthread_mutex_unlock(&g_bt_mu);
            } else {
                pthread_mutex_lock(&g_bt_mu);
                g_bt.st.busy = false;
                bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "蓝牙启动失败");
                pthread_mutex_unlock(&g_bt_mu);
            }
        } else if (cmd == BT_CMD_DISABLE) {
            bt_stack_teardown(target_mac);
            pthread_mutex_lock(&g_bt_mu);
            g_bt.st.scanning = false;
            g_bt.st.busy = false;
            g_bt.st.device_count = 0;
            if (!g_bt.st.enabled) {
                bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "蓝牙已关闭");
            }
            pthread_mutex_unlock(&g_bt_mu);
        } else if (cmd == BT_CMD_SCAN) {
            bt_do_scan_linux();
        } else if (cmd == BT_CMD_CONNECT) {
            (void)bt_do_connect_linux(target_mac, false);
        } else if (cmd == BT_CMD_DISCONNECT) {
            if (target_mac[0]) {
                (void)bt_run_bluetoothctl("disconnect", target_mac, 3000, NULL, 0);
            }
            bt_refresh_devices_linux(NULL);
            pthread_mutex_lock(&g_bt_mu);
            g_bt.st.busy = false;
            pthread_mutex_unlock(&g_bt_mu);
        } else if (cmd == BT_CMD_FORGET) {
            if (target_mac[0]) {
                (void)bt_run_bluetoothctl("disconnect", target_mac, 2500, NULL, 0);
                (void)bt_run_bluetoothctl("untrust", target_mac, 2500, NULL, 0);
                (void)bt_run_bluetoothctl("remove", target_mac, 3000, NULL, 0);
            }
            bt_refresh_devices_linux(NULL);
            pthread_mutex_lock(&g_bt_mu);
            g_bt.st.busy = false;
            if (!g_bt.st.connected) {
                bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "已移除设备");
            }
            pthread_mutex_unlock(&g_bt_mu);
        } else if (cmd == BT_CMD_VERIFY_LINK) {
            bt_verify_active_link_linux();
        }
    }
    return NULL;
}

#else /* MC_HOST_SIM or non-Linux host simulation mode */

static void bt_sim_populate_devices_locked(bool include_unpaired) {
    static const McBtDevice sim_seed[] = {
        { "02:11:22:33:44:55", "客厅蓝牙音箱",  true,  false, true,  -52 },
        { "AA:BB:CC:11:22:33", "卧室蓝牙音箱",  true,  false, true,  -61 },
        { "11:22:33:44:55:66", "便携蓝牙耳机",  false, false, true,  -58 },
        { "22:33:44:55:66:77", "书房便携音箱",  false, false, true,  -70 },
    };
    int cnt = 0;
    for (size_t i = 0; i < sizeof(sim_seed) / sizeof(sim_seed[0]); i++) {
        if (!include_unpaired && !sim_seed[i].paired) continue;
        g_bt.st.devices[cnt] = sim_seed[i];
        if (g_bt.st.connected && strcmp(g_bt.st.devices[cnt].mac, g_bt.st.connected_mac) == 0) {
            g_bt.st.devices[cnt].connected = true;
        }
        cnt++;
    }
    g_bt.st.device_count = cnt;
    mc_bt_sort_devices(g_bt.st.devices, g_bt.st.device_count);
}

#endif /* MC_BT_REAL_LINUX */

/* =========================================================================
 * Public API Implementation
 * ========================================================================= */

int mc_bt_init(const char *conf_path) {
    pthread_mutex_lock(&g_bt_mu);
    if (g_bt.initialized) {
        pthread_mutex_unlock(&g_bt_mu);
        return 0;
    }
    memset(&g_bt, 0, sizeof(g_bt));
    bt_copy_utf8(g_bt.conf_path, sizeof(g_bt.conf_path),
                 (conf_path && conf_path[0]) ? conf_path : MC_BT_DEFAULT_CONF);

    bool saved_en = false;
    (void)mc_bt_conf_load(g_bt.conf_path, &saved_en,
                          g_bt.last_mac, sizeof(g_bt.last_mac),
                          g_bt.last_name, sizeof(g_bt.last_name));
    g_bt.st.enabled = saved_en;
    bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg),
                 saved_en ? "正在开启蓝牙..." : "蓝牙已关闭");

#if MC_BT_REAL_LINUX
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    (void)pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    if (pthread_cond_init(&g_bt.cv, &attr) == 0) {
        g_bt.cv_ok = true;
    }
    pthread_condattr_destroy(&attr);

    if (saved_en) {
        g_bt.st.busy = true;
        g_bt.pending_cmd = BT_CMD_ENABLE;
    }
    if (pthread_create(&g_bt.worker, NULL, bt_worker_thread_fn, NULL) == 0) {
        g_bt.worker_ok = true;
    }
    g_bt.initialized = true;
    pthread_mutex_unlock(&g_bt_mu);
    return 0;
#else
    if (saved_en) {
        bt_sim_populate_devices_locked(false);
        if (g_bt.last_mac[0]) {
            bt_activate_route_locked(g_bt.last_mac,
                                     g_bt.last_name[0] ? g_bt.last_name : g_bt.last_mac);
        } else {
            bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "蓝牙已开启，未连接");
        }
    }
    g_bt.initialized = true;
    pthread_mutex_unlock(&g_bt_mu);
    return 0;
#endif
}

void mc_bt_shutdown(void) {
    pthread_mutex_lock(&g_bt_mu);
    if (!g_bt.initialized) {
        pthread_mutex_unlock(&g_bt_mu);
        return;
    }
    g_bt.quit = true;
    g_bt.scan_cancel = true;
    g_bt.st.scanning = false;
#if MC_BT_REAL_LINUX
    if (g_bt.cv_ok) pthread_cond_signal(&g_bt.cv);
    bool join_worker = g_bt.worker_ok;
    pthread_t th = g_bt.worker;
    g_bt.worker_ok = false;
    pthread_mutex_unlock(&g_bt_mu);

    if (join_worker) {
        (void)pthread_join(th, NULL);
    }
    pthread_mutex_lock(&g_bt_mu);
    if (g_bt.cv_ok) {
        pthread_cond_destroy(&g_bt.cv);
        g_bt.cv_ok = false;
    }
#endif
    g_bt.initialized = false;
    pthread_mutex_unlock(&g_bt_mu);
}

void mc_bt_set_enabled(bool on) {
    pthread_mutex_lock(&g_bt_mu);
    if (!g_bt.initialized) {
        pthread_mutex_unlock(&g_bt_mu);
        return;
    }
    g_bt.st.enabled = on;
    bt_save_conf_from_state_locked();

    if (on) {
        g_bt.scan_cancel = false;
#if MC_BT_REAL_LINUX
        g_bt.st.busy = true;
        bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "正在开启蓝牙...");
        g_bt.pending_cmd = BT_CMD_ENABLE;
        g_bt.pending_mac[0] = '\0';
        if (g_bt.cv_ok) pthread_cond_signal(&g_bt.cv);
#else
        g_bt.st.busy = false;
        bt_sim_populate_devices_locked(false);
        if (g_bt.last_mac[0]) {
            bt_activate_route_locked(g_bt.last_mac,
                                     g_bt.last_name[0] ? g_bt.last_name : g_bt.last_mac);
        } else {
            bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "蓝牙已开启，未连接");
        }
#endif
    } else {
#if MC_BT_REAL_LINUX
        char old_mac[24];
        bt_copy_utf8(old_mac, sizeof(old_mac), g_bt.st.connected_mac);
#endif
        g_bt.scan_cancel = true;
        g_bt.st.scanning = false;
        bt_clear_active_route_locked("已关闭，切回喇叭");
#if MC_BT_REAL_LINUX
        g_bt.st.busy = true;
        g_bt.pending_cmd = BT_CMD_DISABLE;
        bt_copy_utf8(g_bt.pending_mac, sizeof(g_bt.pending_mac), old_mac);
        if (g_bt.cv_ok) pthread_cond_signal(&g_bt.cv);
#else
        g_bt.st.busy = false;
        g_bt.st.device_count = 0;
#endif
    }
    pthread_mutex_unlock(&g_bt_mu);
}

void mc_bt_start_scan(void) {
    pthread_mutex_lock(&g_bt_mu);
    if (!g_bt.initialized) {
        pthread_mutex_unlock(&g_bt_mu);
        return;
    }
    if (!g_bt.st.enabled) {
        g_bt.st.enabled = true;
        bt_save_conf_from_state_locked();
    }
    g_bt.scan_cancel = false;
#if MC_BT_REAL_LINUX
    g_bt.st.scanning = true;
    bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "搜索中...");
    g_bt.pending_cmd = BT_CMD_SCAN;
    g_bt.pending_mac[0] = '\0';
    if (g_bt.cv_ok) pthread_cond_signal(&g_bt.cv);
#else
    g_bt.st.scanning = false;
    bt_sim_populate_devices_locked(true);
    snprintf(g_bt.st.status_msg, sizeof(g_bt.st.status_msg),
             "找到 %d 个设备", g_bt.st.device_count);
#endif
    pthread_mutex_unlock(&g_bt_mu);
}

void mc_bt_stop_scan(void) {
    pthread_mutex_lock(&g_bt_mu);
    if (!g_bt.initialized) {
        pthread_mutex_unlock(&g_bt_mu);
        return;
    }
    g_bt.scan_cancel = true;
    g_bt.st.scanning = false;
    pthread_mutex_unlock(&g_bt_mu);
}

void mc_bt_connect(const char *mac) {
    char norm[24];
    if (!mc_bt_normalize_mac(mac, norm)) return;

    pthread_mutex_lock(&g_bt_mu);
    if (!g_bt.initialized) {
        pthread_mutex_unlock(&g_bt_mu);
        return;
    }
    if (!g_bt.st.enabled) {
        g_bt.st.enabled = true;
        bt_save_conf_from_state_locked();
    }
    g_bt.scan_cancel = true;
    g_bt.st.scanning = false;
#if MC_BT_REAL_LINUX
    g_bt.st.busy = true;
    bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "正在连接...");
    g_bt.pending_cmd = BT_CMD_CONNECT;
    bt_copy_utf8(g_bt.pending_mac, sizeof(g_bt.pending_mac), norm);
    if (g_bt.cv_ok) pthread_cond_signal(&g_bt.cv);
#else
    const char *found_name = norm;
    for (int i = 0; i < g_bt.st.device_count; i++) {
        if (strcmp(g_bt.st.devices[i].mac, norm) == 0 && g_bt.st.devices[i].name[0]) {
            found_name = g_bt.st.devices[i].name;
            break;
        }
    }
    char name_copy[64];
    bt_copy_utf8(name_copy, sizeof(name_copy), found_name);
    g_bt.st.busy = false;
    bt_activate_route_locked(norm, name_copy);
    bt_save_conf_from_state_locked();
#endif
    pthread_mutex_unlock(&g_bt_mu);
}

void mc_bt_disconnect(void) {
    pthread_mutex_lock(&g_bt_mu);
    if (!g_bt.initialized) {
        pthread_mutex_unlock(&g_bt_mu);
        return;
    }
#if MC_BT_REAL_LINUX
    char old_mac[24];
    bt_copy_utf8(old_mac, sizeof(old_mac), g_bt.st.connected_mac);
#endif
    bt_clear_active_route_locked("已断开，切回喇叭");
#if MC_BT_REAL_LINUX
    if (old_mac[0]) {
        g_bt.st.busy = true;
        g_bt.pending_cmd = BT_CMD_DISCONNECT;
        bt_copy_utf8(g_bt.pending_mac, sizeof(g_bt.pending_mac), old_mac);
        if (g_bt.cv_ok) pthread_cond_signal(&g_bt.cv);
    }
#endif
    pthread_mutex_unlock(&g_bt_mu);
}

void mc_bt_forget(const char *mac) {
    char norm[24];
    if (!mc_bt_normalize_mac(mac, norm)) return;

    pthread_mutex_lock(&g_bt_mu);
    if (!g_bt.initialized) {
        pthread_mutex_unlock(&g_bt_mu);
        return;
    }
    if (g_bt.st.connected && strcmp(g_bt.st.connected_mac, norm) == 0) {
        bt_clear_active_route_locked("已移除，切回喇叭");
    }
    if (strcmp(g_bt.last_mac, norm) == 0) {
        g_bt.last_mac[0] = '\0';
        g_bt.last_name[0] = '\0';
        bt_save_conf_from_state_locked();
    }
#if MC_BT_REAL_LINUX
    g_bt.scan_cancel = true;
    g_bt.st.busy = true;
    g_bt.pending_cmd = BT_CMD_FORGET;
    bt_copy_utf8(g_bt.pending_mac, sizeof(g_bt.pending_mac), norm);
    if (g_bt.cv_ok) pthread_cond_signal(&g_bt.cv);
#else
    for (int i = 0; i < g_bt.st.device_count; i++) {
        if (strcmp(g_bt.st.devices[i].mac, norm) == 0) {
            for (int j = i + 1; j < g_bt.st.device_count; j++) {
                g_bt.st.devices[j - 1] = g_bt.st.devices[j];
            }
            g_bt.st.device_count--;
            break;
        }
    }
    if (!g_bt.st.connected) {
        bt_copy_utf8(g_bt.st.status_msg, sizeof(g_bt.st.status_msg), "已移除设备");
    }
#endif
    pthread_mutex_unlock(&g_bt_mu);
}

void mc_bt_notify_pcm_error(void) {
    pthread_mutex_lock(&g_bt_mu);
    if (!g_bt.initialized) {
        pthread_mutex_unlock(&g_bt_mu);
        return;
    }
    if (g_bt.st.connected || g_bt.st.alsa_pcm[0] != '\0') {
        char old_mac[24];
        bt_copy_utf8(old_mac, sizeof(old_mac), g_bt.st.connected_mac);
        bt_clear_active_route_locked("音箱已断开，切回喇叭");
#if MC_BT_REAL_LINUX
        if (g_bt.pending_cmd == BT_CMD_NONE && g_bt.cv_ok && old_mac[0]) {
            g_bt.pending_cmd = BT_CMD_DISCONNECT;
            bt_copy_utf8(g_bt.pending_mac, sizeof(g_bt.pending_mac), old_mac);
            pthread_cond_signal(&g_bt.cv);
        }
#endif
    }
    pthread_mutex_unlock(&g_bt_mu);
}

void mc_bt_get_status(McBtStatus *out) {
    if (!out) return;
    pthread_mutex_lock(&g_bt_mu);
    *out = g_bt.st;
    pthread_mutex_unlock(&g_bt_mu);
}

bool mc_bt_get_active_pcm(char *out_pcm, size_t n, uint32_t *out_seq) {
    pthread_mutex_lock(&g_bt_mu);
    bool active = g_bt.st.connected && (g_bt.st.alsa_pcm[0] != '\0');
    if (out_pcm && n > 0) {
        if (active) {
            bt_copy_utf8(out_pcm, n, g_bt.st.alsa_pcm);
        } else {
            out_pcm[0] = '\0';
        }
    }
    if (out_seq) *out_seq = g_bt.st.route_seq;
    pthread_mutex_unlock(&g_bt_mu);
    return active;
}
