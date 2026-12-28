#include "rtcbat.h"
#include "pin_config.h"  // define XPOWERS_CHIP_AXP2101
#include <Wire.h>
#include <time.h>
#include <SensorPCF85063.hpp>
#include <XPowersLib.h>
#ifdef ESP_PLATFORM
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#endif

static SensorPCF85063 rtc;
static XPowersPMU pmu;
static bool rtcOk = false;
static bool pmuOk = false;

#ifdef ESP_PLATFORM
static SemaphoreHandle_t gI2cMux = nullptr;
bool i2cLock(uint32_t timeoutMs) {
  if (!gI2cMux) gI2cMux = xSemaphoreCreateMutex();
  if (!gI2cMux) return true;
  return xSemaphoreTake(gI2cMux, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}
void i2cUnlock() {
  if (gI2cMux) xSemaphoreGive(gI2cMux);
}
#else
bool i2cLock(uint32_t) { return true; }
void i2cUnlock() {}
#endif

// Cache PCF85063 I2C reads for 30 s and advance by millis() in between.
// CST9217 (touch), AXP2101 (PMU), ES8311 (audio), and PCF85063 (RTC) all share
// Wire; polling the RTC over I2C inside loop()/render() saturates the bus and
// causes touch/swipe stutter and wake-up hitches.
static uint32_t rtcCacheEpoch = 0;
static uint32_t rtcCacheMs = 0;
static bool rtcCacheValid = false;

bool rtcBegin() {
  if (!i2cLock(100)) return false;
  rtcOk = rtc.begin(Wire, IIC_SDA, IIC_SCL);
  i2cUnlock();
  rtcCacheValid = false;
  if (!rtcOk) Serial.println("PCF85063 not detected");
  return rtcOk;
}

uint32_t rtcEpoch() {
  if (!rtcOk) return 0;
  uint32_t now = millis();
  if (rtcCacheValid && (now - rtcCacheMs) < 30000UL) {
    return rtcCacheEpoch ? (rtcCacheEpoch + (now - rtcCacheMs) / 1000UL) : 0;
  }
  if (!i2cLock(50)) {
    return rtcCacheValid && rtcCacheEpoch ? (rtcCacheEpoch + (now - rtcCacheMs) / 1000UL) : 0;
  }
  RTC_DateTime t = rtc.getDateTime();
  i2cUnlock();
  rtcCacheMs = now;
  rtcCacheValid = true;
  if (t.getYear() < 2025 || t.getYear() > 2120) {
    rtcCacheEpoch = 0;
    return 0;  // no valid time
  }
  struct tm tmv = {};
  tmv.tm_year = t.getYear() - 1900;
  tmv.tm_mon = t.getMonth() - 1;
  tmv.tm_mday = t.getDay();
  tmv.tm_hour = t.getHour();
  tmv.tm_min = t.getMinute();
  tmv.tm_sec = t.getSecond();
  time_t e = mktime(&tmv);  // default TZ = UTC, consistent with gmtime_r
  rtcCacheEpoch = e > 0 ? (uint32_t)e : 0;
  return rtcCacheEpoch;
}

void rtcSetEpoch(uint32_t e) {
  if (!rtcOk) return;
  time_t tt = e;
  struct tm tmv;
  gmtime_r(&tt, &tmv);
  if (i2cLock(100)) {
    rtc.setDateTime(RTC_DateTime(tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                                 tmv.tm_hour, tmv.tm_min, tmv.tm_sec));
    i2cUnlock();
  }
  rtcCacheEpoch = e;
  rtcCacheMs = millis();
  rtcCacheValid = true;
}

bool batBegin() {
  if (!i2cLock(100)) return false;
  pmuOk = pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, IIC_SDA, IIC_SCL);
  i2cUnlock();
  if (!pmuOk) Serial.println("AXP2101 not detected");
  return pmuOk;
}

// Powers up the AMOLED supply. On the Waveshare 1.75 the panel (OLED VDD)
// hangs off the AXP2101's BLDO1 rail at 3.3V. The firmware assumed it was
// on; if the PMU resets (total drain), BLDO1 stays OFF and the screen
// looks black even though the rest works. It must be called BEFORE gfx->begin().
void pmuEnablePanel() {
  if (!i2cLock(100)) return;
  if (!pmu.begin(Wire, AXP2101_SLAVE_ADDRESS, IIC_SDA, IIC_SCL)) {
    i2cUnlock();
    Serial.println("AXP2101 not detected (pmuEnablePanel)");
    return;
  }
  pmu.setBLDO1Voltage(3300);   // OLED VDD
  pmu.enableBLDO1();
  i2cUnlock();
}

// the power state (I2C) is cached ~2 s: reading it on every loop frame
// added useless I2C traffic and could oscillate (brightness flicker)
static uint32_t powerCacheT = 0;
static int cachedPct = -1;
static bool cachedCharging = false, cachedUsb = true;

static void refreshPower() {
  uint32_t now = millis();
  if (powerCacheT && now - powerCacheT < 2000) return;
  powerCacheT = now ? now : 1;
  if (!pmuOk) { cachedPct = -1; cachedCharging = false; cachedUsb = true; return; }
  if (!i2cLock(50)) return;
  cachedPct = pmu.isBatteryConnect() ? pmu.getBatteryPercent() : -1;
  cachedCharging = pmu.isCharging();
  cachedUsb = pmu.isVbusIn();
  i2cUnlock();
}

int batPercent() { refreshPower(); return cachedPct; }
bool batCharging() { refreshPower(); return cachedCharging; }
bool usbPresent() { refreshPower(); return cachedUsb; }

void pwrSetup() {
  if (!pmuOk || !i2cLock(100)) return;
  pmu.setPowerKeyPressOffTime(XPOWERS_POWEROFF_4S);
  pmu.disableIRQ(XPOWERS_AXP2101_ALL_IRQ);
  pmu.enableIRQ(XPOWERS_AXP2101_PKEY_SHORT_IRQ);
  pmu.clearIrqStatus();
  i2cUnlock();
}

bool pwrShortPressed() {
  if (!pmuOk || !i2cLock(50)) return false;
  pmu.getIrqStatus();
  bool hit = pmu.isPekeyShortPressIrq();
  if (hit) pmu.clearIrqStatus();
  i2cUnlock();
  return hit;
}
