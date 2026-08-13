#!/usr/bin/env python3
"""reTerminal E1001 待机界面渲染 — 服务器端 PIL 渲染 800x480 1bit 位图.

输出格式: GxEPD2 native (0x00=black, 0xFF=white), row-major, MSB first.
48000 bytes = 800 * 480 / 8
"""
import io
import time
from PIL import Image, ImageDraw, ImageFont

W, H = 800, 480
FONT_BOLD = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FONT_REG = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"


def _center_text(draw, text, font, y):
    w = draw.textlength(text, font=font)
    draw.text(((W - w) / 2, y - 44), text, font=font, fill=0)


def render_standby_frame(time_str=None, date_str=None,
                         weather="广州 晴 32°C", todo="待办: 无") -> bytes:
    """渲染待机界面 → GxEPD2 native 位图 bytes."""
    if time_str is None:
        time_str = time.strftime("%H:%M")
    if date_str is None:
        date_str = time.strftime("%m月%d日 %A")

    img = Image.new("1", (W, H), 1)   # 1 = white
    draw = ImageDraw.Draw(img)

    f_time = ImageFont.truetype(FONT_BOLD, 44)
    f_meta = ImageFont.truetype(FONT_REG, 18)
    f_todo = ImageFont.truetype(FONT_REG, 16)
    f_footer = ImageFont.truetype(FONT_REG, 14)

    BLACK = 0

    # 时间 (居中大字)
    _center_text(draw, time_str, f_time, 80)
    # 日期
    _center_text(draw, date_str, f_meta, 120)
    # 天气
    draw.text((16, 170 - 18), weather, font=f_meta, fill=BLACK)
    # 待办
    draw.text((16, 220 - 16), todo, font=f_todo, fill=BLACK)
    # 底部提示
    hint = "短按:对话 | 长按:阅读"
    _center_text(draw, hint, f_footer, H - 8)

    # PIL '1' 模式: 1=white, 0=black → 与 GxEPD2 一致 (0x00=black, 0xFF=white)
    raw = img.tobytes()   # row-major, MSB first, 48000 bytes
    assert len(raw) == W * H // 8, f"unexpected size {len(raw)}"
    return raw


if __name__ == "__main__":
    data = render_standby_frame()
    # 调试: 存 PBM 便于查看
    with open("/tmp/standby_frame.pbm", "wb") as f:
        f.write(b"P4\n800 480\n" + data)
    print(f"rendered {len(data)} bytes -> /tmp/standby_frame.pbm")
