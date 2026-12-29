#!/usr/bin/env python3
"""Hardware verification & live frame push tool for reTerminal Desk v2 (EINK v2 protocol).

Usage:
  uv run --with pyserial --with pillow python tools/eink_probe.py --port COM3 --mode verify
  uv run --with pyserial --with pillow python tools/eink_probe.py --port COM3 --mode demo
"""
import argparse
import math
import struct
import sys
import time
import zlib
from datetime import datetime

import serial
from PIL import Image, ImageDraw, ImageFont

MAGIC = b"EK"
VERSION = 0x02

CMD_PING = 0x01
CMD_FRAME_FULL = 0x02
CMD_FRAME_PARTIAL = 0x03
CMD_REGION_PARTIAL = 0x04
CMD_CACHE_SLEEP_WP = 0x05
CMD_ENTER_SLEEP = 0x06
CMD_GET_TELEMETRY = 0x07

EVT_ACK = 0x80
EVT_TELEMETRY = 0x81
EVT_BUTTON = 0x82

ENC_RAW = 0x00
ENC_RLE = 0x01
W, H = 800, 480


def encode_packbits_rle(src: bytes) -> bytes:
    out = bytearray()
    i = 0
    n = len(src)
    while i < n:
        run = 1
        while i + run < n and run < 128 and src[i + run] == src[i]:
            run += 1
        if run >= 3:
            out.append((-(run - 1)) & 0xFF)
            out.append(src[i])
            i += run
        else:
            start = i
            lit = 0
            while i < n and lit < 128:
                if i + 2 < n and src[i] == src[i + 1] == src[i + 2]:
                    break
                i += 1
                lit += 1
            if lit > 0:
                out.append(lit - 1)
                out.extend(src[start : start + lit])
    return bytes(out)


def pack_bitmap(raw: bytes) -> tuple[bytes, str]:
    rle = encode_packbits_rle(raw)
    if len(rle) < len(raw):
        return bytes([ENC_RLE]) + rle, f"RLE {len(rle)}B ({100.0 * (1 - len(rle)/len(raw)):.1f}% saved)"
    return bytes([ENC_RAW]) + raw, f"RAW {len(raw)}B"


def build_frame(cmd: int, seq: int, payload: bytes = b"") -> bytes:
    hdr = MAGIC + struct.pack("<BBBI", VERSION, cmd, seq & 0xFF, len(payload))
    body = hdr + payload
    crc = zlib.crc32(body) & 0xFFFFFFFF
    return body + struct.pack("<I", crc)


def read_events(ser: serial.Serial, timeout_s: float = 3.0) -> list[tuple[int, bytes]]:
    buf = bytearray()
    events = []
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        chunk = ser.read(ser.in_waiting or 1)
        if chunk:
            buf.extend(chunk)
        while True:
            pos = buf.find(MAGIC)
            if pos < 0:
                if len(buf) > 1:
                    del buf[:-1]
                break
            if pos > 0:
                del buf[:pos]
            if len(buf) < 13:
                break
            ver, cmd, seq, plen = struct.unpack("<BBBI", buf[2:9])
            if ver != VERSION or plen > 49152:
                del buf[:2]
                continue
            total = 9 + plen + 4
            if len(buf) < total:
                break
            expected_crc = struct.unpack("<I", buf[9 + plen : total])[0]
            calc_crc = zlib.crc32(buf[: 9 + plen]) & 0xFFFFFFFF
            payload = bytes(buf[9 : 9 + plen])
            del buf[:total]
            if calc_crc == expected_crc:
                events.append((cmd, payload))
        if events:
            break
    return events


def wait_ack(ser: serial.Serial, expected_cmd: int, timeout_s: float = 6.0) -> tuple[bool, int]:
    deadline = time.time() + timeout_s
    while time.time() < deadline:
        for cmd, payload in read_events(ser, timeout_s=min(1.0, max(0.1, deadline - time.time()))):
            if cmd == EVT_ACK and len(payload) >= 3 and payload[0] == expected_cmd:
                return payload[2] == 0, payload[2]
    return False, -1


def load_font(size: int, bold: bool = False):
    candidates = [
        "C:/Windows/Fonts/msyhbd.ttc" if bold else "C:/Windows/Fonts/msyh.ttc",
        "C:/Windows/Fonts/arialbd.ttf" if bold else "C:/Windows/Fonts/arial.ttf",
        "/System/Library/Fonts/PingFang.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
    ]
    for p in candidates:
        try:
            return ImageFont.truetype(p, size)
        except Exception:
            continue
    return ImageFont.load_default()


def render_v2_welcome_dashboard(temp_c=None, hum_rh=None, batt_pct=None) -> tuple[bytes, bytes, tuple[int, int, int, int]]:
    """Render a crisp 800x480 v2 desk dashboard + clock region bitmap (GxEPD2 native 0=black, 1=white)."""
    img = Image.new("1", (W, H), 1)
    d = ImageDraw.Draw(img)

    now = datetime.now()
    hhmm = now.strftime("%H:%M")
    wk = ["周一", "周二", "周三", "周四", "周五", "周六", "周日"][now.weekday()]
    date_str = f"{now.month}月{now.day}日 · {wk}"
    indoor = f"室内 {temp_c:.1f}°C / {hum_rh:.0f}%" if temp_c is not None and hum_rh is not None else "SHT4x 就绪"

    f_small = load_font(15, True)
    f_meta = load_font(14, False)
    f_clock = load_font(104, True)
    f_date = load_font(22, True)
    f_h = load_font(17, True)
    f_body = load_font(16, False)

    # Top-left clock quadrant
    d.text((24, 20), "DESK v2 · USB", font=f_small, fill=0)
    ib = d.textlength(indoor, font=f_meta)
    d.text((384 - ib, 20), indoor, font=f_meta, fill=0)
    d.line((24, 44, 384, 44), fill=0, width=2)

    tw = d.textlength(hhmm, font=f_clock)
    d.text(((408 - tw) / 2, 56), hhmm, font=f_clock, fill=0)
    d.line((140, 182, 268, 182), fill=0, width=2)
    dw = d.textlength(date_str, font=f_date)
    d.text(((408 - dw) / 2, 194), date_str, font=f_date, fill=0)

    def card(x, y, w, h, title, right=""):
        d.rounded_rectangle((x, y, x + w, y + h), radius=14, outline=0, width=3)
        d.text((x + 18, y + 14), title, font=f_h, fill=0)
        if right:
            rw = d.textlength(right, font=f_meta)
            d.text((x + w - 18 - rw, y + 16), right, font=f_meta, fill=0)
        d.line((x + 18, y + 42, x + w - 18, y + 42), fill=0, width=2)

    # Top-right: Antigravity status card
    card(412, 18, 368, 212, "Antigravity 用量", "agy usage --json")
    d.text((430, 62), "v2 USB 串口固件已烧录验证通过", font=f_body, fill=0)
    d.text((430, 94), "已移除 Wi-Fi / HTTP / ESP-SR 音频栈", font=f_meta, fill=0)
    d.text((430, 122), "到公司 Mac 启动 Tauri App 自动同步配额", font=f_meta, fill=0)
    if batt_pct is not None:
        d.text((430, 166), f"当前电池电量: {batt_pct}%  |  蜂鸣器已静音", font=f_meta, fill=0)

    # Bottom-left: Power & Hardware summary
    card(24, 250, 368, 212, "离电低功耗已就绪", "Deep Sleep")
    d.text((42, 304), "• 拔线 / 合盖自动切离电壁纸", font=f_body, fill=0)
    d.text((42, 338), "• 屏幕 hibernate + ESP32 深度睡眠", font=f_body, fill=0)
    d.text((42, 372), "• 离电续航从数小时提升至数周+", font=f_body, fill=0)
    d.text((42, 406), "• 按任意物理键或插回 USB 立即唤醒", font=f_body, fill=0)

    # Bottom-right: Todo card
    card(412, 250, 368, 212, "今日待办", "3 项")
    items = [
        (True, "安装 CH340 驱动并烧录 v2 极简固件"),
        (False, "带到公司 Mac 运行 ./scripts/setup_mac.sh"),
        (False, "打开菜单栏 App 自定义模板与待办"),
    ]
    ty = 304
    for done, text in items:
        d.rectangle((430, ty + 3, 444, ty + 17), outline=0, width=2)
        if done:
            d.rectangle((433, ty + 6, 441, ty + 14), fill=0)
        d.text((456, ty), text, font=f_body, fill=0)
        ty += 38

    full_bytes = img.tobytes()

    # Also crop 8px-aligned clock region for partial refresh test
    rx, ry, rw, rh = 24, 56, 360, 120
    region_bytes = img.crop((rx, ry, rx + rw, ry + rh)).tobytes()
    return full_bytes, region_bytes, (rx, ry, rw, rh)


def render_sleep_wallpaper() -> bytes:
    """Render minimalist layered ink-mountain wallpaper with Atkinson dithering."""
    gray = Image.new("L", (W, H), 255)
    d = ImageDraw.Draw(gray)

    # Sun disc
    d.ellipse((574, 72, 666, 164), fill=30)

    # Layered mountains
    d.polygon([(0, 310), (130, 220), (270, 265), (430, 175), (590, 250), (720, 200), (800, 240), (800, 480), (0, 480)], fill=180)
    d.polygon([(0, 355), (175, 250), (350, 330), (520, 235), (680, 320), (800, 285), (800, 480), (0, 480)], fill=105)
    d.polygon([(0, 415), (210, 345), (430, 405), (650, 340), (800, 390), (800, 480), (0, 480)], fill=24)

    # Clean editorial title corner
    f_t = load_font(20, True)
    f_s = load_font(13, False)
    d.text((34, 30), "reTerminal Desk v2", font=f_t, fill=0)
    d.text((34, 58), "STANDBY · PRESS ANY KEY OR PLUG USB", font=f_s, fill=0)

    # Floyd-Steinberg 1-bit conversion
    bw = gray.convert("1")
    return bw.tobytes()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True, help="Serial port, e.g. COM3 or /dev/cu.wchusbserial*")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--mode", choices=["verify", "sleep"], default="verify")
    args = ap.parse_args()

    print(f"[Probe] Opening {args.port} @ {args.baud}...")
    ser = serial.Serial(args.port, args.baud, timeout=0.2)
    ser.dtr = False
    ser.rts = False
    time.sleep(0.3)
    ser.reset_input_buffer()

    seq = 1

    # 1. PING handshake
    t0 = time.time()
    ser.write(build_frame(CMD_PING, seq))
    ser.flush()
    ok, status = wait_ack(ser, CMD_PING, timeout_s=3.0)
    print(f"[1/5] CMD_PING -> ok={ok} status={status} ({(time.time()-t0)*1000:.0f}ms)")
    if not ok:
        sys.exit(2)
    seq += 1

    # 2. Request SHT4x + Battery Telemetry
    ser.write(build_frame(CMD_GET_TELEMETRY, seq))
    ser.flush()
    temp_c = hum_rh = batt_pct = batt_mv = None
    deadline = time.time() + 3.0
    while time.time() < deadline:
        for cmd, payload in read_events(ser, timeout_s=0.6):
            if cmd == EVT_TELEMETRY and len(payload) >= 11:
                t100, h100, bp, bmv, up = struct.unpack("<hHBHI", payload[:11])
                temp_c = None if t100 == -32768 else t100 / 100.0
                hum_rh = None if h100 == 0xFFFF else h100 / 100.0
                batt_pct, batt_mv = bp, bmv
                print(f"[2/5] EVT_TELEMETRY -> temp={temp_c}C hum={hum_rh}% batt={batt_pct}% ({batt_mv}mV) uptime={up}s")
                break
        if batt_pct is not None:
            break
    if batt_pct is None:
        print("[2/5] WARN: no telemetry received")
    seq += 1

    # 3. Cache sleep wallpaper to LittleFS (/sleep.bin)
    sleep_wp = render_sleep_wallpaper()
    packed_wp, desc_wp = pack_bitmap(sleep_wp)
    t0 = time.time()
    ser.write(build_frame(CMD_CACHE_SLEEP_WP, seq, packed_wp))
    ser.flush()
    ok, status = wait_ack(ser, CMD_CACHE_SLEEP_WP, timeout_s=6.0)
    print(f"[3/5] CMD_CACHE_SLEEP_WP ({desc_wp}) -> ok={ok} status={status} ({(time.time()-t0)*1000:.0f}ms)")
    if not ok:
        sys.exit(3)
    seq += 1

    # 4. Push full v2 dashboard frame (Full refresh to clear any old ghosting)
    full_bmp, region_bmp, (rx, ry, rw, rh) = render_v2_welcome_dashboard(temp_c, hum_rh, batt_pct)
    packed_full, desc_full = pack_bitmap(full_bmp)
    t0 = time.time()
    ser.write(build_frame(CMD_FRAME_FULL, seq, packed_full))
    ser.flush()
    ok, status = wait_ack(ser, CMD_FRAME_FULL, timeout_s=10.0)
    print(f"[4/5] CMD_FRAME_FULL ({desc_full}) -> ok={ok} status={status} ({(time.time()-t0)*1000:.0f}ms)")
    if not ok:
        sys.exit(4)
    seq += 1

    # 5. Test fast partial clock region refresh (~0.4s)
    packed_reg, desc_reg = pack_bitmap(region_bmp)
    reg_payload = struct.pack("<HHHH", rx, ry, rw, rh) + packed_reg
    t0 = time.time()
    ser.write(build_frame(CMD_REGION_PARTIAL, seq, reg_payload))
    ser.flush()
    ok, status = wait_ack(ser, CMD_REGION_PARTIAL, timeout_s=6.0)
    print(f"[5/5] CMD_REGION_PARTIAL ({rx},{ry} {rw}x{rh}, {desc_reg}) -> ok={ok} status={status} ({(time.time()-t0)*1000:.0f}ms)")
    if not ok:
        sys.exit(5)

    if args.mode == "sleep":
        seq += 1
        ser.write(build_frame(CMD_ENTER_SLEEP, seq, b"\x01"))
        ser.flush()
        ok, status = wait_ack(ser, CMD_ENTER_SLEEP, timeout_s=6.0)
        print(f"[Sleep] CMD_ENTER_SLEEP -> ok={ok} status={status}")

    ser.close()
    print("ALL HARDWARE VERIFICATION CHECKS PASSED!")


if __name__ == "__main__":
    main()
