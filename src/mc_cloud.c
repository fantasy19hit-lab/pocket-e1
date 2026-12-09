#define _POSIX_C_SOURCE 200809L
#include "mc_cloud.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#if defined(MC_ENABLE_AI) && !defined(MC_HOST_SIM)
#define MC_CLOUD_HAVE_OPENSSL 1
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#else
#define MC_CLOUD_HAVE_OPENSSL 0
#endif

static const char *const CLOUD_ARCHIVE_FILES[MC_CLOUD_ARCHIVE_COUNT] = {
    "stats.conf",
    "collection.tsv",
    "story_history.tsv",
    "pet.conf",
    "island.conf",
};

static int archive_file_index(const char *name) {
    if (!name) return -1;
    for (int i = 0; i < MC_CLOUD_ARCHIVE_COUNT; i++) {
        if (strcmp(name, CLOUD_ARCHIVE_FILES[i]) == 0) return i;
    }
    return -1;
}

static bool is_safe_filename(const char *name) {
    if (!name || !name[0]) return false;
    if (name[0] == '.') return false;
    size_t len = 0;
    for (const char *p = name; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (!(isalnum(c) || c == '.' || c == '_' || c == '-')) return false;
        if (c == '.' && p[1] == '.') return false;
        if (++len > 64) return false;
    }
    return true;
}

static int64_t cloud_now_epoch(const McCloudSync *st) {
    if (st && st->time_fn) return st->time_fn(st->time_user);
    return (int64_t)time(NULL);
}

static void format_epoch_short(int64_t epoch, char *out, size_t out_sz) {
    if (!out || out_sz == 0) return;
    if (epoch <= MC_CLOUD_MIN_VALID_EPOCH) {
        snprintf(out, out_sz, "尚未备份");
        return;
    }
    time_t t = (time_t)epoch;
    struct tm lt;
    if (localtime_r(&t, &lt)) {
        snprintf(out, out_sz, "%02d-%02d %02d:%02d",
                 lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
    } else {
        snprintf(out, out_sz, "已备份");
    }
}

/* =========================================================================
 * 1. Growable Bounded Byte Buffer & RFC 8259 JSON Escaping
 * ========================================================================= */
typedef struct {
    char  *data;
    size_t len;
    size_t cap;
    size_t limit;
} CloudBuf;

static bool cb_init(CloudBuf *b, size_t init_cap, size_t limit) {
    memset(b, 0, sizeof(*b));
    if (init_cap < 64) init_cap = 64;
    if (limit > 0 && init_cap > limit + 1) init_cap = limit + 1;
    b->data = (char *)malloc(init_cap);
    if (!b->data) return false;
    b->data[0] = '\0';
    b->cap = init_cap;
    b->limit = limit;
    return true;
}

static void cb_free(CloudBuf *b) {
    free(b->data);
    memset(b, 0, sizeof(*b));
}

static bool cb_reserve(CloudBuf *b, size_t extra) {
    if (extra > SIZE_MAX - b->len - 1) return false;
    size_t need = b->len + extra;
    if (b->limit > 0 && need > b->limit) return false;
    if (need + 1 <= b->cap) return true;
    size_t ncap = b->cap ? b->cap : 64;
    while (ncap < need + 1) {
        if (ncap > SIZE_MAX / 2) {
            ncap = need + 1;
            break;
        }
        ncap *= 2;
    }
    if (b->limit > 0 && ncap > b->limit + 1) ncap = b->limit + 1;
    char *nb = (char *)realloc(b->data, ncap);
    if (!nb) return false;
    b->data = nb;
    b->cap = ncap;
    return true;
}

static bool cb_append_mem(CloudBuf *b, const char *s, size_t n) {
    if (!cb_reserve(b, n)) return false;
    if (n > 0) memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return true;
}

static bool cb_append_str(CloudBuf *b, const char *s) {
    return cb_append_mem(b, s, strlen(s));
}

static bool cb_append_ch(CloudBuf *b, char c) {
    return cb_append_mem(b, &c, 1);
}

static bool cb_append_json_str(CloudBuf *b, const char *s, size_t n) {
    static const char HEX[] = "0123456789abcdef";
    if (!cb_append_ch(b, '"')) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
            case '"':  if (!cb_append_mem(b, "\\\"", 2)) return false; break;
            case '\\': if (!cb_append_mem(b, "\\\\", 2)) return false; break;
            case '\b': if (!cb_append_mem(b, "\\b", 2)) return false; break;
            case '\f': if (!cb_append_mem(b, "\\f", 2)) return false; break;
            case '\n': if (!cb_append_mem(b, "\\n", 2)) return false; break;
            case '\r': if (!cb_append_mem(b, "\\r", 2)) return false; break;
            case '\t': if (!cb_append_mem(b, "\\t", 2)) return false; break;
            default:
                if (c < 0x20) {
                    char esc[6] = { '\\', 'u', '0', '0', HEX[(c >> 4) & 0xF], HEX[c & 0xF] };
                    if (!cb_append_mem(b, esc, 6)) return false;
                } else {
                    if (!cb_append_ch(b, (char)c)) return false;
                }
                break;
        }
    }
    return cb_append_ch(b, '"');
}

/* =========================================================================
 * 2. Local File Helpers (.bak Protection + Atomic .tmp + fsync + rename)
 * ========================================================================= */
static bool ensure_dir_recursive(const char *path) {
    if (!path || !path[0]) return false;
    char tmp[320];
    int n = snprintf(tmp, sizeof(tmp), "%s", path);
    if (n <= 0 || (size_t)n >= sizeof(tmp)) return false;
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return false;
    return true;
}

/* Returns: 0 = read ok, 1 = file missing (ENOENT), -1 = error / too large */
static int read_entire_file(const char *path, size_t max_bytes, char **out_buf, size_t *out_len) {
    *out_buf = NULL;
    *out_len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) {
        return (errno == ENOENT) ? 1 : -1;
    }
    CloudBuf b;
    if (!cb_init(&b, 1024, max_bytes)) {
        fclose(f);
        return -1;
    }
    char chunk[4096];
    for (;;) {
        size_t got = fread(chunk, 1, sizeof(chunk), f);
        if (got > 0) {
            if (!cb_append_mem(&b, chunk, got)) {
                cb_free(&b);
                fclose(f);
                return -1;
            }
        }
        if (got < sizeof(chunk)) {
            if (ferror(f)) {
                cb_free(&b);
                fclose(f);
                return -1;
            }
            break;
        }
    }
    fclose(f);
    *out_buf = b.data;
    *out_len = b.len;
    return 0;
}

static bool atomic_write_file(const char *dst_path, const char *data, size_t len) {
    char tmp_path[384];
    int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", dst_path);
    if (n <= 0 || (size_t)n >= sizeof(tmp_path)) return false;

    FILE *f = fopen(tmp_path, "wb");
    if (!f) return false;
    bool ok = true;
    if (len > 0 && fwrite(data, 1, len, f) != len) ok = false;
    if (ok && fflush(f) != 0) ok = false;
    if (ok && fsync(fileno(f)) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    if (!ok) {
        unlink(tmp_path);
        return false;
    }
    if (rename(tmp_path, dst_path) != 0) {
        unlink(tmp_path);
        return false;
    }
    return true;
}

static bool backup_existing_file(const char *src_path) {
    char *old_data = NULL;
    size_t old_len = 0;
    int rc = read_entire_file(src_path, MC_CLOUD_MAX_JSON_BYTES, &old_data, &old_len);
    if (rc == 1) return true; /* No existing local file to back up */
    if (rc < 0) return false;

    char bak_path[384];
    int n = snprintf(bak_path, sizeof(bak_path), "%s.bak", src_path);
    bool ok = false;
    if (n > 0 && (size_t)n < sizeof(bak_path)) {
        ok = atomic_write_file(bak_path, old_data, old_len);
    }
    free(old_data);
    return ok;
}

/* =========================================================================
 * 3. Snapshot JSON Packing
 * ========================================================================= */
bool mc_cloud_pack_dir_json(const char *data_dir,
                            const char *device,
                            int64_t updated_at,
                            char **out_json,
                            size_t *out_len,
                            int *out_file_count) {
    if (out_json) *out_json = NULL;
    if (out_len) *out_len = 0;
    if (out_file_count) *out_file_count = 0;
    if (!data_dir || !data_dir[0] || !device || !device[0] || !out_json) return false;

    CloudBuf b;
    if (!cb_init(&b, 4096, MC_CLOUD_MAX_JSON_BYTES)) return false;

    char hdr_ts[64];
    snprintf(hdr_ts, sizeof(hdr_ts), ",\"updated_at\":%lld,\"files\":{", (long long)updated_at);
    if (!cb_append_str(&b, "{\"version\":1,\"device\":") ||
        !cb_append_json_str(&b, device, strlen(device)) ||
        !cb_append_str(&b, hdr_ts)) {
        cb_free(&b);
        return false;
    }

    int count = 0;
    for (int i = 0; i < MC_CLOUD_ARCHIVE_COUNT; i++) {
        char path[320];
        int pn = snprintf(path, sizeof(path), "%s/%s", data_dir, CLOUD_ARCHIVE_FILES[i]);
        if (pn <= 0 || (size_t)pn >= sizeof(path)) {
            cb_free(&b);
            return false;
        }
        char *fdata = NULL;
        size_t flen = 0;
        int rc = read_entire_file(path, MC_CLOUD_MAX_JSON_BYTES, &fdata, &flen);
        if (rc == 1) continue; /* Missing file is cleanly tolerated */
        if (rc < 0) {
            cb_free(&b);
            return false;
        }
        bool ok = true;
        if (count > 0) ok = cb_append_ch(&b, ',');
        if (ok) ok = cb_append_json_str(&b, CLOUD_ARCHIVE_FILES[i], strlen(CLOUD_ARCHIVE_FILES[i]));
        if (ok) ok = cb_append_ch(&b, ':');
        if (ok) ok = cb_append_json_str(&b, fdata, flen);
        free(fdata);
        if (!ok) {
            cb_free(&b);
            return false;
        }
        count++;
    }

    if (!cb_append_str(&b, "}}")) {
        cb_free(&b);
        return false;
    }

    *out_json = b.data;
    if (out_len) *out_len = b.len;
    if (out_file_count) *out_file_count = count;
    return true;
}

/* =========================================================================
 * 4. Strict RFC 8259 Snapshot JSON Parser & Atomic Restore
 * ========================================================================= */
typedef struct {
    const char *p;
    const char *end;
    int         depth;
} JsonCursor;

static void js_skip_ws(JsonCursor *c) {
    while (c->p < c->end) {
        char ch = *c->p;
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') c->p++;
        else break;
    }
}

static bool js_hex4(const char *s, uint32_t *out) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        unsigned char ch = (unsigned char)s[i];
        v <<= 4;
        if (ch >= '0' && ch <= '9') v |= (uint32_t)(ch - '0');
        else if (ch >= 'a' && ch <= 'f') v |= (uint32_t)(10 + ch - 'a');
        else if (ch >= 'A' && ch <= 'F') v |= (uint32_t)(10 + ch - 'A');
        else return false;
    }
    *out = v;
    return true;
}

static bool js_append_utf8(CloudBuf *b, uint32_t cp) {
    char tmp[4];
    if (cp <= 0x7Fu) {
        tmp[0] = (char)cp;
        return cb_append_mem(b, tmp, 1);
    }
    if (cp <= 0x7FFu) {
        tmp[0] = (char)(0xC0u | (cp >> 6));
        tmp[1] = (char)(0x80u | (cp & 0x3Fu));
        return cb_append_mem(b, tmp, 2);
    }
    if (cp <= 0xFFFFu) {
        tmp[0] = (char)(0xE0u | (cp >> 12));
        tmp[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        tmp[2] = (char)(0x80u | (cp & 0x3Fu));
        return cb_append_mem(b, tmp, 3);
    }
    if (cp <= 0x10FFFFu) {
        tmp[0] = (char)(0xF0u | (cp >> 18));
        tmp[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        tmp[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        tmp[3] = (char)(0x80u | (cp & 0x3Fu));
        return cb_append_mem(b, tmp, 4);
    }
    return false;
}

static bool js_parse_string(JsonCursor *c, CloudBuf *out) {
    js_skip_ws(c);
    if (c->p >= c->end || *c->p != '"') return false;
    c->p++;
    while (c->p < c->end) {
        unsigned char ch = (unsigned char)*c->p++;
        if (ch == '"') return true;
        if (ch < 0x20) return false; /* Unescaped control char invalid in JSON */
        if (ch != '\\') {
            if (out && !cb_append_ch(out, (char)ch)) return false;
            continue;
        }
        if (c->p >= c->end) return false;
        char esc = *c->p++;
        switch (esc) {
            case '"':  if (out && !cb_append_ch(out, '"')) return false; break;
            case '\\': if (out && !cb_append_ch(out, '\\')) return false; break;
            case '/':  if (out && !cb_append_ch(out, '/')) return false; break;
            case 'b':  if (out && !cb_append_ch(out, '\b')) return false; break;
            case 'f':  if (out && !cb_append_ch(out, '\f')) return false; break;
            case 'n':  if (out && !cb_append_ch(out, '\n')) return false; break;
            case 'r':  if (out && !cb_append_ch(out, '\r')) return false; break;
            case 't':  if (out && !cb_append_ch(out, '\t')) return false; break;
            case 'u': {
                if (c->end - c->p < 4) return false;
                uint32_t cp = 0;
                if (!js_hex4(c->p, &cp)) return false;
                c->p += 4;
                if (cp >= 0xD800u && cp <= 0xDBFFu) {
                    if (c->end - c->p < 6 || c->p[0] != '\\' || c->p[1] != 'u') return false;
                    uint32_t low = 0;
                    if (!js_hex4(c->p + 2, &low) || low < 0xDC00u || low > 0xDFFFu) return false;
                    c->p += 6;
                    cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                    return false;
                }
                if (out && !js_append_utf8(out, cp)) return false;
                break;
            }
            default:
                return false;
        }
    }
    return false; /* Unterminated string */
}

static bool js_parse_number_raw(JsonCursor *c, int64_t *out_int, bool *out_is_int) {
    js_skip_ws(c);
    const char *start = c->p;
    bool neg = false;
    bool is_int = true;
    if (c->p < c->end && *c->p == '-') {
        neg = true;
        c->p++;
    }
    if (c->p >= c->end) return false;
    if (*c->p == '0') {
        c->p++;
        if (c->p < c->end && isdigit((unsigned char)*c->p)) return false;
    } else if (isdigit((unsigned char)*c->p)) {
        while (c->p < c->end && isdigit((unsigned char)*c->p)) c->p++;
    } else {
        return false;
    }
    if (c->p < c->end && *c->p == '.') {
        is_int = false;
        c->p++;
        if (c->p >= c->end || !isdigit((unsigned char)*c->p)) return false;
        while (c->p < c->end && isdigit((unsigned char)*c->p)) c->p++;
    }
    if (c->p < c->end && (*c->p == 'e' || *c->p == 'E')) {
        is_int = false;
        c->p++;
        if (c->p < c->end && (*c->p == '+' || *c->p == '-')) c->p++;
        if (c->p >= c->end || !isdigit((unsigned char)*c->p)) return false;
        while (c->p < c->end && isdigit((unsigned char)*c->p)) c->p++;
    }
    if (out_is_int) *out_is_int = is_int;
    if (out_int) {
        size_t nlen = (size_t)(c->p - start);
        if (nlen == 0 || nlen >= 32) return false;
        char tmp[32];
        memcpy(tmp, start, nlen);
        tmp[nlen] = '\0';
        char *ep = NULL;
        errno = 0;
        long long v = strtoll(tmp, &ep, 10);
        if (errno != 0 || (!is_int && !neg && v < 0)) return false;
        *out_int = (int64_t)v;
    }
    return true;
}

static bool js_skip_value(JsonCursor *c) {
    js_skip_ws(c);
    if (c->p >= c->end || c->depth > 16) return false;
    char ch = *c->p;
    if (ch == '"') {
        return js_parse_string(c, NULL);
    }
    if (ch == '{') {
        c->p++;
        c->depth++;
        js_skip_ws(c);
        if (c->p < c->end && *c->p == '}') {
            c->p++;
            c->depth--;
            return true;
        }
        for (;;) {
            if (!js_parse_string(c, NULL)) return false;
            js_skip_ws(c);
            if (c->p >= c->end || *c->p != ':') return false;
            c->p++;
            if (!js_skip_value(c)) return false;
            js_skip_ws(c);
            if (c->p >= c->end) return false;
            if (*c->p == '}') {
                c->p++;
                c->depth--;
                return true;
            }
            if (*c->p != ',') return false;
            c->p++;
        }
    }
    if (ch == '[') {
        c->p++;
        c->depth++;
        js_skip_ws(c);
        if (c->p < c->end && *c->p == ']') {
            c->p++;
            c->depth--;
            return true;
        }
        for (;;) {
            if (!js_skip_value(c)) return false;
            js_skip_ws(c);
            if (c->p >= c->end) return false;
            if (*c->p == ']') {
                c->p++;
                c->depth--;
                return true;
            }
            if (*c->p != ',') return false;
            c->p++;
        }
    }
    if (ch == 't' && c->end - c->p >= 4 && memcmp(c->p, "true", 4) == 0) {
        c->p += 4;
        return true;
    }
    if (ch == 'f' && c->end - c->p >= 5 && memcmp(c->p, "false", 5) == 0) {
        c->p += 5;
        return true;
    }
    if (ch == 'n' && c->end - c->p >= 4 && memcmp(c->p, "null", 4) == 0) {
        c->p += 4;
        return true;
    }
    if (ch == '-' || isdigit((unsigned char)ch)) {
        return js_parse_number_raw(c, NULL, NULL);
    }
    return false;
}

typedef struct {
    bool   present;
    char  *data;
    size_t len;
} ParsedArchive;

static void free_parsed_archives(ParsedArchive arr[MC_CLOUD_ARCHIVE_COUNT]) {
    for (int i = 0; i < MC_CLOUD_ARCHIVE_COUNT; i++) {
        free(arr[i].data);
        arr[i].data = NULL;
        arr[i].len = 0;
        arr[i].present = false;
    }
}

bool mc_cloud_restore_from_json(const char *data_dir,
                                const char *json,
                                size_t json_len,
                                int *out_file_count) {
    if (out_file_count) *out_file_count = 0;
    if (!data_dir || !data_dir[0] || !json || json_len == 0 || json_len > MC_CLOUD_MAX_JSON_BYTES) {
        return false;
    }

    ParsedArchive parsed[MC_CLOUD_ARCHIVE_COUNT];
    memset(parsed, 0, sizeof(parsed));

    JsonCursor cur = { json, json + json_len, 0 };
    js_skip_ws(&cur);
    if (cur.p >= cur.end || *cur.p != '{') return false;
    cur.p++;

    bool has_version = false;
    int64_t version = 0;
    bool has_files = false;
    bool ok = true;

    js_skip_ws(&cur);
    if (cur.p < cur.end && *cur.p == '}') {
        cur.p++;
    } else {
        for (;;) {
            CloudBuf key;
            if (!cb_init(&key, 64, 256)) { ok = false; break; }
            if (!js_parse_string(&cur, &key)) { cb_free(&key); ok = false; break; }
            js_skip_ws(&cur);
            if (cur.p >= cur.end || *cur.p != ':') { cb_free(&key); ok = false; break; }
            cur.p++;

            if (strcmp(key.data, "version") == 0) {
                bool is_int = false;
                if (!js_parse_number_raw(&cur, &version, &is_int) || !is_int ||
                    version < 1 || version > 100) {
                    cb_free(&key);
                    ok = false;
                    break;
                }
                has_version = true;
            } else if (strcmp(key.data, "updated_at") == 0) {
                int64_t ts = 0;
                if (!js_parse_number_raw(&cur, &ts, NULL) || ts < 0) {
                    cb_free(&key);
                    ok = false;
                    break;
                }
            } else if (strcmp(key.data, "files") == 0) {
                has_files = true;
                js_skip_ws(&cur);
                if (cur.p >= cur.end || *cur.p != '{') { cb_free(&key); ok = false; break; }
                cur.p++;
                js_skip_ws(&cur);
                if (cur.p < cur.end && *cur.p == '}') {
                    cur.p++;
                } else {
                    for (;;) {
                        CloudBuf fname;
                        if (!cb_init(&fname, 64, 128)) { ok = false; break; }
                        if (!js_parse_string(&cur, &fname)) { cb_free(&fname); ok = false; break; }
                        js_skip_ws(&cur);
                        if (cur.p >= cur.end || *cur.p != ':') { cb_free(&fname); ok = false; break; }
                        cur.p++;

                        if (!is_safe_filename(fname.data)) {
                            cb_free(&fname);
                            ok = false;
                            break;
                        }
                        CloudBuf fval;
                        if (!cb_init(&fval, 512, MC_CLOUD_MAX_JSON_BYTES)) {
                            cb_free(&fname);
                            ok = false;
                            break;
                        }
                        if (!js_parse_string(&cur, &fval)) {
                            cb_free(&fval);
                            cb_free(&fname);
                            ok = false;
                            break;
                        }
                        int idx = archive_file_index(fname.data);
                        if (idx >= 0) {
                            free(parsed[idx].data);
                            parsed[idx].data = fval.data;
                            parsed[idx].len = fval.len;
                            parsed[idx].present = true;
                        } else {
                            cb_free(&fval);
                        }
                        cb_free(&fname);

                        js_skip_ws(&cur);
                        if (cur.p >= cur.end) { ok = false; break; }
                        if (*cur.p == '}') { cur.p++; break; }
                        if (*cur.p != ',') { ok = false; break; }
                        cur.p++;
                    }
                }
                if (!ok) { cb_free(&key); break; }
            } else {
                if (!js_skip_value(&cur)) { cb_free(&key); ok = false; break; }
            }
            cb_free(&key);

            js_skip_ws(&cur);
            if (cur.p >= cur.end) { ok = false; break; }
            if (*cur.p == '}') { cur.p++; break; }
            if (*cur.p != ',') { ok = false; break; }
            cur.p++;
        }
    }

    js_skip_ws(&cur);
    if (!ok || cur.p != cur.end || !has_version || !has_files) {
        free_parsed_archives(parsed);
        return false;
    }

    int present_cnt = 0;
    for (int i = 0; i < MC_CLOUD_ARCHIVE_COUNT; i++) {
        if (parsed[i].present) present_cnt++;
    }
    if (present_cnt == 0) {
        free_parsed_archives(parsed);
        return false;
    }

    if (!ensure_dir_recursive(data_dir)) {
        free_parsed_archives(parsed);
        return false;
    }

    /* Phase 1: create .bak backups of all existing local files before overwriting anything */
    for (int i = 0; i < MC_CLOUD_ARCHIVE_COUNT; i++) {
        if (!parsed[i].present) continue;
        char dst[320];
        int pn = snprintf(dst, sizeof(dst), "%s/%s", data_dir, CLOUD_ARCHIVE_FILES[i]);
        if (pn <= 0 || (size_t)pn >= sizeof(dst) || !backup_existing_file(dst)) {
            free_parsed_archives(parsed);
            return false;
        }
    }

    /* Phase 2: atomically write each restored file via .tmp + fsync + rename */
    for (int i = 0; i < MC_CLOUD_ARCHIVE_COUNT; i++) {
        if (!parsed[i].present) continue;
        char dst[320];
        snprintf(dst, sizeof(dst), "%s/%s", data_dir, CLOUD_ARCHIVE_FILES[i]);
        if (!atomic_write_file(dst, parsed[i].data, parsed[i].len)) {
            free_parsed_archives(parsed);
            return false;
        }
    }

    free_parsed_archives(parsed);
    if (out_file_count) *out_file_count = present_cnt;
    return true;
}

/* =========================================================================
 * 5. In-Process HTTP/HTTPS Transport (Static OpenSSL on E1, 8s Timeout)
 * ========================================================================= */
static bool parse_url(const char *url,
                      bool *out_tls,
                      char *host, size_t host_sz,
                      char *port, size_t port_sz,
                      char *path, size_t path_sz) {
    if (!url) return false;
    const char *p = NULL;
    if (strncmp(url, "https://", 8) == 0) {
        *out_tls = true;
        p = url + 8;
        snprintf(port, port_sz, "443");
    } else if (strncmp(url, "http://", 7) == 0) {
        *out_tls = false;
        p = url + 7;
        snprintf(port, port_sz, "80");
    } else {
        return false;
    }
    const char *slash = strchr(p, '/');
    const char *host_end = slash ? slash : (p + strlen(p));
    const char *colon = NULL;
    for (const char *q = p; q < host_end; q++) {
        if (*q == ':') { colon = q; break; }
    }
    size_t hlen = colon ? (size_t)(colon - p) : (size_t)(host_end - p);
    if (hlen == 0 || hlen >= host_sz) return false;
    memcpy(host, p, hlen);
    host[hlen] = '\0';

    if (colon) {
        size_t plen = (size_t)(host_end - (colon + 1));
        if (plen == 0 || plen >= port_sz) return false;
        memcpy(port, colon + 1, plen);
        port[plen] = '\0';
    }
    if (slash) {
        snprintf(path, path_sz, "%s", slash);
    } else {
        snprintf(path, path_sz, "/");
    }
    return true;
}

static int connect_with_timeout(const char *host, const char *port, int timeout_sec) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) return -1;

    int fd = -1;
    for (struct addrinfo *it = res; it; it = it->ai_next) {
        fd = socket(it->ai_family, it->ai_socktype, it->ai_protocol);
        if (fd < 0) continue;

        int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        int rc = connect(fd, it->ai_addr, it->ai_addrlen);
        if (rc < 0 && errno == EINPROGRESS) {
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            int pr = poll(&pfd, 1, timeout_sec * 1000);
            if (pr == 1) {
                int so_err = 0;
                socklen_t slen = sizeof(so_err);
                if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &slen) == 0 && so_err == 0) {
                    rc = 0;
                }
            }
        }
        if (rc == 0) {
            if (flags >= 0) (void)fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
            struct timeval tv;
            tv.tv_sec = timeout_sec;
            tv.tv_usec = 0;
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static bool header_has_chunked(const char *hdrs) {
    const char *p = hdrs;
    while (*p) {
        if (tolower((unsigned char)p[0]) == 'c' &&
            tolower((unsigned char)p[1]) == 'h' &&
            tolower((unsigned char)p[2]) == 'u' &&
            tolower((unsigned char)p[3]) == 'n' &&
            tolower((unsigned char)p[4]) == 'k' &&
            tolower((unsigned char)p[5]) == 'e' &&
            tolower((unsigned char)p[6]) == 'd') {
            return true;
        }
        p++;
    }
    return false;
}

static size_t decode_chunked_inplace(char *body, size_t len) {
    char *out = body;
    const char *p = body;
    const char *end = body + len;
    while (p < end) {
        char *crlf = strstr((char *)p, "\r\n");
        if (!crlf || crlf >= end) break;
        size_t csz = (size_t)strtoul(p, NULL, 16);
        p = crlf + 2;
        if (csz == 0) break;
        if (p + csz > end) csz = (size_t)(end - p);
        memmove(out, p, csz);
        out += csz;
        p += csz;
        if (p + 2 <= end && p[0] == '\r' && p[1] == '\n') p += 2;
    }
    *out = '\0';
    return (size_t)(out - body);
}

static int cloud_default_transport(const char *method,
                                   const char *url,
                                   const char *token,
                                   const char *ca_file,
                                   const char *req_body,
                                   size_t req_len,
                                   int *out_http_status,
                                   char **out_resp_body,
                                   size_t *out_resp_len,
                                   void *user) {
    (void)user;
    if (out_http_status) *out_http_status = 0;
    if (out_resp_body) *out_resp_body = NULL;
    if (out_resp_len) *out_resp_len = 0;

    bool use_tls = false;
    char host[128], port[16], path[320];
    if (!parse_url(url, &use_tls, host, sizeof(host), port, sizeof(port), path, sizeof(path))) {
        return -1;
    }
#if !MC_CLOUD_HAVE_OPENSSL
    (void)ca_file;
    if (use_tls) return -1;
#endif

    int fd = connect_with_timeout(host, port, MC_CLOUD_TIMEOUT_SEC);
    if (fd < 0) return -1;

#if MC_CLOUD_HAVE_OPENSSL
    SSL_CTX *ctx = NULL;
    SSL *ssl = NULL;
    if (use_tls) {
        ctx = SSL_CTX_new(TLS_client_method());
        if (!ctx) { close(fd); return -1; }
        if (ca_file && ca_file[0] && access(ca_file, R_OK) == 0) {
            if (SSL_CTX_load_verify_locations(ctx, ca_file, NULL) != 1) {
                SSL_CTX_free(ctx);
                close(fd);
                return -1;
            }
        } else {
            SSL_CTX_set_default_verify_paths(ctx);
        }
        SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, NULL);
        ssl = SSL_new(ctx);
        if (!ssl) { SSL_CTX_free(ctx); close(fd); return -1; }
        SSL_set_tlsext_host_name(ssl, host);
        X509_VERIFY_PARAM *param = SSL_get0_param(ssl);
        if (param) {
            X509_VERIFY_PARAM_set_hostflags(param, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
            X509_VERIFY_PARAM_set1_host(param, host, 0);
        }
        SSL_set_fd(ssl, fd);
        if (SSL_connect(ssl) != 1) {
            SSL_free(ssl);
            SSL_CTX_free(ctx);
            close(fd);
            return -1;
        }
    }
#endif

    char hdr[1536];
    int hlen = 0;
    if (req_body && req_len > 0) {
        hlen = snprintf(hdr, sizeof(hdr),
                        "%s %s HTTP/1.1\r\n"
                        "Host: %s\r\n"
                        "User-Agent: E1Pocket-Sync/1.0\r\n"
                        "Authorization: Bearer %s\r\n"
                        "Content-Type: application/json; charset=utf-8\r\n"
                        "Content-Length: %zu\r\n"
                        "Accept-Encoding: identity\r\n"
                        "Connection: close\r\n\r\n",
                        method, path, host, token ? token : "", req_len);
    } else {
        hlen = snprintf(hdr, sizeof(hdr),
                        "%s %s HTTP/1.1\r\n"
                        "Host: %s\r\n"
                        "User-Agent: E1Pocket-Sync/1.0\r\n"
                        "Authorization: Bearer %s\r\n"
                        "Accept-Encoding: identity\r\n"
                        "Connection: close\r\n\r\n",
                        method, path, host, token ? token : "");
    }
    if (hlen <= 0 || (size_t)hlen >= sizeof(hdr)) {
#if MC_CLOUD_HAVE_OPENSSL
        if (ssl) SSL_free(ssl);
        if (ctx) SSL_CTX_free(ctx);
#endif
        close(fd);
        return -1;
    }

    bool write_ok = true;
    for (int pass = 0; pass < 2 && write_ok; pass++) {
        const char *src = (pass == 0) ? hdr : req_body;
        size_t slen = (pass == 0) ? (size_t)hlen : req_len;
        if (!src || slen == 0) continue;
        size_t off = 0;
        while (off < slen) {
            ssize_t n = 0;
#if MC_CLOUD_HAVE_OPENSSL
            if (use_tls) {
                size_t chunk = slen - off;
                if (chunk > 16384) chunk = 16384;
                n = SSL_write(ssl, src + off, (int)chunk);
            } else
#endif
            {
                n = send(fd, src + off, slen - off, 0);
            }
            if (n <= 0) {
                write_ok = false;
                break;
            }
            off += (size_t)n;
        }
    }

    CloudBuf resp;
    memset(&resp, 0, sizeof(resp));
    bool read_ok = write_ok && cb_init(&resp, 4096, MC_CLOUD_MAX_JSON_BYTES + 16384);
    if (read_ok) {
        char chunk[4096];
        for (;;) {
            ssize_t n = 0;
#if MC_CLOUD_HAVE_OPENSSL
            if (use_tls) {
                n = SSL_read(ssl, chunk, (int)sizeof(chunk));
            } else
#endif
            {
                n = recv(fd, chunk, sizeof(chunk), 0);
            }
            if (n <= 0) break;
            if (!cb_append_mem(&resp, chunk, (size_t)n)) {
                read_ok = false;
                break;
            }
        }
    }

#if MC_CLOUD_HAVE_OPENSSL
    if (ssl) {
        SSL_shutdown(ssl);
        SSL_free(ssl);
    }
    if (ctx) SSL_CTX_free(ctx);
#endif
    close(fd);

    if (!read_ok || resp.len == 0) {
        if (write_ok) cb_free(&resp);
        return -1;
    }

    char *hdr_end = strstr(resp.data, "\r\n\r\n");
    if (!hdr_end) {
        cb_free(&resp);
        return -1;
    }
    *hdr_end = '\0';

    int http_code = 0;
    const char *sp = strchr(resp.data, ' ');
    if (sp) http_code = atoi(sp + 1);
    if (http_code < 100 || http_code > 599) {
        cb_free(&resp);
        return -1;
    }

    bool chunked = header_has_chunked(resp.data);
    char *body_start = hdr_end + 4;
    size_t body_len = resp.len - (size_t)(body_start - resp.data);
    memmove(resp.data, body_start, body_len + 1);
    if (chunked) {
        body_len = decode_chunked_inplace(resp.data, body_len);
    }

    if (out_http_status) *out_http_status = http_code;
    if (out_resp_body) {
        *out_resp_body = resp.data;
        if (out_resp_len) *out_resp_len = body_len;
    } else {
        cb_free(&resp);
    }
    return 0;
}

/* =========================================================================
 * 6. Configuration Loading & Lifecycle
 * ========================================================================= */
static bool cloud_load_conf(McCloudSync *st, const char *conf_path) {
    st->url[0] = '\0';
    st->device[0] = '\0';
    st->token[0] = '\0';
    snprintf(st->ca_file, sizeof(st->ca_file), "/etc/sogou/roots.pem");
    st->configured = false;

    if (!conf_path || !conf_path[0]) return false;
    FILE *f = fopen(conf_path, "r");
    if (!f) return false;

    char line[512];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (len == 0 || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = line;
        char *v = eq + 1;
        while (*k == ' ' || *k == '\t') k++;
        size_t kl = strlen(k);
        while (kl > 0 && (k[kl - 1] == ' ' || k[kl - 1] == '\t')) k[--kl] = '\0';
        while (*v == ' ' || *v == '\t' || *v == '"' || *v == '\'') v++;
        size_t vl = strlen(v);
        while (vl > 0 && (v[vl - 1] == ' ' || v[vl - 1] == '\t' || v[vl - 1] == '"' || v[vl - 1] == '\'')) {
            v[--vl] = '\0';
        }
        if (strcmp(k, "url") == 0) snprintf(st->url, sizeof(st->url), "%s", v);
        else if (strcmp(k, "device") == 0) snprintf(st->device, sizeof(st->device), "%s", v);
        else if (strcmp(k, "token") == 0) snprintf(st->token, sizeof(st->token), "%s", v);
        else if (strcmp(k, "ca_file") == 0) snprintf(st->ca_file, sizeof(st->ca_file), "%s", v);
    }
    fclose(f);

    st->configured = (st->url[0] != '\0' &&
                      strlen(st->device) >= 4 &&
                      strlen(st->token) >= 16);
    return st->configured;
}

bool mc_cloud_init(McCloudSync *st, const char *conf_path, const char *data_dir) {
    if (!st) return false;
    memset(st, 0, sizeof(*st));
    if (pthread_mutex_init(&st->mu, NULL) == 0) {
        st->mu_inited = true;
    }
    if (conf_path && conf_path[0]) {
        snprintf(st->conf_path, sizeof(st->conf_path), "%s", conf_path);
    }
    if (data_dir && data_dir[0]) {
        snprintf(st->data_dir, sizeof(st->data_dir), "%s", data_dir);
    }
    bool ok = cloud_load_conf(st, conf_path);
    st->status.configured = ok;
    st->status.state = ok ? MC_CLOUD_IDLE : MC_CLOUD_UNCONFIGURED;
    snprintf(st->status.last_backup_text, sizeof(st->status.last_backup_text), "尚未备份");
    snprintf(st->status.status_msg, sizeof(st->status.status_msg),
             ok ? "尚未备份" : "未配置云备份");
    return ok;
}

void mc_cloud_wait_idle(McCloudSync *st) {
    if (!st || !st->mu_inited) return;
    pthread_mutex_lock(&st->mu);
    if (st->worker_spawned) {
        pthread_t th = st->worker_th;
        st->worker_spawned = false;
        st->worker_done = false;
        pthread_mutex_unlock(&st->mu);
        pthread_join(th, NULL);
        return;
    }
    pthread_mutex_unlock(&st->mu);
}

void mc_cloud_shutdown(McCloudSync *st) {
    if (!st) return;
    mc_cloud_wait_idle(st);
    volatile char *p = st->token;
    for (size_t i = 0; i < sizeof(st->token); i++) p[i] = 0;
    if (st->mu_inited) {
        pthread_mutex_destroy(&st->mu);
        st->mu_inited = false;
    }
}

void mc_cloud_set_transport(McCloudSync *st, McCloudTransportFn fn, void *user) {
    if (!st || !st->mu_inited) return;
    pthread_mutex_lock(&st->mu);
    st->transport_fn = fn;
    st->transport_user = user;
    pthread_mutex_unlock(&st->mu);
}

void mc_cloud_set_time_fn(McCloudSync *st, McCloudTimeFn fn, void *user) {
    if (!st || !st->mu_inited) return;
    pthread_mutex_lock(&st->mu);
    st->time_fn = fn;
    st->time_user = user;
    pthread_mutex_unlock(&st->mu);
}

/* =========================================================================
 * 7. Background Worker (Silent PUT Backup & Atomic GET Restore)
 * ========================================================================= */
typedef struct {
    McCloudSync       *st;
    bool               is_restore;
    bool               force;
    int64_t            req_epoch;
    char               req_url[352];
    char               device[64];
    char               token[256];
    char               ca_file[256];
    char               data_dir[256];
    McCloudTransportFn transport_fn;
    void              *transport_user;
} CloudWorkerJob;

static void build_snapshot_url(const char *base_url, const char *device, char *out, size_t out_sz) {
    if (strstr(base_url, "device=") != NULL) {
        snprintf(out, out_sz, "%s", base_url);
    } else if (strchr(base_url, '?') != NULL) {
        snprintf(out, out_sz, "%s&device=%s", base_url, device);
    } else {
        snprintf(out, out_sz, "%s?device=%s", base_url, device);
    }
}

static void *cloud_worker_fn(void *arg) {
    CloudWorkerJob *job = (CloudWorkerJob *)arg;
    McCloudSync *st = job->st;
    McCloudTransportFn xport = job->transport_fn ? job->transport_fn : cloud_default_transport;

    if (!job->is_restore) {
        char *payload = NULL;
        size_t payload_len = 0;
        int file_cnt = 0;
        bool packed = mc_cloud_pack_dir_json(job->data_dir, job->device, job->req_epoch,
                                             &payload, &payload_len, &file_cnt);
        int http_code = 0;
        char *resp_body = NULL;
        size_t resp_len = 0;
        int xrc = -1;
        if (packed && file_cnt > 0) {
            xrc = xport("PUT", job->req_url, job->token, job->ca_file,
                        payload, payload_len, &http_code, &resp_body, &resp_len,
                        job->transport_user);
        }
        free(payload);
        free(resp_body);

        pthread_mutex_lock(&st->mu);
        st->worker_busy = false;
        st->worker_done = true;
        st->status.busy = false;
        st->status.last_http_status = http_code;
        if (!packed) {
            st->status.state = MC_CLOUD_ERROR;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "存档打包失败");
        } else if (file_cnt == 0) {
            /* Guard against overwriting cloud latest.json from an empty/fresh device */
            st->status.state = MC_CLOUD_IDLE;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "暂无本地存档");
        } else if (xrc == 0 && http_code >= 200 && http_code < 300) {
            st->status.state = MC_CLOUD_BACKUP_OK;
            st->status.last_backup_epoch = job->req_epoch;
            st->status.last_file_count = file_cnt;
            st->status.backup_seq++;
            format_epoch_short(job->req_epoch, st->status.last_backup_text,
                               sizeof(st->status.last_backup_text));
            snprintf(st->status.status_msg, sizeof(st->status.status_msg),
                     "上次备份 %s", st->status.last_backup_text);
        } else if (xrc != 0) {
            /* Keep prior last_backup_text intact while clearly flagging offline */
            st->status.state = MC_CLOUD_OFFLINE;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "未联网");
        } else if (http_code == 401 || http_code == 403) {
            st->status.state = MC_CLOUD_ERROR;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "云端密钥无效");
        } else {
            st->status.state = MC_CLOUD_ERROR;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "备份失败(%d)", http_code);
        }
        pthread_mutex_unlock(&st->mu);
    } else {
        int http_code = 0;
        char *resp_body = NULL;
        size_t resp_len = 0;
        int xrc = xport("GET", job->req_url, job->token, job->ca_file,
                        NULL, 0, &http_code, &resp_body, &resp_len,
                        job->transport_user);

        int restored_files = 0;
        bool restored = false;
        if (xrc == 0 && http_code == 200 && resp_body && resp_len > 0) {
            restored = mc_cloud_restore_from_json(job->data_dir, resp_body, resp_len, &restored_files);
        }
        free(resp_body);

        pthread_mutex_lock(&st->mu);
        st->worker_busy = false;
        st->worker_done = true;
        st->status.busy = false;
        st->status.last_http_status = http_code;
        if (restored) {
            st->status.state = MC_CLOUD_RESTORE_OK;
            st->status.last_restore_epoch = job->req_epoch;
            st->status.last_file_count = restored_files;
            st->status.restored_seq++;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "恢复成功");
        } else if (xrc != 0) {
            st->status.state = MC_CLOUD_OFFLINE;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "未联网");
        } else if (http_code == 404) {
            st->status.state = MC_CLOUD_ERROR;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "云端暂无备份");
        } else if (http_code == 401 || http_code == 403) {
            st->status.state = MC_CLOUD_ERROR;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "云端密钥无效");
        } else if (http_code == 200) {
            st->status.state = MC_CLOUD_ERROR;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "云端存档损坏");
        } else {
            st->status.state = MC_CLOUD_ERROR;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "恢复失败(%d)", http_code);
        }
        pthread_mutex_unlock(&st->mu);
    }

    volatile char *tp = job->token;
    for (size_t i = 0; i < sizeof(job->token); i++) tp[i] = 0;
    free(job);
    return NULL;
}

static bool launch_worker(McCloudSync *st, bool is_restore, bool force) {
    if (!st || !st->mu_inited) return false;

    pthread_mutex_lock(&st->mu);
    /* Reap previously finished worker thread without blocking UI */
    if (st->worker_spawned && st->worker_done) {
        pthread_t finished = st->worker_th;
        st->worker_spawned = false;
        st->worker_done = false;
        pthread_mutex_unlock(&st->mu);
        pthread_join(finished, NULL);
        pthread_mutex_lock(&st->mu);
    }

    if (st->worker_busy) {
        pthread_mutex_unlock(&st->mu);
        return false;
    }

    if (!st->configured) {
        st->status.state = MC_CLOUD_UNCONFIGURED;
        snprintf(st->status.status_msg, sizeof(st->status.status_msg), "未配置云备份");
        pthread_mutex_unlock(&st->mu);
        return false;
    }

    int64_t now = cloud_now_epoch(st);
    if (now <= MC_CLOUD_MIN_VALID_EPOCH) {
        /* Clock not yet NTP-synced (e.g. 2019 boot): silently skip network call! */
        if (is_restore || force || st->status.last_backup_epoch == 0) {
            st->status.state = MC_CLOUD_OFFLINE;
            snprintf(st->status.status_msg, sizeof(st->status.status_msg), "未联网");
        }
        pthread_mutex_unlock(&st->mu);
        return false;
    }

    if (!is_restore && !force && st->last_attempt_epoch > 0) {
        if (now >= st->last_attempt_epoch &&
            (now - st->last_attempt_epoch) < MC_CLOUD_THROTTLE_SEC) {
            pthread_mutex_unlock(&st->mu);
            return false;
        }
    }

    CloudWorkerJob *job = (CloudWorkerJob *)calloc(1, sizeof(CloudWorkerJob));
    if (!job) {
        pthread_mutex_unlock(&st->mu);
        return false;
    }
    job->st = st;
    job->is_restore = is_restore;
    job->force = force;
    job->req_epoch = now;
    build_snapshot_url(st->url, st->device, job->req_url, sizeof(job->req_url));
    snprintf(job->device, sizeof(job->device), "%s", st->device);
    snprintf(job->token, sizeof(job->token), "%s", st->token);
    snprintf(job->ca_file, sizeof(job->ca_file), "%s", st->ca_file);
    snprintf(job->data_dir, sizeof(job->data_dir), "%s", st->data_dir);
    job->transport_fn = st->transport_fn;
    job->transport_user = st->transport_user;

    if (!is_restore) {
        st->last_attempt_epoch = now;
    }
    st->worker_busy = true;
    st->worker_done = false;
    st->status.busy = true;
    st->status.state = is_restore ? MC_CLOUD_RESTORING : MC_CLOUD_BACKING_UP;
    snprintf(st->status.status_msg, sizeof(st->status.status_msg),
             is_restore ? "正在恢复..." : "正在备份...");

    if (pthread_create(&st->worker_th, NULL, cloud_worker_fn, job) != 0) {
        volatile char *tp = job->token;
        for (size_t i = 0; i < sizeof(job->token); i++) tp[i] = 0;
        free(job);
        st->worker_busy = false;
        st->status.busy = false;
        st->status.state = MC_CLOUD_ERROR;
        snprintf(st->status.status_msg, sizeof(st->status.status_msg), "线程启动失败");
        pthread_mutex_unlock(&st->mu);
        return false;
    }

    st->worker_spawned = true;
    pthread_mutex_unlock(&st->mu);
    return true;
}

bool mc_cloud_request_backup(McCloudSync *st, bool force) {
    return launch_worker(st, false, force);
}

bool mc_cloud_request_restore(McCloudSync *st) {
    return launch_worker(st, true, true);
}

void mc_cloud_get_status(const McCloudSync *st, McCloudStatus *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!st || !st->mu_inited) {
        out->state = MC_CLOUD_UNCONFIGURED;
        snprintf(out->status_msg, sizeof(out->status_msg), "未配置云备份");
        snprintf(out->last_backup_text, sizeof(out->last_backup_text), "尚未备份");
        return;
    }
    pthread_mutex_t *mu = (pthread_mutex_t *)&st->mu;
    pthread_mutex_lock(mu);
    *out = st->status;
    pthread_mutex_unlock(mu);
}
