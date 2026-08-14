# reTerminal AI Terminal (小墨终端)

基于 **ESP32-S3 + 7.5" 墨水屏**（Seeed reTerminal E1001）的 AI 桌面终端。
**服务器端渲染架构**：所有文本/排版/UI 由服务端 PIL 渲染成 1-bit 位图，固件只做 `drawImage` 直显——彻底规避 ESP32 中文渲染难题，UI 迭代零 OTA。

支持语音对话（PDM 麦克风 → STT → LLM → TTS）、待机信息看板（时钟局部刷新 / 天气 / OpenCode Go 用量）、阅读模式（横竖屏）、壁纸循环、双分区 OTA 网络升级。

## ✨ 特性

| 模块 | 说明 |
|------|------|
| 🖥️ 服务器端渲染 | 800×480 1-bit 位图（GxEPD2 native），Noto Sans CJK / Inter 排版，中文无豆腐块 |
| 🗣️ 语音对话 | PDM 数字麦克风录音（AC-RMS VAD + 自动增益）→ STT → LLM → TTS 全链路 |
| ⏰ 待机看板 | 大时钟**每分钟局部刷新 0.4s**（区域与整帧逐像素对齐），天气/待办每 5min 整屏刷新；右上角 OpenCode Go 订阅用量卡片（5h/周/月 三窗口进度条） |
| 📖 阅读模式 | 服务端分页（横 576 / 竖 400 字每页），RIGHT 长按横竖屏切换，方正悠黑字体（缺失自动回退 Noto） |
| 🖼️ 壁纸系统 | RIGHT/LEFT 循环切换 UI↔壁纸，GxEPD2 native 48000B 直显，全屏刷新清残影 |
| 📦 OTA | 双分区网络升级（免 USB），校验失败自动回退防变砖，开机 60s + 每 6h 自动检查 |
| 🎛️ 遥测 | SHT4x 温湿度、电池电量（ADC 2× 分压 3.0~4.2V）、WiFi RSSI → 顶栏状态展示 |

## 🖥️ 硬件

**Seeed reTerminal E1001**：

- ESP32-S3（8MB PSRAM / 32MB Flash），7.5" 800×480 墨水屏（GDEY075T7, UC8179）
- PDM 数字麦克风（GPIO38 供电 / 42 CLK / 41 DATA），板载蜂鸣器（GPIO45）
- SHT4x 温湿度 + PCF8563 RTC（共享 I2C），电池采样（GPIO1 ADC ×2 分压）
- 三按键（SELECT/RIGHT/LEFT），CH340 USB 串口桥

## 🏗️ 架构

```
┌─────────────────────────────┐       HTTP (LAN)      ┌─────────────────────────────────┐
│      reTerminal E1001       │  ──────────────────▶  │        Hermes 服务器              │
│  ┌───────────────────────┐  │   telemetry/audio    │  terminal_api.py  (0.0.0.0:8421)  │
│  │ 固件 (PlatformIO)      │  │                      │  ├─ render_standby_v2.py  待机 UI │
│  │ · 按键状态机           │  │  ◀──────────────────  │  ├─ render_dialog_v2.py   对话 UI │
│  │ · PDM 录音 + VAD      │  │  frame/clock/dialog   │  ├─ render_reading_v2.py  阅读 UI │
│  │ · 位图直显 (GxEPD2)   │  │                      │  ├─ 天气/Go用量 抓取 + 5min 缓存   │
│  │ · 局部/整屏刷新分层    │  │                      │  ├─ STT / LLM / TTS 代理          │
│  │ · OTA 客户端          │  │                      │  └─ OTA 固件服务                   │
│  └───────────────────────┘  │                      │                                    │
└─────────────────────────────┘                      └─────────────────────────────────┘
```

**核心设计决策**：

- **服务器端渲染位图**（2026-08-13 实锤）：Adafruit GFX 内置字体无中文，嵌入字模工作量大；改为服务端 PIL 渲染 800×480 1-bit 位图，HTTP 下载后 `drawImage` 直显，中文字体、排版、UI 迭代全部零固件改动。
- **刷新分层**：墨水屏全局刷新 4s（模式切换/壁纸），局部刷新 0.4s（时钟每分钟）。服务端单独渲染时钟区域，与整帧**逐像素比对零差异**后由固件 `writeImage + refresh(x,y,w,h)` 局部刷新。
- **版本号走遥测**：固件 telemetry 上报 `fw` 参数，UI 版本号动态跟随，永不漏更新。

## 📁 目录结构

```
├── src/                    # 固件源码 (PlatformIO + Arduino, ESP32-S3)
│   ├── main.cpp            # 状态机: STANDBY → DIALOG → READING, 刷新分层, OTA
│   ├── display.cpp/.h      # 墨水屏驱动 (pinMode 显式化 / drawImage 单刷)
│   ├── audio_recorder.*    # PDM 录音 (AC-RMS VAD + 减 DC 增益)
│   ├── audio_player.*      # I2S 播放 (喇叭扩展口, 默认注释)
│   ├── wakeword.*          # ESP-SR 唤醒词 (已知 bug 临时禁用, 见下)
│   ├── http_client.*       # HTTP 位图下载 + OTA
│   ├── wifi_manager.*      # WiFi 连接
│   ├── sensor.*            # SHT4x 温湿度
│   └── button.*            # 按键 (短按/长按)
├── server/                 # 服务端 (Python 3.11+)
│   ├── terminal_api.py     # HTTP 服务 + STT/LLM/TTS 代理 + 天气/用量抓取
│   ├── render_standby_v2.py# 待机 UI (时钟/日期/天气/待办/Go用量)
│   ├── render_dialog_v2.py # 对话界面 (聊天气泡)
│   ├── render_reading_v2.py# 阅读模式 (分页/横竖屏/字体回退)
│   ├── img2wallpaper.py    # 图片 → GxEPD2 native 壁纸
│   ├── record_test.py      # 录音自测脚本
│   ├── fonts/              # 字体 (Inter OFL; 方正悠黑商业字体不入库)
│   ├── firmware/           # OTA 目录 (version.json + firmware.bin)
│   └── wallpapers/         # 壁纸 (bin + png 预览)
├── tools/                  # screen_dump.py / term_ctrl.py 调试工具
├── docs/                   # 界面效果图
├── partitions_32mb.csv     # 32MB 分区表 (双 OTA + model 分区)
└── platformio.ini
```

## 🚀 快速开始

### 固件烧录

1. 安装 PlatformIO，本项目使用 **pioarduino** platform（官方 espressif32 打包时删除了 ESP-SR 库）：
   ```ini
   platform = https://github.com/pioarduino/platform-espressif32/releases/download/55.03.311/platform-espressif32.zip
   ```
2. ⚠️ `platformio.ini` 中 ESP-SR 组件头文件的 `-I` 是本机绝对路径，clone 后按你的实际环境修改。
3. 创建 `src/secrets.h`（不入库，模板见下），填入 WiFi 与服务器地址：
   ```cpp
   #pragma once
   #define WIFI_SSID "your-ssid"
   #define WIFI_PASS "your-pass"
   #define SERVER_HOST "192.168.1.100"   // 服务端 IP
   #define SERVER_PORT 8421
   ```
4. 烧录（E1001 是 CH340 串口桥，非 USB CDC）：
   ```bash
   pio run --target upload --upload-port /dev/ttyUSB0
   ```

### 服务端部署

```bash
pip install pillow
# 环境变量 (~/.hermes/.env 或 export): DEEPSEEK_API_KEY, MIMO_API_KEY, OPENCODE_GO_API_KEY(可选)
python3 terminal_api.py --host 0.0.0.0 --port 8421
```

## 🔌 API 一览

| 端点 | 说明 |
|------|------|
| `GET /api/terminal/frame` | 待机界面位图（48000B, GxEPD2 native）+ 天气/用量 |
| `GET /api/terminal/clock` | 时钟局部刷新区域位图 + `X-Clock: x,y,w,h` 坐标头 |
| `GET /api/terminal/dialog-frame` | 对话界面位图 |
| `GET /api/terminal/reading-frame?page=N&orientation=` | 阅读分页位图 + `X-Total-Pages` |
| `POST /api/terminal/audio` | 语音对话（multipart WAV → `{text, reply, tts_url}`） |
| `POST /api/terminal/telemetry?fw=&temp=&hum=&rssi=&batt=` | 遥测上报（顶栏 UI 数据源） |
| `GET /api/terminal/wallpaper?index=N` | 壁纸位图 + `X-Total-Wallpapers` |
| `GET /api/terminal/firmware/version` | OTA 版本检查 |
| `GET /api/terminal/firmware/bin` | OTA 固件下载 |

## 📸 界面预览

待机 UI v3（左上时钟 / 右上 OpenCode Go 用量 / 下半天气+待办）：

![standby v3](docs/standby_v3.png)

对话界面 / 阅读模式 / 实机效果见 [`docs/`](docs/)。

## 📦 固件版本历史

| 版本 | 内容 |
|------|------|
| v1.0.7 | 刷新策略分层：壁纸切换全屏刷新清残影，UI 保持快速 partial |
| v1.0.4 | 待机壁纸（RIGHT/LEFT 循环，img2wallpaper.py 转换） |
| v1.0.3 | 阅读模式横竖屏 + 方正悠黑字体 |
| v1.0.2 | 待机 UI v2：顶栏遥测（温度/WiFi/电池），时钟局部刷新 |
| v1.0.1 | 双分区 OTA 网络升级 |
| v1.0.0 | 基础对话链路 |

## ⚠️ 已知问题与排障经验

- **ESP-SR 唤醒词二次唤醒失效**：`sr_stop → sr_start` 反复循环时库内部状态残留（`create_from_config` 返回值未检查），第二次创建的 AFE 可能拿空句柄但不报错。已临时禁用唤醒（`WAKEWORD_DISABLED`），走按键对话；根治方案（唤醒常驻 + 复用同一 I2S 流）待实施。
- **PDM 麦克风 DC 偏置**：位流 ones≈51.9%（应 50%）→ sigma-delta 解码输出巨大直流偏置（占 RMS 99%），RMS 虚高 ~10 倍使能量 VAD 全部失真。修复：VAD 用 **AC RMS**（窗口内先减均值），增益先减 DC 再放大。
- **墨水屏显示三层坑**：① arduino-esp32 3.x `digitalWrite` 前必须 `pinMode`；② init 参数须按官方（2ms reset pulse）；③ `drawImage` 内部自带 `refresh()`，再调 `display()` 会用空 buffer 覆盖画面。
- **opencode.ai 用量 API 按 User-Agent 过滤**：Python urllib 默认 UA 返回 403，需带 `User-Agent: curl/8.0`。
- **方正悠黑为商业字体**：不入库；缺失时阅读模式自动回退 Noto Sans CJK。

## 📄 License

MIT
