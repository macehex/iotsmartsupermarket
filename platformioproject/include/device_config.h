#ifndef DEVICE_CONFIG_H
#define DEVICE_CONFIG_H

#define DEV_PRICE_TAG 1
#define DEV_FRIDGE    2
#define DEV_FREEZER   3
#define DEV_LIGHT     4

#define DEVICE_TYPE DEV_PRICE_TAG

#if DEVICE_TYPE == DEV_PRICE_TAG
    #define HAS_EPAPER
    #define HAS_BUTTON
#elif DEVICE_TYPE == DEV_FRIDGE || DEVICE_TYPE == DEV_FREEZER
    #define HAS_LCD
    #define HAS_THERMOSTAT
#elif DEVICE_TYPE == DEV_LIGHT
    #define HAS_LIGHT
#else
    #error "Unknown DEVICE_TYPE"
#endif

#endif