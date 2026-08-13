#!/usr/bin/env python3
"""reTerminal E1001 阅读模式渲染 — 服务器端 PIL 渲染 800x480 1bit 位图.

设计 (按既定方案):
- 纯黑白正文, 18px 字体 (Noto Sans CJK), 约 36字/行 × 16行 ≈ 576字/页
- 顶栏 (标题+页码) / 底栏 (操作提示) 用黑底白字区分层级
- 翻页走全局刷新 (4s) 防残影 — 固件端控制, 此处仅渲染
- 输出: GxEPD2 native (0x00=black, 0xFF=white), 48000 bytes
"""
import os
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

W, H = 800, 480
FONT_BOLD = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FONT_REG = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"

READING_FILE = os.path.expanduser("~/reterminal-firmware/server/reading.txt")

# 版心参数
MARGIN_X = 30
MARGIN_TOP = 56
LINE_H = 34       # 行距 (18px 字号 + 间距)
MAX_LINES = 12    # 实际可容纳 16 行, 留 12 行防溢出
PAGE_CHARS = MAX_LINES * 22  # 每页约 264 字 (22字/行 × 12行, 保守)


def _wrap_text(draw, text, font, max_w):
    """逐字换行, 兼容中文."""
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


def read_reading_file() -> list[str]:
    """读取阅读 TXT 并按页切分."""
    if not os.path.isfile(READING_FILE):
        return ["（暂无阅读内容，请将 TXT 放到 server/reading.txt）"]
    text = Path(READING_FILE).read_text(encoding="utf-8")
    return split_pages(text)


def split_pages(text: str, chars_per_page: int = PAGE_CHARS) -> list[str]:
    """按字符数切分文本为页 (初期简化: 固定字符数, 不按行重排)."""
    text = text.replace("\r\n", "\n").strip()
    if not text:
        return ["（暂无内容）"]
    return [text[i:i + chars_per_page] for i in range(0, len(text), chars_per_page)]


def render_reading_frame(page_text: str, page_no: int, total_pages: int,
                         title: str = "阅读模式") -> bytes:
    """渲染单页 → GxEPD2 native 位图 bytes."""
    img = Image.new("1", (W, H), 1)   # 1=white
    draw = ImageDraw.Draw(img)
    BLACK = 0
    WHITE = 1

    f_header = ImageFont.truetype(FONT_BOLD, 16)
    f_body = ImageFont.truetype(FONT_REG, 18)
    f_footer = ImageFont.truetype(FONT_REG, 14)

    # --- 顶栏: 黑底白字 (标题居左 + 页码居右) ---
    draw.rectangle((0, 0, W, 36), fill=BLACK)
    draw.text((16, 10), title, font=f_header, fill=WHITE)
    page_str = f"{page_no}/{total_pages}"
    pw = draw.textlength(page_str, font=f_header)
    draw.text((W - 16 - pw, 10), page_str, font=f_header, fill=WHITE)

    # --- 正文: 纯黑白, 18px, 左对齐 ---
    y = MARGIN_TOP
    max_w = W - 2 * MARGIN_X
    for line in _wrap_text(draw, page_text, f_body, max_w)[:MAX_LINES]:
        draw.text((MARGIN_X, y), line, font=f_body, fill=BLACK)
        y += LINE_H

    # --- 底栏: 操作提示 ---
    hint = "← 上一页  右→ 下一页  |  长按退出"
    hw = draw.textlength(hint, font=f_footer)
    draw.text(((W - hw) / 2, H - 30), hint, font=f_footer, fill=BLACK)

    return img.tobytes()


if __name__ == "__main__":
    # 测试渲染
    test = "赫墨是一只猫娘 AI 助手。\n" * 40
    pages = split_pages(test)
    print(f"test pages: {len(pages)}")
    data = render_reading_frame(pages[0], 1, len(pages))
    img = Image.frombytes("1", (W, H), data, "raw", "1")
    img.convert("RGB").resize((W // 2, H // 2), Image.NEAREST).save(
        "/home/chenyang/reterminal-firmware/docs/reading_sim.png")
    print(f"rendered {len(data)} bytes")
