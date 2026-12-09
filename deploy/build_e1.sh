#!/usr/bin/env bash
# Reproducible ARM64 Linux build for Sogou E1 (ZhiyinOS 1.2.3, glibc 2.26) with strict ELF symbol gate.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
mkdir -p build/e1-arm64

IMAGE_NAME="${E1_BUILD_IMAGE:-pocket-e1-build:bullseye}"
if ! docker image inspect "$IMAGE_NAME" >/dev/null 2>&1; then
    echo "[*] Building ARM64 cross-compile container ($IMAGE_NAME)..."
    docker build --platform=linux/arm64 -t "$IMAGE_NAME" -f deploy/Dockerfile.build deploy/
fi

COPYFILE_DISABLE=1 tar -cf - src tools tests | docker run --rm --platform=linux/arm64 -i "$IMAGE_NAME" sh -c '
set -e
mkdir -p /work && tar -C /work -xf - && cd /work
WRAP="-Wl,--wrap=exp -Wl,--wrap=log -Wl,--wrap=pow -Wl,--wrap=expf"

gcc -std=c11 -O2 -Wall -Wextra -Werror -DMC_ENABLE_AI \
  src/mc_main.c src/mc_ui.c src/mc_learn.c src/mc_media.c src/mc_dsp.c src/mc_storage.c src/mc_hw.c src/mc_ai.c \
  src/mc_pet.c src/mc_island.c src/mc_bt.c src/mc_cloud.c src/glibc_compat.c \
  /usr/lib/aarch64-linux-gnu/libopus.a \
  /usr/lib/aarch64-linux-gnu/libssl.a \
  /usr/lib/aarch64-linux-gnu/libcrypto.a \
  $WRAP -lasound -lpthread -ldl -lm \
  -o /work/mc-e1

gcc -std=c11 -O2 -Wall -Wextra -Werror \
  tools/e1_radar_probe.c src/mc_dsp.c src/mc_hw.c src/glibc_compat.c \
  $WRAP -lasound -lpthread -lm \
  -o /work/e1-radar-probe

for bin in /work/mc-e1 /work/e1-radar-probe; do
  echo "=== $(basename "$bin") ELF AUDIT ===" >&2
  readelf -d "$bin" | grep NEEDED >&2
  vers=$(readelf -V "$bin" | grep -oE "GLIBC_[0-9]+\.[0-9]+|ALSA_[0-9]+\.[0-9]+" | sort -u)
  echo "$vers" >&2
  if echo "$vers" | grep -qE "GLIBC_2\.(2[7-9]|[3-9][0-9])"; then
    echo "FATAL: $bin requires GLIBC > 2.26 (incompatible with Sogou E1)!" >&2
    exit 1
  fi
done
tar -C /work -cf - mc-e1 e1-radar-probe
' | tar -C build/e1-arm64 -xf -

ls -lh build/e1-arm64/
echo "[+] E1 ARM64 build passed strict GLIBC <= 2.26 gate!"
