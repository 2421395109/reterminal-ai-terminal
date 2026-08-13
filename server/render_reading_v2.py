#!/usr/bin/env python3
"""reTerminal E1001 阅读界面渲染 v3 — 横竖屏 + 黑体正文.

- 正文用 Noto Sans CJK (黑体, 方正悠黑到位后替换), 现代阅读质感
- 首行缩进 2 字符 (中文排版习惯), 段落间距, 版心左右留白
- 顶栏: 书名左 + 页码右 (黑底白字); 底部: 细进度条 + 操作提示
- 纯黑白 1-bit, 层级靠字号/线框/间距

横竖屏:
- landscape (默认): 800×480 横排, 每行 36 字, 约 16 行/页
- portrait: 按 480×800 竖版排版 (每行约 20 字, 约 20 行/页),
  渲染完成后顺时针旋转 90° 转成 800×480 位图; 用户把设备转 90° 看即竖屏

输出: GxEPD2 native (0x00=black, 0xFF=white), 48000 bytes
"""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

W, H = 800, 480
BLACK = 0
WHITE = 1

FONT_SERIF_REG = "/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc"
FONT_SERIF_BOLD = "/usr/share/fonts/opentype/noto/NotoSerifCJK-Bold.ttc"
FONT_CJK_BOLD = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FONT_CJK_REG = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"
# ⚠️ 方正悠黑 (FZYouHei) 待主人提供文件后替换此路径 (字体放 server/fonts/)
FONT_YOUHEI = "/home/chenyang/reterminal-firmware/server/fonts/FZYouHei.ttf"
FONT_INTER = "/home/chenyang/reterminal-firmware/server/fonts/Inter.ttf"

# 每页字符数估算 (横/竖), 与服务端分页一致
CHARS_PER_PAGE = {"landscape": 576, "portrait": 400}

_font_cache = {}


def _font(kind, size, weight=None):
    key = (kind, size, weight)
    if key in _font_cache:
        return _font_cache[key]
    if kind == "body":
        # 优先方正悠黑, 缺失则回退思源黑体
        try:
            f = ImageFont.truetype(FONT_YOUHEI, size)
        except Exception:
            f = ImageFont.truetype(FONT_CJK_REG, size)
    elif kind == "body-bold":
        try:
            f = ImageFont.truetype(FONT_YOUHEI, size)
        except Exception:
            f = ImageFont.truetype(FONT_CJK_BOLD, size)
    elif kind == "serif":
        f = ImageFont.truetype(FONT_SERIF_REG, size)
    elif kind == "serif-bold":
        f = ImageFont.truetype(FONT_SERIF_BOLD, size)
    elif kind == "clock":
        f = ImageFont.truetype(FONT_INTER, size)
        try:
            f.set_variation_by_axes([14, weight or 700])
        except Exception:
            pass
    elif kind == "cjk-bold":
        f = ImageFont.truetype(FONT_CJK_BOLD, size)
    else:
        f = ImageFont.truetype(FONT_CJK_REG, size)
    _font_cache[key] = f
    return f


def _wrap_paragraph(draw, text, font, max_w, indent_w=0):
    """按段落换行, 支持首行缩进 (indent_w 像素)."""
    lines, cur = [], ""
    first = True
    used = indent_w
    for ch in text:
        if ch == "\n":
            lines.append(cur)
            cur, first, used = "", True, indent_w
            continue
        if draw.textlength(cur + ch, font=font) + used <= max_w:
            cur += ch
        else:
            lines.append(cur)
            cur, first, used = ch, False, 0
    if cur:
        lines.append(cur)
    return lines


def render_reading_frame(page_text: str, page_no: int, total_pages: int,
                         title: str = "阅读模式",
                         orientation: str = "landscape") -> bytes:
    """渲染单页 → GxEPD2 native 位图 bytes.

    orientation: "landscape" (800×480 横排) 或 "portrait" (480×800 竖排, 输出前旋转回 800×480).
    """
    portrait = orientation == "portrait"
    # ── 布局参数 (横/竖) ──────────────────────────────
    if portrait:
        PW, PH = 480, 800
        f_title = _font("cjk-bold", 16)
        f_page = _font("clock", 14, 500)
        f_body = _font("body", 20)
        f_footer = _font("cjk-reg", 13)
        margin_x = 36
        y_start, line_h, indent = 66, 32, 2 * 20
    else:
        PW, PH = W, H
        f_title = _font("cjk-bold", 16)
        f_page = _font("clock", 14, 500)
        f_body = _font("body", 20)
        f_footer = _font("cjk-reg", 13)
        margin_x = 56
        y_start, line_h, indent = 66, 34, 2 * 20

    img = Image.new("1", (PW, PH), WHITE)
    draw = ImageDraw.Draw(img)

    # ── 顶栏: 书名左 + 页码右 (黑底白字) ────────────────────
    draw.rectangle((0, 0, PW, 40), fill=BLACK)
    draw.text((20, 11), title, font=f_title, fill=WHITE)
    page_str = f"{page_no} / {total_pages}"
    pw = draw.textlength(page_str, font=f_page)
    draw.text((PW - 20 - pw, 12), page_str, font=f_page, fill=WHITE)

    # ── 正文: 黑体 20px, 首行缩进 2 字符, 版心居中 ──────────
    body_w = PW - 2 * margin_x
    y = y_start

    # 按段落拆分 (空行分隔)
    paragraphs = [p.strip() for p in page_text.replace("\r\n", "\n").split("\n")]
    paragraphs = [p for p in paragraphs if p]

    for para in paragraphs:
        lines = _wrap_paragraph(draw, para, f_body, body_w, indent)
        for i, line in enumerate(lines):
            x0 = margin_x + (indent if i == 0 else 0)
            draw.text((x0, y), line, font=f_body, fill=BLACK)
            y += line_h
            if y > PH - 70:   # 预留底栏
                break
        y += line_h // 2    # 段落间距
        if y > PH - 70:
            break

    # ── 底部: 进度条 + 操作提示 ─────────────────────────────
    bar_y = PH - 44
    draw.line((margin_x, bar_y, PW - margin_x, bar_y), fill=BLACK, width=1)
    if total_pages > 0:
        frac = page_no / total_pages
        bar_x1 = margin_x + int((PW - 2 * margin_x) * frac)
        draw.rectangle((margin_x, bar_y - 3, bar_x1, bar_y + 3), fill=BLACK)

    hint = "◀ 上一页   下一页 ▶    |    长按退出    右长按转屏"
    hw = draw.textlength(hint, font=f_footer)
    draw.text(((PW - hw) / 2, PH - 26), hint, font=f_footer, fill=BLACK)

    if portrait:
        # 竖版渲染完成后顺时针旋转 90° → 800×480, 用户把设备右转 90° 看即竖屏
        img = img.transpose(Image.ROTATE_270)
        # 旋转后宽高 800×480, 但 PIL transpose 会交换尺寸
        assert img.size == (W, H), f"rotated size {img.size}"
    return img.tobytes()


if __name__ == "__main__":
    sample = (
        "第二章 阅读模式说明\n\n"
        "在阅读模式下，我会把服务器上的文本内容分页显示在墨水屏上。"
        "每一页大约可以容纳五百多字，正文使用衬线宋体，配合首行缩进和段落间距，"
        "阅读体验更接近纸质书。\n\n"
        "你可以用左右按键翻页，长按中间的按键退出阅读模式，回到待机界面。"
        "阅读内容放在服务器的 reading.txt 文件里，随便放什么文本都可以，"
        "我会自动分页。\n\n"
        "第三章 未来的扩展\n\n"
        "后续还可以支持网页文章推送、RSS 订阅推送，甚至帮你抓取网络小说的章节，"
        "让这台墨水屏真正成为你的专属阅读器。"
    )
    data = render_reading_frame(sample, 2, 5, title="三体 · 阅读模式")
    img = Image.frombytes("1", (W, H), data, "raw", "1")
    img = img.convert("RGB").resize((W // 2, H // 2), Image.NEAREST)
    img.save("/home/chenyang/reterminal-firmware/docs/reading_v2.png")
    print("rendered -> docs/reading_v2.png")
