#ifndef MC_BT_H
#define MC_BT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define MC_BT_MAX_DEVICES   16
#define MC_BT_SCAN_SEC      12
#define MC_BT_RSSI_UNKNOWN  (-127)
#define MC_BT_DEFAULT_CONF  "/userdata/mc-e1/bt.conf"

typedef struct {
    char mac[24];      /* Normalized uppercase "XX:XX:XX:XX:XX:XX" */
    char name[64];     /* UTF-8 display name */
    bool paired;
    bool connected;
    bool is_audio;     /* A2DP Audio Sink / audio-card / headset / CoD Audio */
    int  rssi;         /* Signal strength in dBm, or MC_BT_RSSI_UNKNOWN */
} McBtDevice;

typedef struct {
    bool       enabled;
    bool       scanning;
    bool       busy;
    bool       connected;
    char       connected_mac[24];
    char       connected_name[64];
    char       alsa_pcm[96];     /* "bluealsa:HCI=hci0,DEV=XX:XX:XX:XX:XX:XX,PROFILE=a2dp" or "" */
    char       status_msg[64];   /* Concise Chinese status message for UI */
    int        device_count;
    McBtDevice devices[MC_BT_MAX_DEVICES];
    uint32_t   route_seq;        /* Increments whenever active ALSA output route changes */
} McBtStatus;

/* =========================================================================
 * Lifecycle & Non-Blocking Control API (safe to call from 320x320 UI loop)
 * ========================================================================= */

/* Initializes BT manager, loads persisted conf_path (NULL -> MC_BT_DEFAULT_CONF),
 * and starts background worker thread. Never blocks UI. Returns 0 on success. */
int  mc_bt_init(const char *conf_path);

/* Stops scanning, terminates background worker cleanly, and releases resources. */
void mc_bt_shutdown(void);

/* Enables or disables Bluetooth stack asynchronously & persists preference.
 * When turned OFF while connected, immediately clears alsa_pcm & bumps route_seq
 * so audio falls back to the built-in speaker without waiting for Bluetooth teardown. */
void mc_bt_set_enabled(bool on);

/* Starts an async ~12s discovery scan (BR/EDR-first to avoid BLE smart-home noise)
 * that periodically refreshes the visible device list and auto-stops to save power. */
void mc_bt_start_scan(void);

/* Requests early stop of any ongoing discovery scan. */
void mc_bt_stop_scan(void);

/* Pairs (if needed), trusts, connects, verifies BlueALSA A2DP transport readiness,
 * and activates the A2DP ALSA route asynchronously. */
void mc_bt_connect(const char *mac);

/* Immediately clears alsa_pcm & bumps route_seq to fall back to built-in speaker,
 * then disconnects the active Bluetooth link in the background. */
void mc_bt_disconnect(void);

/* Unpairs and removes the device (disconnecting first if currently active). */
void mc_bt_forget(const char *mac);

/* Called by mc_hw.c audio mixer when writing to the active bluealsa PCM hits a
 * fatal error (e.g. -ENODEV/-EIO on speaker power-off). Immediately clears alsa_pcm
 * and increments route_seq for seamless fallback to the built-in speaker. */
void mc_bt_notify_pcm_error(void);

/* Thread-safe status snapshot for UI rendering. */
void mc_bt_get_status(McBtStatus *out);

/* Ultra-lightweight thread-safe audio route query for mc_hw.c mixer loop.
 * Writes active bluealsa PCM string (or "" for built-in speaker) into out_pcm,
 * writes current route_seq into *out_seq (if non-NULL), and returns true iff
 * Bluetooth A2DP output is currently active. */
bool mc_bt_get_active_pcm(char *out_pcm, size_t n, uint32_t *out_seq);

/* =========================================================================
 * Pure Parsing, Filtering, Sorting & Persistence Helpers (fully unit-testable)
 * ========================================================================= */

/* Validates and normalizes MAC address to uppercase "XX:XX:XX:XX:XX:XX".
 * Accepts ':' or '-' separators. Rejects any invalid/injection characters. */
bool   mc_bt_normalize_mac(const char *in, char out_mac[24]);

/* Formats the verified E1 BlueALSA 1.3.1 ALSA PCM string:
 *   "bluealsa:HCI=hci0,DEV=XX:XX:XX:XX:XX:XX,PROFILE=a2dp"
 * Writes "" if mac is NULL or invalid. */
void   mc_bt_format_alsa_pcm(const char *mac, char *out_pcm, size_t out_sz);

/* Strips ANSI CSI/OSC escape sequences and control chars while preserving UTF-8. */
size_t mc_bt_strip_ansi(const char *in, char *out, size_t out_sz);

/* Returns true if name is empty or merely a raw MAC placeholder like "02-00-00-00-00-01". */
bool   mc_bt_is_unnamed_mac_name(const char *mac, const char *name);

/* Parses `bluetoothctl devices` and optional `bluetoothctl paired-devices` output,
 * strips ANSI codes, filters unnamed unpaired noise devices, deduplicates, marks
 * paired devices, and sorts paired/audio devices to the front. */
int    mc_bt_parse_devices_output(const char *devices_out, const char *paired_out,
                                  McBtDevice *out_devs, int max_devs);

/* Parses `bluetoothctl info <MAC>` output into an existing McBtDevice entry
 * (updating name, paired, connected, is_audio, and rssi when present). */
bool   mc_bt_parse_device_info(const char *info_out, McBtDevice *dev);

/* Extracts RSSI updates from live `bluetoothctl` scan stream into matching devices. */
int    mc_bt_apply_scan_rssi(const char *scan_log, McBtDevice *devs, int count);

/* Deterministic priority sort:
 *   1. connected  2. paired  3. is_audio  4. stronger RSSI  5. name/MAC order */
void   mc_bt_sort_devices(McBtDevice *devs, int count);

/* Loads/saves bt.conf key=value persistence file (atomic temp+rename on save). */
int    mc_bt_conf_load(const char *conf_path, bool *out_enabled,
                       char *out_mac, size_t mac_sz,
                       char *out_name, size_t name_sz);
int    mc_bt_conf_save(const char *conf_path, bool enabled,
                       const char *mac, const char *name);

#endif /* MC_BT_H */
