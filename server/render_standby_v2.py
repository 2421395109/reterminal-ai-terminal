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


def _draw_wifi_icon(draw, cx, cy_base, level):
    """手机经典扇形 WiFi 图标: 底部中心点 + 向上张开的扇形波纹. level=0..4."""
    # 底部中心圆点
    draw.ellipse((cx - 3, cy_base - 3, cx + 3, cy_base + 3), fill=BLACK)
    # 4 段波纹弧: 圆心=底部点, 跨度 120° (210°~330°, 经正上方 270°), 像扇子一样张开
    radii = [7, 12, 17, 22]
    for i in range(4):
        r = radii[i]
        if i < level:
            draw.arc((cx - r, cy_base - r, cx + r, cy_base + r),
                     210, 330, fill=BLACK, width=3)


def _draw_battery_icon(draw, x, y, pct):
    """电池图标: 圆角矩形外壳 + 正极突起 + 按百分比 4 段填充. pct=None 时显示空框."""
    w, h = 34, 16
    draw.rounded_rectangle((x, y, x + w, y + h), radius=3, outline=BLACK, width=2)
    draw.rectangle((x + w, y + 5, x + w + 4, y + 11), outline=BLACK, width=2)
    inner_x0, inner_y0, inner_x1, inner_y1 = x + 3, y + 3, x + w - 3, y + h - 3
    segs = 0
    if pct is not None:
        segs = int(round(max(0, min(100, pct)) / 25.0))
    seg_w = (inner_x1 - inner_x0) / 4.0
    for i in range(segs):
        draw.rounded_rectangle((inner_x0 + i * seg_w, inner_y0,
                                inner_x0 + (i + 1) * seg_w - 1, inner_y1),
                               radius=1, fill=BLACK)


def _rssi_level(rssi):
    """RSSI(dBm) → 信号格数 0-4."""
    if rssi is None:
        return 0
    if rssi >= -50:
        return 4
    if rssi >= -60:
        return 3
    if rssi >= -70:
        return 2
    if rssi >= -80:
        return 1
    return 0


# ── 时钟局部刷新区域 (与 render_standby_frame 的时钟坐标严格一致) ──
# 整帧中时钟: text((W-tw)/2, 96), Inter 96px 数字占 y≈119..190 (bbox 96+23..96+94),
# 装饰线 y=190。区域固定尺寸避免残影: 覆盖数字+装饰线, 不碰日期(210)。
CLOCK_REGION = {"x": 220, "y": 100, "w": 360, "h": 106}


def render_clock_region(time_str: str | None = None) -> tuple[bytes, int, int, int, int]:
    """渲染待机页时钟局部刷新区域 (固定区域, 含时钟数字+装饰线, 背景白).

    返回 (区域位图 bytes, x, y, w, h). 固件局部刷新该区域即可让分钟走准,
    无需整屏刷新 (0.4s vs 4s).
    """
    if time_str is None:
        time_str = time.strftime("%H:%M")
    rx, ry, rw, rh = CLOCK_REGION["x"], CLOCK_REGION["y"], CLOCK_REGION["w"], CLOCK_REGION["h"]
    img = Image.new("1", (rw, rh), WHITE)
    draw = ImageDraw.Draw(img)
    f_clock = _font("clock", 96)
    tw = draw.textlength(time_str, font=f_clock)
    # 与 render_standby_frame 完全一致的坐标, 减去区域原点 (相对区域)
    draw.text(((W - tw) / 2 - rx, 96 - ry), time_str, font=f_clock, fill=BLACK)
    # 装饰线 (整帧中 y=190, 区域底部, 重画保持连续)
    draw.line((W / 2 - 60 - rx, 190 - ry, W / 2 + 60 - rx, 190 - ry), fill=BLACK, width=1)
    return img.tobytes(), rx, ry, rw, rh


def render_standby_frame(time_str=None, date_str=None,
                         weather="广州 晴 32°C", indoor="", advice="", todo="待办: 无",
                         version=None, rssi=None, battery=None) -> bytes:
    """渲染现代化待机界面 → GxEPD2 native 位图 bytes.

    version: 固件版本号 (如 "1.0.1"), 显示在左上角品牌后; None 显示 "v--".
    indoor:  室内温湿度 (如 "28.5°C / 62%"), 显示在顶栏品牌/版本右侧; 空则隐藏.
    advice:  天气卡片内的出行建议 (简短一句); 空则显示占位.
    rssi:    WiFi 信号强度 dBm, 转 0-4 格扇形图标; None 显示 0 格.
    battery: 电池电量百分比 0-100, 画电池图标 + 百分比文字; None 显示 "--".
    """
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
    f_advice = _font("cjk-reg", 16)
    f_todo = _font("cjk-reg", 17)
    f_footer = _font("cjk-reg", 14)
    f_brand = _font("cjk-bold", 16)
    f_meta = _font("cjk-reg", 13)

    # ── 顶栏: 左侧品牌+版本+室内温湿度, 右侧 WiFi 信号 + 电量 ──────
    draw.text((20, 14), "小墨桌面", font=f_brand, fill=BLACK)
    vtext = ("v" + version) if version else "v--"
    vx = 20 + draw.textlength("小墨桌面", font=f_brand) + 5
    draw.text((vx, 17), vtext, font=f_meta, fill=BLACK)
    if indoor:
        ix = vx + draw.textlength(vtext, font=f_meta) + 16
        draw.text((ix, 17), indoor, font=f_meta, fill=BLACK)

    # 右上: 电池图标 + 百分比文字, 再左 WiFi 图标
    bat_y = 13
    bat_x = W - 20 - 38          # 含正极突起
    pct_text = f"{battery}%" if battery is not None else "--"
    ptw = draw.textlength(pct_text, font=f_meta)
    draw.text((bat_x - 8 - ptw, bat_y + 2), pct_text, font=f_meta, fill=BLACK)
    _draw_battery_icon(draw, bat_x, bat_y, battery)
    wifi_cx = bat_x - 16 - ptw - 8 - 14   # 扇形图标底部中心
    _draw_wifi_icon(draw, wifi_cx, bat_y + 22, _rssi_level(rssi))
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

    # ── 底部双卡片: 天气(含出行建议) | 待办 (圆角+加粗边框, 加高填充原按键提示区) ──
    card_y = 268
    card_h = 174            # 原 152, 加高填充底部提示位置 (底边 442, 距屏底 38)
    card_gap = 20
    card_w = (W - 40 - card_gap) / 2
    radius = 14             # 圆角半径

    # 天气卡片 (室外天气 + 出行建议)
    x0, y0 = 20, card_y
    x1, y1 = x0 + card_w, y0 + card_h
    draw.rounded_rectangle((x0, y0, x1, y1), radius=radius, outline=BLACK, width=3)
    draw.text((x0 + 18, y0 + 14), "天气", font=f_section, fill=BLACK)
    draw.line((x0 + 18, y0 + 42, x1 - 18, y0 + 42), fill=BLACK, width=2)
    # 天气 icon 区 (简单图形: 太阳)
    icon_cx = x0 + card_w - 48
    icon_cy = y0 + 66
    r = 14
    draw.ellipse((icon_cx - r, icon_cy - r, icon_cx + r, icon_cy + r), outline=BLACK, width=2)
    for ang in range(0, 360, 45):
        import math
        ax, ay = icon_cx + math.cos(math.radians(ang)) * (r + 7), icon_cy + math.sin(math.radians(ang)) * (r + 7)
        bx, by = icon_cx + math.cos(math.radians(ang)) * (r + 12), icon_cy + math.sin(math.radians(ang)) * (r + 12)
        draw.line((ax, ay, bx, by), fill=BLACK, width=2)
    draw.text((x0 + 18, y0 + 54), weather, font=f_weather, fill=BLACK)
    # 出行建议 (简短一句, 超长截断)
    draw.line((x0 + 18, y0 + 104, x1 - 18, y0 + 104), fill=BLACK, width=1)
    adv = advice or "今日出行请注意天气变化"
    # 卡片内一行约 20 个中文字 (16px), 截断加省略号
    max_chars = 19
    if len(adv) > max_chars:
        adv = adv[:max_chars] + "…"
    draw.text((x0 + 18, y0 + 116), adv, font=f_advice, fill=BLACK)

    # 待办卡片
    x0, y0 = 20 + card_w + card_gap, card_y
    x1, y1 = x0 + card_w, y0 + card_h
    draw.rounded_rectangle((x0, y0, x1, y1), radius=radius, outline=BLACK, width=3)
    draw.text((x0 + 18, y0 + 14), "待办", font=f_section, fill=BLACK)
    draw.line((x0 + 18, y0 + 42, x1 - 18, y0 + 42), fill=BLACK, width=2)
    # 待办列表 (分隔线条目)
    todos = todo.split(",") if todo and todo != "待办: 无" else ["暂无待办"]
    ty = y0 + 60
    for item in todos[:5]:
        draw.ellipse((x0 + 18, ty + 4, x0 + 26, ty + 12), outline=BLACK, width=2)
        draw.text((x0 + 38, ty), item, font=f_todo, fill=BLACK)
        ty += 32

    return img.tobytes()


if __name__ == "__main__":
    data = render_standby_frame()
    img = Image.frombytes("1", (W, H), data, "raw", "1")
    img = img.convert("RGB").resize((W // 2, H // 2), Image.NEAREST)
    img.save("/home/chenyang/reterminal-firmware/docs/standby_v2.png")
    print(f"rendered {len(data)} bytes -> docs/standby_v2.png")
