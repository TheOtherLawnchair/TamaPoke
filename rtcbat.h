#pragma once
#include <Arduino.h>

// Shared I2C (Wire) bus mutex protecting CST9217 touch, AXP2101 PMU,
// PCF85063 RTC, and ES8311 codec across FreeRTOS tasks/cores.
bool i2cLock(uint32_t timeoutMs = 50);
void i2cUnlock();

// RTC PCF85063: time persists as long as the board has power
bool rtcBegin();
uint32_t rtcEpoch();             // unix seconds; 0 if the RTC is not valid
void rtcSetEpoch(uint32_t e);

// PMU AXP2101: battery state
bool batBegin();
void pmuEnablePanel();           // turns on BLDO1 (OLED VDD 3.3V); call before gfx->begin()
int batPercent();                // 0-100, -1 if no battery is connected
bool batCharging();
bool usbPresent();

// AXP2101 PWR button: long press 4s = physical power-off (RTC stays alive);
// the short press is captured by the firmware (screen on/off)
void pwrSetup();
bool pwrShortPressed();  // poll in the loop
