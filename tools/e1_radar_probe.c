#define _POSIX_C_SOURCE 200809L
/* 10-minute E1 8-mic array direction-of-arrival live hardware probe.
 * Usage on E1: ./e1-radar-probe [seconds] [mic_cal.conf]
 */
#include "../src/mc_dsp.h"
#include "../src/mc_hw.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const char *sec_name(int s) {
    static const char *n[8] = { "FRONT(0)", "FR(45)", "RIGHT(90)", "BR(135)", "BACK(180)", "BL(225)", "LEFT(270)", "FL(315)" };
    return n[s & 7];
}

int main(int argc, char **argv) {
    int seconds = (argc >= 2) ? atoi(argv[1]) : 15;
    if (seconds < 3) seconds = 3;
    McMicConfig cfg;
    if (argc >= 3) mc_mic_config_load(&cfg, argv[2]);
    else mc_mic_config_default(&cfg);

    if (mc_hw_cap_open() != 0) {
        fprintf(stderr, "ERROR: failed to open 8ch PDM capture device (hw:2,0)\n");
        return 1;
    }

    printf("=== E1 8-Mic Acoustic Radar Probe (%d s) ===\n", seconds);
    printf("Clap or snap at FRONT, RIGHT, BACK, LEFT of the E1!\n\n");

    McRadarFrame rf;
    memset(&rf, 0, sizeof(rf));
    int32_t buf[1024 * 8];
    int total_blocks = (seconds * 48000) / 1024;
    for (int b = 0; b < total_blocks; b++) {
        int got = mc_hw_cap_read_8ch(buf, 1024);
        if (got <= 0) break;
        mc_doa_process_i32(buf, got, 48000, &cfg, &rf);
        if (rf.triggered || (b % 20 == 0)) {
            printf("[%04d] %s deg=%5.1f conf=%.2f dB=%5.1f stealth=%d | ch0..7: ",
                   b, rf.triggered ? sec_name(rf.sector) : "quiet     ",
                   rf.angle_deg, rf.confidence, rf.rms_db, rf.stealth_state);
            for (int c = 0; c < 8; c++) printf("%.3f ", rf.ch_rms[c]);
            printf("\n");
            fflush(stdout);
        }
    }
    mc_hw_cap_close();
    printf("Probe complete.\n");
    return 0;
}
