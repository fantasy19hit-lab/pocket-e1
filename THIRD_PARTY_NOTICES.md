# Third-Party Notices

Pocket-E1 itself is licensed under the [MIT License](LICENSE). When building or distributing ARM64 binaries, the following open-source third-party components and assets are used:

---

## 1. Embedded Bitmap Font Glyphs — Noto Sans CJK SC (SIL OFL 1.1)

- **Origin**: [Google Noto CJK Fonts (`notofonts/noto-cjk`)](https://github.com/notofonts/noto-cjk) — `NotoSansCJKsc-Bold.otf`
- **Usage**: Rasterized into `src/mc_font.h` (24 / 28 / 36 px anti-aliased bitmaps) by `tools/gen_font.swift`.
- **License**: SIL Open Font License, Version 1.1 (OFL-1.1).
- **Copyright**: Copyright © 2014–2024 Adobe Systems Incorporated, Google LLC. All Rights Reserved. Noto is a trademark of Google LLC.
- Full OFL-1.1 license text included in this repository at [licenses/OFL-1.1-NotoCJK.txt](licenses/OFL-1.1-NotoCJK.txt).

---

## 2. OpenSSL 1.1.1 (Statically Linked in ARM64 Build)

- **Origin**: Debian Bullseye `libssl-dev` (`1.1.1w`)
- **Usage**: Optional TLS WebSocket/HTTPS client in `src/mc_ai.c` and `src/mc_cloud.c`.
- **License**: Dual OpenSSL License and original SSLeay License.
- **Required Acknowledgement**:
  - This product includes software developed by the OpenSSL Project for use in the OpenSSL Toolkit (http://www.openssl.org/).
  - This product includes cryptographic software written by Eric Young (eay@cryptsoft.com).

---

## 3. libopus (Statically Linked in ARM64 Build)

- **Origin**: [Xiph.Org Foundation — Opus Audio Codec](https://opus-codec.org/) (`libopus-dev`)
- **Usage**: Optional real-time voice codec in `src/mc_ai.c`.
- **License**: 3-Clause BSD License.
- **Copyright**: Copyright © 2001–2011 Xiph.Org, Skype Limited, Octasic, Jean-Marc Valin, Timothy B. Terriberry, CSIRO, Gregory Maxwell, Mark Borgerding, Erik de Castro Lopo.

---

## 4. Optional Runtime Dependency (Not Bundled in This Repository)

- **sherpa-onnx & CED-Tiny Audio Tagging Model**: If you choose to install the optional offline 527-class environmental sound classifier onto `/userdata/mc-e1/model/`, please comply with the Apache-2.0 license of [k2-fsa/sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx) and the license of the CED-Tiny model weights. Pocket-E1 runs fully without it using pure C acoustic DSP.

---

## 5. Non-Affiliation & Trademarks

Pocket-E1 is an independent community hobby project and is **not affiliated with, endorsed by, or sponsored by Sogou, Tencent, Rockchip, or any other hardware or software vendor**. All product names and trademarks (including "Sogou E1" and "ZhiyinOS") are used solely for hardware compatibility description and remain the property of their respective owners.
