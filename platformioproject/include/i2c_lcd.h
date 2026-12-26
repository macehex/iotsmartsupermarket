#ifndef I2C_LCD_H
#define I2C_LCD_H

#include <Arduino.h>
#include <Wire.h>

// Minimal HD44780 LCD driver over a PCF8574 I2C backpack.
// Unlike LiquidCrystal_I2C (which hardcodes the global Wire instance), this
// driver takes any TwoWire bus so the ESP32 can drive a second LCD on Wire1
// even when both backpacks use the same I2C address (e.g. 0x27).

#define LCD_CLEARDISPLAY   0x01
#define LCD_RETURNHOME     0x02
#define LCD_ENTRYMODESET   0x04
#define LCD_DISPLAYCONTROL 0x08
#define LCD_FUNCTIONSET    0x20
#define LCD_SETDDRAMADDR   0x80

#define LCD_ENTRYLEFT          0x02
#define LCD_ENTRYSHIFTDECREMENT 0x00
#define LCD_DISPLAYON          0x04
#define LCD_CURSOROFF          0x00
#define LCD_BLINKOFF           0x00
#define LCD_4BITMODE           0x00
#define LCD_2LINE              0x08
#define LCD_1LINE              0x00
#define LCD_5x8DOTS            0x00
#define LCD_5x10DOTS           0x04

#define LCD_BACKLIGHT    0x08
#define LCD_NOBACKLIGHT  0x00
#define LCD_EN           0x04
#define LCD_RS           0x01

class I2CLcd {
public:
  I2CLcd(TwoWire& wire, uint8_t addr, uint8_t cols = 16, uint8_t rows = 2);

  void init();
  void clear();
  void home();
  void backlight();
  void noBacklight();
  void setCursor(uint8_t col, uint8_t row);
  size_t write(uint8_t value);
  size_t print(const char* s);

private:
  void send(uint8_t value, uint8_t mode);
  void command(uint8_t value);
  void write4bits(uint8_t value);
  void expanderWrite(uint8_t data);
  void pulseEnable(uint8_t data);

  TwoWire& _wire;
  uint8_t _addr;
  uint8_t _cols;
  uint8_t _rows;
  uint8_t _backlightval;
  uint8_t _displayfunction;
};

#endif
