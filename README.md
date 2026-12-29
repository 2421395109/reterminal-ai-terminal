# reTerminal Desk v2

面向工位桌搭彻底重构的 **Seeed reTerminal E1001** 墨水屏桌面伴侣：

- **极简 USB 串口固件 (`firmware/`)**：彻底移除 Wi-Fi / HTTP / OTA / ESP-SR 语音栈，采用 CH340 921600 波特率 + CRC32 + PackBits RLE 二进制协议；蜂鸣器默认静音；拔线或 Mac 休眠时自动刷出 LittleFS 缓存的离电壁纸并进入 ESP32 Deep Sleep（三物理键 EXT1 唤醒），离电续航由数小时提升至数周以上。
- **跨平台 Tauri v2 桌搭 App (`app/`)**：macOS（菜单栏常驻 / 原生 `.app`）与 Windows 双平台支持，内置 4 套模板 + 模块化卡片开关/排序、1:1 800×480 墨水屏实时预览、快捷待办清单、拖拽图片黑白抖动壁纸、**Antigravity (`agy usage --json`)** 订阅用量卡片与免 Key 的 Open-Meteo 天气通勤建议。

---

## 目录结构

```text
reterminal-desk-v2/
├── firmware/          # ESP32-S3 PlatformIO 极简 USB 固件 (6.2% RAM / 11.7% Flash)
├── app/               # Tauri v2 (React + TypeScript + Rust) 跨平台桌面伴侣
├── scripts/           # macOS 一键构建脚本 (setup_mac.sh)
├── tools/             # 独立串口协议硬件自测与推屏脚本 (eink_probe.py)
└── docs/              # 1-bit 墨水屏实机渲染预览图
```

## 渲染效果预览

![v2 瑞士网格看板](docs/v2_dashboard_preview.png)

![v2 离电休眠壁纸](docs/v2_sleep_wallpaper_preview.png)

---

## 1. 烧录 ESP32-S3 固件 (`firmware/`)

1. **驱动准备**：
   - **macOS 14+**：系统原生自带 CH340 驱动，插上即可识别为 `/dev/cu.wchusbserial*` 或 `/dev/cu.usbserial*`。
   - **Windows**：若设备管理器中 `USB\VID_1A86&PID_7523` 显示感叹号/Error，先安装 WCH 官方 **CH340SER** 串口驱动。
2. **编译并烧录**（需安装 PlatformIO CLI 或 VS Code PlatformIO 插件）：
   ```bash
   cd firmware
   pio run -t upload
   ```
   烧录完成后，屏幕会显示极简的 `reTerminal Desk v2 — Waiting for USB companion app...` 等待画面。
3. **可选：独立串口硬件自测**（验证握手、SHT4x 温湿度、离电壁纸缓存、全刷/局刷）：
   ```bash
   uv run --with pyserial --with pillow python tools/eink_probe.py --port /dev/cu.wchusbserial110 --mode verify
   ```

---

## 2. 运行与打包 Tauri 桌搭 App (`app/`)

### 在公司 Mac 上一键编译原生 `.app`（推荐）

```bash
chmod +x scripts/setup_mac.sh
./scripts/setup_mac.sh
```

如需手动分步构建：

1. 安装依赖工具链（Mac 一次性准备）：
   ```bash
   xcode-select --install
   curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
   brew install node
   ```
2. （可选）安装并登录 Antigravity CLI，以启用 AGY 用量卡片自动同步：
   ```bash
   agy --version   # 确保 agy usage --json 可正常返回 JSON
   ```
3. 开发模式运行或直接打包原生 `.app` / `.dmg`：
   ```bash
   cd app
   npm install
   npm run tauri dev      # 开发调试（自动连 CH340 串口推屏）
   npm run tauri build    # 产出 app/src-tauri/target/release/bundle/macos/reTerminal Desk.app
   ```
   将产出的 `reTerminal Desk.app` 拖入「应用程序」并在「系统设置 → 通用 → 登录项」添加自启即可。

---

## 3. 物理按键默认映射

| 按键 | 操作 | 效果 |
| :--- | :--- | :--- |
| **LEFT / RIGHT** | 短按 | 在已启用的模板与壁纸之间循环切换 |
| **SELECT** | 短按 | 立即同步天气、AGY 用量与温湿度并刷新 |
| **SELECT** | 长按（1.2s） | 强制整屏全刷清残影 |
| **任意按键** | 离电深睡时按下 | 从 ESP32 Deep Sleep 硬件唤醒 |
