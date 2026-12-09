#define _POSIX_C_SOURCE 200809L
#include "mc_ai.h"
#include "mc_hw.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#ifdef MC_ENABLE_AI
#include <openssl/err.h>
#include <openssl/rand.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <opus/opus.h>
#endif

static McAiConfig g_cfg;
static McAiStatus g_st;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
#ifdef MC_ENABLE_AI
static pthread_mutex_t g_send_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_enc_mu = PTHREAD_MUTEX_INITIALIZER;
#endif

static void set_state(McAiState st, const char *msg) {
    pthread_mutex_lock(&g_mu);
    g_st.state = st;
    if (msg) snprintf(g_st.status_msg, sizeof(g_st.status_msg), "%s", msg);
    pthread_mutex_unlock(&g_mu);
}

int mc_ai_load_config(McAiConfig *cfg, const char *path) {
    memset(cfg, 0, sizeof(*cfg));
    snprintf(cfg->ca_file, sizeof(cfg->ca_file), "/etc/sogou/roots.pem");
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (len == 0 || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *k = line, *v = eq + 1;
        while (*v == ' ' || *v == '"' || *v == '\'') v++;
        size_t vl = strlen(v);
        while (vl > 0 && (v[vl - 1] == ' ' || v[vl - 1] == '"' || v[vl - 1] == '\'')) v[--vl] = '\0';
        if (strcmp(k, "url") == 0) snprintf(cfg->url, sizeof(cfg->url), "%s", v);
        else if (strcmp(k, "token") == 0) snprintf(cfg->token, sizeof(cfg->token), "%s", v);
        else if (strcmp(k, "ca_file") == 0) snprintf(cfg->ca_file, sizeof(cfg->ca_file), "%s", v);
    }
    fclose(f);
    cfg->configured = (cfg->url[0] != '\0' && strlen(cfg->token) >= 16);
    return cfg->configured ? 0 : -1;
}

#ifdef MC_ENABLE_AI
static int g_sock = -1;
static SSL_CTX *g_ssl_ctx = NULL;
static SSL *g_ssl = NULL;
static bool g_use_tls = false;
static pthread_t g_rx_th;
static bool g_rx_running = false;
static pthread_t g_conn_th;
static bool g_conn_busy = false;
static pthread_mutex_t g_conn_mu = PTHREAD_MUTEX_INITIALIZER;
static volatile bool g_connected = false;
static volatile bool g_stop_rx = false;
static volatile bool g_speaking_abort = false;
static volatile bool g_quiz_mode = false;
static volatile bool g_listening_active = false;

static OpusEncoder *g_enc = NULL;
static OpusDecoder *g_dec = NULL;
static int16_t g_pcm_acc[960]; /* 60ms @ 16kHz */
static size_t g_pcm_acc_n = 0;

static int raw_write_all(const uint8_t *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = g_use_tls
            ? SSL_write(g_ssl, buf + off, (int)(len - off))
            : send(g_sock, buf + off, len - off, 0);
        if (n <= 0) return -1;
        off += (size_t)n;
    }
    return 0;
}

static int raw_read_exact(uint8_t *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        ssize_t n = g_use_tls
            ? SSL_read(g_ssl, buf + off, (int)(len - off))
            : recv(g_sock, buf + off, len - off, 0);
        if (n <= 0) return -1;
        off += (size_t)n;
    }
    return 0;
}

static int ws_send_frame(uint8_t opcode, const uint8_t *payload, size_t len) {
    pthread_mutex_lock(&g_send_mu);
    if (!g_connected) {
        pthread_mutex_unlock(&g_send_mu);
        return -1;
    }
    uint8_t hdr[14];
    size_t hlen = 0;
    hdr[hlen++] = (uint8_t)(0x80u | (opcode & 0x0Fu));
    if (len < 126) {
        hdr[hlen++] = (uint8_t)(0x80u | len);
    } else if (len < 65536) {
        hdr[hlen++] = 0x80u | 126u;
        hdr[hlen++] = (uint8_t)((len >> 8) & 0xFF);
        hdr[hlen++] = (uint8_t)(len & 0xFF);
    } else {
        pthread_mutex_unlock(&g_send_mu);
        return -1;
    }
    uint8_t mask[4];
    if (RAND_bytes(mask, 4) != 1) {
        mask[0] = 0x5A; mask[1] = 0xA5; mask[2] = 0x3C; mask[3] = 0xC3;
    }
    memcpy(hdr + hlen, mask, 4);
    hlen += 4;

    uint8_t *masked = (uint8_t *)malloc(len ? len : 1);
    if (!masked) { pthread_mutex_unlock(&g_send_mu); return -1; }
    for (size_t i = 0; i < len; i++) masked[i] = payload[i] ^ mask[i & 3];

    int rc = raw_write_all(hdr, hlen);
    if (rc == 0 && len > 0) rc = raw_write_all(masked, len);
    free(masked);
    pthread_mutex_unlock(&g_send_mu);
    return rc;
}

static int ws_send_text(const char *json) {
    return ws_send_frame(0x1, (const uint8_t *)json, strlen(json));
}

static void extract_json_str(const char *json, const char *key, char *out, size_t out_sz) {
    out[0] = '\0';
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return;
    p = strchr(p + strlen(pat), ':');
    if (!p) return;
    p++;
    while (*p == ' ') p++;
    if (*p != '"') return;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < out_sz) {
        if (*p == '\\' && p[1]) p++;
        out[i++] = *p++;
    }
    out[i] = '\0';
}

static int extract_json_int(const char *json, const char *key, int fallback) {
    char pat[64];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return fallback;
    p = strchr(p + strlen(pat), ':');
    if (!p) return fallback;
    return atoi(p + 1);
}

static void handle_server_text(const char *txt) {
    char type[32], state[32], text[192];
    extract_json_str(txt, "type", type, sizeof(type));
    extract_json_str(txt, "state", state, sizeof(state));

    if (strcmp(type, "hello") == 0) {
        set_state(MC_AI_READY, "直接说话");
    } else if (strcmp(type, "tts") == 0) {
        int turn = extract_json_int(txt, "turn", -1);
        if (g_quiz_mode) {
            if (strcmp(state, "start") == 0) {
                g_speaking_abort = true;
                (void)ws_send_text("{\"type\":\"abort\"}");
            }
            return;
        }
        if (strcmp(state, "start") == 0) {
            g_speaking_abort = false;
            pthread_mutex_lock(&g_mu);
            if (turn > 0) g_st.current_turn = turn;
            g_st.played_samples = 0;
            g_st.state = MC_AI_SPEAKING;
            snprintf(g_st.status_msg, sizeof(g_st.status_msg), "我在说");
            pthread_mutex_unlock(&g_mu);
            mc_hw_stream_open();
        } else if (strcmp(state, "sentence_start") == 0) {
            extract_json_str(txt, "text", text, sizeof(text));
            if (text[0]) {
                pthread_mutex_lock(&g_mu);
                snprintf(g_st.subtitle, sizeof(g_st.subtitle), "%s", text);
                pthread_mutex_unlock(&g_mu);
            }
        } else if (strcmp(state, "stop") == 0) {
            mc_hw_stream_close(!g_speaking_abort);
            int cur_turn = 0;
            uint32_t played = 0;
            pthread_mutex_lock(&g_mu);
            cur_turn = (turn > 0) ? turn : g_st.current_turn;
            played = g_st.played_samples;
            if (!g_speaking_abort) {
                if (played > 0) g_st.tts_done_seq++;
                g_st.state = MC_AI_READY;
                snprintf(g_st.status_msg, sizeof(g_st.status_msg),
                         played > 0 ? "直接说话" : "再说一次");
            } else if (g_st.state == MC_AI_THINKING) {
                /* Safety: never remain stuck in THINKING even if stop arrives after abort */
                g_st.state = MC_AI_READY;
                snprintf(g_st.status_msg, sizeof(g_st.status_msg), "直接说话");
            }
            pthread_mutex_unlock(&g_mu);
            if (cur_turn > 0) {
                char pb[160];
                snprintf(pb, sizeof(pb),
                         "{\"type\":\"playback\",\"turn\":%d,\"played_samples\":%u,\"sample_rate\":24000,\"complete\":%s}",
                         cur_turn, played, g_speaking_abort ? "false" : "true");
                (void)ws_send_text(pb);
            }
        }
    } else if (strcmp(type, "alert") == 0) {
        /* Server signals empty ASR / error / timeout: leave THINKING cleanly! */
        mc_hw_stream_close(false);
        pthread_mutex_lock(&g_mu);
        if (g_st.state == MC_AI_THINKING || g_st.state == MC_AI_LISTENING || g_st.state == MC_AI_SPEAKING) {
            g_st.state = MC_AI_READY;
            snprintf(g_st.status_msg, sizeof(g_st.status_msg), "再说一次");
        }
        pthread_mutex_unlock(&g_mu);
    } else if (strcmp(type, "stt") == 0) {
        extract_json_str(txt, "text", text, sizeof(text));
        if (text[0]) {
            pthread_mutex_lock(&g_mu);
            snprintf(g_st.subtitle, sizeof(g_st.subtitle), "%s", text);
            snprintf(g_st.last_stt, sizeof(g_st.last_stt), "%s", text);
            g_st.stt_seq++;
            pthread_mutex_unlock(&g_mu);
            if (g_quiz_mode) {
                g_speaking_abort = true;
                (void)ws_send_text("{\"type\":\"abort\"}");
                set_state(MC_AI_READY, "已听清");
            }
        }
    }
}

static void *rx_thread_fn(void *arg) {
    (void)arg;
    int16_t pcm24k[2880];
    while (!g_stop_rx && g_connected) {
        uint8_t h[2];
        if (raw_read_exact(h, 2) != 0) break;
        uint8_t opcode = h[0] & 0x0Fu;
        bool masked = (h[1] & 0x80u) != 0;
        uint64_t plen = h[1] & 0x7Fu;
        if (plen == 126) {
            uint8_t ext[2];
            if (raw_read_exact(ext, 2) != 0) break;
            plen = ((uint64_t)ext[0] << 8) | ext[1];
        } else if (plen == 127) {
            uint8_t ext[8];
            if (raw_read_exact(ext, 8) != 0) break;
            plen = 0;
            for (int i = 0; i < 8; i++) plen = (plen << 8) | ext[i];
        }
        uint8_t mask[4] = {0};
        if (masked && raw_read_exact(mask, 4) != 0) break;
        if (plen > 65536) break;
        uint8_t *data = (uint8_t *)malloc((size_t)plen + 1);
        if (!data) break;
        if (plen > 0 && raw_read_exact(data, (size_t)plen) != 0) {
            free(data);
            break;
        }
        if (masked) {
            for (size_t i = 0; i < (size_t)plen; i++) data[i] ^= mask[i & 3];
        }
        data[plen] = '\0';

        if (opcode == 0x1) {
            handle_server_text((const char *)data);
        } else if (opcode == 0x2 && plen > 0 && !g_speaking_abort && g_dec) {
            int ns = opus_decode(g_dec, data, (opus_int32)plen, pcm24k, 2880, 0);
            if (ns > 0) {
                mc_hw_stream_write_24k(pcm24k, (size_t)ns);
                pthread_mutex_lock(&g_mu);
                g_st.played_samples += (uint32_t)ns;
                pthread_mutex_unlock(&g_mu);
            }
        } else if (opcode == 0x9) {
            (void)ws_send_frame(0xA, data, (size_t)plen); /* pong */
        } else if (opcode == 0x8) {
            free(data);
            break;
        }
        free(data);
    }
    g_connected = false;
    mc_hw_stream_close(false);
    if (!g_stop_rx) {
        set_state(MC_AI_OFFLINE, "没连网");
    }
    return NULL;
}

static bool parse_ws_url(const char *url, bool *tls, char *host, size_t hsz, char *port, size_t psz, char *path, size_t pathsz) {
    const char *p = NULL;
    if (strncmp(url, "wss://", 6) == 0) { *tls = true; p = url + 6; snprintf(port, psz, "443"); }
    else if (strncmp(url, "ws://", 5) == 0) { *tls = false; p = url + 5; snprintf(port, psz, "80"); }
    else return false;

    const char *slash = strchr(p, '/');
    const char *end_hp = slash ? slash : (p + strlen(p));
    const char *colon = memchr(p, ':', (size_t)(end_hp - p));
    if (colon) {
        size_t hl = (size_t)(colon - p);
        if (hl >= hsz) hl = hsz - 1;
        memcpy(host, p, hl); host[hl] = '\0';
        size_t pl = (size_t)(end_hp - (colon + 1));
        if (pl >= psz) pl = psz - 1;
        memcpy(port, colon + 1, pl); port[pl] = '\0';
    } else {
        size_t hl = (size_t)(end_hp - p);
        if (hl >= hsz) hl = hsz - 1;
        memcpy(host, p, hl); host[hl] = '\0';
    }
    snprintf(path, pathsz, "%s", slash ? slash : "/ws");
    return host[0] != '\0';
}

int mc_ai_init(const McAiConfig *cfg) {
    memset(&g_st, 0, sizeof(g_st));
    if (cfg) g_cfg = *cfg;
    if (!g_cfg.configured) {
        set_state(MC_AI_OFFLINE, "没配置");
        return -1;
    }
    int err = 0;
    g_enc = opus_encoder_create(16000, 1, OPUS_APPLICATION_VOIP, &err);
    if (g_enc) opus_encoder_ctl(g_enc, OPUS_SET_BITRATE(24000));
    g_dec = opus_decoder_create(24000, 1, &err);
    set_state(MC_AI_IDLE, "直接说话");
    return (g_enc && g_dec) ? 0 : -1;
}

static void *conn_thread_fn(void *arg) {
    (void)arg;
    (void)mc_ai_connect();
    pthread_mutex_lock(&g_conn_mu);
    g_conn_busy = false;
    pthread_mutex_unlock(&g_conn_mu);
    return NULL;
}

void mc_ai_connect_async(void) {
    if (!g_cfg.configured || g_connected) return;
    pthread_mutex_lock(&g_conn_mu);
    if (!g_conn_busy && !g_connected) {
        g_conn_busy = true;
        set_state(MC_AI_CONNECTING, "连接中");
        if (pthread_create(&g_conn_th, NULL, conn_thread_fn, NULL) == 0) {
            pthread_detach(g_conn_th);
        } else {
            g_conn_busy = false;
        }
    }
    pthread_mutex_unlock(&g_conn_mu);
}

bool mc_ai_is_connected(void) {
    return g_connected;
}

void mc_ai_shutdown(void) {
    mc_ai_disconnect();
    if (g_enc) { opus_encoder_destroy(g_enc); g_enc = NULL; }
    if (g_dec) { opus_decoder_destroy(g_dec); g_dec = NULL; }
}

int mc_ai_connect(void) {
    if (!g_cfg.configured) {
        set_state(MC_AI_OFFLINE, "没配置");
        return -1;
    }
    if (g_connected) return 0;
    mc_ai_disconnect();
    set_state(MC_AI_CONNECTING, "连接中");

    char host[128], port[16], path[128];
    if (!parse_ws_url(g_cfg.url, &g_use_tls, host, sizeof(host), port, sizeof(port), path, sizeof(path))) {
        set_state(MC_AI_ERROR, "连不上");
        return -1;
    }

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, port, &hints, &res) != 0 || !res) {
        set_state(MC_AI_OFFLINE, "没连网");
        return -1;
    }
    int fd = -1;
    for (struct addrinfo *it = res; it; it = it->ai_next) {
        fd = socket(it->ai_family, it->ai_socktype, it->ai_protocol);
        if (fd < 0) continue;
        struct timeval tv = { .tv_sec = 8, .tv_usec = 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, it->ai_addr, it->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        set_state(MC_AI_OFFLINE, "没连网");
        return -1;
    }
    g_sock = fd;

    if (g_use_tls) {
        g_ssl_ctx = SSL_CTX_new(TLS_client_method());
        if (!g_ssl_ctx) { mc_ai_disconnect(); set_state(MC_AI_ERROR, "连不上"); return -1; }
        if (g_cfg.ca_file[0] && access(g_cfg.ca_file, R_OK) == 0) {
            if (SSL_CTX_load_verify_locations(g_ssl_ctx, g_cfg.ca_file, NULL) != 1) {
                mc_ai_disconnect();
                set_state(MC_AI_ERROR, "证书错误");
                return -1;
            }
        } else {
            if (SSL_CTX_set_default_verify_paths(g_ssl_ctx) != 1) {
                mc_ai_disconnect();
                set_state(MC_AI_ERROR, "证书错误");
                return -1;
            }
        }
        SSL_CTX_set_verify(g_ssl_ctx, SSL_VERIFY_PEER, NULL);
        g_ssl = SSL_new(g_ssl_ctx);
        if (!g_ssl) { mc_ai_disconnect(); set_state(MC_AI_ERROR, "连不上"); return -1; }
        SSL_set_tlsext_host_name(g_ssl, host);
        X509_VERIFY_PARAM *vparam = SSL_get0_param(g_ssl);
        if (!vparam) {
            mc_ai_disconnect();
            set_state(MC_AI_ERROR, "连不上");
            return -1;
        }
        X509_VERIFY_PARAM_set_hostflags(vparam, X509_CHECK_FLAG_NO_PARTIAL_WILDCARDS);
        if (X509_VERIFY_PARAM_set1_host(vparam, host, 0) != 1) {
            mc_ai_disconnect();
            set_state(MC_AI_ERROR, "连不上");
            return -1;
        }
        SSL_set_fd(g_ssl, g_sock);
        if (SSL_connect(g_ssl) != 1) {
            mc_ai_disconnect();
            set_state(MC_AI_ERROR, "连不上");
            return -1;
        }
    }

    /* HTTP WebSocket Upgrade */
    char req[1024];
    snprintf(req, sizeof(req),
             "GET %s HTTP/1.1\r\n"
             "Host: %s\r\n"
             "Upgrade: websocket\r\n"
             "Connection: Upgrade\r\n"
             "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
             "Sec-WebSocket-Version: 13\r\n"
             "Authorization: Bearer %s\r\n\r\n",
             path, host, g_cfg.token);
    if (raw_write_all((const uint8_t *)req, strlen(req)) != 0) {
        mc_ai_disconnect();
        set_state(MC_AI_ERROR, "连不上");
        return -1;
    }

    char resp[1024];
    size_t rlen = 0;
    while (rlen + 1 < sizeof(resp)) {
        uint8_t c;
        if (raw_read_exact(&c, 1) != 0) break;
        resp[rlen++] = (char)c;
        resp[rlen] = '\0';
        if (rlen >= 4 && strcmp(resp + rlen - 4, "\r\n\r\n") == 0) break;
    }
    if (!strstr(resp, " 101 ")) {
        mc_ai_disconnect();
        set_state(MC_AI_ERROR, strstr(resp, " 409 ") ? "被占用" : "连不上");
        return -1;
    }

    /* Clear receive timeout for long idle WebSocket listening + enable TCP keepalive */
    struct timeval tv0 = { .tv_sec = 0, .tv_usec = 0 };
    setsockopt(g_sock, SOL_SOCKET, SO_RCVTIMEO, &tv0, sizeof(tv0));
    int ka = 1;
    setsockopt(g_sock, SOL_SOCKET, SO_KEEPALIVE, &ka, sizeof(ka));

    g_connected = true;
    g_stop_rx = false;
    if (pthread_create(&g_rx_th, NULL, rx_thread_fn, NULL) != 0) {
        mc_ai_disconnect();
        set_state(MC_AI_ERROR, "连不上");
        return -1;
    }
    g_rx_running = true;

    const char *hello =
        "{\"type\":\"hello\",\"version\":1,\"audio_params\":"
        "{\"format\":\"opus\",\"sample_rate\":16000,\"channels\":1,\"frame_duration\":60}}";
    if (ws_send_text(hello) != 0) {
        mc_ai_disconnect();
        set_state(MC_AI_ERROR, "连不上");
        return -1;
    }
    return 0;
}

void mc_ai_disconnect(void) {
    g_stop_rx = true;
    g_connected = false;
    pthread_mutex_lock(&g_enc_mu);
    g_listening_active = false;
    g_pcm_acc_n = 0;
    pthread_mutex_unlock(&g_enc_mu);
    if (g_sock >= 0) shutdown(g_sock, SHUT_RDWR);
    if (g_rx_running) {
        pthread_join(g_rx_th, NULL);
        g_rx_running = false;
    }
    if (g_ssl) { SSL_free(g_ssl); g_ssl = NULL; }
    if (g_ssl_ctx) { SSL_CTX_free(g_ssl_ctx); g_ssl_ctx = NULL; }
    if (g_sock >= 0) { close(g_sock); g_sock = -1; }
}

int mc_ai_start_listen(void) {
    if (!g_connected) {
        mc_ai_connect_async();
        return -1;
    }
    g_speaking_abort = true;
    mc_hw_stream_close(false);
    pthread_mutex_lock(&g_enc_mu);
    g_listening_active = false;
    g_pcm_acc_n = 0;
    pthread_mutex_unlock(&g_enc_mu);
    if (ws_send_text("{\"type\":\"listen\",\"state\":\"start\",\"mode\":\"manual\"}") != 0) return -1;
    pthread_mutex_lock(&g_enc_mu);
    g_listening_active = true;
    pthread_mutex_unlock(&g_enc_mu);
    set_state(MC_AI_LISTENING, "我在听");
    return 0;
}

int mc_ai_feed_pcm16k(const int16_t *pcm16k, size_t nsamples) {
    if (!g_connected || !g_enc || !pcm16k) return -1;
    uint8_t packet[512];
    size_t i = 0;
    pthread_mutex_lock(&g_enc_mu);
    if (!g_listening_active) {
        pthread_mutex_unlock(&g_enc_mu);
        return 0;
    }
    while (i < nsamples && g_listening_active) {
        size_t need = 960 - g_pcm_acc_n;
        size_t take = (nsamples - i < need) ? (nsamples - i) : need;
        memcpy(g_pcm_acc + g_pcm_acc_n, pcm16k + i, take * sizeof(int16_t));
        g_pcm_acc_n += take;
        i += take;
        if (g_pcm_acc_n == 960) {
            int nb = opus_encode(g_enc, g_pcm_acc, 960, packet, sizeof(packet));
            g_pcm_acc_n = 0;
            if (nb > 0 && ws_send_frame(0x2, packet, (size_t)nb) != 0) {
                pthread_mutex_unlock(&g_enc_mu);
                return -1;
            }
        }
    }
    pthread_mutex_unlock(&g_enc_mu);
    return 0;
}

int mc_ai_stop_listen(void) {
    if (!g_connected) return -1;
    pthread_mutex_lock(&g_enc_mu);
    bool was_active = g_listening_active;
    g_listening_active = false;
    if (was_active && g_pcm_acc_n > 0 && g_enc) {
        memset(g_pcm_acc + g_pcm_acc_n, 0, (960 - g_pcm_acc_n) * sizeof(int16_t));
        uint8_t packet[512];
        int nb = opus_encode(g_enc, g_pcm_acc, 960, packet, sizeof(packet));
        g_pcm_acc_n = 0;
        if (nb > 0) (void)ws_send_frame(0x2, packet, (size_t)nb);
    } else {
        g_pcm_acc_n = 0;
    }
    pthread_mutex_unlock(&g_enc_mu);
    if (!was_active) {
        set_state(MC_AI_READY, "直接说话");
        return 0;
    }
    /* CRITICAL FIX: clear speaking_abort BEFORE sending listen/stop so empty-ASR tts/stop
     * NEVER leaves state stuck forever in MC_AI_THINKING! */
    g_speaking_abort = false;
    if (ws_send_text("{\"type\":\"listen\",\"state\":\"stop\"}") != 0) {
        set_state(MC_AI_OFFLINE, "没连网");
        return -1;
    }
    set_state(MC_AI_THINKING, "想一想");
    return 0;
}

int mc_ai_abort(void) {
    pthread_mutex_lock(&g_enc_mu);
    g_listening_active = false;
    g_pcm_acc_n = 0;
    pthread_mutex_unlock(&g_enc_mu);
    g_speaking_abort = true;
    mc_hw_stream_close(false);
    if (g_connected) (void)ws_send_text("{\"type\":\"abort\"}");
    set_state(MC_AI_READY, "直接说话");
    return 0;
}

void mc_ai_set_quiz_mode(bool on) {
    g_quiz_mode = on;
}
#else
/* Host simulation stub when compiled without OpenSSL/Opus */
int  mc_ai_init(const McAiConfig *cfg) {
    memset(&g_st, 0, sizeof(g_st));
    if (cfg) g_cfg = *cfg;
    set_state(MC_AI_READY, "直接说话");
    return 0;
}
void mc_ai_shutdown(void) {}
int  mc_ai_connect(void) { set_state(MC_AI_READY, "直接说话"); return 0; }
void mc_ai_connect_async(void) { set_state(MC_AI_READY, "直接说话"); }
bool mc_ai_is_connected(void) { return true; }
void mc_ai_disconnect(void) { set_state(MC_AI_IDLE, "没连网"); }
void mc_ai_set_quiz_mode(bool on) { (void)on; }
int  mc_ai_start_listen(void) { set_state(MC_AI_LISTENING, "我在听"); return 0; }
int  mc_ai_feed_pcm16k(const int16_t *p, size_t n) { (void)p; (void)n; return 0; }
int  mc_ai_stop_listen(void) { set_state(MC_AI_THINKING, "想一想"); return 0; }
int  mc_ai_abort(void) { set_state(MC_AI_READY, "直接说话"); return 0; }
#endif

void mc_ai_get_status(McAiStatus *out) {
    pthread_mutex_lock(&g_mu);
    *out = g_st;
    pthread_mutex_unlock(&g_mu);
}
