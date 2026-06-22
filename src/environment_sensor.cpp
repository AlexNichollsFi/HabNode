#include "environment_sensor.h"
#include "config.h"

#include <Arduino.h>
#include <Wire.h>
#include <math.h>
#include <stdint.h>

const uint8_t BME280_PRIMARY_ADDRESS = 0x77;
const uint8_t BME280_SECONDARY_ADDRESS = 0x76;
const uint8_t HABNODE_BME280_REGISTER_CHIP_ID = 0xD0;
const uint8_t HABNODE_BME280_REGISTER_CONTROL_HUMIDITY = 0xF2;
const uint8_t HABNODE_BME280_REGISTER_CONTROL_MEASUREMENT = 0xF4;
const uint8_t HABNODE_BME280_REGISTER_CONFIG = 0xF5;
const uint8_t BME280_EXPECTED_CHIP_ID = 0x60;
const uint8_t BME280_EXPECTED_CONTROL_HUMIDITY = 0x05;
const uint8_t BME280_EXPECTED_CONTROL_MEASUREMENT = 0xB7;
const uint8_t BME280_EXPECTED_CONFIG = 0x00;
const float BME280_MIN_TEMPERATURE_CELSIUS = -40.0F;
const float BME280_MAX_TEMPERATURE_CELSIUS = 85.0F;
const float BME280_MIN_HUMIDITY_PERCENT = 0.0F;
const float BME280_MAX_HUMIDITY_PERCENT = 100.0F;
const float BME280_MIN_PRESSURE_HECTOPASCALS = 300.0F;
const float BME280_MAX_PRESSURE_HECTOPASCALS = 1100.0F;
const float BME280_MAX_TEMPERATURE_STEP_CELSIUS = 8.0F;
const float BME280_MAX_HUMIDITY_STEP_PERCENT = 30.0F;
const float BME280_MAX_PRESSURE_STEP_HECTOPASCALS = 15.0F;
const float BME280_SAME_READING_EPSILON = 0.005F;
const int BME280_MAX_REPEATED_READINGS = 5;
const unsigned long BME280_RATE_CHECK_WINDOW_MILLISECONDS =
    LOG_INTERVAL_MILLISECONDS * 3;

bool valuesAreEffectivelySame(float left, float right)
{
    return fabsf(left - right) <= BME280_SAME_READING_EPSILON;
}

bool areReadingsEffectivelySame(
    const EnvironmentReading& left,
    const EnvironmentReading& right
)
{
    return valuesAreEffectivelySame(left.temperatureCelsius, right.temperatureCelsius) &&
        valuesAreEffectivelySame(left.humidityPercent, right.humidityPercent) &&
        valuesAreEffectivelySame(left.pressureHectopascals, right.pressureHectopascals);
}

bool isEnvironmentReadingInAcceptedRange(const EnvironmentReading& reading)
{
    return isfinite(reading.temperatureCelsius) &&
        isfinite(reading.humidityPercent) &&
        isfinite(reading.pressureHectopascals) &&
        reading.temperatureCelsius >= BME280_MIN_TEMPERATURE_CELSIUS &&
        reading.temperatureCelsius <= BME280_MAX_TEMPERATURE_CELSIUS &&
        reading.humidityPercent >= BME280_MIN_HUMIDITY_PERCENT &&
        reading.humidityPercent <= BME280_MAX_HUMIDITY_PERCENT &&
        reading.pressureHectopascals >= BME280_MIN_PRESSURE_HECTOPASCALS &&
        reading.pressureHectopascals <= BME280_MAX_PRESSURE_HECTOPASCALS;
}

bool EnvironmentSensor::begin()
{
    Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);

    Serial.print("Starting BME280 on I2C SDA=");
    Serial.print(I2C_SDA_PIN);
    Serial.print(" SCL=");
    Serial.println(I2C_SCL_PIN);

    unsigned long startMilliseconds = millis();

    while (millis() - startMilliseconds < BME280_STARTUP_RETRY_WINDOW_MILLISECONDS) {
        if (tryStartSensor()) {
            return true;
        }

        delay(500);
    }

    Serial.println("BME280 sensor not found after startup retries");
    printI2CDevices();
    isReady = false;
    return false;
}

EnvironmentReading EnvironmentSensor::readCurrentEnvironment()
{
    EnvironmentReading reading = {
        NAN,
        NAN,
        NAN,
        false
    };

    if (!prepareSensorForReading()) {
        Serial.println("Skipping BME280 read because sensor is not ready");
        return reading;
    }

    reading.temperatureCelsius = bme280Sensor.readTemperature();
    reading.humidityPercent = bme280Sensor.readHumidity();
    reading.pressureHectopascals = bme280Sensor.readPressure() / 100.0F;
    reading.isValid = isEnvironmentReadingInAcceptedRange(reading);

    if (!reading.isValid) {
        handleInvalidReading("BME280 returned an out-of-range reading");
        return reading;
    }

    if (!hasExpectedSensorConfiguration()) {
        reading.isValid = false;
        handleInvalidReading("BME280 configuration changed during read");
        return reading;
    }

    if (isReadingSuspicious(reading)) {
        reading.isValid = false;
        handleInvalidReading("BME280 returned a suspicious reading");
        return reading;
    }

    invalidReadingCount = 0;
    rememberAcceptedReading(reading);

    return reading;
}

bool EnvironmentSensor::prepareSensorForReading()
{
    if (isReady && hasExpectedSensorConfiguration()) {
        return true;
    }

    if (isReady) {
        Serial.println("BME280 configuration is missing or reset; restarting sensor");
        isReady = false;
        activeAddress = 0;
        return tryStartSensor();
    }

    unsigned long currentMilliseconds = millis();

    if (currentMilliseconds - lastStartAttemptMilliseconds < BME280_RETRY_INTERVAL_MILLISECONDS) {
        return false;
    }

    Serial.println("Retrying BME280 startup");
    return tryStartSensor();
}

bool EnvironmentSensor::tryStartSensor()
{
    lastStartAttemptMilliseconds = millis();
    activeAddress = 0;

    if (bme280Sensor.begin(BME280_PRIMARY_ADDRESS, &Wire)) {
        Serial.println("BME280 sensor started at address 0x77");
        activeAddress = BME280_PRIMARY_ADDRESS;
        isReady = true;
        invalidReadingCount = 0;
        repeatedReadingCount = 0;
        return true;
    }

    if (bme280Sensor.begin(BME280_SECONDARY_ADDRESS, &Wire)) {
        Serial.println("BME280 sensor started at address 0x76");
        activeAddress = BME280_SECONDARY_ADDRESS;
        isReady = true;
        invalidReadingCount = 0;
        repeatedReadingCount = 0;
        return true;
    }

    isReady = false;
    return false;
}

bool EnvironmentSensor::readSensorRegister(uint8_t registerAddress, uint8_t& value)
{
    if (activeAddress == 0) {
        return false;
    }

    Wire.beginTransmission(activeAddress);
    Wire.write(registerAddress);

    if (Wire.endTransmission(false) != 0) {
        return false;
    }

    if (Wire.requestFrom(activeAddress, static_cast<uint8_t>(1)) != 1) {
        while (Wire.available()) {
            Wire.read();
        }

        return false;
    }

    value = Wire.read();
    return true;
}

bool EnvironmentSensor::hasExpectedSensorConfiguration()
{
    uint8_t chipId;
    uint8_t controlHumidity;
    uint8_t controlMeasurement;
    uint8_t config;

    if (!readSensorRegister(HABNODE_BME280_REGISTER_CHIP_ID, chipId) ||
        !readSensorRegister(HABNODE_BME280_REGISTER_CONTROL_HUMIDITY, controlHumidity) ||
        !readSensorRegister(HABNODE_BME280_REGISTER_CONTROL_MEASUREMENT, controlMeasurement) ||
        !readSensorRegister(HABNODE_BME280_REGISTER_CONFIG, config)) {
        return false;
    }

    if (chipId != BME280_EXPECTED_CHIP_ID) {
        Serial.print("Unexpected BME280 chip ID: 0x");
        Serial.println(chipId, HEX);
        return false;
    }

    if (controlHumidity != BME280_EXPECTED_CONTROL_HUMIDITY ||
        controlMeasurement != BME280_EXPECTED_CONTROL_MEASUREMENT ||
        config != BME280_EXPECTED_CONFIG) {
        Serial.print("Unexpected BME280 config: humidity=0x");
        Serial.print(controlHumidity, HEX);
        Serial.print(" measurement=0x");
        Serial.print(controlMeasurement, HEX);
        Serial.print(" config=0x");
        Serial.println(config, HEX);
        return false;
    }

    return true;
}

bool EnvironmentSensor::isReadingSuspicious(const EnvironmentReading& reading)
{
    if (!hasLastAcceptedReading) {
        return false;
    }

    unsigned long currentMilliseconds = millis();
    unsigned long readingAgeMilliseconds =
        currentMilliseconds - lastAcceptedReadingMilliseconds;

    if (readingAgeMilliseconds <= BME280_RATE_CHECK_WINDOW_MILLISECONDS) {
        if (fabsf(reading.temperatureCelsius - lastAcceptedReading.temperatureCelsius) >
                BME280_MAX_TEMPERATURE_STEP_CELSIUS ||
            fabsf(reading.humidityPercent - lastAcceptedReading.humidityPercent) >
                BME280_MAX_HUMIDITY_STEP_PERCENT ||
            fabsf(reading.pressureHectopascals - lastAcceptedReading.pressureHectopascals) >
                BME280_MAX_PRESSURE_STEP_HECTOPASCALS) {
            Serial.println("BME280 reading changed too much since the last accepted reading");
            return true;
        }
    }

    if (areReadingsEffectivelySame(reading, lastAcceptedReading) &&
        repeatedReadingCount + 1 >= BME280_MAX_REPEATED_READINGS) {
        Serial.println("BME280 reading has repeated too many times");
        return true;
    }

    return false;
}

void EnvironmentSensor::rememberAcceptedReading(const EnvironmentReading& reading)
{
    if (hasLastAcceptedReading && areReadingsEffectivelySame(reading, lastAcceptedReading)) {
        repeatedReadingCount++;
    } else {
        repeatedReadingCount = 0;
    }

    lastAcceptedReading = reading;
    lastAcceptedReadingMilliseconds = millis();
    hasLastAcceptedReading = true;
}

void EnvironmentSensor::handleInvalidReading(const char* reason)
{
    invalidReadingCount++;

    Serial.println(reason);
    Serial.print("BME280 invalid reading count: ");
    Serial.print(invalidReadingCount);
    Serial.print("/");
    Serial.println(BME280_MAX_INVALID_READINGS);

    if (invalidReadingCount < BME280_MAX_INVALID_READINGS) {
        return;
    }

    Serial.println("BME280 will be restarted before the next read");
    isReady = false;
    activeAddress = 0;
    invalidReadingCount = 0;
    repeatedReadingCount = 0;
}

void EnvironmentSensor::printI2CDevices()
{
    Serial.println("Scanning I2C bus");

    int deviceCount = 0;

    for (uint8_t address = 1; address < 127; address++) {
        Wire.beginTransmission(address);
        uint8_t error = Wire.endTransmission();

        if (error == 0) {
            Serial.print("I2C device found at 0x");

            if (address < 16) {
                Serial.print("0");
            }

            Serial.println(address, HEX);
            deviceCount++;
        }
    }

    if (deviceCount == 0) {
        Serial.println("No I2C devices found");
    }
}
