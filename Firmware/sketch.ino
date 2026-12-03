
#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>

// =====================================================
// 1. PIN ASSIGNMENTS
// =====================================================

const uint8_t PIN_TEMPERATURE = 34;
const uint8_t PIN_BATTERY = 35;
const uint8_t PIN_RPM = 32;

const uint8_t PIN_GREEN_LED = 25;
const uint8_t PIN_RED_LED = 26;

const float ADC_MAX = 4095.0f;

// =====================================================
// 2. SIMULATION CONFIGURATION
// =====================================================

// true = automatic test scenarios
// false = manual potentiometer control

const bool AUTO_SIMULATION = true;

// Each scenario lasts 30 seconds.
const unsigned long SCENARIO_DURATION_MS = 30000UL;

// Enable gradual transitions between scenarios.
const bool SMOOTH_TRANSITIONS = true;

// Transition between readings over 5 seconds.
const unsigned long TRANSITION_MS = 5000UL;

// =====================================================
// 3. TIMING CONFIGURATION
// =====================================================

const unsigned long SAMPLE_INTERVAL_MS = 1000UL;
const unsigned long DISPLAY_INTERVAL_MS = 5000UL;

const bool FAST_DEMO = true;

const unsigned long DEMO_SUMMARY_INTERVAL_MS = 30000UL;
const unsigned long REAL_SUMMARY_INTERVAL_MS = 1800000UL;

const unsigned long SUMMARY_INTERVAL_MS =
    FAST_DEMO ? DEMO_SUMMARY_INTERVAL_MS
              : REAL_SUMMARY_INTERVAL_MS;

// =====================================================
// 4. WARNING THRESHOLDS
// =====================================================

const float TEMP_SIM_MAX_C = 150.0f;

const float TEMP_HIGH_C = 105.0f;
const float BATTERY_LOW_V = 12.0f;
const float RPM_HIGH = 2700.0f;

const uint8_t FLAG_TEMP = 1;
const uint8_t FLAG_BATTERY = 2;
const uint8_t FLAG_RPM = 4;

// =====================================================
// 5. WIFI AND MQTT CONFIGURATION
// =====================================================

const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASSWORD = "";

// Keep the broker that currently works for you.
const char* MQTT_SERVER = "broker.hivemq.com";
const int MQTT_PORT = 1883;

#define MQTT_PREFIX "vten/tractor-demo-7826"

const char* TOPIC_DATA = MQTT_PREFIX "/data";
const char* TOPIC_EVENT = MQTT_PREFIX "/event";
const char* TOPIC_SUMMARY = MQTT_PREFIX "/summary";

WiFiClient espClient;
PubSubClient mqtt(espClient);

unsigned long lastMQTTAttempt = 0;
unsigned long lastWiFiAttempt = 0;

const unsigned long MQTT_RETRY_MS = 5000UL;
const unsigned long WIFI_RETRY_MS = 15000UL;

bool wifiWasConnected = false;

// =====================================================
// 6. SENSOR DATA STRUCTURE
// =====================================================

struct Reading {
  float temperatureC;
  float batteryV;
  float rpm;
};

Reading lastReading = {85.0f, 13.4f, 1800.0f};

// =====================================================
// 7. AUTOMATIC TEST SCENARIOS
// =====================================================

struct Scenario {
  const char* name;
  Reading values;
};

const Scenario scenarios[] = {

  {
    "Normal Operation",
    {85.0f, 13.4f, 1800.0f}
  },

  {
    "Increasing Engine Load",
    {95.0f, 13.1f, 2500.0f}
  },

  {
    "Engine Overheating",
    {120.0f, 13.4f, 2000.0f}
  },

  {
    "Temperature Recovery",
    {85.0f, 13.4f, 1800.0f}
  },

  {
    "Low Battery Voltage",
    {85.0f, 10.8f, 1800.0f}
  },

  {
    "Battery Recovery",
    {85.0f, 13.4f, 1800.0f}
  },

  {
    "Engine Overspeed",
    {90.0f, 13.4f, 2900.0f}
  },

  {
    "Multiple Faults",
    {125.0f, 10.5f, 2950.0f}
  },

  {
    "System Recovery",
    {85.0f, 13.4f, 1800.0f}
  },

  {
    "Engine Idle",
    {65.0f, 13.2f, 800.0f}
  }
};

const uint8_t SCENARIO_COUNT =
    sizeof(scenarios) / sizeof(scenarios[0]);

uint8_t currentScenario = 0;

unsigned long scenarioStartMs = 0;

Reading transitionStart = {
  85.0f,
  13.4f,
  1800.0f
};

uint32_t scenarioCycles = 0;

// =====================================================
// 8. STATISTICAL CALCULATIONS
// =====================================================

struct Statistics {

  float sum;
  float minimum;
  float maximum;

  uint16_t count;

  void reset() {

    sum = 0;
    minimum = 0;
    maximum = 0;
    count = 0;
  }

  void add(float value) {

    if (count == 0 || value < minimum) {
      minimum = value;
    }

    if (count == 0 || value > maximum) {
      maximum = value;
    }

    sum += value;
    count++;
  }

  float average() const {

    return count ? sum / count : 0.0f;
  }
};

Statistics temperatureStats;
Statistics batteryStats;
Statistics rpmStats;

unsigned long lastSampleMs = 0;
unsigned long lastDisplayMs = 0;
unsigned long windowStartMs = 0;

uint32_t sequenceNumber = 0;

uint8_t currentWarnings = 0;
uint8_t windowWarnings = 0;

// =====================================================
// 9. SUMMARY RING BUFFER
// =====================================================

const uint8_t SUMMARY_BUFFER_SIZE = 16;

struct SummaryRecord {
  char payload[640];
};

SummaryRecord summaryBuffer[SUMMARY_BUFFER_SIZE];

uint8_t bufferHead = 0;
uint8_t bufferCount = 0;

uint32_t overwrittenSummaries = 0;

void storeSummary(const char* payload) {

  if (bufferCount == SUMMARY_BUFFER_SIZE) {

    bufferHead =
        (bufferHead + 1) % SUMMARY_BUFFER_SIZE;

    bufferCount--;
    overwrittenSummaries++;

    Serial.println(
        "WARNING: Oldest pending summary overwritten"
    );
  }

  uint8_t index =
      (bufferHead + bufferCount) % SUMMARY_BUFFER_SIZE;

  snprintf(
      summaryBuffer[index].payload,
      sizeof(summaryBuffer[index].payload),
      "%s",
      payload
  );

  bufferCount++;
}

void sendPendingSummaries() {

  if (!mqtt.connected() || bufferCount == 0) {
    return;
  }

  if (mqtt.publish(
          TOPIC_SUMMARY,
          summaryBuffer[bufferHead].payload)) {

    Serial.println("MQTT: Summary transmitted");

    bufferHead =
        (bufferHead + 1) % SUMMARY_BUFFER_SIZE;

    bufferCount--;
  }
}

// =====================================================
// 10. WIFI CONNECTION
// =====================================================

void setupWiFi() {

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);

  Serial.println("Connecting to Wokwi WiFi...");

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD, 6);

  unsigned long startTime = millis();

  while (WiFi.status() != WL_CONNECTED &&
         millis() - startTime < 15000UL) {

    delay(250);
    Serial.print(".");
  }

  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {

    wifiWasConnected = true;

    Serial.println("WiFi connected successfully!");

    Serial.print("IP address: ");
    Serial.println(WiFi.localIP());

  } else {

    wifiWasConnected = false;

    Serial.println("WiFi connection failed!");

    Serial.print("WiFi status: ");
    Serial.println(WiFi.status());

    Serial.println(
        "Simulation will continue offline."
    );
  }

  lastWiFiAttempt = millis();
}

// =====================================================
// 11. WIFI RECONNECTION
// =====================================================

void maintainWiFi(unsigned long now) {

  if (WiFi.status() == WL_CONNECTED) {

    if (!wifiWasConnected) {
      Serial.println("WiFi connection restored!");
    }

    wifiWasConnected = true;
    return;
  }

  if (wifiWasConnected) {

    Serial.println("WARNING: WiFi connection lost");

    wifiWasConnected = false;
    mqtt.disconnect();
  }

  if (now - lastWiFiAttempt >= WIFI_RETRY_MS) {

    lastWiFiAttempt = now;

    Serial.println("Retrying WiFi connection...");

    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD, 6);
  }
}

// =====================================================
// 12. MQTT CONNECTION
// =====================================================

void maintainMQTT(unsigned long now) {

  if (WiFi.status() != WL_CONNECTED) {
    return;
  }

  if (mqtt.connected()) {

    mqtt.loop();
    return;
  }

  if (now - lastMQTTAttempt < MQTT_RETRY_MS) {
    return;
  }

  lastMQTTAttempt = now;

  char clientID[40];

  snprintf(
      clientID,
      sizeof(clientID),
      "VTEN-%08lX-%08lX",
      (unsigned long)ESP.getEfuseMac(),
      (unsigned long)esp_random()
  );

  Serial.println("Connecting to MQTT broker...");

  if (mqtt.connect(clientID)) {

    Serial.println("MQTT connected!");

    Serial.print("Broker: ");
    Serial.println(MQTT_SERVER);

  } else {

    Serial.print("MQTT connection failed. State: ");
    Serial.println(mqtt.state());
  }
}

void publishMessage(
    const char* topic,
    const char* payload) {

  Serial.print(topic);
  Serial.print(" : ");
  Serial.println(payload);

  if (mqtt.connected()) {

    if (!mqtt.publish(topic, payload)) {
      Serial.println("MQTT publish failed");
    }
  }
}

// =====================================================
// 13. SCENARIO CONTROL
// =====================================================

const char* getScenarioName() {

  if (!AUTO_SIMULATION) {
    return "Manual Potentiometer Control";
  }

  return scenarios[currentScenario].name;
}

void updateScenario(unsigned long now) {

  if (!AUTO_SIMULATION) {
    return;
  }

  if (now - scenarioStartMs >=
      SCENARIO_DURATION_MS) {

    // Remember the previous sensor readings.
    transitionStart = lastReading;

    // Advance to the next scenario.
    currentScenario++;

    // Restart after the final scenario.
    if (currentScenario >= SCENARIO_COUNT) {

      currentScenario = 0;
      scenarioCycles++;
    }

    scenarioStartMs = now;

    Serial.println();
    Serial.println("==============================");

    Serial.print("NEW SCENARIO: ");
    Serial.println(getScenarioName());

    Serial.print("Scenario number: ");
    Serial.println(currentScenario + 1);

    Serial.println("==============================");
  }
}

// =====================================================
// 14. SENSOR SAMPLING
// =====================================================

Reading sampleSensors(unsigned long now) {

  Reading r;

  // -----------------------------------------------
  // AUTOMATIC SIMULATION MODE
  // -----------------------------------------------

  if (AUTO_SIMULATION) {

    Reading target =
        scenarios[currentScenario].values;

    float progress = 1.0f;

    if (SMOOTH_TRANSITIONS) {

      unsigned long elapsed =
          now - scenarioStartMs;

      progress =
          (float)elapsed / TRANSITION_MS;

      if (progress > 1.0f) {
        progress = 1.0f;
      }
    }

    // Gradually move toward the target readings.
    r.temperatureC =
        transitionStart.temperatureC +
        (target.temperatureC -
         transitionStart.temperatureC) * progress;

    r.batteryV =
        transitionStart.batteryV +
        (target.batteryV -
         transitionStart.batteryV) * progress;

    r.rpm =
        transitionStart.rpm +
        (target.rpm -
         transitionStart.rpm) * progress;

    return r;
  }

  // -----------------------------------------------
  // MANUAL POTENTIOMETER MODE
  // -----------------------------------------------

  r.temperatureC =
      analogRead(PIN_TEMPERATURE) *
      (TEMP_SIM_MAX_C / ADC_MAX);

  r.batteryV =
      10.0f +
      analogRead(PIN_BATTERY) *
      (6.0f / ADC_MAX);

  r.rpm =
      analogRead(PIN_RPM) *
      (3000.0f / ADC_MAX);

  return r;
}

// =====================================================
// 15. WARNING DETECTION
// =====================================================

uint8_t calculateWarnings(const Reading& r) {

  uint8_t bits = 0;

  if (r.temperatureC > TEMP_HIGH_C) {
    bits |= FLAG_TEMP;
  }

  if (r.batteryV < BATTERY_LOW_V) {
    bits |= FLAG_BATTERY;
  }

  if (r.rpm > RPM_HIGH) {
    bits |= FLAG_RPM;
  }

  return bits;
}

void warningText(
    uint8_t warnings,
    char* text,
    size_t size) {

  if (warnings == 0) {

    snprintf(text, size, "NORMAL");
    return;
  }

  snprintf(
      text,
      size,
      "%s%s%s%s%s",

      (warnings & FLAG_TEMP)
          ? "TEMP_HIGH" : "",

      ((warnings & FLAG_TEMP) &&
       (warnings & FLAG_BATTERY))
          ? "|" : "",

      (warnings & FLAG_BATTERY)
          ? "BATTERY_LOW" : "",

      ((warnings & (FLAG_TEMP | FLAG_BATTERY)) &&
       (warnings & FLAG_RPM))
          ? "|" : "",

      (warnings & FLAG_RPM)
          ? "RPM_HIGH" : ""
  );
}

// =====================================================
// 16. MQTT EVENT MESSAGES
// =====================================================

void outputEvent(
    unsigned long timestamp,
    const char* sensor,
    bool entering,
    float value) {

  char payload[384];

  snprintf(
      payload,
      sizeof(payload),

      "{"
        "\"sequence\":%lu,"
        "\"timestamp_ms\":%lu,"
        "\"scenario\":\"%s\","
        "\"sensor\":\"%s\","
        "\"event\":\"%s\","
        "\"value\":%.2f"
      "}",

      (unsigned long)++sequenceNumber,
      timestamp,
      getScenarioName(),
      sensor,
      entering ? "ENTER" : "CLEAR",
      value
  );

  publishMessage(TOPIC_EVENT, payload);
}

void updateWarnings(
    unsigned long timestamp,
    const Reading& r) {

  uint8_t nextWarnings = calculateWarnings(r);

  uint8_t changed =
      nextWarnings ^ currentWarnings;

  if (changed & FLAG_TEMP) {

    outputEvent(
        timestamp,
        "TEMP",
        (nextWarnings & FLAG_TEMP) != 0,
        r.temperatureC
    );
  }

  if (changed & FLAG_BATTERY) {

    outputEvent(
        timestamp,
        "BATTERY",
        (nextWarnings & FLAG_BATTERY) != 0,
        r.batteryV
    );
  }

  if (changed & FLAG_RPM) {

    outputEvent(
        timestamp,
        "RPM",
        (nextWarnings & FLAG_RPM) != 0,
        r.rpm
    );
  }

  currentWarnings = nextWarnings;

  // Record all warnings detected during the window.
  windowWarnings |= currentWarnings;

  digitalWrite(
      PIN_GREEN_LED,
      currentWarnings == 0 ? HIGH : LOW
  );

  digitalWrite(
      PIN_RED_LED,
      currentWarnings != 0 ? HIGH : LOW
  );
}

// =====================================================
// 17. MQTT LIVE DATA
// =====================================================

void outputData(unsigned long timestamp) {

  char payload[640];
  char warnings[64];

  warningText(
      currentWarnings,
      warnings,
      sizeof(warnings)
  );

  unsigned long remainingSeconds = 0;

  if (AUTO_SIMULATION) {

    unsigned long elapsed =
        timestamp - scenarioStartMs;

    if (elapsed < SCENARIO_DURATION_MS) {

      remainingSeconds =
          (SCENARIO_DURATION_MS - elapsed + 999) / 1000;
    }
  }

  snprintf(
      payload,
      sizeof(payload),

      "{"
        "\"sequence\":%lu,"
        "\"timestamp_ms\":%lu,"
        "\"temperature\":%.1f,"
        "\"battery\":%.2f,"
        "\"rpm\":%.0f,"
        "\"warning_flags\":%u,"
        "\"warnings\":\"%s\","
        "\"status\":\"%s\","
        "\"mode\":\"%s\","
        "\"scenario\":\"%s\","
        "\"scenario_number\":%u,"
        "\"scenario_remaining_s\":%lu,"
        "\"scenario_cycles\":%lu,"
        "\"pending_summaries\":%u,"
        "\"overwritten_summaries\":%lu"
      "}",

      (unsigned long)++sequenceNumber,
      timestamp,

      lastReading.temperatureC,
      lastReading.batteryV,
      lastReading.rpm,

      (unsigned int)currentWarnings,
      warnings,

      currentWarnings == 0 ? "NORMAL" : "WARNING",

      AUTO_SIMULATION ? "AUTOMATIC" : "MANUAL",

      getScenarioName(),

      AUTO_SIMULATION
          ? (unsigned int)(currentScenario + 1)
          : 0U,

      remainingSeconds,

      (unsigned long)scenarioCycles,

      (unsigned int)bufferCount,

      (unsigned long)overwrittenSummaries
  );

  publishMessage(TOPIC_DATA, payload);
}

// =====================================================
// 18. MQTT SUMMARY MESSAGES
// =====================================================

void outputSummary(unsigned long timestamp) {

  if (temperatureStats.count == 0) {
    return;
  }

  char payload[640];
  char summaryWarnings[64];

  warningText(
      windowWarnings,
      summaryWarnings,
      sizeof(summaryWarnings)
  );

  snprintf(
      payload,
      sizeof(payload),

      "{"
        "\"sequence\":%lu,"
        "\"start_ms\":%lu,"
        "\"end_ms\":%lu,"
        "\"samples\":%u,"
        "\"scenario\":\"%s\","
        "\"warnings\":\"%s\","

        "\"Tavg\":%.1f,"
        "\"Tmin\":%.1f,"
        "\"Tmax\":%.1f,"

        "\"Vavg\":%.2f,"
        "\"Vmin\":%.2f,"
        "\"Vmax\":%.2f,"

        "\"Ravg\":%.0f,"
        "\"Rmin\":%.0f,"
        "\"Rmax\":%.0f"
      "}",

      (unsigned long)++sequenceNumber,

      windowStartMs,
      timestamp,

      (unsigned int)temperatureStats.count,

      getScenarioName(),
      summaryWarnings,

      temperatureStats.average(),
      temperatureStats.minimum,
      temperatureStats.maximum,

      batteryStats.average(),
      batteryStats.minimum,
      batteryStats.maximum,

      rpmStats.average(),
      rpmStats.minimum,
      rpmStats.maximum
  );

  Serial.println();
  Serial.println("========== SUMMARY ==========");
  Serial.println(payload);
  Serial.println("=============================");

  storeSummary(payload);

  temperatureStats.reset();
  batteryStats.reset();
  rpmStats.reset();

  windowWarnings = 0;

  windowStartMs = timestamp;
}

// =====================================================
// 19. SETUP
// =====================================================

void setup() {

  Serial.begin(115200);

  pinMode(PIN_GREEN_LED, OUTPUT);
  pinMode(PIN_RED_LED, OUTPUT);

  digitalWrite(PIN_GREEN_LED, LOW);
  digitalWrite(PIN_RED_LED, LOW);

  analogReadResolution(12);

  temperatureStats.reset();
  batteryStats.reset();
  rpmStats.reset();

  mqtt.setServer(MQTT_SERVER, MQTT_PORT);

  mqtt.setBufferSize(1024);
  mqtt.setSocketTimeout(10);
  mqtt.setKeepAlive(30);

  Serial.println();
  Serial.println("==============================");
  Serial.println("ESP32 TRACTOR TELEMETRY SYSTEM");
  Serial.println("==============================");

  Serial.print("Simulation mode: ");

  if (AUTO_SIMULATION) {

    Serial.println("AUTOMATIC");

    Serial.print("Number of scenarios: ");
    Serial.println(SCENARIO_COUNT);

  } else {

    Serial.println("MANUAL");
  }

  Serial.println("Sampling interval: 1 second");
  Serial.println("MQTT interval: 5 seconds");

  setupWiFi();

  unsigned long now = millis();

  lastSampleMs = now;
  lastDisplayMs = now;
  windowStartMs = now;
  scenarioStartMs = now;

  Serial.print("Starting scenario: ");
  Serial.println(getScenarioName());
}

// =====================================================
// 20. MAIN LOOP
// =====================================================

void loop() {

  unsigned long now = millis();

  // Complete the current summary window before
  // switching to the next scenario.

  if (now - windowStartMs >= SUMMARY_INTERVAL_MS) {

    outputSummary(now);
  }

  // Automatically advance the test scenarios.

  updateScenario(now);

  // Sample the current sensor values.

  if (now - lastSampleMs >= SAMPLE_INTERVAL_MS) {

    lastSampleMs = now;

    lastReading = sampleSensors(now);

    temperatureStats.add(
        lastReading.temperatureC
    );

    batteryStats.add(
        lastReading.batteryV
    );

    rpmStats.add(
        lastReading.rpm
    );

    updateWarnings(now, lastReading);
  }

  // Publish live telemetry to the dashboard.

  if (now - lastDisplayMs >= DISPLAY_INTERVAL_MS) {

    lastDisplayMs = now;

    outputData(now);
  }

  // Maintain network connections.

  maintainWiFi(millis());
  maintainMQTT(millis());

  // Send pending diagnostic summaries.

  sendPendingSummaries();

  delay(1);
}
