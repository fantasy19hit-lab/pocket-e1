#include "../src/mc_bt.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void assert_valid_utf8(const char *s) {
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        if (*p < 0x80u) {
            p++;
        } else if ((*p & 0xE0u) == 0xC0u) {
            assert((p[1] & 0xC0u) == 0x80u);
            p += 2;
        } else if ((*p & 0xF0u) == 0xE0u) {
            assert((p[1] & 0xC0u) == 0x80u);
            assert((p[2] & 0xC0u) == 0x80u);
            p += 3;
        } else if ((*p & 0xF8u) == 0xF0u) {
            assert((p[1] & 0xC0u) == 0x80u);
            assert((p[2] & 0xC0u) == 0x80u);
            assert((p[3] & 0xC0u) == 0x80u);
            p += 4;
        } else {
            assert(!"Invalid UTF-8 byte sequence");
        }
    }
}

static void test_mac_and_alsa_pcm(void) {
    char mac[24];
    assert(mc_bt_normalize_mac("02:11:22:33:44:55", mac));
    assert(strcmp(mac, "02:11:22:33:44:55") == 0);

    assert(mc_bt_normalize_mac("  aa-bb-cc-dd-ee-ff \n", mac));
    assert(strcmp(mac, "AA:BB:CC:DD:EE:FF") == 0);

    /* Reject invalid MACs and shell injection attempts */
    assert(!mc_bt_normalize_mac(NULL, mac));
    assert(!mc_bt_normalize_mac("", mac));
    assert(!mc_bt_normalize_mac("02:11:22:33:44", mac));
    assert(!mc_bt_normalize_mac("ZZ:11:22:33:44:55", mac));
    assert(!mc_bt_normalize_mac("02:11:22:33:44:55; rm -rf /", mac));
    assert(!mc_bt_normalize_mac("02:11:22:33:44:55$(id)", mac));

    char pcm[96];
    mc_bt_format_alsa_pcm("02:11:22:33:44:55", pcm, sizeof(pcm));
    assert(strcmp(pcm, "bluealsa:HCI=hci0,DEV=02:11:22:33:44:55,PROFILE=a2dp") == 0);
    /* Must NOT prepend plug: (verified parse error on E1 ALSA 20-bluealsa.conf) */
    assert(strncmp(pcm, "plug:", 5) != 0);

    mc_bt_format_alsa_pcm("invalid-mac", pcm, sizeof(pcm));
    assert(pcm[0] == '\0');
    printf("[PASS] test_mac_and_alsa_pcm\n");
}

static void test_ansi_strip_and_unnamed_filter(void) {
    const char *raw =
        "\x1b[0;94m[bluetooth]\x1b[0m# \r\x1b[K"
        "[\x1b[0;92mNEW\x1b[0m] Device 02:11:22:33:44:55 客厅蓝牙音箱\r\n"
        "\x1b]0;bluetoothctl\x07" "Device 11:22:33:44:55:66 卧室蓝牙音箱\n";
    char clean[256];
    size_t n = mc_bt_strip_ansi(raw, clean, sizeof(clean));
    assert(n > 0);
    assert_valid_utf8(clean);
    assert(strstr(clean, "\x1b") == NULL);
    assert(strstr(clean, "\r") == NULL);
    assert(strstr(clean, "Device 02:11:22:33:44:55 客厅蓝牙音箱") != NULL);
    assert(strstr(clean, "Device 11:22:33:44:55:66 卧室蓝牙音箱") != NULL);

    assert(mc_bt_is_unnamed_mac_name("02:00:00:00:00:01", ""));
    assert(mc_bt_is_unnamed_mac_name("02:00:00:00:00:01", "   "));
    assert(mc_bt_is_unnamed_mac_name("02:00:00:00:00:01", "02-00-00-00-00-01"));
    assert(mc_bt_is_unnamed_mac_name("02:00:00:00:00:01", "02:00:00:00:00:01"));
    assert(mc_bt_is_unnamed_mac_name("AA:BB:CC:DD:EE:FF", "02-00-00-00-00-02"));
    assert(!mc_bt_is_unnamed_mac_name("02:11:22:33:44:55", "客厅蓝牙音箱"));
    assert(!mc_bt_is_unnamed_mac_name("11:22:33:44:55:66", "书房便携音箱"));
    printf("[PASS] test_ansi_strip_and_unnamed_filter\n");
}

static void test_parse_devices_and_priority_sort(void) {
    /* Realistic E1 bluetoothctl output mixed with ANSI escapes, unnamed BLE MACs,
     * [CHG] noise lines, bulbs, speakers, and Chinese UTF-8 names */
    const char *devices_out =
        "\x1b[0;94m[bluetooth]\x1b[0m# devices\r\n"
        "Device 02:00:00:00:00:01 02-00-00-00-00-01\n"
        "Device 02:00:00:00:00:02 02-00-00-00-00-02\n"
        "Device 02:00:00:00:00:03 smart.lamp.01\n"
        "Device 02:00:00:00:00:04 ESP32\n"
        "[\x1b[0;93mCHG\x1b[0m] Device 02:00:00:00:00:03 RSSI: -80\n"
        "[\x1b[0;92mNEW\x1b[0m] Device 02:11:22:33:44:55 客厅蓝牙音箱\n"
        "Device 22:33:44:55:66:77 书房便携音箱\n"
        "Device AA:BB:CC:11:22:33 卧室蓝牙音箱\n"
        "Device 02:00:00:00:00:05 02-00-00-00-00-05\n";

    const char *paired_out =
        "Device AA:BB:CC:11:22:33 卧室蓝牙音箱\n"
        "Device DE:AD:BE:EF:00:01 客厅离线音箱\n";

    McBtDevice devs[MC_BT_MAX_DEVICES];
    int cnt = mc_bt_parse_devices_output(devices_out, paired_out, devs, MC_BT_MAX_DEVICES);
    /* Should filter all 3 unnamed MACs and keep 6 valid devices (2 paired + 4 scanned) */
    assert(cnt == 6);

    /* Apply live scan RSSI updates (both decimal and BlueZ hex+decimal formats) */
    const char *scan_log =
        "[\x1b[0;93mCHG\x1b[0m] Device 22:33:44:55:66:77 RSSI: -49\n"
        "[CHG] Device 02:11:22:33:44:55 RSSI: 0xffffffbe (-66)\n"
        "[CHG] Device AA:BB:CC:11:22:33 RSSI: -55\n";
    int rssi_hits = mc_bt_apply_scan_rssi(scan_log, devs, cnt);
    assert(rssi_hits == 3);
    mc_bt_sort_devices(devs, cnt);

    /* Paired devices MUST come first; stronger RSSI among paired comes first */
    assert(devs[0].paired && strcmp(devs[0].mac, "AA:BB:CC:11:22:33") == 0);
    assert(devs[0].rssi == -55);
    assert(devs[1].paired && strcmp(devs[1].mac, "DE:AD:BE:EF:00:01") == 0);
    assert(strcmp(devs[1].name, "客厅离线音箱") == 0);

    /* Next come unpaired audio devices sorted by RSSI (-49 before -66) */
    assert(!devs[2].paired && devs[2].is_audio && strcmp(devs[2].mac, "22:33:44:55:66:77") == 0);
    assert(devs[2].rssi == -49);
    assert(!devs[3].paired && devs[3].is_audio && strcmp(devs[3].mac, "02:11:22:33:44:55") == 0);
    assert(devs[3].rssi == -66);

    /* Non-audio named devices come last */
    assert(!devs[4].is_audio && !devs[5].is_audio);

    /* Verify unnamed MAC devices never leaked into output */
    for (int i = 0; i < cnt; i++) {
        assert(strcmp(devs[i].mac, "02:00:00:00:00:01") != 0);
        assert(strcmp(devs[i].mac, "02:00:00:00:00:02") != 0);
        assert(strcmp(devs[i].mac, "02:00:00:00:00:05") != 0);
        assert_valid_utf8(devs[i].name);
    }

    /* Stress test: 25 IoT bulbs + 1 speaker + 1 paired speaker -> speakers MUST survive 16-cap */
    char crowded[4096];
    size_t off = 0;
    for (int i = 0; i < 25; i++) {
        off += (size_t)snprintf(crowded + off, sizeof(crowded) - off,
                                "Device 02:00:00:33:00:%02X smart.lamp.01\n", i);
    }
    snprintf(crowded + off, sizeof(crowded) - off, "Device 02:11:22:33:44:55 客厅蓝牙音箱\n");
    int ccnt = mc_bt_parse_devices_output(crowded, "Device AA:BB:CC:11:22:33 卧室蓝牙音箱\n",
                                          devs, MC_BT_MAX_DEVICES);
    assert(ccnt == MC_BT_MAX_DEVICES);
    assert(strcmp(devs[0].mac, "AA:BB:CC:11:22:33") == 0);
    assert(strcmp(devs[1].mac, "02:11:22:33:44:55") == 0);

    printf("[PASS] test_parse_devices_and_priority_sort\n");
}

static void test_parse_device_info(void) {
    /* Real E1 info capture #1: 客厅蓝牙音箱 (Class 0x00340404 + Icon audio-card) */
    const char *info_spk =
        "Device 02:11:22:33:44:55 (public)\n"
        "\tName: 客厅蓝牙音箱\n"
        "\tAlias: 客厅蓝牙音箱\n"
        "\tClass: 0x00340404\n"
        "\tIcon: audio-card\n"
        "\tPaired: yes\n"
        "\tTrusted: yes\n"
        "\tBlocked: no\n"
        "\tConnected: yes\n"
        "\tRSSI: -54\n";
    McBtDevice d1;
    memset(&d1, 0, sizeof(d1));
    d1.rssi = MC_BT_RSSI_UNKNOWN;
    assert(mc_bt_parse_device_info(info_spk, &d1));
    assert(strcmp(d1.mac, "02:11:22:33:44:55") == 0);
    assert(strcmp(d1.name, "客厅蓝牙音箱") == 0);
    assert(d1.paired);
    assert(d1.connected);
    assert(d1.is_audio);
    assert(d1.rssi == -54);

    /* Info capture #2: Desktop computer advertising Audio Sink 0000110b */
    const char *info_sink =
        "Device 02:AA:BB:CC:DD:EE (public)\n"
        "\tName: DemoPC\n"
        "\tClass: 0x002e410c\n"
        "\tIcon: computer\n"
        "\tPaired: no\n"
        "\tConnected: no\n"
        "\tUUID: Audio Sink                (0000110b-0000-1000-8000-00805f9b34fb)\n";
    McBtDevice d2;
    memset(&d2, 0, sizeof(d2));
    d2.rssi = MC_BT_RSSI_UNKNOWN;
    assert(mc_bt_parse_device_info(info_sink, &d2));
    assert(d2.is_audio);
    assert(!d2.paired && !d2.connected);

    /* Real E1 info capture #3: yeelink BLE bulb (NOT audio) */
    const char *info_bulb =
        "Device 02:00:00:00:00:03 (public)\n"
        "\tName: yeelink.light.ml1\n"
        "\tPaired: no\n"
        "\tConnected: no\n"
        "\tServiceData Key: 0000fe95-0000-1000-8000-00805f9b34fb\n";
    McBtDevice d3;
    memset(&d3, 0, sizeof(d3));
    d3.rssi = MC_BT_RSSI_UNKNOWN;
    assert(mc_bt_parse_device_info(info_bulb, &d3));
    assert(!d3.is_audio);
    assert(d3.rssi == MC_BT_RSSI_UNKNOWN);

    printf("[PASS] test_parse_device_info\n");
}

static void test_conf_persistence(void) {
    char path[128];
    snprintf(path, sizeof(path), "/tmp/test_mc_bt_%ld.conf", (long)getpid());
    unlink(path);

    bool en = true;
    char mac[24] = "dirty";
    char name[64] = "dirty";
    assert(mc_bt_conf_load(path, &en, mac, sizeof(mac), name, sizeof(name)) == -1);
    assert(!en && mac[0] == '\0' && name[0] == '\0');

    assert(mc_bt_conf_save(path, true, "02-11-22-33-44-55", "客厅蓝牙音箱\n恶意注入") == 0);
    assert(mc_bt_conf_load(path, &en, mac, sizeof(mac), name, sizeof(name)) == 0);
    assert(en == true);
    assert(strcmp(mac, "02:11:22:33:44:55") == 0);
    assert(strcmp(name, "客厅蓝牙音箱 恶意注入") == 0);

    assert(mc_bt_conf_save(path, false, "", "") == 0);
    assert(mc_bt_conf_load(path, &en, mac, sizeof(mac), name, sizeof(name)) == 0);
    assert(en == false);
    assert(mac[0] == '\0' && name[0] == '\0');

    unlink(path);
    printf("[PASS] test_conf_persistence\n");
}

static void test_state_machine_and_route_seq(void) {
    char path[128];
    snprintf(path, sizeof(path), "/tmp/test_mc_bt_sm_%ld.conf", (long)getpid());
    unlink(path);

    assert(mc_bt_init(path) == 0);

    McBtStatus st;
    char pcm[96];
    uint32_t seq0 = 999;

    /* Initially OFF -> built-in speaker (empty PCM) */
    mc_bt_get_status(&st);
    assert(!st.enabled && !st.connected && st.alsa_pcm[0] == '\0');
    assert(!mc_bt_get_active_pcm(pcm, sizeof(pcm), &seq0));
    assert(pcm[0] == '\0' && seq0 == 0);

    /* Turn ON & scan */
    mc_bt_set_enabled(true);
    mc_bt_get_status(&st);
    assert(st.enabled);
    assert(st.device_count >= 2);

    mc_bt_start_scan();
    mc_bt_get_status(&st);
    assert(st.device_count >= 4);
    assert(st.devices[0].paired); /* paired devices remain on top */

    /* Connect to speaker -> activates bluealsa PCM & increments route_seq */
    mc_bt_connect("02:11:22:33:44:55");
    uint32_t seq1 = 0;
    assert(mc_bt_get_active_pcm(pcm, sizeof(pcm), &seq1));
    assert(strcmp(pcm, "bluealsa:HCI=hci0,DEV=02:11:22:33:44:55,PROFILE=a2dp") == 0);
    assert(seq1 == seq0 + 1);
    mc_bt_get_status(&st);
    assert(st.connected);
    assert(strcmp(st.connected_mac, "02:11:22:33:44:55") == 0);
    assert(strcmp(st.connected_name, "客厅蓝牙音箱") == 0);
    assert(st.devices[0].connected && strcmp(st.devices[0].mac, "02:11:22:33:44:55") == 0);
    assert_valid_utf8(st.status_msg);

    /* Disconnect -> clears PCM & increments route_seq for instant speaker fallback */
    mc_bt_disconnect();
    uint32_t seq2 = 0;
    assert(!mc_bt_get_active_pcm(pcm, sizeof(pcm), &seq2));
    assert(pcm[0] == '\0');
    assert(seq2 == seq1 + 1);

    /* Connect to another speaker, then simulate sudden PCM fatal write error (speaker powered off) */
    mc_bt_connect("22:33:44:55:66:77");
    uint32_t seq3 = 0;
    assert(mc_bt_get_active_pcm(pcm, sizeof(pcm), &seq3));
    assert(strcmp(pcm, "bluealsa:HCI=hci0,DEV=22:33:44:55:66:77,PROFILE=a2dp") == 0);
    assert(seq3 == seq2 + 1);

    mc_bt_notify_pcm_error();
    uint32_t seq4 = 0;
    assert(!mc_bt_get_active_pcm(pcm, sizeof(pcm), &seq4));
    assert(pcm[0] == '\0');
    assert(seq4 == seq3 + 1);

    /* Reconnect & reboot persistence check */
    mc_bt_connect("02:11:22:33:44:55");
    mc_bt_shutdown();

    /* Re-init from same bt.conf -> must restore enabled=true and auto-reconnect last_mac! */
    assert(mc_bt_init(path) == 0);
    uint32_t seq_boot = 0;
    assert(mc_bt_get_active_pcm(pcm, sizeof(pcm), &seq_boot));
    assert(strcmp(pcm, "bluealsa:HCI=hci0,DEV=02:11:22:33:44:55,PROFILE=a2dp") == 0);
    assert(seq_boot >= 1);

    /* Turning Bluetooth OFF while connected immediately falls back to built-in speaker */
    mc_bt_set_enabled(false);
    uint32_t seq_off = 0;
    assert(!mc_bt_get_active_pcm(pcm, sizeof(pcm), &seq_off));
    assert(pcm[0] == '\0');
    assert(seq_off == seq_boot + 1);

    /* Turn back ON, connect, then forget active device -> clears route & removes device */
    mc_bt_set_enabled(true);
    mc_bt_connect("AA:BB:CC:11:22:33");
    uint32_t seq_before_forget = 0;
    assert(mc_bt_get_active_pcm(pcm, sizeof(pcm), &seq_before_forget));
    mc_bt_forget("AA:BB:CC:11:22:33");
    uint32_t seq_after_forget = 0;
    assert(!mc_bt_get_active_pcm(pcm, sizeof(pcm), &seq_after_forget));
    assert(seq_after_forget == seq_before_forget + 1);

    mc_bt_shutdown();
    unlink(path);
    printf("[PASS] test_state_machine_and_route_seq\n");
}

int main(void) {
    test_mac_and_alsa_pcm();
    test_ansi_strip_and_unnamed_filter();
    test_parse_devices_and_priority_sort();
    test_parse_device_info();
    test_conf_persistence();
    test_state_machine_and_route_seq();
    printf("ALL mc_bt TESTS PASSED!\n");
    return 0;
}
