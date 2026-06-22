#include "time_service.h"
#include "config.h"

#include <Arduino.h>
#include <Preferences.h>
#include <stdlib.h>
#include <time.h>

const time_t MIN_VALID_UNIX_TIME = 1700000000;
const char* const TIME_PREFERENCES_NAMESPACE = "habnode";
const char* const DISPLAY_TIMEZONE_PREFERENCE_KEY = "tz";

const DisplayTimezoneOption DISPLAY_TIMEZONE_OPTIONS[] = {
    {
        "finland",
        "Finland",
        "EET-2EEST,M3.5.0/3,M10.5.0/4"
    },
    {
        "uk",
        "UK",
        "GMT0BST,M3.5.0/1,M10.5.0/2"
    },
    {
        "france",
        "France",
        "CET-1CEST,M3.5.0/2,M10.5.0/3"
    }
};

const size_t DISPLAY_TIMEZONE_OPTION_COUNT =
    sizeof(DISPLAY_TIMEZONE_OPTIONS) / sizeof(DISPLAY_TIMEZONE_OPTIONS[0]);

void TimeService::begin()
{
    Serial.print("Starting NTP time sync using ");
    Serial.println(NTP_SERVER);

    loadDisplayTimezone();
    requestTimeSync();

    if (waitForTimeSync()) {
        Serial.print("NTP time synced: ");
        Serial.println(getTimestampUtc());
        return;
    }

    Serial.println("NTP time sync not ready yet");
}

void TimeService::update()
{
    if (hasValidTime()) {
        return;
    }

    unsigned long currentMilliseconds = millis();

    if (currentMilliseconds - lastSyncAttemptMilliseconds < NTP_RETRY_INTERVAL_MILLISECONDS) {
        return;
    }

    Serial.println("Retrying NTP time sync");
    requestTimeSync();
}

String TimeService::getTimestampUtc()
{
    if (!hasValidTime()) {
        return "time_unknown";
    }

    return formatTimestampUtc(time(nullptr));
}

String TimeService::formatTimestampUtc(time_t unixTime)
{
    if (unixTime <= MIN_VALID_UNIX_TIME) {
        return "time_unknown";
    }

    struct tm timeInfo;

    if (gmtime_r(&unixTime, &timeInfo) == nullptr) {
        return "time_unknown";
    }

    char timestamp[25];
    strftime(timestamp, sizeof(timestamp), "%Y-%m-%dT%H:%M:%SZ", &timeInfo);

    return String(timestamp);
}

String TimeService::getDisplayTimestamp()
{
    if (!hasValidTime()) {
        return "time unknown";
    }

    return formatDisplayTimestamp(time(nullptr));
}

String TimeService::formatDisplayTimestamp(time_t unixTime)
{
    if (unixTime <= MIN_VALID_UNIX_TIME) {
        return "time unknown";
    }

    struct tm timeInfo;

    if (localtime_r(&unixTime, &timeInfo) == nullptr) {
        return "time unknown";
    }

    char displayTimestamp[20];
    strftime(displayTimestamp, sizeof(displayTimestamp), "%H:%M:%S %d/%m/%Y", &timeInfo);

    return String(displayTimestamp);
}

time_t TimeService::getCurrentUnixTime()
{
    if (!hasValidTime()) {
        return 0;
    }

    return time(nullptr);
}

bool TimeService::setDisplayTimezone(const String& timezoneKey)
{
    const DisplayTimezoneOption* timezoneOption = findDisplayTimezone(timezoneKey);

    if (timezoneOption == nullptr) {
        Serial.print("Unknown display timezone key: ");
        Serial.println(timezoneKey);
        return false;
    }

    selectedDisplayTimezoneKey = timezoneOption->key;
    applyDisplayTimezone();
    saveDisplayTimezone();
    return true;
}

const char* TimeService::getSelectedDisplayTimezoneKey()
{
    if (selectedDisplayTimezoneKey == nullptr) {
        selectedDisplayTimezoneKey = DEFAULT_DISPLAY_TIMEZONE_KEY;
    }

    return selectedDisplayTimezoneKey;
}

const DisplayTimezoneOption* TimeService::getDisplayTimezoneOptions()
{
    return DISPLAY_TIMEZONE_OPTIONS;
}

size_t TimeService::getDisplayTimezoneOptionCount()
{
    return DISPLAY_TIMEZONE_OPTION_COUNT;
}

bool TimeService::hasValidTime()
{
    time_t now = time(nullptr);

    return now > MIN_VALID_UNIX_TIME;
}

bool TimeService::waitForTimeSync()
{
    unsigned long startMilliseconds = millis();

    while (millis() - startMilliseconds < NTP_SYNC_WAIT_MILLISECONDS) {
        if (hasValidTime()) {
            return true;
        }

        delay(250);
        Serial.print(".");
    }

    Serial.println();
    return false;
}

void TimeService::requestTimeSync()
{
    configTime(UTC_OFFSET_SECONDS, DAYLIGHT_OFFSET_SECONDS, NTP_SERVER);
    applyDisplayTimezone();
    lastSyncAttemptMilliseconds = millis();
}

void TimeService::loadDisplayTimezone()
{
    Preferences preferences;

    if (!preferences.begin(TIME_PREFERENCES_NAMESPACE, true)) {
        selectedDisplayTimezoneKey = DEFAULT_DISPLAY_TIMEZONE_KEY;
        return;
    }

    String savedTimezoneKey = preferences.getString(
        DISPLAY_TIMEZONE_PREFERENCE_KEY,
        DEFAULT_DISPLAY_TIMEZONE_KEY
    );

    preferences.end();

    const DisplayTimezoneOption* timezoneOption = findDisplayTimezone(savedTimezoneKey);
    selectedDisplayTimezoneKey =
        timezoneOption == nullptr ? DEFAULT_DISPLAY_TIMEZONE_KEY : timezoneOption->key;
}

void TimeService::saveDisplayTimezone()
{
    Preferences preferences;

    if (!preferences.begin(TIME_PREFERENCES_NAMESPACE, false)) {
        Serial.println("Failed to save display timezone");
        return;
    }

    preferences.putString(DISPLAY_TIMEZONE_PREFERENCE_KEY, getSelectedDisplayTimezoneKey());
    preferences.end();
}

void TimeService::applyDisplayTimezone()
{
    const DisplayTimezoneOption* timezoneOption =
        findDisplayTimezone(getSelectedDisplayTimezoneKey());

    if (timezoneOption == nullptr) {
        timezoneOption = findDisplayTimezone(DEFAULT_DISPLAY_TIMEZONE_KEY);
    }

    if (timezoneOption == nullptr) {
        return;
    }

    selectedDisplayTimezoneKey = timezoneOption->key;
    setenv("TZ", timezoneOption->posixTimezone, 1);
    tzset();

    Serial.print("Display timezone: ");
    Serial.println(timezoneOption->label);
}

const DisplayTimezoneOption* TimeService::findDisplayTimezone(const String& timezoneKey)
{
    for (size_t index = 0; index < DISPLAY_TIMEZONE_OPTION_COUNT; index++) {
        if (timezoneKey == DISPLAY_TIMEZONE_OPTIONS[index].key) {
            return &DISPLAY_TIMEZONE_OPTIONS[index];
        }
    }

    return nullptr;
}
