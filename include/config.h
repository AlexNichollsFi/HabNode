#pragma once

#include <Arduino.h>

const char* const WIFI_CONFIG_FILE_PATH = "/wifi.txt";
const char* const WIFI_SETUP_AP_NAME = "HabNode";
const char* const WIFI_SETUP_AP_PASSWORD = "change-this-password";
const size_t MAX_WIFI_CREDENTIAL_COUNT = 3;

const int SERIAL_BAUD_RATE = 115200;

const char* const NTP_SERVER = "pool.ntp.org";
const long UTC_OFFSET_SECONDS = 0;
const int DAYLIGHT_OFFSET_SECONDS = 0;
const unsigned long NTP_SYNC_WAIT_MILLISECONDS = 5000;
const unsigned long NTP_RETRY_INTERVAL_MILLISECONDS = 60000;
const char* const DEFAULT_DISPLAY_TIMEZONE_KEY = "finland";

const int I2C_SDA_PIN = 21;
const int I2C_SCL_PIN = 22;
const unsigned long BME280_STARTUP_RETRY_WINDOW_MILLISECONDS = 10000;
const unsigned long BME280_RETRY_INTERVAL_MILLISECONDS = 5000;
const int BME280_MAX_INVALID_READINGS = 3;

const int SD_CARD_CS_PIN = 5;
const int SD_CARD_SCK_PIN = 18;
const int SD_CARD_MISO_PIN = 19;
const int SD_CARD_MOSI_PIN = 23;
const uint32_t SD_CARD_SPI_FREQUENCY = 40000000;

const unsigned long LOG_INTERVAL_MILLISECONDS = 60000;
