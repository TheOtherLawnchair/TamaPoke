#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <ctype.h>

// Wi-Fi Captive Portal + Scheduled 3 AM HTTPS OTA updates for TamaPoke.
// Wi-Fi stays completely OFF during normal play and only powers on briefly
// for setup or update checks, then turns immediately back off.

#define OTA_MANIFEST_URL "https://theotherlawnchair.github.io/TamaPoke/web/manifest.json"
#define OTA_BASE_URL     "https://theotherlawnchair.github.io/TamaPoke/web/"
#define OTA_AP_SSID      "TamaPoke-Setup"
#define OTA_AP_QR        "WIFI:T:nopass;S:TamaPoke-Setup;;"
#define OTA_URL_QR       "http://192.168.4.1"
#define OTA_MIN_BAT_PCT  25
#define OTA_AUTO_HOUR    3

enum OtaStatus : uint8_t {
  OTA_IDLE = 0,
  OTA_PORTAL,
  OTA_CONNECTING,
  OTA_CHECKING,
  OTA_DOWNLOADING,
  OTA_VERIFYING,
  OTA_UP_TO_DATE,
  OTA_DONE,
  OTA_ERR_NO_WIFI,
  OTA_ERR_WIFI,
  OTA_ERR_NET,
  OTA_ERR_LOWBAT,
  OTA_ERR_FLASH
};

struct OtaConfig {
  char ssid[33] = "";
  char pass[65] = "";
  bool autoOta = false;
  uint32_t lastCheckDay = 0;
  OtaStatus lastStatus = OTA_IDLE;
  char lastVer[16] = "";
};

extern OtaConfig gOta;

typedef void (*OtaProgressCb)(OtaStatus st, const char *ver, uint8_t pct);

// --- Pure testable helpers (shared identically by ESP32 firmware & host tests) ---

inline bool otaHasBatteryPower(int batPct, bool usbOrChg) {
  return usbOrChg || batPct < 0 || batPct >= OTA_MIN_BAT_PCT;
}

// Compares dotted numeric version strings (e.g. "3.42" > "3.41", "3.100" > "3.99").
// Returns true strictly when remote > local.
inline bool otaVersionNewer(const char *remote, const char *local) {
  if (!remote || !local || !remote[0] || !local[0]) return false;
  const char *r = remote, *l = local;
  if (*r == 'v' || *r == 'V') r++;
  if (*l == 'v' || *l == 'V') l++;
  if (!isdigit((unsigned char)*r) || !isdigit((unsigned char)*l)) return false;
  for (int part = 0; part < 4; part++) {
    uint32_t rv = 0, lv = 0;
    bool rHas = false, lHas = false;
    while (isdigit((unsigned char)*r)) { rv = rv * 10u + (uint32_t)(*r - '0'); r++; rHas = true; }
    while (isdigit((unsigned char)*l)) { lv = lv * 10u + (uint32_t)(*l - '0'); l++; lHas = true; }
    if (!rHas && !lHas) break;
    if (rv != lv) return rv > lv;
    if (*r == '.') r++;
    else if (*r != '\0') return false;
    if (*l == '.') l++;
    else if (*l != '\0') return false;
  }
  return false;
}

// True when a 3:00 AM automatic OTA check should fire right now.
inline bool otaCanAutoCheck(bool autoEnabled, const char *ssid,
                            uint32_t nowEpoch, uint32_t lastCheckDay,
                            int batPct, bool usbOrChg, bool safeScreen) {
  if (!autoEnabled || !ssid || !ssid[0]) return false;
  if (nowEpoch == 0 || !safeScreen) return false;
  uint32_t day = nowEpoch / 86400UL;
  if (day == lastCheckDay) return false;
  uint8_t hour = (uint8_t)((nowEpoch / 3600UL) % 24UL);
  if (hour != OTA_AUTO_HOUR) return false;
  return otaHasBatteryPower(batPct, usbOrChg);
}

// Lightweight JSON string value extractor for manifest.json (no heap, no parser lib).
inline bool otaJsonExtractStr(const char *json, const char *key, char *out, size_t outSz) {
  if (!json || !key || !out || outSz < 2) return false;
  out[0] = 0;
  char pat[36];
  size_t klen = strlen(key);
  if (klen + 3 >= sizeof(pat)) return false;
  pat[0] = '"';
  memcpy(pat + 1, key, klen);
  pat[klen + 1] = '"';
  pat[klen + 2] = 0;
  const char *p = json;
  while ((p = strstr(p, pat)) != nullptr) {
    p += klen + 2;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != ':') continue;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') continue;
    p++;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < outSz) {
      if (*p == '\\' && p[1]) p++;
      out[i++] = *p++;
    }
    out[i] = 0;
    return i > 0;
  }
  return false;
}

inline bool otaParseManifest(const char *json,
                             char *verOut, size_t verSz,
                             char *appPathOut, size_t pathSz,
                             char *shaOut, size_t shaSz) {
  if (!json) return false;
  if (!otaJsonExtractStr(json, "version", verOut, verSz)) return false;
  if (appPathOut && pathSz > 0) {
    if (!otaJsonExtractStr(json, "app_path", appPathOut, pathSz)) {
      strncpy(appPathOut, "firmware/app.bin", pathSz - 1);
      appPathOut[pathSz - 1] = 0;
    }
  }
  if (shaOut && shaSz > 0) {
    if (!otaJsonExtractStr(json, "sha256", shaOut, shaSz)) shaOut[0] = 0;
  }
  return true;
}

// --- Platform API (implemented in ota.cpp for ESP32-S3, host_impl.cpp for emulator) ---

void otaMarkBootValid();
void otaLoad();
void otaSaveWifi(const char *ssid, const char *pass, bool autoOn);
void otaSetAuto(bool on);
void otaSetLastCheckDay(uint32_t day);
void otaClearWifi();

bool otaPortalStart();
void otaPortalPoll();
void otaPortalStop();
bool otaPortalActive();
int  otaPortalStations();
bool otaPortalSaved();

OtaStatus otaRunCheck(const char *curVer, OtaProgressCb cb);
