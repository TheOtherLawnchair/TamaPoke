// Host versions of the three hardware modules. The sprite loader is the real
// TPK2/TPTH parser, just reading from a directory instead of the SD card.
#include "Arduino.h"
#include "sdmon.h"
#include "rtcbat.h"
#include "audio.h"
#include "linknow.h"
#include <cstdio>
#include <string>

// Baked in by build.sh from the repo location; --sprites <dir> overrides it.
#ifndef SPRITE_DIR
#define SPRITE_DIR "../sdcard/mons"
#endif
static std::string g_spriteDir = SPRITE_DIR;
void emuSetSpriteDir(const char *d) { g_spriteDir = d; }

bool i2cLock(uint32_t) { return true; }
void i2cUnlock() {}
bool sdReady = true;
bool sdDirty = false;
// The firmware rescans region art when a pack lands over PUT. There is no card
// here and no PUT path, so the flag never sets and the scan is a no-op -- but both
// symbols are referenced from loop(), so they have to exist to link.
bool sdArtDirty = false;
void sdScanRegionArt(bool) {}
SdThumbs thumbs;

static uint8_t *slurp(const std::string &path, uint32_t *size) {
  FILE *f = fopen(path.c_str(), "rb");
  if (!f) return nullptr;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (n <= 0) { fclose(f); return nullptr; }
  uint8_t *b = (uint8_t *)malloc(n);
  if (!b || fread(b, 1, n, f) != (size_t)n) { free(b); fclose(f); return nullptr; }
  fclose(f);
  *size = (uint32_t)n;
  return b;
}

bool PmdMon::load(int16_t dexNum, bool shiny) {
  if (dexNum < 1 || dexNum > 999) return false;
  unload();
  char p[512];
  snprintf(p, sizeof(p), "%s/p%s%03u.bin", g_spriteDir.c_str(), shiny ? "s" : "", (unsigned)dexNum);
  uint32_t size = 0;
  blob = slurp(p, &size);
  if (!blob) {
    snprintf(p, sizeof(p), "%s/p%03u.bin", g_spriteDir.c_str(), (unsigned)dexNum);
    blob = slurp(p, &size);
  }
  if (!blob) return false;
  if (size < 7 || memcmp(blob, "TPK2", 4) != 0) { unload(); return false; }

  uint8_t nActs = blob[4];
  memcpy(&palCount, blob + 5, 2);
  if (palCount > 256 || (uint32_t)7 + palCount * 2 > size) { unload(); return false; }
  memcpy(pal, blob + 7, palCount * 2);

  const uint8_t *q = blob + 7 + palCount * 2, *end = blob + size;
  for (uint8_t i = 0; i < nActs && q + 4 <= end; i++) {
    uint8_t id = q[0], w = q[1], h = q[2], nf = q[3];
    q += 4;
    if (id >= PMD_NACTS || nf > 24) { unload(); return false; }
    uint32_t bytes = (uint32_t)nf * 2 + (uint32_t)w * h * nf;
    if (w == 0 || h == 0 || nf == 0 || q + bytes > end) { unload(); return false; }
    PmdAct &a = acts[id];
    a.w = w; a.h = h; a.frames = nf;
    for (uint8_t k = 0; k < nf; k++) { a.ms[k] = q[0] | (q[1] << 8); q += 2; }
    a.data = q;
    q += (uint32_t)w * h * nf;
    uint8_t base = 1;
    for (uint8_t f = 0; f < nf; f++) {
      const uint8_t *fr = a.data + (uint32_t)f * w * h;
      for (int r = h - 1; r >= 0; r--) {
        bool any = false;
        for (int c = 0; c < w && !any; c++) if (fr[r * w + c] != 0xFF) any = true;
        if (any) { if (r + 1 > base) base = r + 1; break; }
      }
    }
    a.base = base;
  }
  dex = dexNum;
  loaded = true;
  return true;
}

void PmdMon::unload() {
  if (blob) { free(blob); blob = nullptr; }
  for (auto &a : acts) { a.w = a.h = a.frames = a.base = 0; a.data = nullptr; }
  loaded = false;
}

bool SdThumbs::load() {
  uint32_t size = 0;
  data = slurp(g_spriteDir + "/thumbs.bin", &size);
  if (!data) { Serial.println("emu: no thumbs.bin"); return false; }
  if (memcmp(data, "TPTH", 4) != 0) { free(data); data = nullptr; return false; }
  memcpy(&count, data + 4, 2);
  loaded = true;
  Serial.printf("emu: thumbnails loaded: %u\n", count);
  return true;
}

const uint8_t *SdThumbs::get(int16_t dex) const {
  if (!loaded || dex < 1 || dex > count) return nullptr;
  uint32_t off;
  memcpy(&off, data + 6 + 4 * (dex - 1), 4);
  return data + off;
}

bool SdMon::load(int16_t, bool) { return false; }   // legacy TPK1 path unused
void SdMon::unload() { if (data) { free(data); data = nullptr; } loaded = false; }
bool sdBegin() {
  Serial.printf("emu: sprites from %s\n", g_spriteDir.c_str());
  return true;
}
bool sdSerialCommand(const String &) { return false; }

// --- RTC / battery / PMU ---
static uint32_t g_epoch = 0;
bool rtcBegin() { return true; }
uint32_t rtcEpoch() { return g_epoch + millis() / 1000; }
void rtcSetEpoch(uint32_t e) { g_epoch = e - millis() / 1000; }
bool batBegin() { return true; }
void pmuEnablePanel() {}
int batPercent() { return 87; }
bool batCharging() { return false; }
bool usbPresent() { return true; }
void pwrSetup() {}
bool pwrShortPressed() { return false; }

// --- audio (silent) ---
void audioBegin(bool) {}
void sfxPlay(uint8_t) {}
// remembers the last request so tests can see which creature was asked to cry
int16_t g_emuLastCry = 0; int g_emuCryCount = 0;
void audioCry(int16_t dex) { g_emuLastCry = dex; g_emuCryCount++; }
// no radio here; the protocol itself is exercised by tests/link_test.cpp
struct Link;
// No radio here at all, which is why lossy_test drives Link directly instead
// of going through this.
bool linkNowBegin(Link *) { return false; }
void linkNowEnd() {}
bool linkNowUp() { return false; }
void linkNowPoll() {}
static LinkNowStats gNoStats;
const LinkNowStats &linkNowStats() { return gNoStats; }
// audio is silent here, but the sketch calls these, so they have to exist
static uint8_t g_emuVol = 50, g_emuMusic = 0;
void audioMusic(uint8_t id) { g_emuMusic = id; }
// the jukebox is silent too; names come from the same table the board uses
#include "../../music.h"
void audioPlayTrack(uint8_t track) { g_emuMusic = (track < MUSIC_TRACKS) ? 16 + track : 0; }
uint8_t audioTrackCount() { return MUSIC_TRACKS; }
uint8_t audioCurrentTrack() {
  return (g_emuMusic >= 16 && g_emuMusic < 16 + MUSIC_TRACKS) ? (uint8_t)(g_emuMusic - 16) : 0xFF;
}
const char *audioTrackName(uint8_t track) {
  return (track < MUSIC_TRACKS) ? MUSIC_TBL[track].name : "";
}
void audioSetVolume(uint8_t v) { g_emuVol = v > 100 ? 100 : v; }
void audioSaveVolume() {}
uint8_t audioVolume() { return g_emuVol; }
// remembered, so a test can check that a muted jukebox does not count as music
static bool g_emuSnd = true;
void audioSetEnabled(bool on) { g_emuSnd = on; }
bool audioEnabled() { return g_emuSnd; }

// Why the last run ended. The tests link this file but not main_sdl.cpp, so the
// state lives here and the GUI sets it after reading a simulated crash.
static int g_resetReason = ESP_RST_POWERON;
esp_reset_reason_t emuResetReason() { return g_resetReason; }
void emuSetResetReason(int r) { g_resetReason = r; }

// --- OTA / Wi-Fi host stubs (persist in emulator NVS, simulate portal/check) ---
#include "../../ota.h"
#include "Preferences.h"

OtaConfig gOta;
static bool gEmuPortalOn = false;
static int  gEmuPortalSta = 0;
static bool gEmuPortalSaved = false;

void otaMarkBootValid() {}
void otaLoad() {
  Preferences p;
  if (!p.begin("tamapoke", true)) return;
  gOta.ssid[0] = 0;
  gOta.pass[0] = 0;
  p.getString("wf_ssid", gOta.ssid, sizeof(gOta.ssid));
  p.getString("wf_pass", gOta.pass, sizeof(gOta.pass));
  gOta.autoOta = p.getBool("ota_auto", false);
  gOta.lastCheckDay = p.getUInt("ota_day", 0);
  p.end();
}
void otaSaveWifi(const char *ssid, const char *pass, bool autoOn) {
  strncpy(gOta.ssid, ssid ? ssid : "", sizeof(gOta.ssid) - 1);
  gOta.ssid[sizeof(gOta.ssid) - 1] = 0;
  strncpy(gOta.pass, pass ? pass : "", sizeof(gOta.pass) - 1);
  gOta.pass[sizeof(gOta.pass) - 1] = 0;
  gOta.autoOta = autoOn;
  Preferences p;
  if (p.begin("tamapoke", false)) {
    p.putString("wf_ssid", gOta.ssid);
    p.putString("wf_pass", gOta.pass);
    p.putBool("ota_auto", gOta.autoOta);
    p.end();
  }
}
void otaSetAuto(bool on) {
  gOta.autoOta = on;
  Preferences p;
  if (p.begin("tamapoke", false)) { p.putBool("ota_auto", on); p.end(); }
}
void otaSetLastCheckDay(uint32_t day) {
  gOta.lastCheckDay = day;
  Preferences p;
  if (p.begin("tamapoke", false)) { p.putUInt("ota_day", day); p.end(); }
}
void otaClearWifi() { otaSaveWifi("", "", false); }
bool otaPortalStart() { gEmuPortalOn = true; gEmuPortalSta = 0; gEmuPortalSaved = false; gOta.lastStatus = OTA_PORTAL; return true; }
void otaPortalPoll() {}
void otaPortalStop() { gEmuPortalOn = false; gEmuPortalSta = 0; }
bool otaPortalActive() { return gEmuPortalOn; }
int  otaPortalStations() { return gEmuPortalOn ? gEmuPortalSta : 0; }
bool otaPortalSaved() { return gEmuPortalSaved; }
OtaStatus otaRunCheck(const char *curVer, OtaProgressCb cb) {
  (void)curVer;
  if (!gOta.ssid[0]) { gOta.lastStatus = OTA_ERR_NO_WIFI; return OTA_ERR_NO_WIFI; }
  if (cb) { cb(OTA_CONNECTING, "", 50); cb(OTA_CHECKING, "", 0); }
  gOta.lastStatus = OTA_UP_TO_DATE;
  return OTA_UP_TO_DATE;
}

// --- Private-Group Community host transport (real HTTP via libcurl in emu) ---
#include "../../social.h"
#ifdef TAMAPOKE_USE_CURL
#include <curl/curl.h>
#include <thread>
#include <mutex>
#include <atomic>

static std::mutex gEmuSocMux;
static std::atomic<bool> gEmuSocBusy{ false };
static std::atomic<bool> gEmuSocDone{ false };
static SocialSyncState gEmuSocRes = SOC_SYNC_IDLE;
static std::string gEmuSocBody;

static size_t curlWriteCb(char *ptr, size_t size, size_t nmemb, void *userdata) {
  auto *out = (std::string *)userdata;
  out->append(ptr, size * nmemb);
  return size * nmemb;
}

bool socialTriggerSync(const Pet &p, const Party &pty, uint32_t nowEpoch, bool manual) {
  (void)manual;
  if (!gSocialCfg.configured() || gEmuSocBusy.load()) return false;
  char reqBuf[8192];
  size_t reqLen = socialBuildSyncJson(reqBuf, sizeof(reqBuf), p, pty, nowEpoch);
  std::string url = std::string(gSocialCfg.serverUrl) + "/sync";
  std::string payload(reqBuf, reqLen);

  gEmuSocBusy.store(true);
  gEmuSocDone.store(false);
  gSocial.syncState = SOC_SYNC_BUSY;

  std::thread([url, payload]() {
    std::string resp;
    SocialSyncState st = SOC_SYNC_ERR_NET;
    CURL *curl = curl_easy_init();
    if (curl) {
      struct curl_slist *hdrs = curl_slist_append(nullptr, "Content-Type: application/json");
      curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
      curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
      curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload.c_str());
      curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)payload.size());
      curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)SOCIAL_HTTP_TIMEOUT_MS);
      curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, (long)SOCIAL_HTTP_TIMEOUT_MS);
      curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCb);
      curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp);
      CURLcode rc = curl_easy_perform(curl);
      long httpCode = 0;
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);
      if (rc == CURLE_OK) {
        if (httpCode == 200) st = SOC_SYNC_OK;
        else if (httpCode == 403) st = SOC_SYNC_ERR_AUTH;
        else st = SOC_SYNC_ERR_NET;
      }
      curl_slist_free_all(hdrs);
      curl_easy_cleanup(curl);
    }
    {
      std::lock_guard<std::mutex> lk(gEmuSocMux);
      gEmuSocBody = std::move(resp);
      gEmuSocRes = st;
    }
    gEmuSocDone.store(true);
    gEmuSocBusy.store(false);
  }).detach();
  return true;
}

bool socialSyncBusy() { return gEmuSocBusy.load(); }

bool socialConsumeSyncResult(Pet &p, Party &pty, uint32_t nowEpoch) {
  if (!gEmuSocDone.load()) return false;
  std::string body;
  SocialSyncState st;
  {
    std::lock_guard<std::mutex> lk(gEmuSocMux);
    body = std::move(gEmuSocBody);
    st = gEmuSocRes;
  }
  gEmuSocDone.store(false);
  bool ok = false;
  if (st == SOC_SYNC_OK && !body.empty()) {
    ok = socialApplySyncJson(body.c_str(), p, pty, nowEpoch);
  }
  if (!ok) {
    gSocial.syncState = (st == SOC_SYNC_OK) ? SOC_SYNC_ERR_NET : st;
    if (gSocial.failStreak < 6) gSocial.failStreak++;
    if (nowEpoch > 0) gSocial.nextRetryEpoch = nowEpoch + socialBackoffSec(gSocial.failStreak);
  }
  return true;
}
#else
bool socialTriggerSync(const Pet &, const Party &, uint32_t, bool) { return false; }
bool socialSyncBusy() { return false; }
bool socialConsumeSyncResult(Pet &, Party &, uint32_t) { return false; }
#endif
