use serde_json::Value;
use std::fs;
use std::path::PathBuf;

fn state_path() -> Result<PathBuf, String> {
    let base = dirs::config_dir().ok_or("无法获取系统配置目录")?;
    let dir = base.join("reterminal-desk-v2");
    fs::create_dir_all(&dir).map_err(|e| e.to_string())?;
    Ok(dir.join("state.json"))
}

pub fn load_state() -> Result<Option<Value>, String> {
    let path = state_path()?;
    if !path.exists() {
        return Ok(None);
    }
    let text = fs::read_to_string(&path).map_err(|e| e.to_string())?;
    let val: Value = serde_json::from_str(&text).map_err(|e| e.to_string())?;
    Ok(Some(val))
}

pub fn save_state(state: &Value) -> Result<(), String> {
    let path = state_path()?;
    let text = serde_json::to_string_pretty(state).map_err(|e| e.to_string())?;
    fs::write(&path, text).map_err(|e| e.to_string())
}
