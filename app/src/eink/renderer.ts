import { quantizeTo1Bit, SCREEN_H, SCREEN_W, type PackedBitmapResult } from "./dither";
import type {
  AgyUsageData,
  AppSettings,
  ClockRegionRect,
  TelemetryData,
  TodoItem,
  WallpaperItem,
  WeatherData,
  WidgetId,
} from "../types";

export interface RenderInput {
  now: Date;
  settings: AppSettings;
  todos: TodoItem[];
  weather: WeatherData | null;
  agy: AgyUsageData | null;
  telemetry: TelemetryData | null;
  wallpaper: WallpaperItem | null;
}

export interface RenderedFrame extends PackedBitmapResult {
  clockRegion: ClockRegionRect | null;
}

const FONT_SANS =
  '"SF Pro Display", "Inter", "PingFang SC", "Hiragino Sans GB", "Microsoft YaHei", system-ui, sans-serif';
const FONT_MONO =
  '"SF Mono", "JetBrains Mono", "Cascadia Mono", ui-monospace, monospace';

const WEEKDAYS_ZH = ["周日", "周一", "周二", "周三", "周四", "周五", "周六"];

function formatTime(d: Date): string {
  const hh = String(d.getHours()).padStart(2, "0");
  const mm = String(d.getMinutes()).padStart(2, "0");
  return `${hh}:${mm}`;
}

function formatDateZh(d: Date): string {
  const m = d.getMonth() + 1;
  const day = d.getDate();
  const wk = WEEKDAYS_ZH[d.getDay()];
  return `${m}月${day}日 · ${wk}`;
}

function formatIndoor(t: TelemetryData | null): string | null {
  if (!t || t.temp_c === null || t.hum_rh === null) return null;
  return `室内 ${t.temp_c.toFixed(1)}°C / ${Math.round(t.hum_rh)}%`;
}

function roundRectPath(
  ctx: CanvasRenderingContext2D,
  x: number,
  y: number,
  w: number,
  h: number,
  r: number
) {
  ctx.beginPath();
  ctx.moveTo(x + r, y);
  ctx.arcTo(x + w, y, x + w, y + h, r);
  ctx.arcTo(x + w, y + h, x, y + h, r);
  ctx.arcTo(x, y + h, x, y, r);
  ctx.arcTo(x, y, x + w, y, r);
  ctx.closePath();
}

function truncateText(ctx: CanvasRenderingContext2D, text: string, maxW: number): string {
  if (ctx.measureText(text).width <= maxW) return text;
  let s = text;
  while (s.length > 1 && ctx.measureText(s + "…").width > maxW) {
    s = s.slice(0, -1);
  }
  return s + "…";
}

function drawProgressBar(
  ctx: CanvasRenderingContext2D,
  x: number,
  y: number,
  w: number,
  h: number,
  pct: number | null
) {
  ctx.strokeStyle = "#000";
  ctx.lineWidth = 2;
  ctx.strokeRect(x, y, w, h);
  if (pct === null) return;
  const clamped = Math.max(0, Math.min(100, pct));
  const fillW = Math.round(((w - 6) * clamped) / 100);
  if (fillW > 0) {
    ctx.fillStyle = "#000";
    ctx.fillRect(x + 3, y + 3, fillW, h - 6);
  }
}

function drawCardFrame(
  ctx: CanvasRenderingContext2D,
  x: number,
  y: number,
  w: number,
  h: number,
  title: string,
  subtitle?: string
) {
  roundRectPath(ctx, x, y, w, h, 14);
  ctx.strokeStyle = "#000";
  ctx.lineWidth = 2.5;
  ctx.stroke();

  ctx.fillStyle = "#000";
  ctx.font = `700 17px ${FONT_SANS}`;
  ctx.textBaseline = "top";
  ctx.fillText(title, x + 18, y + 14);

  if (subtitle) {
    ctx.font = `500 13px ${FONT_SANS}`;
    const sw = ctx.measureText(subtitle).width;
    ctx.fillText(subtitle, x + w - 18 - sw, y + 16);
  }

  ctx.beginPath();
  ctx.moveTo(x + 18, y + 42);
  ctx.lineTo(x + w - 18, y + 42);
  ctx.lineWidth = 1.5;
  ctx.stroke();
}

function drawAgyWidget(
  ctx: CanvasRenderingContext2D,
  x: number,
  y: number,
  w: number,
  h: number,
  agy: AgyUsageData | null
) {
  const sub = agy?.updated_at ? `更新 ${agy.updated_at}` : "agy usage";
  drawCardFrame(ctx, x, y, w, h, agy?.plan_label || "Antigravity 用量", sub);

  ctx.fillStyle = "#000";
  if (!agy || !agy.available || agy.buckets.length === 0) {
    ctx.font = `500 15px ${FONT_SANS}`;
    const msg = agy?.message || "正在等待 agy usage --json 数据...";
    ctx.fillText(truncateText(ctx, msg, w - 36), x + 18, y + 66);
    ctx.font = `400 13px ${FONT_SANS}`;
    ctx.fillText("在 Mac 终端运行 agy login 即可自动同步配额", x + 18, y + 98);
    return;
  }

  const maxRows = h >= 190 ? 3 : 2;
  const rows = agy.buckets.slice(0, maxRows);
  const rowGap = rows.length <= 2 ? 52 : 44;
  let ry = y + 56;

  for (const b of rows) {
    const pct = b.remaining_pct ?? (b.used_pct !== null ? 100 - b.used_pct : null);
    ctx.font = `600 14px ${FONT_SANS}`;
    ctx.fillText(truncateText(ctx, b.label, w - 140), x + 18, ry);

    const rightLabel =
      pct !== null ? `余 ${Math.round(pct)}%${b.reset_at ? ` · ${b.reset_at}` : ""}` : "--";
    ctx.font = `500 13px ${FONT_MONO}`;
    const rw = ctx.measureText(rightLabel).width;
    ctx.fillText(rightLabel, x + w - 18 - rw, ry + 1);

    drawProgressBar(ctx, x + 18, ry + 20, w - 36, 14, pct);
    ry += rowGap;
  }
}

function drawWeatherWidget(
  ctx: CanvasRenderingContext2D,
  x: number,
  y: number,
  w: number,
  h: number,
  weather: WeatherData | null
) {
  const sub = weather ? `${weather.city} · ${weather.updated_at}` : "室外天气";
  drawCardFrame(ctx, x, y, w, h, "天气与通勤", sub);

  ctx.fillStyle = "#000";
  if (!weather) {
    ctx.font = `500 16px ${FONT_SANS}`;
    ctx.fillText("正在获取 Open-Meteo 实时天气...", x + 18, y + 70);
    return;
  }

  ctx.font = `800 40px ${FONT_SANS}`;
  const tempStr = `${Math.round(weather.temp_c)}°`;
  ctx.fillText(tempStr, x + 18, y + 52);
  const tw = ctx.measureText(tempStr).width;

  ctx.font = `700 20px ${FONT_SANS}`;
  ctx.fillText(weather.condition, x + 28 + tw, y + 56);

  ctx.font = `500 14px ${FONT_SANS}`;
  ctx.fillText(
    `${Math.round(weather.low_c)}° ~ ${Math.round(weather.high_c)}° · 降水 ${weather.rain_prob}%`,
    x + 28 + tw,
    y + 84
  );

  ctx.beginPath();
  ctx.moveTo(x + 18, y + 114);
  ctx.lineTo(x + w - 18, y + 114);
  ctx.lineWidth = 1;
  ctx.stroke();

  ctx.font = `500 15px ${FONT_SANS}`;
  ctx.fillText(truncateText(ctx, weather.advice, w - 36), x + 18, y + 128);
  if (h >= 180) {
    ctx.font = `400 13px ${FONT_SANS}`;
    ctx.fillText(
      `体感 ${Math.round(weather.apparent_c)}°C · 室外湿度 ${weather.humidity}%`,
      x + 18,
      y + 158
    );
  }
}

function drawTodosWidget(
  ctx: CanvasRenderingContext2D,
  x: number,
  y: number,
  w: number,
  h: number,
  todos: TodoItem[]
) {
  const openCount = todos.filter((t) => !t.done).length;
  drawCardFrame(ctx, x, y, w, h, "今日待办", `${openCount} 项未完成`);

  const sorted = [...todos.filter((t) => !t.done), ...todos.filter((t) => t.done)];
  const maxItems = Math.max(2, Math.floor((h - 60) / 30));
  ctx.fillStyle = "#000";

  if (sorted.length === 0) {
    ctx.font = `500 16px ${FONT_SANS}`;
    ctx.fillText("今日暂无待办 — 在菜单栏弹窗随时添加", x + 18, y + 72);
    return;
  }

  let ty = y + 56;
  for (const item of sorted.slice(0, maxItems)) {
    // Checkbox
    ctx.strokeStyle = "#000";
    ctx.lineWidth = 2;
    ctx.strokeRect(x + 18, ty + 3, 14, 14);
    if (item.done) {
      ctx.fillStyle = "#000";
      ctx.fillRect(x + 21, ty + 6, 8, 8);
    }

    ctx.font = item.done ? `400 16px ${FONT_SANS}` : `600 16px ${FONT_SANS}`;
    const label = truncateText(ctx, item.text, w - 58);
    ctx.fillText(label, x + 42, ty);

    if (item.done) {
      const lw = ctx.measureText(label).width;
      ctx.beginPath();
      ctx.moveTo(x + 42, ty + 10);
      ctx.lineTo(x + 42 + lw, ty + 10);
      ctx.lineWidth = 1.5;
      ctx.stroke();
    }
    ty += 30;
  }
}

function drawWidgetById(
  ctx: CanvasRenderingContext2D,
  id: WidgetId,
  x: number,
  y: number,
  w: number,
  h: number,
  input: RenderInput
) {
  if (id === "agy") drawAgyWidget(ctx, x, y, w, h, input.agy);
  else if (id === "weather") drawWeatherWidget(ctx, x, y, w, h, input.weather);
  else drawTodosWidget(ctx, x, y, w, h, input.todos);
}

function drawSwissGrid(ctx: CanvasRenderingContext2D, input: RenderInput): ClockRegionRect {
  const { now, settings, telemetry } = input;
  const timeStr = formatTime(now);
  const dateStr = formatDateZh(now);
  const indoor = settings.showIndoorSensor ? formatIndoor(telemetry) : null;

  // Top-left hero clock quadrant (0..396, 0..238)
  ctx.fillStyle = "#000";
  ctx.textBaseline = "top";
  ctx.font = `700 14px ${FONT_SANS}`;
  ctx.fillText("DESK v2", 24, 20);
  if (indoor) {
    ctx.font = `500 14px ${FONT_SANS}`;
    const iw = ctx.measureText(indoor).width;
    ctx.fillText(indoor, 384 - iw, 20);
  }
  ctx.beginPath();
  ctx.moveTo(24, 42);
  ctx.lineTo(384, 42);
  ctx.lineWidth = 1.5;
  ctx.stroke();

  // Giant tabular clock
  ctx.font = `800 108px ${FONT_SANS}`;
  const tw = ctx.measureText(timeStr).width;
  ctx.fillText(timeStr, (408 - tw) / 2, 60);

  // Subtle divider + Date
  ctx.beginPath();
  ctx.moveTo(140, 182);
  ctx.lineTo(268, 182);
  ctx.lineWidth = 1.5;
  ctx.stroke();

  ctx.font = `700 22px ${FONT_SANS}`;
  const dw = ctx.measureText(dateStr).width;
  ctx.fillText(dateStr, (408 - dw) / 2, 194);

  // Modular widget slots
  const activeWidgets = settings.widgetOrder.filter((id) => settings.enabledWidgets[id]);
  if (activeWidgets.length === 1) {
    drawWidgetById(ctx, activeWidgets[0], 412, 18, 368, 444, input);
  } else if (activeWidgets.length === 2) {
    drawWidgetById(ctx, activeWidgets[0], 412, 18, 368, 212, input);
    drawWidgetById(ctx, activeWidgets[1], 24, 250, 756, 212, input);
  } else if (activeWidgets.length >= 3) {
    drawWidgetById(ctx, activeWidgets[0], 412, 18, 368, 212, input);
    drawWidgetById(ctx, activeWidgets[1], 24, 250, 368, 212, input);
    drawWidgetById(ctx, activeWidgets[2], 412, 250, 368, 212, input);
  }

  // Exact 8px-aligned region covering the clock digits
  return { x: 24, y: 56, w: 360, h: 120 };
}

function drawMinimalClock(ctx: CanvasRenderingContext2D, input: RenderInput): ClockRegionRect {
  const { now, settings, telemetry, weather, agy, todos } = input;
  const timeStr = formatTime(now);
  const dateStr = formatDateZh(now);

  // Crisp outer editorial frame
  ctx.strokeStyle = "#000";
  ctx.lineWidth = 2;
  ctx.strokeRect(20, 20, SCREEN_W - 40, SCREEN_H - 40);

  // Top date line
  ctx.fillStyle = "#000";
  ctx.textBaseline = "top";
  ctx.font = `600 22px ${FONT_SANS}`;
  const dw = ctx.measureText(dateStr).width;
  ctx.fillText(dateStr, (SCREEN_W - dw) / 2, 56);

  // Huge centered clock
  ctx.font = `800 176px ${FONT_SANS}`;
  const tw = ctx.measureText(timeStr).width;
  ctx.fillText(timeStr, (SCREEN_W - tw) / 2, 118);

  // Bottom minimalist telemetry strip
  ctx.beginPath();
  ctx.moveTo(48, 384);
  ctx.lineTo(SCREEN_W - 48, 384);
  ctx.lineWidth = 1.5;
  ctx.stroke();

  const parts: string[] = [];
  if (settings.showIndoorSensor) {
    const ind = formatIndoor(telemetry);
    if (ind) parts.push(ind);
  }
  if (settings.enabledWidgets.weather && weather) {
    parts.push(`${weather.city} ${weather.condition} ${Math.round(weather.temp_c)}°C`);
  }
  if (settings.enabledWidgets.agy && agy?.available && agy.buckets[0]) {
    const pct = agy.buckets[0].remaining_pct;
    if (pct !== null) parts.push(`AGY 余 ${Math.round(pct)}%`);
  }
  if (settings.enabledWidgets.todos) {
    const open = todos.filter((t) => !t.done).length;
    parts.push(`待办 ${open}`);
  }

  const strip = parts.length > 0 ? parts.join("   ·   ") : "reTerminal Desk v2";
  ctx.font = `600 17px ${FONT_SANS}`;
  const sw = ctx.measureText(strip).width;
  ctx.fillText(truncateText(ctx, strip, SCREEN_W - 96), (SCREEN_W - Math.min(sw, SCREEN_W - 96)) / 2, 406);

  return { x: 112, y: 112, w: 576, h: 192 };
}

function drawFocusTodo(ctx: CanvasRenderingContext2D, input: RenderInput): ClockRegionRect {
  const { now, settings, telemetry, weather, agy, todos } = input;
  const timeStr = formatTime(now);
  const dateStr = formatDateZh(now);

  // Compact header bar
  ctx.fillStyle = "#000";
  ctx.textBaseline = "top";
  ctx.font = `800 54px ${FONT_SANS}`;
  ctx.fillText(timeStr, 28, 18);

  ctx.font = `700 20px ${FONT_SANS}`;
  ctx.fillText(dateStr, 206, 24);

  const meta: string[] = [];
  if (settings.showIndoorSensor) {
    const ind = formatIndoor(telemetry);
    if (ind) meta.push(ind);
  }
  if (weather) meta.push(`${weather.condition} ${Math.round(weather.temp_c)}°C`);
  if (agy?.available && agy.buckets[0]?.remaining_pct != null) {
    meta.push(`AGY ${Math.round(agy.buckets[0].remaining_pct)}%`);
  }
  ctx.font = `500 15px ${FONT_SANS}`;
  ctx.fillText(meta.join("  ·  ") || "专注模式", 206, 52);

  ctx.beginPath();
  ctx.moveTo(24, 88);
  ctx.lineTo(SCREEN_W - 24, 88);
  ctx.lineWidth = 2.5;
  ctx.stroke();

  // Large notebook-style todo sheet
  const open = todos.filter((t) => !t.done);
  const done = todos.filter((t) => t.done);
  const all = [...open, ...done];

  ctx.font = `700 16px ${FONT_SANS}`;
  ctx.fillText(`今日清单（${open.length} 待办 / ${done.length} 已完成）`, 28, 102);

  let y = 136;
  const rowH = 40;
  for (let i = 0; i < 8; i++) {
    const item = all[i];
    if (item) {
      ctx.strokeStyle = "#000";
      ctx.lineWidth = 2;
      ctx.strokeRect(30, y + 4, 18, 18);
      if (item.done) {
        ctx.fillStyle = "#000";
        ctx.fillRect(34, y + 8, 10, 10);
      }
      ctx.font = item.done ? `400 20px ${FONT_SANS}` : `600 20px ${FONT_SANS}`;
      const label = truncateText(ctx, item.text, SCREEN_W - 96);
      ctx.fillText(label, 62, y + 1);
      if (item.done) {
        const lw = ctx.measureText(label).width;
        ctx.beginPath();
        ctx.moveTo(62, y + 13);
        ctx.lineTo(62 + lw, y + 13);
        ctx.lineWidth = 1.5;
        ctx.stroke();
      }
    }
    // Notebook horizontal guide rule
    ctx.beginPath();
    ctx.moveTo(28, y + 32);
    ctx.lineTo(SCREEN_W - 28, y + 32);
    ctx.lineWidth = 1;
    ctx.stroke();
    y += rowH;
  }

  return { x: 24, y: 16, w: 168, h: 64 };
}

function drawBuiltinWallpaper(
  ctx: CanvasRenderingContext2D,
  key: "mountain" | "minimal-wave" | "bauhaus"
) {
  ctx.fillStyle = "#ffffff";
  ctx.fillRect(0, 0, SCREEN_W, SCREEN_H);

  if (key === "mountain") {
    // Ink-wash inspired layered mountain silhouettes (dithers beautifully with Atkinson!)
    const skyGrad = ctx.createLinearGradient(0, 0, 0, 320);
    skyGrad.addColorStop(0, "#ffffff");
    skyGrad.addColorStop(1, "#e2e2e2");
    ctx.fillStyle = skyGrad;
    ctx.fillRect(0, 0, SCREEN_W, SCREEN_H);

    // Sun disc
    ctx.beginPath();
    ctx.arc(620, 118, 46, 0, Math.PI * 2);
    ctx.fillStyle = "#222222";
    ctx.fill();

    // Far ridge
    ctx.beginPath();
    ctx.moveTo(0, 310);
    ctx.lineTo(130, 220);
    ctx.lineTo(270, 265);
    ctx.lineTo(430, 175);
    ctx.lineTo(590, 250);
    ctx.lineTo(720, 200);
    ctx.lineTo(800, 240);
    ctx.lineTo(800, 480);
    ctx.lineTo(0, 480);
    ctx.closePath();
    ctx.fillStyle = "#b5b5b5";
    ctx.fill();

    // Mid ridge
    ctx.beginPath();
    ctx.moveTo(0, 355);
    ctx.lineTo(175, 250);
    ctx.lineTo(350, 330);
    ctx.lineTo(520, 235);
    ctx.lineTo(680, 320);
    ctx.lineTo(800, 285);
    ctx.lineTo(800, 480);
    ctx.lineTo(0, 480);
    ctx.closePath();
    ctx.fillStyle = "#666666";
    ctx.fill();

    // Foreground ridge
    ctx.beginPath();
    ctx.moveTo(0, 415);
    ctx.lineTo(210, 345);
    ctx.lineTo(430, 405);
    ctx.lineTo(650, 340);
    ctx.lineTo(800, 390);
    ctx.lineTo(800, 480);
    ctx.lineTo(0, 480);
    ctx.closePath();
    ctx.fillStyle = "#181818";
    ctx.fill();
  } else if (key === "minimal-wave") {
    // Zen rhythmic contour lines
    ctx.strokeStyle = "#111111";
    for (let row = 0; row < 28; row++) {
      ctx.beginPath();
      const baseY = 40 + row * 16;
      ctx.lineWidth = row % 4 === 0 ? 2.2 : 1.1;
      for (let x = 0; x <= SCREEN_W; x += 8) {
        const wave =
          Math.sin(x * 0.012 + row * 0.35) * 18 +
          Math.cos(x * 0.006 - row * 0.2) * 12;
        if (x === 0) ctx.moveTo(x, baseY + wave);
        else ctx.lineTo(x, baseY + wave);
      }
      ctx.stroke();
    }
  } else {
    // Bauhaus geometric desk poster
    ctx.fillStyle = "#f4f4f4";
    ctx.fillRect(0, 0, SCREEN_W, SCREEN_H);
    ctx.fillStyle = "#111111";
    ctx.beginPath();
    ctx.arc(260, 240, 155, 0, Math.PI * 2);
    ctx.fill();

    ctx.fillStyle = "#ffffff";
    ctx.beginPath();
    ctx.arc(290, 240, 88, 0, Math.PI * 2);
    ctx.fill();

    ctx.fillStyle = "#111111";
    ctx.fillRect(460, 84, 240, 24);
    ctx.fillRect(460, 126, 180, 16);
    ctx.fillRect(460, 160, 290, 160);

    ctx.fillStyle = "#999999";
    ctx.fillRect(460, 340, 290, 56);
    ctx.strokeStyle = "#000000";
    ctx.lineWidth = 3;
    ctx.strokeRect(24, 24, SCREEN_W - 48, SCREEN_H - 48);
  }
}

function loadImage(src: string): Promise<HTMLImageElement> {
  return new Promise((resolve, reject) => {
    const img = new Image();
    img.onload = () => resolve(img);
    img.onerror = reject;
    img.src = src;
  });
}

async function drawWallpaperFrame(
  ctx: CanvasRenderingContext2D,
  input: RenderInput,
  wallpaper: WallpaperItem | null
): Promise<{ dither: "atkinson" | "floyd-steinberg" | "threshold"; contrast: number; clockRegion: ClockRegionRect | null }> {
  const wp: WallpaperItem = wallpaper || {
    id: "builtin-mountain",
    name: "水墨远山",
    kind: "builtin",
    builtinKey: "mountain",
    ditherMode: "atkinson",
    contrast: 8,
  };

  if (wp.kind === "custom" && wp.dataUrl) {
    try {
      const img = await loadImage(wp.dataUrl);
      // Cover-crop cleanly to 800x480
      const scale = Math.max(SCREEN_W / img.width, SCREEN_H / img.height);
      const dw = img.width * scale;
      const dh = img.height * scale;
      const dx = (SCREEN_W - dw) / 2;
      const dy = (SCREEN_H - dh) / 2;
      ctx.fillStyle = "#ffffff";
      ctx.fillRect(0, 0, SCREEN_W, SCREEN_H);
      ctx.drawImage(img, dx, dy, dw, dh);
    } catch {
      drawBuiltinWallpaper(ctx, "mountain");
    }
  } else {
    drawBuiltinWallpaper(ctx, wp.builtinKey || "mountain");
  }

  let clockRegion: ClockRegionRect | null = null;
  if (input.settings.showWallpaperClock) {
    const rx = 24;
    const ry = 24;
    const rw = 192;
    const rh = 80;
    roundRectPath(ctx, rx, ry, rw, rh, 12);
    ctx.fillStyle = "#ffffff";
    ctx.fill();
    ctx.strokeStyle = "#000000";
    ctx.lineWidth = 2.5;
    ctx.stroke();

    ctx.fillStyle = "#000000";
    ctx.textBaseline = "top";
    ctx.font = `800 44px ${FONT_SANS}`;
    ctx.fillText(formatTime(input.now), rx + 20, ry + 10);
    ctx.font = `600 13px ${FONT_SANS}`;
    ctx.fillText(formatDateZh(input.now), rx + 22, ry + 56);
    clockRegion = { x: rx, y: ry, w: rw, h: rh };
  }

  return { dither: wp.ditherMode, contrast: wp.contrast, clockRegion };
}

/** Render the active template into a GxEPD2 native 1-bit frame + 1:1 preview ImageData */
export async function renderDeskFrame(
  input: RenderInput,
  forceWallpaper?: WallpaperItem
): Promise<RenderedFrame> {
  const canvas = document.createElement("canvas");
  canvas.width = SCREEN_W;
  canvas.height = SCREEN_H;
  const ctx = canvas.getContext("2d", { willReadFrequently: true });
  if (!ctx) throw new Error("Canvas 2D unavailable");

  ctx.fillStyle = "#ffffff";
  ctx.fillRect(0, 0, SCREEN_W, SCREEN_H);

  let ditherMode: "atkinson" | "floyd-steinberg" | "threshold" = "threshold";
  let contrast = 0;
  let clockRegion: ClockRegionRect | null = null;

  if (forceWallpaper || input.settings.activeTemplate === "wallpaper") {
    const res = await drawWallpaperFrame(ctx, input, forceWallpaper || input.wallpaper);
    ditherMode = res.dither;
    contrast = res.contrast;
    clockRegion = forceWallpaper ? null : res.clockRegion;
  } else if (input.settings.activeTemplate === "minimal-clock") {
    clockRegion = drawMinimalClock(ctx, input);
  } else if (input.settings.activeTemplate === "focus-todo") {
    clockRegion = drawFocusTodo(ctx, input);
  } else {
    clockRegion = drawSwissGrid(ctx, input);
  }

  const rgba = ctx.getImageData(0, 0, SCREEN_W, SCREEN_H);
  const packed = quantizeTo1Bit(rgba, ditherMode, contrast, 152);
  return { ...packed, clockRegion };
}
