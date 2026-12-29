# reTerminal Desk v2

面向公司工位桌搭彻底重构的 **Seeed reTerminal E1001**（ESP32-S3 + 7.5" 800×480 黑白墨水屏）桌面伴侣系统。

- **定位**：高颜值工位信息看板 + 艺术壁纸画框（**纯 USB 串口直连公司 Mac**，不走公司 Wi-Fi、不依赖外部服务器）。
- **状态**：当前实机已刷入本仓库 `firmware/` v2 固件并完成全链路硬件验证；带到公司 Mac 后**无需重刷固件**，直接构建运行 `app/` 即可使用。

![v2 瑞士网格看板](docs/v2_dashboard_preview.png)

![v2 离电休眠壁纸](docs/v2_sleep_wallpaper_preview.png)

---

## 1. 核心设计约定（迭代红线）

1. **已彻底裁剪、禁止无故加回的旧功能**：
   - Wi-Fi、HTTPClient、OTA、ESP-SR 唤醒词、PDM 录音/VAD、音频播放、阅读模式、OpenCode Go。
2. **纯 USB 串口直连架构**：
   - E1001 的 USB 口是 **CH340 UART0 串口桥**（非原生 USB CDC），通信波特率 `921600`。
   - **禁止在固件中打印普通 `Serial.println` 调试文本**，也禁止把 `GxEPD2::init()` 第一个参数设为非 0（必须 `init(0, ...)`），否则 ASCII 日志会污染二进制帧流。
3. **办公静音与低功耗约定**：
   - 板载蜂鸣器（`GPIO45`）默认永久拉低静音。
   - 插电时：主机每 `20s` 发心跳；时钟每 `1min` 仅局部刷新时钟区域；天气/AGY 用量每 `15min` 轮询，**前后帧像素哈希相同绝不刷屏**；累计 `25` 次局刷自动全刷清残影。
   - 拔线 / Mac 合盖休眠：收到 `CMD_ENTER_SLEEP` 或串口心跳超时 `90s` → 自动从 LittleFS `/sleep.bin` 全刷出预缓存的离电壁纸 → `display.hibernate()` → ESP32-S3 进入 **Deep Sleep**（按机身任意物理键 EXT1 唤醒或重插 USB 唤醒）。
4. **Tauri v2 跨平台桌面伴侣约定 (`app/`)**：
   - Rust 后端负责 CH340 自动热插拔发现、CRC32 + PackBits RLE 推帧、系统托盘/Mac 菜单栏常驻（关闭窗口隐藏到菜单栏而非退出）、`agy usage --json` 调用与 Open-Meteo 免 Key 天气。
   - `reqwest` 使用 `native-tls`（macOS 原生走 Security.framework，兼容公司代理与证书，免 OpenSSL 编译）。
   - 前端提供 4 套模板（瑞士网格看板 / 极简大时钟 / 专注待办页 / 艺术壁纸画框）、模块化卡片开关与排序、快捷待办、拖拽导入图片（Atkinson / Floyd-Steinberg 抖动）以及 1:1 800×480 实时预览。

---

## 2. 硬件引脚表（Seeed reTerminal E1001 实测核验）

| 外设 | 引脚 / 参数 | 注意事项 |
| :--- | :--- | :--- |
| **7.5" 墨水屏 GDEY075T7** | HSPI: `SCK=7`, `MOSI=9`, `CS=10`, `DC=11`, `RST=12`, `BUSY=13` | `pinMode` 先显式配置；`init(0, initial, 2, false)`（2ms reset pulse）；原生位图 `0=黑, 1=白`（48,000B） |
| **USB 串口 (CH340)** | UART0 (`TX=43, RX=44`), `921600 baud` | `ARDUINO_USB_CDC_ON_BOOT=0`, `ARDUINO_USB_MODE=0`；Flash 模式 `dio` |
| **三物理按键** | `SELECT=GPIO3`, `RIGHT=GPIO4`, `LEFT=GPIO5` (`INPUT_PULLUP`) | 三者均为 ESP32-S3 RTC GPIO，直接用于 `EXT1_WAKEUP_ANY_LOW` 深睡唤醒 |
| **SHT4x 温湿度** | I2C `SDA=19`, `SCL=20`, 地址 `0x44` | 100kHz + CRC-8 校验，每 30s 上报 |
| **电池 ADC** | `ADC=GPIO1`, `ENABLE=GPIO21` (×2 分压) | 采样完毕立即拉低 `GPIO21` 省电 |
| **蜂鸣器** | `GPIO45` | 上电拉低静音 |

---

## 3. USB 串口二进制帧协议 (`EINK` v2)

```text
[Magic 2B: 0x45 0x4B ("EK")] [Ver 1B: 0x02] [Cmd 1B] [Seq 1B] [Len 4B u32-LE] [Payload Len B] [CRC32 4B u32-LE]
```

- **CRC32**：标准 IEEE 802.3，覆盖 `Magic..Payload` 全部字节。
- **位图压缩编码前缀（1B）**：`0x00` = 原始位图，`0x01` = PackBits RLE（主机自动择优；注意 `run=128` 对应控制字节 `int8(-127)`，切勿用 `u8 as i8` 直接溢出）。
- **区域局刷限制**：`CMD_REGION_PARTIAL` 的 `x` 与 `w` 必须为 **8 的倍数**。

| Cmd | 方向 | 名称 | Payload |
| :--- | :--- | :--- | :--- |
| `0x01` | PC → E1001 | `CMD_PING` | 空（心跳保活，重置 90s 深睡超时） |
| `0x02` | PC → E1001 | `CMD_FRAME_FULL` | `[enc:1B][data...]` 整屏写入 + 全刷清残影 |
| `0x03` | PC → E1001 | `CMD_FRAME_PARTIAL` | `[enc:1B][data...]` 整屏写入 + 快速局刷 |
| `0x04` | PC → E1001 | `CMD_REGION_PARTIAL` | `[x:u16][y:u16][w:u16][h:u16][enc:1B][data...]` 区域局刷 |
| `0x05` | PC → E1001 | `CMD_CACHE_SLEEP_WP` | `[enc:1B][data...]` 解压持久化写入 LittleFS `/sleep.bin` |
| `0x06` | PC → E1001 | `CMD_ENTER_SLEEP` | `[use_cached:1B]` 刷离电壁纸 → `hibernate()` → Deep Sleep |
| `0x07` | PC → E1001 | `CMD_GET_TELEMETRY` | 空（主动触发上报温湿度/电量） |
| `0x80` | E1001 → PC | `EVT_ACK` | `[ack_cmd:1B][ack_seq:1B][status:1B]` (`0=OK`) |
| `0x81` | E1001 → PC | `EVT_TELEMETRY` | `[temp_x100:i16][hum_x100:u16][batt_pct:u8][batt_mv:u16][uptime_s:u32]` |
| `0x82` | E1001 → PC | `EVT_BUTTON` | `[key:u8 (0=SELECT,1=RIGHT,2=LEFT)][event:u8 (1=SHORT,2=LONG)]` |

---

## 4. 目录结构

```text
reterminal-desk-v2/
├── AGENTS.md          # 给公司 Mac 上 Antigravity (AGY) 的快速接手与调试约定
├── firmware/          # ESP32-S3 PlatformIO 极简 USB 固件 (6.2% RAM / 11.7% Flash)
├── app/               # Tauri v2 (React + TypeScript + Rust) 跨平台桌面伴侣
├── scripts/           # macOS 一键构建脚本 (setup_mac.sh)
├── tools/             # 独立串口协议硬件自测脚本 (eink_probe.py)
└── docs/              # 1-bit 墨水屏实机渲染预览图
```

---

## 5. 在公司 Mac 上快速上手（首次部署）

### 第一步：连接墨水屏并唤醒
- 插上 USB 线后，macOS 14+ 原生自带 CH340 驱动，串口路径通常为 `/dev/cu.wchusbserial*` 或 `/dev/cu.usbserial*`。
- **注意**：设备若正处于离电 Deep Sleep，请先按一下机身任意物理键唤醒，或直接运行下方自测脚本验证联通：
  ```bash
  ls /dev/cu.*usbserial* /dev/cu.wchusbserial*
  uv run --with pyserial --with pillow python tools/eink_probe.py --port /dev/cu.wchusbserialXXXX --mode verify
  ```

### 第二步：验证 Antigravity 用量 CLI（可选）
- App 通过官方命令 `agy usage --json` 读取配额（零额度消耗）。在 Mac 终端确认：
  ```bash
  agy usage --json
  ```
- 如果公司账号返回字段结构与 `app/src-tauri/src/sources.rs` 默认映射略有差异，把真实 JSON 输出交给 AGY 按实际字段微调 `fetch_agy_usage()` 即可。

### 第三步：一键构建原生 macOS App
```bash
chmod +x scripts/setup_mac.sh
./scripts/setup_mac.sh
```
构建完成后将 `app/src-tauri/target/release/bundle/macos/reTerminal Desk.app` 拖入「应用程序」，并可在「系统设置 → 通用 → 登录项」添加开机自启。

### 开发调试命令
```bash
# 前端单独预览（无需串口）
cd app && npm install && npm run dev

# Tauri 全栈实时调试（直连真机 CH340）
cd app && npm run tauri dev

# Rust 协议与数据源单元测试
cd app/src-tauri && cargo test

# 仅在修改固件后才需要重新烧录
cd firmware && pio run -t upload
```

---

## 6. 物理按键默认映射

| 按键 | 操作 | 效果 |
| :--- | :--- | :--- |
| **LEFT / RIGHT** | 短按 | 在已启用的模板与壁纸之间循环切换 |
| **SELECT** | 短按 | 立即同步天气、AGY 用量与温湿度并刷新 |
| **SELECT** | 长按（1.2s） | 强制整屏全刷清残影 |
| **任意按键** | 离电深睡时按下 | 从 ESP32 Deep Sleep 硬件唤醒 |
