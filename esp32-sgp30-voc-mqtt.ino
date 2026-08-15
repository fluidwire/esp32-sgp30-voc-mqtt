/*
 * ESP32 SGP30 VOC / eCO2 Air-Quality MQTT Publisher
 * -------------------------------------------------
 * Reads a Sensirion SGP30 metal-oxide gas sensor over I2C and publishes
 * eCO2 (ppm) and TVOC (ppb) to an MQTT broker as a compact JSON payload
 * every 30 seconds.
 *
 * The SGP30 is not a "read it whenever you like" sensor. Its on-chip
 * baseline compensation algorithm expects IAQmeasure() to be called once
 * per second, forever -- skip calls and the eCO2/TVOC values drift. So the
 * loop below measures at a strict 1 Hz cadence and publishes only every
 * 30th sample. It also reads the algorithm baseline once an hour: after the
 * sensor has been running ~12 hours you can save those two numbers and
 * restore them with setIAQBaseline() on boot, which skips the long warm-up
 * on the next power cycle.
 *
 * Fresh out of reset the sensor reports exactly 400 ppm eCO2 / 0 ppb TVOC
 * for the first ~15 seconds. That is the init value, not a reading.
 *
 * Required libraries (install via Library Manager):
 *   - "PubSubClient" by Nick O'Leary
 *   - "Adafruit SGP30 Sensor" by Adafruit
 *   - "Adafruit BusIO" by Adafruit (dependency)
 *
 * Wiring (I2C):
 *   SGP30 VIN -> ESP32 3V3
 *   SGP30 GND -> ESP32 GND
 *   SGP30 SCL -> ESP32 GPIO22 (SCL)
 *   SGP30 SDA -> ESP32 GPIO21 (SDA)
 *
 *   Fixed I2C address 0x58 (not selectable).
 *
 * Setup:
 *   1. Copy config.h.example to config.h
 *   2. Fill in WiFi + MQTT broker details.
 *   3. Flash. Open Serial Monitor at 115200.
 *
 * Sample MQTT payload:
 *   {"eco2_ppm":412,"tvoc_ppb":7,"raw_h2":13521,"raw_eth":18344,"warm":1,"uptime_s":120}
 *
 * (c) 2026 Fluidwire. Released under the MIT License.
 * https://github.com/fluidwire
 */

#include <WiFi.h>
#include <Wire.h>
#include <PubSubClient.h>
#include <Adafruit_SGP30.h>
#include "config.h"

// The SGP30 algorithm requires a measurement exactly once per second.
const uint32_t MEASURE_INTERVAL_MS  = 1000UL;
const uint32_t PUBLISH_INTERVAL_MS  = 30UL * 1000UL;
const uint32_t BASELINE_INTERVAL_MS = 60UL * 60UL * 1000UL;  // 1 hour
// Readings before this are still the sensor's init values, not real air data.
const uint32_t WARMUP_MS            = 15UL * 1000UL;

WiFiClient    wifiClient;
PubSubClient  mqtt(wifiClient);
Adafruit_SGP30 sgp;

bool haveSGP = false;

void connectWiFi() {
  Serial.print(F("[wifi] connecting to "));
  Serial.println(WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print('.');
  }
  Serial.println();
  Serial.print(F("[wifi] IP: "));
  Serial.println(WiFi.localIP());
}

void connectMQTT() {
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  while (!mqtt.connected()) {
    Serial.print(F("[mqtt] connecting... "));
    bool ok = strlen(MQTT_USER) > 0
      ? mqtt.connect(MQTT_CLIENT_ID, MQTT_USER, MQTT_PASSWORD)
      : mqtt.connect(MQTT_CLIENT_ID);
    if (ok) {
      Serial.println(F("ok"));
    } else {
      Serial.print(F("failed state="));
      Serial.println(mqtt.state());
      delay(2000);
    }
  }
}

// Print the on-chip baseline. Note these down after ~12 h of continuous
// running and feed them to sgp.setIAQBaseline(eco2, tvoc) in setup() to
// skip the warm-up on later boots.
void reportBaseline() {
  uint16_t eco2Base = 0, tvocBase = 0;
  if (sgp.getIAQBaseline(&eco2Base, &tvocBase)) {
    Serial.print(F("[sgp30] baseline eCO2=0x"));
    Serial.print(eco2Base, HEX);
    Serial.print(F(" TVOC=0x"));
    Serial.println(tvocBase, HEX);
  } else {
    Serial.println(F("[sgp30] baseline read failed"));
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);

  Wire.begin();

  haveSGP = sgp.begin();
  if (haveSGP) {
    Serial.print(F("[sgp30] found, serial 0x"));
    Serial.print(sgp.serialnumber[0], HEX);
    Serial.print(sgp.serialnumber[1], HEX);
    Serial.println(sgp.serialnumber[2], HEX);
    // If you have saved baseline values from a previous run, restore them
    // here instead of waiting ~12 h for the algorithm to re-learn:
    //   sgp.setIAQBaseline(0x8E68, 0x8F41);  // eCO2, TVOC
  } else {
    Serial.println(F("[sgp30] NOT FOUND -- check wiring (addr 0x58)"));
  }

  connectWiFi();
}

void loop() {
  static uint32_t lastMeasure  = 0;
  static uint32_t lastPublish  = 0;
  static uint32_t lastBaseline = 0;
  static uint16_t eco2 = 0, tvoc = 0, rawH2 = 0, rawEth = 0;

  if (!mqtt.connected()) connectMQTT();
  mqtt.loop();

  uint32_t now = millis();

  // --- strict 1 Hz measurement: the algorithm depends on it ---------------
  if (haveSGP && (now - lastMeasure >= MEASURE_INTERVAL_MS || lastMeasure == 0)) {
    lastMeasure = now;
    if (sgp.IAQmeasure()) {
      eco2 = sgp.eCO2;
      tvoc = sgp.TVOC;
    } else {
      Serial.println(F("[sgp30] IAQmeasure failed"));
    }
    // Raw H2 / ethanol counts are handy for debugging a suspect module.
    if (sgp.IAQmeasureRaw()) {
      rawH2  = sgp.rawH2;
      rawEth = sgp.rawEthanol;
    }
  }

  // --- hourly baseline report --------------------------------------------
  if (haveSGP && now - lastBaseline >= BASELINE_INTERVAL_MS) {
    lastBaseline = now;
    reportBaseline();
  }

  // --- publish ------------------------------------------------------------
  if (now - lastPublish >= PUBLISH_INTERVAL_MS || lastPublish == 0) {
    char buf[160];
    if (haveSGP) {
      int warm = (now >= WARMUP_MS) ? 1 : 0;
      snprintf(buf, sizeof(buf),
               "{\"eco2_ppm\":%u,\"tvoc_ppb\":%u,\"raw_h2\":%u,\"raw_eth\":%u,"
               "\"warm\":%d,\"uptime_s\":%lu}",
               (unsigned)eco2, (unsigned)tvoc, (unsigned)rawH2, (unsigned)rawEth,
               warm, (unsigned long)(now / 1000UL));
    } else {
      // Sensor missing -- still emit a heartbeat.
      snprintf(buf, sizeof(buf),
               "{\"error\":\"sgp30_not_found\",\"uptime_s\":%lu}",
               (unsigned long)(now / 1000UL));
    }

    Serial.print(F("[mqtt] "));
    Serial.println(buf);
    mqtt.publish(MQTT_TOPIC, buf);

    lastPublish = now;
  }

  delay(10);
}
