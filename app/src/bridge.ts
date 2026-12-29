import type {
  AgyUsageData,
  ButtonEventPayload,
  DeviceStatus,
  PersistedState,
  PortInfo,
  TelemetryData,
  WeatherData,
} from "./types";

const LOCAL_STORAGE_KEY = "reterminal-desk-v2-state";

export function isTauriRuntime(): boolean {
  return typeof window !== "undefined" && "__TAURI_INTERNALS__" in window;
}

async function tauriInvoke<T>(cmd: string, args?: Record<string, unknown>): Promise<T> {
  const { invoke } = await import("@tauri-apps/api/core");
  return invoke<T>(cmd, args);
}

export async function listSerialPorts(): Promise<PortInfo[]> {
  if (!isTauriRuntime()) return [];
  return tauriInvoke<PortInfo[]>("list_serial_ports");
}

export async function connectSerial(portName: string | null): Promise<void> {
  if (!isTauriRuntime()) return;
  await tauriInvoke("connect_serial", { portName });
}

export async function getDeviceStatus(): Promise<DeviceStatus> {
  if (!isTauriRuntime()) {
    return {
      connected: false,
      port_name: null,
      last_error: "浏览器预览模式（在 Tauri 桌面应用中自动连接 CH340 串口）",
    };
  }
  return tauriInvoke<DeviceStatus>("get_device_status");
}

export async function pushFrame(bitmap: Uint8Array, fullRefresh: boolean): Promise<void> {
  if (!isTauriRuntime()) return;
  await tauriInvoke("push_frame", { bitmap: Array.from(bitmap), fullRefresh });
}

export async function pushRegion(
  x: number,
  y: number,
  w: number,
  h: number,
  bitmap: Uint8Array
): Promise<void> {
  if (!isTauriRuntime()) return;
  await tauriInvoke("push_region", { x, y, w, h, bitmap: Array.from(bitmap) });
}

export async function cacheSleepWallpaper(bitmap: Uint8Array): Promise<void> {
  if (!isTauriRuntime()) return;
  await tauriInvoke("cache_sleep_wallpaper", { bitmap: Array.from(bitmap) });
}

export async function enterSleep(useCached: boolean): Promise<void> {
  if (!isTauriRuntime()) return;
  await tauriInvoke("enter_sleep", { useCached });
}

export async function requestTelemetry(): Promise<void> {
  if (!isTauriRuntime()) return;
  await tauriInvoke("request_telemetry");
}

export async function fetchAgyUsage(): Promise<AgyUsageData> {
  if (!isTauriRuntime()) {
    const now = new Date().toTimeString().slice(0, 5);
    return {
      available: true,
      plan_label: "Antigravity (预览数据)",
      buckets: [
        { label: "Gemini 4 Neon", remaining_pct: 78, used_pct: 22, reset_at: "5h 窗口" },
        { label: "Gemini 4 Carbon", remaining_pct: 91, used_pct: 9, reset_at: "周窗口" },
      ],
      message: null,
      updated_at: now,
    };
  }
  return tauriInvoke<AgyUsageData>("fetch_agy_usage");
}

export async function fetchWeather(city: string): Promise<WeatherData> {
  if (isTauriRuntime()) {
    return tauriInvoke<WeatherData>("fetch_weather", { city });
  }
  // Browser preview fallback using Open-Meteo directly
  const now = new Date().toTimeString().slice(0, 5);
  try {
    const geoRes = await fetch(
      `https://geocoding-api.open-meteo.com/v1/search?name=${encodeURIComponent(city)}&count=1&language=zh&format=json`
    );
    const geo = await geoRes.json();
    const first = geo?.results?.[0];
    if (!first) throw new Error("未找到城市");
    const wxRes = await fetch(
      `https://api.open-meteo.com/v1/forecast?latitude=${first.latitude}&longitude=${first.longitude}&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max&timezone=auto&forecast_days=1`
    );
    const wx = await wxRes.json();
    const temp = Number(wx.current?.temperature_2m ?? 24);
    const rain = Number(wx.daily?.precipitation_probability_max?.[0] ?? 15);
    return {
      city: first.name || city,
      temp_c: temp,
      apparent_c: Number(wx.current?.apparent_temperature ?? temp),
      humidity: Number(wx.current?.relative_humidity_2m ?? 55),
      condition: rain >= 45 ? "阵雨" : "多云",
      rain_prob: rain,
      high_c: Number(wx.daily?.temperature_2m_max?.[0] ?? temp + 3),
      low_c: Number(wx.daily?.temperature_2m_min?.[0] ?? temp - 4),
      advice: rain >= 45 ? `降水概率 ${rain}%，下班通勤记得带伞` : "天气温和舒适，适合轻松通勤",
      updated_at: now,
    };
  } catch {
    return {
      city,
      temp_c: 24.5,
      apparent_c: 25.0,
      humidity: 58,
      condition: "晴",
      rain_prob: 10,
      high_c: 27,
      low_c: 19,
      advice: "天气温和舒适，适合轻松通勤",
      updated_at: now,
    };
  }
}

export async function loadAppState(): Promise<PersistedState | null> {
  if (isTauriRuntime()) {
    return tauriInvoke<PersistedState | null>("load_app_state");
  }
  const raw = localStorage.getItem(LOCAL_STORAGE_KEY);
  if (!raw) return null;
  try {
    return JSON.parse(raw) as PersistedState;
  } catch {
    return null;
  }
}

export async function saveAppState(state: PersistedState): Promise<void> {
  if (isTauriRuntime()) {
    await tauriInvoke("save_app_state", { state });
    return;
  }
  localStorage.setItem(LOCAL_STORAGE_KEY, JSON.stringify(state));
}

export async function subscribeDeviceEvents(handlers: {
  onStatus: (s: DeviceStatus) => void;
  onTelemetry: (t: TelemetryData) => void;
  onButton: (b: ButtonEventPayload) => void;
  onTrayAction: (action: string) => void;
}): Promise<() => void> {
  if (!isTauriRuntime()) return () => {};
  const { listen } = await import("@tauri-apps/api/event");
  const unsubs = await Promise.all([
    listen<DeviceStatus>("device-status", (e) => handlers.onStatus(e.payload)),
    listen<TelemetryData>("device-telemetry", (e) => handlers.onTelemetry(e.payload)),
    listen<ButtonEventPayload>("device-button", (e) => handlers.onButton(e.payload)),
    listen<string>("tray-action", (e) => handlers.onTrayAction(e.payload)),
  ]);
  return () => {
    unsubs.forEach((u) => u());
  };
}
