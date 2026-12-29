mod protocol;
mod serial_mgr;
mod sources;
mod storage;

use serde_json::Value;
use serial_mgr::{list_available_ports, DeviceStatus, PortInfo, SerialCommand, SerialManager};
use sources::{AgyUsageData, WeatherData};
use tauri::menu::{Menu, MenuItem};
use tauri::tray::{MouseButton, MouseButtonState, TrayIconBuilder, TrayIconEvent};
use tauri::{Emitter, Manager, State};

#[tauri::command]
fn list_serial_ports() -> Vec<PortInfo> {
    list_available_ports()
}

#[tauri::command]
fn connect_serial(port_name: Option<String>, mgr: State<'_, SerialManager>) -> Result<(), String> {
    mgr.send(SerialCommand::Connect(port_name))
}

#[tauri::command]
fn get_device_status(mgr: State<'_, SerialManager>) -> DeviceStatus {
    mgr.get_status()
}

#[tauri::command]
fn push_frame(bitmap: Vec<u8>, full_refresh: bool, mgr: State<'_, SerialManager>) -> Result<(), String> {
    if full_refresh {
        mgr.send(SerialCommand::SendFullFrame(bitmap))
    } else {
        mgr.send(SerialCommand::SendPartialFrame(bitmap))
    }
}

#[tauri::command]
fn push_region(x: u16, y: u16, w: u16, h: u16, bitmap: Vec<u8>, mgr: State<'_, SerialManager>) -> Result<(), String> {
    mgr.send(SerialCommand::SendRegion { x, y, w, h, data: bitmap })
}

#[tauri::command]
fn cache_sleep_wallpaper(bitmap: Vec<u8>, mgr: State<'_, SerialManager>) -> Result<(), String> {
    mgr.send(SerialCommand::CacheSleepWallpaper(bitmap))
}

#[tauri::command]
fn enter_sleep(use_cached: bool, mgr: State<'_, SerialManager>) -> Result<(), String> {
    mgr.send(SerialCommand::EnterSleep(use_cached))
}

#[tauri::command]
fn request_telemetry(mgr: State<'_, SerialManager>) -> Result<(), String> {
    mgr.send(SerialCommand::RequestTelemetry)
}

#[tauri::command]
async fn fetch_agy_usage() -> AgyUsageData {
    sources::fetch_agy_usage().await
}

#[tauri::command]
async fn fetch_weather(city: String) -> Result<WeatherData, String> {
    sources::fetch_weather(&city).await
}

#[tauri::command]
fn load_app_state() -> Result<Option<Value>, String> {
    storage::load_state()
}

#[tauri::command]
fn save_app_state(state: Value) -> Result<(), String> {
    storage::save_state(&state)
}

#[cfg_attr(mobile, tauri::mobile_entry_point)]
pub fn run() {
    tauri::Builder::default()
        .setup(|app| {
            let mgr = SerialManager::start(app.handle().clone());
            app.manage(mgr);

            let show_i = MenuItem::with_id(app, "show", "打开桌搭面板", true, None::<&str>)?;
            let sync_i = MenuItem::with_id(app, "sync", "立即同步刷新", true, None::<&str>)?;
            let full_i = MenuItem::with_id(app, "full_refresh", "全刷清残影", true, None::<&str>)?;
            let sleep_i = MenuItem::with_id(app, "sleep", "立即进入离电休眠", true, None::<&str>)?;
            let quit_i = MenuItem::with_id(app, "quit", "退出", true, None::<&str>)?;
            let menu = Menu::with_items(app, &[&show_i, &sync_i, &full_i, &sleep_i, &quit_i])?;

            let mut tray_builder = TrayIconBuilder::new()
                .menu(&menu)
                .tooltip("reTerminal Desk v2")
                .on_menu_event(|app, event| match event.id.as_ref() {
                    "show" => {
                        if let Some(w) = app.get_webview_window("main") {
                            let _ = w.show();
                            let _ = w.set_focus();
                        }
                    }
                    "sync" => {
                        let _ = app.emit("tray-action", "sync");
                    }
                    "full_refresh" => {
                        let _ = app.emit("tray-action", "full_refresh");
                    }
                    "sleep" => {
                        if let Some(mgr) = app.try_state::<SerialManager>() {
                            let _ = mgr.send(SerialCommand::EnterSleep(true));
                        }
                    }
                    "quit" => {
                        app.exit(0);
                    }
                    _ => {}
                })
                .on_tray_icon_event(|tray, event| {
                    if let TrayIconEvent::Click {
                        button: MouseButton::Left,
                        button_state: MouseButtonState::Up,
                        ..
                    } = event
                    {
                        let app = tray.app_handle();
                        if let Some(w) = app.get_webview_window("main") {
                            let _ = w.show();
                            let _ = w.set_focus();
                        }
                    }
                });

            if let Some(icon) = app.default_window_icon() {
                tray_builder = tray_builder.icon(icon.clone());
            }
            let _ = tray_builder.build(app)?;
            Ok(())
        })
        .on_window_event(|window, event| {
            if let tauri::WindowEvent::CloseRequested { api, .. } = event {
                // Keep USB clock/sensor daemon running in macOS Menu Bar / Windows Tray
                let _ = window.hide();
                api.prevent_close();
            }
        })
        .invoke_handler(tauri::generate_handler![
            list_serial_ports,
            connect_serial,
            get_device_status,
            push_frame,
            push_region,
            cache_sleep_wallpaper,
            enter_sleep,
            request_telemetry,
            fetch_agy_usage,
            fetch_weather,
            load_app_state,
            save_app_state,
        ])
        .run(tauri::generate_context!())
        .expect("error while running reTerminal Desk v2");
}
