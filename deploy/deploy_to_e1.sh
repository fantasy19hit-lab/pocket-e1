#!/usr/bin/env bash
# Zero-flash deployment for Pocket-E1 to /userdata/mc-e1 & /userdata/system/SogouE1.
# Defaults to --dry-run! Pass --go to install, or --rollback to restore factory SogouE1 immediately.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MODEL_DIR="${E1_MODEL_DIR:-$ROOT/assets/model}"
MODE="dry"
ADB_PORT="${E1_ADB_PORT:-}"
SERIAL="${E1_SERIAL:-}"

for arg in "$@"; do
    case "$arg" in
        --go) MODE="go" ;;
        --rollback) MODE="rollback" ;;
        --dry-run) MODE="dry" ;;
        *) echo "Usage: $0 [--dry-run | --go | --rollback]"; exit 2 ;;
    esac
done

detect_adb() {
    for p in 5037 5038; do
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
            echo "[!] 检测到多台在线 ADB 设备，为防止误写其他设备（如手机），请先通过环境变量指定 E1 序列号："
            printf '%s\n' "$list" | sed 's/^/    - /'
            echo "    用法示例: E1_SERIAL=<序列号> $0 --go"
            exit 2
        fi
        ADB_PORT="$p"
        SERIAL="$(printf '%s\n' "$list" | head -n 1)"
        return 0
    done
    return 1
}

detect_adb || { echo "[!] 未检测到在线的搜狗 E1 ADB 设备，请插上 USB 线并确认已打开 ADB。"; exit 1; }
ADB=(adb -P "$ADB_PORT" -s "$SERIAL")

# Verify target device really is a Sogou E1 before touching anything
if ! "${ADB[@]}" shell '[ -f /usr/bin/SogouE1 ] && [ -d /userdata ]' 2>/dev/null; then
    echo "[!] 目标设备 ($SERIAL) 上未找到 /usr/bin/SogouE1 或 /userdata，不像搜狗 E1，已中止操作以防误写其他设备！"
    exit 3
fi

if [ "$MODE" = "rollback" ]; then
    echo "=== 切回原厂搜狗录音笔系统 ==="
    "${ADB[@]}" shell "rm -f /userdata/system/SogouE1; killall mc-e1 2>/dev/null || true"
    echo "[+] 已删除覆盖入口，重启笔即可回到纯原厂知音 OS 1.2.3。"
    exit 0
fi

echo "=== Pocket-E1 零刷机部署（模式: ${MODE}）==="
echo "目标设备: $SERIAL (ADB 端口 $ADB_PORT)"
echo "改动范围: 仅写入 /userdata/mc-e1/、/mnt/sdcard/mc-e1/ 与可写入口 /userdata/system/SogouE1"
echo "安全保证: 绝不触碰 boot_a/b、system_a/b、uboot、trust、misc、GPT"

if [ ! -f "$ROOT/build/e1-arm64/mc-e1" ]; then
    echo "[!] 缺少实机程序 build/e1-arm64/mc-e1，请先运行: make arm64"
    exit 1
fi

if [ "$MODE" = "dry" ]; then
    echo "[*] 当前为预演模式（未写入设备）。确认部署请加参数: --go"
    exit 0
fi

"${ADB[@]}" shell "mkdir -p /userdata/mc-e1/bin /userdata/mc-e1/model /userdata/mc-e1/sfx /userdata/mc-e1/voice /mnt/sdcard/Stories /mnt/sdcard/Music /mnt/sdcard/mc-e1/captures /userdata/system"
"${ADB[@]}" push "$ROOT/build/e1-arm64/mc-e1" /userdata/mc-e1/bin/mc-e1.new >/dev/null
"${ADB[@]}" shell "chmod +x /userdata/mc-e1/bin/mc-e1.new && mv /userdata/mc-e1/bin/mc-e1.new /userdata/mc-e1/bin/mc-e1"

if [ -f "$ROOT/build/e1-arm64/e1-radar-probe" ]; then
    "${ADB[@]}" push "$ROOT/build/e1-arm64/e1-radar-probe" /userdata/mc-e1/bin/e1-radar-probe >/dev/null
    "${ADB[@]}" shell "chmod +x /userdata/mc-e1/bin/e1-radar-probe"
fi

# Optional offline 527-class audio tagger (sherpa-onnx CED-Tiny); falls back to pure C acoustic DSP if absent!
if [ -f "$MODEL_DIR/sherpa-onnx-offline-audio-tagging" ] && [ -f "$MODEL_DIR/model.int8.onnx" ]; then
    echo "[+] 推送可选离线环境音识别模型 (CED-Tiny)..."
    "${ADB[@]}" push "$MODEL_DIR/sherpa-onnx-offline-audio-tagging" /userdata/mc-e1/bin/sherpa-onnx-offline-audio-tagging >/dev/null
    "${ADB[@]}" push "$MODEL_DIR/model.int8.onnx" /userdata/mc-e1/model/model.int8.onnx >/dev/null
    [ -f "$MODEL_DIR/class_labels_indices.csv" ] && "${ADB[@]}" push "$MODEL_DIR/class_labels_indices.csv" /userdata/mc-e1/model/class_labels_indices.csv >/dev/null
    "${ADB[@]}" shell "chmod +x /userdata/mc-e1/bin/sherpa-onnx-offline-audio-tagging"
fi

if [ -d "$ROOT/assets/sfx" ] && ls "$ROOT"/assets/sfx/*.wav >/dev/null 2>&1; then
    echo "[+] 推送 8-bit 音效包..."
    TMP_SFX="$(mktemp /tmp/e1_sfx.XXXXXX.tar)"
    COPYFILE_DISABLE=1 tar -C "$ROOT/assets/sfx" -cf "$TMP_SFX" .
    "${ADB[@]}" push "$TMP_SFX" /userdata/mc-e1/sfx.tar >/dev/null
    rm -f "$TMP_SFX"
    "${ADB[@]}" shell "tar -xf /userdata/mc-e1/sfx.tar -C /userdata/mc-e1/sfx && rm -f /userdata/mc-e1/sfx.tar"
fi

if [ -d "$ROOT/assets/voice" ] && ls "$ROOT"/assets/voice/*.wav >/dev/null 2>&1; then
    VCNT="$(ls "$ROOT"/assets/voice/*.wav | wc -l | tr -d ' ')"
    echo "[+] 推送离线中文语音包 (${VCNT} 条 24kHz 单声道 WAV)..."
    TMP_VOICE="$(mktemp /tmp/e1_voice.XXXXXX.tar)"
    COPYFILE_DISABLE=1 tar -C "$ROOT/assets/voice" -cf "$TMP_VOICE" .
    "${ADB[@]}" push "$TMP_VOICE" /userdata/mc-e1/voice.tar >/dev/null
    rm -f "$TMP_VOICE"
    "${ADB[@]}" shell "rm -rf /userdata/mc-e1/voice.new && mkdir -p /userdata/mc-e1/voice.new && tar -xf /userdata/mc-e1/voice.tar -C /userdata/mc-e1/voice.new && rm -f /userdata/mc-e1/voice.tar && rm -rf /userdata/mc-e1/voice.old && mv /userdata/mc-e1/voice /userdata/mc-e1/voice.old && mv /userdata/mc-e1/voice.new /userdata/mc-e1/voice && rm -rf /userdata/mc-e1/voice.old"
fi

if [ -f "$ROOT/assets/font_cjk24.bin" ]; then
    echo "[+] 同步可选全量 GB2312 中文字库 (font_cjk24.bin)..."
    "${ADB[@]}" push "$ROOT/assets/font_cjk24.bin" /userdata/mc-e1/font_cjk24.bin >/dev/null
fi

# Install safe launcher with 3-crash auto-rollback guard
"${ADB[@]}" push "$ROOT/deploy/mc-launch.sh" /userdata/system/SogouE1 >/dev/null
"${ADB[@]}" shell "chmod +x /userdata/system/SogouE1 && echo 0 > /userdata/mc-e1/.crash_cnt"

echo "[+] 部署完成！拔线重启笔或执行 adb shell 'killall mc-e1 SogouE1' 即可进入 Pocket-E1。"
echo "[+] 随时回原厂：在笔上「设置 → 切回原厂系统」，或运行 $0 --rollback"
