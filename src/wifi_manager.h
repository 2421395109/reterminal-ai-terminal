#pragma once
#include <WiFi.h>
#include <Preferences.h>

class WiFiManager {
public:
    bool begin();
    bool isConnected();
    String getIP();

private:
    Preferences prefs;
    bool connectSaved();
    void startSmartConfig();
};