#ifndef DEVICE_CONFIG_H
#define DEVICE_CONFIG_H

#define DEV_PRICE_TAG 1
#define DEV_FRIDGE    2
#define DEV_FREEZER   3
#define DEV_LIGHT     4
#define DEV_COMBO     5

#define PROD_BEEF       1
#define PROD_CHICKEN    2
#define PROD_BELLPEPPER 3
#define PROD_CARROTS    4

// DEV_COMBO runs thermostat + price tag together on one ESP32:
//   temp LCD  = temperature / setpoint on Wire1 (SDA=21, SCL=22, default 0x27)
//   price LCD = product price tag on Wire (SDA=18, SCL=19, default 0x27)
#define DEVICE_TYPE  DEV_COMBO
#define PRODUCT_TYPE PROD_CHICKEN

#if DEVICE_TYPE == DEV_PRICE_TAG
    #define HAS_PRICE_TAG
    #define HAS_BUTTON
    #define USE_THINGSPEAK
#elif DEVICE_TYPE == DEV_FRIDGE || DEVICE_TYPE == DEV_FREEZER
    #define HAS_LCD
    #define HAS_THERMOSTAT
    #define USE_THINGSPEAK
#elif DEVICE_TYPE == DEV_LIGHT
    #define HAS_LIGHT
#elif DEVICE_TYPE == DEV_COMBO
    #define HAS_LCD
    #define HAS_PRICE_TAG
    #define HAS_THERMOSTAT
    #define HAS_BUTTON
    #define USE_THINGSPEAK
#else
    #error "Unknown DEVICE_TYPE"
#endif

// Preferred LCD addresses (detected automatically at boot). Each LCD has its
// own I2C bus in DEV_COMBO, so both can safely use 0x27.
#define LCD_TEMP_ADDR  0x27
#define LCD_PRICE_ADDR 0x27

#endif
