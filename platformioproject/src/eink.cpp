/*
 * eink.ino - e-paper price tag display
 * Wokwi "board-epaper-2in9" (2.9" b/w, 128x296) with the classic GxEPD library.
 *
 * Arduino concatenates sketch.ino first and then eink.ino, so HAS_EPAPER defined
 * in sketch.ino is visible here. The only functions the main sketch calls are:
 *
 *     void einkInit();
 *     void einkShowPrice(const char* label, int priceCents, int baseCents);
 *
 * (primitive arguments only, so the auto-generated prototypes always compile)
 *
 * Wiring (ESP32 DevKit V1):
 *   BUSY -> D23   RST -> D22   DC -> D21   CS -> D15   CLK -> D4   DIN -> D5
 *   VCC -> 3V3    GND -> GND
 */


#include "eink.h"
#include "device_config.h"


#include <GxEPD.h>
#include <GxGDEH029A1/GxGDEH029A1.h>      // 2.9" b/w driver used by the Wokwi part
#include <GxIO/GxIO_SPI/GxIO_SPI.h>
#include <GxIO/GxIO.h>
#include <SPI.h>
#include <Fonts/FreeMonoBold12pt7b.h>
#include <Fonts/FreeMonoBold24pt7b.h>
#include <Fonts/FreeMono9pt7b.h>

#ifdef HAS_EPAPER

#define EPD_CS     15
#define EPD_DC     21
#define EPD_RSET   22
#define EPD_BUSY   23
#define EPD_SCLK   4
#define EPD_MISO   -1                     // not used by the panel
#define EPD_MOSI   5

// Layout (landscape, 296 x 128). The "USD" label sits at (215, 48).
#define EPD_UNIT_X 215
#define EPD_UNIT_Y 48

GxIO_Class io(SPI, EPD_CS, EPD_DC, EPD_RSET);
GxEPD_Class display(io, EPD_RSET, EPD_BUSY);

void einkInit() {
  SPI.begin(EPD_SCLK, EPD_MISO, EPD_MOSI);   // custom SPI pins; must come before display.init()
  display.init();
  display.setRotation(1);                    // landscape
  display.setTextColor(GxEPD_BLACK);
}

// Draws one product price tag. If the current price differs from the base price,
// the old price is shown as "was $x.xx".
void einkShowPrice(const char* label, int priceCents, int baseCents) {
  char big[16], was[24];
  snprintf(big, sizeof big, "$%d.%02d", priceCents / 100, priceCents % 100);

  display.fillScreen(GxEPD_WHITE);

  display.setFont(&FreeMonoBold12pt7b);      // product name
  display.setCursor(8, 24);
  display.print(label);
  display.drawLine(8, 32, 288, 32, GxEPD_BLACK);

  display.setFont(&FreeMono9pt7b);           // currency
  display.setCursor(EPD_UNIT_X, EPD_UNIT_Y);
  display.print("USD");

  display.setFont(&FreeMonoBold24pt7b);      // price
  display.setCursor(8, 85);
  display.print(big);

  if (priceCents != baseCents) {             // discount / change
    snprintf(was, sizeof was, "was $%d.%02d", baseCents / 100, baseCents % 100);
    display.setFont(&FreeMono9pt7b);
    display.setCursor(8, 115);
    display.print(was);
  }

  display.update();                          // push the buffer to the panel (slow, ~2 s)
}

#endif  // HAS_EPAPER
