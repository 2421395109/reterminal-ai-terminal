export type TemplateId = "swiss-grid" | "minimal-clock" | "focus-todo" | "wallpaper";

export type WidgetId = "agy" | "weather" | "todos";

export type DitherMode = "atkinson" | "floyd-steinberg" | "threshold";

export interface TodoItem {
  id: string;
  text: string;
  done: boolean;
  createdAt: number;
}

export interface WallpaperItem {
  id: string;
  name: string;
  kind: "builtin" | "custom";
  builtinKey?: "mountain" | "minimal-wave" | "bauhaus";
  dataUrl?: string;
  ditherMode: DitherMode;
  contrast: number; // -50..50
}

export interface AppSettings {
  city: string;
  activeTemplate: TemplateId;
  widgetOrder: WidgetId[];
  enabledWidgets: Record<WidgetId, boolean>;
  showIndoorSensor: boolean;
  showWallpaperClock: boolean;
  autoFullRefreshEvery: number; // partial refreshes before auto full refresh
  dataPollMinutes: number;
  activeWallpaperId: string;
  sleepWallpaperId: string;
  selectedPort: string | null;
}

export interface PersistedState {
  settings: AppSettings;
  todos: TodoItem[];
  wallpapers: WallpaperItem[];
}

export interface PortInfo {
  name: string;
  label: string;
  is_ch340: boolean;
}

export interface DeviceStatus {
  connected: boolean;
  port_name: string | null;
  last_error: string | null;
}

export interface TelemetryData {
  temp_c: number | null;
  hum_rh: number | null;
  batt_pct: number;
  batt_mv: number;
  uptime_s: number;
}

export interface ButtonEventPayload {
  key: "select" | "right" | "left" | "unknown";
  event: "short" | "long" | "none";
}

export interface AgyBucket {
  label: string;
  remaining_pct: number | null;
  used_pct: number | null;
  reset_at: string | null;
}

export interface AgyUsageData {
  available: boolean;
  plan_label: string;
  buckets: AgyBucket[];
  message: string | null;
  updated_at: string;
}

export interface WeatherData {
  city: string;
  temp_c: number;
  apparent_c: number;
  humidity: number;
  condition: string;
  rain_prob: number;
  high_c: number;
  low_c: number;
  advice: string;
  updated_at: string;
}

export interface ClockRegionRect {
  x: number;
  y: number;
  w: number;
  h: number;
}
