#pragma once

#include "data_logger.h"
#include "time_service.h"

#include <Arduino.h>
#include <WebServer.h>

class WebServerManager {
public:
    WebServerManager(
        TimeService& timeService,
        DataLogger& dataLogger
    );

    void begin();
    void handleClient();

private:
    struct WifiCredential {
        String ssid;
        String password;
    };

    WebServer server;
    TimeService& timeService;
    DataLogger& dataLogger;
    bool isSetupMode = false;
    bool restartIsPending = false;
    unsigned long restartRequestMilliseconds = 0;

    bool connectToWifi();
    bool connectToWifiCredential(const WifiCredential& credential, size_t index, size_t count);
    bool loadWifiCredentials(WifiCredential credentials[], size_t& credentialCount);
    bool saveWifiCredentials(WifiCredential credentials[], size_t credentialCount);
    bool addWifiCredential(const String& ssid, const String& password);
    void startSetupMode();
    void configureRoutes();
    void handleTimezoneSelection();
    void handleHomePage();
    void handleWifiSetupPage();
    void handleWifiSave();
    void handleLatestReadingApi();
    void handleReadingLogApi();
    void handleReadingLogRangesApi();
    void handleTimeOfDayTemperatureApi();
    void appendTimezoneSelect(String& html);
    String buildLatestReadingJson();
    String buildWifiSetupPage(const String& statusMessage);
    String encodeCredentialField(const String& value);
    String decodeCredentialField(const String& value);
    String escapeHtml(const String& value);
};
