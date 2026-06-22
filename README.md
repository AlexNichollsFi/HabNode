# HabNode ESP32

HabNode is an ESP32-based indoor environment logger. It reads temperature, humidity, and pressure from a BME280 sensor, writes timestamped readings to a microSD card, and serves a local web dashboard over Wi-Fi.

## Hardware

- SparkFun ESP32 Thing Plus or another ESP32 board supported by PlatformIO
- BME280 temperature/humidity/pressure sensor on I2C
- microSD card module on SPI
- FAT32-formatted microSD card

Default wiring is configured in `include/config.h`:

| Signal | ESP32 pin |
| --- | --- |
| BME280 SDA | 21 |
| BME280 SCL | 22 |
| SD CS | 5 |
| SD SCK | 18 |
| SD MISO | 19 |
| SD MOSI | 23 |

The BME280 is detected at I2C address `0x77` first, then `0x76`.

## Software Setup

Install PlatformIO Core or the PlatformIO VS Code extension, then install the project dependencies:

```sh
pio pkg install
```

Build the firmware:

```sh
pio run
```

Upload to the board:

```sh
pio run --target upload
```

Open the serial monitor:

```sh
pio device monitor --baud 115200
```

If PlatformIO does not auto-detect the board port, add `--upload-port /dev/ttyUSB0` to the upload command or use the matching serial port for your machine.

## First Boot and Wi-Fi

HabNode looks for Wi-Fi credentials on the microSD card at `/wifi.txt`. The file can contain up to three networks, one per line:

```text
YourNetworkName,YourNetworkPassword
```

Blank lines and lines starting with `#` are ignored. If an SSID or password contains a comma, percent-encode it or use the setup page to save credentials.

If no saved network connects, HabNode starts setup mode:

- Wi-Fi network: `HabNode`
- Default setup password: `change-this-password`
- Setup page: `http://habnode.local` or the IP address printed in the serial monitor

Change `WIFI_SETUP_AP_PASSWORD` in `include/config.h` before flashing a device that may be reachable by other people.

## Runtime Files

The firmware creates and updates these files on the microSD card:

- `/wifi.txt`: saved Wi-Fi credentials
- `/habnode.csv`: logged readings with UTC timestamps

Do not commit real `wifi.txt` or `habnode.csv` files to a public repository.

## Web Interface

When connected to Wi-Fi, HabNode starts a local web server on port 80. Open:

```text
http://habnode.local
```

If mDNS is unavailable on your network, use the IP address printed in the serial monitor.

The dashboard shows the latest reading, recent history, time-of-day temperature comparisons, and display timezone controls.
