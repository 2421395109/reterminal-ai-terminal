import React, { useCallback, useEffect, useMemo, useRef, useState } from "react";
import {
  cacheSleepWallpaper,
  connectSerial,
  enterSleep,
  fetchAgyUsage,
  fetchWeather,
  getDeviceStatus,
  isTauriRuntime,
  listSerialPorts,
  loadAppState,
  pushFrame,
  pushRegion,
  requestTelemetry,
  saveAppState,
  subscribeDeviceEvents,
} from "./bridge";
import { extractRegionPacked, SCREEN_H, SCREEN_W } from "./eink/dither";
import { renderDeskFrame } from "./eink/renderer";
import type {
  AgyUsageData,
  AppSettings,
  DeviceStatus,
  DitherMode,
  PersistedState,
  PortInfo,
  TelemetryData,
  TemplateId,
  TodoItem,
  WallpaperItem,
  WeatherData,
  WidgetId,
} from "./types";

const DEFAULT_WALLPAPERS: WallpaperItem[] = [
  {
    id: "builtin-mountain",
    name: "水墨远山",
    kind: "builtin",
    builtinKey: "mountain",
    ditherMode: "atkinson",
    contrast: 8,
  },
  {
    id: "builtin-wave",
    name: "极简等高线",
    kind: "builtin",
    builtinKey: "minimal-wave",
    ditherMode: "threshold",
    contrast: 0,
  },
  {
    id: "builtin-bauhaus",
    name: "包豪斯几何",
    kind: "builtin",
    builtinKey: "bauhaus",
    ditherMode: "atkinson",
    contrast: 10,
  },
];

const DEFAULT_SETTINGS: AppSettings = {
  city: "广州",
  activeTemplate: "swiss-grid",
  widgetOrder: ["agy", "weather", "todos"],
  enabledWidgets: { agy: true, weather: true, todos: true },
  showIndoorSensor: true,
  showWallpaperClock: true,
  autoFullRefreshEvery: 25,
  dataPollMinutes: 15,
  activeWallpaperId: "builtin-mountain",
  sleepWallpaperId: "builtin-mountain",
  selectedPort: null,
};

const DEFAULT_TODOS: TodoItem[] = [
  { id: "t1", text: "刷入 reTerminal Desk v2 极简 USB 固件", done: false, createdAt: Date.now() },
  { id: "t2", text: "在公司 Mac 装好 agy CLI 并登录账号", done: false, createdAt: Date.now() + 1 },
  { id: "t3", text: "挑选一张喜欢的离电休眠壁纸缓存到 Flash", done: false, createdAt: Date.now() + 2 },
];

const TEMPLATE_LIST: { id: TemplateId; label: string }[] = [
  { id: "swiss-grid", label: "瑞士网格看板" },
  { id: "minimal-clock", label: "极简大时钟" },
  { id: "focus-todo", label: "专注待办页" },
  { id: "wallpaper", label: "艺术壁纸画框" },
];

const WIDGET_LABELS: Record<WidgetId, string> = {
  agy: "Antigravity 用量卡片",
  weather: "室外天气与通勤提醒",
  todos: "每日轻量待办清单",
};

type PanelTab = "todos" | "layout" | "wallpapers" | "device";

export default function App() {
  const [settings, setSettings] = useState<AppSettings>(DEFAULT_SETTINGS);
  const [todos, setTodos] = useState<TodoItem[]>(DEFAULT_TODOS);
  const [wallpapers, setWallpapers] = useState<WallpaperItem[]>(DEFAULT_WALLPAPERS);
  const [hydrated, setHydrated] = useState(false);

  const [tab, setTab] = useState<PanelTab>("todos");
  const [todoDraft, setTodoDraft] = useState("");
  const [now, setNow] = useState(() => new Date());

  const [device, setDevice] = useState<DeviceStatus>({
    connected: false,
    port_name: null,
    last_error: null,
  });
  const [ports, setPorts] = useState<PortInfo[]>([]);
  const [telemetry, setTelemetry] = useState<TelemetryData | null>(null);
  const [weather, setWeather] = useState<WeatherData | null>(null);
  const [agy, setAgy] = useState<AgyUsageData | null>(null);
  const [toast, setToast] = useState<string | null>(null);

  const [partialCount, setPartialCount] = useState(0);
  const [lastSyncText, setLastSyncText] = useState("--:--");

  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const lastFrameHashRef = useRef<string>("");
  const lastMinuteKeyRef = useRef<string>("");
  const lastTickWallMsRef = useRef<number>(Date.now());
  const partialCountRef = useRef<number>(0);
  const sleepWpSyncedRef = useRef<boolean>(false);

  const showToast = useCallback((msg: string) => {
    setToast(msg);
    window.setTimeout(() => {
      setToast((cur) => (cur === msg ? null : cur));
    }, 2800);
  }, []);

  const activeWallpaper = useMemo(
    () => wallpapers.find((w) => w.id === settings.activeWallpaperId) || wallpapers[0] || null,
    [wallpapers, settings.activeWallpaperId]
  );

  // 1. Hydrate persisted state
  useEffect(() => {
    let active = true;
    loadAppState().then((saved) => {
      if (!active) return;
      if (saved) {
        setSettings({ ...DEFAULT_SETTINGS, ...saved.settings });
        if (Array.isArray(saved.todos)) setTodos(saved.todos);
        if (Array.isArray(saved.wallpapers) && saved.wallpapers.length > 0) {
          setWallpapers(saved.wallpapers);
        }
      }
      setHydrated(true);
    });
    return () => {
      active = false;
    };
  }, []);

  // 2. Persist state on change
  useEffect(() => {
    if (!hydrated) return;
    const payload: PersistedState = { settings, todos, wallpapers };
    const timer = window.setTimeout(() => {
      saveAppState(payload).catch(() => {});
    }, 300);
    return () => window.clearTimeout(timer);
  }, [hydrated, settings, todos, wallpapers]);

  // 3. Refresh external sources (weather + agy usage)
  const refreshExternalData = useCallback(async () => {
    const [wxResult, agyResult] = await Promise.allSettled([
      fetchWeather(settings.city),
      fetchAgyUsage(),
    ]);
    if (wxResult.status === "fulfilled") setWeather(wxResult.value);
    if (agyResult.status === "fulfilled") setAgy(agyResult.value);
    requestTelemetry().catch(() => {});
  }, [settings.city]);

  useEffect(() => {
    if (!hydrated) return;
    refreshExternalData();
    const ms = Math.max(5, settings.dataPollMinutes) * 60 * 1000;
    const id = window.setInterval(refreshExternalData, ms);
    return () => window.clearInterval(id);
  }, [hydrated, refreshExternalData, settings.dataPollMinutes]);

  // 4. Minute clock tick + wake-from-sleep wall-clock jump recovery
  useEffect(() => {
    const id = window.setInterval(() => {
      const nowMs = Date.now();
      const jumped = nowMs - lastTickWallMsRef.current > 90_000;
      lastTickWallMsRef.current = nowMs;

      const d = new Date(nowMs);
      const key = `${d.getHours()}:${d.getMinutes()}`;
      if (jumped) {
        lastMinuteKeyRef.current = key;
        lastFrameHashRef.current = "";
        setNow(d);
        refreshExternalData();
      } else if (key !== lastMinuteKeyRef.current) {
        lastMinuteKeyRef.current = key;
        setNow(d);
      }
    }, 2000);
    return () => window.clearInterval(id);
  }, [refreshExternalData]);

  // 5. Render preview + smart diff push to E1001
  const renderAndPush = useCallback(
    async (mode: "auto" | "full" | "clock-only" = "auto") => {
      const frame = await renderDeskFrame({
        now,
        settings,
        todos,
        weather,
        agy,
        telemetry,
        wallpaper: activeWallpaper,
      });

      const canvas = canvasRef.current;
      if (canvas) {
        const ctx = canvas.getContext("2d");
        ctx?.putImageData(frame.preview, 0, 0);
      }

      if (!device.connected) {
        lastFrameHashRef.current = frame.hash;
        return;
      }

      if (mode !== "full" && frame.hash === lastFrameHashRef.current) {
        return; // Zero redundant e-ink wear when pixels did not change
      }

      const needFull =
        mode === "full" ||
        settings.activeTemplate === "wallpaper" ||
        partialCountRef.current >= settings.autoFullRefreshEvery;

      try {
        if (needFull) {
          await pushFrame(frame.packed, true);
          partialCountRef.current = 0;
          setPartialCount(0);
        } else if (mode === "clock-only" && frame.clockRegion) {
          const { x, y, w, h } = frame.clockRegion;
          const region = extractRegionPacked(frame.packed, x, y, w, h);
          await pushRegion(x, y, w, h, region);
          partialCountRef.current += 1;
          setPartialCount(partialCountRef.current);
        } else {
          await pushFrame(frame.packed, false);
          partialCountRef.current += 1;
          setPartialCount(partialCountRef.current);
        }
        lastFrameHashRef.current = frame.hash;
        setLastSyncText(new Date().toTimeString().slice(0, 5));
      } catch (err) {
        showToast(`推屏失败: ${String(err)}`);
      }
    },
    [now, settings, todos, weather, agy, telemetry, activeWallpaper, device.connected, showToast]
  );

  // Debounced auto-render when content/layout changes
  useEffect(() => {
    if (!hydrated) return;
    const t = window.setTimeout(() => {
      renderAndPush("auto");
    }, 220);
    return () => window.clearTimeout(t);
  }, [hydrated, settings, todos, weather, agy, telemetry, activeWallpaper, renderAndPush]);

  // Fast clock-region-only partial refresh on minute changes
  useEffect(() => {
    if (!hydrated) return;
    renderAndPush("clock-only");
  }, [now, hydrated, renderAndPush]);

  // 6. Subscribe to Rust serial & hardware button events
  const cyclePage = useCallback(
    (delta: number) => {
      setSettings((prev) => {
        // Cycle: swiss-grid -> minimal-clock -> focus-todo -> wallpaper(0..N-1)
        const slots: Array<{ tpl: TemplateId; wpId?: string }> = [
          { tpl: "swiss-grid" },
          { tpl: "minimal-clock" },
          { tpl: "focus-todo" },
          ...wallpapers.map((w) => ({ tpl: "wallpaper" as const, wpId: w.id })),
        ];
        const curIdx = slots.findIndex((s) =>
          s.tpl === "wallpaper"
            ? prev.activeTemplate === "wallpaper" && prev.activeWallpaperId === s.wpId
            : s.tpl === prev.activeTemplate
        );
        const nextIdx = ((curIdx < 0 ? 0 : curIdx) + delta + slots.length) % slots.length;
        const next = slots[nextIdx];
        return {
          ...prev,
          activeTemplate: next.tpl,
          activeWallpaperId: next.wpId ?? prev.activeWallpaperId,
        };
      });
    },
    [wallpapers]
  );

  useEffect(() => {
    getDeviceStatus().then(setDevice);
    listSerialPorts().then(setPorts);
    let unsub: (() => void) | null = null;
    subscribeDeviceEvents({
      onStatus: (st) => {
        setDevice(st);
        if (st.connected) {
          lastFrameHashRef.current = "";
          showToast(`已连接墨水屏 ${st.port_name || ""}`);
        }
      },
      onTelemetry: (t) => setTelemetry(t),
      onButton: (b) => {
        if (b.key === "right" && b.event === "short") cyclePage(1);
        else if (b.key === "left" && b.event === "short") cyclePage(-1);
        else if (b.key === "select" && b.event === "short") {
          refreshExternalData().then(() => renderAndPush("auto"));
        } else if (b.key === "select" && b.event === "long") {
          renderAndPush("full");
        }
      },
      onTrayAction: (action) => {
        if (action === "sync") refreshExternalData().then(() => renderAndPush("auto"));
        if (action === "full_refresh") renderAndPush("full");
      },
    }).then((fn) => {
      unsub = fn;
    });
    return () => {
      if (unsub) unsub();
    };
  }, [cyclePage, refreshExternalData, renderAndPush, showToast]);

  // Handlers
  const addTodo = (e: React.FormEvent) => {
    e.preventDefault();
    const text = todoDraft.trim();
    if (!text) return;
    setTodos((prev) => [{ id: crypto.randomUUID(), text, done: false, createdAt: Date.now() }, ...prev]);
    setTodoDraft("");
  };

  const toggleTodo = (id: string) => {
    setTodos((prev) => prev.map((t) => (t.id === id ? { ...t, done: !t.done } : t)));
  };

  const deleteTodo = (id: string) => {
    setTodos((prev) => prev.filter((t) => t.id !== id));
  };

  const moveWidget = (id: WidgetId, dir: -1 | 1) => {
    setSettings((prev) => {
      const idx = prev.widgetOrder.indexOf(id);
      const nextIdx = idx + dir;
      if (idx < 0 || nextIdx < 0 || nextIdx >= prev.widgetOrder.length) return prev;
      const arr = [...prev.widgetOrder];
      [arr[idx], arr[nextIdx]] = [arr[nextIdx], arr[idx]];
      return { ...prev, widgetOrder: arr };
    });
  };

  // Auto-cache chosen sleep wallpaper into ESP32 LittleFS on first USB connect
  useEffect(() => {
    if (!hydrated || !device.connected) {
      sleepWpSyncedRef.current = false;
      return;
    }
    if (sleepWpSyncedRef.current) return;
    sleepWpSyncedRef.current = true;
    const sleepWp = wallpapers.find((w) => w.id === settings.sleepWallpaperId) || wallpapers[0];
    if (!sleepWp) return;
    renderDeskFrame(
      { now, settings, todos, weather, agy, telemetry, wallpaper: sleepWp },
      sleepWp
    )
      .then((rendered) => cacheSleepWallpaper(rendered.packed))
      .catch(() => {});
  }, [hydrated, device.connected, wallpapers, settings, now, todos, weather, agy, telemetry]);

  const importWallpaperFile = (file: File) => {
    const reader = new FileReader();
    reader.onload = () => {
      const dataUrl = String(reader.result || "");
      const wp: WallpaperItem = {
        id: `custom-${Date.now()}`,
        name: file.name.replace(/\.[^.]+$/, ""),
        kind: "custom",
        dataUrl,
        ditherMode: "atkinson",
        contrast: 10,
      };
      setWallpapers((prev) => [wp, ...prev]);
      setSettings((prev) => ({
        ...prev,
        activeTemplate: "wallpaper",
        activeWallpaperId: wp.id,
      }));
      showToast(`已导入壁纸「${wp.name}」`);
    };
    reader.readAsDataURL(file);
  };

  const handleWallpaperUpload = (e: React.ChangeEvent<HTMLInputElement>) => {
    const file = e.target.files?.[0];
    if (!file) return;
    importWallpaperFile(file);
    e.target.value = "";
  };

  const handleCacheSleepWp = async (wp: WallpaperItem) => {
    const rendered = await renderDeskFrame(
      { now, settings, todos, weather, agy, telemetry, wallpaper: wp },
      wp
    );
    setSettings((prev) => ({ ...prev, sleepWallpaperId: wp.id }));
    await cacheSleepWallpaper(rendered.packed);
    showToast(
      device.connected
        ? `已将「${wp.name}」写入 ESP32 Flash 离电壁纸缓存`
        : `已设为默认离电壁纸（连接设备后将自动缓存进 Flash）`
    );
  };

  const updateActiveWallpaper = (patch: Partial<WallpaperItem>) => {
    if (!activeWallpaper) return;
    setWallpapers((prev) =>
      prev.map((w) => (w.id === activeWallpaper.id ? { ...w, ...patch } : w))
    );
  };

  return (
    <div className="shell">
      <header className="topbar">
        <div className="brand">
          <span className="dot" data-online={device.connected} />
          <h1>reTerminal Desk v2</h1>
          <span className="badge">
            {device.connected
              ? `USB 已连接 · ${device.port_name}`
              : isTauriRuntime()
              ? "等待 CH340 串口接入"
              : "Web 预览模式"}
          </span>
        </div>
        <div className="top-actions">
          {telemetry?.temp_c != null && (
            <span className="chip">
              工位 {telemetry.temp_c.toFixed(1)}°C / {Math.round(telemetry.hum_rh ?? 0)}%
            </span>
          )}
          {telemetry && <span className="chip">电池 {telemetry.batt_pct}%</span>}
          <button
            className="btn"
            onClick={() => refreshExternalData().then(() => renderAndPush("auto"))}
          >
            立即同步
          </button>
          <button className="btn" onClick={() => renderAndPush("full")}>
            全刷清残影
          </button>
          <button
            className="btn btn-dark"
            onClick={() => {
              enterSleep(true);
              showToast("已发送离电休眠指令");
            }}
          >
            下班休眠
          </button>
        </div>
      </header>

      <main className="workspace">
        {/* Left: 1:1 E-Ink Preview Stage */}
        <section className="stage">
          <div className="template-bar">
            {TEMPLATE_LIST.map((tpl) => (
              <button
                key={tpl.id}
                className={`pill ${settings.activeTemplate === tpl.id ? "active" : ""}`}
                onClick={() => setSettings((p) => ({ ...p, activeTemplate: tpl.id }))}
              >
                {tpl.label}
              </button>
            ))}
          </div>

          <div className="bezel">
            <canvas ref={canvasRef} width={SCREEN_W} height={SCREEN_H} className="epd-canvas" />
            <div className="bezel-foot">
              <span>Seeed reTerminal E1001 · 800×480 1-bit 实时预览</span>
              <span>
                局刷计数 {partialCount}/{settings.autoFullRefreshEvery} · 上次推屏 {lastSyncText}
              </span>
            </div>
          </div>

          <div className="hint-strip">
            物理按键默认映射：<strong>LEFT / RIGHT 短按</strong> 切换模板与壁纸 ·{" "}
            <strong>SELECT 短按</strong> 立即同步 · <strong>SELECT 长按</strong> 强制全刷清残影 ·{" "}
            <strong>离电深睡时按任意键唤醒</strong>
          </div>
        </section>

        {/* Right: Desk Companion Controls */}
        <aside className="sidebar">
          <nav className="tabs">
            {(
              [
                ["todos", "每日待办"],
                ["layout", "模块布局"],
                ["wallpapers", "艺术壁纸"],
                ["device", "数据与设备"],
              ] as [PanelTab, string][]
            ).map(([k, label]) => (
              <button
                key={k}
                className={`tab ${tab === k ? "active" : ""}`}
                onClick={() => setTab(k)}
              >
                {label}
              </button>
            ))}
          </nav>

          <div className="panel">
            {tab === "todos" && (
              <div className="panel-body">
                <form className="todo-form" onSubmit={addTodo}>
                  <input
                    type="text"
                    value={todoDraft}
                    onChange={(e) => setTodoDraft(e.target.value)}
                    placeholder="输入待办事项，按回车立即上屏..."
                  />
                  <button className="btn btn-dark" type="submit">
                    添加
                  </button>
                </form>

                <ul className="todo-list">
                  {todos.map((item) => (
                    <li key={item.id} className={item.done ? "done" : ""}>
                      <label>
                        <input
                          type="checkbox"
                          checked={item.done}
                          onChange={() => toggleTodo(item.id)}
                        />
                        <span>{item.text}</span>
                      </label>
                      <button className="icon-btn" onClick={() => deleteTodo(item.id)}>
                        ×
                      </button>
                    </li>
                  ))}
                  {todos.length === 0 && <li className="empty">还没有待办，在上方回车添加吧</li>}
                </ul>

                {todos.some((t) => t.done) && (
                  <button
                    className="btn btn-ghost"
                    onClick={() => setTodos((p) => p.filter((t) => !t.done))}
                  >
                    清理已完成事项
                  </button>
                )}
              </div>
            )}

            {tab === "layout" && (
              <div className="panel-body">
                <div className="section-title">模块化卡片开关与排序</div>
                <div className="widget-list">
                  {settings.widgetOrder.map((id, idx) => (
                    <div key={id} className="widget-row">
                      <label>
                        <input
                          type="checkbox"
                          checked={settings.enabledWidgets[id]}
                          onChange={(e) =>
                            setSettings((p) => ({
                              ...p,
                              enabledWidgets: { ...p.enabledWidgets, [id]: e.target.checked },
                            }))
                          }
                        />
                        <span>{WIDGET_LABELS[id]}</span>
                      </label>
                      <div className="order-btns">
                        <button
                          className="icon-btn"
                          disabled={idx === 0}
                          onClick={() => moveWidget(id, -1)}
                        >
                          ↑
                        </button>
                        <button
                          className="icon-btn"
                          disabled={idx === settings.widgetOrder.length - 1}
                          onClick={() => moveWidget(id, 1)}
                        >
                          ↓
                        </button>
                      </div>
                    </div>
                  ))}
                </div>

                <div className="section-title">显示细节</div>
                <label className="toggle-row">
                  <input
                    type="checkbox"
                    checked={settings.showIndoorSensor}
                    onChange={(e) =>
                      setSettings((p) => ({ ...p, showIndoorSensor: e.target.checked }))
                    }
                  />
                  <span>显示板载 SHT4x 工位温湿度</span>
                </label>
                <label className="toggle-row">
                  <input
                    type="checkbox"
                    checked={settings.showWallpaperClock}
                    onChange={(e) =>
                      setSettings((p) => ({ ...p, showWallpaperClock: e.target.checked }))
                    }
                  />
                  <span>壁纸模式左上角叠加迷你时钟卡片</span>
                </label>

                <div className="field-row">
                  <span>自动全刷清残影阈值（局刷次数）</span>
                  <input
                    type="number"
                    min={5}
                    max={60}
                    value={settings.autoFullRefreshEvery}
                    onChange={(e) =>
                      setSettings((p) => ({
                        ...p,
                        autoFullRefreshEvery: Math.max(5, Number(e.target.value) || 25),
                      }))
                    }
                  />
                </div>
              </div>
            )}

            {tab === "wallpapers" && (
              <div className="panel-body">
                <label
                  className="upload-box"
                  onDragOver={(e) => e.preventDefault()}
                  onDrop={(e) => {
                    e.preventDefault();
                    const file = e.dataTransfer.files?.[0];
                    if (file && file.type.startsWith("image/")) {
                      importWallpaperFile(file);
                    }
                  }}
                >
                  <input type="file" accept="image/*" onChange={handleWallpaperUpload} />
                  <span>+ 点击或拖拽图片到此（自动裁切为 800×480 黑白抖动壁纸）</span>
                </label>

                {activeWallpaper && (
                  <div className="dither-box">
                    <div className="field-row">
                      <span>抖动算法</span>
                      <select
                        value={activeWallpaper.ditherMode}
                        onChange={(e) =>
                          updateActiveWallpaper({ ditherMode: e.target.value as DitherMode })
                        }
                      >
                        <option value="atkinson">Atkinson（墨水屏最清爽）</option>
                        <option value="floyd-steinberg">Floyd-Steinberg（细节细腻）</option>
                        <option value="threshold">纯二值阈值（线条/像素风）</option>
                      </select>
                    </div>
                    <div className="field-row">
                      <span>对比度微调 ({activeWallpaper.contrast})</span>
                      <input
                        type="range"
                        min={-40}
                        max={40}
                        value={activeWallpaper.contrast}
                        onChange={(e) =>
                          updateActiveWallpaper({ contrast: Number(e.target.value) })
                        }
                      />
                    </div>
                  </div>
                )}

                <div className="wp-list">
                  {wallpapers.map((wp) => {
                    const isActive = settings.activeWallpaperId === wp.id;
                    const isSleep = settings.sleepWallpaperId === wp.id;
                    return (
                      <div key={wp.id} className={`wp-item ${isActive ? "active" : ""}`}>
                        <div>
                          <strong>{wp.name}</strong>
                          <span className="wp-tag">
                            {wp.kind === "builtin" ? "内置" : "自定义"}
                            {isSleep ? " · 离电壁纸" : ""}
                          </span>
                        </div>
                        <div className="wp-actions">
                          <button
                            className="btn btn-sm"
                            onClick={() =>
                              setSettings((p) => ({
                                ...p,
                                activeTemplate: "wallpaper",
                                activeWallpaperId: wp.id,
                              }))
                            }
                          >
                            显示
                          </button>
                          <button
                            className="btn btn-sm btn-ghost"
                            onClick={() => handleCacheSleepWp(wp)}
                          >
                            设为离电
                          </button>
                        </div>
                      </div>
                    );
                  })}
                </div>
              </div>
            )}

            {tab === "device" && (
              <div className="panel-body">
                <div className="section-title">天气城市（Open-Meteo 免 Key）</div>
                <div className="todo-form">
                  <input
                    type="text"
                    value={settings.city}
                    onChange={(e) => setSettings((p) => ({ ...p, city: e.target.value }))}
                    placeholder="例如：上海 / 深圳 / 广州 / 北京"
                  />
                  <button className="btn" onClick={refreshExternalData}>
                    更新
                  </button>
                </div>

                <div className="section-title">Antigravity 用量状态 (`agy usage --json`)</div>
                <div className="info-card">
                  <div>计划：{agy?.plan_label || "--"}</div>
                  <div>状态：{agy?.available ? "正常" : agy?.message || "未查询"}</div>
                  <button className="btn btn-sm" onClick={refreshExternalData}>
                    重新测试 agy CLI
                  </button>
                </div>

                <div className="section-title">USB 串口（CH340 · 921600 baud）</div>
                <div className="info-card">
                  <div className="field-row">
                    <span>选择端口</span>
                    <select
                      value={settings.selectedPort || ""}
                      onChange={(e) => {
                        const port = e.target.value || null;
                        setSettings((p) => ({ ...p, selectedPort: port }));
                        connectSerial(port);
                      }}
                    >
                      <option value="">自动发现 CH340</option>
                      {ports.map((p) => (
                        <option key={p.name} value={p.name}>
                          {p.label}
                        </option>
                      ))}
                    </select>
                  </div>
                  <button
                    className="btn btn-sm"
                    onClick={() => listSerialPorts().then(setPorts)}
                  >
                    重新扫描串口
                  </button>
                  {device.last_error && <div className="err-text">{device.last_error}</div>}
                </div>
              </div>
            )}
          </div>
        </aside>
      </main>

      {toast && <div className="toast">{toast}</div>}
    </div>
  );
}
