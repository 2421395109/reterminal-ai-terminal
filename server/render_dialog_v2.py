#!/usr/bin/env python3
"""reTerminal E1001 对话界面渲染 v2 — 现代化聊天气泡布局.

设计语言 (与待机 v2 一致, 调研自 epaper-components / Mudita):
- 零动画/渐变/半透明; 纯 1-bit, 层级靠字号+线框+间距
- 顶栏: 品牌 + 状态指示 (聆听/思考/就绪)
- 气泡: 用户消息右侧黑底白字 (反色强调, 符合 E-Ink 状态编码), 赫墨左侧白底黑框圆角
- 支持多轮消息列表

输出: GxEPD2 native (0x00=black, 0xFF=white), 48000 bytes
"""
from PIL import Image, ImageDraw, ImageFont

W, H = 800, 480
BLACK = 0
WHITE = 1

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


def _wrap(draw, text, font, max_w):
    """逐字换行 (兼容中文)."""
    lines, cur = [], ""
    for ch in text:
        if ch == "\n":
            lines.append(cur)
            cur = ""
            continue
        if draw.textlength(cur + ch, font=font) <= max_w:
            cur += ch
        else:
            lines.append(cur)
            cur = ch
    if cur:
        lines.append(cur)
    return lines


def render_dialog_frame(messages=None, status="聆听中") -> bytes:
    """渲染对话界面 → GxEPD2 native 位图 bytes.

    messages: [(role, text), ...], role ∈ {"user", "ai"}
    """
    if not messages:
        messages = [("user", "今天广州天气怎么样？"),
                    ("ai", "主人稍等喵~ 让我看看广州今天的天气数据喵！")]

    img = Image.new("1", (W, H), WHITE)
    draw = ImageDraw.Draw(img)

    f_brand = _font("cjk-bold", 16)
    f_status = _font("cjk-reg", 13)
    f_msg = _font("cjk-reg", 18)
    f_time = _font("clock", 12, 500)
    f_footer = _font("cjk-reg", 14)

    # ── 顶栏: 品牌 + 状态 ─────────────────────────────────────
    draw.rectangle((0, 0, W, 44), fill=BLACK)
    draw.text((20, 13), "小墨对话", font=f_brand, fill=WHITE)
    # 状态点 + 文字
    dot_cx = W - 20 - draw.textlength(status, font=f_status) - 24
    draw.ellipse((dot_cx, 18, dot_cx + 8, 26), fill=WHITE)
    draw.text((dot_cx + 14, 15), status, font=f_status, fill=WHITE)

    # ── 对话区: 气泡列表 ──────────────────────────────────────
    margin = 16
    max_w = W - 2 * margin - 20      # 气泡最大内容宽
    y = 62

    for role, text in messages:
        lines = _wrap(draw, text, f_msg, max_w - 24)
        line_h = 30
        bubble_pad_x, bubble_pad_y = 12, 10
        bubble_h = len(lines) * line_h + 2 * bubble_pad_y

        if role == "user":
            # 用户: 右侧黑底白字气泡 (反色强调)
            lw = max(draw.textlength(l, font=f_msg) for l in lines)
            x0 = W - margin - lw - 2 * bubble_pad_x
            x1 = W - margin
            draw.rounded_rectangle((x0, y, x1, y + bubble_h), radius=8, fill=BLACK)
            ty = y + bubble_pad_y
            for l in lines:
                draw.text((x0 + bubble_pad_x, ty), l, font=f_msg, fill=WHITE)
                ty += line_h
        else:
            # 赫墨: 左侧白底黑框圆角气泡
            x0 = margin
            x1 = margin + max(draw.textlength(l, font=f_msg) for l in lines) + 2 * bubble_pad_x
            draw.rounded_rectangle((x0, y, x1, y + bubble_h), radius=8,
                                   outline=BLACK, width=2)
            ty = y + bubble_pad_y
            for l in lines:
                draw.text((x0 + bubble_pad_x, ty), l, font=f_msg, fill=BLACK)
                ty += line_h

        y += bubble_h + 14

    # ── 底部操作提示 ─────────────────────────────────────────
    hint = "短按:继续对话   |   30s 无操作返回待机"
    hw = draw.textlength(hint, font=f_footer)
    draw.text(((W - hw) / 2, H - 26), hint, font=f_footer, fill=BLACK)

    return img.tobytes()


if __name__ == "__main__":
    demo = [("user", "今天广州天气怎么样？"),
            ("ai", "主人稍等喵~ 让我看看广州今天的天气数据！"),
            ("user", "顺便帮我看看明天要带伞吗"),
            ("ai", "明天广州有阵雨，记得带伞喵~ 出门注意安全！(=^･ω･^=)")]
    data = render_dialog_frame(demo, status="对话中")
    img = Image.frombytes("1", (W, H), data, "raw", "1")
    img = img.convert("RGB").resize((W // 2, H // 2), Image.NEAREST)
    img.save("/home/chenyang/reterminal-firmware/docs/dialog_v2.png")
    print("rendered -> docs/dialog_v2.png")
