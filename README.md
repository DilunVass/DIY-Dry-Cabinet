# DIY-Dry-Cabinet

# Dry Cabinet Controller (ESP32)

An ESP32 sketch that controls a Peltier dehumidifier for a dry cabinet. It reads humidity and temperature from an AM2320 sensor, cycles the Peltier on and off, and serves a web page where you can watch live readings and change the settings over WiFi.

## Features

- Live humidity and temperature readings
- Two control modes with their own run and rest times:
  - **DRY**: humidity is above the target
  - **HOLD**: target humidity reached
- Web page for changing the target RH and run/rest times (no re-upload needed)
- Settings saved in flash, so they survive reboots and power cuts
- Fail-safe: if the sensor fails 5 reads in a row, the Peltier is switched off
- WiFi runs in the background. If the router goes down, the cabinet keeps running on the saved settings and reconnects every 15 seconds

## Hardware

| Part | Notes |
|---|---|
| ESP32 dev board (classic ESP32) | 2.4 GHz WiFi only |
| AM2320 sensor | I2C, address 0x5C |
| Peltier driver module ("KANG") | Switched by one GPIO pin |
| 2 x 4.7k resistors | I2C pull-ups (SDA and SCL to 3.3V), needed for a bare AM2320 |
| 330 ohm resistor | In series with the signal pin to the driver |

### Wiring

| Signal | ESP32 pin |
|---|---|
| Sensor SDA | GPIO21 |
| Sensor SCL | GPIO22 |
| Sensor VDD | 3.3V |
| Sensor GND | GND |
| Peltier signal | GPIO25 (through 330 ohm) |

**AM2320 pin order.** Hold the sensor with the mesh side facing you and the pins pointing down. Left to right: **VDD, SDA, GND, SCL**. GND is pin 3, not pin 4. Wiring it in the wrong order can overheat the sensor and make the ESP32 reboot.

Do not use GPIO6-11 (internal flash), GPIO34-39 (input only), or the strapping pins GPIO0, 2, 12, 15 for the Peltier signal.

## Software setup

1. Install the Arduino IDE and add ESP32 support (Boards Manager: "esp32 by Espressif").
2. Install the library **Adafruit AM2320 sensor library** (it also asks for Adafruit BusIO and Adafruit Unified Sensor).
3. Select **Tools > Board > ESP32 Dev Module**.
4. Open the sketch and edit the WiFi details at the top:

   ```cpp
   const char* WIFI_SSID = "YOUR_WIFI_NAME";
   const char* WIFI_PASS = "YOUR_WIFI_PASSWORD";
   ```

5. Check `ACTIVE_LOW` for your driver module:
   - `false`: the module turns the Peltier on when the pin is HIGH
   - `true`: the module turns the Peltier on when the pin is LOW
6. Upload over USB, then open the Serial Monitor at **115200** baud.

## Using the web page

After WiFi connects, the Serial Monitor prints the IP address:

```
WiFi connected. Open http://192.168.x.x
Also: http://drycab.local
```

Open either address in a browser on the same network. (`drycab.local` works on most phones and Windows 10+, but not always on Android. The IP address always works.)

The page shows:

- Current humidity and temperature
- Current mode (DRY or HOLD), Peltier state (WORK or REST), and seconds left in the phase
- Sensor status (OK or FAILED)
- A settings table: target RH, and run/rest minutes for DRY and HOLD mode

Press **Save** to apply. Changes take effect immediately, including the phase already running, and are stored in flash.

## Settings

| Setting | Default | Allowed range |
|---|---|---|
| Target RH | 10 % | 1 - 90 |
| DRY run time | 3 min | 0.5 - 120 |
| DRY rest time | 1 min | 0 - 60 |
| HOLD run time | 2 min | 0.5 - 120 |
| HOLD rest time | 1 min | 0 - 60 |

- A rest time of **0** keeps the Peltier running non-stop in that mode.
- Mode switching uses a 2 % hysteresis: HOLD starts when RH drops to the target or below, and DRY resumes when RH rises above target + 2 %.

## Serial output

One line every 3 seconds:

```
RH: 59.4 %  Target: 10.0  Temp: 29.5 C  Mode: DRY  Peltier: REST  left: 36 s
```

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| `Sensor read failed`, RH is `nan` | Wrong pin order, missing pull-ups, or loose wires. Run an I2C scanner: the AM2320 should appear at 0x5C |
| ESP32 reboots repeatedly, `flash read err` or `csum err` in the log | Power problem or short. Unplug everything except USB, try another cable and port, then reconnect parts one at a time |
| Upload fails with "Serial data stream stopped" | Set **Tools > Upload Speed** to 115200, use a short data cable, hold BOOT while connecting |
| Garbage characters in the Serial Monitor | Set the monitor to 115200 baud |
| Cannot reach the web page | Check that the ESP32 is on 2.4 GHz WiFi, on the same network as your device, and use the IP from the Serial Monitor |
| Humidity drops slowly or stalls | Lengthen the DRY run time or set rest to 0. Make sure the Peltier hot side has a good heatsink and fan, and that the cabinet is sealed |
| Settings reset to defaults | Changing the partition scheme or erasing flash clears saved settings |

## Safety notes

- The web page has **no password**. Keep the ESP32 on your home network and do not forward its port to the internet.
- A Peltier can overheat without good hot-side cooling. Raise run times step by step and check the heatsink temperature.
- The Peltier is switched off at boot and when the sensor fails, so it will not run blind.

## Possible additions

- OTA (WiFi) code upload with `ArduinoOTA`
- Reporting readings to Google Home (Matter needs a Google hub and a large partition; Sinric Pro or ntfy are lighter options)