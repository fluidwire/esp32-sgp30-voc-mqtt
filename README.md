# esp32-sgp30-voc-mqtt — measure eCO2 and TVOC with an SGP30 and publish to MQTT

IoT example by [Fluidwire](https://fluidwire.com/).

Sample sketch for an ESP32 dev board that reads a **Sensirion SGP30** metal-oxide gas sensor over I2C and publishes **eCO2 (ppm)** and **TVOC (ppb)** to an MQTT broker as a compact JSON message every 30 seconds.

The SGP30 is not a read-it-whenever sensor. Its on-chip baseline algorithm expects a measurement **once per second, continuously** — skip calls and the numbers drift. So this sketch measures at a strict 1 Hz cadence and publishes only every 30th sample, and it reads the algorithm baseline once an hour so you can save and restore it. That's the air-quality building block for smart-home, office-ventilation and indoor-comfort prototypes.

## What it does

Every second it calls `IAQmeasure()` (plus `IAQmeasureRaw()` for the raw H2 / ethanol counts), and every 30 seconds it publishes the latest values as one JSON payload to a single MQTT topic. The payload carries a `warm` flag that stays `0` for the first 15 seconds — during that window the sensor reports its init values (exactly 400 ppm eCO2 / 0 ppb TVOC), not real air data. Once an hour the sketch prints the algorithm baseline to serial. If the sensor isn't found it still emits a heartbeat so you can tell the node is alive.

## Required hardware

- 1x ESP32 dev board
- 1x SGP30 breakout (e.g. Adafruit SGP30, or a generic CJMCU-30 module)
- An MQTT broker (local Mosquitto, or a public test broker like `broker.hivemq.com`)
- A 2.4 GHz WiFi network

## Required libraries

Install via Library Manager:

- **PubSubClient** by Nick O'Leary
- **Adafruit SGP30 Sensor** by Adafruit
- **Adafruit BusIO** by Adafruit (dependency)

## Wiring (I2C)

| SGP30 pin | ESP32 pin |
|-----------|-----------|
| VIN       | 3V3       |
| GND       | GND       |
| SCL       | GPIO22    |
| SDA       | GPIO21    |

The SGP30 has a **fixed** I2C address of **0x58** — there's no address-select pin, so you can only put one on a bus without an I2C mux.

## Setup

1. Copy `config.h.example` → `config.h`. Fill in your WiFi + MQTT broker details.
2. Wire the SGP30 to the I2C pins above.
3. Flash. Open the Serial Monitor at **115200 baud**.

### Saving the baseline (optional, worth doing)

Let the node run continuously for about **12 hours**, then note the hourly `[sgp30] baseline ...` line. Uncomment the `sgp.setIAQBaseline(...)` call in `setup()` and paste those two values in. On the next boot the algorithm starts from a learned baseline instead of relearning from scratch.

## Expected serial output

```
[sgp30] found, serial 0x0 0x4B 0x8C2F
[wifi] connecting to my-network
....
[wifi] IP: 192.168.1.42
[mqtt] connecting... ok
[mqtt] {"eco2_ppm":400,"tvoc_ppb":0,"raw_h2":13521,"raw_eth":18344,"warm":0,"uptime_s":0}
[mqtt] {"eco2_ppm":412,"tvoc_ppb":7,"raw_h2":13498,"raw_eth":18322,"warm":1,"uptime_s":30}
[sgp30] baseline eCO2=0x8E68 TVOC=0x8F41
```

Subscribe from your machine to watch the data arrive:

```
mosquitto_sub -h broker.hivemq.com -t fluidwire/demo/sgp30
```

## Troubleshooting

- **`[sgp30] NOT FOUND`** — check the SDA/SCL wiring and that the module is powered from 3V3. The address is fixed at 0x58; run an I2C scanner if unsure.
- **`failed state=-2`** on MQTT — the broker host/port is wrong or unreachable. `-2` is a network/connection failure.
- **eCO2 pinned at exactly 400 and TVOC at 0** — that's the init value. It should move within ~15 s (`warm` flips to `1`). If it never moves, the sensor is not being read at 1 Hz — check that nothing in `loop()` blocks for longer than a second.
- **Readings drift upward over hours** — normal for a metal-oxide sensor that hasn't learned its baseline yet. Run it for 12 h and save the baseline (above).
- **Numbers swing wildly** — the SGP30 responds to alcohols, so hand sanitiser, solvents or a nearby drink will spike TVOC. That's the sensor working, not a fault.
- **eCO2 is not a real CO2 measurement** — it's *equivalent* CO2 inferred from VOC levels. For true CO2 use an NDIR sensor (see [esp32-scd41-co2-mqtt](https://github.com/fluidwire/esp32-scd41-co2-mqtt)).

## Security note

This sketch keeps your WiFi and MQTT credentials in `config.h`, which is `.gitignore`'d — it never gets committed. Only `config.h.example` ships in the repo. Never hardcode real SSID/password into the `.ino`. For a public broker, anyone subscribed to your topic can see the data; use a private broker with `MQTT_USER`/`MQTT_PASSWORD` (and TLS — see [esp32-mqtt-tls-secure](https://github.com/fluidwire/esp32-mqtt-tls-secure)) for anything sensitive.

## License

MIT — see [LICENSE](LICENSE).

## Got stuck?

Drop by [fluidwire.com](https://fluidwire.com/) — happy to help.
