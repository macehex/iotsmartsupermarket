#include "device_config.h"

/*
 * Supermarket node - universal pub/sub firmware
 * ESP32 + FreeRTOS (Arduino framework) + MQTT + ThingSpeak HTTP POST
 *
 * One sketch, four device types. Change DEVICE_TYPE below (and nothing else
 * except the ThingSpeak key) to turn a Wokwi project into another node.
 *
 * Topic scheme (every node subscribes to its own topic AND all its ancestors):
 *   <BASE_TOPIC>/cmd      commands in   (e.g. 2023604p3supermarket/product/meats/cmd)
 *   <BASE_TOPIC>/status   status out    (retpppained, with last-will "online":false)
 *
 * Example for the beef tag (BASE_TOPIC = 20236043supermarket/product/meats/beef):
 *   subscribes to  .../product/meats/beef/cmd   (only beef)
 *                  .../product/meats/cmd        (all meats)
 *                  .../product/cmd              (all products)
 *                  20236043supermarket/cmd       (everything)
 *
 * Commands (payload text):
 *   price tag : "pprice -20%"  "price +5%"  "price set 12.50"  "reset"
 *               also accepted: "-20%"  and  "meat -20%" / "beef -50%"
 *               Percentages are always applied to the BASE price (they do not stack).
 *   fridge/freezer : "setpoint 3.5"
 *   light     : "on"  "off"  "toggle"
 */
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <PubSubClient.h>


#define ROOT_TOPIC    "20236043supermarket"

#if DEVICE_TYPE == DEV_PRICE_TAG
  // Pick the product this tag represents (default prices are placeholders - edit freely).
  // All four tags share ONE ThingSpeak "prices" channel: TS_FIELD = their field number,
  // TS_SLOT staggers their posts so simultaneous price changes are not rejected.
  #define PROD_BEEF       1
  #define PROD_CHICKEN    2
  #define PROD_BELLPEPPER 3
  #define PROD_CARROTS    4
  #define PRODUCT         PROD_CHICKEN

  #if PRODUCT == PROD_BEEF
    #define DEVICE_NAME          "beef"
    #define TAG_LABEL            "BEEF"
    #define BASE_TOPIC           ROOT_TOPIC "/product/meats/beef"
    #define DEFAULT_PRICE_CENTS  999
    #define TS_FIELD             1
    #define TS_SLOT              0
  #elif PRODUCT == PROD_CHICKEN
    #define DEVICE_NAME          "chicken"
    #define TAG_LABEL            "CHICKEN"
    #define BASE_TOPIC           ROOT_TOPIC "/product/meats/chicken"
    #define DEFAULT_PRICE_CENTS  599
    #define TS_FIELD             2
    #define TS_SLOT              1
  #elif PRODUCT == PROD_BELLPEPPER
    #define DEVICE_NAME          "bellpepper"
    #define TAG_LABEL            "BELLPEPPER"
    #define BASE_TOPIC           ROOT_TOPIC "/product/vegetables/bellpepper"
    #define DEFAULT_PRICE_CENTS  299
    #define TS_FIELD             3
    #define TS_SLOT              2
  #elif PRODUCT == PROD_CARROTS
    #define DEVICE_NAME          "carrots"
    #define TAG_LABEL            "CARROTS"
    #define BASE_TOPIC           ROOT_TOPIC "/product/vegetables/carrots"
    #define DEFAULT_PRICE_CENTS  149
    #define TS_FIELD             4
    #define TS_SLOT              3
  #endif
  #define HAS_PRICE_TAG
  #define HAS_LCD
  #define HAS_BUTTON
  #define USE_THINGSPEAK
#elif DEVICE_TYPE == DEV_FRIDGE
  #define DEVICE_NAME          "fridge01"
  #define BASE_TOPIC           ROOT_TOPIC "/appliances/fridges/fridge01"
  #define DEFAULT_SETPOINT_C   4.0f
  #define TS_FIELD             1              
  #define TS_SLOT              0
  #define HAS_THERMOSTAT
  #define HAS_LCD
  #define USE_THINGSPEAK
#elif DEVICE_TYPE == DEV_FREEZER
  #define DEVICE_NAME          "freezer01"
  #define BASE_TOPIC           ROOT_TOPIC "/appliances/freezers/freezer01"
  #define DEFAULT_SETPOINT_C   -18.0f
  #define TS_FIELD             2              
  #define TS_SLOT              0
  #define HAS_THERMOSTAT
  #define HAS_LCD
  #define USE_THINGSPEAK
#elif DEVICE_TYPE == DEV_LIGHT
  #define DEVICE_NAME          "light01"
  #define BASE_TOPIC           ROOT_TOPIC "/appliances/lights/light01"
  #define HAS_LIGHT
#else
  #error "Unknown DEVICE_TYPE"
#endif

// ============================================================================
// 2. NETWORK / THINGSPEAK SETTINGS
// ============================================================================
#define WIFI_SSID      "712ct20b"
#define WIFI_PASS      "12345678"

#define MQTT_HOST "broker.emqx.io"
#define MQTT_PORT      1883


// ================= THINGSPEAK CONFIG =================

#define TS_URL "http://api.thingspeak.com/update"

#if DEVICE_TYPE == DEV_PRICE_TAG

// Price channel
static const char TS_API_KEY[] = "5OUB68F3F80CUB64";

#elif DEVICE_TYPE == DEV_FRIDGE

// Temperature channel
static const char TS_API_KEY[] = "BNCGDVZ683SCIH65";

#elif DEVICE_TYPE == DEV_FREEZER

// Same temperature channel
static const char TS_API_KEY[] = "BNCGDVZ683SCIH65";

#endif

#define TS_PERIOD_MS      20000                            // how often temperature is sent
#define TS_MIN_GAP_MS     16000                            // ThingSpeak free-tier limit

// ============================================================================
// 3. PINS (same map for every node type, see diagram.json)
// ============================================================================
#define PIN_LED       26     // price-tag status LED / the light
#define PIN_BUTTON    27     // price reset (to GND, internal pull-up)
#define PIN_RELAY     25     // compressor relay
#define PIN_DHT       13
#define LCD_SDA       18     // e-paper owns 21/22 (see eink.ino), so the LCD uses 18/19
#define LCD_SCL       19
// e-paper pins (CS 15, DC 21, RST 22, BUSY 23, CLK 4, DIN 5) are defined in eink.ino
#define RELAY_ACTIVE_HIGH true
#define HYST_C        1.0f   // thermostat: ON above setpoint+HYST, OFF below setpoint-HYST
#define STATUS_PERIOD_MS 15000

// ============================================================================
// Device-specific libraries
// ============================================================================
// E-paper: everything lives in eink.ino (einkInit / einkShowPrice).
#ifdef HAS_LCD
  #include <Wire.h>
  #include <LiquidCrystal_I2C.h>
  LiquidCrystal_I2C lcd(0x27, 16, 2);
#endif
#ifdef HAS_THERMOSTAT
  #include <DHT.h>
  DHT dht(PIN_DHT, DHT22);

  // Refrigerator thermal simulation
  static float simulatedTempC = 25.0f;
  static bool simulatedTempInitialized = false;

  #define COOLING_STEP_C  0.25f
  #define WARMING_FACTOR  0.05f
#endif
// ============================================================================
// Shared state + queues
// ============================================================================
struct Msg {
  char topic[110];
  char payload[256];   // price_changed JSON is larger than status messages
  bool retain;
};

struct State {
  int   baseCents;
  int   priceCents;
  float tempC;
  float setpointC;
  bool  tempValid;
  bool  compressorOn;
  bool  lightOn;
};

static State             gState;
static SemaphoreHandle_t gMutex;
static QueueHandle_t     qIn;    // MQTT -> logic
static QueueHandle_t     qOut;   // logic -> MQTT
static QueueHandle_t     qTs;    // latest value -> ThingSpeak (length 1, overwritten)
static TaskHandle_t      hDisplay = nullptr;

static String subs[8];
static int    subCount = 0;
static char   statusTopic[96];

static WiFiClient   wifiClient;
static PubSubClient mqtt(wifiClient);

static State getState() {
  State s;
  xSemaphoreTake(gMutex, portMAX_DELAY);
  s = gState;
  xSemaphoreGive(gMutex);
  return s;
}
#define LOCK()   xSemaphoreTake(gMutex, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(gMutex)

static void notifyDisplay() { if (hDisplay) xTaskNotifyGive(hDisplay); }

static void enqueueOut(const char* topic, const char* payload, bool retain) {
  Msg m;
  strlcpy(m.topic, topic, sizeof m.topic);
  strlcpy(m.payload, payload, sizeof m.payload);
  m.retain = retain;
  xQueueSend(qOut, &m, 0);
}

static void queueStatus() {
  State s = getState();
  char p[100];
#if defined(HAS_PRICE_TAG)
  snprintf(p, sizeof p, "{\"online\":true,\"price_usd\":%d.%02d}",
           s.priceCents / 100, s.priceCents % 100);
#elif defined(HAS_THERMOSTAT)
  snprintf(p, sizeof p,
           "{\"online\":true,\"temp_c\":%.1f,\"setpoint_c\":%.1f,\"compressor\":%s}",
           s.tempValid ? s.tempC : 0.0f, s.setpointC, s.compressorOn ? "true" : "false");
#elif defined(HAS_LIGHT)
  snprintf(p, sizeof p, "{\"online\":true,\"light\":\"%s\"}", s.lightOn ? "on" : "off");
#endif
  enqueueOut(statusTopic, p, true);
}

static void pushToThingSpeak(float v) {
#ifdef USE_THINGSPEAK
  xQueueOverwrite(qTs, &v);
#endif
}


#ifdef HAS_PRICE_TAG
// Publish the event consumed by logging-service/logger.py.
// command_id is a UUID v4 so the database can safely deduplicate retries.
static void queuePriceChanged(int oldCents, int newCents) {
  if (oldCents == newCents) return;

  uint8_t id[16];
  for (int i = 0; i < 16; ++i) id[i] = (uint8_t)(esp_random() & 0xFF);
  id[6] = (id[6] & 0x0F) | 0x40;
  id[8] = (id[8] & 0x3F) | 0x80;

  char commandId[37];
  snprintf(commandId, sizeof(commandId),
           "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
           id[0], id[1], id[2], id[3], id[4], id[5], id[6], id[7],
           id[8], id[9], id[10], id[11], id[12], id[13], id[14], id[15]);

  char topic[110];
  snprintf(topic, sizeof(topic), "%s/price_changed", BASE_TOPIC);

  char payload[256];
  snprintf(payload, sizeof(payload),
           "{\"event\":\"price_changed\",\"product\":\"%s\","
           "\"old_price\":%d.%02d,\"new_price\":%d.%02d,"
           "\"sender\":\"%s\",\"command_id\":\"%s\"}",
           DEVICE_NAME,
           oldCents / 100, oldCents % 100,
           newCents / 100, newCents % 100,
           DEVICE_NAME, commandId);

  enqueueOut(topic, payload, false);
  Serial.printf("[mqtt] queued price_changed event on %s\n", topic);
}
#endif

// ============================================================================
// Command handling (device logic)
// ============================================================================
#ifdef HAS_PRICE_TAG
// "beef", "meat", "product" ... true if the word appears in this node's topic path
static bool matchesTarget(const String& word) {
  String path = String(BASE_TOPIC);
  path.toLowerCase();
  return path.indexOf("/" + word) >= 0;
}

static void applyPriceCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  if (!cmd.length()) return;

  // optional leading target word: "meat -20%", "beef -50%"
  int sp = cmd.indexOf(' ');
  String first = (sp < 0) ? cmd : cmd.substring(0, sp);
  bool isVerb    = first == "price" || first == "set" || first == "reset";
  bool isNumeric = isDigit(first[0]) || first[0] == '-' || first[0] == '+';
  if (!isVerb && !isNumeric) {
    if (!matchesTarget(first)) { Serial.println("[cmd] addressed to someone else, ignored"); return; }
    cmd = (sp < 0) ? String("") : cmd.substring(sp + 1);
    cmd.trim();
  }
  if (cmd.startsWith("price")) { cmd.remove(0, 5); cmd.trim(); }
  if (!cmd.length()) return;

  bool accepted = false;
  int oldCents;
  int cents;
  LOCK();
  oldCents = gState.priceCents;
  if (cmd == "reset") {
    gState.priceCents = gState.baseCents;
    accepted = true;
  } else if (cmd.startsWith("set")) {
    float v = cmd.substring(3).toFloat();
    if (v > 0) {
      gState.baseCents = gState.priceCents = (int)lroundf(v * 100.0f);
      accepted = true;
    }
  } else if (cmd.endsWith("%") || cmd[0] == '-' || cmd[0] == '+') {
    float pct = cmd.toFloat();
    long c = lroundf(gState.baseCents * (1.0f + pct / 100.0f));
    gState.priceCents = (int)(c < 0 ? 0 : c);
    accepted = true;
  }
  cents = gState.priceCents;
  UNLOCK();

  // Publish only when a valid command actually changes the price.
  if (accepted && cents != oldCents) {
    Serial.printf("[price] now $%d.%02d\n", cents / 100, cents % 100);
    notifyDisplay();
    queueStatus();
    pushToThingSpeak(cents / 100.0f);
    queuePriceChanged(oldCents, cents);
  } else if (accepted) {
    Serial.println("[price] command accepted; price unchanged, no event published");
  }
}
#endif

#ifdef HAS_THERMOSTAT
static void applyThermostatCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  if (cmd.startsWith("setpoint")) cmd.remove(0, 8);
  else if (cmd.startsWith("set"))  cmd.remove(0, 3);
  else return;
  cmd.trim();
  if (!cmd.length()) return;
  LOCK();
  gState.setpointC = cmd.toFloat();
  UNLOCK();
  Serial.printf("[thermostat] setpoint %.1f C\n", cmd.toFloat());
  queueStatus();
}
#endif

#ifdef HAS_LIGHT
static void applyLightCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  LOCK();
  if (cmd == "on")          gState.lightOn = true;
  else if (cmd == "off")    gState.lightOn = false;
  else if (cmd == "toggle") gState.lightOn = !gState.lightOn;
  bool on = gState.lightOn;
  UNLOCK();
  digitalWrite(PIN_LED, on ? HIGH : LOW);
  queueStatus();
}
#endif

static void handleCommand(const char* payload) {
  Serial.printf("[cmd] \"%s\"\n", payload);
#if defined(HAS_PRICE_TAG)
  applyPriceCommand(String(payload));
#elif defined(HAS_THERMOSTAT)
  applyThermostatCommand(String(payload));
#elif defined(HAS_LIGHT)
  applyLightCommand(String(payload));
#endif
}

// Periodic work: button, sensor, thermostat, status heartbeat
static void deviceTick() {
  static uint32_t lastSense = 0, lastStatus = 0, lastTs = 0;
  uint32_t now = millis();

#ifdef HAS_BUTTON
  static int lastBtn = HIGH;
  int b = digitalRead(PIN_BUTTON);
  if (lastBtn == HIGH && b == LOW) applyPriceCommand("reset");
  lastBtn = b;
#endif



#ifdef HAS_THERMOSTAT
  if (now - lastSense >= 2000) {
    lastSense = now;

    // Read ambient temperature from DHT22
    float ambientTemp = dht.readTemperature();

    if (!isnan(ambientTemp)) {
      LOCK();

      // Initialize simulated fridge temperature
      if (!simulatedTempInitialized) {
        simulatedTempC = ambientTemp;
        simulatedTempInitialized = true;
      }

      bool prev = gState.compressorOn;

      // Thermostat hysteresis control
      if (!gState.compressorOn &&
          simulatedTempC > gState.setpointC + HYST_C) {
        gState.compressorOn = true;
      }
      else if (gState.compressorOn &&
               simulatedTempC < gState.setpointC - HYST_C) {
        gState.compressorOn = false;
      }

      // Simulate refrigeration
      if (gState.compressorOn) {
        simulatedTempC -= COOLING_STEP_C;
      }
      else {
        // Temperature gradually approaches ambient
        simulatedTempC +=
            (ambientTemp - simulatedTempC) * WARMING_FACTOR;
      }

      float t = simulatedTempC;
      bool on = gState.compressorOn;

      // Update shared state
      gState.tempC = t;
      gState.tempValid = true;

      UNLOCK();

      // Control physical/simulated relay
      digitalWrite(
        PIN_RELAY,
        (on == RELAY_ACTIVE_HIGH) ? HIGH : LOW
      );

      // Log compressor transitions
      if (on != prev) {
        Serial.printf(
          "[thermostat] compressor %s at %.1f C\n",
          on ? "ON" : "OFF",
          t
        );
        queueStatus();
      }

      Serial.printf(
        "[temperature] ambient: %.1f C | fridge: %.1f C\n",
        ambientTemp,
        t
      );

      // Send temperature to ThingSpeak
      if (now - lastTs >= TS_PERIOD_MS) {
        lastTs = now;
        pushToThingSpeak(t);
      }

    } else {
      Serial.println("[dht] read failed");
    }
  }
#endif


  if (now - lastStatus >= STATUS_PERIOD_MS) { lastStatus = now; queueStatus(); }
}

// ============================================================================
// MQTT plumbing
// ============================================================================
static void buildSubscriptions() {
  String t = BASE_TOPIC;
  while (subCount < 8) {
    subs[subCount++] = t + "/cmd";
    int slash = t.lastIndexOf('/');
    if (slash < 0) break;
    t = t.substring(0, slash);
  }
  snprintf(statusTopic, sizeof statusTopic, "%s/status", BASE_TOPIC);
}

static void onMqtt(char* topic, byte* data, unsigned int len) {
  Msg m;
  strlcpy(m.topic, topic, sizeof m.topic);
  unsigned int n = len < sizeof(m.payload) - 1 ? len : sizeof(m.payload) - 1;
  memcpy(m.payload, data, n);
  m.payload[n] = 0;
  m.retain = false;
  if (xQueueSend(qIn, &m, 0) != pdTRUE) {
    Serial.println("[mqtt] WARNING: command queue full; message dropped");
  } else {
    Serial.printf("[mqtt] received topic=%s payload=%s\n", m.topic, m.payload);
  }
}

static bool mqttConnect() {
  String cid = String("sm-") + DEVICE_NAME + "-" + String((uint32_t)(esp_random() & 0xFFFF), HEX);
  Serial.printf("[mqtt] connecting as %s ...\n", cid.c_str());
  if (!mqtt.connect(cid.c_str(), nullptr, nullptr, statusTopic, 0, true, "{\"online\":false}")) {
    Serial.printf("[mqtt] failed, rc=%d\n", mqtt.state());
    return false;
  }
  for (int i = 0; i < subCount; i++) {
    mqtt.subscribe(subs[i].c_str());
    Serial.printf("[mqtt] subscribed: %s\n", subs[i].c_str());
  }
  queueStatus();
  return true;
}

// ============================================================================
// FreeRTOS tasks
// ============================================================================
static void netTask(void*) {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqtt);
  mqtt.setBufferSize(512);

  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      if (mqtt.connected()) mqtt.disconnect();
      Serial.printf("[wifi] connecting to %s ...\n", WIFI_SSID);
      WiFi.begin(WIFI_SSID, WIFI_PASS); // use AP-selected channel; do not force Wokwi channel 6
      uint32_t started = millis();
      while (WiFi.status() != WL_CONNECTED && millis() - started < 15000) {
        vTaskDelay(pdMS_TO_TICKS(250));
      }
      if (WiFi.status() != WL_CONNECTED) {
        Serial.printf("[wifi] connection timeout, status=%d; retrying\n", (int)WiFi.status());
        vTaskDelay(pdMS_TO_TICKS(3000));
        continue;
      }
      Serial.printf("[wifi] connected, IP %s\n", WiFi.localIP().toString().c_str());
    }

    if (!mqtt.connected()) {
#ifdef HAS_PRICE_TAG
      digitalWrite(PIN_LED, LOW);
#endif
      if (!mqttConnect()) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
    }
#ifdef HAS_PRICE_TAG
    digitalWrite(PIN_LED, HIGH); // LED on = MQTT connected
#endif
    mqtt.loop();
    Msg m;
    while (xQueueReceive(qOut, &m, 0) == pdTRUE) {
      bool ok = mqtt.publish(m.topic, m.payload, m.retain);
      Serial.printf("[mqtt] publish %s: %s\n", ok ? "OK" : "FAILED", m.topic);
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

static void logicTask(void*) {
  for (;;) {
    Msg m;
    if (xQueueReceive(qIn, &m, pdMS_TO_TICKS(100)) == pdTRUE) handleCommand(m.payload);
    deviceTick();
  }
}

#if defined(HAS_EPAPER) || defined(HAS_LCD)

static void displayTask(void*) {

#ifdef HAS_LCD
  Wire.begin(LCD_SDA, LCD_SCL);
  lcd.init();
  lcd.backlight();
  lcd.clear();

  Serial.println("[LCD] initialized");
#endif

  for (;;) {
    uint32_t n = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    State s = getState();

#ifdef HAS_LCD
#ifdef HAS_PRICE_TAG
    char productRow[17] = {0};
    char priceRow[17] = {0};

    snprintf(productRow, sizeof(productRow),
             "%-16.16s", TAG_LABEL);

    snprintf(priceRow, sizeof(priceRow),
             "$%d.%02d",
             s.priceCents / 100,
             s.priceCents % 100);

    lcd.setCursor(0, 0);
    lcd.print(productRow);

    lcd.setCursor(0, 1);
    lcd.print("                ");

    lcd.setCursor(0, 1);
    lcd.print(priceRow);

#endif
#endif

    (void)n;
  }
}

#endif

#ifdef USE_THINGSPEAK
static void tsTask(void*) {
  float v;
  for (;;) {
    xQueuePeek(qTs, &v, portMAX_DELAY);             // wait for a value (leave it in the queue)
    vTaskDelay(pdMS_TO_TICKS((uint32_t)TS_SLOT * TS_MIN_GAP_MS));   // stagger nodes sharing a channel
    xQueueReceive(qTs, &v, 0);                      // take the NEWEST value after the wait
    if (TS_API_KEY[0] == 0) { Serial.println("[ts] API key empty, skipping"); continue; }
    while (WiFi.status() != WL_CONNECTED) vTaskDelay(pdMS_TO_TICKS(500));
    HTTPClient http;
    http.begin(TS_URL);
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");
    String body = String("api_key=") + TS_API_KEY + "&field" + TS_FIELD + "=" + String(v, 2);
    int code = http.POST(body);
    Serial.printf("[ts] POST %s -> HTTP %d, entry id: %s\n", body.c_str(), code,
                  code > 0 ? http.getString().c_str() : "-");   // "0" = rejected (rate limit)
    http.end();
    vTaskDelay(pdMS_TO_TICKS(TS_MIN_GAP_MS));       // newer values overwrite the queue meanwhile
  }
}
#endif

// ============================================================================
// Arduino entry points
// ============================================================================
void setup() {
  Serial.begin(115200);
  Serial.printf("\n=== supermarket node: %s (%s) ===\n", DEVICE_NAME, BASE_TOPIC);

  gMutex = xSemaphoreCreateMutex();
  memset(&gState, 0, sizeof gState);
#ifdef DEFAULT_PRICE_CENTS
  gState.baseCents = gState.priceCents = DEFAULT_PRICE_CENTS;
#endif
#ifdef DEFAULT_SETPOINT_C
  gState.setpointC = DEFAULT_SETPOINT_C;
#endif

  qIn  = xQueueCreate(8, sizeof(Msg));
  qOut = xQueueCreate(16, sizeof(Msg));
#ifdef USE_THINGSPEAK
  qTs  = xQueueCreate(1, sizeof(float));
#endif

  pinMode(PIN_LED, OUTPUT);
  digitalWrite(PIN_LED, LOW);
#ifdef HAS_BUTTON
  pinMode(PIN_BUTTON, INPUT_PULLUP);
#endif
#ifdef HAS_THERMOSTAT
  pinMode(PIN_RELAY, OUTPUT);
  digitalWrite(PIN_RELAY, RELAY_ACTIVE_HIGH ? LOW : HIGH);   // compressor off
  dht.begin();
#endif

  buildSubscriptions();

  xTaskCreate(netTask,   "net",   6144, nullptr, 3, nullptr);
  xTaskCreate(logicTask, "logic", 4096, nullptr, 2, nullptr);
#if defined(HAS_EPAPER) || defined(HAS_LCD)
  xTaskCreate(displayTask, "disp", 8192, nullptr, 1, &hDisplay);
#endif
#ifdef USE_THINGSPEAK
  xTaskCreate(tsTask,    "ts",    6144, nullptr, 1, nullptr);
#endif

#ifdef HAS_PRICE_TAG
  pushToThingSpeak(DEFAULT_PRICE_CENTS / 100.0f);            // report the default price once
#endif
}

void loop() {
  vTaskDelay(portMAX_DELAY);   // everything runs in FreeRTOS tasks
}
