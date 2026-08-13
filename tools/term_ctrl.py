#!/usr/bin/env python3
"""串口命令 + framebuffer dump 工具."""
import serial
import sys
import time
import numpy as np
from PIL import Image

PORT = "/dev/ttyUSB0"
BAUD = 115200


def dump(ser, out_path, label="screen"):
    ser.reset_input_buffer()
    ser.write(b"D")
    time.sleep(0.5)
    for _ in range(8):
        line = ser.readline()
        if not line:
            continue
        if line.decode("utf-8", "replace").strip() == "P4":
            break
    dim = ser.readline().decode("utf-8", "replace").strip()
    try:
        w, h = map(int, dim.split())
    except ValueError:
        print(f"[{label}] bad dim: {dim!r}")
        return None
    buf_size = w * h // 8
    data = b""
    while len(data) < buf_size:
        chunk = ser.read(buf_size - len(data))
        if not chunk:
            break
        data += chunk
    arr = np.frombuffer(data, dtype=np.uint8)
    bits = np.unpackbits(arr)
    img = (1 - bits.reshape(h, w).astype(np.uint8)) * 255
    Image.fromarray(img).save(out_path)
    print(f"[{label}] {w}x{h} -> {out_path}")
    return out_path


def main() -> None:
    cmd = sys.argv[1] if len(sys.argv) > 1 else "S"
    ser = serial.Serial(PORT, BAUD, timeout=1)
    time.sleep(1.5)
    ser.reset_input_buffer()
    ser.write(cmd.encode())
    time.sleep(0.3)
    # drain any echoed text
    ser.reset_input_buffer()
    time.sleep(0.2)

    if cmd == "S":
        time.sleep(2)  # let dialog frame download+render
        dump(ser, "/home/chenyang/reterminal-firmware/docs/screen_dialog.png", "dialog")
    elif cmd == "L":
        time.sleep(2)
        dump(ser, "/home/chenyang/reterminal-firmware/docs/screen_reading.png", "reading")
    else:
        time.sleep(0.5)
        dump(ser, "/home/chenyang/reterminal-firmware/docs/screen_actual.png", "standby")
    ser.close()


if __name__ == "__main__":
    main()
