// ESP32-S3 non-blocking Core 0 burst-sync transport for the Private-Group
// Community Relay. Keeps Wi-Fi OFF during normal play, runs with a tight 5s
// timeout, and always powers the radio back off before the task exits.
#ifdef ESP_PLATFORM

#include "social.h"
#include "ota.h"
#include <WiFi.h>
#include <NetworkClient.h>
#include <NetworkClientSecure.h>
#include <HTTPClient.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

static SemaphoreHandle_t gSocMux = nullptr;
static volatile bool gSocBusy = false;
static volatile bool gSocDone = false;
static volatile SocialSyncState gSocTaskResult = SOC_SYNC_IDLE;
static char gSocReqBuf[4096];
static char gSocRespBuf[10240];
static char gSocUrlBuf[128];

static void socEnsureMux() {
  if (!gSocMux) gSocMux = xSemaphoreCreateMutex();
}

static void socialSyncTask(void *) {
  SocialSyncState res = SOC_SYNC_ERR_NET;
  gSocRespBuf[0] = 0;

  if (!gOta.ssid[0]) {
    res = SOC_SYNC_ERR_NO_WIFI;
  } else if (!otaPortalActive()) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.begin(gOta.ssid, gOta.pass);

    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && (millis() - t0) < 10000UL) {
      vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (WiFi.status() != WL_CONNECTED) {
      res = SOC_SYNC_ERR_WIFI;
      Serial.printf("soc_sync: wifi timeout (%d)\n", (int)WiFi.status());
    } else {
      HTTPClient http;
      http.setConnectTimeout(SOCIAL_HTTP_TIMEOUT_MS);
      http.setTimeout(SOCIAL_HTTP_TIMEOUT_MS);
      bool began = false;
      bool isHttps = (strncmp(gSocUrlBuf, "https://", 8) == 0);
      NetworkClientSecure tlsClient;
      NetworkClient plainClient;
      if (isHttps) {
        // Relay servers may sit behind Cloudflare Tunnel, Let's Encrypt, or
        // private reverse-proxy CAs; group passcode authenticates every request.
        tlsClient.setInsecure();
        tlsClient.setTimeout(SOCIAL_HTTP_TIMEOUT_MS);
        began = http.begin(tlsClient, gSocUrlBuf);
      } else {
        plainClient.setTimeout(SOCIAL_HTTP_TIMEOUT_MS);
        began = http.begin(plainClient, gSocUrlBuf);
      }
      if (began) {
        http.addHeader("Content-Type", "application/json");
        int code = http.POST((uint8_t *)gSocReqBuf, strlen(gSocReqBuf));
        if (code == 200) {
          String body = http.getString();
          size_t n = body.length();
          if (n >= sizeof(gSocRespBuf)) n = sizeof(gSocRespBuf) - 1;
          memcpy(gSocRespBuf, body.c_str(), n);
          gSocRespBuf[n] = 0;
          res = SOC_SYNC_OK;
        } else if (code == 403) {
          res = SOC_SYNC_ERR_AUTH;
          Serial.printf("soc_sync: 403 auth err (%s)\n", gSocUrlBuf);
        } else {
          res = SOC_SYNC_ERR_NET;
          Serial.printf("soc_sync: http=%d (%s)\n", code, gSocUrlBuf);
        }
        http.end();
      } else {
        Serial.printf("soc_sync: begin fail (%s)\n", gSocUrlBuf);
      }
    }
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
  }

  if (xSemaphoreTake(gSocMux, pdMS_TO_TICKS(500)) == pdTRUE) {
    gSocTaskResult = res;
    gSocDone = true;
    gSocBusy = false;
    xSemaphoreGive(gSocMux);
  } else {
    gSocBusy = false;
  }
  vTaskDelete(nullptr);
}

bool socialTriggerSync(const Pet &p, const Party &pty, uint32_t nowEpoch, bool manual) {
  (void)manual;
  if (!gSocialCfg.configured() || gSocBusy || otaPortalActive()) return false;
  socEnsureMux();
  if (xSemaphoreTake(gSocMux, pdMS_TO_TICKS(50)) != pdTRUE) return false;
  if (gSocBusy) { xSemaphoreGive(gSocMux); return false; }

  snprintf(gSocUrlBuf, sizeof(gSocUrlBuf), "%s/sync", gSocialCfg.serverUrl);
  socialBuildSyncJson(gSocReqBuf, sizeof(gSocReqBuf), p, pty, nowEpoch);
  gSocRespBuf[0] = 0;
  gSocDone = false;
  gSocBusy = true;
  gSocial.syncState = SOC_SYNC_BUSY;
  xSemaphoreGive(gSocMux);

  BaseType_t ok = xTaskCreatePinnedToCore(
      socialSyncTask, "soc_sync", 10240, nullptr, 1, nullptr, 0);
  if (ok != pdPASS) {
    gSocBusy = false;
    gSocial.syncState = SOC_SYNC_ERR_NET;
    return false;
  }
  return true;
}

bool socialSyncBusy() {
  return gSocBusy;
}

bool socialConsumeSyncResult(Pet &p, Party &pty, uint32_t nowEpoch) {
  if (!gSocDone) return false;
  socEnsureMux();
  if (xSemaphoreTake(gSocMux, pdMS_TO_TICKS(50)) != pdTRUE) return false;
  SocialSyncState st = gSocTaskResult;
  bool ok = false;
  if (st == SOC_SYNC_OK && gSocRespBuf[0]) {
    ok = socialApplySyncJson(gSocRespBuf, p, pty, nowEpoch);
  }
  if (!ok) {
    gSocial.syncState = (st == SOC_SYNC_OK) ? SOC_SYNC_ERR_NET : st;
    if (gSocial.failStreak < 6) gSocial.failStreak++;
    if (nowEpoch > 0) gSocial.nextRetryEpoch = nowEpoch + socialBackoffSec(gSocial.failStreak);
  }
  gSocDone = false;
  xSemaphoreGive(gSocMux);
  return true;
}

#endif  // ESP_PLATFORM
