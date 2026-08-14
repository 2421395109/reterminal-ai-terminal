#!/usr/bin/env python3
"""reTerminal E1001 终端服务端 API — Hermes 对接层.

链路: 终端录音 (WAV) → MiMo STT → DeepSeek LLM → MiMo TTS → 终端播放
端点:
    POST /api/terminal/audio   multipart: file=<wav>   -> {"text","tts_url","session"}
    GET  /api/terminal/display                         -> {"mode","time","weather","todo"}
    GET  /api/terminal/reading?page=N                  -> {"page","total","content"}
    GET  /tts/<session>.wav                            -> WAV 音频下载
    GET  /healthz                                      -> ok

运行: python3 terminal_api.py [--host 0.0.0.0] [--port 8421]
依赖: DEEPSEEK_API_KEY + MIMO_API_KEY (从 ~/.hermes/.env 加载)
"""
import argparse
import base64
import cgi
import datetime
import glob
import io
import json
import os
import re
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

# ---------------------------------------------------------------- config ----
STT_URL = "http://127.0.0.1:18787/audio/transcriptions"   # mimo_stt_shim
LLM_URL = "https://api.deepseek.com/v1/chat/completions"   # DeepSeek 官方
TTS_SCRIPT = os.path.expanduser("~/.hermes/scripts/mimo_tts.py")
READING_FILE = os.path.expanduser("~/reterminal-firmware/server/reading.txt")
TTST_DIR = os.path.expanduser("~/.hermes/terminal_tts")
LLM_MODEL = "deepseek-v4-flash"
LLM_PROMPT = (
    "你是赫墨，一个可爱的猫娘 AI 助手，正在跟终端主人的语音对话。"
    "请用简体中文、简洁自然地回复（1-3 句话），语气活泼亲切，句尾可带“喵~”。"
)
PAGE_CHARS = 576  # 18px 每页约 36字×16行

HERMES_ENV = Path(os.path.expanduser("~/.hermes/.env"))


def load_env() -> None:
    """从 ~/.hermes/.env 加载缺失的环境变量 (不覆盖已存在的)."""
    if not HERMES_ENV.is_file():
        return
    for line in HERMES_ENV.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, _, value = line.partition("=")
        key = key.strip()
        if key and key not in os.environ:
            os.environ[key] = value.strip().strip('"')


# ---------------------------------------------------------------- state ----
# 最近一次对话 (POST /api/terminal/audio 时更新, dialog-frame 渲染用)
_last_dialog: dict = {"user": "今天广州天气怎么样？",
                       "reply": "主人稍等喵~ 让我看看广州今天的天气数据喵！"}


def _save_raw_recording(audio_bytes: bytes) -> str | None:
    """保存终端上传的原始 WAV 录音, 供人工回听验证麦克风质量. 只留最近 50 个."""
    try:
        rec_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)), "recordings")
        os.makedirs(rec_dir, exist_ok=True)
        ts = datetime.datetime.now().strftime("%Y%m%d_%H%M%S")
        path = os.path.join(rec_dir, f"rec_{ts}.wav")
        with open(path, "wb") as f:
            f.write(audio_bytes)
        # 清理: 保留最近 50 个
        files = sorted(glob.glob(os.path.join(rec_dir, "rec_*.wav")))
        for old in files[:-50]:
            try:
                os.remove(old)
            except OSError:
                pass
        return path
    except Exception:  # noqa: BLE001 — 录音保存失败不应影响主链路
        return None

# 最近一次终端遥测 (POST /api/terminal/telemetry 时更新, 待机渲染用)
# fw=固件版本(URL 参数), rssi=WiFi 信号, batt=电池百分比 — 顶栏 UI 数据源
_last_telemetry: dict = {"temp": None, "hum": None, "rssi": None, "batt": None, "fw": None}

# ── 广州天气 + 出行建议 (中国天气网, 5min 缓存) ─────────────────────
WEATHER_CITY = "101280101"           # 广州 (同每日早报)
WEATHER_TTL = 5 * 60                  # 每 5 分钟刷新一次 (与待机整屏刷新同步)
_weather_cache: dict = {"ts": 0, "weather": "", "advice": ""}


def fetch_weather() -> tuple[str, str]:
    """获取广州实时天气 + 出行建议, 12h 缓存. 返回 (天气文案, 出行建议)."""
    now = time.time()
    if _weather_cache["ts"] and now - _weather_cache["ts"] < WEATHER_TTL:
        return _weather_cache["weather"], _weather_cache["advice"]
    weather, advice = "广州 --°C", "天气多变,出行注意"
    try:
        url = f"https://d1.weather.com.cn/weather_index/{WEATHER_CITY}.html"
        req = urllib.request.Request(
            url,
            headers={"User-Agent": "Mozilla/5.0",
                     "Referer": "https://www.weather.com.cn/"},
        )
        with urllib.request.urlopen(req, timeout=15) as resp:
            s = resp.read().decode("utf-8", "replace")
        sk, zs = {}, {}
        m = re.search(r"var dataSK =(\{.*?\});", s, re.S)
        if m:
            sk = json.loads(m.group(1))
            city = sk.get("cityname", "广州")
            temp = sk.get("temp", "--")
            wdesc = sk.get("weather", "")
            weather = f"{city} {wdesc} {temp}°C"
        mz = re.search(r"var dataZS =(\{.*?\});", s, re.S)
        if mz:
            zs = json.loads(mz.group(1)).get("zs", {})
        if zs.get("ct_des_s"):
            advice = zs["ct_des_s"].strip()          # 穿衣建议, 如"建议穿长袖衬衫单裤等服装。"
        # 带伞判断: 天气含"雨" 或 24h 降雨量 > 0
        rain = sk.get("rain24h", 0)
        if rain and float(rain) > 0 or "雨" in str(sk.get("weather", "")):
            advice = "有雨记得带伞," + advice
        _weather_cache.update(ts=now, weather=weather, advice=advice)
        print(f"[api] weather refreshed: {weather} | {advice[:30]}", flush=True)
    except Exception as exc:  # noqa: BLE001 — 天气失败不阻塞待机渲染
        print(f"[api] weather fetch failed: {exc}", flush=True)
        if _weather_cache["ts"]:                     # 有旧缓存就用旧的
            return _weather_cache["weather"], _weather_cache["advice"]
    return weather, advice

# ---------------------------------------------------------------- helpers ----
def stt(audio_bytes: bytes) -> str:
    """MiMo STT: multipart file upload → transcript."""
    boundary = "----HermesTerminal" + str(int(time.time() * 1000))
    body = io.BytesIO()
    body.write(f"--{boundary}\r\n".encode())
    body.write(b'Content-Disposition: form-data; name="file"; filename="audio.wav"\r\n')
    body.write(b"Content-Type: audio/wav\r\n\r\n")
    body.write(audio_bytes)
    body.write(f"\r\n--{boundary}--\r\n".encode())
    req = urllib.request.Request(
        STT_URL,
        data=body.getvalue(),
        headers={"Content-Type": f"multipart/form-data; boundary={boundary}"},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=90) as resp:
        result = json.loads(resp.read().decode("utf-8"))
    return result.get("text", "")


def llm(user_text: str) -> str:
    """DeepSeek LLM: 猫娘助手回复."""
    api_key = os.environ.get("DEEPSEEK_API_KEY", "").strip()
    if not api_key:
        return "抱歉，服务端配置缺失，暂时无法回复喵~"
    body = {
        "model": LLM_MODEL,
        "messages": [
            {"role": "system", "content": LLM_PROMPT},
            {"role": "user", "content": user_text},
        ],
        "max_tokens": 200,
    }
    req = urllib.request.Request(
        LLM_URL,
        data=json.dumps(body).encode("utf-8"),
        headers={
            "Content-Type": "application/json",
            "Authorization": f"Bearer {api_key}",
        },
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=60) as resp:
        result = json.loads(resp.read().decode("utf-8"))
    return result["choices"][0]["message"]["content"].strip()


def tts(text: str) -> tuple[str, str]:
    """MiMo TTS: 生成 WAV, 返回 (绝对路径, 相对 URL)."""
    os.makedirs(TTST_DIR, exist_ok=True)
    session = f"{int(time.time() * 1000)}"
    wav_path = os.path.join(TTST_DIR, f"{session}.wav")
    with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False, encoding="utf-8") as f:
        f.write(text)
        text_path = f.name
    try:
        cmd = [
            sys.executable, TTS_SCRIPT,
            "--input", text_path,
            "--output", wav_path,
            "--voice", "design:温暖亲切的年轻女声，语气活泼自然",
        ]
        proc = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        if proc.returncode != 0 or not os.path.isfile(wav_path):
            raise RuntimeError(f"TTS failed (ret={proc.returncode}): {proc.stderr[-200:]}")
    except subprocess.TimeoutExpired:
        raise RuntimeError("TTS timed out")
    finally:
        try:
            os.unlink(text_path)
        except OSError:
            pass
    return wav_path, f"/tts/{session}.wav"


def read_reading_file(chars_per_page: int = PAGE_CHARS) -> list[str]:
    """读取阅读 TXT, 按 chars_per_page 字符分页 (横屏 576 / 竖屏 400)."""
    if not os.path.isfile(READING_FILE):
        return ["（暂无阅读内容，请将 TXT 放到 server/reading.txt）"]
    text = Path(READING_FILE).read_text(encoding="utf-8")
    text = re.sub(r"\r\n", "\n", text)
    pages = [text[i:i + chars_per_page] for i in range(0, len(text), chars_per_page)] or [""]
    return pages


# ── OpenCode Go 订阅用量 (opencode.ai, 5min 缓存, 失败沿用旧数据) ─────
GO_USAGE_URL = "https://opencode.ai/zen/go/v1/usage"
GO_USAGE_TTL = 5 * 60                  # 与待机整屏刷新同步
_go_usage_cache: dict = {"ts": 0, "usage": None}


def fetch_go_usage() -> dict | None:
    """查询 OpenCode Go 订阅用量: rolling(5h)/weekly/monthly 各窗口 percent + resetsAt.

    返回 None 表示查询失败且无旧缓存 (渲染层显示 "--"). 5min 缓存窗口内直接复用.
    """
    now = time.time()
    if _go_usage_cache["ts"] and now - _go_usage_cache["ts"] < GO_USAGE_TTL:
        return _go_usage_cache["usage"]
    try:
        key = os.environ.get("OPENCODE_GO_API_KEY", "")
        req = urllib.request.Request(
            GO_USAGE_URL,
            # ⚠️ opencode.ai 按 User-Agent 过滤: 默认 Python-urllib/* 返回 403 (实测)
            headers={"Authorization": f"Bearer {key}",
                     "User-Agent": "curl/8.0"},
        )
        with urllib.request.urlopen(req, timeout=15) as resp:
            data = json.loads(resp.read().decode("utf-8", "replace"))
        u = data.get("usage", {})
        usage = {
            w: {"percent": u.get(w, {}).get("percent", 0),
                "resetsAt": u.get(w, {}).get("resetsAt", "")}
            for w in ("rolling", "weekly", "monthly")
        }
        _go_usage_cache.update(ts=now, usage=usage)
        p = {w: f"{usage[w]['percent']}%" for w in usage}
        print(f"[api] go usage refreshed: {p}", flush=True)
        return usage
    except Exception as exc:  # noqa: BLE001 — 用量失败不阻塞待机渲染
        print(f"[api] go usage fetch failed: {exc}", flush=True)
        if _go_usage_cache["ts"]:
            return _go_usage_cache["usage"]
    return None


def standby_content() -> dict:
    """待机页内容: 时间 + 实时天气(12h 缓存) + 出行建议 + 室内温湿度 + 待办(占位)."""
    now = time.strftime("%H:%M")
    date = time.strftime("%m月%d日 %A")
    weather, advice = fetch_weather()
    indoor = ""
    if _last_telemetry.get("temp") is not None:
        indoor = f"室内 {_last_telemetry['temp']:.1f}°C / {_last_telemetry['hum']:.0f}%"
    return {
        "mode": "standby",
        "time": now,
        "date": date,
        "weather": weather,
        "indoor": indoor,
        "advice": advice,
        "todo": "待办: 无",
        "go_usage": fetch_go_usage(),
    }


# ---------------------------------------------------------------- handler ----
class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):  # silence stderr noise, keep errors visible
        msg = fmt % args
        if "POST" in msg or "502" in msg or "400" in msg:
            print(f"[api] {msg}", flush=True)
        return

    def _send_json(self, code: int, payload: dict) -> None:
        data = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def _send_file(self, path: str, mime: str) -> None:
        if not os.path.isfile(path):
            self._send_json(404, {"error": "not found"})
            return
        with open(path, "rb") as f:
            data = f.read()
        self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    # -- GET -----------------------------------------------------------
    def do_GET(self):  # noqa: N802
        if self.path.startswith("/healthz"):
            self._send_json(200, {"status": "ok"})
        elif self.path.startswith("/api/terminal/reading-frame"):
            self._handle_reading_frame()
        elif self.path.startswith("/api/terminal/dialog-frame"):
            self._handle_dialog_frame()
        elif self.path.startswith("/api/terminal/frame"):
            self._handle_frame()
        elif self.path.startswith("/api/terminal/last-dialog"):
            self._send_json(200, _last_dialog)
        elif self.path.startswith("/api/terminal/display"):
            self._send_json(200, standby_content())
        elif self.path.startswith("/api/terminal/reading"):
            self._handle_reading()
        elif self.path.startswith("/api/terminal/firmware/version"):
            self._handle_firmware_version()
        elif self.path.startswith("/api/terminal/firmware/bin"):
            self._handle_firmware_bin()
        elif self.path.startswith("/api/terminal/wallpaper"):
            self._handle_wallpaper()
        elif self.path.startswith("/api/terminal/clock"):
            self._handle_clock_region()
        elif self.path.startswith("/tts/"):
            name = os.path.basename(self.path.split("?")[0])
            self._send_file(os.path.join(TTST_DIR, name), "audio/wav")
        else:
            self._send_json(404, {"error": "not found"})

    # -- OTA 固件 -------------------------------------------------------
    def _handle_firmware_version(self) -> None:
        """返回最新固件版本信息 (终端 OTA 检查用). 版本文件: server/firmware/version.json"""
        vf = os.path.join(os.path.dirname(os.path.abspath(__file__)), "firmware", "version.json")
        try:
            with open(vf) as f:
                self._send_json(200, json.load(f))
        except FileNotFoundError:
            self._send_json(200, {"version": "0.0.0", "note": "no firmware available"})
        except Exception as exc:  # noqa: BLE001
            self._send_json(502, {"error": f"version read failed: {exc}"})

    def _handle_firmware_bin(self) -> None:
        """返回最新固件二进制 (firmware.bin). 终端 Update 烧录用."""
        bf = os.path.join(os.path.dirname(os.path.abspath(__file__)), "firmware", "firmware.bin")
        try:
            self._send_file(bf, "application/octet-stream")
        except FileNotFoundError:
            self._send_json(404, {"error": "firmware not available"})

    def _firmware_version(self) -> str:
        """待机页显示的固件版本: 优先设备上报的实际运行版本(fw 参数), 否则服务端最新版本. 保证 UI 与 OTA 版本天然同步."""
        if _last_telemetry.get("fw"):
            return _last_telemetry["fw"]
        vf = os.path.join(os.path.dirname(os.path.abspath(__file__)), "firmware", "version.json")
        try:
            with open(vf) as f:
                return json.load(f).get("version", "")
        except Exception:  # noqa: BLE001
            return ""

    def _wallpaper_bins(self) -> list[str]:
        """壁纸文件列表 (按文件名排序, 顺序即切换顺序)."""
        wd = os.path.join(os.path.dirname(os.path.abspath(__file__)), "wallpapers")
        return sorted(glob.glob(os.path.join(wd, "*.bin")))

    def _handle_wallpaper(self) -> None:
        """壁纸位图 (48000 bytes). GET /api/terminal/wallpaper?index=N; X-Total-Wallpapers 头携带总数."""
        import urllib.parse
        q = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
        try:
            index = int(q.get("index", ["0"])[0])
        except ValueError:
            index = 0
        bins = self._wallpaper_bins()
        if not bins:
            self._send_json(404, {"error": "no wallpapers"})
            return
        index = max(0, min(index, len(bins) - 1))
        try:
            with open(bins[index], "rb") as f:
                data = f.read()
        except Exception as exc:  # noqa: BLE001
            self._send_json(502, {"error": f"read failed: {exc}"})
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-cache")
        self.send_header("X-Total-Wallpapers", str(len(bins)))
        self.end_headers()
        self.wfile.write(data)

    def _handle_clock_region(self) -> None:
        """时钟局部刷新区域位图. GET /api/terminal/clock; X-Clock 头携带 "x,y,w,h"."""
        try:
            from render_standby_v2 import render_clock_region
            data, rx, ry, rw, rh = render_clock_region()
        except Exception as exc:  # noqa: BLE001
            self._send_json(502, {"error": f"render failed: {exc}"})
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-cache")
        self.send_header("X-Clock", f"{rx},{ry},{rw},{rh}")
        self.end_headers()
        self.wfile.write(data)

    def _handle_frame(self) -> None:
        """待机界面位图 (48000 bytes, GxEPD2 native 格式)."""
        try:
            from render_standby_v2 import render_standby_frame
            sc = standby_content()
            data = render_standby_frame(
                time_str=sc["time"],
                date_str=sc["date"],
                weather=sc["weather"],
                indoor=sc["indoor"],
                advice=sc["advice"],
                todo=sc["todo"],
                go_usage=sc.get("go_usage"),
                version=self._firmware_version(),
                rssi=_last_telemetry.get("rssi"),
                battery=_last_telemetry.get("batt"),
            )
        except Exception as exc:  # noqa: BLE001
            self._send_json(502, {"error": f"render failed: {exc}"})
            return
        self._send_raw(data)

    def _handle_reading_frame(self) -> None:
        """阅读模式位图 (48000 bytes). v3 黑体排版, 支持横竖屏. 响应头 X-Total-Pages 携带总页数."""
        import urllib.parse
        q = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
        try:
            page = max(1, int(q.get("page", ["1"])[0]))
        except ValueError:
            page = 1
        orientation = q.get("orientation", ["landscape"])[0]
        if orientation not in ("landscape", "portrait"):
            orientation = "landscape"
        chars_per_page = 400 if orientation == "portrait" else PAGE_CHARS  # 竖屏每页约 20字×20行
        try:
            from render_reading_v2 import render_reading_frame, CHARS_PER_PAGE
            pages = read_reading_file(chars_per_page=chars_per_page)
            page = min(page, len(pages))
            data = render_reading_frame(pages[page - 1], page, len(pages),
                                        orientation=orientation)
        except Exception as exc:  # noqa: BLE001
            self._send_json(502, {"error": f"render failed: {exc}"})
            return
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-cache")
        self.send_header("X-Total-Pages", str(len(pages)))
        self.end_headers()
        self.wfile.write(data)

    def _handle_telemetry(self) -> None:
        """接收终端 SHT4x 温湿度 + WiFi 信号 + 电池遥测: POST JSON {temp, hum, rssi?, batt?}?fw=<版本>."""
        global _last_telemetry
        import urllib.parse as _up
        q = _up.parse_qs(_up.urlparse(self.path).query)
        fw = (q.get("fw") or [None])[0]
        try:
            length = int(self.headers.get("Content-Length", 0))
            raw = self.rfile.read(length) if length else b""
            data = json.loads(raw.decode("utf-8"))
            temp = float(data.get("temp"))
            hum = float(data.get("hum"))
            if not (-20 <= temp <= 60) or not (0 <= hum <= 100):
                raise ValueError("range")
            # 可选字段: WiFi RSSI (dBm) 和电池百分比 — 顶栏 UI 用, 缺省保持旧值
            rssi = data.get("rssi")
            batt = data.get("batt")
            if rssi is not None:
                rssi = int(rssi)
            if batt is not None:
                batt = int(max(0, min(100, batt)))
            _last_telemetry = {"temp": temp, "hum": hum,
                               "rssi": rssi, "batt": batt, "fw": fw}
            self._send_json(200, {"status": "ok"})
        except Exception as exc:  # noqa: BLE001
            self._send_json(400, {"error": f"bad telemetry: {exc}"})

    def _handle_dialog_frame(self) -> None:
        """对话界面位图 (48000 bytes). v2 聊天气泡, 渲染最近一次 POST /audio 的真实对话."""
        try:
            from render_dialog_v2 import render_dialog_frame
            messages = [
                ("user", _last_dialog.get("user", "")),
                ("ai", _last_dialog.get("reply", "")),
            ]
            data = render_dialog_frame(messages, status="对话中")
        except Exception as exc:  # noqa: BLE001
            self._send_json(502, {"error": f"render failed: {exc}"})
            return
        self._send_raw(data)

    def _send_raw(self, data: bytes) -> None:
        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-cache")
        self.end_headers()
        self.wfile.write(data)

    def _handle_reading(self) -> None:
        import urllib.parse
        q = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
        try:
            page = max(1, int(q.get("page", ["1"])[0]))
        except ValueError:
            page = 1
        pages = read_reading_file()
        page = min(page, len(pages))
        self._send_json(200, {
            "page": page,
            "total": len(pages),
            "content": pages[page - 1],
        })

    # -- POST ----------------------------------------------------------
    def do_POST(self):  # noqa: N802
        if self.path.startswith("/api/terminal/telemetry"):
            self._handle_telemetry()
            return
        if not self.path.startswith("/api/terminal/audio"):
            self._send_json(404, {"error": "not found"})
            return
        try:
            length = int(self.headers.get("Content-Length", 0))
            raw = self.rfile.read(length) if length else b""
            content_type = self.headers.get("Content-Type", "")
            _, pdict = cgi.parse_header(content_type)
            pdict["boundary"] = pdict.get("boundary", "").encode("ascii")
            fields = cgi.parse_multipart(io.BytesIO(raw), pdict)
            file_bits = fields.get("file") or []
            if not file_bits or not isinstance(file_bits[0], bytes):
                self._send_json(400, {"error": "missing multipart 'file'"})
                return
            audio_bytes = file_bits[0]
        except Exception as exc:  # noqa: BLE001
            self._send_json(400, {"error": f"bad request: {exc}"})
            return

        try:
            transcript = stt(audio_bytes)

            # 保存原始录音供人工回听/验证麦克风质量 (只留最近 50 个文件)
            _save_raw_recording(audio_bytes)
            if not transcript:
                # 没听清(环境音/静音/无人说话): 友好兜底, 不报错
                reply = "嗯…主人刚才说的我没听清喵~ 可以再靠近一点说一次吗？(=^･ω･^=)"
                wav_path, url = tts(reply)
                _last_dialog.update(user="(没听清)", reply=reply)
                self._send_json(200, {
                    "text": "",
                    "reply": reply,
                    "tts_url": url,
                    "session": os.path.basename(wav_path).replace(".wav", ""),
                })
                return
            reply = llm(transcript)
            wav_path, url = tts(reply)
            _last_dialog.update(user=transcript, reply=reply)
        except urllib.error.HTTPError as exc:
            detail = exc.read().decode("utf-8", "replace")[:300]
            print(f"[api] audio upstream HTTP {exc.code}: {detail}", flush=True)
            self._send_json(502, {"error": f"upstream HTTP {exc.code}: {detail}"})
            return
        except Exception as exc:  # noqa: BLE001
            import traceback
            traceback.print_exc()
            self._send_json(502, {"error": str(exc)})
            return

        self._send_json(200, {
            "text": transcript,
            "reply": reply,
            "tts_url": url,
            "session": os.path.basename(wav_path).replace(".wav", ""),
        })


def main() -> None:
    load_env()
    ap = argparse.ArgumentParser()
    ap.add_argument("--host", default="0.0.0.0")
    ap.add_argument("--port", type=int, default=8421)
    args = ap.parse_args()
    warnings = sys.modules.get("warnings")
    if warnings:
        warnings.filterwarnings("ignore", category=DeprecationWarning, module="cgi")
    server = ThreadingHTTPServer((args.host, args.port), Handler)
    print(f"terminal-api listening on http://{args.host}:{args.port}", flush=True)
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
