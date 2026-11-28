#ifndef EINK_H
#define EINK_H

#include <Arduino.h>

void einkInit();
void einkShowPrice(const char* label, int priceCents, int baseCents);

#endif