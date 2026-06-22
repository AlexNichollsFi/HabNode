#pragma once

#include <Adafruit_BME280.h>
#include <stdint.h>

struct EnvironmentReading {
    float temperatureCelsius;
    float humidityPercent;
    float pressureHectopascals;
    bool isValid;
};

bool isEnvironmentReadingInAcceptedRange(const EnvironmentReading& reading);

class EnvironmentSensor {
public:
    bool begin();
    EnvironmentReading readCurrentEnvironment();

private:
    bool isReady = false;
    unsigned long lastStartAttemptMilliseconds = 0;
    unsigned long lastAcceptedReadingMilliseconds = 0;
    int invalidReadingCount = 0;
    int repeatedReadingCount = 0;
    uint8_t activeAddress = 0;
    bool hasLastAcceptedReading = false;
    EnvironmentReading lastAcceptedReading = {
        NAN,
        NAN,
        NAN,
        false
    };
    Adafruit_BME280 bme280Sensor;

    bool prepareSensorForReading();
    bool tryStartSensor();
    bool readSensorRegister(uint8_t registerAddress, uint8_t& value);
    bool hasExpectedSensorConfiguration();
    bool isReadingSuspicious(const EnvironmentReading& reading);
    void rememberAcceptedReading(const EnvironmentReading& reading);
    void handleInvalidReading(const char* reason);
    void printI2CDevices();
};
