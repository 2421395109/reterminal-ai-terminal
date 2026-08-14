#!/usr/bin/env python3
"""reTerminal E1001 待机界面渲染 v3 — 时间左上(1/4屏) + OpenCode Go 用量右上.

布局 (800×480, 四分之一 = 400×240):
- 左上象限 (0,0)-(400,240): 遥测顶行(品牌/版本/室内温湿度/WiFi/电池) + 大时钟 + 装饰线 + 日期
- 右上象限 (400,0)-(800,240): OpenCode Go 用量卡 (滚动5h/周/月 三窗口进度条 + 重置时间)
- 下半屏 (0,240)-(800,480): 天气卡(含出行建议) + 待办卡

设计语言: 零动画/渐变/半透明; 纯黑白 1-bit; 层级靠字号+线框+间距.
输出: GxEPD2 native (0x00=black, 0xFF=white), 48000 bytes
"""
import math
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
    draw.ellipse((cx - 3, cy_base - 3, cx + 3, cy_base + 3), fill=BLACK)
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


def _draw_usage_bar(draw, x, y, w, h, pct):
    """1-bit 进度条: 2px 边框 + 按百分比黑填充. pct=None 显示空框 (查询失败)."""
    draw.rectangle((x, y, x + w, y + h), outline=BLACK, width=2)
    if pct is None:
        return
    pct = max(0.0, min(100.0, float(pct)))
    fw = int(round((w - 4) * pct / 100))
    if fw > 0:
        draw.rectangle((x + 2, y + 2, x + 2 + fw - 1, y + h - 2), fill=BLACK)


def _local_hhmm(iso: str) -> str:
    """ISO8601 UTC → 本地 HH:MM."""
    try:
        from datetime import datetime
        dt = datetime.fromisoformat(iso.replace("Z", "+00:00"))
        return dt.astimezone().strftime("%H:%M")
    except Exception:
        return ""


# ── 时钟局部刷新区域 (与 render_standby_frame 时钟坐标严格一致) ──
# 整帧中时钟: text((400-tw)/2, 64), Inter 96px 数字 y≈87..158, 装饰线 y=180。
# 区域固定尺寸避免残影: 覆盖数字+装饰线, 不碰日期(190)。
CLOCK_REGION = {"x": 30, "y": 60, "w": 350, "h": 122}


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
    draw.text(((400 - tw) / 2 - rx, 64 - ry), time_str, font=f_clock, fill=BLACK)
    # 装饰线 (整帧中 y=180, 区域内重画保持连续)
    draw.line((200 - 60 - rx, 180 - ry, 200 + 60 - rx, 180 - ry), fill=BLACK, width=1)
    return img.tobytes(), rx, ry, rw, rh


def render_standby_frame(time_str=None, date_str=None,
                         weather="广州 晴 32°C", indoor="", advice="", todo="待办: 无",
                         go_usage=None, version=None, rssi=None, battery=None) -> bytes:
    """渲染待机界面 v3 → GxEPD2 native 位图 bytes.

    go_usage: opencode-go 用量 dict {"rolling": {percent,resetsAt}, ...}; None 显示 "--".
    version:  固件版本号 (如 "1.0.7"), 左上角品牌后; None 显示 "v--".
    indoor:   室内温湿度 (如 "28.5°C / 62%"), 左上品牌行; 空则隐藏.
    advice:   天气卡片内的出行建议 (简短一句); 空则显示占位.
    rssi/battery: 顶行遥测 (WiFi 格数 / 电池百分比).
    """
    if time_str is None:
        time_str = time.strftime("%H:%M")
    if date_str is None:
        date_str = time.strftime("%m月%d日 %A")

    img = Image.new("1", (W, H), WHITE)
    draw = ImageDraw.Draw(img)

    f_clock = _font("clock", 96)
    f_date = _font("cjk-bold", 22)
    f_section = _font("cjk-bold", 16)
    f_weather = _font("cjk-reg", 18)
    f_advice = _font("cjk-reg", 16)
    f_todo = _font("cjk-reg", 17)
    f_brand = _font("cjk-bold", 16)
    f_meta = _font("cjk-reg", 13)
    f_usage = _font("cjk-reg", 14)

    # ══ 左上象限 (0..400, 0..240): 遥测顶行 + 大时钟 + 日期 ══════════
    # 顶行: 品牌+版本+室内温湿度(左), WiFi+电池(右, 象限右上角)
    draw.text((24, 18), "小墨桌面", font=f_brand, fill=BLACK)
    vtext = ("v" + version) if version else "v--"
    vx = 24 + draw.textlength("小墨桌面", font=f_brand) + 5
    draw.text((vx, 21), vtext, font=f_meta, fill=BLACK)
    if indoor:
        ix = vx + draw.textlength(vtext, font=f_meta) + 14
        draw.text((ix, 21), indoor, font=f_meta, fill=BLACK)

    bat_y = 17
    bat_x = 400 - 20 - 38          # 象限右缘内缩 20 (含正极突起)
    pct_text = f"{battery}%" if battery is not None else "--"
    ptw = draw.textlength(pct_text, font=f_meta)
    draw.text((bat_x - 8 - ptw, bat_y + 2), pct_text, font=f_meta, fill=BLACK)
    _draw_battery_icon(draw, bat_x, bat_y, battery)
    wifi_cx = bat_x - 16 - ptw - 8 - 14   # 扇形图标底部中心
    _draw_wifi_icon(draw, wifi_cx, bat_y + 22, _rssi_level(rssi))

    # 大时钟 (左上象限水平居中, y=64 → 数字像素 y≈87..158)
    tw = draw.textlength(time_str, font=f_clock)
    draw.text(((400 - tw) / 2, 64), time_str, font=f_clock, fill=BLACK)
    # 装饰线 (时钟与日期之间, 亦为局部刷新区域底边)
    draw.line((200 - 60, 180, 200 + 60, 180), fill=BLACK, width=1)
    # 日期
    dw = draw.textlength(date_str, font=f_date)
    draw.text(((400 - dw) / 2, 190), date_str, font=f_date, fill=BLACK)

    # ══ 右上象限 (400..800, 0..240): OpenCode Go 用量卡 ══════════════
    gx0, gy0, gw, gh = 404, 16, 372, 208
    draw.rounded_rectangle((gx0, gy0, gx0 + gw, gy0 + gh), radius=14, outline=BLACK, width=3)
    draw.text((gx0 + 18, gy0 + 14), "OpenCode Go", font=f_section, fill=BLACK)
    draw.line((gx0 + 18, gy0 + 42, gx0 + gw - 18, gy0 + 42), fill=BLACK, width=2)

    labels = [("5h", "rolling"), ("周", "weekly"), ("月", "monthly")]
    bar_x = gx0 + 64
    bar_w = 200
    pct_x = bar_x + bar_w + 14
    ry = gy0 + 60
    for label, win_key in labels:
        draw.text((gx0 + 18, ry), label, font=f_usage, fill=BLACK)
        win = (go_usage or {}).get(win_key) if go_usage else None
        pct = win.get("percent") if win else None
        _draw_usage_bar(draw, bar_x, ry + 6, bar_w, 16, pct)
        ptext = f"{int(round(pct))}%" if pct is not None else "--"
        draw.text((pct_x, ry + 7), ptext, font=f_usage, fill=BLACK)
        ry += 46
    # 卡片底部: 滚动(5h)窗口重置时间
    if go_usage and go_usage.get("rolling", {}).get("resetsAt"):
        t = _local_hhmm(go_usage["rolling"]["resetsAt"])
        draw.text((gx0 + 18, gy0 + gh - 30),
                  f"滚动窗口 {t} 重置" if t else "滚动窗口重置时间未知",
                  font=f_meta, fill=BLACK)
    else:
        draw.text((gx0 + 18, gy0 + gh - 30), "用量查询失败, 稍后重试", font=f_meta, fill=BLACK)

    # ══ 下半屏 (0..480 y): 天气(含出行建议) | 待办 双卡片 ════════════
    card_y = 256
    card_h = 196
    card_gap = 20
    card_w = (W - 40 - card_gap) / 2
    radius = 14

    # 天气卡片 (室外天气 + 出行建议)
    x0, y0 = 20, card_y
    x1, y1 = x0 + card_w, y0 + card_h
    draw.rounded_rectangle((x0, y0, x1, y1), radius=radius, outline=BLACK, width=3)
    draw.text((x0 + 18, y0 + 14), "天气", font=f_section, fill=BLACK)
    draw.line((x0 + 18, y0 + 42, x1 - 18, y0 + 42), fill=BLACK, width=2)
    icon_cx = x0 + card_w - 48
    icon_cy = y0 + 66
    r = 14
    draw.ellipse((icon_cx - r, icon_cy - r, icon_cx + r, icon_cy + r), outline=BLACK, width=2)
    for ang in range(0, 360, 45):
        ax, ay = icon_cx + math.cos(math.radians(ang)) * (r + 7), icon_cy + math.sin(math.radians(ang)) * (r + 7)
        bx, by = icon_cx + math.cos(math.radians(ang)) * (r + 12), icon_cy + math.sin(math.radians(ang)) * (r + 12)
        draw.line((ax, ay, bx, by), fill=BLACK, width=2)
    draw.text((x0 + 18, y0 + 54), weather, font=f_weather, fill=BLACK)
    draw.line((x0 + 18, y0 + 104, x1 - 18, y0 + 104), fill=BLACK, width=1)
    adv = advice or "今日出行请注意天气变化"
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
    todos = todo.split(",") if todo and todo != "待办: 无" else ["暂无待办"]
    ty = y0 + 60
    for item in todos[:5]:
        draw.ellipse((x0 + 18, ty + 4, x0 + 26, ty + 12), outline=BLACK, width=2)
        draw.text((x0 + 38, ty), item, font=f_todo, fill=BLACK)
        ty += 32

    return img.tobytes()


if __name__ == "__main__":
    # 预览: 用模拟用量数据看进度条效果 (真实环境由 terminal_api 传实时数据)
    demo_usage = {
        "rolling": {"percent": 35, "resetsAt": "2026-08-14T08:00:51.290Z"},
        "weekly": {"percent": 12, "resetsAt": "2026-08-17T00:00:00.290Z"},
        "monthly": {"percent": 8, "resetsAt": "2026-09-14T02:54:23.290Z"},
    }
    data = render_standby_frame(
        time_str="14:32", date_str="08月14日 星期五",
        weather="广州 晴 32°C", indoor="室内 28.5°C / 62%",
        advice="天气炎热, 建议穿短袖, 注意防暑降温。",
        go_usage=demo_usage, version="1.0.7", rssi=-55, battery=78,
    )
    img = Image.frombytes("1", (W, H), data, "raw", "1")
    # 原始分辨率 RGB 图 (与墨水屏像素 1:1, 800×480) — 发布用
    img.convert("RGB").save("/home/chenyang/reterminal-firmware/docs/standby_v3.png")
    # 2x 硬边放大版 (NEAREST 保持像素硬边, 网页展示更醒目)
    img.convert("RGB").resize((W * 2, H * 2), Image.NEAREST).save(
        "/home/chenyang/reterminal-firmware/docs/standby_v3_2x.png")
    print(f"rendered {len(data)} bytes -> docs/standby_v3.png (800x480) + standby_v3_2x.png (1600x960)")
