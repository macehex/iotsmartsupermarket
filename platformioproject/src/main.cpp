#include "device_config.h"
/*
 * Supermarket node - universal pub/sub firmware
 * ESP32 + FreeRTOS (Arduino framework) + MQTT + ThingSpeak HTTP POST
 *
 * One sketch, four single-role device types plus DEV_COMBO (thermostat + price
 * tag together on two I2C LCD1602 displays). Change DEVICE_TYPE in
 * include/device_config.h to turn a Wokwi project into another node.
 *
 * Topic scheme (every node subscribes to its own topic AND all its ancestors):
 *   <BASE_TOPIC>/cmd      commands in   (e.g. 20236043supermarket/product/meats/cmd)
 *   <BASE_TOPIC>/status   status out    (retained, with last-will "online":false)
 *
 * Example for the beef tag (BASE_TOPIC = 20236043supermarket/product/meats/beef):
 *   subscribes to  .../product/meats/beef/cmd   (only beef)
 *                  .../product/meats/cmd        (all meats)
 *                  .../product/cmd              (all products)
 *                  20236043supermarket/cmd       (everything)
 *
 * Commands (payload text):
 *   price tag : "price -20%"  "price +5%"  "price set 12.50"  "reset"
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

// --- Price tag settings (used by DEV_PRICE_TAG and DEV_COMBO) ---
// Pick the product this tag represents (default prices are placeholders - edit freely).
// All four tags share ONE ThingSpeak "prices" channel: PRICE_TS_FIELD = their field
// number, PRICE_TS_SLOT staggers their posts so simultaneous changes are not rejected.
#if defined(HAS_PRICE_TAG)
  #if PRODUCT_TYPE == PROD_BEEF
    #define PRICE_DEVICE_NAME    "beef"
    #define TAG_LABEL            "BEEF"
    #define PRICE_BASE_TOPIC     ROOT_TOPIC "/product/meats/beef"
    #define DEFAULT_PRICE_CENTS  999
    #define PRICE_TS_FIELD       1
    #define PRICE_TS_SLOT        0
  #elif PRODUCT_TYPE == PROD_CHICKEN
    #define PRICE_DEVICE_NAME    "chicken"
    #define TAG_LABEL            "CHICKEN"
    #define PRICE_BASE_TOPIC     ROOT_TOPIC "/product/meats/chicken"
    #define DEFAULT_PRICE_CENTS  599
    #define PRICE_TS_FIELD       2
    #define PRICE_TS_SLOT        1
  #elif PRODUCT_TYPE == PROD_BELLPEPPER
    #define PRICE_DEVICE_NAME    "bellpepper"
    #define TAG_LABEL            "BELLPEPPER"
    #define PRICE_BASE_TOPIC     ROOT_TOPIC "/product/vegetables/bellpepper"
    #define DEFAULT_PRICE_CENTS  299
    #define PRICE_TS_FIELD       3
    #define PRICE_TS_SLOT        2
  #elif PRODUCT_TYPE == PROD_CARROTS
    #define PRICE_DEVICE_NAME    "carrots"
    #define TAG_LABEL            "CARROTS"
    #define PRICE_BASE_TOPIC     ROOT_TOPIC "/product/vegetables/carrots"
    #define DEFAULT_PRICE_CENTS  149
    #define PRICE_TS_FIELD       4
    #define PRICE_TS_SLOT        3
  #else
    #error "Unknown PRODUCT_TYPE"
  #endif
#endif

// --- Thermostat settings (used by DEV_FRIDGE, DEV_FREEZER and DEV_COMBO) ---
#if DEVICE_TYPE == DEV_FRIDGE
  #define DEVICE_NAME          "fridge01"
  #define THERMO_BASE_TOPIC    ROOT_TOPIC "/appliances/fridges/fridge01"
  #define DEFAULT_SETPOINT_C   4.0f
  #define TEMP_TS_FIELD        1
  #define TEMP_TS_SLOT         0
#elif DEVICE_TYPE == DEV_FREEZER
  #define DEVICE_NAME          "freezer01"
  #define THERMO_BASE_TOPIC    ROOT_TOPIC "/appliances/freezers/freezer01"
  #define DEFAULT_SETPOINT_C   -18.0f
  #define TEMP_TS_FIELD        2
  #define TEMP_TS_SLOT         0
#elif DEVICE_TYPE == DEV_COMBO
  #define DEVICE_NAME          "combo01"
  #define THERMO_BASE_TOPIC    ROOT_TOPIC "/appliances/fridges/fridge01"
  #define DEFAULT_SETPOINT_C   4.0f
  #define TEMP_TS_FIELD        1
  #define TEMP_TS_SLOT         0
#elif DEVICE_TYPE == DEV_LIGHT
  #define DEVICE_NAME          "light01"
  #define LIGHT_BASE_TOPIC     ROOT_TOPIC "/appliances/lights/light01"
#elif DEVICE_TYPE == DEV_PRICE_TAG
  #define DEVICE_NAME          PRICE_DEVICE_NAME
#else
  #error "Unknown DEVICE_TYPE"
#endif

// ============================================================================
// 2. NETWORK / THINGSPEAK SETTINGS
// ============================================================================
#define WIFI_SSID      "Hust Local"
#define WIFI_PASS      "frenchisbad"
// uncomment for simulation on wokwi
// #define WIFI_CHANNEL   6

#define MQTT_HOST      "broker.hivemq.com"
#define MQTT_PORT      1883


// ================= THINGSPEAK CONFIG =================

#define TS_URL "http://api.thingspeak.com/update"

#if defined(HAS_PRICE_TAG)
// Price channel
static const char PRICE_TS_KEY[] = "5OUB68F3F80CUB64";
#endif

#if defined(HAS_THERMOSTAT)
// Temperature channel (fridge and freezer share it, different fields)
static const char TEMP_TS_KEY[] = "BNCGDVZ683SCIH65";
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
#define LCD_SDA       18     // price LCD I2C bus (also temp LCD for single-bus nodes)
#define LCD_SCL       19
#define PIN_LCD_TEMP_SDA 21  // second I2C bus for the temp LCD on DEV_COMBO (Wire1)
#define PIN_LCD_TEMP_SCL 22
#define RELAY_ACTIVE_HIGH true
#define HYST_C        1.0f   // thermostat: ON above setpoint+HYST, OFF below setpoint-HYST
#define STATUS_PERIOD_MS 15000

// ============================================================================
// Device-specific libraries
// ============================================================================
// Two I2C LCD1602 displays. On DEV_COMBO they are on SEPARATE I2C buses so
// both backpacks can keep their default 0x27 address:
//   lcd      = temperature / setpoint on Wire1 (SDA=21, SCL=22)
//   lcdPrice = product price tag on Wire (SDA=18, SCL=19)
// Single-display nodes keep using Wire (SDA=18, SCL=19).
#if defined(HAS_LCD) || defined(HAS_PRICE_TAG)
  #include <Wire.h>
  #include "i2c_lcd.h"
#endif
#if defined(HAS_PRICE_TAG)
  #define LCD_PRICE_BUS Wire
  #define LCD_PRICE_SDA LCD_SDA
  #define LCD_PRICE_SCL LCD_SCL
#endif
#if defined(HAS_LCD) && defined(HAS_PRICE_TAG)
  #define LCD_TEMP_BUS Wire1
  #define LCD_TEMP_SDA PIN_LCD_TEMP_SDA
  #define LCD_TEMP_SCL PIN_LCD_TEMP_SCL
#elif defined(HAS_LCD)
  #define LCD_TEMP_BUS Wire
  #define LCD_TEMP_SDA LCD_SDA
  #define LCD_TEMP_SCL LCD_SCL
#endif
// LCD objects are created at runtime in displayTask() after an I2C bus scan,
// so the firmware works with whatever addresses the real backpacks have.
#ifdef HAS_LCD
  static I2CLcd* lcd = nullptr;
#endif
#ifdef HAS_PRICE_TAG
  static I2CLcd* lcdPrice = nullptr;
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
  char payload[100];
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
#ifdef USE_THINGSPEAK
#ifdef HAS_PRICE_TAG
static QueueHandle_t     qTsPrice;   // latest price -> ThingSpeak (length 1)
#endif
#ifdef HAS_THERMOSTAT
static QueueHandle_t     qTsTemp;    // latest temperature -> ThingSpeak (length 1)
#endif
#endif
static TaskHandle_t      hDisplay = nullptr;

static String subs[12];
static int    subCount = 0;
#if defined(HAS_PRICE_TAG)
static char   priceStatusTopic[96];
#endif
#if defined(HAS_THERMOSTAT)
static char   thermoStatusTopic[96];
#endif
#if defined(HAS_LIGHT)
static char   lightStatusTopic[96];
#endif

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
  enqueueOut(priceStatusTopic, p, true);
#endif
#if defined(HAS_THERMOSTAT)
  snprintf(p, sizeof p,
           "{\"online\":true,\"temp_c\":%.1f,\"setpoint_c\":%.1f,\"compressor\":%s}",
           s.tempValid ? s.tempC : 0.0f, s.setpointC, s.compressorOn ? "true" : "false");
  enqueueOut(thermoStatusTopic, p, true);
#endif
#if defined(HAS_LIGHT)
  snprintf(p, sizeof p, "{\"online\":true,\"light\":\"%s\"}", s.lightOn ? "on" : "off");
  enqueueOut(lightStatusTopic, p, true);
#endif
}

static void pushPriceToThingSpeak(float v) {
#if defined(USE_THINGSPEAK) && defined(HAS_PRICE_TAG)
  xQueueOverwrite(qTsPrice, &v);
#endif
}

static void pushTempToThingSpeak(float v) {
#if defined(USE_THINGSPEAK) && defined(HAS_THERMOSTAT)
  xQueueOverwrite(qTsTemp, &v);
#endif
}

// ============================================================================
// Command handling (device logic)
// ============================================================================
#ifdef HAS_PRICE_TAG
// "beef", "meat", "product" ... true if the word appears in this node's topic path
static bool matchesTarget(const String& word) {
  String path = String(PRICE_BASE_TOPIC);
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

  bool changed = false;
  LOCK();
  if (cmd == "reset") {
    gState.priceCents = gState.baseCents;
    changed = true;
  } else if (cmd.startsWith("set")) {
    float v = cmd.substring(3).toFloat();
    if (v > 0) { gState.baseCents = gState.priceCents = (int)lroundf(v * 100.0f); changed = true; }
  } else if (cmd.endsWith("%") || cmd[0] == '-' || cmd[0] == '+') {
    float pct = cmd.toFloat();
    long c = lroundf(gState.baseCents * (1.0f + pct / 100.0f));
    gState.priceCents = (int)(c < 0 ? 0 : c);
    changed = true;
  }
  int cents = gState.priceCents;
  UNLOCK();

  if (changed) {
    Serial.printf("[price] now $%d.%02d\n", cents / 100, cents % 100);
    notifyDisplay();
    queueStatus();
    pushPriceToThingSpeak(cents / 100.0f);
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

static void handleCommand(const char* topic, const char* payload) {
  Serial.printf("[cmd] %s: \"%s\"\n", topic, payload);
#if defined(HAS_PRICE_TAG) && defined(HAS_THERMOSTAT)
  // Combined node: route by topic first; only the root ancestor topic is ambiguous,
  // so fall back to the payload prefix there.
  if (strstr(topic, "/product/") != nullptr) {
    applyPriceCommand(String(payload));
  } else if (strstr(topic, "/appliances/") != nullptr) {
    applyThermostatCommand(String(payload));
  } else {
    String c = String(payload);
    c.trim();
    c.toLowerCase();
    if (c.startsWith("setpoint") || c.startsWith("set ")) applyThermostatCommand(String(payload));
    else applyPriceCommand(String(payload));
  }
#elif defined(HAS_PRICE_TAG)
  (void)topic;
  applyPriceCommand(String(payload));
#elif defined(HAS_THERMOSTAT)
  (void)topic;
  applyThermostatCommand(String(payload));
#elif defined(HAS_LIGHT)
  (void)topic;
  applyLightCommand(String(payload));
#else
  (void)topic;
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
        pushTempToThingSpeak(t);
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
static void addTopicTree(const char* base) {
  String t = base;
  while (subCount < 12) {
    String s = t + "/cmd";
    bool exists = false;
    for (int i = 0; i < subCount; i++) {
      if (subs[i] == s) { exists = true; break; }
    }
    if (!exists) subs[subCount++] = s;
    int slash = t.lastIndexOf('/');
    if (slash < 0) break;
    t = t.substring(0, slash);
  }
}

static void buildSubscriptions() {
#if defined(HAS_PRICE_TAG)
  addTopicTree(PRICE_BASE_TOPIC);
  snprintf(priceStatusTopic, sizeof priceStatusTopic, "%s/status", PRICE_BASE_TOPIC);
#endif
#if defined(HAS_THERMOSTAT)
  addTopicTree(THERMO_BASE_TOPIC);
  snprintf(thermoStatusTopic, sizeof thermoStatusTopic, "%s/status", THERMO_BASE_TOPIC);
#endif
#if defined(HAS_LIGHT)
  addTopicTree(LIGHT_BASE_TOPIC);
  snprintf(lightStatusTopic, sizeof lightStatusTopic, "%s/status", LIGHT_BASE_TOPIC);
#endif
}

static const char* primaryStatusTopic() {
#if defined(HAS_THERMOSTAT)
  return thermoStatusTopic;
#elif defined(HAS_PRICE_TAG)
  return priceStatusTopic;
#elif defined(HAS_LIGHT)
  return lightStatusTopic;
#else
  return "";
#endif
}

static void onMqtt(char* topic, byte* data, unsigned int len) {
  Msg m;
  strlcpy(m.topic, topic, sizeof m.topic);
  unsigned int n = len < sizeof(m.payload) - 1 ? len : sizeof(m.payload) - 1;
  memcpy(m.payload, data, n);
  m.payload[n] = 0;
  m.retain = false;
  xQueueSend(qIn, &m, 0);          // never block inside the MQTT callback
}

static bool mqttConnect() {
  String cid = String("sm-") + DEVICE_NAME + "-" + String((uint32_t)(esp_random() & 0xFFFF), HEX);
  Serial.printf("[mqtt] connecting as %s ...\n", cid.c_str());
  if (!mqtt.connect(cid.c_str(), nullptr, nullptr, primaryStatusTopic(), 0, true, "{\"online\":false}")) {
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
  // WiFi.begin(WIFI_SSID, WIFI_PASS, WIFI_CHANNEL);
    WiFi.begin(WIFI_SSID, WIFI_PASS);

  while (WiFi.status() != WL_CONNECTED) vTaskDelay(pdMS_TO_TICKS(200));
  Serial.printf("[wifi] connected, IP %s GW %s DNS %s\n",
                WiFi.localIP().toString().c_str(),
                WiFi.gatewayIP().toString().c_str(),
                WiFi.dnsIP().toString().c_str());
  {
    IPAddress ip;
    if (WiFi.hostByName(MQTT_HOST, ip))
      Serial.printf("[mqtt] %s resolves to %s\n", MQTT_HOST, ip.toString().c_str());
    else
      Serial.printf("[mqtt] DNS lookup failed for %s\n", MQTT_HOST);
  }

  // Mobile hotspot/campus NAT can take >3s to complete TCP connect; the
  // default WiFiClient timeout is only 3s, which caused MQTT rc=-2 failures.
  wifiClient.setTimeout(10);          // seconds
  mqtt.setSocketTimeout(10);          // seconds
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMqtt);
  mqtt.setBufferSize(512);

  for (;;) {
    if (!mqtt.connected()) {
#ifdef HAS_PRICE_TAG
      digitalWrite(PIN_LED, LOW);
#endif
      if (!mqttConnect()) { vTaskDelay(pdMS_TO_TICKS(3000)); continue; }
    }
#ifdef HAS_PRICE_TAG
    digitalWrite(PIN_LED, HIGH);          // status LED: lit = connected to broker
#endif
    mqtt.loop();
    Msg m;
    while (xQueueReceive(qOut, &m, 0) == pdTRUE) mqtt.publish(m.topic, m.payload, m.retain);
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

static void logicTask(void*) {
  for (;;) {
    Msg m;
    if (xQueueReceive(qIn, &m, pdMS_TO_TICKS(100)) == pdTRUE) handleCommand(m.topic, m.payload);
    deviceTick();
  }
}

#ifdef HAS_PRICE_TAG
static void showPriceOnLcd(int priceCents, int baseCents) {
  char price[12], line[24], row[17];
  snprintf(price, sizeof price, "$%d.%02d", priceCents / 100, priceCents % 100);
  int labelWidth = 16 - (int)strlen(price) - 1;
  if (labelWidth < 1) labelWidth = 1;
  snprintf(line, sizeof line, "%-*.*s %s", labelWidth, labelWidth, TAG_LABEL, price);
  snprintf(row, sizeof row, "%-16.16s", line);
  lcdPrice->setCursor(0, 0);
  lcdPrice->print(row);

  if (priceCents != baseCents) {
    snprintf(line, sizeof line, "was $%d.%02d", baseCents / 100, baseCents % 100);
  } else {
    line[0] = '\0';
  }
  snprintf(row, sizeof row, "%-16.16s", line);
  lcdPrice->setCursor(0, 1);
  lcdPrice->print(row);
}
#endif

#if defined(HAS_LCD) || defined(HAS_PRICE_TAG)
static int i2cScan(TwoWire& bus, const char* label, uint8_t* found, int maxFound) {
  int n = 0;
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    bus.beginTransmission(addr);
    if (bus.endTransmission() == 0) {
      if (n < maxFound) found[n] = addr;
      n++;
      Serial.printf("[i2c:%s] found device @ 0x%02X\n", label, addr);
    }
  }
  if (n == 0) {
    Serial.printf("[i2c:%s] no devices found - check wiring/power\n", label);
  }
  return n > maxFound ? maxFound : n;
}

static bool i2cHas(const uint8_t* found, int n, uint8_t addr) {
  for (int i = 0; i < n; i++) if (found[i] == addr) return true;
  return false;
}

static uint8_t pickI2cAddress(const uint8_t* found, int n,
                              uint8_t preferred, uint8_t fallback) {
  if (i2cHas(found, n, preferred)) return preferred;
  if (i2cHas(found, n, fallback)) return fallback;
  if (n > 0) return found[0];
  return preferred;
}

static void displayTask(void*) {
#ifdef HAS_PRICE_TAG
  LCD_PRICE_BUS.begin(LCD_PRICE_SDA, LCD_PRICE_SCL);
#endif
#ifdef HAS_LCD
  LCD_TEMP_BUS.begin(LCD_TEMP_SDA, LCD_TEMP_SCL);
#endif
  delay(50);

  uint8_t found[8];
  int foundCount;
#if defined(HAS_LCD) && defined(HAS_PRICE_TAG)
  foundCount = i2cScan(LCD_PRICE_BUS, "price", found, 8);
  uint8_t priceAddr = pickI2cAddress(found, foundCount, LCD_PRICE_ADDR, LCD_TEMP_ADDR);
  foundCount = i2cScan(LCD_TEMP_BUS, "temp", found, 8);
  uint8_t tempAddr = pickI2cAddress(found, foundCount, LCD_TEMP_ADDR, LCD_PRICE_ADDR);
#elif defined(HAS_PRICE_TAG)
  foundCount = i2cScan(LCD_PRICE_BUS, "price", found, 8);
  uint8_t priceAddr = pickI2cAddress(found, foundCount, LCD_PRICE_ADDR, LCD_TEMP_ADDR);
#elif defined(HAS_LCD)
  foundCount = i2cScan(LCD_TEMP_BUS, "temp", found, 8);
  uint8_t tempAddr = pickI2cAddress(found, foundCount, LCD_TEMP_ADDR, LCD_PRICE_ADDR);
#else
  foundCount = 0;
#endif
  (void)foundCount;

#ifdef HAS_LCD
  lcd = new I2CLcd(LCD_TEMP_BUS, tempAddr, 16, 2);
  lcd->init();
  lcd->backlight();
  Serial.printf("[lcd] temp display @ 0x%02X (SDA=%d SCL=%d)\n",
                tempAddr, LCD_TEMP_SDA, LCD_TEMP_SCL);
#endif
#ifdef HAS_PRICE_TAG
  lcdPrice = new I2CLcd(LCD_PRICE_BUS, priceAddr, 16, 2);
  lcdPrice->init();
  lcdPrice->backlight();
  Serial.printf("[lcd] price display @ 0x%02X (SDA=%d SCL=%d)\n",
                priceAddr, LCD_PRICE_SDA, LCD_PRICE_SCL);
  bool first = true;
#endif
  for (;;) {
    uint32_t n = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    State s = getState();
#ifdef HAS_PRICE_TAG
    if (first || n > 0) {                 // redraw price only when it changed
      first = false;
      showPriceOnLcd(s.priceCents, s.baseCents);
    }
#endif
#ifdef HAS_LCD
    char l0[24], l1[24], row[24];
    if (s.tempValid) snprintf(l0, sizeof l0, "Temp: %6.1f C", s.tempC);
    else             snprintf(l0, sizeof l0, "Temp:   --.- C");
    snprintf(l1, sizeof l1, "Set:%5.1f %s", s.setpointC, s.compressorOn ? "COOL" : "IDLE");
    snprintf(row, sizeof row, "%-16s", l0);
    lcd->setCursor(0, 0); lcd->print(row);
    snprintf(row, sizeof row, "%-16s", l1);
    lcd->setCursor(0, 1); lcd->print(row);
#endif
    (void)n; (void)s;
  }
}
#endif

#ifdef USE_THINGSPEAK
struct TsConfig {
  QueueHandle_t queue;
  const char* apiKey;
  int field;
  int slot;
  const char* label;
};

#ifdef HAS_PRICE_TAG
static TsConfig tsCfgPrice;
#endif
#ifdef HAS_THERMOSTAT
static TsConfig tsCfgTemp;
#endif

static void tsTask(void* arg) {
  TsConfig* cfg = (TsConfig*)arg;
  float v;
  for (;;) {
    xQueuePeek(cfg->queue, &v, portMAX_DELAY);       // wait for a value (leave it in the queue)
    if (cfg->slot > 0) {
      vTaskDelay(pdMS_TO_TICKS((uint32_t)cfg->slot * TS_MIN_GAP_MS));  // stagger nodes sharing a channel
    }
    xQueueReceive(cfg->queue, &v, 0);                // take the NEWEST value after the wait
    if (cfg->apiKey[0] == 0) {
      Serial.printf("[ts:%s] API key empty, skipping\n", cfg->label);
      continue;
    }
    while (WiFi.status() != WL_CONNECTED) vTaskDelay(pdMS_TO_TICKS(500));
    HTTPClient http;
    http.setConnectTimeout(15000);
    http.setTimeout(15000);
    http.begin(TS_URL);
    http.addHeader("Content-Type", "application/x-www-form-urlencoded");
    String body = String("api_key=") + cfg->apiKey + "&field" + cfg->field + "=" + String(v, 2);
    int code = http.POST(body);
    Serial.printf("[ts:%s] POST field%d -> HTTP %d, entry id: %s\n",
                  cfg->label, cfg->field, code,
                  code > 0 ? http.getString().c_str() : "-");   // "0" = rejected (rate limit)
    http.end();
    vTaskDelay(pdMS_TO_TICKS(TS_MIN_GAP_MS));         // newer values overwrite the queue meanwhile
  }
}
#endif

// ============================================================================
// Arduino entry points
// ============================================================================
void setup() {
  Serial.begin(115200);
  Serial.printf("\n=== supermarket node: %s ===\n", DEVICE_NAME);
#if defined(HAS_PRICE_TAG)
  Serial.printf("[cfg] price topic: %s\n", PRICE_BASE_TOPIC);
#endif
#if defined(HAS_THERMOSTAT)
  Serial.printf("[cfg] thermostat topic: %s\n", THERMO_BASE_TOPIC);
#endif
#if defined(HAS_PRICE_TAG)
  Serial.printf("[cfg] LCD price: SDA=%d SCL=%d\n", LCD_PRICE_SDA, LCD_PRICE_SCL);
#endif
#if defined(HAS_LCD)
  Serial.printf("[cfg] LCD temp:  SDA=%d SCL=%d\n", LCD_TEMP_SDA, LCD_TEMP_SCL);
#endif

  gMutex = xSemaphoreCreateMutex();
  memset(&gState, 0, sizeof gState);
#ifdef DEFAULT_PRICE_CENTS
  gState.baseCents = gState.priceCents = DEFAULT_PRICE_CENTS;
#endif
#ifdef DEFAULT_SETPOINT_C
  gState.setpointC = DEFAULT_SETPOINT_C;
#endif

  qIn  = xQueueCreate(8, sizeof(Msg));
  qOut = xQueueCreate(8, sizeof(Msg));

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
#if defined(HAS_LCD) || defined(HAS_PRICE_TAG)
  xTaskCreate(displayTask, "disp", 8192, nullptr, 1, &hDisplay);
#endif
#ifdef USE_THINGSPEAK
#ifdef HAS_PRICE_TAG
  qTsPrice = xQueueCreate(1, sizeof(float));
  tsCfgPrice = { qTsPrice, PRICE_TS_KEY, PRICE_TS_FIELD, PRICE_TS_SLOT, "price" };
  xTaskCreate(tsTask, "ts_price", 6144, &tsCfgPrice, 1, nullptr);
#endif
#ifdef HAS_THERMOSTAT
  qTsTemp = xQueueCreate(1, sizeof(float));
  tsCfgTemp = { qTsTemp, TEMP_TS_KEY, TEMP_TS_FIELD, TEMP_TS_SLOT, "temp" };
  xTaskCreate(tsTask, "ts_temp", 6144, &tsCfgTemp, 1, nullptr);
#endif
#endif

#ifdef HAS_PRICE_TAG
  pushPriceToThingSpeak(DEFAULT_PRICE_CENTS / 100.0f);       // report the default price once
#endif
}

void loop() {
  vTaskDelay(portMAX_DELAY);   // everything runs in FreeRTOS tasks
}
