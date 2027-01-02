#include "ota.h"
#include "social.h"
#include "rtcbat.h"
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <NetworkClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include <SHA2Builder.h>

OtaConfig gOta;

// Root CAs for GitHub Pages (Let's Encrypt ISRG Root X1 + DigiCert Global Root G2),
// valid through 2035-2038. Paired with SHA-256 verification of app.bin from manifest.json.
static const char OTA_ROOT_CAS[] =
"-----BEGIN CERTIFICATE-----\n"
"MIIFazCCA1OgAwIBAgIRAIIQz7DSQONZRGPgu2OCiwAwDQYJKoZIhvcNAQELBQAw\n"
"TzELMAkGA1UEBhMCVVMxKTAnBgNVBAoTIEludGVybmV0IFNlY3VyaXR5IFJlc2Vh\n"
"cmNoIEdyb3VwMRUwEwYDVQQDEwxJU1JHIFJvb3QgWDEwHhcNMTUwNjA0MTEwNDM4\n"
"WhcNMzUwNjA0MTEwNDM4WjBPMQswCQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJu\n"
"ZXQgU2VjdXJpdHkgUmVzZWFyY2ggR3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBY\n"
"MTCCAiIwDQYJKoZIhvcNAQEBBQADggIPADCCAgoCggIBAK3oJHP0FDfzm54rVygc\n"
"h77ct984kIxuPOZXoHj3dcKi/vVqbvYATyjb3miGbESTtrFj/RQSa78f0uoxmyF+\n"
"0TM8ukj13Xnfs7j/EvEhmkvBioZxaUpmZmyPfjxwv60pIgbz5MDmgK7iS4+3mX6U\n"
"A5/TR5d8mUgjU+g4rk8Kb4Mu0UlXjIB0ttov0DiNewNwIRt18jA8+o+u3dpjq+sW\n"
"T8KOEUt+zwvo/7V3LvSye0rgTBIlDHCNAymg4VMk7BPZ7hm/ELNKjD+Jo2FR3qyH\n"
"B5T0Y3HsLuJvW5iB4YlcNHlsdu87kGJ55tukmi8mxdAQ4Q7e2RCOFvu396j3x+UC\n"
"B5iPNgiV5+I3lg02dZ77DnKxHZu8A/lJBdiB3QW0KtZB6awBdpUKD9jf1b0SHzUv\n"
"KBds0pjBqAlkd25HN7rOrFleaJ1/ctaJxQZBKT5ZPt0m9STJEadao0xAH0ahmbWn\n"
"OlFuhjuefXKnEgV4We0+UXgVCwOPjdAvBbI+e0ocS3MFEvzG6uBQE3xDk3SzynTn\n"
"jh8BCNAw1FtxNrQHusEwMFxIt4I7mKZ9YIqioymCzLq9gwQbooMDQaHWBfEbwrbw\n"
"qHyGO0aoSCqI3Haadr8faqU9GY/rOPNk3sgrDQoo//fb4hVC1CLQJ13hef4Y53CI\n"
"rU7m2Ys6xt0nUW7/vGT1M0NPAgMBAAGjQjBAMA4GA1UdDwEB/wQEAwIBBjAPBgNV\n"
"HRMBAf8EBTADAQH/MB0GA1UdDgQWBBR5tFnme7bl5AFzgAiIyBpY9umbbjANBgkq\n"
"hkiG9w0BAQsFAAOCAgEAVR9YqbyyqFDQDLHYGmkgJykIrGF1XIpu+ILlaS/V9lZL\n"
"ubhzEFnTIZd+50xx+7LSYK05qAvqFyFWhfFQDlnrzuBZ6brJFe+GnY+EgPbk6ZGQ\n"
"3BebYhtF8GaV0nxvwuo77x/Py9auJ/GpsMiu/X1+mvoiBOv/2X/qkSsisRcOj/KK\n"
"NFtY2PwByVS5uCbMiogziUwthDyC3+6WVwW6LLv3xLfHTjuCvjHIInNzktHCgKQ5\n"
"ORAzI4JMPJ+GslWYHb4phowim57iaztXOoJwTdwJx4nLCgdNbOhdjsnvzqvHu7Ur\n"
"TkXWStAmzOVyyghqpZXjFaH3pO3JLF+l+/+sKAIuvtd7u+Nxe5AW0wdeRlN8NwdC\n"
"jNPElpzVmbUq4JUagEiuTDkHzsxHpFKVK7q4+63SM1N95R1NbdWhscdCb+ZAJzVc\n"
"oyi3B43njTOQ5yOf+1CceWxG1bQVs5ZufpsMljq4Ui0/1lvh+wjChP4kqKOJ2qxq\n"
"4RgqsahDYVvTH9w7jXbyLeiNdd8XM2w9U/t7y0Ff/9yi0GE44Za4rF2LN9d11TPA\n"
"mRGunUHBcnWEvgJBQl9nJEiU0Zsnvgc/ubhPgXRR4Xq37Z0j4r7g1SgEEzwxA57d\n"
"emyPxgcYxn/eR44/KJ4EBs+lVDR3veyJm+kXQ99b21/+jh5Xos1AnX5iItreGCc=\n"
"-----END CERTIFICATE-----\n"
"-----BEGIN CERTIFICATE-----\n"
"MIIDjjCCAnagAwIBAgIQAzrx5qcRqaC7KGSxHQn65TANBgkqhkiG9w0BAQsFADBh\n"
"MQswCQYDVQQGEwJVUzEVMBMGA1UEChMMRGlnaUNlcnQgSW5jMRkwFwYDVQQLExB3\n"
"d3cuZGlnaWNlcnQuY29tMSAwHgYDVQQDExdEaWdpQ2VydCBHbG9iYWwgUm9vdCBH\n"
"MjAeFw0xMzA4MDExMjAwMDBaFw0zODAxMTUxMjAwMDBaMGExCzAJBgNVBAYTAlVT\n"
"MRUwEwYDVQQKEwxEaWdpQ2VydCBJbmMxGTAXBgNVBAsTEHd3dy5kaWdpY2VydC5j\n"
"b20xIDAeBgNVBAMTF0RpZ2lDZXJ0IEdsb2JhbCBSb290IEcyMIIBIjANBgkqhkiG\n"
"9w0BAQEFAAOCAQ8AMIIBCgKCAQEAuzfNNNx7a8myaJCtSnX/RrohCgiN9RlUyfuI\n"
"2/Ou8jqJkTx65qsGGmvPrC3oXgkkRLpimn7Wo6h+4FR1IAWsULecYxpsMNzaHxmx\n"
"1x7e/dfgy5SDN67sH0NO3Xss0r0upS/kqbitOtSZpLYl6ZtrAGCSYP9PIUkY92eQ\n"
"q2EGnI/yuum06ZIya7XzV+hdG82MHauVBJVJ8zUtluNJbd134/tJS7SsVQepj5Wz\n"
"tCO7TG1F8PapspUwtP1MVYwnSlcUfIKdzXOS0xZKBgyMUNGPHgm+F6HmIcr9g+UQ\n"
"vIOlCsRnKPZzFBQ9RnbDhxSJITRNrw9FDKZJobq7nMWxM4MphQIDAQABo0IwQDAP\n"
"BgNVHRMBAf8EBTADAQH/MA4GA1UdDwEB/wQEAwIBBjAdBgNVHQ4EFgQUTiJUIBiV\n"
"5uNu5g/6+rkS7QYXjzkwDQYJKoZIhvcNAQELBQADggEBAGBnKJRvDkhj6zHd6mcY\n"
"1Yl9PMWLSn/pvtsrF9+wX3N3KjITOYFnQoQj8kVnNeyIv/iPsGEMNKSuIEyExtv4\n"
"NeF22d+mQrvHRAiGfzZ0JFrabA0UWTW98kndth/Jsw1HKj2ZL7tcu7XUIOGZX1NG\n"
"Fdtom/DzMNU+MeKNhJ7jitralj41E6Vf8PlwUHBHQRFXGU7Aj64GxJUTFy8bJZ91\n"
"8rGOmaFvE7FBcf6IKshPECBV1/MUReXgRPTqh5Uykw7+U0b6LJ3/iyK5S9kJRaTe\n"
"pLiaWN0bfVKfjllDiIGknibVb63dDcY3fe0Dkhvld1927jyNxF1WW6LZZm6zNTfl\n"
"MrY=\n"
"-----END CERTIFICATE-----\n";

void otaMarkBootValid() {
  esp_ota_mark_app_valid_cancel_rollback();
}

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
  if (p.begin("tamapoke", false)) {
    p.putBool("ota_auto", gOta.autoOta);
    p.end();
  }
}

void otaSetLastCheckDay(uint32_t day) {
  gOta.lastCheckDay = day;
  Preferences p;
  if (p.begin("tamapoke", false)) {
    p.putUInt("ota_day", gOta.lastCheckDay);
    p.end();
  }
}

void otaClearWifi() {
  otaSaveWifi("", "", false);
}

// ============================================================================
// Phone Captive Portal (TamaPoke-Setup @ 192.168.4.1)
// ============================================================================
static DNSServer *gDns = nullptr;
static WebServer *gWeb = nullptr;
static bool gPortalOn = false;
static bool gPortalSavedFlag = false;
static uint32_t gPortalSaveAt = 0;
static char gScanSsids[12][33];
static int8_t gScanRssi[12];
static uint8_t gScanCount = 0;

static String htmlEscape(const char *s) {
  String out;
  for (; *s; s++) {
    if (*s == '&') out += "&amp;";
    else if (*s == '<') out += "&lt;";
    else if (*s == '>') out += "&gt;";
    else if (*s == '"') out += "&quot;";
    else if (*s == '\'') out += "&#39;";
    else out += *s;
  }
  return out;
}

static void scanNearbyNetworks() {
  gScanCount = 0;
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(true);
  delay(80);
  int n = WiFi.scanNetworks(false, false, false, 180);
  if (n > 0) {
    for (int i = 0; i < n && gScanCount < 12; i++) {
      String s = WiFi.SSID(i);
      if (s.length() == 0 || s.length() > 32) continue;
      bool dup = false;
      for (uint8_t j = 0; j < gScanCount; j++) {
        if (strcmp(gScanSsids[j], s.c_str()) == 0) { dup = true; break; }
      }
      if (dup) continue;
      strncpy(gScanSsids[gScanCount], s.c_str(), 32);
      gScanSsids[gScanCount][32] = 0;
      gScanRssi[gScanCount] = (int8_t)WiFi.RSSI(i);
      gScanCount++;
    }
  }
  WiFi.scanDelete();
}

static void sendPortalRedirect() {
  if (!gWeb) return;
  gWeb->sendHeader("Location", "http://192.168.4.1/", true);
  gWeb->sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
  gWeb->send(302, "text/plain", "");
}

static void handlePortalRoot() {
  if (!gWeb) return;
  String h;
  h.reserve(3200);
  h += "<!DOCTYPE html><html><head><meta charset='utf-8'>"
       "<meta name='viewport' content='width=device-width,initial-scale=1'>"
       "<title>TamaPoke Wi-Fi</title>"
       "<style>body{font-family:system-ui,sans-serif;background:#f2efe1;color:#2a2a36;margin:0;padding:18px}"
       ".card{max-width:420px;margin:0 auto;background:#fff;border-radius:16px;padding:20px;border:1px solid #d8d2bd}"
       "h1{font-size:1.35rem;margin:0 0 6px}p{font-size:.9rem;color:#666;margin:0 0 14px}"
       "label{display:block;font-weight:600;margin:12px 0 4px;font-size:.92rem}"
       "input[type=text],input[type=password]{width:100%;box-sizing:border-box;padding:11px;font-size:1rem;"
       "border:1px solid #bbb;border-radius:10px}"
       ".nets{display:flex;flex-wrap:wrap;gap:6px;margin:8px 0 12px}"
       ".net{background:#f2efe1;border:1px solid #c9c2ab;border-radius:999px;padding:6px 12px;font-size:.88rem;cursor:pointer}"
       ".chk{display:flex;align-items:center;gap:8px;margin:14px 0;font-weight:500}"
       ".btn{width:100%;padding:12px;font-size:1.05rem;font-weight:700;background:#58b868;color:#fff;"
       "border:0;border-radius:12px;cursor:pointer;margin-top:6px}"
       ".note{font-size:.8rem;color:#777;margin-top:10px}</style></head><body><div class='card'>"
       "<h1>TamaPoke Wi-Fi Setup</h1>"
       "<p>Pick your 2.4 GHz network so TamaPoke can update automatically at 3:00 AM. "
       "Wi-Fi stays off during normal play.</p>";
  if (gScanCount > 0) {
    h += "<label>Nearby 2.4 GHz Networks</label><div class='nets'>";
    for (uint8_t i = 0; i < gScanCount; i++) {
      String esc = htmlEscape(gScanSsids[i]);
      h += "<button type='button' class='net' onclick=\"pick('";
      h += esc;
      h += "')\">";
      h += esc;
      h += "</button>";
    }
    h += "</div>";
  }
  h += "<form method='POST' action='/save'>"
       "<label for='s'>Network Name (SSID)</label>"
       "<input id='s' name='ssid' type='text' maxlength='32' required value='";
  h += htmlEscape(gOta.ssid);
  h += "'><label for='p'>Password</label>"
       "<input id='p' name='pass' type='password' maxlength='64' autocomplete='current-password'";
  if (gOta.ssid[0]) h += " placeholder='leave blank to keep'";
  h += "><label class='chk'><input type='checkbox' onclick=\"document.getElementById('p').type=this.checked?'text':'password'\"> Show password</label>"
       "<label class='chk'><input type='checkbox' name='auto' value='1' checked> Auto-update at 3:00 AM (when USB or &ge;25% battery)</label>"
       "<hr style='border:0;border-top:1px solid #e2dcc6;margin:16px 0'>"
       "<p style='margin:0 0 8px'><b>Private Group Relay (optional)</b></p>"
       "<label for='tn'>Trainer Name</label>"
       "<input id='tn' name='tname' type='text' maxlength='11' placeholder='e.g. SEAN'>"
       "<label for='su'>Server URL</label>"
       "<input id='su' name='srv' type='text' maxlength='95' placeholder='https://tamapoke.example.com' value='";
  h += htmlEscape(gSocialCfg.serverUrl);
  h += "'><label for='gc'>Group Code</label>"
       "<input id='gc' name='grp' type='text' maxlength='16' placeholder='e.g. BROS' value='";
  h += htmlEscape(gSocialCfg.groupCode);
  h += "'><label for='gp'>Group Passcode</label>"
       "<input id='gp' name='gpw' type='password' maxlength='32' placeholder='leave blank to keep'>"
       "<label class='chk'><input type='checkbox' onclick=\"document.getElementById('gp').type=this.checked?'text':'password'\"> Show passcode</label>"
       "<button class='btn' type='submit'>Save Settings</button></form>"
       "<p class='note'>ESP32-S3 supports 2.4 GHz Wi-Fi only.</p>"
       "</div><script>function pick(n){var e=document.getElementById('s');e.value=n;document.getElementById('p').focus();}</script>"
       "</body></html>";
  gWeb->sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
  gWeb->send(200, "text/html", h);
}

static void handlePortalSave() {
  if (!gWeb) return;
  String ssid = gWeb->arg("ssid");
  String pass = gWeb->arg("pass");
  bool autoOn = gWeb->hasArg("auto");
  ssid.trim();
  if (ssid.length() == 0) {
    sendPortalRedirect();
    return;
  }
  const char *useWifiPass = (pass.length() == 0 && strcmp(ssid.c_str(), gOta.ssid) == 0)
                              ? gOta.pass : pass.c_str();
  otaSaveWifi(ssid.c_str(), useWifiPass, autoOn);
  String tname = gWeb->arg("tname"); tname.trim();
  if (tname.length() > 0) {
    strncpy(gSocialCfg.pendingPortalTrainer, tname.c_str(), sizeof(gSocialCfg.pendingPortalTrainer) - 1);
    gSocialCfg.pendingPortalTrainer[sizeof(gSocialCfg.pendingPortalTrainer) - 1] = 0;
  }
  String srv = gWeb->arg("srv"); srv.trim();
  if (srv.length() > 0 && !srv.startsWith("http://") && !srv.startsWith("https://")) {
    srv = String("https://") + srv;
  }
  String grp = gWeb->arg("grp"); grp.trim();
  String gpw = gWeb->arg("gpw"); gpw.trim();
  if (srv.length() > 0 && grp.length() > 0) {
    const char *usePw = gpw.length() > 0 ? gpw.c_str() : gSocialCfg.groupPass;
    socialSaveConfig(srv.c_str(), grp.c_str(), usePw);
  } else if (srv.length() == 0 && grp.length() == 0 && gWeb->hasArg("srv")) {
    socialClearConfig();
  }
  gWeb->send(200, "text/html",
    "<!DOCTYPE html><html><head><meta charset='utf-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>Saved</title>"
    "<style>body{font-family:system-ui,sans-serif;background:#f2efe1;color:#2a2a36;padding:28px;text-align:center}"
    ".card{max-width:380px;margin:0 auto;background:#fff;border-radius:16px;padding:24px;border:1px solid #d8d2bd}"
    "h1{color:#3c8a4a;margin:0 0 10px}</style></head><body><div class='card'>"
    "<h1>Wi-Fi Saved!</h1>"
    "<p>TamaPoke is closing this hotspot now. You can close this page and tap <b>CHECK NOW</b> in Settings to test updates.</p>"
    "</div></body></html>");
  gPortalSaveAt = millis();
}

bool otaPortalStart() {
  otaPortalStop();
  gPortalSavedFlag = false;
  gPortalSaveAt = 0;
  scanNearbyNetworks();

  WiFi.mode(WIFI_AP);
  IPAddress apIP(192, 168, 4, 1);
  IPAddress mask(255, 255, 255, 0);
  WiFi.softAPConfig(apIP, apIP, mask);
  if (!WiFi.softAP(OTA_AP_SSID, nullptr, 1, 0, 4)) {
    WiFi.mode(WIFI_OFF);
    return false;
  }

  gDns = new DNSServer();
  gDns->setErrorReplyCode(DNSReplyCode::NoError);
  gDns->start(53, "*", apIP);

  gWeb = new WebServer(80);
  gWeb->on("/", HTTP_GET, handlePortalRoot);
  gWeb->on("/save", HTTP_POST, handlePortalSave);
  // Explicit captive-portal probes for Android, iOS, macOS, Windows, Firefox
  gWeb->on("/generate_204", HTTP_ANY, sendPortalRedirect);
  gWeb->on("/gen_204", HTTP_ANY, sendPortalRedirect);
  gWeb->on("/hotspot-detect.html", HTTP_ANY, sendPortalRedirect);
  gWeb->on("/library/test/success.html", HTTP_ANY, sendPortalRedirect);
  gWeb->on("/connecttest.txt", HTTP_ANY, sendPortalRedirect);
  gWeb->on("/ncsi.txt", HTTP_ANY, sendPortalRedirect);
  gWeb->on("/redirect", HTTP_ANY, sendPortalRedirect);
  gWeb->on("/canonical.html", HTTP_ANY, sendPortalRedirect);
  gWeb->on("/success.txt", HTTP_ANY, sendPortalRedirect);
  gWeb->onNotFound(sendPortalRedirect);
  gWeb->begin();

  gPortalOn = true;
  gOta.lastStatus = OTA_PORTAL;
  return true;
}

void otaPortalPoll() {
  if (!gPortalOn) return;
  if (gDns) gDns->processNextRequest();
  if (gWeb) gWeb->handleClient();
  if (gPortalSaveAt && (millis() - gPortalSaveAt) > 1200) {
    gPortalSavedFlag = true;
    otaPortalStop();
  }
}

void otaPortalStop() {
  if (gWeb) { gWeb->stop(); delete gWeb; gWeb = nullptr; }
  if (gDns) { gDns->stop(); delete gDns; gDns = nullptr; }
  if (gPortalOn) {
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
  }
  gPortalOn = false;
  gPortalSaveAt = 0;
}

bool otaPortalActive() { return gPortalOn; }
int  otaPortalStations() { return gPortalOn ? (int)WiFi.softAPgetStationNum() : 0; }
bool otaPortalSaved() { return gPortalSavedFlag; }

// ============================================================================
// HTTPS OTA Check & Flash (spins Wi-Fi up briefly, always powers off on exit)
// ============================================================================
struct WifiOffGuard {
  ~WifiOffGuard() {
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
  }
};

OtaStatus otaRunCheck(const char *curVer, OtaProgressCb cb) {
  if (!gOta.ssid[0]) {
    gOta.lastStatus = OTA_ERR_NO_WIFI;
    return OTA_ERR_NO_WIFI;
  }
  if (!otaHasBatteryPower(batPercent(), usbPresent() || batCharging())) {
    gOta.lastStatus = OTA_ERR_LOWBAT;
    return OTA_ERR_LOWBAT;
  }

  WifiOffGuard guard;
  if (cb) cb(OTA_CONNECTING, "", 0);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  WiFi.begin(gOta.ssid, gOta.pass);

  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - t0) < 15000UL) {
    delay(150);
    if (cb) {
      uint8_t pct = (uint8_t)(((millis() - t0) * 100UL) / 15000UL);
      if (pct > 99) pct = 99;
      cb(OTA_CONNECTING, "", pct);
    }
  }
  if (WiFi.status() != WL_CONNECTED) {
    gOta.lastStatus = OTA_ERR_WIFI;
    return OTA_ERR_WIFI;
  }

  if (cb) cb(OTA_CHECKING, "", 0);
  NetworkClientSecure client;
  client.setCACert(OTA_ROOT_CAS);
  client.setTimeout(15000);

  HTTPClient http;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setTimeout(15000);
  if (!http.begin(client, OTA_MANIFEST_URL)) {
    gOta.lastStatus = OTA_ERR_NET;
    return OTA_ERR_NET;
  }
  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    http.end();
    gOta.lastStatus = OTA_ERR_NET;
    return OTA_ERR_NET;
  }
  String body = http.getString();
  http.end();

  char remoteVer[16] = "", appPath[64] = "", wantSha[68] = "";
  if (!otaParseManifest(body.c_str(), remoteVer, sizeof(remoteVer),
                        appPath, sizeof(appPath), wantSha, sizeof(wantSha))) {
    gOta.lastStatus = OTA_ERR_NET;
    return OTA_ERR_NET;
  }
  strncpy(gOta.lastVer, remoteVer, sizeof(gOta.lastVer) - 1);
  gOta.lastVer[sizeof(gOta.lastVer) - 1] = 0;

  if (!otaVersionNewer(remoteVer, curVer)) {
    gOta.lastStatus = OTA_UP_TO_DATE;
    return OTA_UP_TO_DATE;
  }

  // Re-check battery right before writing flash
  if (!otaHasBatteryPower(batPercent(), usbPresent() || batCharging())) {
    gOta.lastStatus = OTA_ERR_LOWBAT;
    return OTA_ERR_LOWBAT;
  }

  String binUrl = String(OTA_BASE_URL) + String(appPath);
  if (cb) cb(OTA_DOWNLOADING, remoteVer, 0);

  HTTPClient dl;
  dl.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  dl.setTimeout(25000);
  if (!dl.begin(client, binUrl)) {
    gOta.lastStatus = OTA_ERR_NET;
    return OTA_ERR_NET;
  }
  int dlCode = dl.GET();
  int totalLen = dl.getSize();
  if (dlCode != HTTP_CODE_OK || totalLen <= 0) {
    dl.end();
    gOta.lastStatus = OTA_ERR_NET;
    return OTA_ERR_NET;
  }

  if (!Update.begin((size_t)totalLen, U_FLASH)) {
    dl.end();
    gOta.lastStatus = OTA_ERR_FLASH;
    return OTA_ERR_FLASH;
  }

  SHA256Builder sha;
  sha.begin();

  WiFiClient *stream = dl.getStreamPtr();
  static uint8_t buf[4096];
  size_t written = 0;
  uint8_t lastPct = 255;
  uint32_t lastData = millis();

  while (written < (size_t)totalLen) {
    size_t avail = (size_t)stream->available();
    if (avail) {
      size_t toRead = avail > sizeof(buf) ? sizeof(buf) : avail;
      int n = stream->readBytes(buf, toRead);
      if (n <= 0) break;
      if (Update.write(buf, (size_t)n) != (size_t)n) {
        Update.abort();
        dl.end();
        gOta.lastStatus = OTA_ERR_FLASH;
        return OTA_ERR_FLASH;
      }
      sha.add(buf, (size_t)n);
      written += (size_t)n;
      lastData = millis();
      uint8_t pct = (uint8_t)((written * 100UL) / (size_t)totalLen);
      if (cb && (pct != lastPct) && (pct == 100 || lastPct == 255 || pct >= lastPct + 2)) {
        lastPct = pct;
        cb(OTA_DOWNLOADING, remoteVer, pct);
      }
    } else {
      if (!dl.connected() || (millis() - lastData) > 15000UL) break;
      delay(5);
    }
  }
  dl.end();

  if (written != (size_t)totalLen) {
    Update.abort();
    gOta.lastStatus = OTA_ERR_NET;
    return OTA_ERR_NET;
  }

  if (cb) cb(OTA_VERIFYING, remoteVer, 100);
  sha.calculate();

  if (wantSha[0]) {
    char gotSha[65];
    sha.getChars(gotSha);
    gotSha[64] = 0;
    if (strcasecmp(gotSha, wantSha) != 0) {
      Update.abort();
      gOta.lastStatus = OTA_ERR_FLASH;
      return OTA_ERR_FLASH;
    }
  }

  if (!Update.end(true)) {
    Update.abort();
    gOta.lastStatus = OTA_ERR_FLASH;
    return OTA_ERR_FLASH;
  }

  gOta.lastStatus = OTA_DONE;
  return OTA_DONE;
}
