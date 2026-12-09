# Pocket-E1 DIY 改装与二次开发指南

这份指南面向想自己定制角色、扩展玩法、导入故事或折腾 AI 功能的开发者与家长。所有改动都可以在电脑上先跑 `make test` 和 `web_sim` 模拟器验证，满意后再编译推送到 E1 实机。

---

## 1. 定制你自己的像素奇兽（16×16）与电子宠物（24×24）

### 修改或替换 36 只奇兽
1. 打开 [`tools/gen_assets.py`](../tools/gen_assets.py)，每只奇兽都是直观的 16×16 字符像素画 + 调色板字典，带有中英文名、所属世界（`0=森林谷`、`1=深海湾`、`2=星穹界`）、稀有度、LED 颜色和叫声特效类型。
2. 编辑像素画或名称后，重新生成 C 头文件与预览图集：
   ```bash
   python3 tools/gen_assets.py
   ```
   脚本会自动更新 `src/mc_sprites.h` 和 `docs/creatures_sheet.png`。

### 修改 6 只电子宠物
1. 打开 [`tools/gen_pet_sprites.py`](../tools/gen_pet_sprites.py)，调整 6 只宠物的 4 个成长阶段（蛋、幼年、成长、完全体）24×24 像素图。
2. 重新生成：
   ```bash
   python3 tools/gen_pet_sprites.py
   ```

### 新增汉字后重新烘焙内置字体（使用 OFL 开源字体）
固件主界面使用烘焙进二进制的位图字体 `src/mc_font.h`（24 / 28 / 36 px 三档，基于 SIL OFL-1.1 开源字体 **Noto Sans CJK SC Bold** 渲染），零运行时字体解析开销。如果你修改了中文文案或新增了角色名，只需准备好 OFL 开源字体（例如 `NotoSansCJKsc-Bold.otf`），在 macOS 上运行：

```bash
python3 tools/sync_font_chars.py
swift tools/gen_font.swift --font /path/to/NotoSansCJKsc-Bold.otf
```

> 故事列表和本地长文件名还会使用可选的外部全字库包 `assets/font_cjk24.bin`（约 7,900 字），同样使用 OFL 字体生成：`swift tools/gen_cjk_font_bin.swift --font /path/to/NotoSansCJKsc-Bold.otf`。请勿使用受系统协议限制的商业/操作系统自带字体重新分发字库。

---

## 2. 生成全套音效与定制语音包

### 合成 23 个程序化音效
```bash
make sfx
# 输出至 assets/sfx/*.wav（24 kHz 单声道 16-bit PCM）
```

### 生成 312 条语音提示
打开 [`tools/gen_voice.py`](../tools/gen_voice.py) 可以自由修改任何台词（欢迎语、奇兽登场台词、10 个侦探案件播报、宠物互动语音等），然后生成：

```bash
# 推荐：免费微软 Edge 神经网络音色
pip install edge-tts
python3 tools/gen_voice.py --engine edge

# 如果只改了几条语音，可以只重生成指定条目：
python3 tools/gen_voice.py --engine edge --only v_welcome,v_mob_00 --force

# macOS 无网环境离线生成：
python3 tools/gen_voice.py --engine macos
```

---

## 3. 往 E1 导入本地音乐、故事与有声书

搜狗 E1 自带约 26 GB 存储，非常适合当离线音乐与故事机：

- **导入本地故事**：把按专辑分类好的文件夹推到 `/mnt/sdcard/Stories/`（支持 MP3 / WAV）：
  ```bash
  adb push ./我的故事集 "/mnt/sdcard/Stories/"
  ```
- **导入本地音乐**：把歌单文件夹或音频文件推到 `/mnt/sdcard/Music/`（支持 MP3 / WAV / OGG / FLAC / M4A，文件名支持 `歌手 - 歌名.mp3` 自动拆分）：
  ```bash
  adb push ./轻音乐精选 "/mnt/sdcard/Music/"
  ```
- 推完后在设备上分别进入「听故事 → 绘本故事」或「电台与音乐 → 本地音乐」，即可按文件夹浏览、记住播放断点，并支持连接蓝牙音箱外放。

---

## 4. 自定义网络电台列表 (`radio.conf`)

出于合规与链接稳定性考虑，仓库不内置第三方广播电台直链。如需收听网络电台，请复制 [`config/radio.conf.example`](../config/radio.conf.example)，填入你有权收听的公开 HTTP/HTTPS MP3 或 HLS (`.m3u8`) 音频流地址，并推送到设备的 `/userdata/mc-e1/radio.conf` 即可（每行格式：`电台名|标签|音频流地址`）。

---

## 5. 可选进阶功能配置（默认关闭，不配也能离线畅玩）

所有可选外部配置都放在设备 `/userdata/mc-e1/`（对应本仓库 `config/*.conf.example` 模板），**请勿将真实密钥提交到 Git 仓库**：

### A. 8 麦雷达硬件校准 (`mic_cal.conf`)
参考 [`config/mic_cal.conf.example`](../config/mic_cal.conf.example)，如果不同批次的 E1 麦克风方位零点有偏差，可以先在设备上运行 `e1-radar-probe` 实测，再把角度偏移与静音阈值写入设备上的 `mic_cal.conf`。

### B. 可选 AI 语音伙伴 (`ai_voice.conf`)
参考 [`config/ai_voice.conf.example`](../config/ai_voice.conf.example)，填入你自己的兼容语音对话服务端点与凭证后推到设备。未配置时，AI 伙伴界面会友好提示离线状态，完全不影响其他 11 个本地应用。

### C. 自托管云端存档同步 (`sync.conf` + `server/sync_server.py`)
如果你像不少极客一样买了 2 台以上的 E1，想让不同设备或备份之间同步奇兽图鉴、宠物进度和学习星星：
1. 在你自己的树莓派、NAS 或云主机上运行轻量同步服务（需 `pip install aiohttp`；监听 `127.0.0.1` 并放在 Nginx / Caddy HTTPS 反向代理后）：
   ```bash
   E1_SYNC_TOKEN="replace-with-random-secret-at-least-16-chars" \
   E1_SYNC_DATA_DIR="./sync_data" \
   E1_SYNC_PORT=8769 \
   python3 server/sync_server.py
   ```
2. 参考 [`config/cloud_sync.conf.example`](../config/cloud_sync.conf.example) 填写服务器地址、设备 ID 与令牌，保存为设备上的 `/userdata/mc-e1/sync.conf` 即可在设置页一键同步/恢复。

---

## 6. 编译、实机部署与回滚完整流程

```bash
# 1. 本地跑通全部 6 套 C 单元测试
make test

# 2. Docker 交叉编译 ARM64 实机产物（自动校验 GLIBC <= 2.26）
make arm64

# 3. 确认 ADB 已识别设备
adb devices

# 4. 先预演检查，再正式推送二进制、音效与语音包到 /userdata（免刷机）
bash deploy/deploy_to_e1.sh
bash deploy/deploy_to_e1.sh --go
```

### 一键回退原厂系统
- **方法 1（机内操作）**：主界面长按 `MARK + STOP` 进入设置，选择切回原厂系统。
- **方法 2（电脑 ADB）**：运行 `bash deploy/deploy_to_e1.sh --rollback` 删除 `/userdata/system/SogouE1` 覆盖入口并重启设备，立刻恢复出厂状态。
