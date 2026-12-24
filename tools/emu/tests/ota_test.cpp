// Unit tests for Wi-Fi / OTA helpers (version comparison, 3 AM auto-check
// gating, battery safety, manifest.json parsing, and QR code encoding).
#include "Arduino.h"
#include "Preferences.h"
#include "ota.h"
#include "qr.h"
#include <cstdio>
#include <cstring>

uint32_t g_seed = 42;
FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
bool wasPressed = false;
uint32_t millis() { return 0; }
void sfxPlay(uint8_t) {}
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

static int bad = 0;
static void ck(bool ok, const char *w) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", w);
  if (!ok) bad++;
}

int main() {
  // 1. Semantic version comparison
  ck(otaVersionNewer("3.42", "3.41"), "3.42 > 3.41");
  ck(otaVersionNewer("3.100", "3.99"), "3.100 > 3.99 (numeric, not lexicographic)");
  ck(otaVersionNewer("4.0", "3.99"), "4.0 > 3.99");
  ck(otaVersionNewer("v3.42.1", "3.42"), "v3.42.1 > 3.42");
  ck(!otaVersionNewer("3.42", "3.42"), "3.42 == 3.42 is not newer");
  ck(!otaVersionNewer("3.41", "3.42"), "3.41 < 3.42 is not newer");
  ck(!otaVersionNewer("", "3.42"), "empty remote version rejected");
  ck(!otaVersionNewer("bad", "3.42"), "malformed remote version rejected");

  // 2. Manifest JSON parser
  {
    const char *sample =
      "{\n"
      "  \"name\": \"TamaPoke\",\n"
      "  \"version\": \"3.43\",\n"
      "  \"dex_count\": 809,\n"
      "  \"app_path\": \"firmware/app.bin\",\n"
      "  \"app_size\": 2100000,\n"
      "  \"sha256\": \"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"\n"
      "}";
    char ver[16] = "", path[64] = "", sha[68] = "";
    ck(otaParseManifest(sample, ver, sizeof(ver), path, sizeof(path), sha, sizeof(sha)),
       "manifest.json parses cleanly");
    ck(strcmp(ver, "3.43") == 0, "extracts version");
    ck(strcmp(path, "firmware/app.bin") == 0, "extracts app_path");
    ck(strlen(sha) == 64 && strncmp(sha, "0123456789abcdef", 16) == 0,
       "extracts 64-char sha256");

    // Backwards-compatible manifest without app_path/sha256 falls back to firmware/app.bin
    const char *legacy = "{\"version\":\"3.45\"}";
    ck(otaParseManifest(legacy, ver, sizeof(ver), path, sizeof(path), sha, sizeof(sha)) &&
       strcmp(ver, "3.45") == 0 && strcmp(path, "firmware/app.bin") == 0 && sha[0] == 0,
       "manifest without app_path/sha256 falls back cleanly");
  }

  // 3. 3:00 AM auto-check gating & battery safety (>= 25% or USB/charging)
  {
    const uint32_t DAY_BASE = 20450UL * 86400UL;
    const uint32_t AT_3AM   = DAY_BASE + 3UL * 3600UL + 120UL;
    const uint32_t AT_2AM   = DAY_BASE + 2UL * 3600UL;
    const uint32_t AT_NOON  = DAY_BASE + 12UL * 3600UL;

    ck(otaCanAutoCheck(true, "HomeWiFi", AT_3AM, 0, 50, false, true),
       "3 AM + Auto-OTA + SSID + 50% battery + safe screen triggers check");
    ck(otaCanAutoCheck(true, "HomeWiFi", AT_3AM, 0, 10, true, true),
       "3 AM + 10% battery + USB plugged in triggers check");
    ck(!otaCanAutoCheck(true, "HomeWiFi", AT_3AM, 0, 24, false, true),
       "24% battery unplugged is blocked from OTA flashing");
    ck(otaCanAutoCheck(true, "HomeWiFi", AT_3AM, 0, 25, false, true),
       "25% battery unplugged meets exact threshold");
    ck(!otaCanAutoCheck(false, "HomeWiFi", AT_3AM, 0, 100, true, true),
       "disabled Auto-OTA checkbox blocks 3 AM check");
    ck(!otaCanAutoCheck(true, "", AT_3AM, 0, 100, true, true),
       "missing SSID blocks 3 AM check");
    ck(!otaCanAutoCheck(true, "HomeWiFi", AT_2AM, 0, 100, true, true) &&
       !otaCanAutoCheck(true, "HomeWiFi", AT_NOON, 0, 100, true, true),
       "non-3 AM hours never trigger auto-check");
    ck(!otaCanAutoCheck(true, "HomeWiFi", AT_3AM, AT_3AM / 86400UL, 100, true, true),
       "same RTC day does not check twice");
    ck(!otaCanAutoCheck(true, "HomeWiFi", AT_3AM, 0, 100, true, false),
       "unsafe screen (battle/minigame) defers auto-check");
  }

  // 4. QR code encoding for both portal payloads
  {
    QrCode qAp, qUrl;
    ck(qrEncode(OTA_AP_QR, qAp) && qAp.size == 25,
       "Step 1 hotspot QR encodes cleanly as 25x25 Version 2 QR");
    ck(qrEncode(OTA_URL_QR, qUrl) && qUrl.size == 25,
       "Step 2 setup URL QR encodes cleanly as 25x25 Version 2 QR");
    // Finder pattern top-left 7x7 outer ring is dark, inner ring at (1,1) is light, center (3,3) is dark
    ck(qAp.get(0, 0) && !qAp.get(1, 1) && qAp.get(3, 3) && qAp.get(6, 6),
       "QR finder pattern geometry is valid");
  }

  printf("\n%s (%d failures)\n", bad ? "FAIL" : "ALL PASS", bad);
  return bad ? 1 : 0;
}
