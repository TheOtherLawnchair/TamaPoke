#include "social.h"
#include "dex.h"
#include "noart.h"
#include <Preferences.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef ESP_PLATFORM
#include <esp_system.h>
#endif

SocialConfig gSocialCfg;
SocialState  gSocial;

// ---------------------------------------------------------------------------
// Pure testable helpers
// ---------------------------------------------------------------------------

uint32_t socialHashStr(const char *s) {
  uint32_t h = 2166136261u;
  if (!s) return h;
  while (*s) {
    h ^= (uint8_t)(*s++);
    h *= 16777619u;
  }
  return h;
}

uint32_t socialBackoffSec(uint8_t failStreak) {
  if (failStreak == 0) return 0;
  uint32_t s = 60UL << (failStreak > 4 ? 4 : (failStreak - 1));
  return s > 900UL ? 900UL : s;
}

bool socialCanAutoSync(bool configured, bool onUsb, int batPct,
                       uint32_t nowEpoch, uint32_t lastOkEpoch,
                       uint32_t nextRetryEpoch, bool wokeJustNow) {
  if (!configured || nowEpoch == 0) return false;
  if (!onUsb && batPct >= 0 && batPct < SOCIAL_MIN_BAT_PCT) return false;
  if (nextRetryEpoch > 0 && nowEpoch < nextRetryEpoch) return false;
  if (onUsb) {
    return (lastOkEpoch == 0) || (nowEpoch >= lastOkEpoch + SOCIAL_USB_INTERVAL_SEC);
  }
  if (!wokeJustNow) return false;
  return (lastOkEpoch == 0) || (nowEpoch >= lastOkEpoch + SOCIAL_WAKE_COOLDOWN_SEC);
}

bool socialCanStartPlaydate(bool hasQueued, bool wildActiveNow,
                            uint32_t nextSpawnEpoch, uint32_t nowEpoch,
                            bool suppressed, uint8_t visitsToday) {
  if (!hasQueued || wildActiveNow || suppressed) return false;
  if (visitsToday >= SOCIAL_PLAYDATE_MAX_DAY) return false;
  // Strict 11-minute clear runway before next wild spawn: keep queued without
  // ever shifting or delaying nextSpawnEpoch.
  if (nowEpoch > 0 && nextSpawnEpoch > nowEpoch &&
      (nextSpawnEpoch - nowEpoch) < SOCIAL_PLAYDATE_RUNWAY_SEC) {
    return false;
  }
  return true;
}

static bool speciesDrawableLocally(int16_t dex) {
  if (dex < 1 || dex > DEX_COUNT) return false;
  if (!speciesHasArt(dex)) return false;
  return regionAvailable(regionOfDex(dex));
}

bool socialPickPlaydateSpecies(const SocialMember &m, int16_t &dexOut,
                               bool &shinyOut, char nickOut[12]) {
  dexOut = 0;
  shinyOut = false;
  nickOut[0] = 0;
  if (!m.isEgg && speciesDrawableLocally(m.speciesId)) {
    dexOut = m.speciesId;
    shinyOut = m.shiny;
    if (m.nick[0]) {
      strncpy(nickOut, m.nick, 11);
      nickOut[11] = 0;
    } else {
      strncpy(nickOut, DEX_TBL[dexOut].name, 11);
      nickOut[11] = 0;
    }
    return true;
  }
  // Fallback to brother's banked Party snapshot if on an egg or missing local SD pack.
  for (uint8_t i = 0; i < m.partyCount && i < PARTY_SLOTS; i++) {
    int16_t pd = m.partyDex[i];
    if (speciesDrawableLocally(pd)) {
      dexOut = pd;
      shinyOut = m.partyShiny[i] != 0;
      strncpy(nickOut, DEX_TBL[pd].name, 11);
      nickOut[11] = 0;
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------
// NVS persistence
// ---------------------------------------------------------------------------

static uint32_t sIdState = 0;

static uint32_t nextIdWord() {
  if (sIdState == 0) {
#ifdef ESP_PLATFORM
    uint64_t mac = ESP.getEfuseMac();
    sIdState = (uint32_t)(mac ^ (mac >> 24)) ^ (uint32_t)millis() ^ 0xA511E9B3u;
#else
    sIdState = (uint32_t)time(nullptr) ^ (uint32_t)millis() ^ (uint32_t)(uintptr_t)&sIdState ^ 0xA511E9B3u;
#endif
    if (sIdState == 0) sIdState = 0x12345678u;
  }
  sIdState ^= sIdState << 13;
  sIdState ^= sIdState >> 17;
  sIdState ^= sIdState << 5;
  return sIdState;
}

static void makeId(char *out, size_t cap, const char *prefix) {
  uint32_t a = nextIdWord() ^ (uint32_t)millis();
  uint32_t b = nextIdWord();
  snprintf(out, cap, "%s%06x%04x", prefix, (unsigned)(a & 0xFFFFFFu), (unsigned)(b & 0xFFFFu));
}

void socialEnsureDeviceId() {
  if (gSocialCfg.deviceId[0]) return;
  makeId(gSocialCfg.deviceId, sizeof(gSocialCfg.deviceId), "tp");
  Preferences p;
  if (p.begin("tamapoke", false)) {
    p.putString("dev_id", gSocialCfg.deviceId);
    p.end();
  }
}

static void saveQueueNvs() {
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putUChar("soc_qn", gSocial.queueCount);
  if (gSocial.queueCount > 0) {
    size_t want = gSocial.queueCount * sizeof(SocialOutEvent);
    size_t wrote = p.putBytes("soc_q", gSocial.queue, want);
    if (wrote != want) {
      Serial.printf("NVS soc_q write FAILED (%u/%u)\n", (unsigned)wrote, (unsigned)want);
    }
  } else {
    p.remove("soc_q");
  }
  p.end();
}

static void saveLocksNvs() {
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putUChar("soc_ln", gSocial.lockCount);
  if (gSocial.lockCount > 0) {
    size_t want = gSocial.lockCount * sizeof(SocialOutboxLock);
    size_t wrote = p.putBytes("soc_lck", gSocial.locks, want);
    if (wrote != want) {
      Serial.printf("NVS soc_lck write FAILED (%u/%u)\n", (unsigned)wrote, (unsigned)want);
    }
  } else {
    p.remove("soc_lck");
  }
  p.end();
}

static void saveMetaNvs() {
  Preferences p;
  if (!p.begin("tamapoke", false)) return;
  p.putUInt("soc_vday", gSocial.playdate.visitDay);
  p.putUChar("soc_vcnt", gSocial.playdate.visitsToday);
  p.putUChar("soc_vnh", gSocial.playdate.visitedCount);
  p.putBytes("soc_vh", gSocial.playdate.visitedHash, sizeof(gSocial.playdate.visitedHash));
  p.putUInt("soc_cday", gSocial.careSentDay);
  p.putUChar("soc_ccnt", gSocial.careSentCount);
  p.putBytes("soc_ch", gSocial.careSentHash, sizeof(gSocial.careSentHash));
  p.putString("soc_rwk", gSocial.alertedWeekendKey);
  p.putUInt("soc_pcts", gSocial.lastSeenPostcardTs);
  p.putBool("soc_rcm", gSocial.raidCommitted);
  p.putString("soc_rwc", gSocial.raidCommitWk);
  p.putUInt("soc_rdg", gSocial.raidCommitDmg);
  p.end();
}

void socialLoad() {
  gSocialCfg = SocialConfig();
  gSocial = SocialState();
  for (uint8_t i = 0; i < SOCIAL_MAX_MEMBERS; i++) gSocial.raid.breakdownName[i][0] = 0;

  Preferences p;
  if (p.begin("tamapoke", true)) {
    p.getString("srv_url", gSocialCfg.serverUrl, sizeof(gSocialCfg.serverUrl));
    p.getString("grp_cd", gSocialCfg.groupCode, sizeof(gSocialCfg.groupCode));
    p.getString("grp_pw", gSocialCfg.groupPass, sizeof(gSocialCfg.groupPass));
    p.getString("dev_id", gSocialCfg.deviceId, sizeof(gSocialCfg.deviceId));

    gSocial.queueCount = p.getUChar("soc_qn", 0);
    if (gSocial.queueCount > SOCIAL_QUEUE_MAX) gSocial.queueCount = 0;
    if (gSocial.queueCount > 0) {
      size_t want = gSocial.queueCount * sizeof(SocialOutEvent);
      if (p.getBytesLength("soc_q") == want) {
        p.getBytes("soc_q", gSocial.queue, want);
      } else {
        gSocial.queueCount = 0;
      }
    }

    gSocial.lockCount = p.getUChar("soc_ln", 0);
    if (gSocial.lockCount > SOCIAL_MAX_LOCKS) gSocial.lockCount = 0;
    if (gSocial.lockCount > 0) {
      size_t want = gSocial.lockCount * sizeof(SocialOutboxLock);
      if (p.getBytesLength("soc_lck") == want) {
        p.getBytes("soc_lck", gSocial.locks, want);
      } else {
        gSocial.lockCount = 0;
      }
    }

    gSocial.playdate.visitDay = p.getUInt("soc_vday", 0);
    gSocial.playdate.visitsToday = p.getUChar("soc_vcnt", 0);
    gSocial.playdate.visitedCount = p.getUChar("soc_vnh", 0);
    if (gSocial.playdate.visitedCount > SOCIAL_MAX_MEMBERS) gSocial.playdate.visitedCount = 0;
    if (p.getBytesLength("soc_vh") == sizeof(gSocial.playdate.visitedHash)) {
      p.getBytes("soc_vh", gSocial.playdate.visitedHash, sizeof(gSocial.playdate.visitedHash));
    }

    gSocial.careSentDay = p.getUInt("soc_cday", 0);
    gSocial.careSentCount = p.getUChar("soc_ccnt", 0);
    if (gSocial.careSentCount > SOCIAL_MAX_MEMBERS) gSocial.careSentCount = 0;
    if (p.getBytesLength("soc_ch") == sizeof(gSocial.careSentHash)) {
      p.getBytes("soc_ch", gSocial.careSentHash, sizeof(gSocial.careSentHash));
    }

    p.getString("soc_rwk", gSocial.alertedWeekendKey, sizeof(gSocial.alertedWeekendKey));
    gSocial.lastSeenPostcardTs = p.getUInt("soc_pcts", 0);
    gSocial.raidCommitted = p.getBool("soc_rcm", false);
    gSocial.raidCommitWk[0] = 0;
    p.getString("soc_rwc", gSocial.raidCommitWk, sizeof(gSocial.raidCommitWk));
    gSocial.raidCommitDmg = p.getUInt("soc_rdg", 0);
    p.end();
  }
  socialEnsureDeviceId();
}

void socialSaveConfig(const char *url, const char *groupCode, const char *groupPass) {
  strncpy(gSocialCfg.serverUrl, url ? url : "", sizeof(gSocialCfg.serverUrl) - 1);
  gSocialCfg.serverUrl[sizeof(gSocialCfg.serverUrl) - 1] = 0;
  // Strip trailing slash from serverUrl
  size_t ulen = strlen(gSocialCfg.serverUrl);
  while (ulen > 0 && gSocialCfg.serverUrl[ulen - 1] == '/') {
    gSocialCfg.serverUrl[--ulen] = 0;
  }
  strncpy(gSocialCfg.groupCode, groupCode ? groupCode : "", sizeof(gSocialCfg.groupCode) - 1);
  gSocialCfg.groupCode[sizeof(gSocialCfg.groupCode) - 1] = 0;
  strncpy(gSocialCfg.groupPass, groupPass ? groupPass : "", sizeof(gSocialCfg.groupPass) - 1);
  gSocialCfg.groupPass[sizeof(gSocialCfg.groupPass) - 1] = 0;
  socialEnsureDeviceId();
  Preferences p;
  if (p.begin("tamapoke", false)) {
    p.putString("srv_url", gSocialCfg.serverUrl);
    p.putString("grp_cd", gSocialCfg.groupCode);
    p.putString("grp_pw", gSocialCfg.groupPass);
    p.putString("dev_id", gSocialCfg.deviceId);
    p.end();
  }
  gSocial.failStreak = 0;
  gSocial.nextRetryEpoch = 0;
}

void socialClearConfig() {
  socialSaveConfig("", "", "");
}

// ---------------------------------------------------------------------------
// Outgoing Event Queue & Outbox Locks
// ---------------------------------------------------------------------------

static bool pushEvent(const SocialOutEvent &ev) {
  if (gSocial.queueCount >= SOCIAL_QUEUE_MAX) return false;
  gSocial.queue[gSocial.queueCount++] = ev;
  saveQueueNvs();
  return true;
}

bool socialCareSentToday(const char *toDevice, uint32_t nowEpoch) {
  if (!toDevice || !toDevice[0]) return true;
  uint32_t day = nowEpoch ? nowEpoch / 86400UL : 1;
  if (gSocial.careSentDay != day) return false;
  uint32_t h = socialHashStr(toDevice);
  for (uint8_t i = 0; i < gSocial.careSentCount && i < SOCIAL_MAX_MEMBERS; i++) {
    if (gSocial.careSentHash[i] == h) return true;
  }
  return false;
}

bool socialQueueCare(const char *toDevice, uint8_t kind, uint8_t ballType, uint32_t nowEpoch) {
  if (!toDevice || !toDevice[0] || kind > 2) return false;
  if (socialCareSentToday(toDevice, nowEpoch)) return false;
  SocialOutEvent ev;
  makeId(ev.eventId, sizeof(ev.eventId), "cr");
  ev.type = SOC_EV_CARE;
  strncpy(ev.toDevice, toDevice, sizeof(ev.toDevice) - 1);
  ev.argA = kind;
  ev.argB = ballType;
  if (!pushEvent(ev)) return false;
  uint32_t day = nowEpoch ? nowEpoch / 86400UL : 1;
  if (gSocial.careSentDay != day) {
    gSocial.careSentDay = day;
    gSocial.careSentCount = 0;
  }
  if (gSocial.careSentCount < SOCIAL_MAX_MEMBERS) {
    gSocial.careSentHash[gSocial.careSentCount++] = socialHashStr(toDevice);
  }
  saveMetaNvs();
  return true;
}

bool socialQueuePostcard(uint8_t kind, int16_t dex, bool shiny, const char *extra) {
  if (!gSocialCfg.configured()) return false;
  if (kind != SOC_PC_SHINY && kind != SOC_PC_FINAL_EVO && kind != SOC_PC_RAID_WIN) return false;
  SocialOutEvent ev;
  makeId(ev.eventId, sizeof(ev.eventId), "pc");
  ev.type = SOC_EV_POSTCARD;
  ev.argA = kind;
  ev.argB = (int32_t)dex | (shiny ? 0x10000 : 0);
  if (extra && extra[0]) {
    strncpy(ev.extra, extra, sizeof(ev.extra) - 1);
    ev.extra[sizeof(ev.extra) - 1] = 0;
  }
  return pushEvent(ev);
}

bool socialQueueCheer(const char *postcardId) {
  if (!postcardId || !postcardId[0]) return false;
  for (uint8_t i = 0; i < gSocial.postcardCount; i++) {
    if (strcmp(gSocial.postcards[i].id, postcardId) == 0) {
      if (gSocial.postcards[i].cheered) return false;
      gSocial.postcards[i].cheered = true;
      break;
    }
  }
  SocialOutEvent ev;
  makeId(ev.eventId, sizeof(ev.eventId), "ch");
  ev.type = SOC_EV_CHEER;
  strncpy(ev.refId, postcardId, sizeof(ev.refId) - 1);
  return pushEvent(ev);
}

bool socialQueueRaidDamage(uint32_t damage, uint32_t nowEpoch) {
  // Always enqueue even when damage == 0 (retreats/interrupts consume the attempt
  // and start the 24-hour cooldown on both client and server).
  SocialOutEvent ev;
  makeId(ev.eventId, sizeof(ev.eventId), "rd");
  ev.type = SOC_EV_RAID_DMG;
  ev.argA = (int32_t)damage;
  if (!pushEvent(ev)) return false;
  // Optimistically reflect locally until sync confirms
  gSocial.raid.myDamage += damage;
  gSocial.raid.curHp = damage >= gSocial.raid.curHp ? 0 : (uint16_t)(gSocial.raid.curHp - damage);
  gSocial.raid.attemptsUsed++;
  gSocial.raid.canFight = false;
  if (gSocial.raid.attemptsUsed == 1) {
    gSocial.raid.cooldownSec = 86400UL;
    if (nowEpoch) gSocial.raid.syncedAtEpoch = nowEpoch;
  }
  if (gSocial.raid.curHp == 0) {
    gSocial.raid.defeated = true;
    gSocial.raid.canClaim = (gSocial.raid.myDamage > 0);
  }
  return true;
}

void socialCommitRaidStart(const char *weekendKey) {
  gSocial.raidCommitted = true;
  strncpy(gSocial.raidCommitWk, weekendKey ? weekendKey : "", sizeof(gSocial.raidCommitWk) - 1);
  gSocial.raidCommitWk[sizeof(gSocial.raidCommitWk) - 1] = 0;
  gSocial.raidCommitDmg = 0;
  saveMetaNvs();
}

void socialUpdateRaidCommittedDmg(uint32_t dmg) {
  if (!gSocial.raidCommitted || dmg == gSocial.raidCommitDmg) return;
  gSocial.raidCommitDmg = dmg;
  Preferences p;
  if (p.begin("tamapoke", false)) {
    p.putUInt("soc_rdg", gSocial.raidCommitDmg);
    p.end();
  }
}

bool socialFinishRaidAttempt(uint32_t finalDmg, uint32_t nowEpoch) {
  gSocial.raidCommitted = false;
  gSocial.raidCommitWk[0] = 0;
  gSocial.raidCommitDmg = 0;
  saveMetaNvs();
  return socialQueueRaidDamage(finalDmg, nowEpoch);
}

bool socialRecoverCommittedRaid(uint32_t nowEpoch) {
  if (!gSocial.raidCommitted) return false;
  uint32_t dmg = gSocial.raidCommitDmg;
  return socialFinishRaidAttempt(dmg, nowEpoch);
}

bool socialQueueRaidClaim(const char *weekendKey) {
  if (!weekendKey || !weekendKey[0]) return false;
  SocialOutEvent ev;
  makeId(ev.eventId, sizeof(ev.eventId), "rc");
  ev.type = SOC_EV_RAID_CLAIM;
  strncpy(ev.refId, weekendKey, sizeof(ev.refId) - 1);
  if (!pushEvent(ev)) return false;
  gSocial.raid.claimed = true;
  gSocial.raid.canClaim = false;
  return true;
}

static int findLockedBoxSlot(const Party &pty, const SocialOutboxLock &lk) {
  for (uint8_t i = 0; i < BOX_SLOTS; i++) {
    if (!pty.boxIsLocked(i) || pty.box[i].empty()) continue;
    if (memcmp(&pty.box[i], &lk.mon, sizeof(PartyMon)) == 0) return (int)i;
  }
  return -1;
}

static void removeLockAt(uint8_t idx) {
  if (idx >= gSocial.lockCount) return;
  for (uint8_t i = idx; i + 1 < gSocial.lockCount; i++) gSocial.locks[i] = gSocial.locks[i + 1];
  gSocial.lockCount--;
  saveLocksNvs();
}

bool socialQueueTradeOffer(const char *toDevice, uint8_t boxIdx, const char *trainerName, char outTradeId[25]) {
  if (!toDevice || !toDevice[0] || boxIdx >= BOX_SLOTS) return false;
  if (party.box[boxIdx].empty() || party.boxIsLocked(boxIdx)) return false;
  if (gSocial.lockCount >= SOCIAL_MAX_LOCKS) return false;

  SocialOutEvent ev;
  makeId(ev.eventId, sizeof(ev.eventId), "to");
  ev.type = SOC_EV_TRADE_OFFER;
  strncpy(ev.toDevice, toDevice, sizeof(ev.toDevice) - 1);
  makeId(ev.refId, sizeof(ev.refId), "tr");
  ev.mon = party.box[boxIdx];
  const char *existingOt = party.boxOtAt(boxIdx);
  const char *useOt = (existingOt && existingOt[0]) ? existingOt : (trainerName && trainerName[0] ? trainerName : "TRAINER");
  strncpy(ev.monOt, useOt, OT_NAME_LEN - 1);
  ev.monOt[OT_NAME_LEN - 1] = 0;
  if (!pushEvent(ev)) return false;

  party.boxSetLocked(boxIdx, true);
  SocialOutboxLock &lk = gSocial.locks[gSocial.lockCount++];
  strncpy(lk.tradeId, ev.refId, sizeof(lk.tradeId) - 1);
  lk.tradeId[sizeof(lk.tradeId) - 1] = 0;
  lk.mon = ev.mon;
  strncpy(lk.ot, ev.monOt, OT_NAME_LEN - 1);
  lk.ot[OT_NAME_LEN - 1] = 0;
  saveLocksNvs();
  if (outTradeId) {
    strncpy(outTradeId, ev.refId, 24);
    outTradeId[24] = 0;
  }
  return true;
}

bool socialQueueTradeAccept(const char *tradeId, uint8_t returnBoxIdx, const char *trainerName, Party &pty, Pet &p) {
  if (!tradeId || !tradeId[0] || returnBoxIdx >= BOX_SLOTS) return false;
  if (pty.box[returnBoxIdx].empty() || pty.boxIsLocked(returnBoxIdx)) return false;

  int tIdx = -1;
  for (uint8_t i = 0; i < gSocial.tradeCount; i++) {
    if (strcmp(gSocial.trades[i].id, tradeId) == 0 &&
        gSocial.trades[i].status == SOC_TR_PENDING &&
        strcmp(gSocial.trades[i].toDevice, gSocialCfg.deviceId) == 0) {
      tIdx = i;
      break;
    }
  }
  if (tIdx < 0) return false;
  SocialTrade &tr = gSocial.trades[tIdx];

  SocialOutEvent ev;
  makeId(ev.eventId, sizeof(ev.eventId), "ta");
  ev.type = SOC_EV_TRADE_ACCEPT;
  strncpy(ev.refId, tradeId, sizeof(ev.refId) - 1);
  ev.mon = pty.box[returnBoxIdx];
  const char *existingOt = pty.boxOtAt(returnBoxIdx);
  const char *useOt = (existingOt && existingOt[0]) ? existingOt : (trainerName && trainerName[0] ? trainerName : "TRAINER");
  strncpy(ev.monOt, useOt, OT_NAME_LEN - 1);
  ev.monOt[OT_NAME_LEN - 1] = 0;
  if (!pushEvent(ev)) return false;

  // Player B immediately completes the swap locally and gets Link Cable anim!
  PartyMon sent = pty.box[returnBoxIdx];
  const char *inOt = tr.offerOt[0] ? tr.offerOt : tr.fromName;
  pty.boxReplaceAt(returnBoxIdx, tr.offerMon, inOt);
  p.registerWildSpecies(tr.offerMon.dex, tr.offerMon.shiny != 0);
  tr.status = SOC_TR_ACCEPTED;

  gSocial.linkAnim.active = true;
  gSocial.linkAnim.sentDex = sent.dex;
  gSocial.linkAnim.sentShiny = sent.shiny != 0;
  gSocial.linkAnim.recvDex = tr.offerMon.dex;
  gSocial.linkAnim.recvShiny = tr.offerMon.shiny != 0;
  strncpy(gSocial.linkAnim.peerName, tr.fromName, sizeof(gSocial.linkAnim.peerName) - 1);
  gSocial.linkAnim.peerName[sizeof(gSocial.linkAnim.peerName) - 1] = 0;
  gSocial.linkAnim.startMs = millis();
  gSocial.linkAnim.untilMs = gSocial.linkAnim.startMs + 2600UL;
  return true;
}

bool socialQueueTradeDecline(const char *tradeId) {
  if (!tradeId || !tradeId[0]) return false;
  SocialOutEvent ev;
  makeId(ev.eventId, sizeof(ev.eventId), "td");
  ev.type = SOC_EV_TRADE_DECLINE;
  strncpy(ev.refId, tradeId, sizeof(ev.refId) - 1);
  if (!pushEvent(ev)) return false;
  for (uint8_t i = 0; i < gSocial.tradeCount; i++) {
    if (strcmp(gSocial.trades[i].id, tradeId) == 0) {
      gSocial.trades[i].status = SOC_TR_DECLINED;
      break;
    }
  }
  return true;
}

bool socialQueueTradeCancel(const char *tradeId, Party &pty) {
  if (!tradeId || !tradeId[0]) return false;
  SocialOutEvent ev;
  makeId(ev.eventId, sizeof(ev.eventId), "tc");
  ev.type = SOC_EV_TRADE_CANCEL;
  strncpy(ev.refId, tradeId, sizeof(ev.refId) - 1);
  if (!pushEvent(ev)) return false;
  // Unlock immediately for Player A
  for (uint8_t k = 0; k < gSocial.lockCount; k++) {
    if (strcmp(gSocial.locks[k].tradeId, tradeId) == 0) {
      int slot = findLockedBoxSlot(pty, gSocial.locks[k]);
      if (slot >= 0) pty.boxSetLocked((uint8_t)slot, false);
      removeLockAt(k);
      break;
    }
  }
  for (uint8_t i = 0; i < gSocial.tradeCount; i++) {
    if (strcmp(gSocial.trades[i].id, tradeId) == 0) {
      gSocial.trades[i].status = SOC_TR_CANCELED;
      break;
    }
  }
  return true;
}

static void queueTradeAck(const char *tradeId) {
  SocialOutEvent ev;
  makeId(ev.eventId, sizeof(ev.eventId), "tk");
  ev.type = SOC_EV_TRADE_ACK;
  strncpy(ev.refId, tradeId, sizeof(ev.refId) - 1);
  pushEvent(ev);
}

// ---------------------------------------------------------------------------
// Playdate Runtime (Hold-Until-Wake + 11-Min Clear Runway)
// ---------------------------------------------------------------------------

static bool brotherVisitedToday(const char *devId, uint32_t day) {
  if (gSocial.playdate.visitDay != day) return false;
  uint32_t h = socialHashStr(devId);
  for (uint8_t i = 0; i < gSocial.playdate.visitedCount && i < SOCIAL_MAX_MEMBERS; i++) {
    if (gSocial.playdate.visitedHash[i] == h) return true;
  }
  return false;
}

bool socialTryStartPlaydateOnWake(uint32_t nowEpoch, const Pet &p) {
  SocialPlaydate &pd = gSocial.playdate;
  if (pd.active) return true;
  uint32_t day = nowEpoch ? nowEpoch / 86400UL : 1;
  if (pd.visitDay != day) {
    pd.visitDay = day;
    pd.visitsToday = 0;
    pd.visitedCount = 0;
  }
  bool ok = socialCanStartPlaydate(pd.queued, p.wildActive(nowEpoch),
                                   p.nextSpawnEpoch, nowEpoch,
                                   p.wildSuppressed(), pd.visitsToday);
  if (!ok) return false;
  pd.queued = false;
  pd.active = true;
  pd.interacted = false;
  pd.activeUntilEpoch = nowEpoch ? (nowEpoch + SOCIAL_PLAYDATE_DUR_SEC) : 0;
  pd.visitsToday++;
  if (pd.visitedCount < SOCIAL_MAX_MEMBERS && pd.fromDevice[0]) {
    pd.visitedHash[pd.visitedCount++] = socialHashStr(pd.fromDevice);
  }
  saveMetaNvs();
  return true;
}

void socialUpdatePlaydate(uint32_t nowEpoch, const Pet &p) {
  SocialPlaydate &pd = gSocial.playdate;
  if (!pd.active) return;
  if (p.wildSuppressed() || p.wildActive(nowEpoch) ||
      (nowEpoch > 0 && pd.activeUntilEpoch > 0 && nowEpoch >= pd.activeUntilEpoch)) {
    pd.active = false;
    pd.interacted = false;
  }
}

bool socialInteractPlaydate(Pet &p, bool &ballAdded) {
  ballAdded = false;
  SocialPlaydate &pd = gSocial.playdate;
  if (!pd.active) return false;
  pd.bannerUntilMs = millis() + 4000UL;
  if (pd.interacted) return true;
  pd.interacted = true;
  p.applyPlaydateReward(ballAdded);
  return true;
}

bool socialSimulatePlaydate(int16_t dex, bool shiny, const char *trainer, const char *nick, uint32_t nowEpoch) {
  if (dex < 1 || dex > DEX_COUNT) dex = 25;
  SocialPlaydate &pd = gSocial.playdate;
  pd.queued = false;
  pd.active = true;
  pd.interacted = false;
  snprintf(pd.fromDevice, sizeof(pd.fromDevice), "sim-%d", (int)dex);
  strncpy(pd.trainerName, trainer && trainer[0] ? trainer : "BRO", sizeof(pd.trainerName) - 1);
  pd.trainerName[sizeof(pd.trainerName) - 1] = 0;
  pd.dex = dex;
  pd.shiny = shiny;
  const char *nk = (nick && nick[0]) ? nick : DEX_TBL[dex].name;
  strncpy(pd.nick, nk, sizeof(pd.nick) - 1);
  pd.nick[sizeof(pd.nick) - 1] = 0;
  pd.activeUntilEpoch = nowEpoch ? (nowEpoch + SOCIAL_PLAYDATE_DUR_SEC) : 0;
  return true;
}

void socialSimulatePostcard(uint8_t kind, int16_t dex, bool shiny, const char *fromName, uint32_t nowEpoch) {
  if (gSocial.postcardCount >= SOCIAL_MAX_POSTCARDS) gSocial.postcardCount = SOCIAL_MAX_POSTCARDS - 1;
  for (int i = gSocial.postcardCount; i > 0; i--) gSocial.postcards[i] = gSocial.postcards[i - 1];
  SocialPostcard &pc = gSocial.postcards[0];
  pc = SocialPostcard();
  makeId(pc.id, sizeof(pc.id), "sp");
  strncpy(pc.fromDevice, "sim-bro", sizeof(pc.fromDevice) - 1);
  strncpy(pc.fromName, fromName && fromName[0] ? fromName : "BRO", sizeof(pc.fromName) - 1);
  pc.kind = kind ? kind : SOC_PC_SHINY;
  pc.dex = (dex >= 1 && dex <= DEX_COUNT) ? dex : 6;
  pc.shiny = shiny;
  pc.createdAt = nowEpoch ? nowEpoch : 1;
  gSocial.postcardCount++;
  char msg[52];
  snprintf(msg, sizeof(msg), "Postcard from %s!", pc.fromName);
  socialPushToast(msg, 3);
}

// ---------------------------------------------------------------------------
// Toast Queue & Unread Badges
// ---------------------------------------------------------------------------

void socialPushToast(const char *text, uint8_t kind, uint8_t ballType) {
  if (!text || !text[0]) return;
  if (gSocial.toastCount >= SOCIAL_TOAST_MAX) return;
  SocialToast &t = gSocial.toasts[gSocial.toastCount++];
  strncpy(t.text, text, sizeof(t.text) - 1);
  t.text[sizeof(t.text) - 1] = 0;
  t.kind = kind;
  t.ballType = ballType;
}

bool socialPollToast(uint32_t nowMs, bool canShow) {
  if (gSocial.activeToast.text[0] && nowMs >= gSocial.toastUntilMs) {
    gSocial.activeToast = SocialToast();
  }
  if (!canShow || gSocial.activeToast.text[0] || gSocial.toastCount == 0) return false;
  gSocial.activeToast = gSocial.toasts[0];
  for (uint8_t i = 0; i + 1 < gSocial.toastCount; i++) gSocial.toasts[i] = gSocial.toasts[i + 1];
  gSocial.toastCount--;
  gSocial.toastUntilMs = nowMs + 4000UL;
  return true;
}

uint8_t socialIncomingTradeCount() {
  uint8_t n = 0;
  for (uint8_t i = 0; i < gSocial.tradeCount; i++) {
    const SocialTrade &tr = gSocial.trades[i];
    if (tr.status == SOC_TR_PENDING && strcmp(tr.toDevice, gSocialCfg.deviceId) == 0) n++;
  }
  return n;
}

uint8_t socialUnreadPostcardCount() {
  uint8_t n = 0;
  for (uint8_t i = 0; i < gSocial.postcardCount; i++) {
    if (strcmp(gSocial.postcards[i].fromDevice, gSocialCfg.deviceId) != 0 &&
        gSocial.postcards[i].createdAt > gSocial.lastSeenPostcardTs) {
      n++;
    }
  }
  return n;
}

void socialMarkPostcardsRead() {
  uint32_t best = gSocial.lastSeenPostcardTs;
  for (uint8_t i = 0; i < gSocial.postcardCount; i++) {
    if (gSocial.postcards[i].createdAt > best) best = gSocial.postcards[i].createdAt;
  }
  if (best != gSocial.lastSeenPostcardTs) {
    gSocial.lastSeenPostcardTs = best;
    saveMetaNvs();
  }
}

// ---------------------------------------------------------------------------
// Compact JSON Serializer (zero heap, fixed output buffer)
// ---------------------------------------------------------------------------

struct JBuf {
  char *b;
  size_t cap;
  size_t len;
  void raw(const char *s) {
    while (*s && len + 1 < cap) b[len++] = *s++;
    b[len] = 0;
  }
  void ch(char c) {
    if (len + 1 < cap) { b[len++] = c; b[len] = 0; }
  }
  void num(long v) {
    char tmp[24];
    snprintf(tmp, sizeof(tmp), "%ld", v);
    raw(tmp);
  }
  void unum(unsigned long v) {
    char tmp[24];
    snprintf(tmp, sizeof(tmp), "%lu", v);
    raw(tmp);
  }
  void str(const char *s) {
    ch('"');
    if (s) {
      while (*s && len + 2 < cap) {
        char c = *s++;
        if (c == '"' || c == '\\') { ch('\\'); ch(c); }
        else if ((uint8_t)c >= 0x20 && (uint8_t)c < 0x7F) ch(c);
      }
    }
    ch('"');
  }
  void monObj(const PartyMon &m, const char *ot) {
    raw("{\"dex\":"); num(m.dex);
    raw(",\"level\":"); num(m.level);
    raw(",\"medals\":"); num(m.medals);
    raw(",\"ivAtk\":"); num(m.ivAtk);
    raw(",\"ivDef\":"); num(m.ivDef);
    raw(",\"ivSpe\":"); num(m.ivSpe);
    raw(",\"ivHp\":"); num(m.ivHp);
    raw(",\"trAtk\":"); num(m.trAtk);
    raw(",\"trDef\":"); num(m.trDef);
    raw(",\"trSpe\":"); num(m.trSpe);
    raw(",\"shiny\":"); raw(m.shiny ? "true" : "false");
    raw(",\"nick\":"); str(m.nick);
    raw(",\"moves\":[");
    for (int i = 0; i < MOVE_SLOTS; i++) { if (i) ch(','); num(m.moves[i]); }
    raw("],\"ot\":"); str(ot ? ot : "");
    ch('}');
  }
};

size_t socialBuildSyncJson(char *buf, size_t cap, const Pet &p, const Party &pty, uint32_t nowEpoch) {
  if (!buf || cap < 64) return 0;
  buf[0] = 0;
  JBuf j{ buf, cap, 0 };
  const char *tname = p.trainerName[0] ? p.trainerName : "TRAINER";
  j.raw("{\"groupCode\":"); j.str(gSocialCfg.groupCode);
  j.raw(",\"groupPasscode\":"); j.str(gSocialCfg.groupPass);
  j.raw(",\"deviceId\":"); j.str(gSocialCfg.deviceId);
  j.raw(",\"trainerName\":"); j.str(tname);
  if (nowEpoch > 0) { j.raw(",\"clientTs\":"); j.unum(nowEpoch); }
  j.raw(",\"snapshot\":{\"speciesId\":"); j.num(p.speciesId);
  j.raw(",\"shiny\":"); j.raw(p.shiny ? "true" : "false");
  j.raw(",\"nick\":"); j.str(p.nick);
  j.raw(",\"level\":"); j.num(p.level());
  j.raw(",\"isEgg\":"); j.raw(p.isEgg() ? "true" : "false");
  j.raw(",\"dexCount\":"); j.num(p.registeredCount());
  j.raw(",\"streak\":"); j.num(p.streak);
  j.raw(",\"party\":[");
  bool firstP = true;
  for (uint8_t i = 0; i < PARTY_SLOTS; i++) {
    if (pty.slots[i].empty()) continue;
    if (!firstP) j.ch(',');
    firstP = false;
    j.raw("{\"dex\":"); j.num(pty.slots[i].dex);
    j.raw(",\"shiny\":"); j.raw(pty.slots[i].shiny ? "true" : "false");
    j.ch('}');
  }
  j.raw("]},\"events\":[");
  bool firstE = true;
  for (uint8_t i = 0; i < gSocial.queueCount; i++) {
    const SocialOutEvent &e = gSocial.queue[i];
    if (e.type == SOC_EV_NONE) continue;
    if (!firstE) j.ch(',');
    firstE = false;
    j.raw("{\"eventId\":"); j.str(e.eventId);
    switch (e.type) {
      case SOC_EV_CARE: {
        static const char *CK[3] = { "cheer", "treat", "ball" };
        j.raw(",\"type\":\"care\",\"toDevice\":"); j.str(e.toDevice);
        j.raw(",\"kind\":"); j.str(CK[e.argA >= 0 && e.argA < 3 ? e.argA : 0]);
        j.raw(",\"ballType\":"); j.num(e.argB);
        break;
      }
      case SOC_EV_POSTCARD: {
        const char *pk = (e.argA == SOC_PC_FINAL_EVO) ? "final_evo"
                       : (e.argA == SOC_PC_RAID_WIN)  ? "raid_win" : "shiny";
        j.raw(",\"type\":\"postcard\",\"kind\":"); j.str(pk);
        j.raw(",\"speciesId\":"); j.num(e.argB & 0xFFFF);
        j.raw(",\"shiny\":"); j.raw((e.argB & 0x10000) ? "true" : "false");
        j.raw(",\"extra\":"); j.str(e.extra);
        break;
      }
      case SOC_EV_CHEER:
        j.raw(",\"type\":\"cheer\",\"postcardId\":"); j.str(e.refId);
        break;
      case SOC_EV_RAID_DMG:
        j.raw(",\"type\":\"raid_dmg\",\"damage\":"); j.num(e.argA);
        break;
      case SOC_EV_RAID_CLAIM:
        j.raw(",\"type\":\"raid_claim\",\"weekendKey\":"); j.str(e.refId);
        break;
      case SOC_EV_TRADE_OFFER:
        j.raw(",\"type\":\"trade_offer\",\"tradeId\":"); j.str(e.refId);
        j.raw(",\"toDevice\":"); j.str(e.toDevice);
        j.raw(",\"offerMon\":"); j.monObj(e.mon, e.monOt);
        break;
      case SOC_EV_TRADE_ACCEPT:
        j.raw(",\"type\":\"trade_accept\",\"tradeId\":"); j.str(e.refId);
        j.raw(",\"returnMon\":"); j.monObj(e.mon, e.monOt);
        break;
      case SOC_EV_TRADE_DECLINE:
        j.raw(",\"type\":\"trade_decline\",\"tradeId\":"); j.str(e.refId);
        break;
      case SOC_EV_TRADE_CANCEL:
        j.raw(",\"type\":\"trade_cancel\",\"tradeId\":"); j.str(e.refId);
        break;
      case SOC_EV_TRADE_ACK:
        j.raw(",\"type\":\"trade_ack\",\"tradeId\":"); j.str(e.refId);
        break;
      default: break;
    }
    j.ch('}');
  }
  j.raw("]}");
  return j.len;
}

// ---------------------------------------------------------------------------
// Zero-allocation recursive-descent JSON reader
// ---------------------------------------------------------------------------

struct JCur { const char *p; };

static void jWs(JCur &c) {
  while (*c.p == ' ' || *c.p == '\t' || *c.p == '\r' || *c.p == '\n') c.p++;
}

static bool jStr(JCur &c, char *out, size_t cap) {
  jWs(c);
  if (*c.p != '"') return false;
  c.p++;
  size_t w = 0;
  while (*c.p && *c.p != '"') {
    char ch = *c.p++;
    if (ch == '\\' && *c.p) {
      char esc = *c.p++;
      if (esc == 'n') ch = '\n';
      else if (esc == 't') ch = '\t';
      else if (esc == 'u' && c.p[0] && c.p[1] && c.p[2] && c.p[3]) {
        c.p += 4; ch = '?';
      } else ch = esc;
    }
    if (out && cap > 1 && w + 1 < cap) out[w++] = ch;
  }
  if (out && cap > 0) out[w] = 0;
  if (*c.p == '"') c.p++;
  return true;
}

static bool jInt(JCur &c, int64_t &out) {
  jWs(c);
  char *end = nullptr;
  long long v = strtoll(c.p, &end, 10);
  if (end == c.p) return false;
  out = (int64_t)v;
  c.p = end;
  // skip optional decimal part if float
  if (*c.p == '.') { c.p++; while (*c.p >= '0' && *c.p <= '9') c.p++; }
  return true;
}

static bool jBool(JCur &c, bool &out) {
  jWs(c);
  if (strncmp(c.p, "true", 4) == 0) { c.p += 4; out = true; return true; }
  if (strncmp(c.p, "false", 5) == 0) { c.p += 5; out = false; return true; }
  int64_t n = 0;
  if (jInt(c, n)) { out = (n != 0); return true; }
  return false;
}

static void jSkipVal(JCur &c, int depth = 0) {
  if (depth > 12) return;
  jWs(c);
  if (*c.p == '"') { jStr(c, nullptr, 0); return; }
  if (*c.p == '{') {
    c.p++;
    while (*c.p) {
      jWs(c);
      if (*c.p == '}') { c.p++; return; }
      if (*c.p == ',') { c.p++; continue; }
      jStr(c, nullptr, 0);
      jWs(c); if (*c.p == ':') c.p++;
      jSkipVal(c, depth + 1);
    }
    return;
  }
  if (*c.p == '[') {
    c.p++;
    while (*c.p) {
      jWs(c);
      if (*c.p == ']') { c.p++; return; }
      if (*c.p == ',') { c.p++; continue; }
      jSkipVal(c, depth + 1);
    }
    return;
  }
  while (*c.p && *c.p != ',' && *c.p != '}' && *c.p != ']' &&
         *c.p != ' ' && *c.p != '\n' && *c.p != '\r' && *c.p != '\t') c.p++;
}

static bool jParseMon(JCur &c, PartyMon &m, char otOut[OT_NAME_LEN]) {
  jWs(c);
  m = PartyMon();
  otOut[0] = 0;
  if (strncmp(c.p, "null", 4) == 0) { c.p += 4; return false; }
  if (*c.p != '{') { jSkipVal(c); return false; }
  c.p++;
  char key[24];
  while (*c.p) {
    jWs(c);
    if (*c.p == '}') { c.p++; break; }
    if (*c.p == ',') { c.p++; continue; }
    if (!jStr(c, key, sizeof(key))) break;
    jWs(c); if (*c.p == ':') c.p++;
    int64_t v = 0; bool b = false;
    if (!strcmp(key, "dex") && jInt(c, v)) m.dex = (int16_t)v;
    else if (!strcmp(key, "level") && jInt(c, v)) m.level = (uint16_t)v;
    else if (!strcmp(key, "medals") && jInt(c, v)) m.medals = (uint16_t)v;
    else if (!strcmp(key, "ivAtk") && jInt(c, v)) m.ivAtk = (uint8_t)v;
    else if (!strcmp(key, "ivDef") && jInt(c, v)) m.ivDef = (uint8_t)v;
    else if (!strcmp(key, "ivSpe") && jInt(c, v)) m.ivSpe = (uint8_t)v;
    else if (!strcmp(key, "ivHp") && jInt(c, v)) m.ivHp = (uint8_t)v;
    else if (!strcmp(key, "trAtk") && jInt(c, v)) m.trAtk = (uint8_t)v;
    else if (!strcmp(key, "trDef") && jInt(c, v)) m.trDef = (uint8_t)v;
    else if (!strcmp(key, "trSpe") && jInt(c, v)) m.trSpe = (uint8_t)v;
    else if (!strcmp(key, "shiny") && jBool(c, b)) m.shiny = b ? 1 : 0;
    else if (!strcmp(key, "nick")) jStr(c, m.nick, sizeof(m.nick));
    else if (!strcmp(key, "ot")) jStr(c, otOut, OT_NAME_LEN);
    else if (!strcmp(key, "moves")) {
      jWs(c);
      if (*c.p == '[') {
        c.p++;
        int mi = 0;
        while (*c.p) {
          jWs(c);
          if (*c.p == ']') { c.p++; break; }
          if (*c.p == ',') { c.p++; continue; }
          if (jInt(c, v) && mi < MOVE_SLOTS) m.moves[mi++] = (uint8_t)v;
          else jSkipVal(c);
        }
      } else jSkipVal(c);
    } else jSkipVal(c);
  }
  if (m.dex < 1 || m.dex > DEX_COUNT) m.dex = 0;
  return !m.empty();
}

static void jParseMember(JCur &c, SocialMember &m) {
  m = SocialMember();
  jWs(c);
  if (*c.p != '{') { jSkipVal(c); return; }
  c.p++;
  char key[24];
  while (*c.p) {
    jWs(c);
    if (*c.p == '}') { c.p++; break; }
    if (*c.p == ',') { c.p++; continue; }
    if (!jStr(c, key, sizeof(key))) break;
    jWs(c); if (*c.p == ':') c.p++;
    int64_t v = 0; bool b = false;
    if (!strcmp(key, "deviceId")) jStr(c, m.deviceId, sizeof(m.deviceId));
    else if (!strcmp(key, "trainerName")) jStr(c, m.name, sizeof(m.name));
    else if (!strcmp(key, "speciesId") && jInt(c, v)) m.speciesId = (int16_t)v;
    else if (!strcmp(key, "shiny") && jBool(c, b)) m.shiny = b;
    else if (!strcmp(key, "nick")) jStr(c, m.nick, sizeof(m.nick));
    else if (!strcmp(key, "level") && jInt(c, v)) m.level = (uint8_t)v;
    else if (!strcmp(key, "isEgg") && jBool(c, b)) m.isEgg = b;
    else if (!strcmp(key, "dexCount") && jInt(c, v)) m.dexCount = (uint16_t)v;
    else if (!strcmp(key, "streak") && jInt(c, v)) m.streak = (uint16_t)v;
    else if (!strcmp(key, "lastSyncTs") && jInt(c, v)) m.lastSyncTs = (uint32_t)v;
    else if (!strcmp(key, "party")) {
      jWs(c);
      if (*c.p == '[') {
        c.p++;
        while (*c.p) {
          jWs(c);
          if (*c.p == ']') { c.p++; break; }
          if (*c.p == ',') { c.p++; continue; }
          if (*c.p == '{') {
            c.p++;
            int16_t pd = 0; bool ps = false;
            char pk[16];
            while (*c.p) {
              jWs(c);
              if (*c.p == '}') { c.p++; break; }
              if (*c.p == ',') { c.p++; continue; }
              if (!jStr(c, pk, sizeof(pk))) break;
              jWs(c); if (*c.p == ':') c.p++;
              if (!strcmp(pk, "dex") && jInt(c, v)) pd = (int16_t)v;
              else if (!strcmp(pk, "shiny") && jBool(c, b)) ps = b;
              else jSkipVal(c);
            }
            if (pd >= 1 && pd <= DEX_COUNT && m.partyCount < PARTY_SLOTS) {
              m.partyDex[m.partyCount] = pd;
              m.partyShiny[m.partyCount] = ps ? 1 : 0;
              m.partyCount++;
            }
          } else jSkipVal(c);
        }
      } else jSkipVal(c);
    } else jSkipVal(c);
  }
}

bool socialApplySyncJson(const char *json, Pet &p, Party &pty, uint32_t nowEpoch) {
  if (!json) return false;
  JCur c{ json };
  jWs(c);
  if (*c.p != '{') return false;
  c.p++;

  bool anyMetaChanged = false;
  bool anyQueueChanged = false;
  uint32_t serverTs = nowEpoch;

  SocialMember newMembers[SOCIAL_MAX_MEMBERS];
  uint8_t newMemberCount = 0;
  SocialPostcard newPostcards[SOCIAL_MAX_POSTCARDS];
  uint8_t newPostcardCount = 0;
  SocialTrade newTrades[SOCIAL_MAX_TRADES];
  uint8_t newTradeCount = 0;
  SocialRaid newRaid;
  for (uint8_t i = 0; i < SOCIAL_MAX_MEMBERS; i++) newRaid.breakdownName[i][0] = 0;
  bool gotMembers = false, gotPostcards = false, gotTrades = false, gotRaid = false;

  char key[32];
  while (*c.p) {
    jWs(c);
    if (*c.p == '}') { c.p++; break; }
    if (*c.p == ',') { c.p++; continue; }
    if (!jStr(c, key, sizeof(key))) break;
    jWs(c); if (*c.p == ':') c.p++;

    int64_t iv = 0;
    if (!strcmp(key, "serverTs") && jInt(c, iv)) {
      serverTs = (uint32_t)iv;
      gSocial.lastServerTs = serverTs;
    } else if (!strcmp(key, "acceptedEvents")) {
      jWs(c);
      if (*c.p == '[') {
        c.p++;
        char eid[24];
        while (*c.p) {
          jWs(c);
          if (*c.p == ']') { c.p++; break; }
          if (*c.p == ',') { c.p++; continue; }
          if (jStr(c, eid, sizeof(eid))) {
            for (uint8_t q = 0; q < gSocial.queueCount; ) {
              if (strcmp(gSocial.queue[q].eventId, eid) == 0) {
                for (uint8_t k = q; k + 1 < gSocial.queueCount; k++) gSocial.queue[k] = gSocial.queue[k + 1];
                gSocial.queueCount--;
                anyQueueChanged = true;
              } else q++;
            }
          } else jSkipVal(c);
        }
      } else jSkipVal(c);
    } else if (!strcmp(key, "members")) {
      gotMembers = true;
      jWs(c);
      if (*c.p == '[') {
        c.p++;
        while (*c.p) {
          jWs(c);
          if (*c.p == ']') { c.p++; break; }
          if (*c.p == ',') { c.p++; continue; }
          if (newMemberCount < SOCIAL_MAX_MEMBERS) {
            jParseMember(c, newMembers[newMemberCount++]);
          } else jSkipVal(c);
        }
      } else jSkipVal(c);
    } else if (!strcmp(key, "carePackages")) {
      jWs(c);
      if (*c.p == '[') {
        c.p++;
        while (*c.p) {
          jWs(c);
          if (*c.p == ']') { c.p++; break; }
          if (*c.p == ',') { c.p++; continue; }
          if (*c.p == '{') {
            c.p++;
            char fromName[13] = "BRO", kindStr[12] = "";
            uint8_t btype = 0;
            char ck[20];
            while (*c.p) {
              jWs(c);
              if (*c.p == '}') { c.p++; break; }
              if (*c.p == ',') { c.p++; continue; }
              if (!jStr(c, ck, sizeof(ck))) break;
              jWs(c); if (*c.p == ':') c.p++;
              if (!strcmp(ck, "fromName")) jStr(c, fromName, sizeof(fromName));
              else if (!strcmp(ck, "kind")) jStr(c, kindStr, sizeof(kindStr));
              else if (!strcmp(ck, "ballType") && jInt(c, iv)) btype = (uint8_t)iv;
              else jSkipVal(c);
            }
            uint8_t added = 0;
            char msg[52];
            if (!strcmp(kindStr, "cheer")) {
              p.applyCarePackage(0, 0, added);
              snprintf(msg, sizeof(msg), "%s cheered! +15 JOY", fromName);
              socialPushToast(msg, 2);
            } else if (!strcmp(kindStr, "treat")) {
              p.applyCarePackage(1, 0, added);
              snprintf(msg, sizeof(msg), "Treat from %s! +30 FOOD", fromName);
              socialPushToast(msg, 2);
            } else if (!strcmp(kindStr, "ball") && btype < BALL_COUNT) {
              static const char *BN[BALL_COUNT] = { "Poke", "Great", "Ultra", "Master" };
              p.applyCarePackage(2, btype, added);
              if (added > 0) snprintf(msg, sizeof(msg), "Gift %s: +1 %s Ball!", fromName, BN[btype]);
              else snprintf(msg, sizeof(msg), "Gift %s: %s (FULL)", fromName, BN[btype]);
              socialPushToast(msg, 2, btype);
            }
          } else jSkipVal(c);
        }
      } else jSkipVal(c);
    } else if (!strcmp(key, "cheers")) {
      jWs(c);
      if (*c.p == '[') {
        c.p++;
        while (*c.p) {
          jWs(c);
          if (*c.p == ']') { c.p++; break; }
          if (*c.p == ',') { c.p++; continue; }
          if (*c.p == '{') {
            c.p++;
            char fromName[13] = "BRO";
            char ck[20];
            while (*c.p) {
              jWs(c);
              if (*c.p == '}') { c.p++; break; }
              if (*c.p == ',') { c.p++; continue; }
              if (!jStr(c, ck, sizeof(ck))) break;
              jWs(c); if (*c.p == ':') c.p++;
              if (!strcmp(ck, "fromName")) jStr(c, fromName, sizeof(fromName));
              else jSkipVal(c);
            }
            p.applyIncomingCheer();
            char msg[52];
            snprintf(msg, sizeof(msg), "%s cheered you! +5 JOY", fromName);
            socialPushToast(msg, 2);
          } else jSkipVal(c);
        }
      } else jSkipVal(c);
    } else if (!strcmp(key, "postcards")) {
      gotPostcards = true;
      jWs(c);
      if (*c.p == '[') {
        c.p++;
        while (*c.p) {
          jWs(c);
          if (*c.p == ']') { c.p++; break; }
          if (*c.p == ',') { c.p++; continue; }
          if (*c.p == '{' && newPostcardCount < SOCIAL_MAX_POSTCARDS) {
            c.p++;
            SocialPostcard &pc = newPostcards[newPostcardCount++];
            pc = SocialPostcard();
            char pk[20], kstr[16] = "";
            bool bv = false;
            while (*c.p) {
              jWs(c);
              if (*c.p == '}') { c.p++; break; }
              if (*c.p == ',') { c.p++; continue; }
              if (!jStr(c, pk, sizeof(pk))) break;
              jWs(c); if (*c.p == ':') c.p++;
              if (!strcmp(pk, "id")) jStr(c, pc.id, sizeof(pc.id));
              else if (!strcmp(pk, "fromDevice")) jStr(c, pc.fromDevice, sizeof(pc.fromDevice));
              else if (!strcmp(pk, "fromName")) jStr(c, pc.fromName, sizeof(pc.fromName));
              else if (!strcmp(pk, "kind")) {
                jStr(c, kstr, sizeof(kstr));
                if (!strcmp(kstr, "shiny")) pc.kind = SOC_PC_SHINY;
                else if (!strcmp(kstr, "final_evo")) pc.kind = SOC_PC_FINAL_EVO;
                else if (!strcmp(kstr, "raid_win")) pc.kind = SOC_PC_RAID_WIN;
              }
              else if (!strcmp(pk, "speciesId") && jInt(c, iv)) pc.dex = (int16_t)iv;
              else if (!strcmp(pk, "shiny") && jBool(c, bv)) pc.shiny = bv;
              else if (!strcmp(pk, "extra")) jStr(c, pc.extra, sizeof(pc.extra));
              else if (!strcmp(pk, "createdAt") && jInt(c, iv)) pc.createdAt = (uint32_t)iv;
              else if (!strcmp(pk, "cheered") && jBool(c, bv)) pc.cheered = bv;
              else jSkipVal(c);
            }
          } else jSkipVal(c);
        }
      } else jSkipVal(c);
    } else if (!strcmp(key, "trades")) {
      gotTrades = true;
      jWs(c);
      if (*c.p == '[') {
        c.p++;
        while (*c.p) {
          jWs(c);
          if (*c.p == ']') { c.p++; break; }
          if (*c.p == ',') { c.p++; continue; }
          if (*c.p == '{' && newTradeCount < SOCIAL_MAX_TRADES) {
            c.p++;
            SocialTrade &tr = newTrades[newTradeCount++];
            tr = SocialTrade();
            char tk[20], st[16] = "";
            while (*c.p) {
              jWs(c);
              if (*c.p == '}') { c.p++; break; }
              if (*c.p == ',') { c.p++; continue; }
              if (!jStr(c, tk, sizeof(tk))) break;
              jWs(c); if (*c.p == ':') c.p++;
              if (!strcmp(tk, "id")) jStr(c, tr.id, sizeof(tr.id));
              else if (!strcmp(tk, "fromDevice")) jStr(c, tr.fromDevice, sizeof(tr.fromDevice));
              else if (!strcmp(tk, "fromName")) jStr(c, tr.fromName, sizeof(tr.fromName));
              else if (!strcmp(tk, "toDevice")) jStr(c, tr.toDevice, sizeof(tr.toDevice));
              else if (!strcmp(tk, "toName")) jStr(c, tr.toName, sizeof(tr.toName));
              else if (!strcmp(tk, "offerMon")) jParseMon(c, tr.offerMon, tr.offerOt);
              else if (!strcmp(tk, "returnMon")) tr.hasReturn = jParseMon(c, tr.returnMon, tr.returnOt);
              else if (!strcmp(tk, "status")) {
                jStr(c, st, sizeof(st));
                if (!strcmp(st, "pending")) tr.status = SOC_TR_PENDING;
                else if (!strcmp(st, "accepted")) tr.status = SOC_TR_ACCEPTED;
                else if (!strcmp(st, "declined")) tr.status = SOC_TR_DECLINED;
                else if (!strcmp(st, "canceled")) tr.status = SOC_TR_CANCELED;
                else if (!strcmp(st, "expired")) tr.status = SOC_TR_EXPIRED;
              }
              else if (!strcmp(tk, "createdAt") && jInt(c, iv)) tr.createdAt = (uint32_t)iv;
              else if (!strcmp(tk, "expiresAt") && jInt(c, iv)) tr.expiresAt = (uint32_t)iv;
              else jSkipVal(c);
            }
          } else jSkipVal(c);
        }
      } else jSkipVal(c);
    } else if (!strcmp(key, "raid")) {
      gotRaid = true;
      jWs(c);
      if (*c.p == '{') {
        c.p++;
        char rk[24];
        bool bv = false;
        while (*c.p) {
          jWs(c);
          if (*c.p == '}') { c.p++; break; }
          if (*c.p == ',') { c.p++; continue; }
          if (!jStr(c, rk, sizeof(rk))) break;
          jWs(c); if (*c.p == ':') c.p++;
          if (!strcmp(rk, "active") && jBool(c, bv)) newRaid.active = bv;
          else if (!strcmp(rk, "live") && jBool(c, bv)) newRaid.live = bv;
          else if (!strcmp(rk, "weekendKey")) jStr(c, newRaid.weekendKey, sizeof(newRaid.weekendKey));
          else if (!strcmp(rk, "bossDex") && jInt(c, iv)) newRaid.bossDex = (int16_t)iv;
          else if (!strcmp(rk, "bossBiome") && jInt(c, iv)) newRaid.bossBiome = (uint8_t)iv;
          else if (!strcmp(rk, "maxHp") && jInt(c, iv)) newRaid.maxHp = (uint16_t)(iv > 65535 ? 65535 : iv);
          else if (!strcmp(rk, "curHp") && jInt(c, iv)) newRaid.curHp = (uint16_t)(iv > 65535 ? 65535 : iv);
          else if (!strcmp(rk, "startTs") && jInt(c, iv)) newRaid.startTs = (uint32_t)iv;
          else if (!strcmp(rk, "endTs") && jInt(c, iv)) newRaid.endTs = (uint32_t)iv;
          else if (!strcmp(rk, "defeated") && jBool(c, bv)) newRaid.defeated = bv;
          else if (!strcmp(rk, "finisherName")) jStr(c, newRaid.finisherName, sizeof(newRaid.finisherName));
          else if (!strcmp(rk, "myDamage") && jInt(c, iv)) newRaid.myDamage = (uint32_t)iv;
          else if (!strcmp(rk, "attemptsUsed") && jInt(c, iv)) newRaid.attemptsUsed = (uint8_t)iv;
          else if (!strcmp(rk, "cooldownSec") && jInt(c, iv)) newRaid.cooldownSec = (uint32_t)iv;
          else if (!strcmp(rk, "canFight") && jBool(c, bv)) newRaid.canFight = bv;
          else if (!strcmp(rk, "canClaim") && jBool(c, bv)) newRaid.canClaim = bv;
          else if (!strcmp(rk, "claimed") && jBool(c, bv)) newRaid.claimed = bv;
          else if (!strcmp(rk, "breakdown")) {
            jWs(c);
            if (*c.p == '[') {
              c.p++;
              while (*c.p) {
                jWs(c);
                if (*c.p == ']') { c.p++; break; }
                if (*c.p == ',') { c.p++; continue; }
                if (*c.p == '{' && newRaid.breakdownCount < SOCIAL_MAX_MEMBERS) {
                  c.p++;
                  uint8_t bi = newRaid.breakdownCount++;
                  newRaid.breakdownName[bi][0] = 0;
                  newRaid.breakdownDmg[bi] = 0;
                  char bk[16];
                  while (*c.p) {
                    jWs(c);
                    if (*c.p == '}') { c.p++; break; }
                    if (*c.p == ',') { c.p++; continue; }
                    if (!jStr(c, bk, sizeof(bk))) break;
                    jWs(c); if (*c.p == ':') c.p++;
                    if (!strcmp(bk, "name")) jStr(c, newRaid.breakdownName[bi], 13);
                    else if (!strcmp(bk, "damage") && jInt(c, iv)) newRaid.breakdownDmg[bi] = (uint32_t)iv;
                    else jSkipVal(c);
                  }
                } else jSkipVal(c);
              }
            } else jSkipVal(c);
          } else jSkipVal(c);
        }
        newRaid.syncedAtEpoch = nowEpoch ? nowEpoch : serverTs;
      } else jSkipVal(c);
    } else {
      jSkipVal(c);
    }
  }

  if (gotMembers) {
    gSocial.memberCount = newMemberCount;
    for (uint8_t i = 0; i < newMemberCount; i++) gSocial.members[i] = newMembers[i];

    // Queue a Cross-Country Playdate candidate (held until wake + 11-min runway)
    uint32_t day = (nowEpoch ? nowEpoch : serverTs) / 86400UL;
    if (gSocial.playdate.visitDay != day) {
      gSocial.playdate.visitDay = day;
      gSocial.playdate.visitsToday = 0;
      gSocial.playdate.visitedCount = 0;
      anyMetaChanged = true;
    }
    if (!gSocial.playdate.active && !gSocial.playdate.queued &&
        gSocial.playdate.visitsToday < SOCIAL_PLAYDATE_MAX_DAY) {
      for (uint8_t pass = 0; pass < gSocial.memberCount; pass++) {
        uint8_t idx = (gSocial.playdate.rotateIdx + pass) % gSocial.memberCount;
        const SocialMember &m = gSocial.members[idx];
        if (strcmp(m.deviceId, gSocialCfg.deviceId) == 0) continue;
        if (brotherVisitedToday(m.deviceId, day)) continue;
        int16_t pdex = 0; bool pshy = false; char pnick[12] = "";
        if (socialPickPlaydateSpecies(m, pdex, pshy, pnick)) {
          gSocial.playdate.queued = true;
          strncpy(gSocial.playdate.fromDevice, m.deviceId, sizeof(gSocial.playdate.fromDevice) - 1);
          strncpy(gSocial.playdate.trainerName, m.name, sizeof(gSocial.playdate.trainerName) - 1);
          gSocial.playdate.dex = pdex;
          gSocial.playdate.shiny = pshy;
          strncpy(gSocial.playdate.nick, pnick, sizeof(gSocial.playdate.nick) - 1);
          gSocial.playdate.rotateIdx = (uint8_t)((idx + 1) % gSocial.memberCount);
          break;
        }
      }
    }
  }

  if (gotPostcards) {
    uint32_t prevSeen = gSocial.lastSeenPostcardTs;
    gSocial.postcardCount = newPostcardCount;
    bool announced = false;
    for (uint8_t i = 0; i < newPostcardCount; i++) {
      gSocial.postcards[i] = newPostcards[i];
      if (!announced && strcmp(newPostcards[i].fromDevice, gSocialCfg.deviceId) != 0 &&
          newPostcards[i].createdAt > prevSeen) {
        char msg[52];
        snprintf(msg, sizeof(msg), "Postcard from %s!", newPostcards[i].fromName);
        socialPushToast(msg, 3);
        announced = true;
      }
    }
  }

  if (gotTrades) {
    gSocial.tradeCount = newTradeCount;
    for (uint8_t i = 0; i < newTradeCount; i++) {
      gSocial.trades[i] = newTrades[i];
      const SocialTrade &tr = gSocial.trades[i];
      // Settle our own outgoing trades (Player A side)
      if (strcmp(tr.fromDevice, gSocialCfg.deviceId) == 0) {
        int lkIdx = -1;
        for (uint8_t k = 0; k < gSocial.lockCount; k++) {
          if (strcmp(gSocial.locks[k].tradeId, tr.id) == 0) { lkIdx = k; break; }
        }
        if (lkIdx >= 0 && tr.status == SOC_TR_ACCEPTED && tr.hasReturn) {
          int slot = findLockedBoxSlot(pty, gSocial.locks[lkIdx]);
          const char *inOt = tr.returnOt[0] ? tr.returnOt : tr.toName;
          if (slot >= 0) pty.boxReplaceAt((uint8_t)slot, tr.returnMon, inOt);
          else pty.boxAdd(tr.returnMon, inOt);
          p.registerWildSpecies(tr.returnMon.dex, tr.returnMon.shiny != 0);
          removeLockAt((uint8_t)lkIdx);
          queueTradeAck(tr.id);
          anyQueueChanged = true;

          gSocial.linkAnim.active = true;
          gSocial.linkAnim.sentDex = tr.offerMon.dex;
          gSocial.linkAnim.sentShiny = tr.offerMon.shiny != 0;
          gSocial.linkAnim.recvDex = tr.returnMon.dex;
          gSocial.linkAnim.recvShiny = tr.returnMon.shiny != 0;
          strncpy(gSocial.linkAnim.peerName, tr.toName, sizeof(gSocial.linkAnim.peerName) - 1);
          gSocial.linkAnim.peerName[sizeof(gSocial.linkAnim.peerName) - 1] = 0;
          gSocial.linkAnim.startMs = millis();
          gSocial.linkAnim.untilMs = gSocial.linkAnim.startMs + 2600UL;
        } else if (lkIdx >= 0 &&
                   (tr.status == SOC_TR_DECLINED || tr.status == SOC_TR_EXPIRED || tr.status == SOC_TR_CANCELED)) {
          int slot = findLockedBoxSlot(pty, gSocial.locks[lkIdx]);
          if (slot >= 0) pty.boxSetLocked((uint8_t)slot, false);
          removeLockAt((uint8_t)lkIdx);
          queueTradeAck(tr.id);
          anyQueueChanged = true;
          socialPushToast("Trade returned to Box", 0);
        }
      }
    }
  }

  if (gotRaid) {
    gSocial.raid = newRaid;
    if (newRaid.live && !newRaid.defeated && newRaid.weekendKey[0] &&
        strcmp(gSocial.alertedWeekendKey, newRaid.weekendKey) != 0) {
      strncpy(gSocial.alertedWeekendKey, newRaid.weekendKey, sizeof(gSocial.alertedWeekendKey) - 1);
      gSocial.alertedWeekendKey[sizeof(gSocial.alertedWeekendKey) - 1] = 0;
      anyMetaChanged = true;
      const char *bname = (newRaid.bossDex >= 1 && newRaid.bossDex <= DEX_COUNT)
                              ? DEX_TBL[newRaid.bossDex].name : "BOSS";
      char msg[52];
      snprintf(msg, sizeof(msg), "RAID LIVE: %s!", bname);
      socialPushToast(msg, 1);
    }
  }

  if (anyQueueChanged) saveQueueNvs();
  if (anyMetaChanged) saveMetaNvs();
  gSocial.lastOkEpoch = nowEpoch ? nowEpoch : serverTs;
  gSocial.failStreak = 0;
  gSocial.nextRetryEpoch = 0;
  gSocial.syncState = SOC_SYNC_OK;
  return true;
}
