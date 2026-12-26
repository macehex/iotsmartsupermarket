// Standalone LCD test (standard LiquidCrystal_I2C "HelloWorld" style).
// Build/flash with:
//   pio run -e lcdtest -t upload
// Wire the LCD under test to SDA=D18, SCL=D19, VCC=5V/VIN, GND=GND.

#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

#define TEST_SDA 18
#define TEST_SCL 19

static LiquidCrystal_I2C* lcd = nullptr;

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("\n=== LCD HelloWorld test ===");
  Serial.printf("Scanning I2C bus SDA=%d SCL=%d ...\n", TEST_SDA, TEST_SCL);

  Wire.begin(TEST_SDA, TEST_SCL);
  delay(100);

  uint8_t found = 0;
  for (uint8_t addr = 0x08; addr < 0x78; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf("[i2c] found device @ 0x%02X\n", addr);
      if (!found) found = addr;
    }
  }
  if (!found) {
    Serial.println("[i2c] no device found - check SDA/SCL/VCC/GND");
    return;
  }

  lcd = new LiquidCrystal_I2C(found, 16, 2);
  lcd->init();
  lcd->backlight();
  lcd->clear();
  lcd->setCursor(0, 0);
  lcd->print("Hello, world!");
  lcd->setCursor(0, 1);
  lcd->print("LCD TEST OK");
  Serial.printf("Initialized LCD at 0x%02X and wrote Hello, world!\n", found);
}

void loop() {
  if (!lcd) {
    delay(1000);
    return;
  }
  static unsigned long last = 0;
  static int count = 0;
  if (millis() - last >= 1000) {
    last = millis();
    char buf[17];
    snprintf(buf, sizeof buf, "uptime %5ds   ", count++);
    lcd->setCursor(0, 1);
    lcd->print(buf);
  }
  delay(10);
}
