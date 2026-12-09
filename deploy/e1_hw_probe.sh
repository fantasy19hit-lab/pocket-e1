#!/usr/bin/env bash
# 10-minute E1 live hardware verification suite (ZERO system partition changes, ZERO factory override).
# Tests: (1) Full-color LED 0..6 + motor + key LED, (2) Speaker SFX quality, (3) Optional CED-Tiny offline speed & RAM, (4) 8-mic Acoustic Radar DOA.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MODEL_DIR="${E1_MODEL_DIR:-$ROOT/assets/model}"
ADB_PORT="${E1_ADB_PORT:-}"
SERIAL="${E1_SERIAL:-}"

detect_adb() {
    for p in 5038 5037; do
        local list cnt
        list="$(adb -P "$p" devices 2>/dev/null | awk 'NR>1 && $2=="device"{print $1}')"
        cnt="$(printf '%s\n' "$list" | sed '/^$/d' | wc -l | tr -d ' ')"
        if [ "$cnt" -eq 0 ]; then
            continue
        fi
        if [ -n "$SERIAL" ]; then
            if printf '%s\n' "$list" | grep -qx "$SERIAL"; then
                ADB_PORT="$p"
                return 0
            fi
            continue
        fi
        if [ "$cnt" -gt 1 ]; then
            echo "[!] 检测到多台在线 ADB 设备，请用 E1_SERIAL=<序列号> 指定目标 E1："
            printf '%s\n' "$list" | sed 's/^/    - /'
            exit 2
        fi
        ADB_PORT="$p"
        SERIAL="$(printf '%s\n' "$list" | head -n 1)"
        return 0
    done
    return 1
}

if [ -z "$ADB_PORT" ] || [ -z "$SERIAL" ]; then
    detect_adb || { echo "[!] 未检测到在线的搜狗 E1 ADB 设备，请插上 USB 线并确认已打开 ADB。"; exit 1; }
fi

ADB="adb -P $ADB_PORT -s $SERIAL"
if ! $ADB shell '[ -f /usr/bin/SogouE1 ] && [ -d /userdata ]' 2>/dev/null; then
    echo "[!] 目标设备 ($SERIAL) 未找到 /usr/bin/SogouE1 或 /userdata，已中止以防误操作非 E1 设备。"
    exit 3
fi
echo "=== 搜狗 E1 10 分钟硬件生死实测（纯临时目录，不动原厂系统）==="
echo "ADB 端口: $ADB_PORT  序列号: $SERIAL"

$ADB shell "mkdir -p /mnt/sdcard/mc-probe/sfx /mnt/sdcard/mc-probe/model"
$ADB push "$ROOT/build/e1-arm64/e1-radar-probe" /mnt/sdcard/mc-probe/e1-radar-probe >/dev/null
if [ -f "$MODEL_DIR/sherpa-onnx-offline-audio-tagging" ]; then
    $ADB push "$MODEL_DIR/sherpa-onnx-offline-audio-tagging" /mnt/sdcard/mc-probe/sherpa-onnx-offline-audio-tagging >/dev/null
    $ADB push "$MODEL_DIR/model.int8.onnx" /mnt/sdcard/mc-probe/model/model.int8.onnx >/dev/null
    [ -f "$MODEL_DIR/class_labels_indices.csv" ] && $ADB push "$MODEL_DIR/class_labels_indices.csv" /mnt/sdcard/mc-probe/model/class_labels_indices.csv >/dev/null
    $ADB shell "chmod +x /mnt/sdcard/mc-probe/sherpa-onnx-offline-audio-tagging"
fi
for f in sonar.wav titan.wav dragon.wav spark.wav chatter.wav hatch.wav; do
    [ -f "$ROOT/assets/sfx/$f" ] && $ADB push "$ROOT/assets/sfx/$f" "/mnt/sdcard/mc-probe/sfx/$f" >/dev/null
done
$ADB shell "chmod +x /mnt/sdcard/mc-probe/e1-radar-probe"

echo
echo "--- [1/4] 实测全彩呼吸灯色表 (0..6)、按键灯与振动马达 ---"
$ADB shell '
for c in 0 1 2 3 4 5 6; do
  echo "  LED color=$c (亮1秒，请观察笔顶颜色)"
  echo 180 > /proc/awled_pwm 2>/dev/null || true
  echo $c > /proc/awled_color 2>/dev/null || true
  echo 1 > /proc/awled_enable 2>/dev/null || true
  sleep 1
done
echo 0 > /proc/awled_enable 2>/dev/null || true
echo "  测试振动马达 0.25 秒..."
echo 1 > /proc/motor_vibr 2>/dev/null || true
sleep 0.25 2>/dev/null || sleep 1
echo 0 > /proc/motor_vibr 2>/dev/null || true
'

echo
echo "--- [2/4] 实测自带喇叭播放 8-bit 像素音效 ---"
$ADB shell '
for f in sonar.wav titan.wav spark.wav chatter.wav dragon.wav; do
  echo "  播放 $f ..."
  aplay -D hw:0,0 "/mnt/sdcard/mc-probe/sfx/$f" >/dev/null 2>&1 || aplay "/mnt/sdcard/mc-probe/sfx/$f" >/dev/null 2>&1 || true
done
'

echo
echo "--- [3/4] 实测可选离线 CED-Tiny (5.8MB INT8) 真机速度与内存 ---"
$ADB shell '
if [ -x /mnt/sdcard/mc-probe/sherpa-onnx-offline-audio-tagging ] && [ -f /mnt/sdcard/mc-probe/sfx/hatch.wav ]; then
  /mnt/sdcard/mc-probe/sherpa-onnx-offline-audio-tagging \
    --print-args=false --num-threads=2 --top-k=3 \
    --ced-model=/mnt/sdcard/mc-probe/model/model.int8.onnx \
    --labels=/mnt/sdcard/mc-probe/model/class_labels_indices.csv \
    /mnt/sdcard/mc-probe/sfx/hatch.wav 2>&1 | grep -E "AudioEvent|Elapsed|RTF|duration" || true
else
  echo "  (未放入可选 CED-Tiny 模型，跳过此项；程序默认支持纯 C 声纹离线分类)"
fi
'

echo
echo "--- [4/4] 实测 8 麦声源雷达（12 秒，请依次在笔的前、右、后、左拍手！）---"
$ADB shell 'ALSA_CONFIG_PATH=/usr/share/alsa/alsa.conf /mnt/sdcard/mc-probe/e1-radar-probe 12'

echo
echo "=== 实测结束！清理临时目录：执行 adb shell rm -rf /mnt/sdcard/mc-probe 即可 ==="
