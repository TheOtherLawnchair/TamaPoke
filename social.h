#pragma once
#include <Arduino.h>
#include "pet.h"
#include "party.h"

// Private-Group Async Community System (Weekend Co-op Raids, Cross-Country
// Playdates, Care Packages, Curated Postcards, and 2-Way Mailbox Trading).
//
// Wi-Fi stays completely OFF during normal gameplay. Sync runs in brief bursts
// on a Core 0 background task (ESP32-S3) or via libcurl (desktop emulator) with
// a tight 5-second timeout and exponential fast-fail backoff.

#define SOCIAL_MAX_MEMBERS    6
#define SOCIAL_MAX_POSTCARDS  8
#define SOCIAL_MAX_TRADES     6
#define SOCIAL_MAX_LOCKS      6
#define SOCIAL_QUEUE_MAX     12
#define SOCIAL_TOAST_MAX      6

#define SOCIAL_WAKE_COOLDOWN_SEC   3600UL  // 60 min on battery wake
#define SOCIAL_USB_INTERVAL_SEC    1800UL  // 30 min while USB plugged in
#define SOCIAL_MIN_BAT_PCT           15    // skip auto-sync below 15% unplugged
#define SOCIAL_PLAYDATE_RUNWAY_SEC  660UL  // 11-min clear runway before next wild spawn
#define SOCIAL_PLAYDATE_DUR_SEC     600UL  // 10-min on-screen playdate visit
#define SOCIAL_PLAYDATE_MAX_DAY       2    // max 1-2 visits per day total
#define SOCIAL_HTTP_TIMEOUT_MS     5000    // tight 5s timeout to save battery

// Outgoing queued event types (flushed in POST /sync with client eventId)
enum SocialEvType : uint8_t {
  SOC_EV_NONE = 0,
  SOC_EV_CARE,
  SOC_EV_POSTCARD,
  SOC_EV_CHEER,
  SOC_EV_RAID_DMG,
  SOC_EV_RAID_CLAIM,
  SOC_EV_TRADE_OFFER,
  SOC_EV_TRADE_ACCEPT,
  SOC_EV_TRADE_DECLINE,
  SOC_EV_TRADE_CANCEL,
  SOC_EV_TRADE_ACK
};

// Postcard curated kinds
enum SocialPostcardKind : uint8_t {
  SOC_PC_NONE = 0,
  SOC_PC_SHINY = 1,
  SOC_PC_FINAL_EVO = 2,
  SOC_PC_RAID_WIN = 3
};

// Trade status
enum SocialTradeStatus : uint8_t {
  SOC_TR_NONE = 0,
  SOC_TR_PENDING = 1,
  SOC_TR_ACCEPTED = 2,
  SOC_TR_DECLINED = 3,
  SOC_TR_CANCELED = 4,
  SOC_TR_EXPIRED = 5
};

// Home-screen Raid icon state (next to centered Level line)
enum SocialRaidIcon : uint8_t {
  RAID_ICON_HIDDEN = 0,
  RAID_ICON_CRIMSON = 1,  // live & attempt ready
  RAID_ICON_GRAY = 2,     // live & on 24h cooldown (or attempts spent)
  RAID_ICON_GOLD = 3      // defeated & reward unclaimed
};

// Sync status for UI display
enum SocialSyncState : uint8_t {
  SOC_SYNC_IDLE = 0,
  SOC_SYNC_BUSY,
  SOC_SYNC_OK,
  SOC_SYNC_ERR_NO_WIFI,
  SOC_SYNC_ERR_WIFI,
  SOC_SYNC_ERR_AUTH,
  SOC_SYNC_ERR_NET
};

struct SocialConfig {
  char serverUrl[96] = "";
  char groupCode[17] = "";
  char groupPass[33] = "";
  char deviceId[20] = "";
  char pendingPortalTrainer[12] = "";
  bool configured() const { return serverUrl[0] && groupCode[0] && groupPass[0]; }
};

struct SocialMember {
  char deviceId[20] = "";
  char name[13] = "";
  int16_t speciesId = -1;
  uint8_t level = 1;
  bool shiny = false;
  bool isEgg = false;
  char nick[12] = "";
  uint16_t dexCount = 0;
  uint16_t streak = 0;
  uint32_t lastSyncTs = 0;
  int16_t partyDex[PARTY_SLOTS] = { 0 };
  uint8_t partyShiny[PARTY_SLOTS] = { 0 };
  uint8_t partyCount = 0;
};

struct SocialPlaydate {
  bool queued = false;
  bool active = false;
  bool interacted = false;
  char fromDevice[20] = "";
  char trainerName[13] = "";
  int16_t dex = 0;
  bool shiny = false;
  char nick[12] = "";
  uint32_t activeUntilEpoch = 0;
  uint32_t bannerUntilMs = 0;
  // Daily persistence
  uint32_t visitDay = 0;
  uint8_t visitsToday = 0;
  uint32_t visitedHash[SOCIAL_MAX_MEMBERS] = { 0 };
  uint8_t visitedCount = 0;
  uint8_t rotateIdx = 0;
};

struct SocialPostcard {
  char id[16] = "";
  char fromDevice[20] = "";
  char fromName[13] = "";
  uint8_t kind = SOC_PC_NONE;
  int16_t dex = 0;
  bool shiny = false;
  char extra[65] = "";
  uint32_t createdAt = 0;
  bool cheered = false;
};

struct SocialTrade {
  char id[25] = "";
  char fromDevice[20] = "";
  char fromName[13] = "";
  char toDevice[20] = "";
  char toName[13] = "";
  PartyMon offerMon;
  char offerOt[OT_NAME_LEN] = "";
  PartyMon returnMon;
  char returnOt[OT_NAME_LEN] = "";
  bool hasReturn = false;
  uint8_t status = SOC_TR_NONE;
  uint32_t createdAt = 0;
  uint32_t expiresAt = 0;
};

struct SocialOutboxLock {
  char tradeId[25] = "";
  PartyMon mon;
  char ot[OT_NAME_LEN] = "";
};

struct SocialRaid {
  bool active = false;
  bool live = false;
  char weekendKey[16] = "";
  int16_t bossDex = 0;
  uint8_t bossBiome = 0;
  uint16_t maxHp = 0;
  uint16_t curHp = 0;
  uint32_t startTs = 0;
  uint32_t endTs = 0;
  bool defeated = false;
  char finisherName[13] = "";
  uint32_t myDamage = 0;
  uint8_t attemptsUsed = 0;
  uint32_t cooldownSec = 0;
  uint32_t syncedAtEpoch = 0;
  bool canFight = false;
  bool canClaim = false;
  bool claimed = false;
  uint8_t breakdownCount = 0;
  char breakdownName[SOCIAL_MAX_MEMBERS][13];
  uint32_t breakdownDmg[SOCIAL_MAX_MEMBERS] = { 0 };

  uint32_t cooldownLeft(uint32_t nowEpoch) const {
    if (attemptsUsed != 1 || cooldownSec == 0) return 0;
    if (nowEpoch <= syncedAtEpoch) return cooldownSec;
    uint32_t dt = nowEpoch - syncedAtEpoch;
    return dt >= cooldownSec ? 0 : (cooldownSec - dt);
  }
  bool fightReady(uint32_t nowEpoch) const {
    if (!live || defeated) return false;
    if (attemptsUsed == 0) return true;
    if (attemptsUsed == 1) return cooldownLeft(nowEpoch) == 0;
    return false;
  }
  uint8_t iconState(uint32_t nowEpoch) const {
    if (canClaim && defeated && !claimed && myDamage > 0) return RAID_ICON_GOLD;
    if (!live || defeated) return RAID_ICON_HIDDEN;
    if (fightReady(nowEpoch)) return RAID_ICON_CRIMSON;
    return RAID_ICON_GRAY;
  }
};

struct SocialOutEvent {
  char eventId[17] = "";
  uint8_t type = SOC_EV_NONE;
  char toDevice[20] = "";
  char refId[25] = "";
  int32_t argA = 0;
  int32_t argB = 0;
  char extra[32] = "";
  PartyMon mon;
  char monOt[OT_NAME_LEN] = "";
};

struct SocialToast {
  char text[52] = "";
  uint8_t kind = 0;      // 0=info, 1=raid, 2=gift/cheer, 3=postcard
  uint8_t ballType = 255;
};

struct SocialLinkAnim {
  bool active = false;
  int16_t sentDex = 0;
  int16_t recvDex = 0;
  bool sentShiny = false;
  bool recvShiny = false;
  char peerName[13] = "";
  uint32_t startMs = 0;
  uint32_t untilMs = 0;
};

struct RaidCand {
  int16_t id;
  int16_t dex;
  uint16_t level;
  bool shiny;
  bool isActive;
  char name[12];
};

struct SocialState {
  SocialSyncState syncState = SOC_SYNC_IDLE;
  uint32_t lastOkEpoch = 0;
  uint32_t nextRetryEpoch = 0;
  uint8_t failStreak = 0;
  uint32_t lastServerTs = 0;

  SocialMember members[SOCIAL_MAX_MEMBERS];
  uint8_t memberCount = 0;

  SocialPlaydate playdate;

  SocialPostcard postcards[SOCIAL_MAX_POSTCARDS];
  uint8_t postcardCount = 0;
  uint32_t lastSeenPostcardTs = 0;

  SocialTrade trades[SOCIAL_MAX_TRADES];
  uint8_t tradeCount = 0;

  SocialOutboxLock locks[SOCIAL_MAX_LOCKS];
  uint8_t lockCount = 0;

  SocialRaid raid;
  char alertedWeekendKey[16] = "";
  // Mid-fight reboot guard (persisted in NVS on Turn 1; cleared on clean exit).
  bool raidCommitted = false;
  char raidCommitWk[16] = "";
  uint32_t raidCommitDmg = 0;

  SocialOutEvent queue[SOCIAL_QUEUE_MAX];
  uint8_t queueCount = 0;

  // Care-package 1/day/brother local tracker
  uint32_t careSentDay = 0;
  uint32_t careSentHash[SOCIAL_MAX_MEMBERS] = { 0 };
  uint8_t careSentCount = 0;

  // Home-screen toast queue
  SocialToast toasts[SOCIAL_TOAST_MAX];
  uint8_t toastCount = 0;
  SocialToast activeToast;
  uint32_t toastUntilMs = 0;

  // Link Cable animation on trade completion
  SocialLinkAnim linkAnim;
};

extern SocialConfig gSocialCfg;
extern SocialState  gSocial;

// --- Pure testable helpers ---

// Returns true when an automatic background burst-sync should fire now.
bool socialCanAutoSync(bool configured, bool onUsb, int batPct,
                       uint32_t nowEpoch, uint32_t lastOkEpoch,
                       uint32_t nextRetryEpoch, bool wokeJustNow);

// Exponential fast-fail backoff in seconds (60, 120, 240, 480, 900 cap).
uint32_t socialBackoffSec(uint8_t failStreak);

// Strict 11-minute clear-runway check before starting a queued playdate on wake.
// Never shifts nextSpawnEpoch.
bool socialCanStartPlaydate(bool hasQueued, bool wildActiveNow,
                            uint32_t nextSpawnEpoch, uint32_t nowEpoch,
                            bool suppressed, uint8_t visitsToday);

// Pick a drawable species from a brother's snapshot (falling back to banked
// party if brother is on an egg or active species lacks SD sprite pack).
bool socialPickPlaydateSpecies(const SocialMember &m, int16_t &dexOut,
                               bool &shinyOut, char nickOut[12]);

// FNV-1a 32-bit hash for compact deviceId day-tracking.
uint32_t socialHashStr(const char *s);

// --- Core state, NVS, queue & JSON API (social_core.cpp) ---
void socialLoad();
void socialSaveConfig(const char *url, const char *groupCode, const char *groupPass);
void socialClearConfig();
void socialEnsureDeviceId();

// Queueing outgoing events (persisted in NVS for offline resilience)
bool socialQueueCare(const char *toDevice, uint8_t kind, uint8_t ballType, uint32_t nowEpoch);
bool socialCareSentToday(const char *toDevice, uint32_t nowEpoch);
bool socialQueuePostcard(uint8_t kind, int16_t dex, bool shiny, const char *extra = "");
bool socialQueueCheer(const char *postcardId);
bool socialQueueRaidDamage(uint32_t damage, uint32_t nowEpoch = 0);
bool socialQueueRaidClaim(const char *weekendKey);
void socialCommitRaidStart(const char *weekendKey);
void socialUpdateRaidCommittedDmg(uint32_t dmg);
bool socialFinishRaidAttempt(uint32_t finalDmg, uint32_t nowEpoch = 0);
bool socialRecoverCommittedRaid(uint32_t nowEpoch = 0);
bool socialQueueTradeOffer(const char *toDevice, uint8_t boxIdx, const char *trainerName, char outTradeId[25] = nullptr);
bool socialQueueTradeAccept(const char *tradeId, uint8_t returnBoxIdx, const char *trainerName, Party &pty, Pet &p);
bool socialQueueTradeDecline(const char *tradeId);
bool socialQueueTradeCancel(const char *tradeId, Party &pty);

// Playdate runtime hooks (main loop)
bool socialTryStartPlaydateOnWake(uint32_t nowEpoch, const Pet &p);
void socialUpdatePlaydate(uint32_t nowEpoch, const Pet &p);
bool socialInteractPlaydate(Pet &p, bool &ballAdded);
bool socialSimulatePlaydate(int16_t dex, bool shiny, const char *trainer, const char *nick, uint32_t nowEpoch);
void socialSimulatePostcard(uint8_t kind, int16_t dex, bool shiny, const char *fromName, uint32_t nowEpoch);

// Toast & unread helpers
void socialPushToast(const char *text, uint8_t kind = 0, uint8_t ballType = 255);
bool socialPollToast(uint32_t nowMs, bool canShow);
uint8_t socialIncomingTradeCount();
uint8_t socialUnreadPostcardCount();
void socialMarkPostcardsRead();

// Build POST /sync JSON body & apply POST /sync JSON response (exposed for tests)
size_t socialBuildSyncJson(char *buf, size_t cap, const Pet &p, const Party &pty, uint32_t nowEpoch);
bool socialApplySyncJson(const char *json, Pet &p, Party &pty, uint32_t nowEpoch);

// --- Platform transport & async task API (social.cpp on ESP32, host_impl.cpp on host) ---
bool socialTriggerSync(const Pet &p, const Party &pty, uint32_t nowEpoch, bool manual);
bool socialSyncBusy();
// Called from main loop: if background sync finished, applies response on main thread.
bool socialConsumeSyncResult(Pet &p, Party &pty, uint32_t nowEpoch);
