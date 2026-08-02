#include "data_logger.h"
#include "config.h"

#include <Arduino.h>
#include <FS.h>
#include <SD.h>
#include <SPI.h>
#include <math.h>
#include <stdint.h>
#include <time.h>

SPIClass sdCardSpi(VSPI);

const char* const LOG_FILE_PATH = "/habnode.csv";
const char* const LOG_FILE_HEADER = "timestamp_utc,milliseconds,temperature_celsius,humidity_percent,pressure_hpa";
const unsigned int SHORT_LOG_SAMPLE_INTERVAL_SECONDS = 300;
const unsigned int LONG_LOG_SAMPLE_INTERVAL_SECONDS = 1800;
const unsigned int MAX_LOG_HOURS = 168;
const unsigned int MAX_LOG_POINTS =
    (MAX_LOG_HOURS * 3600 / LONG_LOG_SAMPLE_INTERVAL_SECONDS) + 1;
const unsigned int ONE_HOUR_LOG_POINTS =
    (3600 / SHORT_LOG_SAMPLE_INTERVAL_SECONDS) + 2;
const unsigned int DAY_LOG_POINTS =
    (24 * 3600 / LONG_LOG_SAMPLE_INTERVAL_SECONDS) + 2;
const unsigned int READING_LOG_SOURCE_RANGE_COUNT = 3;
const unsigned int READING_LOG_SOURCE_HOURS[READING_LOG_SOURCE_RANGE_COUNT] = {
    1,
    24,
    168
};
const unsigned int MAX_TIME_OF_DAY_WEEKS = 156;
const unsigned int DAILY_TIME_OF_DAY_LIMIT_WEEKS = 52;
const unsigned int LONG_TIME_OF_DAY_DAY_STEP = 3;
const unsigned int MAX_TIME_OF_DAY_POINTS =
    (MAX_TIME_OF_DAY_WEEKS * 7 / LONG_TIME_OF_DAY_DAY_STEP) + 2;
const size_t LOG_TAIL_SCAN_CHUNK_BYTES = 2048;

struct ReadingLogPoint {
    bool hasValue;
    time_t unixTime;
    EnvironmentReading reading;
    unsigned long distanceFromTargetSeconds;
};

struct ReadingLogSampler {
    unsigned int rangeHours;
    unsigned int sampleIntervalSeconds;
    unsigned int targetCount;
    time_t currentUnixTime;
    time_t rangeStartUnixTime;
    time_t firstTargetUnixTime;
    ReadingLogPoint* points;
    bool hasLatestRangePoint;
    time_t latestRangeUnixTime;
    EnvironmentReading latestRangeReading;
};

struct TimeOfDayTemperaturePoint {
    bool hasValue;
    time_t targetUnixTime;
    time_t unixTime;
    float temperatureCelsius;
    unsigned long distanceFromTargetSeconds;
};

ReadingLogPoint sampledLogPoints[MAX_LOG_POINTS];
ReadingLogPoint sampledOneHourLogPoints[ONE_HOUR_LOG_POINTS];
ReadingLogPoint sampledDayLogPoints[DAY_LOG_POINTS];
ReadingLogPoint sampledWeekLogPoints[MAX_LOG_POINTS];
TimeOfDayTemperaturePoint sampledTimeOfDayTemperaturePoints[MAX_TIME_OF_DAY_POINTS];
char logTailScanBuffer[LOG_TAIL_SCAN_CHUNK_BYTES + 1];

int daysFromCivil(int year, unsigned int month, unsigned int day)
{
    year -= month <= 2;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned int yearOfEra = static_cast<unsigned int>(year - era * 400);
    const unsigned int dayOfYear =
        (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const unsigned int dayOfEra =
        yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;

    return era * 146097 + static_cast<int>(dayOfEra) - 719468;
}

bool parseUtcTimestamp(const String& timestamp, time_t& unixTime)
{
    if (timestamp.length() != 20 || timestamp.charAt(10) != 'T' || timestamp.charAt(19) != 'Z') {
        return false;
    }

    int year = timestamp.substring(0, 4).toInt();
    int month = timestamp.substring(5, 7).toInt();
    int day = timestamp.substring(8, 10).toInt();
    int hour = timestamp.substring(11, 13).toInt();
    int minute = timestamp.substring(14, 16).toInt();
    int second = timestamp.substring(17, 19).toInt();

    if (year < 2020 || month < 1 || month > 12 || day < 1 || day > 31 ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) {
        return false;
    }

    int days = daysFromCivil(year, month, day);
    unixTime = static_cast<time_t>(
        static_cast<int64_t>(days) * 86400 + hour * 3600 + minute * 60 + second
    );

    return true;
}

bool parseFloatField(const String& field, float& value)
{
    String trimmedField = field;
    trimmedField.trim();

    if (trimmedField.length() == 0 || trimmedField == "nan") {
        return false;
    }

    value = trimmedField.toFloat();
    return isfinite(value);
}

bool parseTimeOfDayInput(const String& timeOfDay, int& hour, int& minute)
{
    if (timeOfDay.length() != 5 || timeOfDay.charAt(2) != ':') {
        return false;
    }

    for (unsigned int index = 0; index < timeOfDay.length(); index++) {
        if (index == 2) {
            continue;
        }

        char character = timeOfDay.charAt(index);

        if (character < '0' || character > '9') {
            return false;
        }
    }

    hour = timeOfDay.substring(0, 2).toInt();
    minute = timeOfDay.substring(3, 5).toInt();

    return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59;
}

bool parseReadingLogLine(const String& line, time_t& unixTime, EnvironmentReading& reading)
{
    if (line.length() == 0 || line.startsWith("timestamp_utc")) {
        return false;
    }

    int firstCommaIndex = line.indexOf(',');
    int secondCommaIndex = line.indexOf(',', firstCommaIndex + 1);
    int thirdCommaIndex = line.indexOf(',', secondCommaIndex + 1);
    int fourthCommaIndex = line.indexOf(',', thirdCommaIndex + 1);

    if (firstCommaIndex <= 0 || secondCommaIndex <= firstCommaIndex ||
        thirdCommaIndex <= secondCommaIndex || fourthCommaIndex <= thirdCommaIndex) {
        return false;
    }

    String timestamp = line.substring(0, firstCommaIndex);
    timestamp.trim();

    if (!parseUtcTimestamp(timestamp, unixTime)) {
        return false;
    }

    float temperatureCelsius;
    float humidityPercent;
    float pressureHectopascals;

    if (!parseFloatField(
            line.substring(secondCommaIndex + 1, thirdCommaIndex),
            temperatureCelsius
        ) ||
        !parseFloatField(
            line.substring(thirdCommaIndex + 1, fourthCommaIndex),
            humidityPercent
        ) ||
        !parseFloatField(
            line.substring(fourthCommaIndex + 1),
            pressureHectopascals
        )) {
        return false;
    }

    reading.temperatureCelsius = temperatureCelsius;
    reading.humidityPercent = humidityPercent;
    reading.pressureHectopascals = pressureHectopascals;
    reading.isValid = isEnvironmentReadingInAcceptedRange(reading);

    return reading.isValid;
}

unsigned long absoluteTimeDistanceSeconds(time_t value, time_t target)
{
    return value >= target
        ? static_cast<unsigned long>(value - target)
        : static_cast<unsigned long>(target - value);
}

unsigned int getLogSampleIntervalSeconds(unsigned int rangeHours)
{
    return rangeHours == 1
        ? SHORT_LOG_SAMPLE_INTERVAL_SECONDS
        : LONG_LOG_SAMPLE_INTERVAL_SECONDS;
}

bool isSupportedReadingLogRangeHours(unsigned int rangeHours)
{
    return rangeHours == 1 || rangeHours == 12 || rangeHours == 24 ||
        rangeHours == 48 || rangeHours == 168;
}

void appendReadingLogPointJson(
    String& json,
    TimeService& timeService,
    time_t unixTime,
    const EnvironmentReading& reading
)
{
    json += "{\"timestampUtc\":\"";
    json += timeService.formatTimestampUtc(unixTime);
    json += "\",\"temperature\":";
    json += String(reading.temperatureCelsius, 2);
    json += ",\"humidity\":";
    json += String(reading.humidityPercent, 2);
    json += ",\"pressure\":";
    json += String(reading.pressureHectopascals, 2);
    json += "}";
}

void resetReadingLogPoint(ReadingLogPoint& point, unsigned int sampleIntervalSeconds)
{
    point.hasValue = false;
    point.unixTime = 0;
    point.reading.temperatureCelsius = NAN;
    point.reading.humidityPercent = NAN;
    point.reading.pressureHectopascals = NAN;
    point.reading.isValid = false;
    point.distanceFromTargetSeconds = sampleIntervalSeconds;
}

void initializeReadingLogSampler(
    ReadingLogSampler& sampler,
    unsigned int rangeHours,
    time_t currentUnixTime,
    ReadingLogPoint* points,
    unsigned int maxPointCount
)
{
    sampler.rangeHours = rangeHours;
    sampler.sampleIntervalSeconds = getLogSampleIntervalSeconds(rangeHours);
    sampler.currentUnixTime = currentUnixTime;
    sampler.rangeStartUnixTime =
        currentUnixTime - static_cast<unsigned long>(rangeHours) * 3600;
    sampler.firstTargetUnixTime =
        ((sampler.rangeStartUnixTime + sampler.sampleIntervalSeconds - 1) /
            sampler.sampleIntervalSeconds) * sampler.sampleIntervalSeconds;
    sampler.targetCount =
        static_cast<unsigned int>((currentUnixTime - sampler.firstTargetUnixTime) /
            sampler.sampleIntervalSeconds) + 1;

    if (sampler.targetCount > maxPointCount) {
        sampler.targetCount = maxPointCount;
    }

    sampler.points = points;
    sampler.hasLatestRangePoint = false;
    sampler.latestRangeUnixTime = 0;
    sampler.latestRangeReading.temperatureCelsius = NAN;
    sampler.latestRangeReading.humidityPercent = NAN;
    sampler.latestRangeReading.pressureHectopascals = NAN;
    sampler.latestRangeReading.isValid = false;

    for (unsigned int index = 0; index < sampler.targetCount; index++) {
        resetReadingLogPoint(sampler.points[index], sampler.sampleIntervalSeconds);
    }
}

time_t getReadingLogSamplerEarliestUnixTime(const ReadingLogSampler& sampler)
{
    return sampler.rangeStartUnixTime -
        static_cast<time_t>(sampler.sampleIntervalSeconds / 2);
}

void offerReadingToLogSampler(
    ReadingLogSampler& sampler,
    time_t rowUnixTime,
    const EnvironmentReading& rowReading
)
{
    if (rowUnixTime < sampler.rangeStartUnixTime || rowUnixTime > sampler.currentUnixTime) {
        return;
    }

    if (!sampler.hasLatestRangePoint || rowUnixTime > sampler.latestRangeUnixTime) {
        sampler.hasLatestRangePoint = true;
        sampler.latestRangeUnixTime = rowUnixTime;
        sampler.latestRangeReading = rowReading;
    }

    int64_t relativeSeconds =
        static_cast<int64_t>(rowUnixTime) - static_cast<int64_t>(sampler.firstTargetUnixTime);
    const int64_t halfSampleIntervalSeconds =
        static_cast<int64_t>(sampler.sampleIntervalSeconds) / 2;

    if (relativeSeconds < -halfSampleIntervalSeconds) {
        return;
    }

    int targetIndex = static_cast<int>(
        (relativeSeconds + halfSampleIntervalSeconds) /
        static_cast<int64_t>(sampler.sampleIntervalSeconds)
    );

    if (targetIndex < 0 || targetIndex >= static_cast<int>(sampler.targetCount)) {
        return;
    }

    time_t targetUnixTime =
        sampler.firstTargetUnixTime + targetIndex * sampler.sampleIntervalSeconds;
    unsigned long distanceFromTargetSeconds =
        absoluteTimeDistanceSeconds(rowUnixTime, targetUnixTime);

    if (distanceFromTargetSeconds > sampler.sampleIntervalSeconds / 2) {
        return;
    }

    ReadingLogPoint& point = sampler.points[targetIndex];

    if (!point.hasValue ||
        distanceFromTargetSeconds <= point.distanceFromTargetSeconds) {
        point.hasValue = true;
        point.unixTime = rowUnixTime;
        point.reading = rowReading;
        point.distanceFromTargetSeconds = distanceFromTargetSeconds;
    }
}

void appendReadingLogSamplerJson(
    String& json,
    TimeService& timeService,
    const ReadingLogSampler& sampler
)
{
    json += "{";
    json += "\"valid\":true";
    json += ",\"rangeHours\":";
    json += String(sampler.rangeHours);
    json += ",\"nowUtc\":\"";
    json += timeService.formatTimestampUtc(sampler.currentUnixTime);
    json += "\"";
    json += ",\"points\":[";

    bool isFirstPoint = true;
    time_t latestEmittedUnixTime = 0;

    for (unsigned int index = 0; index < sampler.targetCount; index++) {
        if (!sampler.points[index].hasValue) {
            continue;
        }

        if (!isFirstPoint) {
            json += ",";
        }

        appendReadingLogPointJson(
            json,
            timeService,
            sampler.points[index].unixTime,
            sampler.points[index].reading
        );
        latestEmittedUnixTime = sampler.points[index].unixTime;

        isFirstPoint = false;
    }

    if (sampler.rangeHours == 1 && sampler.hasLatestRangePoint &&
        sampler.latestRangeUnixTime > latestEmittedUnixTime) {
        if (!isFirstPoint) {
            json += ",";
        }

        appendReadingLogPointJson(
            json,
            timeService,
            sampler.latestRangeUnixTime,
            sampler.latestRangeReading
        );
    }

    json += "]}";
}

bool readPreviousLogChunk(
    File& file,
    uint32_t& chunkEnd,
    String& linePrefixFromNewerChunk,
    String& chunkText,
    int& parseStartIndex
)
{
    if (chunkEnd == 0) {
        return false;
    }

    uint32_t chunkStart = chunkEnd > LOG_TAIL_SCAN_CHUNK_BYTES
        ? chunkEnd - LOG_TAIL_SCAN_CHUNK_BYTES
        : 0;
    size_t bytesToRead = static_cast<size_t>(chunkEnd - chunkStart);
    bool startsAtLineBoundary = chunkStart == 0;

    if (!startsAtLineBoundary && file.seek(chunkStart - 1)) {
        startsAtLineBoundary = file.read() == '\n';
    }

    if (!file.seek(chunkStart)) {
        chunkEnd = chunkStart;
        return false;
    }

    size_t bytesRead = file.read(
        reinterpret_cast<uint8_t*>(logTailScanBuffer),
        bytesToRead
    );
    logTailScanBuffer[bytesRead] = '\0';

    chunkText = String(logTailScanBuffer);
    chunkText += linePrefixFromNewerChunk;
    chunkEnd = chunkStart;

    if (startsAtLineBoundary) {
        linePrefixFromNewerChunk = "";
        parseStartIndex = 0;
        return true;
    }

    int firstNewlineIndex = chunkText.indexOf('\n');

    if (firstNewlineIndex < 0) {
        linePrefixFromNewerChunk = chunkText;
        chunkText = "";
        parseStartIndex = 0;
        return true;
    }

    linePrefixFromNewerChunk = chunkText.substring(0, firstNewlineIndex);
    parseStartIndex = firstNewlineIndex + 1;
    return true;
}

bool findLatestLogUnixTime(File& file, time_t& latestLogUnixTime)
{
    uint32_t chunkEnd = static_cast<uint32_t>(file.size());
    String linePrefixFromNewerChunk = "";

    latestLogUnixTime = 0;

    while (chunkEnd > 0) {
        String chunkText = "";
        int parseStartIndex = 0;

        if (!readPreviousLogChunk(
                file,
                chunkEnd,
                linePrefixFromNewerChunk,
                chunkText,
                parseStartIndex
            )) {
            continue;
        }

        int searchEndIndex = chunkText.length();

        while (searchEndIndex > parseStartIndex) {
            int newlineIndex = chunkText.lastIndexOf('\n', searchEndIndex - 1);

            if (newlineIndex < parseStartIndex) {
                newlineIndex = parseStartIndex - 1;
            }

            String line = chunkText.substring(newlineIndex + 1, searchEndIndex);
            line.trim();

            time_t rowUnixTime;
            EnvironmentReading rowReading;

            if (parseReadingLogLine(line, rowUnixTime, rowReading)) {
                latestLogUnixTime = rowUnixTime;
                return true;
            }

            searchEndIndex = newlineIndex;
        }
    }

    return false;
}

void scanReadingLogTailIntoSamplers(
    File& file,
    ReadingLogSampler* samplers,
    unsigned int samplerCount,
    time_t earliestAcceptedUnixTime
)
{
    uint32_t chunkEnd = static_cast<uint32_t>(file.size());
    String linePrefixFromNewerChunk = "";
    bool shouldStop = false;

    while (chunkEnd > 0 && !shouldStop) {
        String chunkText = "";
        int parseStartIndex = 0;

        if (!readPreviousLogChunk(
                file,
                chunkEnd,
                linePrefixFromNewerChunk,
                chunkText,
                parseStartIndex
            )) {
            continue;
        }

        int searchEndIndex = chunkText.length();

        while (searchEndIndex > parseStartIndex) {
            int newlineIndex = chunkText.lastIndexOf('\n', searchEndIndex - 1);

            if (newlineIndex < parseStartIndex) {
                newlineIndex = parseStartIndex - 1;
            }

            String line = chunkText.substring(newlineIndex + 1, searchEndIndex);
            line.trim();

            time_t rowUnixTime;
            EnvironmentReading rowReading;

            if (parseReadingLogLine(line, rowUnixTime, rowReading)) {
                if (rowUnixTime < earliestAcceptedUnixTime) {
                    shouldStop = true;
                    break;
                }

                for (unsigned int index = 0; index < samplerCount; index++) {
                    offerReadingToLogSampler(samplers[index], rowUnixTime, rowReading);
                }
            }

            searchEndIndex = newlineIndex;
        }
    }
}

int findNearestTimeOfDayTargetIndex(
    TimeOfDayTemperaturePoint* points,
    unsigned int pointCount,
    time_t unixTime
)
{
    if (pointCount == 0) {
        return -1;
    }

    unsigned int low = 0;
    unsigned int high = pointCount;

    while (low < high) {
        unsigned int middle = low + (high - low) / 2;

        if (points[middle].targetUnixTime < unixTime) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    int bestIndex = -1;
    unsigned long bestDistance = 0;

    if (low < pointCount) {
        bestIndex = static_cast<int>(low);
        bestDistance = absoluteTimeDistanceSeconds(unixTime, points[low].targetUnixTime);
    }

    if (low > 0) {
        unsigned int previousIndex = low - 1;
        unsigned long previousDistance =
            absoluteTimeDistanceSeconds(unixTime, points[previousIndex].targetUnixTime);

        if (bestIndex < 0 || previousDistance < bestDistance) {
            bestIndex = static_cast<int>(previousIndex);
        }
    }

    return bestIndex;
}

DataLogger::DataLogger(TimeService& timeService)
    : timeService(timeService)
{
}

bool DataLogger::begin()
{
    Serial.println("Starting microSD card");
    Serial.print("microSD pins: CS=");
    Serial.print(SD_CARD_CS_PIN);
    Serial.print(" SCK=");
    Serial.print(SD_CARD_SCK_PIN);
    Serial.print(" MISO=");
    Serial.print(SD_CARD_MISO_PIN);
    Serial.print(" MOSI=");
    Serial.println(SD_CARD_MOSI_PIN);

    sdCardSpi.begin(
        SD_CARD_SCK_PIN,
        SD_CARD_MISO_PIN,
        SD_CARD_MOSI_PIN,
        SD_CARD_CS_PIN
    );

    if (!SD.begin(SD_CARD_CS_PIN, sdCardSpi, SD_CARD_SPI_FREQUENCY)) {
        Serial.println("microSD card mount failed");
        isReady = false;
        return false;
    }

    uint8_t cardType = SD.cardType();

    if (cardType == CARD_NONE) {
        Serial.println("No microSD card detected");
        isReady = false;
        return false;
    }

    Serial.println("microSD card started");
    createLogFileIfMissing();

    isReady = true;
    return true;
}

void DataLogger::createLogFileIfMissing()
{
    if (SD.exists(LOG_FILE_PATH)) {
        Serial.println("Log file already exists");

        File file = SD.open(LOG_FILE_PATH, FILE_READ);

        if (file) {
            String existingHeader = file.readStringUntil('\n');
            existingHeader.trim();
            file.close();

            if (existingHeader != LOG_FILE_HEADER) {
                Serial.println("Existing log file header differs from current timestamped format");
            }
        }

        return;
    }

    File file = SD.open(LOG_FILE_PATH, FILE_WRITE);

    if (!file) {
        Serial.println("Failed to create log file");
        return;
    }

    file.println(LOG_FILE_HEADER);
    file.close();

    Serial.println("Log file created");
}

bool DataLogger::logReading(const EnvironmentReading& reading)
{
    if (!reading.isValid) {
        latestReading = reading;
        latestReadingUnixTime = timeService.getCurrentUnixTime();
        hasLatestReading = true;

        Serial.println("Skipping SD log because reading is invalid");
        return false;
    }

    if (!isReady) {
        Serial.println("Skipping SD log because microSD is not ready");
        return false;
    }

    File file = SD.open(LOG_FILE_PATH, FILE_APPEND);

    if (!file) {
        Serial.println("Failed to open log file for appending");
        return false;
    }

    String csvLine = buildCsvLine(reading);
    file.println(csvLine);
    file.close();

    latestReading = reading;
    latestReading.isValid = true;
    latestReadingUnixTime = timeService.getCurrentUnixTime();
    hasLatestReading = true;

    Serial.print("Logged reading: ");
    Serial.println(csvLine);
    return true;
}

bool DataLogger::hasLatestLoggedReading()
{
    return hasLatestReading;
}

EnvironmentReading DataLogger::getLatestLoggedReading()
{
    return latestReading;
}

String DataLogger::getLatestLoggedDisplayTimestamp()
{
    return timeService.formatDisplayTimestamp(latestReadingUnixTime);
}

String DataLogger::buildReadingLogJson(unsigned int rangeHours)
{
    if (!isReady) {
        return "{\"valid\":false,\"status\":\"microSD not ready\"}";
    }

    if (!isSupportedReadingLogRangeHours(rangeHours)) {
        rangeHours = 24;
    }

    File file = SD.open(LOG_FILE_PATH, FILE_READ);

    if (!file) {
        return "{\"valid\":false,\"status\":\"log file not available\"}";
    }

    time_t currentUnixTime = timeService.getCurrentUnixTime();

    if (currentUnixTime == 0) {
        time_t latestLogUnixTime = 0;

        if (!findLatestLogUnixTime(file, latestLogUnixTime)) {
            file.close();
            return "{\"valid\":false,\"status\":\"time not synced\"}";
        }

        currentUnixTime = latestLogUnixTime;
    }

    ReadingLogSampler sampler;
    initializeReadingLogSampler(
        sampler,
        rangeHours,
        currentUnixTime,
        sampledLogPoints,
        MAX_LOG_POINTS
    );
    scanReadingLogTailIntoSamplers(
        file,
        &sampler,
        1,
        getReadingLogSamplerEarliestUnixTime(sampler)
    );

    file.close();

    String json = "";
    appendReadingLogSamplerJson(json, timeService, sampler);
    return json;
}

String DataLogger::buildReadingLogRangesJson()
{
    if (!isReady) {
        return "{\"valid\":false,\"status\":\"microSD not ready\"}";
    }

    File file = SD.open(LOG_FILE_PATH, FILE_READ);

    if (!file) {
        return "{\"valid\":false,\"status\":\"log file not available\"}";
    }

    time_t currentUnixTime = timeService.getCurrentUnixTime();

    if (currentUnixTime == 0) {
        time_t latestLogUnixTime = 0;

        if (!findLatestLogUnixTime(file, latestLogUnixTime)) {
            file.close();
            return "{\"valid\":false,\"status\":\"time not synced\"}";
        }

        currentUnixTime = latestLogUnixTime;
    }

    ReadingLogSampler samplers[READING_LOG_SOURCE_RANGE_COUNT];
    ReadingLogPoint* pointSets[READING_LOG_SOURCE_RANGE_COUNT] = {
        sampledOneHourLogPoints,
        sampledDayLogPoints,
        sampledWeekLogPoints
    };
    unsigned int pointSetLimits[READING_LOG_SOURCE_RANGE_COUNT] = {
        ONE_HOUR_LOG_POINTS,
        DAY_LOG_POINTS,
        MAX_LOG_POINTS
    };
    time_t earliestAcceptedUnixTime = currentUnixTime;

    for (unsigned int index = 0; index < READING_LOG_SOURCE_RANGE_COUNT; index++) {
        initializeReadingLogSampler(
            samplers[index],
            READING_LOG_SOURCE_HOURS[index],
            currentUnixTime,
            pointSets[index],
            pointSetLimits[index]
        );

        time_t samplerEarliestUnixTime =
            getReadingLogSamplerEarliestUnixTime(samplers[index]);

        if (index == 0 || samplerEarliestUnixTime < earliestAcceptedUnixTime) {
            earliestAcceptedUnixTime = samplerEarliestUnixTime;
        }
    }

    scanReadingLogTailIntoSamplers(
        file,
        samplers,
        READING_LOG_SOURCE_RANGE_COUNT,
        earliestAcceptedUnixTime
    );

    file.close();

    String json = "{\"valid\":true,\"ranges\":{";

    for (unsigned int index = 0; index < READING_LOG_SOURCE_RANGE_COUNT; index++) {
        if (index > 0) {
            json += ",";
        }

        json += "\"";
        json += String(READING_LOG_SOURCE_HOURS[index]);
        json += "\":";
        appendReadingLogSamplerJson(json, timeService, samplers[index]);
    }

    json += "}}";
    return json;
}

String DataLogger::buildTimeOfDayTemperatureJson(const String& timeOfDay, unsigned int weekCount)
{
    if (!isReady) {
        return "{\"valid\":false,\"status\":\"microSD not ready\"}";
    }

    int targetHour;
    int targetMinute;

    if (!parseTimeOfDayInput(timeOfDay, targetHour, targetMinute)) {
        return "{\"valid\":false,\"status\":\"time must use HH:MM\"}";
    }

    if (weekCount < 1 || weekCount > MAX_TIME_OF_DAY_WEEKS) {
        return "{\"valid\":false,\"status\":\"weeks must be 1 to 156\"}";
    }

    File file = SD.open(LOG_FILE_PATH, FILE_READ);

    if (!file) {
        return "{\"valid\":false,\"status\":\"log file not available\"}";
    }

    time_t currentUnixTime = timeService.getCurrentUnixTime();

    if (currentUnixTime == 0) {
        time_t latestLogUnixTime = 0;

        while (file.available()) {
            String line = file.readStringUntil('\n');
            line.trim();

            time_t rowUnixTime;
            EnvironmentReading rowReading;

            if (parseReadingLogLine(line, rowUnixTime, rowReading) &&
                rowUnixTime > latestLogUnixTime) {
                latestLogUnixTime = rowUnixTime;
            }
        }

        if (latestLogUnixTime == 0) {
            file.close();
            return "{\"valid\":false,\"status\":\"time not synced\"}";
        }

        currentUnixTime = latestLogUnixTime;
        file.seek(0);
    }

    struct tm currentLocalTime;

    if (localtime_r(&currentUnixTime, &currentLocalTime) == nullptr) {
        file.close();
        return "{\"valid\":false,\"status\":\"local time unavailable\"}";
    }

    int dayStep = weekCount > DAILY_TIME_OF_DAY_LIMIT_WEEKS
        ? static_cast<int>(LONG_TIME_OF_DAY_DAY_STEP)
        : 1;
    unsigned int totalDays = weekCount * 7;
    int firstDayOffset = static_cast<int>((totalDays / dayStep) * dayStep);
    TimeOfDayTemperaturePoint* points = sampledTimeOfDayTemperaturePoints;
    unsigned int targetCount = 0;

    for (int dayOffset = firstDayOffset;
         dayOffset >= 0 && targetCount < MAX_TIME_OF_DAY_POINTS;
         dayOffset -= dayStep) {
        struct tm targetLocalTime = currentLocalTime;
        targetLocalTime.tm_hour = targetHour;
        targetLocalTime.tm_min = targetMinute;
        targetLocalTime.tm_sec = 0;
        targetLocalTime.tm_mday -= dayOffset;
        targetLocalTime.tm_isdst = -1;

        time_t targetUnixTime = mktime(&targetLocalTime);

        if (targetUnixTime > currentUnixTime) {
            continue;
        }

        points[targetCount].hasValue = false;
        points[targetCount].targetUnixTime = targetUnixTime;
        points[targetCount].unixTime = 0;
        points[targetCount].temperatureCelsius = NAN;
        points[targetCount].distanceFromTargetSeconds =
            static_cast<unsigned long>(dayStep) * 86400UL / 2;
        targetCount++;
    }

    if (targetCount == 0) {
        file.close();
        return "{\"valid\":false,\"status\":\"no target times available\"}";
    }

    unsigned long maximumDistanceSeconds = static_cast<unsigned long>(dayStep) * 86400UL / 2;
    time_t earliestAcceptedUnixTime = points[0].targetUnixTime - maximumDistanceSeconds;
    time_t latestAcceptedUnixTime = points[targetCount - 1].targetUnixTime + maximumDistanceSeconds;

    while (file.available()) {
        String line = file.readStringUntil('\n');
        line.trim();

        time_t rowUnixTime;
        EnvironmentReading rowReading;

        if (!parseReadingLogLine(line, rowUnixTime, rowReading)) {
            continue;
        }

        if (rowUnixTime < earliestAcceptedUnixTime || rowUnixTime > latestAcceptedUnixTime) {
            continue;
        }

        int targetIndex = findNearestTimeOfDayTargetIndex(points, targetCount, rowUnixTime);

        if (targetIndex < 0) {
            continue;
        }

        unsigned long distanceFromTargetSeconds = absoluteTimeDistanceSeconds(
            rowUnixTime,
            points[targetIndex].targetUnixTime
        );

        if (distanceFromTargetSeconds > maximumDistanceSeconds) {
            continue;
        }

        if (!points[targetIndex].hasValue ||
            distanceFromTargetSeconds < points[targetIndex].distanceFromTargetSeconds) {
            points[targetIndex].hasValue = true;
            points[targetIndex].unixTime = rowUnixTime;
            points[targetIndex].temperatureCelsius = rowReading.temperatureCelsius;
            points[targetIndex].distanceFromTargetSeconds = distanceFromTargetSeconds;
        }
    }

    file.close();

    unsigned int valueCount = 0;
    double temperatureTotal = 0;

    for (unsigned int index = 0; index < targetCount; index++) {
        if (!points[index].hasValue) {
            continue;
        }

        valueCount++;
        temperatureTotal += points[index].temperatureCelsius;
    }

    String json = "{";
    json += "\"valid\":true";
    json += ",\"timeOfDay\":\"";
    json += timeOfDay;
    json += "\"";
    json += ",\"weeks\":";
    json += String(weekCount);
    json += ",\"dayStep\":";
    json += String(dayStep);
    json += ",\"average\":";

    if (valueCount == 0) {
        json += "null";
    } else {
        json += String(temperatureTotal / valueCount, 2);
    }

    json += ",\"points\":[";

    bool isFirstPoint = true;

    for (unsigned int index = 0; index < targetCount; index++) {
        if (!points[index].hasValue) {
            continue;
        }

        if (!isFirstPoint) {
            json += ",";
        }

        json += "{\"timestampUtc\":\"";
        json += timeService.formatTimestampUtc(points[index].unixTime);
        json += "\",\"temperature\":";
        json += String(points[index].temperatureCelsius, 2);
        json += "}";

        isFirstPoint = false;
    }

    json += "]}";

    return json;
}

String DataLogger::buildCsvLine(const EnvironmentReading& reading)
{
    String csvLine = "";

    csvLine += timeService.getTimestampUtc();
    csvLine += ",";
    csvLine += String(millis());
    csvLine += ",";
    csvLine += String(reading.temperatureCelsius, 2);
    csvLine += ",";
    csvLine += String(reading.humidityPercent, 2);
    csvLine += ",";
    csvLine += String(reading.pressureHectopascals, 2);

    return csvLine;
}
