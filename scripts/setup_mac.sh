#!/usr/bin/env bash
set -euo pipefail

# One-click macOS build & install script for reTerminal Desk v2
ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
echo "=== reTerminal Desk v2 — macOS Setup ==="

check_cmd() {
  if ! command -v "$1" >/dev/null 2>&1; then
    echo "[MISSING] $1 — $2"
    return 1
  fi
  echo "[OK] $1: $(command -v "$1")"
}

MISSING=0
check_cmd xcode-select "run: xcode-select --install" || MISSING=1
check_cmd cargo "run: curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh" || MISSING=1
check_cmd node "run: brew install node" || MISSING=1
check_cmd npm "installed with node" || MISSING=1

if [ "$MISSING" -ne 0 ]; then
  echo "请先按上方提示补齐缺失依赖后重新运行 ./scripts/setup_mac.sh"
  exit 1
fi

if command -v agy >/dev/null 2>&1; then
  echo "[OK] agy CLI detected — Antigravity 用量卡片可自动同步"
else
  echo "[INFO] 未检测到 agy CLI（不影响 App 运行，稍后安装并登录 agy 即可启用 AGY 用量卡片）"
fi

echo ""
echo "=== 检测已接入的 CH340 串口 ==="
ls /dev/cu.*usbserial* /dev/cu.wchusbserial* 2>/dev/null || echo "(暂未检测到 CH340 串口，插上 reTerminal E1001 后 App 会自动热插拔识别)"

echo ""
echo "=== 构建原生 macOS App (.app / .dmg) ==="
cd "$ROOT_DIR/app"
npm install
npm run tauri build

APP_PATH="$ROOT_DIR/app/src-tauri/target/release/bundle/macos/reTerminal Desk.app"
if [ -d "$APP_PATH" ]; then
  echo ""
  echo "✅ 构建成功: $APP_PATH"
  echo "可执行以下命令安装到「应用程序」:"
  echo "  rm -rf '/Applications/reTerminal Desk.app' && cp -R '$APP_PATH' '/Applications/'"
fi
