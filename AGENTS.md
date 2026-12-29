# AGENTS.md — reTerminal Desk v2 协作约定（给公司 Mac 上的 AGY）

当你（Antigravity）在公司 Mac 上拉取本仓库协助用户部署或继续迭代时，请先遵守以下已敲定且经过实机验证的约定：

## 1. 现状与不要重复做的事
- **物理设备（Seeed reTerminal E1001）已经在家里刷好 `firmware/` v2 固件并完成 5/5 硬件自测**，除非用户要改固件逻辑，否则不要急着重刷固件。
- 如果串口连不上或无响应，先检查两点：① `ls /dev/cu.*usbserial* /dev/cu.wchusbserial*` 确认串口号；② 设备可能正处于离电 **Deep Sleep**（90s 无心跳会自动深睡省电），请提醒用户**按一下机身任意物理按键**唤醒。

## 2. 已锁定的设计边界（请勿破坏）
- **通信**：纯 USB 串口（CH340 UART0, `921600 baud`, 二进制帧 `EK` v2 + CRC32 + PackBits RLE）。不要加回 Wi-Fi / HTTP / OTA / ESP-SR / 语音 / 阅读模式。
- **串口洁净**：固件严禁在 UART0 上输出普通 `Serial.println` 文本或非零 `GxEPD2::init(bitrate)`，否则破坏二进制帧同步。
- **静音与省电**：`GPIO45` 蜂鸣器保持静音；主机端保持像素哈希 diff 去重（画面没变绝不刷屏）；Mac 休眠或拔线走 LittleFS `/sleep.bin` + `hibernate()` + ESP32 EXT1 Deep Sleep。
- **桌面伴侣**：Tauri v2（React + TS + Rust），保持关闭窗口自动隐藏到菜单栏（`WindowEvent::CloseRequested`），使用 `reqwest` `native-tls` 适配公司 Mac 系统代理/证书。

## 3. 公司 Mac 上首次接手检查清单
1. **探测串口与真机握手**：
   - 运行 `ls /dev/cu.*usbserial* /dev/cu.wchusbserial*`；
   - 运行 `uv run --with pyserial --with pillow python tools/eink_probe.py --port <PORT> --mode verify` 确认通畅。
2. **核对 `agy usage --json` 实际返回格式**：
   - 运行 `agy usage --json` 查看当前账号（Personal / Google Workspace）的真实 JSON 字段；
   - 如字段名与 `app/src-tauri/src/sources.rs` 中 `fetch_agy_usage()` 的兼容键有差异，直接按实际 JSON 调整解析逻辑并补单测 `cargo test`。
3. **检查 macOS 休眠前主动推休眠指令（可选增强）**：
   - 当前已有「90s 心跳超时自动深睡 + 唤醒后时钟跳变自动重同步 + 菜单栏一键下班休眠」；若需要 Mac 合盖瞬间零延迟切离电壁纸，可在 `app/src-tauri` 下用 `#[cfg(target_os = "macos")]` 监听 `NSWorkspaceWillSleepNotification` 触发 `SerialCommand::EnterSleep(true)`。
4. **构建并安装原生 `.app`**：
   - 执行 `./scripts/setup_mac.sh`，验证 `reTerminal Desk.app` 启动、菜单栏图标、待办增删即时局刷与物理按键切页。
