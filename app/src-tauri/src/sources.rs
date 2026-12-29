use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::path::PathBuf;
use tokio::process::Command;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AgyBucket {
    pub label: String,
    pub remaining_pct: Option<f64>,
    pub used_pct: Option<f64>,
    pub reset_at: Option<String>,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct AgyUsageData {
    pub available: bool,
    pub plan_label: String,
    pub buckets: Vec<AgyBucket>,
    pub message: Option<String>,
    pub updated_at: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct WeatherData {
    pub city: String,
    pub temp_c: f64,
    pub apparent_c: f64,
    pub humidity: i64,
    pub condition: String,
    pub rain_prob: i64,
    pub high_c: f64,
    pub low_c: f64,
    pub advice: String,
    pub updated_at: String,
}

fn find_agy_binary() -> String {
    let candidates: Vec<PathBuf> = vec![
        PathBuf::from("agy"),
        PathBuf::from("/opt/homebrew/bin/agy"),
        PathBuf::from("/usr/local/bin/agy"),
    ];
    for c in &candidates {
        if c.is_absolute() && c.exists() {
            return c.to_string_lossy().to_string();
        }
    }
    if let Some(home) = dirs::home_dir() {
        for rel in [".local/bin/agy", ".antigravity/bin/agy"] {
            let p = home.join(rel);
            if p.exists() {
                return p.to_string_lossy().to_string();
            }
        }
    }
    "agy".to_string()
}

/// Calls official Antigravity CLI `agy usage --json` (zero model turn cost)
pub async fn fetch_agy_usage() -> AgyUsageData {
    let now = chrono::Local::now().format("%H:%M").to_string();
    let bin = find_agy_binary();

    let output = Command::new(&bin)
        .args(["usage", "--json"])
        .output()
        .await;

    let Ok(out) = output else {
        return AgyUsageData {
            available: false,
            plan_label: "Antigravity".into(),
            buckets: vec![],
            message: Some("未检测到 agy CLI，请在终端安装并登录后自动同步".into()),
            updated_at: now,
        };
    };

    if !out.status.success() {
        let stderr = String::from_utf8_lossy(&out.stderr).trim().to_string();
        return AgyUsageData {
            available: false,
            plan_label: "Antigravity".into(),
            buckets: vec![],
            message: Some(if stderr.is_empty() {
                "agy usage 返回错误，请检查登录状态".into()
            } else {
                stderr.chars().take(60).collect()
            }),
            updated_at: now,
        };
    }

    let raw = String::from_utf8_lossy(&out.stdout);
    let parsed: Result<Value, _> = serde_json::from_str(raw.trim());
    let Ok(val) = parsed else {
        return AgyUsageData {
            available: false,
            plan_label: "Antigravity".into(),
            buckets: vec![],
            message: Some("agy usage 输出非 JSON 格式".into()),
            updated_at: now,
        };
    };

    let plan_label = val
        .get("plan")
        .or_else(|| val.get("tier"))
        .or_else(|| val.get("planName"))
        .and_then(|v| v.as_str())
        .unwrap_or("Antigravity")
        .to_string();

    let mut buckets = Vec::new();
    let list = val
        .get("buckets")
        .or_else(|| val.get("groups"))
        .or_else(|| val.get("quotas"))
        .or_else(|| val.get("models"))
        .and_then(|v| v.as_array());

    if let Some(items) = list {
        for item in items.iter().take(4) {
            let label = item
                .get("label")
                .or_else(|| item.get("name"))
                .or_else(|| item.get("model"))
                .or_else(|| item.get("id"))
                .and_then(|v| v.as_str())
                .unwrap_or("Quota")
                .to_string();

            let rem_frac = item
                .get("remaining_fraction")
                .or_else(|| item.get("remainingFraction"))
                .and_then(|v| v.as_f64());

            let rem_pct = rem_frac.map(|f| (f * 100.0).clamp(0.0, 100.0)).or_else(|| {
                item.get("remainingPercent")
                    .or_else(|| item.get("remaining_percent"))
                    .and_then(|v| v.as_f64())
            });

            let used_pct = item
                .get("usedPercent")
                .or_else(|| item.get("used_percent"))
                .or_else(|| item.get("percent"))
                .and_then(|v| v.as_f64())
                .or_else(|| rem_pct.map(|r| (100.0 - r).clamp(0.0, 100.0)));

            let reset_at = item
                .get("reset_time")
                .or_else(|| item.get("resetTime"))
                .or_else(|| item.get("resetsAt"))
                .and_then(|v| v.as_str())
                .map(format_reset_hhmm);

            buckets.push(AgyBucket {
                label,
                remaining_pct: rem_pct,
                used_pct,
                reset_at,
            });
        }
    }

    AgyUsageData {
        available: true,
        plan_label,
        buckets,
        message: None,
        updated_at: now,
    }
}

fn format_reset_hhmm(iso: &str) -> String {
    if let Ok(dt) = chrono::DateTime::parse_from_rfc3339(iso) {
        return dt.with_timezone(&chrono::Local).format("%m-%d %H:%M").to_string();
    }
    iso.chars().take(16).collect()
}

fn wmo_to_zh(code: i64) -> &'static str {
    match code {
        0 => "晴",
        1 | 2 => "多云",
        3 => "阴",
        45 | 48 => "雾",
        51 | 53 | 55 => "毛毛雨",
        61 | 63 => "小中雨",
        65 => "大雨",
        71 | 73 | 75 => "降雪",
        80 | 81 | 82 => "阵雨",
        95 | 96 | 99 => "雷阵雨",
        _ => "多云",
    }
}

fn build_commute_advice(temp: f64, rain_prob: i64, code: i64) -> String {
    if rain_prob >= 45 || matches!(code, 51..=67 | 80..=99) {
        format!("降水概率 {}%，下班通勤记得带伞", rain_prob)
    } else if temp >= 31.0 {
        "室外炎热，注意防晒补水，穿轻薄短袖".into()
    } else if temp <= 10.0 {
        "室外偏冷，下班注意加外套防风".into()
    } else if temp <= 18.0 {
        "微凉舒适，早晚通勤建议备件薄外套".into()
    } else {
        "天气温和宜人，适合轻松通勤散步".into()
    }
}

/// Zero-API-key weather via Open-Meteo Geocoding + Forecast
pub async fn fetch_weather(city: &str) -> Result<WeatherData, String> {
    let client = reqwest::Client::builder()
        .timeout(std::time::Duration::from_secs(12))
        .build()
        .map_err(|e| e.to_string())?;

    let geo_url = format!(
        "https://geocoding-api.open-meteo.com/v1/search?name={}&count=1&language=zh&format=json",
        urlencoding_minimal(city.trim())
    );
    let geo: Value = client
        .get(&geo_url)
        .send()
        .await
        .map_err(|e| format!("地理编码请求失败: {}", e))?
        .json()
        .await
        .map_err(|e| e.to_string())?;

    let first = geo
        .get("results")
        .and_then(|r| r.as_array())
        .and_then(|a| a.first())
        .ok_or_else(|| format!("未找到城市: {}", city))?;

    let lat = first.get("latitude").and_then(|v| v.as_f64()).unwrap_or(23.13);
    let lon = first.get("longitude").and_then(|v| v.as_f64()).unwrap_or(113.26);
    let resolved_name = first
        .get("name")
        .and_then(|v| v.as_str())
        .unwrap_or(city)
        .to_string();

    let wx_url = format!(
        "https://api.open-meteo.com/v1/forecast?latitude={}&longitude={}&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max&timezone=auto&forecast_days=1",
        lat, lon
    );

    let wx: Value = client
        .get(&wx_url)
        .send()
        .await
        .map_err(|e| format!("天气请求失败: {}", e))?
        .json()
        .await
        .map_err(|e| e.to_string())?;

    let cur = wx.get("current").ok_or("缺少 current 字段")?;
    let daily = wx.get("daily").ok_or("缺少 daily 字段")?;

    let temp_c = cur.get("temperature_2m").and_then(|v| v.as_f64()).unwrap_or(0.0);
    let apparent_c = cur.get("apparent_temperature").and_then(|v| v.as_f64()).unwrap_or(temp_c);
    let humidity = cur.get("relative_humidity_2m").and_then(|v| v.as_i64()).unwrap_or(0);
    let code = cur.get("weather_code").and_then(|v| v.as_i64()).unwrap_or(0);

    let high_c = daily
        .get("temperature_2m_max")
        .and_then(|v| v.as_array())
        .and_then(|a| a.first())
        .and_then(|v| v.as_f64())
        .unwrap_or(temp_c);
    let low_c = daily
        .get("temperature_2m_min")
        .and_then(|v| v.as_array())
        .and_then(|a| a.first())
        .and_then(|v| v.as_f64())
        .unwrap_or(temp_c);
    let rain_prob = daily
        .get("precipitation_probability_max")
        .and_then(|v| v.as_array())
        .and_then(|a| a.first())
        .and_then(|v| v.as_i64())
        .unwrap_or(0);

    Ok(WeatherData {
        city: resolved_name,
        temp_c,
        apparent_c,
        humidity,
        condition: wmo_to_zh(code).into(),
        rain_prob,
        high_c,
        low_c,
        advice: build_commute_advice(temp_c, rain_prob, code),
        updated_at: chrono::Local::now().format("%H:%M").to_string(),
    })
}

fn urlencoding_minimal(input: &str) -> String {
    let mut out = String::new();
    for b in input.as_bytes() {
        match *b {
            b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'-' | b'_' | b'.' | b'~' => {
                out.push(*b as char);
            }
            _ => out.push_str(&format!("%{:02X}", b)),
        }
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn commute_advice_handles_rain_and_temp_bands() {
        assert!(build_commute_advice(24.0, 60, 2).contains("带伞"));
        assert!(build_commute_advice(33.0, 10, 0).contains("防晒"));
        assert!(build_commute_advice(8.0, 5, 1).contains("外套"));
        assert!(build_commute_advice(22.0, 10, 0).contains("宜人"));
    }

    #[test]
    fn urlencoding_handles_cjk_city() {
        let enc = urlencoding_minimal("广州");
        assert!(enc.starts_with('%'));
        assert!(!enc.contains('广'));
    }
}
