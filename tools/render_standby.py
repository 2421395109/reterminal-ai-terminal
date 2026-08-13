#!/usr/bin/env python3
"""渲染 reTerminal E1001 墨水屏待机界面模拟图 (按固件 display.cpp 布局, 真实数据)."""
from PIL import Image, ImageDraw, ImageFont

W, H = 800, 480
img = Image.new("RGB", (W, H), "white")
draw = ImageDraw.Draw(img)

FONT_BOLD = "/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc"
FONT_REG = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"

f_time = ImageFont.truetype(FONT_BOLD, 44)     # 时间大字
f_meta = ImageFont.truetype(FONT_REG, 18)      # 日期/天气
f_todo = ImageFont.truetype(FONT_REG, 16)      # 待办
f_footer = ImageFont.truetype(FONT_REG, 14)    # 底部提示

BLACK = (0, 0, 0)

time_str = "13:56"
date_str = "08月13日 Thursday"
weather_str = "广州 晴 32°C"
todo_str = "待办: 无"
hint = "短按:对话 | 长按:阅读"

def center(text, font, y):
    w = draw.textlength(text, font=font)
    draw.text(((W - w) / 2, y - 40), text, font=font, fill=BLACK)

# 时间 居中 y=80
center(time_str, f_time, 80)
# 日期 居中 y=120
center(date_str, f_meta, 120)
# 天气 x=16 y=170
draw.text((16, 170 - 18), weather_str, font=f_meta, fill=BLACK)
# 待办 x=16 y=220
draw.text((16, 220 - 16), todo_str, font=f_todo, fill=BLACK)
# 底部提示 居中 y=472
center(hint, f_footer, H - 8)

img = img.resize((W // 2, H // 2), Image.LANCZOS)
out = "/home/chenyang/reterminal-firmware/docs/standby_sim.png"
img.save(out)
print(out)
