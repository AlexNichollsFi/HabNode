#include "web_server.h"
#include "config.h"

#include <Arduino.h>
#include <WiFi.h>
#include <ESPmDNS.h>
#include <SD.h>
#include <time.h>

const int WIFI_CONNECT_ATTEMPT_COUNT = 20;
const int WIFI_CONNECT_RETRY_DELAY_MILLISECONDS = 500;
const unsigned long RESTART_AFTER_WIFI_SAVE_MILLISECONDS = 1500;

WebServerManager::WebServerManager(
    TimeService& timeService,
    DataLogger& dataLogger
)
    : server(80),
      timeService(timeService),
      dataLogger(dataLogger)
{
}

void WebServerManager::begin()
{
    configureRoutes();

    if (connectToWifi()) {
        if (MDNS.begin("habnode")) {
            Serial.println("mDNS started");
            Serial.println("Open this address: http://habnode.local");
        } else {
            Serial.println("mDNS failed to start");
        }
    } else {
        startSetupMode();
    }

    server.begin();

    Serial.println("Web server started");
}

void WebServerManager::handleClient()
{
    server.handleClient();

    if (restartIsPending &&
        millis() - restartRequestMilliseconds >= RESTART_AFTER_WIFI_SAVE_MILLISECONDS) {
        Serial.println("Restarting after Wi-Fi setup update");
        ESP.restart();
    }
}

bool WebServerManager::connectToWifi()
{
    WifiCredential credentials[MAX_WIFI_CREDENTIAL_COUNT];
    size_t credentialCount = 0;

    if (!loadWifiCredentials(credentials, credentialCount)) {
        Serial.println("Wi-Fi credentials could not be loaded from microSD");
        return false;
    }

    if (credentialCount == 0) {
        Serial.println("No saved Wi-Fi credentials found");
        return false;
    }

    WiFi.mode(WIFI_STA);

    for (size_t index = 0; index < credentialCount; index++) {
        if (connectToWifiCredential(credentials[index], index, credentialCount)) {
            isSetupMode = false;
            return true;
        }
    }

    Serial.println("All saved Wi-Fi networks failed");
    return false;
}

bool WebServerManager::connectToWifiCredential(
    const WifiCredential& credential,
    size_t index,
    size_t count
)
{
    WiFi.disconnect();
    delay(100);

    Serial.print("Connecting to saved Wi-Fi network ");
    Serial.print(index + 1);
    Serial.print(" of ");
    Serial.print(count);
    Serial.print(": ");
    Serial.println(credential.ssid);

    WiFi.begin(credential.ssid.c_str(), credential.password.c_str());

    int attemptCount = 0;

    while (WiFi.status() != WL_CONNECTED && attemptCount < WIFI_CONNECT_ATTEMPT_COUNT) {
        delay(WIFI_CONNECT_RETRY_DELAY_MILLISECONDS);
        Serial.print(".");
        attemptCount++;
    }

    Serial.println();

    if (WiFi.status() == WL_CONNECTED) {
        Serial.println("Wi-Fi connected");
        Serial.print("IP address: http://");
        Serial.println(WiFi.localIP());
        Serial.print("Signal strength RSSI: ");
        Serial.println(WiFi.RSSI());
        return true;
    }

    Serial.println("Wi-Fi connection failed");
    Serial.print("Wi-Fi status code: ");
    Serial.println(WiFi.status());
    return false;
}

bool WebServerManager::loadWifiCredentials(
    WifiCredential credentials[],
    size_t& credentialCount
)
{
    credentialCount = 0;

    File file = SD.open(WIFI_CONFIG_FILE_PATH, FILE_READ);

    if (!file) {
        return true;
    }

    while (file.available() && credentialCount < MAX_WIFI_CREDENTIAL_COUNT) {
        String line = file.readStringUntil('\n');
        line.trim();

        if (line.length() == 0 || line.startsWith("#")) {
            continue;
        }

        int separatorIndex = line.indexOf(',');

        if (separatorIndex <= 0) {
            continue;
        }

        String ssid = decodeCredentialField(line.substring(0, separatorIndex));
        String password = decodeCredentialField(line.substring(separatorIndex + 1));
        ssid.trim();

        if (ssid.length() == 0) {
            continue;
        }

        credentials[credentialCount].ssid = ssid;
        credentials[credentialCount].password = password;
        credentialCount++;
    }

    file.close();
    return true;
}

bool WebServerManager::saveWifiCredentials(
    WifiCredential credentials[],
    size_t credentialCount
)
{
    SD.remove(WIFI_CONFIG_FILE_PATH);

    File file = SD.open(WIFI_CONFIG_FILE_PATH, FILE_WRITE);

    if (!file) {
        return false;
    }

    for (size_t index = 0;
         index < credentialCount && index < MAX_WIFI_CREDENTIAL_COUNT;
         index++) {
        file.print(encodeCredentialField(credentials[index].ssid));
        file.print(",");
        file.println(encodeCredentialField(credentials[index].password));
    }

    file.close();
    return true;
}

bool WebServerManager::addWifiCredential(const String& ssid, const String& password)
{
    String trimmedSsid = ssid;
    trimmedSsid.trim();

    if (trimmedSsid.length() == 0) {
        return false;
    }

    WifiCredential savedCredentials[MAX_WIFI_CREDENTIAL_COUNT];
    WifiCredential updatedCredentials[MAX_WIFI_CREDENTIAL_COUNT];
    size_t savedCredentialCount = 0;
    size_t updatedCredentialCount = 0;

    loadWifiCredentials(savedCredentials, savedCredentialCount);

    updatedCredentials[updatedCredentialCount].ssid = trimmedSsid;
    updatedCredentials[updatedCredentialCount].password = password;
    updatedCredentialCount++;

    for (size_t index = 0;
         index < savedCredentialCount && updatedCredentialCount < MAX_WIFI_CREDENTIAL_COUNT;
         index++) {
        if (savedCredentials[index].ssid == trimmedSsid) {
            continue;
        }

        updatedCredentials[updatedCredentialCount] = savedCredentials[index];
        updatedCredentialCount++;
    }

    return saveWifiCredentials(updatedCredentials, updatedCredentialCount);
}

void WebServerManager::startSetupMode()
{
    WiFi.disconnect();
    delay(100);
    WiFi.mode(WIFI_AP);

    isSetupMode = true;

    if (!WiFi.softAP(WIFI_SETUP_AP_NAME, WIFI_SETUP_AP_PASSWORD)) {
        Serial.println("Failed to start Wi-Fi setup access point");
        return;
    }

    Serial.print("Wi-Fi setup mode started. Connect to network: ");
    Serial.println(WIFI_SETUP_AP_NAME);
    Serial.print("Setup Wi-Fi password: ");
    Serial.println(WIFI_SETUP_AP_PASSWORD);
    Serial.print("Open setup page: http://");
    Serial.println(WiFi.softAPIP());

    if (MDNS.begin("habnode")) {
        Serial.println("mDNS started for setup mode");
        Serial.println("Open setup page: http://habnode.local");
    } else {
        Serial.println("mDNS failed to start for setup mode");
    }
}

void WebServerManager::configureRoutes()
{
    server.on("/", [this]() {
        if (isSetupMode) {
            handleWifiSetupPage();
            return;
        }

        handleHomePage();
    });

    server.on("/setup", [this]() {
        handleWifiSetupPage();
    });

    server.on("/save-wifi", HTTP_POST, [this]() {
        handleWifiSave();
    });

    server.on("/api/latest-reading", [this]() {
        handleLatestReadingApi();
    });

    server.on("/api/reading-log", [this]() {
        handleReadingLogApi();
    });

    server.on("/api/reading-log-ranges", [this]() {
        handleReadingLogRangesApi();
    });

    server.on("/api/time-of-day-temperature", [this]() {
        handleTimeOfDayTemperatureApi();
    });
}

void WebServerManager::handleWifiSetupPage()
{
    server.send(200, "text/html", buildWifiSetupPage(""));
}

void WebServerManager::handleWifiSave()
{
    String ssid = server.arg("ssid");
    String password = server.arg("password");
    ssid.trim();

    if (ssid.length() == 0) {
        server.send(
            400,
            "text/html",
            buildWifiSetupPage("Network name is required.")
        );
        return;
    }

    if (!addWifiCredential(ssid, password)) {
        server.send(
            500,
            "text/html",
            buildWifiSetupPage("Could not save Wi-Fi details to the microSD card.")
        );
        return;
    }

    restartIsPending = true;
    restartRequestMilliseconds = millis();

    server.send(
        200,
        "text/html",
        buildWifiSetupPage("Saved. HabNode will restart and try the saved Wi-Fi networks.")
    );
}

void WebServerManager::handleHomePage()
{
    handleTimezoneSelection();

    bool hasLatestReading = dataLogger.hasLatestLoggedReading();
    EnvironmentReading reading = dataLogger.getLatestLoggedReading();
    bool shouldShowReading = hasLatestReading && reading.isValid;
    String readingStatus = hasLatestReading ? "Sensor unavailable" : "HabNode rebooting, please wait.";
    String defaultTimeOfDay = "12:00";
    time_t currentUnixTime = timeService.getCurrentUnixTime();

    if (currentUnixTime != 0) {
        struct tm timeInfo;

        if (localtime_r(&currentUnixTime, &timeInfo) != nullptr) {
            char timeInputValue[6];
            strftime(timeInputValue, sizeof(timeInputValue), "%H:%M", &timeInfo);
            defaultTimeOfDay = String(timeInputValue);
        }
    }

    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(200, "text/html", "");

    server.sendContent(R"rawliteral(
        <!DOCTYPE html>
        <html>
            <head>
                <title>HabNode</title>
                <meta name="viewport" content="width=device-width, initial-scale=1">
                <style>
                    body {
                        font-family: Arial, sans-serif;
                        margin: 2rem;
                        background: #111;
                        color: #eee;
                    }

                    .page {
                        width: 100%;
                        max-width: 420px;
                    }

                    .timezone-form {
                        margin: 0;
                        text-align: center;
                    }

                    .timezone-form label {
                        display: block;
                        margin-bottom: 0.25rem;
                        color: #aaa;
                        font-size: 0.85rem;
                    }

                    .timezone-select {
                        background: #1c1c1c;
                        color: #eee;
                        border: 1px solid #444;
                        border-radius: 6px;
                        padding: 0.35rem 0.45rem;
                    }

                    .intro-card {
                        box-sizing: border-box;
                        width: 100%;
                        max-width: 420px;
                        padding: 1.5rem;
                    }

                    .page-heading {
                        text-align: center;
                        margin-bottom: 1.5rem;
                    }

                    .page-heading h1 {
                        margin: 0 0 0.35rem;
                    }

                    .page-heading p {
                        margin: 0;
                    }

                    .card {
                        box-sizing: border-box;
                        width: 100%;
                        max-width: 420px;
                        padding: 1.5rem;
                        border: 1px solid #444;
                        border-radius: 12px;
                        background: #1c1c1c;
                    }

                    .summary-card + .summary-card {
                        margin-top: 1rem;
                    }

                    .reading {
                        font-size: 1.6rem;
                        font-weight: bold;
                        margin: 0;
                    }

                    .label {
                        color: #aaa;
                    }

                    .measurement {
                        margin-bottom: 1.25rem;
                    }

                    .measurement-label {
                        margin: 0 0 0.25rem;
                    }

                    .last-reading {
                        text-align: center;
                        font-size: 0.85rem;
                        color: #aaa;
                        margin-top: 1.5rem;
                    }

	                    .graph-card {
	                        box-sizing: border-box;
	                        width: 100%;
	                        max-width: 420px;
	                        margin-top: 1rem;
	                        padding: 1.25rem;
	                        border: 1px solid #444;
	                        border-radius: 8px;
	                        background: #1c1c1c;
	                    }

                    .graph-header {
                        display: flex;
                        align-items: center;
                        justify-content: space-between;
                        gap: 0.75rem;
                        margin-bottom: 1rem;
                    }

                    .graph-title {
                        margin: 0;
                        font-size: 1rem;
                    }

                    .range-buttons {
                        display: flex;
                        gap: 0.35rem;
                    }

                    .range-button {
                        background: #242424;
                        color: #eee;
                        border: 1px solid #444;
                        border-radius: 6px;
                        padding: 0.35rem 0.5rem;
                        cursor: pointer;
                    }

                    .range-button.active {
                        background: #eee;
                        color: #111;
                        border-color: #eee;
                    }

	                    .graph-canvas {
	                        display: block;
	                        width: 100%;
	                        height: 240px;
	                        background: #141414;
	                        border: 1px solid #333;
	                        border-radius: 6px;
	                    }

	                    .graph-message {
	                        min-height: 1rem;
	                        margin: 0.75rem 0 0;
	                        color: #aaa;
	                        font-size: 0.85rem;
	                        text-align: center;
	                    }

	                    .graph-message.loading::before {
	                        content: "";
	                        display: inline-block;
	                        width: 0.85rem;
	                        height: 0.85rem;
	                        margin-right: 0.45rem;
	                        border: 2px solid #333;
	                        border-top-color: #eee;
	                        border-radius: 50%;
	                        vertical-align: -0.12rem;
	                        animation: graph-message-loader-spin 0.8s linear infinite;
	                    }

	                    @keyframes graph-message-loader-spin {
	                        to {
	                            transform: rotate(360deg);
	                        }
	                    }

	                    .reading-log-diagnostic {
	                        display: none;
	                        margin: 0.75rem 0 0;
	                        color: #aaa;
	                        font-size: 0.78rem;
	                        line-height: 1.35;
	                    }

	                    .reading-log-diagnostic.error {
	                        color: #fca5a5;
	                    }

                    .chart-tooltip {
                        display: none;
                        position: fixed;
                        z-index: 20;
                        pointer-events: none;
                        padding: 0.45rem 0.55rem;
                        border: 1px solid #555;
                        border-radius: 6px;
                        background: #0f0f0f;
                        color: #eee;
                        font-size: 0.8rem;
                        line-height: 1.35;
                        white-space: pre-line;
                        box-shadow: 0 8px 24px rgba(0, 0, 0, 0.35);
                    }

                    .time-of-day-average {
                        margin: 0 0 1rem;
                        font-size: 1.25rem;
                        font-weight: bold;
                    }

	                    .time-of-day-card .graph-title {
	                        margin-bottom: 1rem;
	                    }

                    .time-of-day-controls {
                        display: grid;
                        grid-template-columns: 1fr 1fr;
                        gap: 0.75rem;
                        margin-bottom: 1rem;
                    }

                    .time-of-day-controls label {
                        display: block;
                        color: #aaa;
                        font-size: 0.85rem;
                    }

                    .time-of-day-input {
                        box-sizing: border-box;
                        width: 100%;
                        margin-top: 0.25rem;
                        background: #141414;
                        color: #eee;
                        border: 1px solid #444;
                        border-radius: 6px;
                        padding: 0.4rem 0.45rem;
                    }

                    .time-of-day-input.invalid {
                        border-color: #f87171;
                        box-shadow: 0 0 0 1px #f87171;
                    }

                    .time-of-day-load-button {
                        align-self: end;
                        grid-column: 1 / -1;
                        justify-self: stretch;
                        box-sizing: border-box;
                        width: 100%;
                        background: #eee;
                        color: #111;
                        border: 1px solid #eee;
                        border-radius: 6px;
                        padding: 0.45rem 0.75rem;
                        cursor: pointer;
                        font-weight: bold;
                    }

                    .time-of-day-load-button:disabled {
                        cursor: wait;
                        opacity: 0.65;
                    }

                    @media (max-width: 480px) {
                        body {
                            margin: 1rem;
                        }

                        .graph-header {
                            align-items: flex-start;
                            flex-direction: column;
                        }

                    }

                    @media (min-width: 800px) {
                        .page {
                            max-width: none;
                        }

                        .intro-card {
                            margin-left: auto;
                            margin-right: auto;
                        }

                        .summary-row {
                            display: flex;
                            align-items: stretch;
                            gap: 1rem;
                        }

                        .summary-card {
                            flex: 0 0 420px;
                        }

                        .current-reading-card {
                            text-align: center;
                        }

                        .time-of-day-card {
                            flex: 1 1 auto;
                            max-width: none;
                        }

                        .summary-card + .summary-card {
                            margin-top: 0;
                        }

                        .graph-card {
                            max-width: none;
                        }

                        .graph-canvas {
                            height: 320px;
                        }

                        .time-of-day-load-button {
                            grid-column: 2;
                            justify-self: stretch;
                        }
                    }
                </style>
    )rawliteral");

    server.sendContent(R"rawliteral(
                <script>
	                    const defaultLogHours = 24;
	                    const logCacheRefreshGraceMilliseconds = 60000;
	                    const logCacheRefreshPollMilliseconds = 15000;
	                    const logRangeCache = {};
	                    const logGraphState = {
	                        temperature: { hours: defaultLogHours },
	                        humidity: { hours: defaultLogHours },
	                        pressure: { hours: defaultLogHours }
	                    };
	                    let latestTimeOfDayTemperature = null;
	                    let logRangesPromise = null;
	                    let timeOfDayTemperatureIsLoading = false;
	                    const logGraphs = [
                        {
                            key: 'temperature',
                            canvasId: 'temperature-log-chart',
                            messageId: 'temperature-log-message',
                            unavailableMessage: 'Temperature log unavailable',
                            emptyMessage: 'Not enough temperature log data yet',
                            lineColor: '#7dd3fc',
                            pointColor: '#e0f2fe',
                            axisDecimals: 1,
                            valueLabel: 'Temperature',
                            unit: '\u00B0C'
                        },
                        {
                            key: 'humidity',
                            canvasId: 'humidity-log-chart',
                            messageId: 'humidity-log-message',
                            unavailableMessage: 'Humidity log unavailable',
                            emptyMessage: 'Not enough humidity log data yet',
                            lineColor: '#86efac',
                            pointColor: '#dcfce7',
                            axisDecimals: 1,
                            valueLabel: 'Humidity',
                            unit: '%'
                        },
                        {
                            key: 'pressure',
                            canvasId: 'pressure-log-chart',
                            messageId: 'pressure-log-message',
                            unavailableMessage: 'Pressure log unavailable',
                            emptyMessage: 'Not enough pressure log data yet',
                            lineColor: '#fbbf24',
                            pointColor: '#fef3c7',
                            axisDecimals: 0,
                            valueLabel: 'Pressure',
                            unit: 'hPa'
                        }
                    ];

                    function describeError(error) {
                        if (!error) {
                            return 'unknown error';
                        }

                        return error.message || String(error);
                    }

                    function setReadingLogStatus(message, isError) {
                        const diagnosticElement = document.getElementById('reading-log-diagnostic');

                        if (diagnosticElement) {
                            diagnosticElement.textContent = isError
                                ? 'Reading log: ' + message
                                : '';
                            diagnosticElement.style.display = isError ? 'block' : 'none';
                            diagnosticElement.classList.toggle('error', !!isError);
                        }

                        console.log('Reading log:', message);
                    }

                    async function updateLatestReading() {
                        try {
                            const response = await fetch('/api/latest-reading');
                            const data = await response.json();

                            const statusElement = document.getElementById('reading-status');
                            const readingsElement = document.getElementById('readings');
                            const temperatureElement = document.getElementById('temperature-reading');
                            const humidityElement = document.getElementById('humidity-reading');
                            const pressureElement = document.getElementById('pressure-reading');
                            const lastReadingElement = document.getElementById('last-reading');

                            if (!data.valid) {
                                statusElement.textContent = data.status || 'Sensor unavailable';
                                statusElement.style.display = 'block';
                                readingsElement.style.display = 'none';
                                lastReadingElement.textContent = 'Last reading: ' + (data.timestamp || 'unavailable');
                                return;
                            }

                            statusElement.style.display = 'none';
                            readingsElement.style.display = 'block';
                            temperatureElement.innerHTML = data.temperature + ' &deg;C';
                            humidityElement.textContent = data.humidity + ' %';
                            pressureElement.textContent = data.pressure + ' hPa';
                            lastReadingElement.textContent = 'Last reading: ' + data.timestamp;
                        } catch (error) {
                            console.log('Latest reading update failed', error);
                        }
                    }

                    function getGraphDisplayTimezone() {
                        const logArea = document.getElementById('reading-log-area');
                        const selectedTimezone = logArea ? logArea.dataset.displayTimezone : 'finland';
                        const browserTimezones = {
                            finland: 'Europe/Helsinki',
                            uk: 'Europe/London',
                            france: 'Europe/Paris'
                        };

                        return browserTimezones[selectedTimezone] || browserTimezones.finland;
                    }

                    function formatGraphTime(milliseconds, rangeHours) {
                        const date = new Date(milliseconds);
                        const options = {
                            timeZone: getGraphDisplayTimezone(),
                            hour12: false
                        };

                        if (rangeHours <= 48) {
                            options.hour = '2-digit';
                            options.minute = '2-digit';
                            return new Intl.DateTimeFormat([], options).format(date);
                        }

                        options.day = '2-digit';
                        options.month = '2-digit';
                        return new Intl.DateTimeFormat([], options).format(date);
                    }

                    function formatTrendDate(milliseconds) {
                        const date = new Date(milliseconds);
                        const options = {
                            timeZone: getGraphDisplayTimezone(),
                            day: '2-digit',
                            month: '2-digit'
                        };

                        return new Intl.DateTimeFormat([], options).format(date);
                    }

                    function prepareCanvas(canvas) {
                        const bounds = canvas.getBoundingClientRect();
                        const pixelRatio = window.devicePixelRatio || 1;
                        const width = Math.max(1, Math.floor(bounds.width));
                        const height = Math.max(1, Math.floor(bounds.height));

                        canvas.width = width * pixelRatio;
                        canvas.height = height * pixelRatio;

                        const context = canvas.getContext('2d');
                        context.setTransform(pixelRatio, 0, 0, pixelRatio, 0, 0);

                        return { context: context, width: width, height: height };
                    }

                    function formatTooltipTime(milliseconds) {
                        const date = new Date(milliseconds);
                        const parts = {};

                        new Intl.DateTimeFormat([], {
                            timeZone: getGraphDisplayTimezone(),
                            hour12: false,
                            hour: '2-digit',
                            minute: '2-digit',
                            second: '2-digit',
                            day: '2-digit',
                            month: '2-digit',
                            year: 'numeric'
                        }).formatToParts(date).forEach(function(part) {
                            parts[part.type] = part.value;
                        });

                        return parts.hour + ':' + parts.minute + ':' + parts.second +
                            ' ' + parts.day + '/' + parts.month + '/' + parts.year;
                    }

                    function hideChartTooltip() {
                        const tooltip = document.getElementById('chart-tooltip');

                        if (tooltip) {
                            tooltip.style.display = 'none';
                        }
                    }

                    function moveChartTooltip(event, text) {
                        const tooltip = document.getElementById('chart-tooltip');

                        if (!tooltip) {
                            return;
                        }

                        tooltip.textContent = text;
                        tooltip.style.display = 'block';

                        const margin = 8;
                        const offset = 12;
                        const left = Math.min(
                            event.clientX + offset,
                            window.innerWidth - tooltip.offsetWidth - margin
                        );
                        const top = Math.min(
                            event.clientY + offset,
                            window.innerHeight - tooltip.offsetHeight - margin
                        );

                        tooltip.style.left = Math.max(margin, left) + 'px';
                        tooltip.style.top = Math.max(margin, top) + 'px';
                    }

                    function handleCanvasTooltipMove(event) {
                        const canvas = event.currentTarget;
                        const tooltipPoints = canvas.tooltipPoints || [];

                        if (tooltipPoints.length === 0) {
                            canvas.style.cursor = 'default';
                            hideChartTooltip();
                            return;
                        }

                        const bounds = canvas.getBoundingClientRect();
                        const x = event.clientX - bounds.left;
                        const y = event.clientY - bounds.top;
                        let nearestPoint = null;
                        let nearestDistanceSquared = 0;
                        const hoverRadius = 10;
                        const hoverRadiusSquared = hoverRadius * hoverRadius;

                        tooltipPoints.forEach(function(point) {
                            const deltaX = point.x - x;
                            const deltaY = point.y - y;
                            const distanceSquared = deltaX * deltaX + deltaY * deltaY;

                            if (distanceSquared > hoverRadiusSquared) {
                                return;
                            }

                            if (!nearestPoint || distanceSquared < nearestDistanceSquared) {
                                nearestPoint = point;
                                nearestDistanceSquared = distanceSquared;
                            }
                        });

                        if (!nearestPoint) {
                            canvas.style.cursor = 'default';
                            hideChartTooltip();
                            return;
                        }

                        canvas.style.cursor = 'pointer';
                        moveChartTooltip(
                            event,
                            'Time: ' + formatTooltipTime(nearestPoint.time) + '\n' +
                                nearestPoint.label + ': ' +
                                nearestPoint.value.toFixed(nearestPoint.decimals) + ' ' +
                                nearestPoint.unit
                        );
                    }

	                    function setupCanvasTooltip(canvas) {
	                        if (canvas.tooltipIsReady) {
	                            return;
	                        }

                        canvas.addEventListener('mousemove', handleCanvasTooltipMove);
                        canvas.addEventListener('mouseleave', function() {
                            canvas.style.cursor = 'default';
                            hideChartTooltip();
                        });
	                        canvas.tooltipIsReady = true;
	                    }

	                    function setGraphMessageLoading(messageElement, isLoading) {
	                        if (!messageElement) {
	                            return;
	                        }

	                        messageElement.classList.toggle('loading', isLoading);
	                    }

	                    function drawLogGraph(data, graphConfig) {
	                        const canvas = document.getElementById(graphConfig.canvasId);
	                        const messageElement = document.getElementById(graphConfig.messageId);

                        if (!canvas || !messageElement) {
                            return;
                        }

                        const preparedCanvas = prepareCanvas(canvas);
                        const context = preparedCanvas.context;
                        const width = preparedCanvas.width;
                        const height = preparedCanvas.height;

                        setupCanvasTooltip(canvas);
	                        canvas.tooltipPoints = [];
	                        context.fillStyle = '#141414';
	                        context.fillRect(0, 0, width, height);
	                        setGraphMessageLoading(messageElement, !!(data && data.loading));

	                        if (!data || !data.valid) {
	                            messageElement.textContent =
	                                data && data.status ? data.status : graphConfig.unavailableMessage;
                            return;
                        }

                        const points = (data.points || []).map(function(point) {
                            return {
                                time: Date.parse(point.timestampUtc),
                                value: Number(point[graphConfig.key])
                            };
                        }).filter(function(point) {
                            return Number.isFinite(point.time) && Number.isFinite(point.value);
                        });

	                        if (points.length < 2) {
	                            setGraphMessageLoading(messageElement, false);
	                            messageElement.textContent = graphConfig.emptyMessage;
	                            return;
	                        }

	                        setGraphMessageLoading(messageElement, false);
	                        messageElement.textContent = '';

                        const rangeHours = Number(data.rangeHours || defaultLogHours);
                        const endTime = Date.parse(data.nowUtc);
                        const endMilliseconds = Number.isFinite(endTime) ? endTime : Date.now();
                        const startMilliseconds = endMilliseconds - rangeHours * 60 * 60 * 1000;

                        let minimumValue = points[0].value;
                        let maximumValue = points[0].value;

                        points.forEach(function(point) {
                            minimumValue = Math.min(minimumValue, point.value);
                            maximumValue = Math.max(maximumValue, point.value);
                        });

                        const valueRange = Math.max(1, maximumValue - minimumValue);
                        minimumValue -= valueRange * 0.15;
                        maximumValue += valueRange * 0.15;

                        const plotLeft = 46;
                        const plotRight = 12;
                        const plotTop = 14;
                        const plotBottom = 32;
                        const plotWidth = width - plotLeft - plotRight;
                        const plotHeight = height - plotTop - plotBottom;

                        function xForTime(milliseconds) {
                            return plotLeft +
                                ((milliseconds - startMilliseconds) /
                                    (endMilliseconds - startMilliseconds)) * plotWidth;
                        }

                        function yForValue(value) {
                            return plotTop +
                                (1 - (value - minimumValue) /
                                    (maximumValue - minimumValue)) * plotHeight;
                        }

                        context.font = '11px Arial';
                        context.textBaseline = 'middle';
                        context.lineWidth = 1;

                        for (let index = 0; index <= 4; index++) {
                            const ratio = index / 4;
                            const y = plotTop + ratio * plotHeight;
                            const valueLabel =
                                maximumValue - ratio * (maximumValue - minimumValue);

                            context.strokeStyle = '#333';
                            context.beginPath();
                            context.moveTo(plotLeft, y);
                            context.lineTo(width - plotRight, y);
                            context.stroke();

                            context.fillStyle = '#aaa';
                            context.textAlign = 'right';
                            context.fillText(
                                valueLabel.toFixed(graphConfig.axisDecimals),
                                plotLeft - 7,
                                y
                            );
                        }

                        context.strokeStyle = '#555';
                        context.beginPath();
                        context.moveTo(plotLeft, plotTop);
                        context.lineTo(plotLeft, height - plotBottom);
                        context.lineTo(width - plotRight, height - plotBottom);
                        context.stroke();

                        context.fillStyle = '#aaa';
                        context.textBaseline = 'top';
                        context.textAlign = 'left';
                        context.fillText(
                            formatGraphTime(startMilliseconds, rangeHours),
                            plotLeft,
                            height - 22
                        );
                        context.textAlign = 'center';
                        context.fillText(
                            formatGraphTime(
                                startMilliseconds + (endMilliseconds - startMilliseconds) / 2,
                                rangeHours
                            ),
                            plotLeft + plotWidth / 2,
                            height - 22
                        );
                        context.textAlign = 'right';
                        context.fillText(
                            formatGraphTime(endMilliseconds, rangeHours),
                            width - plotRight,
                            height - 22
                        );

                        context.strokeStyle = graphConfig.lineColor;
                        context.lineWidth = 2;
                        context.beginPath();

                        points.forEach(function(point, index) {
                            const x = xForTime(point.time);
                            const y = yForValue(point.value);

                            if (index === 0) {
                                context.moveTo(x, y);
                            } else {
                                context.lineTo(x, y);
                            }
                        });

                        context.stroke();

                        canvas.tooltipPoints = points.map(function(point) {
                            return {
                                x: xForTime(point.time),
                                y: yForValue(point.value),
                                time: point.time,
                                value: point.value,
                                label: graphConfig.valueLabel,
                                unit: graphConfig.unit,
                                decimals: graphConfig.axisDecimals
                            };
                        });

                        if (points.length <= 60) {
                            context.fillStyle = graphConfig.pointColor;

                            points.forEach(function(point) {
                                context.beginPath();
                                context.arc(
                                    xForTime(point.time),
                                    yForValue(point.value),
                                    2.4,
                                    0,
                                    Math.PI * 2
                                );
                                context.fill();
                            });
                        }
                    }

	                    function drawTimeOfDayTemperature(data) {
	                        const canvas = document.getElementById('time-of-day-temperature-chart');
	                        const messageElement = document.getElementById('time-of-day-temperature-message');
	                        const averageElement = document.getElementById('time-of-day-temperature-average');

                        if (!canvas || !messageElement || !averageElement) {
                            return;
                        }

                        const preparedCanvas = prepareCanvas(canvas);
                        const context = preparedCanvas.context;
                        const width = preparedCanvas.width;
                        const height = preparedCanvas.height;

                        setupCanvasTooltip(canvas);
	                        canvas.tooltipPoints = [];
	                        context.fillStyle = '#141414';
	                        context.fillRect(0, 0, width, height);
	                        setGraphMessageLoading(messageElement, !!(data && data.loading));

	                        if (!data || !data.valid) {
	                            averageElement.textContent = '';
	                            averageElement.style.display = 'none';
                            messageElement.textContent =
                                data && data.status ? data.status : 'Time-of-day temperature unavailable';
                            return;
                        }

                        const points = (data.points || []).map(function(point) {
                            return {
                                time: Date.parse(point.timestampUtc),
                                value: Number(point.temperature)
                            };
                        }).filter(function(point) {
                            return Number.isFinite(point.time) && Number.isFinite(point.value);
                        });

	                        if (points.length < 2) {
	                            setGraphMessageLoading(messageElement, false);
	                            averageElement.textContent = '';
	                            averageElement.style.display = 'none';
	                            messageElement.textContent = 'Not enough time-of-day readings yet';
                            return;
                        }

	                        setGraphMessageLoading(messageElement, false);
	                        const average = data.average === null ? NaN : Number(data.average);

                        if (Number.isFinite(average)) {
                            averageElement.textContent = 'Average: ' + average.toFixed(1) + ' \u00B0C';
                            averageElement.style.display = 'block';
                        } else {
                            averageElement.textContent = '';
                            averageElement.style.display = 'none';
                        }

                        messageElement.textContent = '';

                        const startMilliseconds = points[0].time;
                        const endMilliseconds = points[points.length - 1].time;
                        let minimumValue = points[0].value;
                        let maximumValue = points[0].value;

                        points.forEach(function(point) {
                            minimumValue = Math.min(minimumValue, point.value);
                            maximumValue = Math.max(maximumValue, point.value);
                        });

                        const valueRange = Math.max(1, maximumValue - minimumValue);
                        minimumValue -= valueRange * 0.15;
                        maximumValue += valueRange * 0.15;

                        const plotLeft = 46;
                        const plotRight = 12;
                        const plotTop = 14;
                        const plotBottom = 32;
                        const plotWidth = width - plotLeft - plotRight;
                        const plotHeight = height - plotTop - plotBottom;

                        function xForTime(milliseconds) {
                            if (endMilliseconds === startMilliseconds) {
                                return plotLeft + plotWidth / 2;
                            }

                            return plotLeft +
                                ((milliseconds - startMilliseconds) /
                                    (endMilliseconds - startMilliseconds)) * plotWidth;
                        }

                        function yForValue(value) {
                            return plotTop +
                                (1 - (value - minimumValue) /
                                    (maximumValue - minimumValue)) * plotHeight;
                        }

                        context.font = '11px Arial';
                        context.textBaseline = 'middle';
                        context.lineWidth = 1;

                        for (let index = 0; index <= 4; index++) {
                            const ratio = index / 4;
                            const y = plotTop + ratio * plotHeight;
                            const valueLabel =
                                maximumValue - ratio * (maximumValue - minimumValue);

                            context.strokeStyle = '#333';
                            context.beginPath();
                            context.moveTo(plotLeft, y);
                            context.lineTo(width - plotRight, y);
                            context.stroke();

                            context.fillStyle = '#aaa';
                            context.textAlign = 'right';
                            context.fillText(valueLabel.toFixed(1), plotLeft - 7, y);
                        }

                        context.strokeStyle = '#555';
                        context.beginPath();
                        context.moveTo(plotLeft, plotTop);
                        context.lineTo(plotLeft, height - plotBottom);
                        context.lineTo(width - plotRight, height - plotBottom);
                        context.stroke();

                        context.fillStyle = '#aaa';
                        context.textBaseline = 'top';
                        context.textAlign = 'left';
                        context.fillText(formatTrendDate(startMilliseconds), plotLeft, height - 22);
                        context.textAlign = 'center';
                        context.fillText(
                            formatTrendDate(startMilliseconds + (endMilliseconds - startMilliseconds) / 2),
                            plotLeft + plotWidth / 2,
                            height - 22
                        );
                        context.textAlign = 'right';
                        context.fillText(formatTrendDate(endMilliseconds), width - plotRight, height - 22);

                        context.strokeStyle = '#fb7185';
                        context.lineWidth = 2;
                        context.beginPath();

                        points.forEach(function(point, index) {
                            const x = xForTime(point.time);
                            const y = yForValue(point.value);

                            if (index === 0) {
                                context.moveTo(x, y);
                            } else {
                                context.lineTo(x, y);
                            }
                        });

                        context.stroke();

                        canvas.tooltipPoints = points.map(function(point) {
                            return {
                                x: xForTime(point.time),
                                y: yForValue(point.value),
                                time: point.time,
                                value: point.value,
                                label: 'Temperature',
                                unit: '\u00B0C',
                                decimals: 1
                            };
                        });

                        if (points.length <= 80) {
                            context.fillStyle = '#ffe4e6';

                            points.forEach(function(point) {
                                context.beginPath();
                                context.arc(
                                    xForTime(point.time),
                                    yForValue(point.value),
                                    2.4,
                                    0,
                                    Math.PI * 2
                                );
                                context.fill();
                            });
                        }
                    }

                    function isSupportedLogHours(hours) {
                        return [1, 12, 24, 48, 168].indexOf(Number(hours)) >= 0;
                    }

    )rawliteral");

    server.sendContent(R"rawliteral(
                    function getLogSourceHours(hours) {
                        if (Number(hours) === 12) {
                            return 24;
                        }

                        if (Number(hours) === 48) {
                            return 168;
                        }

                        return Number(hours);
                    }

                    function getLogRefreshIntervalMilliseconds(sourceHours) {
                        if (sourceHours === 1) {
                            return 5 * 60 * 1000;
                        }

                        if (sourceHours >= 48) {
                            return 60 * 60 * 1000;
                        }

                        return 30 * 60 * 1000;
                    }

	                    function getNextLogRefreshAt(sourceHours, nowMilliseconds) {
	                        const intervalMilliseconds =
	                            getLogRefreshIntervalMilliseconds(sourceHours);
                        const nextBoundaryMilliseconds =
                            Math.floor(nowMilliseconds / intervalMilliseconds) *
                                intervalMilliseconds +
                            intervalMilliseconds;

	                        return nextBoundaryMilliseconds +
	                            logCacheRefreshGraceMilliseconds;
	                    }

	                    function getLogGraphConfig(graphKey) {
                        for (let index = 0; index < logGraphs.length; index++) {
                            if (logGraphs[index].key === graphKey) {
                                return logGraphs[index];
                            }
                        }

                        return null;
                    }

	                    function getLogCacheEntry(sourceHours) {
	                        return logRangeCache[String(sourceHours)] || null;
	                    }

	                    function hasFreshLogCache(sourceHours) {
                        const cacheEntry = getLogCacheEntry(sourceHours);

                        return !!(
                            cacheEntry &&
                            cacheEntry.data &&
                            Number(cacheEntry.nextRefreshAt) > Date.now()
                        );
                    }

                    function updateRangeButtons(graphKey, hours) {
                        const rangeButtonGroup = document.querySelector(
                            '[data-log-graph="' + graphKey + '"]'
                        );

                        if (!rangeButtonGroup) {
                            return;
                        }

                        rangeButtonGroup.querySelectorAll('[data-log-hours]').forEach(function(button) {
                            button.classList.toggle(
                                'active',
                                Number(button.dataset.logHours) === hours
                            );
                        });
                    }

                    function updateAllRangeButtons() {
                        logGraphs.forEach(function(graphConfig) {
                            updateRangeButtons(
                                graphConfig.key,
                                logGraphState[graphConfig.key].hours
                            );
                        });
                    }

                    function buildCachedLogView(hours) {
                        const sourceHours = getLogSourceHours(hours);
                        const cacheEntry = getLogCacheEntry(sourceHours);

                        if (!cacheEntry || !cacheEntry.data) {
                            return null;
                        }

                        const data = cacheEntry.data;

                        if (!data.valid) {
                            return {
                                valid: false,
                                status: data.status,
                                rangeHours: hours,
                                nowUtc: data.nowUtc
                            };
                        }

                        const endTime = Date.parse(data.nowUtc);
                        const endMilliseconds = Number.isFinite(endTime)
                            ? endTime
                            : Date.now();
                        const startMilliseconds =
                            endMilliseconds - hours * 60 * 60 * 1000;
                        const visiblePoints = (data.points || []).filter(function(point) {
                            const pointTime = Date.parse(point.timestampUtc);

                            return Number.isFinite(pointTime) &&
                                pointTime >= startMilliseconds &&
                                pointTime <= endMilliseconds;
                        });

                        return Object.assign({}, data, {
                            rangeHours: hours,
                            points: visiblePoints
                        });
                    }

                    function drawLogGraphFromCache(graphKey) {
                        const graphConfig = getLogGraphConfig(graphKey);
                        const graphState = logGraphState[graphKey];

                        if (!graphConfig || !graphState) {
                            return;
                        }

                        const cachedView = buildCachedLogView(graphState.hours);

                        if (cachedView) {
                            drawLogGraph(cachedView, graphConfig);
                            return;
                        }

	                        drawLogGraph(
	                            {
	                                valid: false,
	                                loading: true,
	                                status: 'Loading ' + graphConfig.valueLabel.toLowerCase() + ' log',
	                                rangeHours: graphState.hours
	                            },
                            graphConfig
                        );
                    }

                    function drawLogGraphsForSource(sourceHours) {
                        logGraphs.forEach(function(graphConfig) {
                            const graphState = logGraphState[graphConfig.key];

                            if (getLogSourceHours(graphState.hours) === sourceHours) {
                                drawLogGraphFromCache(graphConfig.key);
                            }
                        });
                    }

                    function parseLogFetchResponse(response, responseText) {
                        if (!response.ok) {
                            throw new Error('HTTP ' + response.status);
                        }

                        try {
                            return JSON.parse(responseText);
                        } catch (jsonError) {
                            throw new Error('Bad JSON response');
                        }
                    }

    )rawliteral");

    server.sendContent(R"rawliteral(
                    function storeLogRangeData(sourceHours, data, nowMilliseconds) {
                        logRangeCache[String(sourceHours)] = {
                            data: data,
                            fetchedAt: nowMilliseconds,
                            nextRefreshAt: getNextLogRefreshAt(sourceHours, nowMilliseconds),
                            promise: null
                        };
                    }

                    function fetchLogJsonUrl(requestUrl, statusPrefix) {

                        function readResponse(response) {
                            return response.text().then(function(responseText) {
                                return parseLogFetchResponse(response, responseText);
                            });
                        }

                        try {
                            return fetch(requestUrl, { cache: 'no-store' })
                                .catch(function(error) {
                                    setReadingLogStatus(statusPrefix + ' retrying plain fetch', true);

                                    return fetch(requestUrl);
                                })
                                .then(readResponse);
                        } catch (error) {
                            setReadingLogStatus(statusPrefix + ' retrying plain fetch', true);

                            return fetch(requestUrl).then(readResponse);
                        }
                    }

                    function fetchReadingLogJson(sourceHours) {
                        return fetchLogJsonUrl(
                            '/api/reading-log?hours=' + encodeURIComponent(sourceHours),
                            sourceHours + 'h'
                        );
                    }

                    function fetchReadingLogRangesJson() {
                        return fetchLogJsonUrl('/api/reading-log-ranges', 'all ranges');
                    }

                    function applyLogRangesData(data) {
                        if (!data || !data.valid) {
                            throw new Error(data && data.status ? data.status : 'Bad log ranges response');
                        }

                        const ranges = data.ranges || {};
                        const nowMilliseconds = Date.now();
                        let loadedPointCount = 0;
                        let loadedRangeCount = 0;

                        [1, 24, 168].forEach(function(sourceHours) {
                            const rangeData = ranges[String(sourceHours)];

                            if (!rangeData) {
                                return;
                            }

                            storeLogRangeData(sourceHours, rangeData, nowMilliseconds);
                            loadedRangeCount++;
                            loadedPointCount += rangeData.points ? rangeData.points.length : 0;
                        });

                        if (loadedRangeCount === 0) {
                            throw new Error('No log ranges in response');
                        }

                        setReadingLogStatus('all ranges loaded ' + loadedPointCount + ' points', false);
                        return data;
                    }

                    function fetchAllLogRanges() {
                        if (logRangesPromise) {
                            setReadingLogStatus('all ranges request already in progress', false);
                            return logRangesPromise;
                        }

                        setReadingLogStatus('all ranges request started', false);

                        logRangesPromise = fetchReadingLogRangesJson()
                            .then(function(data) {
                                applyLogRangesData(data);
                                logRangesPromise = null;
                                return data;
                            })
                            .catch(function(error) {
                                logRangesPromise = null;
                                setReadingLogStatus(
                                    'all ranges failed: ' + describeError(error),
                                    true
                                );
                                throw error;
                            });

                        return logRangesPromise;
                    }

                    function fetchLogRange(sourceHours) {
                        sourceHours = getLogSourceHours(sourceHours);

                        let cacheEntry = getLogCacheEntry(sourceHours);

                        if (logRangesPromise) {
                            setReadingLogStatus(sourceHours + 'h waiting for all ranges', false);

                            return logRangesPromise.then(function() {
                                const updatedCacheEntry = getLogCacheEntry(sourceHours);

                                if (updatedCacheEntry && updatedCacheEntry.data) {
                                    return updatedCacheEntry.data;
                                }

                                throw new Error(sourceHours + 'h range missing from all-ranges response');
                            });
                        }

                        if (cacheEntry && cacheEntry.promise) {
                            setReadingLogStatus(sourceHours + 'h request already in progress', false);
                            return cacheEntry.promise;
                        }

                        if (!cacheEntry) {
                            cacheEntry = {};
                        }

                        setReadingLogStatus(sourceHours + 'h request started', false);

	                        const fetchPromise = fetchReadingLogJson(sourceHours)
	                            .then(function(data) {
	                                const nowMilliseconds = Date.now();

	                                storeLogRangeData(sourceHours, data, nowMilliseconds);

                                setReadingLogStatus(
                                    sourceHours + 'h loaded ' +
                                        ((data && data.points) ? data.points.length : 0) +
                                        ' points',
                                    false
                                );

                                return data;
                            })
                            .catch(function(error) {
                                const failedEntry = getLogCacheEntry(sourceHours) || {};
                                failedEntry.promise = null;
                                failedEntry.nextRefreshAt = Date.now() +
                                    logCacheRefreshGraceMilliseconds;
                                logRangeCache[String(sourceHours)] = failedEntry;
                                setReadingLogStatus(
                                    sourceHours + 'h failed: ' + describeError(error),
                                    true
                                );
                                throw error;
                            });

                        cacheEntry.promise = fetchPromise;
                        logRangeCache[String(sourceHours)] = cacheEntry;
                        return fetchPromise;
                    }

                    function setLogGraphHours(graphKey, hours) {
                        hours = Number(hours);

                        if (!isSupportedLogHours(hours) || !logGraphState[graphKey]) {
                            return;
                        }

                        const sourceHours = getLogSourceHours(hours);
                        const graphConfig = getLogGraphConfig(graphKey);

                        logGraphState[graphKey].hours = hours;
                        updateRangeButtons(graphKey, hours);
                        drawLogGraphFromCache(graphKey);

                        if (sourceHours !== 1 && hasFreshLogCache(sourceHours)) {
                            return;
                        }

                        fetchLogRange(sourceHours)
                            .then(function() {
                                if (getLogSourceHours(logGraphState[graphKey].hours) === sourceHours) {
                                    drawLogGraphFromCache(graphKey);
                                }
                            })
                            .catch(function(error) {
                                const cachedView = buildCachedLogView(logGraphState[graphKey].hours);

                                console.log('Reading log update failed', error);

                                if (cachedView || !graphConfig) {
                                    return;
                                }

                                drawLogGraph(
                                    {
                                        valid: false,
                                        status: 'Reading log unavailable: ' + describeError(error),
                                        rangeHours: hours
                                    },
                                    graphConfig
                                );
                            });
                    }

                    function refreshDueLogCaches() {
                        const nowMilliseconds = Date.now();
                        const dueSourceHours = [];

                        Object.keys(logRangeCache).forEach(function(sourceHoursKey) {
                            const sourceHours = Number(sourceHoursKey);
                            const cacheEntry = logRangeCache[sourceHoursKey];

	                            if (!cacheEntry ||
	                                cacheEntry.promise ||
	                                !cacheEntry.data ||
	                                Number(cacheEntry.nextRefreshAt) > nowMilliseconds) {
	                                return;
	                            }

	                            dueSourceHours.push(sourceHours);
	                        });

	                        if (dueSourceHours.length === 0) {
	                            return;
	                        }

	                        if (dueSourceHours.length > 1 || dueSourceHours.indexOf(168) >= 0) {
	                            fetchAllLogRanges()
	                                .then(function() {
	                                    logGraphs.forEach(function(graphConfig) {
	                                        drawLogGraphFromCache(graphConfig.key);
	                                    });
	                                })
	                                .catch(function(error) {
	                                    console.log('Reading log cache refresh failed', error);
	                                });
	                            return;
	                        }

	                        fetchLogRange(dueSourceHours[0])
	                            .then(function() {
	                                drawLogGraphsForSource(dueSourceHours[0]);
	                            })
	                            .catch(function(error) {
	                                console.log('Reading log cache refresh failed', error);
	                            });
                    }

	                    function loadInitialReadingLogs() {
	                        setReadingLogStatus('initial load started', false);
	                        updateAllRangeButtons();

	                        logGraphs.forEach(function(graphConfig) {
	                            drawLogGraphFromCache(graphConfig.key);
	                        });

	                        fetchAllLogRanges()
	                            .then(function() {
	                                logGraphs.forEach(function(graphConfig) {
	                                    drawLogGraphFromCache(graphConfig.key);
	                                });
	                            })
	                            .catch(function(error) {
	                                console.log('Initial reading log load failed', error);

	                                logGraphs.forEach(function(graphConfig) {
	                                    drawLogGraph(
	                                        {
	                                            valid: false,
	                                            status: 'Reading log unavailable: ' + describeError(error),
	                                            rangeHours: logGraphState[graphConfig.key].hours
	                                        },
	                                        graphConfig
	                                    );
	                                });
	                            });
	                    }

    )rawliteral");

    server.sendContent(R"rawliteral(
	                    function setTimeOfDayInputInvalid(input, isInvalid) {
	                        if (!input) {
	                            return;
	                        }

	                        input.classList.toggle('invalid', !!isInvalid);
	                        input.setAttribute('aria-invalid', isInvalid ? 'true' : 'false');
	                    }

	                    function getTimeOfDayWeeks() {
	                        const weeksInput = document.getElementById('time-of-day-weeks');

	                        if (!weeksInput) {
	                            return null;
	                        }

	                        const rawValue = weeksInput.value.trim();
	                        const weeks = Number(rawValue);
	                        const isValid = /^\d+$/.test(rawValue) &&
	                            Number.isFinite(weeks) &&
	                            weeks >= 1 &&
	                            weeks <= 156;

	                        setTimeOfDayInputInvalid(weeksInput, !isValid);

	                        if (!isValid) {
	                            return null;
	                        }

	                        weeksInput.value = String(weeks);
	                        return weeks;
	                    }

	                    function getTimeOfDayInputValue() {
	                        const timeInput = document.getElementById('time-of-day-input');

	                        if (!timeInput) {
	                            return null;
	                        }

	                        let value = timeInput.value.trim();

	                        if (/^\d{4}$/.test(value)) {
	                            value = value.substring(0, 2) + ':' + value.substring(2, 4);
	                        }

	                        const matchesTimeFormat = /^\d{2}:\d{2}$/.test(value);
	                        const hour = matchesTimeFormat ? Number(value.substring(0, 2)) : NaN;
	                        const minute = matchesTimeFormat ? Number(value.substring(3, 5)) : NaN;
	                        const isValid = matchesTimeFormat &&
	                            hour >= 0 &&
	                            hour <= 23 &&
	                            minute >= 0 &&
	                            minute <= 59;

	                        setTimeOfDayInputInvalid(timeInput, !isValid);

	                        if (!isValid) {
	                            return null;
	                        }

	                        timeInput.value = value;
	                        return value;
	                    }

		                    function resetTimeOfDayTemperature() {
		                        const canvas = document.getElementById('time-of-day-temperature-chart');
		                        const messageElement =
		                            document.getElementById('time-of-day-temperature-message');
		                        const averageElement =
		                            document.getElementById('time-of-day-temperature-average');

		                        latestTimeOfDayTemperature = null;

		                        if (canvas) {
		                            canvas.style.display = 'none';
		                            canvas.tooltipPoints = [];
		                        }

		                        if (messageElement) {
		                            setGraphMessageLoading(messageElement, false);
		                            messageElement.textContent = '';
		                            messageElement.style.display = 'none';
		                        }

		                        if (averageElement) {
		                            averageElement.textContent = '';
		                            averageElement.style.display = 'none';
		                        }

		                        hideChartTooltip();
		                    }

		                    async function loadTimeOfDayTemperature() {
		                        if (timeOfDayTemperatureIsLoading) {
		                            return;
		                        }

		                        const timeOfDay = getTimeOfDayInputValue();
		                        const weekCount = getTimeOfDayWeeks();
		                        const loadButton = document.getElementById('time-of-day-load-button');

		                        if (timeOfDay === null || weekCount === null) {
		                            return;
		                        }

		                        timeOfDayTemperatureIsLoading = true;

		                        if (loadButton) {
		                            loadButton.disabled = true;
		                        }

		                        const canvas = document.getElementById('time-of-day-temperature-chart');
		                        const messageElement =
		                            document.getElementById('time-of-day-temperature-message');

		                        if (canvas) {
		                            canvas.style.display = 'block';
		                        }

		                        if (messageElement) {
		                            messageElement.style.display = 'block';
		                        }

		                        drawTimeOfDayTemperature({
		                            valid: false,
		                            loading: true,
		                            status: 'Loading time-of-day temperature'
		                        });

		                        try {
	                            const response = await fetch(
	                                '/api/time-of-day-temperature?time=' +
	                                    encodeURIComponent(timeOfDay) +
                                    '&weeks=' +
                                    encodeURIComponent(weekCount)
                            );
                            const responseText = await response.text();

                            if (!response.ok) {
                                throw new Error('HTTP ' + response.status);
                            }

                            let data;

                            try {
                                data = JSON.parse(responseText);
                            } catch (jsonError) {
                                throw new Error('Bad JSON response');
                            }

                            latestTimeOfDayTemperature = data;
                            drawTimeOfDayTemperature(data);
                        } catch (error) {
                            console.log('Time-of-day temperature update failed', error);
		                            drawTimeOfDayTemperature({
		                                valid: false,
		                                status: 'Time-of-day temperature unavailable: ' + error.message
		                            });
		                        } finally {
		                            timeOfDayTemperatureIsLoading = false;

		                            if (loadButton) {
		                                loadButton.disabled = false;
		                            }
		                        }
		                    }

                    window.addEventListener('load', function() {
                        document.querySelectorAll('[data-log-hours]').forEach(function(button) {
                            button.addEventListener('click', function() {
                                const rangeButtonGroup = button.closest('[data-log-graph]');

                                if (!rangeButtonGroup) {
                                    return;
                                }

                                try {
                                    setLogGraphHours(
                                        rangeButtonGroup.dataset.logGraph,
                                        Number(button.dataset.logHours)
                                    );
                                } catch (error) {
                                    setReadingLogStatus(
                                        'range button failed: ' + describeError(error),
                                        true
                                    );
                                }
                            });
                        });

	                        const timeInput = document.getElementById('time-of-day-input');
	                        const weeksInput = document.getElementById('time-of-day-weeks');
	                        const loadTimeOfDayButton =
	                            document.getElementById('time-of-day-load-button');

			                        if (timeInput) {
			                            timeInput.addEventListener('input', function() {
			                                setTimeOfDayInputInvalid(timeInput, false);
			                                resetTimeOfDayTemperature();
			                            });

			                            timeInput.addEventListener('change', function() {
			                                setTimeOfDayInputInvalid(timeInput, false);
			                                resetTimeOfDayTemperature();
			                            });
			                        }

			                        if (weeksInput) {
			                            weeksInput.addEventListener('input', function() {
			                                setTimeOfDayInputInvalid(weeksInput, false);
			                                resetTimeOfDayTemperature();
			                            });

			                            weeksInput.addEventListener('change', function() {
			                                setTimeOfDayInputInvalid(weeksInput, false);
			                                resetTimeOfDayTemperature();
			                            });
			                        }

		                        if (loadTimeOfDayButton) {
		                            loadTimeOfDayButton.addEventListener('click', function() {
		                                loadTimeOfDayTemperature();
		                            });
		                        }

		                        resetTimeOfDayTemperature();

		                        try {
		                            loadInitialReadingLogs();
	                        } catch (error) {
	                            setReadingLogStatus(
	                                'initial load failed: ' + describeError(error),
	                                true
	                            );
		                        }
		                        setInterval(updateLatestReading, 30000);
		                        setInterval(refreshDueLogCaches, logCacheRefreshPollMilliseconds);
	                    });

                    window.addEventListener('resize', function() {
                        logGraphs.forEach(function(graphConfig) {
                            drawLogGraphFromCache(graphConfig.key);
                        });

                        if (latestTimeOfDayTemperature) {
                            drawTimeOfDayTemperature(latestTimeOfDayTemperature);
                        }
                    });
                </script>
            </head>
            <body>
                <div id="chart-tooltip" class="chart-tooltip"></div>
                <div class="page">
                    <div class="intro-card">
                        <div class="page-heading">
                            <h1>HabNode</h1>
                            <p>Habitat Environmental Telemetry Node</p>
                        </div>
    )rawliteral");

    String html;
    html.reserve(14000);
    appendTimezoneSelect(html);

    html += R"rawliteral(
                    </div>

                <div class="summary-row">
                <div class="card summary-card current-reading-card">
                    <p id="last-reading" class="last-reading">Last reading: )rawliteral";

    html += shouldShowReading ? dataLogger.getLatestLoggedDisplayTimestamp() : "unavailable";
    html += R"rawliteral(</p>
                    <p id="reading-status" class="reading")rawliteral";

    if (shouldShowReading) {
        html += R"rawliteral( style="display: none;">Sensor unavailable)rawliteral";
    } else {
        html += ">";
        html += readingStatus;
    }

    html += R"rawliteral(</p>
                    <div id="readings")rawliteral";

    if (!shouldShowReading) {
        html += R"rawliteral( style="display: none;")rawliteral";
    }

    html += R"rawliteral(>
                    <div class="measurement">
                        <p class="measurement-label"><span class="label">Temperature:</span></p>
                        <p id="temperature-reading" class="reading">)rawliteral";

    if (shouldShowReading) {
        html += String(reading.temperatureCelsius, 1);
        html += " &deg;C";
    }

    html += R"rawliteral(</p>
                    </div>

                    <div class="measurement">
                        <p class="measurement-label"><span class="label">Humidity:</span></p>
                        <p id="humidity-reading" class="reading">)rawliteral";

    if (shouldShowReading) {
        html += String(reading.humidityPercent, 1);
        html += " %";
    }

    html += R"rawliteral(</p>
                    </div>

                    <div class="measurement">
                        <p class="measurement-label"><span class="label">Pressure:</span></p>
                        <p id="pressure-reading" class="reading">)rawliteral";

    if (shouldShowReading) {
        html += String(reading.pressureHectopascals, 1);
        html += " hPa";
    }

    html += R"rawliteral(</p>
                    </div>
                    </div>

                </div>

                <section class="card summary-card time-of-day-card">
                    <h2 class="graph-title">Temperature by time of day</h2>
                    <p id="time-of-day-temperature-average" class="time-of-day-average" style="display: none;"></p>
                    <div class="time-of-day-controls">
                        <label for="time-of-day-input">
                            Time of day (HH:MM)
                            <input id="time-of-day-input" class="time-of-day-input" type="text" inputmode="numeric" maxlength="5" pattern="[0-2][0-9]:[0-5][0-9]" placeholder="HH:MM" value=")rawliteral";

    html += defaultTimeOfDay;
    html += R"rawliteral(">
                        </label>
	                        <label for="time-of-day-weeks">
	                            Timeframe (Weeks)
		                            <input id="time-of-day-weeks" class="time-of-day-input" type="number" min="1" max="156" step="1" placeholder="1-156" required>
	                        </label>
	                        <button id="time-of-day-load-button" class="time-of-day-load-button" type="button">Load</button>
		                    </div>
		                    <canvas id="time-of-day-temperature-chart" class="graph-canvas" style="display: none;"></canvas>
		                    <p id="time-of-day-temperature-message" class="graph-message" style="display: none;"></p>
                </section>
                </div>

                <div id="reading-log-area" data-display-timezone=")rawliteral";

    html += timeService.getSelectedDisplayTimezoneKey();
    html += R"rawliteral(">
                    <p id="reading-log-diagnostic" class="reading-log-diagnostic"></p>
	                <section class="graph-card">
	                    <div class="graph-header">
	                        <h2 class="graph-title">Temperature log</h2>
	                        <div class="range-buttons" data-log-graph="temperature" aria-label="Temperature log range">
                            <button type="button" class="range-button" data-log-hours="1">1h</button>
                            <button type="button" class="range-button" data-log-hours="12">12h</button>
                            <button type="button" class="range-button active" data-log-hours="24">24h</button>
                            <button type="button" class="range-button" data-log-hours="48">48h</button>
                            <button type="button" class="range-button" data-log-hours="168">1w</button>
	                        </div>
	                    </div>
	                    <canvas id="temperature-log-chart" class="graph-canvas"></canvas>
	                    <p id="temperature-log-message" class="graph-message"></p>
                </section>

	                <section class="graph-card">
	                    <div class="graph-header">
	                        <h2 class="graph-title">Humidity log</h2>
	                        <div class="range-buttons" data-log-graph="humidity" aria-label="Humidity log range">
                            <button type="button" class="range-button" data-log-hours="1">1h</button>
                            <button type="button" class="range-button" data-log-hours="12">12h</button>
                            <button type="button" class="range-button active" data-log-hours="24">24h</button>
                            <button type="button" class="range-button" data-log-hours="48">48h</button>
                            <button type="button" class="range-button" data-log-hours="168">1w</button>
	                        </div>
	                    </div>
	                    <canvas id="humidity-log-chart" class="graph-canvas"></canvas>
	                    <p id="humidity-log-message" class="graph-message"></p>
                </section>

	                <section class="graph-card">
	                    <div class="graph-header">
	                        <h2 class="graph-title">Pressure log</h2>
	                        <div class="range-buttons" data-log-graph="pressure" aria-label="Pressure log range">
                            <button type="button" class="range-button" data-log-hours="1">1h</button>
                            <button type="button" class="range-button" data-log-hours="12">12h</button>
                            <button type="button" class="range-button active" data-log-hours="24">24h</button>
                            <button type="button" class="range-button" data-log-hours="48">48h</button>
                            <button type="button" class="range-button" data-log-hours="168">1w</button>
	                        </div>
	                    </div>
	                    <canvas id="pressure-log-chart" class="graph-canvas"></canvas>
	                    <p id="pressure-log-message" class="graph-message"></p>
                </section>
                </div>
                </div>
            </body>
        </html>
    )rawliteral";

    server.sendContent(html);
    server.sendContent("");
}

void WebServerManager::handleTimezoneSelection()
{
    if (!server.hasArg("timezone")) {
        return;
    }

    timeService.setDisplayTimezone(server.arg("timezone"));
}

void WebServerManager::handleLatestReadingApi()
{
    server.send(200, "application/json", buildLatestReadingJson());
}

void WebServerManager::handleReadingLogApi()
{
    int rangeHours = 24;

    if (server.hasArg("hours")) {
        rangeHours = server.arg("hours").toInt();
    }

    if (rangeHours <= 0) {
        rangeHours = 24;
    }

    server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    server.sendHeader("Pragma", "no-cache");
    server.sendHeader("Expires", "0");

    server.send(
        200,
        "application/json",
        dataLogger.buildReadingLogJson(static_cast<unsigned int>(rangeHours))
    );
}

void WebServerManager::handleReadingLogRangesApi()
{
    server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
    server.sendHeader("Pragma", "no-cache");
    server.sendHeader("Expires", "0");

    server.send(
        200,
        "application/json",
        dataLogger.buildReadingLogRangesJson()
    );
}

void WebServerManager::handleTimeOfDayTemperatureApi()
{
    String timeOfDay = "12:00";
    int weekCount = 4;

    if (server.hasArg("time")) {
        timeOfDay = server.arg("time");
    }

    if (server.hasArg("weeks")) {
        weekCount = server.arg("weeks").toInt();
    }

    server.send(
        200,
        "application/json",
        dataLogger.buildTimeOfDayTemperatureJson(
            timeOfDay,
            static_cast<unsigned int>(weekCount)
        )
    );
}

void WebServerManager::appendTimezoneSelect(String& html)
{
    html += R"rawliteral(
                    <form class="timezone-form" method="GET" action="/">
                        <label for="timezone">Timezone</label>
                        <select id="timezone" class="timezone-select" name="timezone" onchange="this.form.submit()">
    )rawliteral";

    const DisplayTimezoneOption* timezoneOptions = timeService.getDisplayTimezoneOptions();
    size_t timezoneOptionCount = timeService.getDisplayTimezoneOptionCount();
    const char* selectedTimezoneKey = timeService.getSelectedDisplayTimezoneKey();

    for (size_t index = 0; index < timezoneOptionCount; index++) {
        html += "                            <option value=\"";
        html += timezoneOptions[index].key;
        html += "\"";

        if (String(selectedTimezoneKey) == timezoneOptions[index].key) {
            html += " selected";
        }

        html += ">";
        html += timezoneOptions[index].label;
        html += "</option>\n";
    }

    html += R"rawliteral(
                        </select>
                    </form>
    )rawliteral";
}

String WebServerManager::buildWifiSetupPage(const String& statusMessage)
{
    String html = R"rawliteral(
        <!DOCTYPE html>
        <html>
            <head>
                <title>HabNode Setup</title>
                <meta name="viewport" content="width=device-width, initial-scale=1">
                <style>
                    body {
                        font-family: Arial, sans-serif;
                        margin: 1rem;
                        background: #111;
                        color: #eee;
                    }

                    .setup-card {
                        box-sizing: border-box;
                        width: 100%;
                        max-width: 420px;
                        margin: 2rem auto;
                        padding: 1.5rem;
                        border: 1px solid #444;
                        border-radius: 8px;
                        background: #1c1c1c;
                    }

                    h1 {
                        margin: 0 0 0.5rem;
                        text-align: center;
                    }

                    p {
                        color: #aaa;
                    }

                    label {
                        display: block;
                        margin-top: 1rem;
                        color: #aaa;
                        font-size: 0.9rem;
                    }

                    input {
                        box-sizing: border-box;
                        width: 100%;
                        margin-top: 0.35rem;
                        padding: 0.55rem;
                        border: 1px solid #444;
                        border-radius: 6px;
                        background: #141414;
                        color: #eee;
                    }

                    button {
                        width: 100%;
                        margin-top: 1.25rem;
                        padding: 0.65rem;
                        border: 1px solid #eee;
                        border-radius: 6px;
                        background: #eee;
                        color: #111;
                        cursor: pointer;
                        font-weight: bold;
                    }

                    .status {
                        margin: 1rem 0 0;
                        text-align: center;
                    }
                </style>
            </head>
            <body>
                <main class="setup-card">
                    <h1>HabNode Setup</h1>
                    <p>Enter the Wi-Fi network for this location so you can access HabNode from your regular network.</p>
    )rawliteral";

    if (statusMessage.length() > 0) {
        html += "<p class=\"status\">";
        html += escapeHtml(statusMessage);
        html += "</p>";
    }

    html += R"rawliteral(
                    <form method="POST" action="/save-wifi">
                        <label for="ssid">
                            Wi-Fi name
                            <input id="ssid" name="ssid" type="text" required autocomplete="off">
                        </label>

                        <label for="password">
                            Wi-Fi password
                            <input id="password" name="password" type="password" autocomplete="off">
                        </label>

                        <button type="submit">Save Wi-Fi</button>
                    </form>
                </main>
            </body>
        </html>
    )rawliteral";

    return html;
}

String WebServerManager::encodeCredentialField(const String& value)
{
    const char* hexCharacters = "0123456789ABCDEF";
    String encodedValue = "";

    for (unsigned int index = 0; index < value.length(); index++) {
        char character = value.charAt(index);
        bool isSafeCharacter =
            (character >= 'A' && character <= 'Z') ||
            (character >= 'a' && character <= 'z') ||
            (character >= '0' && character <= '9') ||
            character == '-' ||
            character == '_' ||
            character == '.';

        if (isSafeCharacter) {
            encodedValue += character;
            continue;
        }

        encodedValue += "%";
        encodedValue += hexCharacters[(static_cast<unsigned char>(character) >> 4) & 0x0F];
        encodedValue += hexCharacters[static_cast<unsigned char>(character) & 0x0F];
    }

    return encodedValue;
}

String WebServerManager::decodeCredentialField(const String& value)
{
    String decodedValue = "";

    for (unsigned int index = 0; index < value.length(); index++) {
        char character = value.charAt(index);

        if (character != '%' || index + 2 >= value.length()) {
            decodedValue += character;
            continue;
        }

        char highCharacter = value.charAt(index + 1);
        char lowCharacter = value.charAt(index + 2);
        int highValue =
            highCharacter >= '0' && highCharacter <= '9' ? highCharacter - '0' :
            highCharacter >= 'A' && highCharacter <= 'F' ? highCharacter - 'A' + 10 :
            highCharacter >= 'a' && highCharacter <= 'f' ? highCharacter - 'a' + 10 : -1;
        int lowValue =
            lowCharacter >= '0' && lowCharacter <= '9' ? lowCharacter - '0' :
            lowCharacter >= 'A' && lowCharacter <= 'F' ? lowCharacter - 'A' + 10 :
            lowCharacter >= 'a' && lowCharacter <= 'f' ? lowCharacter - 'a' + 10 : -1;

        if (highValue < 0 || lowValue < 0) {
            decodedValue += character;
            continue;
        }

        decodedValue += static_cast<char>((highValue << 4) | lowValue);
        index += 2;
    }

    return decodedValue;
}

String WebServerManager::escapeHtml(const String& value)
{
    String escapedValue = "";

    for (unsigned int index = 0; index < value.length(); index++) {
        char character = value.charAt(index);

        if (character == '&') {
            escapedValue += "&amp;";
        } else if (character == '<') {
            escapedValue += "&lt;";
        } else if (character == '>') {
            escapedValue += "&gt;";
        } else if (character == '"') {
            escapedValue += "&quot;";
        } else {
            escapedValue += character;
        }
    }

    return escapedValue;
}

String WebServerManager::buildLatestReadingJson()
{
    if (!dataLogger.hasLatestLoggedReading()) {
        return "{\"valid\":false,\"status\":\"HabNode rebooting, please wait.\",\"timestamp\":\"unavailable\"}";
    }

    EnvironmentReading reading = dataLogger.getLatestLoggedReading();

    if (!reading.isValid) {
        return "{\"valid\":false,\"status\":\"Sensor unavailable\",\"timestamp\":\"unavailable\"}";
    }

    String json = "{";
    json += "\"valid\":true";
    json += ",\"timestamp\":\"";
    json += dataLogger.getLatestLoggedDisplayTimestamp();
    json += "\"";
    json += ",\"temperature\":\"";
    json += String(reading.temperatureCelsius, 1);
    json += "\"";
    json += ",\"humidity\":\"";
    json += String(reading.humidityPercent, 1);
    json += "\"";
    json += ",\"pressure\":\"";
    json += String(reading.pressureHectopascals, 1);
    json += "\"";
    json += "}";

    return json;
}
