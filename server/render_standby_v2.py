#!/usr/bin/env python3
"""reTerminal E1001 待机界面渲染 v2 — 现代化简洁设计.

设计语言 (调研自 epaper-components / Mudita Mindful Design / withintent):
- 零动画/渐变/半透明; 纯黑白 1-bit, 层级靠字号+线框+间距
- 区块化布局: 时钟区 / 日期区 / 天气卡片 / 待办列表
- 时钟用 Inter Bold 可变字体 (现代几何感), 中文用 Noto Sans CJK

输出: GxEPD2 native (0x00=black, 0xFF=white), 48000 bytes
"""
import io
import time
from PIL import Image, ImageDraw, ImageFont

W, H = 800, 480
BLACK = 0
WHITE = 1

# 字体
FONT_CJK_BOLD = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FONT_CJK_REG = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
FONT_CJK_MED = "/usr/share/fonts/opentype/noto/NotoSansCJK-Medium.ttc"
FONT_INTER = "/home/chenyang/reterminal-firmware/server/fonts/Inter.ttf"

_font_cache = {}


def _font(kind, size, weight=None):
    key = (kind, size, weight)
    if key in _font_cache:
        return _font_cache[key]
    if kind == "clock":
        f = ImageFont.truetype(FONT_INTER, size)
        try:
            f.set_variation_by_axes([14, weight or 700])
        except Exception:
            pass
    elif kind == "cjk-bold":
        f = ImageFont.truetype(FONT_CJK_BOLD, size)
    elif kind == "cjk-med":
        f = ImageFont.truetype(FONT_CJK_MED, size)
    else:
        f = ImageFont.truetype(FONT_CJK_REG, size)
    _font_cache[key] = f
    return f


def render_standby_frame(time_str=None, date_str=None,
                         weather="广州 晴 32°C", indoor="", todo="待办: 无") -> bytes:
    """渲染现代化待机界面 → GxEPD2 native 位图 bytes."""
    if time_str is None:
        time_str = time.strftime("%H:%M")
    if date_str is None:
        date_str = time.strftime("%m月%d日 %A")

    img = Image.new("1", (W, H), WHITE)
    draw = ImageDraw.Draw(img)

    f_clock = _font("clock", 96)
    f_ampm = _font("clock", 20, 500)
    f_date = _font("cjk-bold", 22)
    f_section = _font("cjk-bold", 16)
    f_weather = _font("cjk-reg", 18)
    f_todo = _font("cjk-reg", 17)
    f_footer = _font("cjk-reg", 14)

    # ── 顶栏: 左侧品牌, 右侧连接状态 ──────────────────────────
    draw.text((20, 14), "小墨桌面", font=_font("cjk-bold", 16), fill=BLACK)
    status = "● WiFi"  # 连接状态
    sw = draw.textlength(status, font=_font("cjk-reg", 13))
    draw.text((W - 20 - sw, 16), status, font=_font("cjk-reg", 13), fill=BLACK)
    # 顶栏分隔线
    draw.line((20, 44, W - 20, 44), fill=BLACK, width=2)

    # ── 时钟区 (居中大数字) ───────────────────────────────────
    tw = draw.textlength(time_str, font=f_clock)
    draw.text(((W - tw) / 2, 96), time_str, font=f_clock, fill=BLACK)

    # 日期 (时钟下方)
    dw = draw.textlength(date_str, font=f_date)
    draw.text(((W - dw) / 2, 210), date_str, font=f_date, fill=BLACK)

    # 时钟与日期之间细装饰线
    draw.line((W / 2 - 60, 190, W / 2 + 60, 190), fill=BLACK, width=1)

    # ── 底部双卡片: 环境(室外+室内) | 待办 ─────────────────────
    card_y = 268
    card_h = 152
    card_gap = 20
    card_w = (W - 40 - card_gap) / 2

    # 环境卡片 (室外天气 + 室内温湿度)
    x0, y0 = 20, card_y
    x1, y1 = x0 + card_w, y0 + card_h
    draw.rectangle((x0, y0, x1, y1), outline=BLACK, width=2)
    draw.text((x0 + 16, y0 + 12), "环境", font=f_section, fill=BLACK)
    draw.line((x0 + 16, y0 + 38, x1 - 16, y0 + 38), fill=BLACK, width=1)
    # 天气 icon 区 (简单图形: 太阳)
    icon_cx = x0 + card_w - 44
    icon_cy = y0 + 62
    r = 14
    draw.ellipse((icon_cx - r, icon_cy - r, icon_cx + r, icon_cy + r), outline=BLACK, width=2)
    for ang in range(0, 360, 45):
        import math
        ax, ay = icon_cx + math.cos(math.radians(ang)) * (r + 7), icon_cy + math.sin(math.radians(ang)) * (r + 7)
        bx, by = icon_cx + math.cos(math.radians(ang)) * (r + 12), icon_cy + math.sin(math.radians(ang)) * (r + 12)
        draw.line((ax, ay, bx, by), fill=BLACK, width=2)
    draw.text((x0 + 16, y0 + 50), weather, font=f_weather, fill=BLACK)
    # 室内温湿度 (无数据则隐藏)
    if indoor:
        draw.line((x0 + 16, y0 + 96, x1 - 16, y0 + 96), fill=BLACK, width=1)
        draw.text((x0 + 16, y0 + 104), indoor, font=_font("cjk-bold", 18), fill=BLACK)

    # 待办卡片
    x0, y0 = 20 + card_w + card_gap, card_y
    x1, y1 = x0 + card_w, y0 + card_h
    draw.rectangle((x0, y0, x1, y1), outline=BLACK, width=2)
    draw.text((x0 + 16, y0 + 12), "待办", font=f_section, fill=BLACK)
    draw.line((x0 + 16, y0 + 38, x1 - 16, y0 + 38), fill=BLACK, width=1)
    # 待办列表 (分隔线条目)
    todos = todo.split(",") if todo and todo != "待办: 无" else ["暂无待办"]
    ty = y0 + 54
    for item in todos[:4]:
        draw.ellipse((x0 + 16, ty + 4, x0 + 24, ty + 12), outline=BLACK, width=2)
        draw.text((x0 + 36, ty), item, font=f_todo, fill=BLACK)
        ty += 32

    # ── 底部操作提示 ─────────────────────────────────────────
    hint = "短按:对话   |   长按:阅读"
    hw = draw.textlength(hint, font=f_footer)
    draw.text(((W - hw) / 2, H - 26), hint, font=f_footer, fill=BLACK)

    return img.tobytes()


if __name__ == "__main__":
    data = render_standby_frame()
    img = Image.frombytes("1", (W, H), data, "raw", "1")
    img = img.convert("RGB").resize((W // 2, H // 2), Image.NEAREST)
    img.save("/home/chenyang/reterminal-firmware/docs/standby_v2.png")
    print(f"rendered {len(data)} bytes -> docs/standby_v2.png")
