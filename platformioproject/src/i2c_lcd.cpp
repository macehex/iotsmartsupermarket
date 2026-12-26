#include "i2c_lcd.h"

I2CLcd::I2CLcd(TwoWire& wire, uint8_t addr, uint8_t cols, uint8_t rows)
    : _wire(wire),
      _addr(addr),
      _cols(cols),
      _rows(rows),
      _backlightval(LCD_NOBACKLIGHT),
      _displayfunction(LCD_4BITMODE | LCD_1LINE | LCD_5x8DOTS) {}

void I2CLcd::init() {
  _displayfunction = LCD_4BITMODE | LCD_1LINE | LCD_5x8DOTS;
  if (_rows > 1) _displayfunction |= LCD_2LINE;

  delay(50);

  // RS and R/W low, backlight off during init (same as LiquidCrystal_I2C).
  // Some PCF8574/HD44780 clones need a full second after power-on before
  // accepting the 4-bit init sequence, otherwise they stay blank.
  expanderWrite(_backlightval);
  delay(1000);

  // HD44780 4-bit initialization sequence
  write4bits(0x30);
  delayMicroseconds(4500);
  write4bits(0x30);
  delayMicroseconds(4500);
  write4bits(0x30);
  delayMicroseconds(150);
  write4bits(0x20);

  command(LCD_FUNCTIONSET | _displayfunction);
  command(LCD_DISPLAYCONTROL | LCD_DISPLAYON | LCD_CURSOROFF | LCD_BLINKOFF);
  clear();
  command(LCD_ENTRYMODESET | LCD_ENTRYLEFT | LCD_ENTRYSHIFTDECREMENT);
  home();
}

void I2CLcd::clear() {
  command(LCD_CLEARDISPLAY);
  delayMicroseconds(2000);
}

void I2CLcd::home() {
  command(LCD_RETURNHOME);
  delayMicroseconds(2000);
}

void I2CLcd::setCursor(uint8_t col, uint8_t row) {
  static const uint8_t rowOffsets[] = {0x00, 0x40, 0x14, 0x54};
  if (row >= _rows) row = _rows - 1;
  command(LCD_SETDDRAMADDR | (col + rowOffsets[row]));
}

void I2CLcd::backlight() {
  _backlightval = LCD_BACKLIGHT;
  expanderWrite(0);
}

void I2CLcd::noBacklight() {
  _backlightval = LCD_NOBACKLIGHT;
  expanderWrite(0);
}

size_t I2CLcd::write(uint8_t value) {
  send(value, LCD_RS);
  return 1;
}

size_t I2CLcd::print(const char* s) {
  size_t n = 0;
  while (*s) {
    send((uint8_t)*s++, LCD_RS);
    n++;
  }
  return n;
}

void I2CLcd::command(uint8_t value) {
  send(value, 0);
}

void I2CLcd::send(uint8_t value, uint8_t mode) {
  uint8_t high = (value & 0xF0) | mode;
  uint8_t low  = ((value << 4) & 0xF0) | mode;
  write4bits(high);
  write4bits(low);
}

void I2CLcd::write4bits(uint8_t value) {
  expanderWrite(value);
  pulseEnable(value);
}

void I2CLcd::expanderWrite(uint8_t data) {
  _wire.beginTransmission(_addr);
  _wire.write((uint8_t)(data | _backlightval));
  _wire.endTransmission();
}

void I2CLcd::pulseEnable(uint8_t data) {
  expanderWrite(data | LCD_EN);
  delayMicroseconds(2);
  expanderWrite(data & ~LCD_EN);
  delayMicroseconds(50);
}
