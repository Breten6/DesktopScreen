# DesktopScreenLearn

ESP32 firmware for a 200 × 200 monochrome e-paper desktop display, built with ESP-IDF 4.4.8. It uses a text-only English interface with custom bitmap glyphs and a browser-based Wi-Fi setup form.

## What to demonstrate

1. Boot the device. With no saved network, the e-paper display shows the setup hotspot name, password, and local configuration URL.
2. Tap the display to open the menu without Wi-Fi, or join the setup hotspot and submit home Wi-Fi credentials in the browser. A successful connection on the startup setup page opens the clock. Connecting in the background leaves the selected page alone.
3. Open **Clock**, **Weather**, **Words**, or **Pomodoro**. Clock uses SNTP and Eastern time. Weather shows the selected city's current conditions, temperature, and humidity. Words shows French spelling, IPA, and an English meaning. Pomodoro supports pause, reset, and buzzer alerts.
4. Reboot and check that the device reconnects with the last Wi-Fi configuration saved after receiving an IP address.

## Device settings

Join the setup hotspot, open the URL shown on the display, and choose **Device settings**. The device stores settings in NVS:

- **Pomodoro** has 5, 10, 15, or 20 minute focus and break intervals and 1 to 4 rounds. The defaults are 20 minutes of focus, 5 minutes of rest, and 3 rounds. Changes apply to a new session.
- **Weather** defaults to **Auto (IP)** when no city has been saved. The device uses [IPWhois](https://ipwhois.io/documentation) to estimate a city from its public IP address, then requests weather from [Open-Meteo](https://open-meteo.com/). Select Ottawa, Toronto, Guangzhou, Shenzhen, Shanghai, or Beijing in **Device settings** if the estimate is inaccurate.

### French word cards

Open **Word cards** on the setup homepage, paste UTF-8 CSV, and select **Import CSV**. Each line contains one word, its pronunciation, and its English meaning. The header is optional. Enclose meanings that contain commas in double quotes and double any literal quotes inside quoted fields.

```csv
word,pronounciation,meaning
bonjour,/bɔ̃.ʒuʁ/,"hello, good morning"
été,/e.te/,"summer, been"
```

The firmware includes 97 French cards in lesson order. The deck holds up to 160 cards, and imports update matching spellings or append new cards. If a row is invalid, the page reports its line number and leaves the deck as it was. Imports are stored in the SPIFFS partition and survive reboots. On the e-paper display, open **Words** and tap **Next** or swipe left to review the deck.

The clock and timer use byte-aligned partial refreshes for changes on the same page. The Pomodoro display updates when the remaining second changes. If a refresh takes longer than one second, the next update shows the current countdown rather than replaying missed seconds. Page changes use a full refresh, and the display also receives a full refresh after five consecutive partial updates. Weather requests run in the background over HTTPS. The latest successful result for each city is stored in NVS, can be shown offline, and is treated as fresh for 15 minutes.

## Hardware and firmware

| Interface | ESP32 connections |
| --- | --- |
| Display SPI | MOSI GPIO26, SCLK GPIO25, CS GPIO27 |
| Display control | DC GPIO14, RST GPIO12, BUSY GPIO13 |
| FT6336 touch | SDA GPIO33, SCL GPIO32, RST GPIO5, INT GPIO4 |
| Buzzer | GPIO15 |

With ESP-IDF 4.4.8 active, use `idf.py build` to compile and `idf.py -p <serial-port> flash monitor` to flash and read the serial logs. The startup log prints the local setup URL. The example hotspot credentials are defined in the Wi-Fi setup module.

## Code map

- `main/app_main.c` draws the pages and handles touch navigation, clock updates, and timer state.
- `main/src/hal/ds_display.c` presents a completed framebuffer to the e-paper controller and handles reset, refresh, and sleep.
- `main/src/hal` also contains the GPIO, SPI, FT6336, and Wi-Fi provisioning code. Wi-Fi credentials are saved together in NVS after the station receives an IP.
- `main/src/ds_web_data.c` fetches weather over HTTPS and stores a separate cache for each city.
- `main/src/ds_preferences.c` validates and stores device settings in NVS.
- `main/src/ds_files.c` mounts SPIFFS and serves the file list, uploads, and downloads over the setup hotspot.

The complete firmware builds with ESP-IDF 4.4.8. Desktop checks exercise gestures, touch hit regions, setup address filtering, settings validation, and the display window and SPI byte counts for partial refreshes. On-device panel timing, touch orientation, Wi-Fi provisioning, and live service requests still need hardware validation.

## Hardware acceptance

1. With power off, verify the pin map, shared ground, and module supply requirements. On a classic ESP32, display reset uses GPIO12, a boot strapping pin. Check the board and display pull resistors if the ESP32 boots with the display disconnected but fails with it attached.
2. Flash the firmware and open the serial monitor at 115200 baud. On an unprovisioned device, check for the printed setup URL, a successful full refresh, and the English setup screen.
3. Keep home Wi-Fi unconfigured. Tap to open the menu. Check each tile, tap Back or swipe right, swipe left on Words, and hold the menu to reopen setup. Confirm the buzzer sounds on a tap.
4. Join the setup hotspot with a phone. Open the printed URL and use Open screen menu once. Reopen setup, submit a deliberately incorrect test password, and check that the device stays configurable. Submit the correct credentials, confirm the IP and save messages, and reboot to test automatic connection. If the phone reports no internet, keep it on the setup hotspot while making changes.
5. Wait for SNTP. Compare the clock with Eastern time and observe at least six consecutive minute changes. Confirm partial-refresh messages, a periodic full refresh, and readable digits with no persistent old segments.
6. In Device settings, change the weather city and choose a 5-minute focus interval, a 5-minute break, and two rounds. Reboot to verify the settings persist. Check the city name and data, pause and resume the timer, then allow it to transition through a break and finish. Check the alert and Reset action.
7. Load weather for a city, then disconnect the router or reboot offline. Open Weather and check that the last result is still visible and marked as cached. Reconnect and verify that Refresh updates it.

## Idle power and file storage

After 10 minutes without touch or browser activity, Wi-Fi stops outside the setup screen. The **Options** page can then enter ESP32 light sleep. The FT6336 interrupt on GPIO4 wakes it on contact, and a timer also wakes it to service the running Pomodoro, if any. Opening Wi-Fi Setup, Clock, or Weather, or requesting an online refresh, starts Wi-Fi again. The setup screen and active file transfers keep the radio available.

Join the setup hotspot, open the displayed URL, and select **Device files**. Upload files up to 256 KiB and download them by tapping their names. Uploads are published only after the complete file is written. An existing name is preserved, so choose a new name when uploading another version.

Flash the complete firmware when upgrading from the older single-app partition layout. The new layout keeps the NVS address and adds a 704 KiB SPIFFS partition. With the board connected, check the idle log, touch wake-up, radio restart, and file persistence after reboot.
