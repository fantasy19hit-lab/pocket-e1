# Pocket-E1

[![License: MIT](https://img.shields.io/badge/License-MIT-22c55e.svg)](LICENSE)
[![Language: C11](https://img.shields.io/badge/Core-Pure%20C11-38bdf8.svg)](src/)
[![Target: RK3308 ARM64](https://img.shields.io/badge/Hardware-Sogou%20E1%20RK3308-f59e0b.svg)](docs/HARDWARE.md)
[![Zero Flash](https://img.shields.io/badge/Install-Zero--Flash%20%2F%20Reversible-a855f7.svg)](docs/DIY_GUIDE.md)

> **Turn a discontinued ~¥150 Sogou E1 AI Recorder into a zero-flash open-source pocket console.**  
> Pure C11 Linux framebuffer engine (`320×320`) · 8-mic GCC-PHAT acoustic DSP · 36 original pixel creatures · 6 virtual pets · 2D island survival · voice-controlled arcade · phonics/math/hanzi games · Bluetooth A2DP & 25 GB offline audio player — plus a **zero-dependency desktop browser simulator** so you can try it without the hardware.

把停服后一百多块钱就能捡漏的 **搜狗 E1 智能录音笔**（四核 RK3308 ARM64、320×320 触控屏、8 麦环形阵列、26 GB 存储、Wi-Fi + 蓝牙、RGB 呼吸灯、线性马达），通过 **纯用户态免刷机方案** 改造成一台集 **电子宠物、声音孵蛋、像素小游戏、声波雷达、启蒙互动、离线故事机与蓝牙播放器** 于一体的开源口袋掌机。

不刷 Bootloader、不动内核、不改只读根分区；原厂备份保留在机身内部，随时一键还原，自带防变砖看门狗。

![Pocket-E1 UI Showcase](docs/showcase.png)

---

## 核心玩法一览

| 模块 | 玩法说明 | 硬件联动 |
| :--- | :--- | :--- |
| **桌面萌宠首页** | 6 只原创电子宠物（蛋→幼年→成长→完全体 4 阶段），喂饭、大餐、陪玩、清洁、治病、托管度假；学习赚星星换零食，断粮离家可通过答题接回 | 触屏互动 · 马达轻震 · 夜间自动盖被睡觉 |
| **声音孵蛋 & 36 只奇兽图鉴** | 对着麦克风拍手、唱歌、模仿动物或环境音，按 3 大主题世界（森林谷 / 深海湾 / 星穹界）孵化 36 只原创奇兽，含闪光变体与防驱逐 512 条收藏库，支持录自己的叫声做图鉴音效 | 8 麦阵列采样 · 声学特征/可选 CED-Tiny 识别 · RGB 呼吸灯 |
| **8 麦声波雷达 & 回声躲猫猫** | 实时 GCC-PHAT 声源定向（0°~360° 8 扇区热力图）；内置「回声躲猫猫」安静挑战，坚持 15 秒不惊动回声哨兵即可解锁传说奇兽 | 8 通道 PDM 原始阵列 (`hw:2,0`) · 红黄绿呼吸灯告警 |
| **声控飞飞** | 纯声音音量控制像素角色穿越障碍，分数越高解锁 4 款原创飞行皮肤（暖阳小鸡 / 火箭鸡 / 飞翼龙 / 紫晶飞龙） | 实时麦克风包络检测 |
| **海岛露营（2D 生存/建造）** | 12 张随机海岛地图，点击寻路、摇椰子、采石头、钓鱼/抓蟹节奏小游戏、生火烤鱼、搭木屋、造木筏通关；支持「荒岛生存」和「悠闲建造」双存档 | 触控寻路 · 震动反馈 · 学习空投补给 |
| **像素音符盒 & 电子木鱼** | 掉方块节奏音游（内置小星星、两只老虎、欢乐颂、茉莉花、小蜜蜂 5 首公有领域经典旋律）+ 自由音阶木琴 + 电子木鱼与颂钵，内置纯 C 实时音频合成器 | 低延迟 ALSA 音频合成 · 高频微震 |
| **英语 / 数学 / 识字小课堂** | 56 项自然拼读（4 阶渐进）、4 档口算（10 以内 / 20 进退位 / 比较找规律 / 乘除应用题）、84 字听音识字与组词填空；答对奖励宠物零食与海岛空投 | 触控 + 语音播报 + 可选离线/在线跟读 |
| **故事与科学侦探剧场** | 10 个原创科学逻辑小侦探互动案件 + 本地 25 GB 存储卡故事/绘本音频播放器（目录浏览、断点记忆、顺序/单曲循环） | 蓝牙音箱外放 · 锁屏省电播放 |
| **本地音乐 & 自定义电台** | 扫描 `/mnt/sdcard/Music/` 按文件夹分类播放本地音乐（进度条点按跳转、顺序/随机/单曲循环），并支持通过 `radio.conf` 添加用户自己有权收听的公开网络电台流；内置 Wi-Fi 扫描、4 档护眼亮度与音量护耳上限 | Wi-Fi · 蓝牙 A2DP (BlueALSA) |
| **可选 AI 语音伙伴 & 云端存档** | 独立模块，默认关闭且不绑定任何特定厂商；可按模板配置兼容的语音对话接口，或自建轻量 `server/sync_server.py` 跨设备同步进度 | 全双工音频 · 本机独立配置文件 |

---

## 100% 原创像素图鉴

本仓库全部角色、宠物、图标、AI 机器人头像与侦探故事均为纯原创代码绘制，可通过 `tools/` 下的 Python 脚本直接修改像素并重新生成 C 头文件。

### 36 只原创奇兽（森林谷 · 深海湾 · 星穹界）

![36 Original Creatures](docs/creatures_sheet.png)

### 6 只原创电子宠物（4 阶段成长）

![6 Original Virtual Pets](docs/pets_sheet.png)

---

## 快速上手

### 1. 没买硬件？30 秒在电脑浏览器里直接玩

浏览器模拟器运行与实机**完全相同的 C 引擎**，Python 端仅使用标准库，**零 `pip install` 依赖**：

```bash
git clone https://github.com/fantasy19hit-lab/pocket-e1.git
cd pocket-e1

# 编译本机模拟引擎动态库（macOS 生成 .dylib，Linux 生成 .so）
make sim

# 启动桌面模拟器，浏览器打开 http://127.0.0.1:8099
python3 web_sim/server.py
```

- 直接用鼠标点击或拖拽滑动 320×320 屏幕（首页左滑进入 12 宫格应用墙）
- 支持硬件三键与键盘快捷键：`Space` = REC、`M` = MARK、`Esc` = STOP
- 没有麦克风也能点右侧面板的「一键合成声纹」和「雷达方位脉冲」体验全部核心玩法
- 安全提示：浏览器模拟器默认仅监听本机 `127.0.0.1:8099`，上传接口不含鉴权，**请勿在公共或不可信网络上绑定 `0.0.0.0`**

### 2. 跑通主机端全套单元测试与 18 张界面预览

```bash
# 运行 6 套 C 单元测试（核心 DSP/图鉴、宠物生命周期、题库、海岛露营、蓝牙、云同步）
make test

# 离线渲染 18 张 320×320 实机界面预览图到 preview/
make previews
```

### 3. 生成音效与免费语音包（无需付费 Key）

```bash
# 1) 纯 Python 标准库合成 23 个 24 kHz 音效 WAV -> assets/sfx/
make sfx

# 2) 生成全部 312 条中文/拼读语音 WAV -> assets/voice/（任选一种引擎）
# 方式 A：免费微软 Edge 神经网络语音（推荐，需 pip install edge-tts 与 ffmpeg）
python3 tools/gen_voice.py --engine edge

# 方式 B：macOS 100% 离线原生语音（无需联网）
python3 tools/gen_voice.py --engine macos

# 方式 C：兼容 OpenAI /v1/audio/speech 接口
OPENAI_API_KEY=sk-... python3 tools/gen_voice.py --engine openai
```

### 4. 编译 ARM64 实机固件（Docker 一键交叉编译）

搜狗 E1 运行定制版 Linux（ZhiyinOS 1.2.3，**glibc 2.26**）。仓库内置了 `deploy/Dockerfile.build` 与严格符号校验脚本，编译产物自动通过 `GLIBC <= 2.26` 门禁检查，避免高版本 glibc 在实机上无法启动：

```bash
make arm64
# 输出：build/e1-arm64/mc-e1 与 build/e1-arm64/e1-radar-probe
```

### 5. 零刷机部署到搜狗 E1（随时可回退原厂）

通过 ADB 连接开启了调试的 E1（详见 [硬件逆向与系统笔记](docs/HARDWARE.md) 与 [DIY 改装与扩展指南](docs/DIY_GUIDE.md)）：

```bash
# 默认以预演模式检查连接与改动范围（不写设备）
bash deploy/deploy_to_e1.sh

# 确认无误后正式安装
bash deploy/deploy_to_e1.sh --go

# 随时一键恢复原厂系统
bash deploy/deploy_to_e1.sh --rollback
```

安全防变砖机制：
- 仅部署到可写的 `/userdata` 分区，**不修改系统只读根分区或内核**；
- `deploy/mc-launch.sh` 自带崩溃计数看门狗：若连续 3 次异常退出，自动回退启动原厂录音程序；
- 家长设置里按住 `MARK + STOP` 组合键，可随时切回原厂录音笔界面或清除自定义入口。

---

## 目录结构

```text
pocket-e1/
├── src/                  # 纯 C11 核心固件（`mc_` 为 Mini Console 缩写：UI、8麦DSP、萌宠、海岛、题库、蓝牙、媒体、AI接口）
├── tests/                # 6 套主机端 C 单元测试（-Wall -Wextra -Werror 零警告）
├── tools/                # 像素图/头像/字体/音效/免费TTS语音生成脚本
├── web_sim/              # 零依赖 Python + HTML5 桌面浏览器模拟器
├── deploy/               # ARM64 Docker 交叉编译、glibc 2.26 门禁、ADB 部署与防变砖启动脚本
├── config/               # 脱敏配置文件示例（自定义电台、AI 语音、云同步、8麦校准）
├── server/               # 可选轻量级自托管云存档同步服务端（Python）
├── docs/                 # 硬件笔记、DIY 指南、界面展示图与原创像素图集
├── licenses/             # 第三方开源字库许可（SIL OFL-1.1）
├── Makefile
├── THIRD_PARTY_NOTICES.md
├── SECURITY.md
├── CONTRIBUTING.md
└── LICENSE               # MIT
```

---

## 深入阅读

- [硬件逆向与 ZhiyinOS 1.2.3 踩坑笔记](docs/HARDWARE.md) — RK3308 硬件规格、glibc 2.26 符号兼容层、单线 `adc-keys` 驱动特性、8 麦 PDM 几何排列、LED/马达 `/proc` 节点与 2019 RTC 时钟保护。
- [DIY 改装与二次开发指南](docs/DIY_GUIDE.md) — 如何手绘自己的 16×16 奇兽与 24×24 宠物、重新烘焙 CJK 字体、往存储卡放本地 MP3 故事、配置可选 AI 伙伴与云端存档服务。

---

## 隐私、合规、安全与开源协议

- **开源协议**：本仓库全部源码、原创像素图集、音效与文案采用 [MIT License](LICENSE) 开源。
- **版权与第三方组件声明**：
  - 全部角色、宠物、UI 图标、AI 机器人头像与侦探小案均为纯原创；内置节奏旋律均为公有领域作品；
  - 嵌入式位图字库 `src/mc_font.h` 由 SIL OFL-1.1 开源字体 **Noto Sans CJK SC** 烘焙生成，ARM64 编译产物静态链接 OpenSSL 与 libopus，完整许可与致谢见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
- **儿童语音与数据隐私说明**：
  - 声音孵蛋与声纹模仿录制的短音频默认**仅保存在设备本地**（`/mnt/sdcard/mc-e1/captures/`），不向任何默认服务器上传；
  - AI 语音伙伴与自托管云同步功能默认全部关闭，仅在用户主动放入本机 `ai_voice.conf` / `sync.conf` 后启用（云同步仅备份文本存档进度，不上传录音文件）；随时可在设置中关闭 Wi-Fi 或删除本地录音目录保持 100% 离线使用。
  - 若自行部署 `server/sync_server.py`，请保持监听本机 `127.0.0.1` 并放在 HTTPS 反向代理（Nginx / Caddy）之后。
- **非官方与硬件风险声明**：
  - 本项目为社区个人开源兴趣项目，**与搜狗、腾讯、瑞芯微或任何厂商无任何隶属、合作或背书关系**；文中提及的品牌与型号名称仅作硬件兼容性描述，相关商标归各自权利人所有。
  - 虽然本方案采用免刷机用户态入口且内置 3 次崩溃自动回退机制，但对电子设备进行第三方软件改装仍可能影响原厂保修并存在不可预期的故障风险，操作前请自行做好备份并承担相应风险。
- **安全与贡献指南**：漏洞反馈请参考 [SECURITY.md](SECURITY.md)，参与贡献请先阅读 [CONTRIBUTING.md](CONTRIBUTING.md)。
