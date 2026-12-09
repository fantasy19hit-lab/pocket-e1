#!/bin/sh
# Pocket-E1 safe launcher for /userdata/system/SogouE1
# Zero partition flashing! Delete /userdata/system/SogouE1 anytime to restore factory Sogou app.

APP_DIR=/userdata/mc-e1
DATA_DIR=/mnt/sdcard/mc-e1
LOG="$DATA_DIR/boot.log"

mkdir -p "$APP_DIR" "$DATA_DIR/captures" 2>/dev/null
exec >>"$LOG" 2>&1
echo "=== mc-e1 boot $(date '+%F %T') ==="

export HOME=/userdata
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
export ALSA_CONFIG_PATH=/usr/share/alsa/alsa.conf
export MC_APP_DIR="$APP_DIR"
export MC_DATA_DIR="$DATA_DIR"

# 1. Initialize speaker, headphone, and 8-mic PDM bias (75% child-safe volume cap)
amixer -c 0 sset 'Master' 75% >/dev/null 2>&1 || amixer -c 0 cset name='Master Playback Volume' 75% >/dev/null 2>&1
for ctl in 'DAC LINEOUT Right' 'DAC LINEOUT Right Volume'; do amixer -c 0 sset "$ctl" 1 >/dev/null 2>&1 && break; done
for ctl in 'DAC HPMIX Left' 'DAC HPMIX Left Volume'; do amixer -c 0 sset "$ctl" 1 >/dev/null 2>&1 && break; done
for ctl in 'DAC HPMIX Right' 'DAC HPMIX Right Volume'; do amixer -c 0 sset "$ctl" 1 >/dev/null 2>&1 && break; done
for ctl in 'DAC HPOUT Left' 'DAC HPOUT Left Volume'; do amixer -c 0 sset "$ctl" 23 >/dev/null 2>&1 && break; done
for ctl in 'DAC HPOUT Right' 'DAC HPOUT Right Volume'; do amixer -c 0 sset "$ctl" 23 >/dev/null 2>&1 && break; done
amixer -c 0 sset 'ADC Main MICBIAS' On >/dev/null 2>&1
amixer -c 0 sset 'ADC MICBIAS1' on >/dev/null 2>&1
amixer -c 0 sset 'ADC MICBIAS2' on >/dev/null 2>&1
for n in 1 2 3 4 5 6 7 8; do amixer -c 0 cset numid=$n 3 >/dev/null 2>&1; done
for n in 33 34 35 36 37 38 39 40; do amixer -c 0 cset numid=$n 0 >/dev/null 2>&1; done

# 2. Clear residual motor / LED states
echo 0 > /proc/motor_vibr 2>/dev/null || true
echo 0 > /proc/leds_gpio 2>/dev/null || true
echo 0 > /proc/awled_enable 2>/dev/null || true

# 3. Ensure Wi-Fi stays up when home network is configured
if [ -f /data/cfg/wpa_supplicant.conf ]; then
    if ! /usr/sbin/wpa_cli -i wlan0 ping >/dev/null 2>&1; then
        /usr/sbin/wpa_supplicant -B -i wlan0 -c /data/cfg/wpa_supplicant.conf >/dev/null 2>&1 || true
    fi
    if ! ip -4 addr show wlan0 2>/dev/null | grep -q "inet "; then
        /sbin/udhcpc -i wlan0 -b -t 8 >/dev/null 2>&1 &
    fi
fi

# 4. Sync clock in background (E1 RTC resets to 2019; TLS cert check needs real date!)
(
    sleep 3
    /usr/sbin/ntpd -n -q -p ntp.aliyun.com -p pool.ntp.org >/dev/null 2>&1 || true
) &

# 5. One-shot official Wi-Fi pairing mode (user tapped "去官方配新网")
#    Deletes flag immediately so the very next reboot returns straight back to our companion!
if [ -f "$APP_DIR/.boot_factory_once" ]; then
    rm -f "$APP_DIR/.boot_factory_once"
    echo "ONE-SHOT: entering factory /usr/bin/SogouE1 once for Wi-Fi pairing"
    exec /usr/bin/SogouE1
fi

# 6. Crash-loop safety guard: 3 rapid crashes in one boot -> automatically fall back to factory SogouE1
CNT="$APP_DIR/.crash_cnt"
BIDF="$APP_DIR/.boot_id"
BID=$(cat /proc/sys/kernel/random/boot_id 2>/dev/null || echo 0)
OLD=$(cat "$BIDF" 2>/dev/null || echo "")
if [ "$BID" != "$OLD" ]; then
    echo 0 > "$CNT"
    echo "$BID" > "$BIDF"
fi
UP=$(cut -d. -f1 /proc/uptime 2>/dev/null || echo 0)
[ "$UP" -gt 120 ] && echo 0 > "$CNT"
N=$(cat "$CNT" 2>/dev/null || echo 0)
if [ "$N" -ge 3 ]; then
    echo "GUARD: 3 crashes detected, falling back to factory /usr/bin/SogouE1"
    exec /usr/bin/SogouE1
fi
echo $((N + 1)) > "$CNT"

# 6. Launch Pocket-E1
if [ -x "$APP_DIR/bin/mc-e1" ]; then
    exec "$APP_DIR/bin/mc-e1"
else
    echo "ERROR: $APP_DIR/bin/mc-e1 missing, falling back to factory"
    exec /usr/bin/SogouE1
fi
