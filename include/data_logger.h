#pragma once

#include "environment_sensor.h"
#include "time_service.h"

#include <Arduino.h>
#include <time.h>

class DataLogger {
public:
    explicit DataLogger(TimeService& timeService);

    bool begin();
    bool logReading(const EnvironmentReading& reading);
    bool hasLatestLoggedReading();
    EnvironmentReading getLatestLoggedReading();
    String getLatestLoggedDisplayTimestamp();
    String buildReadingLogJson(unsigned int rangeHours);
    String buildReadingLogRangesJson();
    String buildTimeOfDayTemperatureJson(const String& timeOfDay, unsigned int weekCount);

private:
    bool isReady = false;
    bool hasLatestReading = false;
    EnvironmentReading latestReading = {
        NAN,
        NAN,
        NAN,
        false
    };
    time_t latestReadingUnixTime = 0;
    TimeService& timeService;

    void createLogFileIfMissing();
    String buildCsvLine(const EnvironmentReading& reading);
};
