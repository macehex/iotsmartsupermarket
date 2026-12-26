// Network diagnostic firmware: checks WiFi + TCP reachability of MQTT/HTTP hosts.
// Flash with: pio run -e nettest -t upload --upload-port /dev/ttyUSB1

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>

#define WIFI_SSID      "Hust Local"
#define WIFI_PASS      "frenchisbad"
#define WIFI_CHANNEL   6

static void tryTcp(const char* host, uint16_t port) {
  IPAddress ip;
  if (!WiFi.hostByName(host, ip)) {
    Serial.printf("[tcp] %s:%u DNS FAILED\n", host, port);
    return;
  }
  WiFiClient c;
  c.setTimeout(5000);
  uint32_t t0 = millis();
  bool ok = c.connect(ip, port);
  uint32_t dt = millis() - t0;
  Serial.printf("[tcp] %s (%s):%u -> %s (%lums)\n",
                host, ip.toString().c_str(), port, ok ? "OK" : "FAIL", (unsigned long)dt);
  if (ok) c.stop();
}

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=== network diagnostic ===");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS, WIFI_CHANNEL);
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 20000) {
    delay(250);
  }
  if (WiFi.status() != WL_CONNECTED) {
    Serial.printf("[wifi] connect failed, status=%d\n", (int)WiFi.status());
    return;
  }
  Serial.printf("[wifi] IP %s GW %s DNS %s RSSI %d\n",
                WiFi.localIP().toString().c_str(),
                WiFi.gatewayIP().toString().c_str(),
                WiFi.dnsIP().toString().c_str(),
                WiFi.RSSI());

  tryTcp("broker.hivemq.com", 1883);
  tryTcp("broker.hivemq.com", 8883);
  tryTcp("broker.hivemq.com", 8000);
  tryTcp("broker.hivemq.com", 80);
  tryTcp("broker.hivemq.com", 443);
  tryTcp("api.thingspeak.com", 80);
  tryTcp("api.thingspeak.com", 443);
  tryTcp("1.1.1.1", 53);
  tryTcp("8.8.8.8", 53);
  Serial.println("=== diagnostic done ===");
}

void loop() { delay(1000); }
