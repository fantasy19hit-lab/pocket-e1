#define _POSIX_C_SOURCE 200809L
#include "../src/mc_cloud.h"

#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_pass = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        exit(1); \
    } \
} while (0)

static void write_file_str(const char *path, const char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    CHECK(f != NULL);
    if (len > 0) CHECK(fwrite(data, 1, len, f) == len);
    CHECK(fclose(f) == 0);
}

static char *read_file_str(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    CHECK(fseek(f, 0, SEEK_END) == 0);
    long sz = ftell(f);
    CHECK(sz >= 0);
    CHECK(fseek(f, 0, SEEK_SET) == 0);
    char *buf = (char *)malloc((size_t)sz + 1);
    CHECK(buf != NULL);
    if (sz > 0) CHECK(fread(buf, 1, (size_t)sz, f) == (size_t)sz);
    buf[sz] = '\0';
    fclose(f);
    if (out_len) *out_len = (size_t)sz;
    return buf;
}

static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

static void make_temp_dir(char *tmpl, size_t sz) {
    static int seq = 0;
    for (int tries = 0; tries < 64; tries++) {
        snprintf(tmpl, sz, "/tmp/test_mc_cloud_%ld_%d", (long)getpid(), seq++);
        if (mkdir(tmpl, 0700) == 0) return;
        if (errno != EEXIST) break;
    }
    CHECK(0 && "failed to create temp dir");
}

static void rm_tree_shallow(const char *dir) {
    static const char *const NAMES[] = {
        "stats.conf", "stats.conf.bak", "stats.conf.tmp",
        "collection.tsv", "collection.tsv.bak", "collection.tsv.tmp",
        "story_history.tsv", "story_history.tsv.bak", "story_history.tsv.tmp",
        "pet.conf", "pet.conf.bak", "pet.conf.tmp",
        "island.conf", "island.conf.bak", "island.conf.tmp",
        "sync.conf",
    };
    for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
        char p[320];
        snprintf(p, sizeof(p), "%s/%s", dir, NAMES[i]);
        unlink(p);
    }
    rmdir(dir);
}

/* =========================================================================
 * Mock Clock & Mock Transport
 * ========================================================================= */
typedef struct {
    int64_t now;
} FakeClock;

static int64_t fake_clock_fn(void *user) {
    return ((FakeClock *)user)->now;
}

typedef struct {
    int    put_calls;
    int    get_calls;
    int    next_rc;         /* 0 = HTTP response, -1 = offline */
    int    next_status;     /* HTTP status code */
    char   last_method[16];
    char   last_url[352];
    char   last_token[128];
    char   last_ca[128];
    char  *stored_json;
    size_t stored_len;
    char  *custom_get_body;
} MockCloud;

static int mock_transport(const char *method,
                          const char *url,
                          const char *token,
                          const char *ca_file,
                          const char *req_body,
                          size_t req_len,
                          int *out_http_status,
                          char **out_resp_body,
                          size_t *out_resp_len,
                          void *user) {
    MockCloud *m = (MockCloud *)user;
    snprintf(m->last_method, sizeof(m->last_method), "%s", method ? method : "");
    snprintf(m->last_url, sizeof(m->last_url), "%s", url ? url : "");
    snprintf(m->last_token, sizeof(m->last_token), "%s", token ? token : "");
    snprintf(m->last_ca, sizeof(m->last_ca), "%s", ca_file ? ca_file : "");

    if (strcmp(method, "PUT") == 0) m->put_calls++;
    else if (strcmp(method, "GET") == 0) m->get_calls++;

    if (m->next_rc != 0) {
        return -1;
    }

    *out_http_status = m->next_status;
    if (strcmp(method, "PUT") == 0 && m->next_status == 200) {
        free(m->stored_json);
        m->stored_json = (char *)malloc(req_len + 1);
        CHECK(m->stored_json != NULL);
        memcpy(m->stored_json, req_body, req_len);
        m->stored_json[req_len] = '\0';
        m->stored_len = req_len;

        const char *ok_resp = "{\"ok\":true,\"saved_at\":1765000100,\"bytes\":123}";
        *out_resp_len = strlen(ok_resp);
        *out_resp_body = (char *)malloc(*out_resp_len + 1);
        CHECK(*out_resp_body != NULL);
        memcpy(*out_resp_body, ok_resp, *out_resp_len + 1);
    } else if (strcmp(method, "GET") == 0 && m->next_status == 200) {
        const char *src = m->custom_get_body ? m->custom_get_body : m->stored_json;
        size_t slen = m->custom_get_body ? strlen(m->custom_get_body) : m->stored_len;
        *out_resp_body = (char *)malloc(slen + 1);
        CHECK(*out_resp_body != NULL);
        memcpy(*out_resp_body, src, slen);
        (*out_resp_body)[slen] = '\0';
        *out_resp_len = slen;
    } else {
        const char *err = "{\"ok\":false}";
        *out_resp_len = strlen(err);
        *out_resp_body = (char *)malloc(*out_resp_len + 1);
        CHECK(*out_resp_body != NULL);
        memcpy(*out_resp_body, err, *out_resp_len + 1);
    }
    return 0;
}

/* =========================================================================
 * Test 1: JSON Packing / Unpacking + Special Escapes + UTF-8 Chinese
 * ========================================================================= */
static void test_json_roundtrip_and_escapes(void) {
    char src_dir[64], dst_dir[64];
    make_temp_dir(src_dir, sizeof(src_dir));
    make_temp_dir(dst_dir, sizeof(dst_dir));

    const char *stats_val =
        "learn_stars=18\n"
        "story_last_path=/mnt/sdcard/Stories/01_科学探案 \"特别版\"\\第1集.mp3\r\n"
        "ctrl=\x01\b\f\tEND\n";
    const char *col_val =
        "# id\tmob\tclue\n"
        "1\t8\t\"红羽毛\"与\\蓝脚印\t/mnt/sdcard/mc-e1/captures/raw_0001.wav\n";
    const char *hist_val =
        "/mnt/sdcard/Stories/科学探案.mp3\t科学探案\t第一集\t120\t360\n";
    const char *pet_val = "species=1\nstage=3\nname=粉圆团\n";
    const char *isl_val = "mode=0\nday=12\nwood=42\n";

    char p[320];
    snprintf(p, sizeof(p), "%s/stats.conf", src_dir);        write_file_str(p, stats_val, strlen(stats_val));
    snprintf(p, sizeof(p), "%s/collection.tsv", src_dir);    write_file_str(p, col_val, strlen(col_val));
    snprintf(p, sizeof(p), "%s/story_history.tsv", src_dir); write_file_str(p, hist_val, strlen(hist_val));
    snprintf(p, sizeof(p), "%s/pet.conf", src_dir);          write_file_str(p, pet_val, strlen(pet_val));
    snprintf(p, sizeof(p), "%s/island.conf", src_dir);       write_file_str(p, isl_val, strlen(isl_val));

    char *json = NULL;
    size_t json_len = 0;
    int packed_cnt = 0;
    CHECK(mc_cloud_pack_dir_json(src_dir, "demo-e1-device-01", 1765000123LL,
                                 &json, &json_len, &packed_cnt));
    CHECK(packed_cnt == 5);
    CHECK(json != NULL && json_len > 100);
    /* Verify special characters were properly escaped in JSON */
    CHECK(strstr(json, "\\\"特别版\\\"\\\\第1集") != NULL);
    CHECK(strstr(json, "\\u0001\\b\\f\\tEND\\n") != NULL);
    CHECK(strstr(json, "粉圆团") != NULL);

    int restored_cnt = 0;
    CHECK(mc_cloud_restore_from_json(dst_dir, json, json_len, &restored_cnt));
    CHECK(restored_cnt == 5);

    const char *names[5] = { "stats.conf", "collection.tsv", "story_history.tsv", "pet.conf", "island.conf" };
    const char *expected[5] = { stats_val, col_val, hist_val, pet_val, isl_val };
    for (int i = 0; i < 5; i++) {
        snprintf(p, sizeof(p), "%s/%s", dst_dir, names[i]);
        size_t rlen = 0;
        char *got = read_file_str(p, &rlen);
        CHECK(got != NULL);
        CHECK(rlen == strlen(expected[i]));
        CHECK(memcmp(got, expected[i], rlen) == 0);
        free(got);
    }

    /* Also verify \uXXXX and UTF-16 surrogate pair decoding from server JSON */
    const char *unicode_json =
        "{\"version\":1,\"device\":\"dev1\",\"updated_at\":1765000999,\"saved_at\":1765001000,"
        "\"extra\":{\"nested\":[1,true,null,\"ignored\"]},"
        "\"files\":{\"stats.conf\":\"\\u661f\\u5149\\uD83C\\uDF1F\\n\"}}";
    char uni_dir[64];
    make_temp_dir(uni_dir, sizeof(uni_dir));
    CHECK(mc_cloud_restore_from_json(uni_dir, unicode_json, strlen(unicode_json), &restored_cnt));
    CHECK(restored_cnt == 1);
    snprintf(p, sizeof(p), "%s/stats.conf", uni_dir);
    size_t ulen = 0;
    char *ugot = read_file_str(p, &ulen);
    CHECK(ugot != NULL);
    CHECK(strcmp(ugot, "星光🌟\n") == 0);
    free(ugot);

    free(json);
    rm_tree_shallow(src_dir);
    rm_tree_shallow(dst_dir);
    rm_tree_shallow(uni_dir);
    g_pass++;
    printf("[PASS] test_json_roundtrip_and_escapes\n");
}

/* =========================================================================
 * Test 2: Empty Files & Missing Files Tolerance
 * ========================================================================= */
static void test_empty_and_missing_files(void) {
    char src_dir[64], dst_dir[64], empty_dir[64];
    make_temp_dir(src_dir, sizeof(src_dir));
    make_temp_dir(dst_dir, sizeof(dst_dir));
    make_temp_dir(empty_dir, sizeof(empty_dir));

    /* Only 2 files exist; pet.conf is 0 bytes, other 3 files are missing */
    char p[320];
    snprintf(p, sizeof(p), "%s/stats.conf", src_dir);
    write_file_str(p, "fly_best=42\n", 12);
    snprintf(p, sizeof(p), "%s/pet.conf", src_dir);
    write_file_str(p, "", 0);

    char *json = NULL;
    size_t jlen = 0;
    int cnt = 0;
    CHECK(mc_cloud_pack_dir_json(src_dir, "dev_sparse", 1765000200LL, &json, &jlen, &cnt));
    CHECK(cnt == 2);

    int rcnt = 0;
    CHECK(mc_cloud_restore_from_json(dst_dir, json, jlen, &rcnt));
    CHECK(rcnt == 2);

    snprintf(p, sizeof(p), "%s/stats.conf", dst_dir);
    size_t slen = 0;
    char *s = read_file_str(p, &slen);
    CHECK(s != NULL && strcmp(s, "fly_best=42\n") == 0);
    free(s);

    snprintf(p, sizeof(p), "%s/pet.conf", dst_dir);
    size_t plen = 99;
    char *pet = read_file_str(p, &plen);
    CHECK(pet != NULL && plen == 0);
    free(pet);

    snprintf(p, sizeof(p), "%s/island.conf", dst_dir);
    CHECK(!file_exists(p));
    free(json);

    /* Packing a directory with zero archive files must still succeed cleanly */
    CHECK(mc_cloud_pack_dir_json(empty_dir, "dev_empty", 1765000201LL, &json, &jlen, &cnt));
    CHECK(cnt == 0);
    CHECK(strstr(json, "\"files\":{}") != NULL);
    free(json);

    rm_tree_shallow(src_dir);
    rm_tree_shallow(dst_dir);
    rm_tree_shallow(empty_dir);
    g_pass++;
    printf("[PASS] test_empty_and_missing_files\n");
}

/* =========================================================================
 * Test 3: Local .bak Protection, Atomic Restore & Corrupt JSON Guard
 * ========================================================================= */
static void test_bak_protection_and_corrupt_json_rejection(void) {
    char dir[64];
    make_temp_dir(dir, sizeof(dir));

    char p[320];
    snprintf(p, sizeof(p), "%s/stats.conf", dir);
    write_file_str(p, "learn_stars=3\n", 14);
    snprintf(p, sizeof(p), "%s/pet.conf", dir);
    write_file_str(p, "stage=1\n", 8);

    /* Corrupt / malicious payloads must fail BEFORE touching any local file */
    const char *bad_payloads[] = {
        "{truncated",
        "{\"version\":1,\"files\":{\"stats.conf\":\"unterminated",
        "{\"version\":1,\"files\":{\"stats.conf\":\"bad\\qesc\"}}",
        "{\"files\":{\"stats.conf\":\"missing_version\"}}",
        "{\"version\":1,\"files\":{}}",
        "{\"version\":1,\"files\":{\"stats.conf\":12345}}",
        "{\"version\":1,\"files\":{\"../evil.conf\":\"pwn\"}}",
        "{\"version\":1,\"files\":{\"stats.conf\":\"ok\"}} trailing_junk",
    };
    for (size_t i = 0; i < sizeof(bad_payloads) / sizeof(bad_payloads[0]); i++) {
        int rcnt = -1;
        CHECK(!mc_cloud_restore_from_json(dir, bad_payloads[i], strlen(bad_payloads[i]), &rcnt));
        CHECK(rcnt == 0);
    }

    /* Confirm existing local files were NOT altered and no .bak / .tmp created */
    snprintf(p, sizeof(p), "%s/stats.conf", dir);
    char *still_old = read_file_str(p, NULL);
    CHECK(still_old != NULL && strcmp(still_old, "learn_stars=3\n") == 0);
    free(still_old);
    snprintf(p, sizeof(p), "%s/stats.conf.bak", dir);
    CHECK(!file_exists(p));
    snprintf(p, sizeof(p), "%s/stats.conf.tmp", dir);
    CHECK(!file_exists(p));

    /* Now restore a valid cloud snapshot */
    const char *good =
        "{\"version\":1,\"updated_at\":1765000500,\"files\":{"
        "\"stats.conf\":\"learn_stars=25\\n\","
        "\"pet.conf\":\"stage=3\\n\","
        "\"island.conf\":\"day=9\\n\""
        "}}";
    int rcnt = 0;
    CHECK(mc_cloud_restore_from_json(dir, good, strlen(good), &rcnt));
    CHECK(rcnt == 3);

    /* Verify new content + preserved .bak of old files + no leftover .tmp */
    snprintf(p, sizeof(p), "%s/stats.conf", dir);
    char *s_new = read_file_str(p, NULL);
    CHECK(s_new && strcmp(s_new, "learn_stars=25\n") == 0);
    free(s_new);

    snprintf(p, sizeof(p), "%s/stats.conf.bak", dir);
    char *s_bak = read_file_str(p, NULL);
    CHECK(s_bak && strcmp(s_bak, "learn_stars=3\n") == 0);
    free(s_bak);

    snprintf(p, sizeof(p), "%s/pet.conf", dir);
    char *p_new = read_file_str(p, NULL);
    CHECK(p_new && strcmp(p_new, "stage=3\n") == 0);
    free(p_new);

    snprintf(p, sizeof(p), "%s/pet.conf.bak", dir);
    char *p_bak = read_file_str(p, NULL);
    CHECK(p_bak && strcmp(p_bak, "stage=1\n") == 0);
    free(p_bak);

    snprintf(p, sizeof(p), "%s/island.conf", dir);
    char *i_new = read_file_str(p, NULL);
    CHECK(i_new && strcmp(i_new, "day=9\n") == 0);
    free(i_new);

    snprintf(p, sizeof(p), "%s/island.conf.bak", dir);
    CHECK(!file_exists(p)); /* Did not exist before restore */

    snprintf(p, sizeof(p), "%s/stats.conf.tmp", dir);
    CHECK(!file_exists(p));

    rm_tree_shallow(dir);
    g_pass++;
    printf("[PASS] test_bak_protection_and_corrupt_json_rejection\n");
}

/* =========================================================================
 * Test 4: Unsynced Clock (2019) Guard, Throttle, Force, Async Backup/Restore
 * ========================================================================= */
static void test_clock_guard_throttle_and_async_workflow(void) {
    char dir[64];
    make_temp_dir(dir, sizeof(dir));

    char conf_path[320], p[320];
    snprintf(conf_path, sizeof(conf_path), "%s/sync.conf", dir);
    const char *conf_txt =
        "# E1 cloud backup config\n"
        "url = https://sync.example.com/e1/snapshot\n"
        "device = demo-e1-device-01\n"
        "token = \"0123456789abcdef0123456789abcdef\"\n"
        "ca_file = /etc/sogou/roots.pem\n";
    write_file_str(conf_path, conf_txt, strlen(conf_txt));

    snprintf(p, sizeof(p), "%s/stats.conf", dir);
    write_file_str(p, "learn_stars=10\n", 15);
    snprintf(p, sizeof(p), "%s/pet.conf", dir);
    write_file_str(p, "species=2\nstage=2\n", 18);

    McCloudSync sync;
    CHECK(mc_cloud_init(&sync, conf_path, dir));

    FakeClock clk = { .now = 1570000000LL }; /* Year 2019: unsynced E1 boot clock! */
    MockCloud mock;
    memset(&mock, 0, sizeof(mock));
    mock.next_rc = 0;
    mock.next_status = 200;

    mc_cloud_set_time_fn(&sync, fake_clock_fn, &clk);
    mc_cloud_set_transport(&sync, mock_transport, &mock);

    /* 1. Clock <= 1735689600 (2019) MUST silently block all network backup/restore calls */
    CHECK(!mc_cloud_request_backup(&sync, false));
    CHECK(!mc_cloud_request_backup(&sync, true));
    CHECK(!mc_cloud_request_restore(&sync));
    CHECK(mock.put_calls == 0);
    CHECK(mock.get_calls == 0);

    McCloudStatus st;
    mc_cloud_get_status(&sync, &st);
    CHECK(st.state == MC_CLOUD_OFFLINE);
    CHECK(strcmp(st.status_msg, "未联网") == 0);

    /* 2. Once NTP syncs (2026), first backup launches asynchronously and succeeds */
    clk.now = 1765000000LL;
    CHECK(mc_cloud_request_backup(&sync, false));
    mc_cloud_wait_idle(&sync);
    CHECK(mock.put_calls == 1);
    CHECK(strcmp(mock.last_method, "PUT") == 0);
    CHECK(strcmp(mock.last_url, "https://sync.example.com/e1/snapshot?device=demo-e1-device-01") == 0);
    CHECK(strcmp(mock.last_token, "0123456789abcdef0123456789abcdef") == 0);
    CHECK(strcmp(mock.last_ca, "/etc/sogou/roots.pem") == 0);

    mc_cloud_get_status(&sync, &st);
    CHECK(st.state == MC_CLOUD_BACKUP_OK);
    CHECK(!st.busy);
    CHECK(st.backup_seq == 1);
    CHECK(st.last_backup_epoch == 1765000000LL);
    CHECK(st.last_file_count == 2);
    CHECK(strncmp(st.status_msg, "上次备份 ", strlen("上次备份 ")) == 0);

    /* 3. Within 5 minutes (60s later): non-forced backup throttled; force=true runs */
    clk.now += 60;
    CHECK(!mc_cloud_request_backup(&sync, false));
    CHECK(mock.put_calls == 1);

    CHECK(mc_cloud_request_backup(&sync, true));
    mc_cloud_wait_idle(&sync);
    CHECK(mock.put_calls == 2);

    /* 4. After 5 minutes (301s later): non-forced backup allowed again */
    clk.now += 301;
    CHECK(mc_cloud_request_backup(&sync, false));
    mc_cloud_wait_idle(&sync);
    CHECK(mock.put_calls == 3);

    /* 5. Modify local archive, then trigger async restore -> verifies restored_seq & .bak */
    snprintf(p, sizeof(p), "%s/stats.conf", dir);
    write_file_str(p, "learn_stars=0\n", 14);
    CHECK(mc_cloud_request_restore(&sync));
    mc_cloud_wait_idle(&sync);
    CHECK(mock.get_calls == 1);

    mc_cloud_get_status(&sync, &st);
    CHECK(st.state == MC_CLOUD_RESTORE_OK);
    CHECK(st.restored_seq == 1);
    CHECK(strcmp(st.status_msg, "恢复成功") == 0);

    char *restored_stats = read_file_str(p, NULL);
    CHECK(restored_stats && strcmp(restored_stats, "learn_stars=10\n") == 0);
    free(restored_stats);

    snprintf(p, sizeof(p), "%s/stats.conf.bak", dir);
    char *bak_stats = read_file_str(p, NULL);
    CHECK(bak_stats && strcmp(bak_stats, "learn_stars=0\n") == 0);
    free(bak_stats);

    /* 6. Error states: 404, 401, offline */
    mock.next_status = 404;
    CHECK(mc_cloud_request_restore(&sync));
    mc_cloud_wait_idle(&sync);
    mc_cloud_get_status(&sync, &st);
    CHECK(st.state == MC_CLOUD_ERROR);
    CHECK(st.restored_seq == 1);
    CHECK(strcmp(st.status_msg, "云端暂无备份") == 0);

    mock.next_status = 401;
    CHECK(mc_cloud_request_backup(&sync, true));
    mc_cloud_wait_idle(&sync);
    mc_cloud_get_status(&sync, &st);
    CHECK(st.state == MC_CLOUD_ERROR);
    CHECK(strcmp(st.status_msg, "云端密钥无效") == 0);

    mock.next_rc = -1;
    CHECK(mc_cloud_request_backup(&sync, true));
    mc_cloud_wait_idle(&sync);
    mc_cloud_get_status(&sync, &st);
    CHECK(st.state == MC_CLOUD_OFFLINE);
    CHECK(strcmp(st.status_msg, "未联网") == 0);

    free(mock.stored_json);
    mc_cloud_shutdown(&sync);

    /* 7. Missing config -> unconfigured cleanly skips */
    McCloudSync uncfg;
    CHECK(!mc_cloud_init(&uncfg, "/tmp/nonexistent_mc_sync_conf_999", dir));
    CHECK(!mc_cloud_request_backup(&uncfg, true));
    mc_cloud_get_status(&uncfg, &st);
    CHECK(st.state == MC_CLOUD_UNCONFIGURED);
    CHECK(strcmp(st.status_msg, "未配置云备份") == 0);
    mc_cloud_shutdown(&uncfg);

    rm_tree_shallow(dir);
    g_pass++;
    printf("[PASS] test_clock_guard_throttle_and_async_workflow\n");
}

/* =========================================================================
 * Test 5: Real POSIX Loopback TCP HTTP Transport (PUT + Chunked GET)
 * ========================================================================= */
typedef struct {
    int   listen_fd;
    char  saved_body[4096];
    size_t saved_len;
    bool  saw_auth;
    bool  saw_put_url;
    bool  saw_get_url;
} LoopbackServer;

static void *loopback_http_thread(void *arg) {
    LoopbackServer *srv = (LoopbackServer *)arg;
    for (int req_i = 0; req_i < 2; req_i++) {
        int cfd = accept(srv->listen_fd, NULL, NULL);
        if (cfd < 0) break;
        char buf[8192];
        size_t used = 0;
        size_t need_total = 0;
        for (;;) {
            ssize_t n = recv(cfd, buf + used, sizeof(buf) - 1 - used, 0);
            if (n <= 0) break;
            used += (size_t)n;
            buf[used] = '\0';
            char *hdr_end = strstr(buf, "\r\n\r\n");
            if (hdr_end) {
                size_t hlen = (size_t)(hdr_end + 4 - buf);
                const char *cl = strstr(buf, "Content-Length:");
                size_t content_len = cl ? (size_t)strtoul(cl + 15, NULL, 10) : 0;
                need_total = hlen + content_len;
                if (used >= need_total) break;
            }
        }
        if (strstr(buf, "Authorization: Bearer loop_tok_0123456789abcdef") != NULL) {
            srv->saw_auth = true;
        }
        if (strncmp(buf, "PUT /e1/snapshot?device=loopdev ", 32) == 0) {
            srv->saw_put_url = true;
            char *hdr_end = strstr(buf, "\r\n\r\n");
            if (hdr_end) {
                char *body = hdr_end + 4;
                size_t blen = used - (size_t)(body - buf);
                if (blen < sizeof(srv->saved_body)) {
                    memcpy(srv->saved_body, body, blen);
                    srv->saved_body[blen] = '\0';
                    srv->saved_len = blen;
                }
            }
            const char *resp =
                "HTTP/1.1 200 OK\r\n"
                "Content-Type: application/json\r\n"
                "Content-Length: 36\r\n"
                "Connection: close\r\n\r\n"
                "{\"ok\":true,\"saved_at\":1,\"bytes\":100}";
            (void)send(cfd, resp, strlen(resp), 0);
        } else if (strncmp(buf, "GET /e1/snapshot?device=loopdev ", 32) == 0) {
            srv->saw_get_url = true;
            /* Respond with chunked transfer encoding to test chunk decoder too! */
            char resp[8192];
            int rn = snprintf(resp, sizeof(resp),
                              "HTTP/1.1 200 OK\r\n"
                              "Content-Type: application/json\r\n"
                              "Transfer-Encoding: chunked\r\n"
                              "Connection: close\r\n\r\n"
                              "%zx\r\n%s\r\n0\r\n\r\n",
                              srv->saved_len, srv->saved_body);
            if (rn > 0) (void)send(cfd, resp, (size_t)rn, 0);
        }
        close(cfd);
    }
    close(srv->listen_fd);
    return NULL;
}

static void test_default_http_transport_loopback(void) {
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(lfd >= 0);
    int yes = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    CHECK(inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) == 1);
    addr.sin_port = 0; /* ephemeral port */
    CHECK(bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) == 0);
    CHECK(listen(lfd, 4) == 0);
    socklen_t alen = sizeof(addr);
    CHECK(getsockname(lfd, (struct sockaddr *)&addr, &alen) == 0);
    int port = ntohs(addr.sin_port);

    LoopbackServer srv;
    memset(&srv, 0, sizeof(srv));
    srv.listen_fd = lfd;
    pthread_t sth;
    CHECK(pthread_create(&sth, NULL, loopback_http_thread, &srv) == 0);

    char dir[64];
    make_temp_dir(dir, sizeof(dir));
    char conf_path[320], stats_path[320], bak_path[320];
    snprintf(conf_path, sizeof(conf_path), "%s/sync.conf", dir);
    snprintf(stats_path, sizeof(stats_path), "%s/stats.conf", dir);
    snprintf(bak_path, sizeof(bak_path), "%s/stats.conf.bak", dir);

    char conf_txt[384];
    snprintf(conf_txt, sizeof(conf_txt),
             "url=http://127.0.0.1:%d/e1/snapshot\n"
             "device=loopdev\n"
             "token=loop_tok_0123456789abcdef\n",
             port);
    write_file_str(conf_path, conf_txt, strlen(conf_txt));
    write_file_str(stats_path, "learn_stars=88\nfly_best=99\n", 27);

    McCloudSync sync;
    CHECK(mc_cloud_init(&sync, conf_path, dir));
    FakeClock clk = { .now = 1765002000LL };
    mc_cloud_set_time_fn(&sync, fake_clock_fn, &clk);

    /* Real PUT over loopback TCP */
    CHECK(mc_cloud_request_backup(&sync, true));
    mc_cloud_wait_idle(&sync);
    McCloudStatus st;
    mc_cloud_get_status(&sync, &st);
    CHECK(st.state == MC_CLOUD_BACKUP_OK);
    CHECK(st.last_http_status == 200);

    /* Overwrite local stats, then real chunked GET restore over loopback TCP */
    write_file_str(stats_path, "learn_stars=1\n", 14);
    CHECK(mc_cloud_request_restore(&sync));
    mc_cloud_wait_idle(&sync);
    mc_cloud_get_status(&sync, &st);
    CHECK(st.state == MC_CLOUD_RESTORE_OK);
    CHECK(st.restored_seq == 1);

    pthread_join(sth, NULL);
    CHECK(srv.saw_auth && srv.saw_put_url && srv.saw_get_url);

    char *got = read_file_str(stats_path, NULL);
    CHECK(got && strcmp(got, "learn_stars=88\nfly_best=99\n") == 0);
    free(got);
    char *bak = read_file_str(bak_path, NULL);
    CHECK(bak && strcmp(bak, "learn_stars=1\n") == 0);
    free(bak);

    mc_cloud_shutdown(&sync);
    rm_tree_shallow(dir);
    g_pass++;
    printf("[PASS] test_default_http_transport_loopback\n");
}

int main(void) {
    test_json_roundtrip_and_escapes();
    test_empty_and_missing_files();
    test_bak_protection_and_corrupt_json_rejection();
    test_clock_guard_throttle_and_async_workflow();
    test_default_http_transport_loopback();
    printf("ALL %d MC_CLOUD TESTS PASSED!\n", g_pass);
    return 0;
}
