#!/usr/bin/env python3
"""终端麦克风录音测试: 触发一次按键对话录音, 等新 WAV 落盘后列出路径供人工回听.
用法: python3 record_test.py [次数]
依赖: 设备串口 /dev/ttyUSB0 (sg dialout), 服务端 hermes-terminal-api 运行中.
"""
import glob
import os
import subprocess
import sys
import time

REC_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "recordings")
SERIAL = "/dev/ttyUSB0"
SERVER = "http://127.0.0.1:8421/api/terminal/last-dialog"


def serial_send_cmd(cmd: bytes) -> None:
    """通过串口发命令触发录音 (S = SELECT 短按 -> 对话录音)."""
    tmp = os.path.join(os.path.dirname(os.path.abspath(__file__)), ".send_cmd.py")
    with open(tmp, "w") as f:
        f.write(f'''
import serial, time
s = serial.Serial("{SERIAL}", 115200, timeout=1)
time.sleep(1)
s.reset_input_buffer()
s.write({cmd!r})
time.sleep(1)
s.close()
''')
    subprocess.run(["sg", "dialout", "-c", f"python3 {tmp}"],
                   check=True, timeout=15)


def latest_count() -> int:
    return len(glob.glob(os.path.join(REC_DIR, "rec_*.wav")))


def main() -> None:
    n = int(sys.argv[1]) if len(sys.argv) > 1 else 1
    before = latest_count()
    print(f"当前已有 {before} 个录音文件。开始 {n} 次测试喵~")
    print("=" * 50)
    for i in range(n):
        print(f"\n[{i+1}/{n}] 即将触发录音… 请对着麦克风说话 (蜂鸣响后 3-5 秒)")
        serial_send_cmd(b"S")
        # 等新文件出现 (录音上传+保存最多 ~15s)
        deadline = time.time() + 20
        new_files = []
        while time.time() < deadline:
            time.sleep(1)
            files = sorted(glob.glob(os.path.join(REC_DIR, "rec_*.wav")))
            new_files = files[before:]
            if len(new_files) > i:
                break
        if len(new_files) > i:
            print(f"  ✅ 已保存: {new_files[i]}")
            # 附带显示 STT 识别结果
            import urllib.request
            try:
                with urllib.request.urlopen(SERVER, timeout=5) as r:
                    data = r.read().decode()
                    print(f"  💬 STT 识别: {data}")
            except Exception as e:
                print(f"  (无法获取识别结果: {e})")
        else:
            print(f"  ❌ {20}s 内未收到新录音, 可能设备未触发/网络异常")
    print("=" * 50)
    print(f"全部完成。录音文件在: {REC_DIR}")
    print("可复制到本地回听, 例如: scp 服务器:~/reterminal-firmware/server/recordings/rec_*.wav ./")


if __name__ == "__main__":
    main()
