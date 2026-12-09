# 搜狗 E1 硬件与 ZhiyinOS 1.2.3 工程笔记

本文档记录 **搜狗智能录音笔 E1** 在实机逆向与固件适配过程中验证过的硬件规格、驱动接口和踩坑细节，方便其他极客直接基于本仓库做二次开发或移植其他 Linux 掌机项目。

---

## 1. 硬件规格一览

| 子系统 | 实测参数 / 接口 | 说明 |
| :--- | :--- | :--- |
| **SoC** | Rockchip **RK3308** (4× ARM Cortex-A35, aarch64) | 无独立 GPU，纯 CPU 软渲染 320×320 足够流畅（20–30 FPS） |
| **系统** | ZhiyinOS 1.2.3（定制 Linux，**glibc 2.26**） | 根分区只读，用户可写数据在 `/userdata` 与 `/mnt/sdcard` |
| **屏幕** | 320×320 方形彩屏，`/dev/fb0` (32-bit `0xAARRGGBB`) | 直接 `mmap` 写帧缓冲，零 X11 / Wayland 开销 |
| **背光** | `/sys/class/backlight/backlight/brightness` | 先读取同目录 `max_brightness` 做等比例缩放（不同批次上限可能不同） |
| **触控** | Linux `evdev` 多点/单点触控事件节点 | 通过 `ABS_MT_POSITION_X/Y` 或 `ABS_X/Y` 映射至 320×320 |
| **物理按键** | 侧边 `REC` / `MARK` / `STOP` + 音量键 + 电源键 | 部分按键挂载在同一条 `adc-keys` 模拟电阻分压线上，需注意组合键读数 |
| **麦克风阵列** | **8 通道 PDM 阵列** (`hw:2,0`, 16 kHz) | 实测 8 通道可用 GCC-PHAT 做 360° 声源定向（DOA） |
| **扬声器 / 耳机** | ALSA 播放 (`24 kHz` 单声道插值到 `48 kHz` 立体声) | 硬件内建功放，软件端建议增加最大音量护耳上限（默认 80%） |
| **蓝牙音频** | BlueZ + **BlueALSA 1.3.1** | 支持扫描、配对、连接 A2DP 音箱/耳机并动态切换 ALSA PCM 路由 |
| **指示灯 & 马达** | `/proc/awled_color`、`/proc/awled_pwm`、`/proc/motor_vibr` | 7 色可调 LED + PWM 呼吸灯 + 短脉冲触觉震动 |
| **存储空间** | 约 26 GB 可用空间 (`/mnt/sdcard` + `/userdata`) | 可直接存放海量离线 MP3 故事、绘本与本地音乐 |

---

## 2. 零刷机启动机制与防变砖设计

搜狗 E1 原厂开机脚本会优先检查 `/userdata/system/SogouE1`（若存在且可执行则拉起用户态主程序），这使我们无需解锁 Bootloader 或刷写只读根分区：

1. **只改 `/userdata` 与 `/mnt/sdcard`**：所有程序与资源存放在 `/userdata/mc-e1/`，存档与录音在 `/mnt/sdcard/mc-e1/`，原厂 `/usr/bin/SogouE1` 完整保留。
2. **启动包装脚本 (`deploy/mc-launch.sh`)**：
   - 负责环境变量准备、日志轮转与异常退出计数；
   - 若自定义固件连续异常退出 **3 次**，自动写入安全标记并回退拉起原厂程序，防止屏幕黑屏变砖；
   - 在固件的「设置」界面里也提供一键退出回原厂系统的开关。

---

## 3. 五大实机踩坑与工程解法

### 坑 1：glibc 2.26 符号版本陷阱
现代 Linux 发行版（如 Debian Bullseye / Bookworm、Ubuntu 22.04+）默认交叉编译工具链携带 glibc 2.31+，编译出的 ELF 会悄悄引用 `pow@GLIBC_2.29`、`exp@GLIBC_2.29`、`log@GLIBC_2.29`、`fcntl64@GLIBC_2.28`、`stat64` 等新符号，放到 E1 上直接报 `version GLIBC_2.29 not found`。

- **解法**：
  - `deploy/build_e1.sh` 注入了 `glibc_compat.c` 链接器 `--wrap` 兼容层，并在编译结束时自动运行 `readelf -V` / `objdump` **硬门禁检查**：只要最终 ELF 出现任何 `GLIBC_2.27+` 符号，立即构建失败，绝不把坏包发到机器上。

### 坑 2：无联网冷启动时的 2019 年 RTC 时钟跳变
E1 电池耗尽或长时间关机重启后，在连上 Wi-Fi 同步 NTP 之前，系统时钟会回退到 `2019` 年左右。如果直接按 `now - last_ts` 计算电子宠物饥饿衰减或云端同步时间戳，会导致宠物瞬间饿晕或存档时间戳错乱。

- **解法**：
  - `src/mc_pet.c` 和 `src/mc_cloud.c` 均内置 **2019 RTC 时钟守卫**：检测到时间戳早于合理基线（如 2024 年）或发生反向跳变时，冻结离线衰减并拒绝覆盖云端新存档；单次离线结算亦设 48 小时上限。

### 坑 3：单线 `adc-keys` 组合键特性
E1 的多个功能键通过电阻分压接入同一个 ADC 通道，同时按下两个键时电压可能落入特定区间而非分别上报两个独立按键事件。

- **解法**：
  - 核心高频操作（切换模式、拍照/孵蛋、返回首页）全部优先支持单键 + 触屏手势；家长设置入口采用长按 `MARK + STOP` 3 秒的状态机防误触设计，并有独立单元测试覆盖。

### 坑 4：8 麦阵列声源定向（GCC-PHAT）
通过 `arecord -D hw:2,0 -c 8 -r 16000 -f S16_LE` 可采集 8 路同步 PCM。实机硬件存在通道排列与相位微差。

- **解法**：
  - `src/mc_dsp.c` 实现广义互相关相位变换（GCC-PHAT）声源定向，并支持通过 `config/mic_cal.conf` 配置通道顺序、角度零点偏移和静音门限；
  - 仓库附带独立的命令行实机诊断工具 `tools/e1_radar_probe.c`（随 `make arm64` 一并编译为 `e1-radar-probe`），可直接在设备终端实时打印各扇区能量与方位角。

### 坑 5：BlueALSA 1.3.1 输出切换与终端转义字符
通过 `bluetoothctl` 扫描设备时，输出夹杂 ANSI 颜色控制符以及大量无名 BLE 广播 MAC；连接 A2DP 后，需将 ALSA 输出设备切换至 `bluealsa:DEV=<MAC>,PROFILE=a2dp` 并在断开时自动平滑回落到本机扬声器。

- **解法**：
  - `src/mc_bt.c` 内置 ANSI 转义清洗器、无名设备过滤、已配对优先级排序以及异步状态机，并配有完整的离线单元测试 `tests/test_mc_bt.c`。

---

## 4. 音频资源格式约定

为保证 320×320 界面渲染与音频播放两不卡顿、且最小化存储占用：

- **提示音效 (`assets/sfx/*.wav`) & 语音包 (`assets/voice/*.wav`)**：统一使用 **24 kHz、单声道、16-bit PCM WAV**（无附加元数据头）。播放器底层在写入 ALSA 时做轻量化 2× 线性插值到 48 kHz 立体声。
- **用户本地故事 / 音乐**：直接放入存储卡的 `/mnt/sdcard/Stories`（支持子目录分层浏览，MP3 / WAV 均可）。
