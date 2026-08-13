#!/usr/bin/env python3
"""从串口读取 reTerminal E1001 的 framebuffer dump (PBM P4) 并精确转 PNG."""
import serial
import sys
import time
import numpy as np
from PIL import Image

PORT = "/dev/ttyUSB0"
BAUD = 115200


def main() -> None:
    ser = serial.Serial(PORT, BAUD, timeout=1)
    time.sleep(1.5)

    ser.reset_input_buffer()
    ser.write(b"D")
    time.sleep(0.3)

    header_lines = []
    for _ in range(8):
        line = ser.readline()
        if not line:
            continue
        text = line.decode("utf-8", "replace").strip()
        if text:
            header_lines.append(text)
            if text == "P4":
                break

    if not header_lines or header_lines[-1] != "P4":
        print(f"ERROR: no P4 header. Got: {header_lines}", file=sys.stderr)
        return

    dim = ser.readline().decode("utf-8", "replace").strip()
    w, h = map(int, dim.split())
    print(f"Header: P4 {w}x{h}")

    buf_size = w * h // 8
    data = b""
    while len(data) < buf_size:
        chunk = ser.read(buf_size - len(data))
        if not chunk:
            break
        data += chunk
    print(f"Read {len(data)}/{buf_size} bytes")

    # MSB-first, 1=black → grayscale 0=black,255=white
    arr = np.frombuffer(data, dtype=np.uint8)
    bits = np.unpackbits(arr)                     # (w*h,) MSB first
    img = (1 - bits.reshape(h, w).astype(np.uint8)) * 255

    out = "/home/chenyang/reterminal-firmware/docs/screen_actual.png"
    Image.fromarray(img).save(out)
    print(f"Saved full-res: {out} ({w}x{h})")


if __name__ == "__main__":
    main()
