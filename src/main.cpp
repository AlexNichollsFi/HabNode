#include <Arduino.h>

#include "config.h"
#include "data_logger.h"
#include "environment_sensor.h"
#include "time_service.h"
#include "web_server.h"

EnvironmentSensor environmentSensor;
TimeService timeService;
DataLogger dataLogger(timeService);
WebServerManager webServerManager(timeService, dataLogger);

unsigned long lastLogMilliseconds = 0;

void setup()
{
    Serial.begin(SERIAL_BAUD_RATE);
    delay(1000);

    Serial.println();
    Serial.println("HabNode starting");

    environmentSensor.begin();
    dataLogger.begin();
    webServerManager.begin();
    timeService.begin();
}

void loop()
{
    timeService.update();
    webServerManager.handleClient();

    unsigned long currentMilliseconds = millis();

    if (currentMilliseconds - lastLogMilliseconds >= LOG_INTERVAL_MILLISECONDS) {
        EnvironmentReading reading = environmentSensor.readCurrentEnvironment();
        dataLogger.logReading(reading);

        lastLogMilliseconds = currentMilliseconds;
    }
}
