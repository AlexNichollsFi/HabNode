#pragma once

#include <Arduino.h>
#include <time.h>

struct DisplayTimezoneOption {
    const char* key;
    const char* label;
    const char* posixTimezone;
};

class TimeService {
public:
    void begin();
    void update();
    String getTimestampUtc();
    String formatTimestampUtc(time_t unixTime);
    String getDisplayTimestamp();
    String formatDisplayTimestamp(time_t unixTime);
    time_t getCurrentUnixTime();
    bool setDisplayTimezone(const String& timezoneKey);
    const char* getSelectedDisplayTimezoneKey();
    const DisplayTimezoneOption* getDisplayTimezoneOptions();
    size_t getDisplayTimezoneOptionCount();

private:
    const char* selectedDisplayTimezoneKey = nullptr;
    unsigned long lastSyncAttemptMilliseconds = 0;

    bool hasValidTime();
    bool waitForTimeSync();
    void requestTimeSync();
    void loadDisplayTimezone();
    void saveDisplayTimezone();
    void applyDisplayTimezone();
    const DisplayTimezoneOption* findDisplayTimezone(const String& timezoneKey);
};
