#ifndef MC_CLOUD_H
#define MC_CLOUD_H

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* --------------------------------------------------------------------------
 * Sogou E1 Cloud Progress Backup & Restore Module (C11, non-blocking)
 *
 * Syncs local text archives in <data_dir>:
 *   - stats.conf
 *   - collection.tsv
 *   - story_history.tsv
 *   - pet.conf
 *   - island.conf
 *
 * Config loaded from /userdata/mc-e1/sync.conf (0600, never logs token):
 *   url=https://your-sync-server.example.com/e1/snapshot
 *   device=my-e1-device-01
 *   token=<bearer_token>
 *   ca_file=/etc/sogou/roots.pem
 * -------------------------------------------------------------------------- */

#define MC_CLOUD_MIN_VALID_EPOCH 1735689600LL  /* 2025-01-01 00:00:00 UTC */
#define MC_CLOUD_THROTTLE_SEC    300           /* 5 minutes between auto backups */
#define MC_CLOUD_MAX_JSON_BYTES  (256 * 1024)  /* 256 KB snapshot hard cap */
#define MC_CLOUD_TIMEOUT_SEC     8
#define MC_CLOUD_ARCHIVE_COUNT   5

typedef enum {
    MC_CLOUD_IDLE = 0,
    MC_CLOUD_UNCONFIGURED,
    MC_CLOUD_BACKING_UP,
    MC_CLOUD_BACKUP_OK,
    MC_CLOUD_RESTORING,
    MC_CLOUD_RESTORE_OK,
    MC_CLOUD_OFFLINE,
    MC_CLOUD_ERROR,
} McCloudState;

typedef struct {
    McCloudState state;
    bool         configured;
    bool         busy;
    int64_t      last_backup_epoch;    /* 0 if not yet backed up */
    int64_t      last_restore_epoch;   /* 0 if not yet restored */
    int          last_http_status;     /* 0 if transport/network failed */
    int          last_file_count;      /* files backed up or restored */
    uint32_t     backup_seq;           /* increments on each successful backup */
    uint32_t     restored_seq;         /* increments on restore -> main loop reloads archives */
    char         status_msg[96];       /* concise Chinese status for parent settings UI */
    char         last_backup_text[48]; /* e.g. "12-06 11:20" or "尚未备份" */
} McCloudStatus;

/* Optional custom HTTP transport hook (returns 0 on HTTP response, -1 on network error).
 * On success, caller owns *out_resp_body (allocated with malloc) if non-NULL. */
typedef int (*McCloudTransportFn)(const char *method,
                                  const char *url,
                                  const char *token,
                                  const char *ca_file,
                                  const char *req_body,
                                  size_t req_len,
                                  int *out_http_status,
                                  char **out_resp_body,
                                  size_t *out_resp_len,
                                  void *user);

/* Optional time source hook (returns Unix epoch seconds; defaults to time(NULL)). */
typedef int64_t (*McCloudTimeFn)(void *user);

typedef struct {
    pthread_mutex_t    mu;
    bool               mu_inited;

    char               conf_path[256];
    char               data_dir[256];
    char               url[256];
    char               device[64];
    char               token[256];
    char               ca_file[256];
    bool               configured;

    pthread_t          worker_th;
    bool               worker_spawned;
    bool               worker_busy;
    bool               worker_done;
    int64_t            last_attempt_epoch;

    McCloudStatus      status;

    McCloudTransportFn transport_fn;
    void              *transport_user;
    McCloudTimeFn      time_fn;
    void              *time_user;
} McCloudSync;

/* Initialize module and load /userdata/mc-e1/sync.conf (returns true if configured). */
bool mc_cloud_init(McCloudSync *st, const char *conf_path, const char *data_dir);

/* Wait for any active worker thread, wipe in-memory token, and release mutex. */
void mc_cloud_shutdown(McCloudSync *st);

/* Trigger non-blocking background PUT backup.
 * - Throttled to >= 5 minutes unless force == true.
 * - Enforces clock guard (time > 1735689600); unsynced clock silently skips without UI block.
 * Returns true if a background worker was launched. */
bool mc_cloud_request_backup(McCloudSync *st, bool force);

/* Trigger non-blocking background GET restore (manual parent settings action).
 * Downloads snapshot, verifies JSON integrity, saves local *.bak copies, atomically
 * renames *.tmp -> target files, and increments status.restored_seq.
 * Returns true if a background worker was launched. */
bool mc_cloud_request_restore(McCloudSync *st);

/* Thread-safe copy of current status & concise Chinese UI text. */
void mc_cloud_get_status(const McCloudSync *st, McCloudStatus *out);

/* Join any finished or in-flight worker thread (for tests or clean exit). */
void mc_cloud_wait_idle(McCloudSync *st);

/* Test / integration hooks. */
void mc_cloud_set_transport(McCloudSync *st, McCloudTransportFn fn, void *user);
void mc_cloud_set_time_fn(McCloudSync *st, McCloudTimeFn fn, void *user);

/* Standalone archive JSON pack / atomic restore helpers. */
bool mc_cloud_pack_dir_json(const char *data_dir,
                            const char *device,
                            int64_t updated_at,
                            char **out_json,
                            size_t *out_len,
                            int *out_file_count);

bool mc_cloud_restore_from_json(const char *data_dir,
                                const char *json,
                                size_t json_len,
                                int *out_file_count);

#endif /* MC_CLOUD_H */
