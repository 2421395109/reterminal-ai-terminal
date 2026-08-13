#!/usr/bin/env python3
"""渲染 reTerminal E1001 对话界面 — 用户消息右 / 赫墨左 (聊天式).

输出: PNG 预览 + GxEPD2 native 位图 bytes (0x00=black, 0xFF=white).
"""
import time
from PIL import Image, ImageDraw, ImageFont

W, H = 800, 480
FONT_BOLD = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FONT_REG = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"


def _wrap(draw, text, font, max_w):
    """简单中文换行."""
    lines, cur = [], ""
    for ch in text:
        if draw.textlength(cur + ch, font=font) <= max_w:
            cur += ch
        else:
            lines.append(cur)
            cur = ch
    if cur:
        lines.append(cur)
    return lines


def render_dialog_frame(user_msg="今天广州天气怎么样？",
                        ai_msg="主人稍等喵~ 让我看看广州今天的天气数据喵！"
                               "今天广州多云转晴，气温26-32度，湿度较大，"
                               "偶尔会有阵雨，记得带伞出门喵~") -> bytes:
    img = Image.new("1", (W, H), 1)
    draw = ImageDraw.Draw(img)
    BLACK = 0
    WHITE = 1

    f_header = ImageFont.truetype(FONT_BOLD, 16)
    f_user = ImageFont.truetype(FONT_REG, 18)
    f_ai = ImageFont.truetype(FONT_REG, 18)
    f_footer = ImageFont.truetype(FONT_REG, 14)

    # --- 顶栏 ---
    draw.rectangle((0, 0, W, 36), fill=BLACK)
    tw = draw.textlength("小墨对话", font=f_header)
    draw.text(((W - tw) / 2, 10), "小墨对话", font=f_header, fill=WHITE)

    y = 56
    MARGIN = 12
    BUBBLE_MAX = 560  # 气泡最大宽度

    # --- 用户消息 (右侧) ---
    for line in _wrap(draw, user_msg, f_user, BUBBLE_MAX):
        lw = draw.textlength(line, font=f_user)
        x0 = W - MARGIN - lw - 16
        draw.rectangle((x0, y - 14, W - MARGIN, y + 20), outline=BLACK, width=2)
        draw.text((x0 + 8, y - 12), line, font=f_user, fill=BLACK)
        y += 38
    y += 12

    # --- AI 消息 (左侧) ---
    for line in _wrap(draw, ai_msg, f_ai, BUBBLE_MAX):
        lw = draw.textlength(line, font=f_ai)
        draw.rectangle((MARGIN, y - 14, MARGIN + lw + 16, y + 20), outline=BLACK, width=2)
        draw.text((MARGIN + 8, y - 12), line, font=f_ai, fill=BLACK)
        y += 38

    # --- 底部提示 ---
    hint = "短按:继续对话 | 30s无操作返回待机"
    hw = draw.textlength(hint, font=f_footer)
    draw.text(((W - hw) / 2, H - 24), hint, font=f_footer, fill=BLACK)

    return img.tobytes()  # 48000 bytes, 0=black, 1=white


if __name__ == "__main__":
    data = render_dialog_frame()
    img = Image.frombytes("1", (W, H), data, "raw", "1")
    img = img.convert("RGB").resize((W // 2, H // 2), Image.NEAREST)
    out = "/home/chenyang/reterminal-firmware/docs/dialog_sim.png"
    img.save(out)
    print(f"saved {out}")
