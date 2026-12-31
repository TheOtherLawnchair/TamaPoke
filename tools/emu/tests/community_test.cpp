// Unit tests for the Private-Group Async Community System (firmware core):
//   1. Exact Golden Egg & Raid Blessing probability table + 1/8 shiny floor +
//      +1 guaranteed 31 IV + Runaway Curse neutralization.
//   2. Playdate 11-minute clear-runway hold without shifting nextSpawnEpoch,
//      daily 2-visit cap, and banked Party fallback.
//   3. Permanent OT tag persistence through Box -> Active (raiseFromBox) ->
//      Evolution -> snapshotForParty -> Party/Box, plus legacy NVS migration.
//   4. Outbox lock protection across release, swap, and boxCompact.
//   5. Burst-sync auto-scheduler (60m wake, 30m USB, <15% bat skip, backoff).
//   6. Sync JSON builder + parser roundtrip (raid alert once, care packages,
//      cheers, postcards, 2-way trade settlement with OT + Link anim, queue ack).
//   7. Locked Lv 73 Raid Boss combatant HP parity with server raid_pool.py.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "battle.h"
#include "social.h"
#include "dex.h"
#include "noart.h"
#include <cstdio>
#include <cstring>

uint32_t g_seed = 42;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }
uint32_t g_ms = 1000;
uint32_t millis() { return g_ms; }
void sfxPlay(uint8_t) {}

static int bad = 0;
static void ck(bool ok, const char *msg) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", msg);
  if (!ok) bad++;
}

int main() {
  // -------------------------------------------------------------------------
  // 1. Egg Probability Table (Normal, Raid Blessed, Farewell, Golden, Curse)
  // -------------------------------------------------------------------------
  {
    EggOdds n = calcEggOdds(false, false, false, true, 0);
    ck(n.legTenths == 30 && n.rareTenths == 270 && n.shinyDenom == 48 &&
       !n.guaranteed31 && !n.isGolden && !n.isRaidBlessed,
       "Normal egg: 3.0% Leg, 27.0% Rare, 70.0% Common, 1/48 shiny, standard IVs");

    EggOdds rb = calcEggOdds(false, true, false, true, 0);
    ck(rb.legTenths == 200 && rb.rareTenths == 700 && rb.shinyDenom == 36 &&
       rb.guaranteed31 && !rb.isGolden && rb.isRaidBlessed,
       "Raid Blessed alone: 20.0% Leg, 70.0% Rare, 10.0% Common, 1/36 shiny, +1 31 IV");

    EggOdds fw = calcEggOdds(true, false, false, true, 0);
    ck(fw.legTenths == 100 && fw.rareTenths == 450 && fw.shinyDenom == 24 &&
       !fw.guaranteed31 && !fw.isGolden && !fw.isRaidBlessed,
       "Farewell Blessed: 10.0% Leg, 45.0% Rare, 45.0% Common, 1/24 shiny, standard IVs");

    EggOdds gld = calcEggOdds(true, true, false, true, 0);
    ck(gld.legTenths == 350 && gld.rareTenths == 600 && gld.shinyDenom == 16 &&
       gld.guaranteed31 && gld.isGolden && gld.isRaidBlessed,
       "Golden Egg (Farewell+Raid): 35.0% Leg, 60.0% Rare, 5.0% Common, 1/16 shiny, +1 31 IV");

    // Under-25-dex fallback: Raid Blessed & Golden redirect locked Legendary odds into Rare;
    // Normal & Farewell-Only retain existing < 25 dex behavior.
    EggOdds rbLow = calcEggOdds(false, true, false, false, 0);
    ck(rbLow.legTenths == 0 && rbLow.rareTenths == 900 && rbLow.shinyDenom == 36 &&
       rbLow.guaranteed31 && !rbLow.isGolden && rbLow.isRaidBlessed,
       "Raid Blessed (<25 dex): 0% Leg, 90.0% Rare, 10.0% Common");

    EggOdds gldLow = calcEggOdds(true, true, false, false, 0);
    ck(gldLow.legTenths == 0 && gldLow.rareTenths == 950 && gldLow.shinyDenom == 16 &&
       gldLow.guaranteed31 && gldLow.isGolden && gldLow.isRaidBlessed,
       "Golden Egg (<25 dex): 0% Leg, 95.0% Rare, 5.0% Common");

    EggOdds nLow = calcEggOdds(false, false, false, false, 0);
    EggOdds fwLow = calcEggOdds(true, false, false, false, 0);
    ck(nLow.legTenths == 0 && nLow.rareTenths == 270 &&
       fwLow.legTenths == 0 && fwLow.rareTenths == 450,
       "Normal (<25 dex: 27% Rare) & Farewell-Only (<25 dex: 45% Rare) keep existing behavior");

    EggOdds gldCap = calcEggOdds(true, true, false, true, 14);
    ck(gldCap.shinyDenom == 8,
       "Golden Egg + max careBonus respects 1/8 hard shiny floor");

    EggOdds cursed = calcEggOdds(false, false, true, true, 0);
    ck(cursed.legTenths == 0 && cursed.rareTenths == 0 && !cursed.guaranteed31,
       "Runaway Curse without Raid Blessing: common only");

    EggOdds neut = calcEggOdds(false, true, true, true, 0);
    ck(neut.legTenths == 30 && neut.rareTenths == 270 && neut.shinyDenom == 48 &&
       !neut.guaranteed31 && !neut.isGolden && !neut.isRaidBlessed,
       "Runaway Curse + Raid Blessing neutralizes to Normal (no guaranteed 31 IV, not golden)");

    // Promoted Kanto Starters (3) + Common Babies (7) sit in Rare egg pool,
    // absent from Common egg pool, yielding exact Gen 1-3 counts (21 Leg / 61 Rare / 114 Com).
    static const int16_t promoted[10] = { 1, 4, 7, 172, 173, 174, 175, 236, 298, 360 };
    bool allPromRare = true;
    for (int16_t d : promoted) {
      if (eggRarityFor(d) != R_RARO) allPromRare = false;
    }
    ck(allPromRare, "All 10 promoted Kanto Starters & Babies classify as R_RARO in eggRarityFor()");

    int g13Leg = 0, g13Rare = 0, g13Com = 0;
    for (int16_t d = 1; d <= 386; d++) {
      if (!speciesHasArt(d)) continue;
      uint8_t r = eggRarityFor(d);
      if (r == R_LEGENDARIO) g13Leg++;
      else if (r == R_RARO) g13Rare++;
      else if (r == R_COMUN) g13Com++;
    }
    ck(g13Leg == 21 && g13Rare == 61 && g13Com == 114,
       "Gen 1-3 egg pool counts exact: 21 Legendary, 61 Rare, 114 Common");

    // Verify 600 Common-tier rolls across Kanto/Johto/Hoenn never return any promoted species
    nvs().clear();
    Pet ep; ep.begin();
    bool leakCom = false;
    for (int i = 0; i < 600; i++) {
      int16_t d = ep.rollInRegion((uint8_t)(i % 3), R_COMUN);
      for (int16_t pr : promoted) if (d == pr) leakCom = true;
    }
    ck(!leakCom, "Common egg pool never rolls any of the 10 promoted Starters/Babies");
  }

  // Verify hatch() actually guarantees +1 perfect 31 IV on Raid-Blessed eggs
  {
    nvs().clear();
    Pet p;
    p.begin();
    p.chooseStarter(4);
    p.eggTap(); p.eggTap(); p.eggTap();  // hatch starter
    p.grantRaidVictory();
    ck(p.raidBlessed && p.raidWins == 1 && p.balls[BALL_ULTRA] == 3,
       "grantRaidVictory sets raidBlessed, increments raidWins, awards +3 Ultra Balls");
    p.lastEnd = CER_FAREWELL;
    p.newEgg();
    ck(p.hasGoldenEgg() && p.eggGolden && p.eggRaidBlessed && !p.raidBlessed,
       "newEgg consumes raidBlessed into Golden Egg");
    p.eggTap(); p.eggTap(); p.eggTap();
    bool has31 = (p.ivAtk == 31 || p.ivDef == 31 || p.ivSpe == 31 || p.ivHp == 31);
    ck(has31 && !p.eggRaidBlessed && !p.eggGolden,
       "Golden Egg hatch guarantees at least one 31 IV and clears egg flags");

    // Runaway Curse neutralization consumes raidBlessed without golden shimmer
    p.raidBlessed = true;
    p.lastEnd = CER_RUNAWAY;
    p.newEgg();
    ck(!p.raidBlessed && !p.hasGoldenEgg() && !p.eggRaidBlessed && !p.eggGolden,
       "Runaway + raidBlessed consumes blessing to neutralize curse (no golden egg)");
  }

  // -------------------------------------------------------------------------
  // 2. Playdate 11-Minute Clear-Runway Hold & Party Fallback
  // -------------------------------------------------------------------------
  {
    uint32_t now = 1770000000UL;
    uint32_t nextWildNear = now + 600;   // 10 min away (< 11 min runway!)
    uint32_t nextWildFar  = now + 660;   // exactly 11 min away
    ck(!socialCanStartPlaydate(true, false, nextWildNear, now, false, 0),
       "Playdate held queued when nextSpawnEpoch is < 11 min away (600s)");
    ck(!socialCanStartPlaydate(true, true, nextWildFar, now, false, 0),
       "Playdate held queued while wild spawn is active");
    ck(!socialCanStartPlaydate(true, false, nextWildFar, now, false, 2),
       "Playdate blocked once daily 2-visit cap is reached");
    ck(socialCanStartPlaydate(true, false, nextWildFar, now, false, 0),
       "Playdate starts cleanly when >= 11 min clear runway (660s)");

    // Verify socialTryStartPlaydateOnWake NEVER shifts nextSpawnEpoch
    nvs().clear();
    Pet p; p.begin(); p.dbgHatchAs(25, false);
    p.nextSpawnEpoch = now + 400;
    p.spawnEndEpoch = p.nextSpawnEpoch + WILD_WINDOW_SEC;
    socialLoad();
    gSocial.playdate.queued = true;
    snprintf(gSocial.playdate.fromDevice, sizeof(gSocial.playdate.fromDevice), "bro1");
    snprintf(gSocial.playdate.trainerName, sizeof(gSocial.playdate.trainerName), "MIKE");
    gSocial.playdate.dex = 6;
    snprintf(gSocial.playdate.nick, sizeof(gSocial.playdate.nick), "CHARIZARD");
    ck(!socialTryStartPlaydateOnWake(now, p) && gSocial.playdate.queued && !gSocial.playdate.active &&
       p.nextSpawnEpoch == now + 400,
       "Wake playdate stays queued on <11m runway and never modifies nextSpawnEpoch");

    p.nextSpawnEpoch = now + 900;
    p.spawnEndEpoch = p.nextSpawnEpoch + WILD_WINDOW_SEC;
    ck(socialTryStartPlaydateOnWake(now, p) && gSocial.playdate.active && !gSocial.playdate.queued &&
       p.nextSpawnEpoch == now + 900,
       "Wake playdate launches cleanly on >=11m runway without touching nextSpawnEpoch");

    // Party fallback when brother is on an egg or missing local SD pack
    SocialMember m;
    m.isEgg = true; m.speciesId = -1;
    m.partyDex[0] = 131; m.partyShiny[0] = 1; m.partyCount = 1;
    int16_t pdex = 0; bool pshy = false; char pnick[12] = "";
    ck(socialPickPlaydateSpecies(m, pdex, pshy, pnick) && pdex == 131 && pshy,
       "Playdate falls back to brother's banked Party snapshot when brother is on an egg");
  }

  // -------------------------------------------------------------------------
  // 3. Permanent OT Tag Persistence (Box -> Active -> Evo -> Party) + Legacy NVS
  // -------------------------------------------------------------------------
  {
    nvs().clear();
    // Simulate legacy v4.0 NVS save (30-byte PartyMon blob ONLY, no box_ot/party_ot/pet_ot)
    static_assert(sizeof(PartyMon) == 30, "PartyMon must remain 30 bytes for NVS migration");
    {
      Preferences pr;
      pr.begin("tamapoke", false);
      PartyMon legacy[PARTY_SLOTS];
      legacy[0].dex = 6; legacy[0].level = 55; legacy[0].ivAtk = 25;
      pr.putBytes("party", legacy, sizeof(legacy));
      pr.end();
    }
    party.begin();
    ck(party.slots[0].dex == 6 && party.slots[0].level == 55 && party.slotOtAt(0)[0] == 0,
       "Legacy 30-byte PartyMon NVS blob loads cleanly with empty OT and unlocked slots");

    // Traded wildUntrained Charmander (#4) with OT = "MIKE"
    Pet p; p.begin(); p.dbgHatchAs(25, false);
    PartyMon traded = p.makeWildCaughtMon(4, false);
    ck(party.boxAdd(traded, "MIKE"), "Added traded wildUntrained Charmander with OT MIKE");
    ck(strcmp(party.boxOtAt(0), "MIKE") == 0, "Box stores OT MIKE");

    // Move to waiting egg, then raise from Box
    p.newEgg();
    ck(p.raiseFromBox(party.box[0], party.boxOtAt(0)), "raiseFromBox accepts traded wildUntrained mon");
    ck(strcmp(p.ot, "MIKE") == 0, "Active pet inherits permanent OT MIKE");

    // Evolve Charmander -> Charmeleon -> Charizard: OT must stay MIKE!
    p.ageMinutes = 40UL * MINUTES_PER_LEVEL;
    p.fullness = p.joy = p.energy = p.hygiene = 95;
    p.evolve();
    ck(p.speciesId == 5 && strcmp(p.ot, "MIKE") == 0, "First evolution preserves OT MIKE");
    p.evolve();
    ck(p.speciesId == 6 && strcmp(p.ot, "MIKE") == 0 && p.pendingPostcardKind == SOC_PC_FINAL_EVO,
       "Final-form evolution preserves OT MIKE and queues final_evo postcard");

    // Farewell -> snapshotForParty -> Party preserves OT MIKE!
    p.ageMinutes = FAREWELL_AGE_MIN + 60;
    p.startFarewell();
    g_ms += CEREMONY_MS + 100;
    p.update(g_ms);
    ck(p.endedKind == CER_FAREWELL && strcmp(p.endedOt, "MIKE") == 0,
       "Farewell snapshot preserves OT MIKE before newEgg clears active pet");
    ck(p.ot[0] == 0, "New egg clears active pet OT");
    party.add(p.endedMon, p.endedOt);
    ck(strcmp(party.slotOtAt(1), "MIKE") == 0, "Banked Party member permanently retains OT MIKE");
  }

  // -------------------------------------------------------------------------
  // 4. Outbox Lock Protection Across Release, Swap & boxCompact
  // -------------------------------------------------------------------------
  {
    nvs().clear();
    party.begin();
    PartyMon a; a.dex = 1; a.level = 10;
    PartyMon b; b.dex = 4; b.level = 20;
    PartyMon c; c.dex = 7; c.level = 30;
    party.boxAdd(a, "A");
    party.boxAdd(b, "B");
    party.boxAdd(c, "C");
    party.boxSetLocked(2, true);  // lock Squirtle at slot 2
    party.boxReleaseAt(2);
    ck(!party.box[2].empty() && party.boxIsLocked(2), "Locked Box slot refuses release");
    party.swapPartyBox(0, 2);
    ck(party.slots[0].empty() && party.box[2].dex == 7, "Locked Box slot refuses party swap");
    party.boxReleaseAt(0);  // release unlocked slot 0 -> compact shifts slot 2 to slot 1!
    party.boxCompact();
    ck(party.box[1].dex == 7 && party.boxIsLocked(1) && strcmp(party.boxOtAt(1), "C") == 0 &&
       !party.boxIsLocked(2),
       "boxCompact shifts OT and Outbox trade lock bit cleanly in lockstep");
  }

  // -------------------------------------------------------------------------
  // 5. Burst-Sync Auto Scheduler & Exponential Backoff
  // -------------------------------------------------------------------------
  {
    uint32_t now = 1770010000UL;
    ck(!socialCanAutoSync(false, true, 100, now, 0, 0, true), "Unconfigured group stays dormant");
    ck(!socialCanAutoSync(true, false, 14, now, 0, 0, true), "Skips auto-sync below 15% unplugged");
    ck(socialCanAutoSync(true, true, 10, now, 0, 0, false), "Allows USB auto-sync even below 15%");
    ck(!socialCanAutoSync(true, false, 80, now, now - 1800, 0, true), "Enforces 60-min battery wake cooldown");
    ck(socialCanAutoSync(true, false, 80, now, now - 3600, 0, true), "Allows battery sync after 60-min cooldown on wake");
    ck(!socialCanAutoSync(true, true, 80, now, now - 1200, 0, false), "Enforces 30-min USB interval");
    ck(socialCanAutoSync(true, true, 80, now, now - 1800, 0, false), "Allows USB sync every 30 min");
    ck(socialBackoffSec(1) == 60 && socialBackoffSec(2) == 120 && socialBackoffSec(5) == 900,
       "Exponential fast-fail backoff scales 60s -> 120s -> ... -> 900s cap");
  }

  // -------------------------------------------------------------------------
  // 6. Sync JSON Roundtrip (Raid Alert, Care, Cheers, Postcards, 2-Way Trade)
  // -------------------------------------------------------------------------
  {
    nvs().clear();
    Pet p; p.begin(); p.dbgHatchAs(25, false); p.renameTrainer("SEAN");
    p.joy = 50; p.fullness = 50; p.setBalls(5, 0, 0, 0);
    party.begin();
    socialLoad();
    socialSaveConfig("http://127.0.0.1:8080", "BROS", "secret");
    // Offer slot 0 in Box
    PartyMon outMon = p.makeWildCaughtMon(133, false);
    party.boxAdd(outMon);
    char tid[25] = "";
    ck(socialQueueTradeOffer("bro-mike", 0, "SEAN", tid) && party.boxIsLocked(0),
       "socialQueueTradeOffer locks Box slot and queues trade_offer");

    char req[4096];
    size_t rlen = socialBuildSyncJson(req, sizeof(req), p, party, 1770020000UL);
    ck(rlen > 80 && strstr(req, "\"groupCode\":\"BROS\"") && strstr(req, "\"type\":\"trade_offer\""),
       "socialBuildSyncJson serializes group auth, snapshot, and queued trade_offer");

    // Simulate server response: accepts our event, delivers a Great Ball gift,
    // an incoming cheer, a live Weekend Raid, and an accepted trade returning Lapras!
    char resp[4096];
    snprintf(resp, sizeof(resp),
      "{\"serverTs\":1770020010,\"acceptedEvents\":[\"%s\"],"
      "\"members\":[{\"deviceId\":\"bro-mike\",\"trainerName\":\"MIKE\",\"speciesId\":131,"
      "\"shiny\":true,\"nick\":\"NESSIE\",\"level\":60,\"isEgg\":false,\"dexCount\":80,\"streak\":5,\"lastSyncTs\":1770020000,\"party\":[]}],"
      "\"carePackages\":[{\"id\":\"c1\",\"fromDevice\":\"bro-mike\",\"fromName\":\"MIKE\",\"kind\":\"ball\",\"ballType\":1,\"createdAt\":1770020005}],"
      "\"cheers\":[{\"postcardId\":\"pc1\",\"fromDevice\":\"bro-mike\",\"fromName\":\"MIKE\",\"createdAt\":1770020006}],"
      "\"postcards\":[{\"id\":\"pc2\",\"fromDevice\":\"bro-mike\",\"fromName\":\"MIKE\",\"kind\":\"shiny\",\"speciesId\":131,\"shiny\":true,\"extra\":\"\",\"createdAt\":1770020008,\"cheered\":false}],"
      "\"trades\":[{\"id\":\"%s\",\"fromDevice\":\"%s\",\"fromName\":\"SEAN\",\"toDevice\":\"bro-mike\",\"toName\":\"MIKE\","
      "\"offerMon\":{\"dex\":133,\"level\":1,\"medals\":32768,\"ivAtk\":20,\"ivDef\":20,\"ivSpe\":20,\"ivHp\":20,\"trAtk\":0,\"trDef\":0,\"trSpe\":0,\"shiny\":false,\"nick\":\"\",\"moves\":[33,0,0,0],\"ot\":\"SEAN\"},"
      "\"returnMon\":{\"dex\":131,\"level\":50,\"medals\":0,\"ivAtk\":28,\"ivDef\":28,\"ivSpe\":25,\"ivHp\":30,\"trAtk\":40,\"trDef\":40,\"trSpe\":30,\"shiny\":true,\"nick\":\"NESSIE\",\"moves\":[57,58,0,0],\"ot\":\"MIKE\"},"
      "\"status\":\"accepted\",\"createdAt\":1770020000,\"expiresAt\":1770624800}],"
      "\"raid\":{\"active\":true,\"live\":true,\"weekendKey\":\"2026-02-06\",\"bossDex\":150,\"bossBiome\":0,"
      "\"maxHp\":2768,\"curHp\":2400,\"startTs\":1770000000,\"endTs\":1770200000,\"defeated\":false,\"finisherName\":\"\","
      "\"myDamage\":0,\"attemptsUsed\":0,\"cooldownSec\":0,\"canFight\":true,\"canClaim\":false,\"claimed\":false,"
      "\"breakdown\":[{\"name\":\"MIKE\",\"damage\":368}]}}",
      gSocial.queue[0].eventId, tid, gSocialCfg.deviceId);

    ck(socialApplySyncJson(resp, p, party, 1770020010UL), "socialApplySyncJson parses full combined response");
    ck(p.balls[BALL_GREAT] == 1, "Care Package Great Ball applied cleanly");
    ck(p.joy == 55, "Incoming cheer granted +5 JOY");
    ck(party.box[0].dex == 131 && party.box[0].shiny == 1 && !party.boxIsLocked(0) &&
       strcmp(party.boxOtAt(0), "MIKE") == 0,
       "Accepted trade replaced locked Box slot with Lapras, unlocked it, and stamped OT MIKE");
    ck(gSocial.linkAnim.active && gSocial.linkAnim.recvDex == 131,
       "Accepted trade triggered Link Cable animation");
    ck(gSocial.raid.live && gSocial.raid.bossDex == 150 && gSocial.raid.curHp == 2400 &&
       gSocial.raid.iconState(1770020010UL) == RAID_ICON_CRIMSON,
       "Live Weekend Raid parsed with Crimson home icon state");
    ck(gSocial.queueCount == 1 && gSocial.queue[0].type == SOC_EV_TRADE_ACK,
       "Accepted trade_offer pruned from queue and trade_ack queued");
  }

  // -------------------------------------------------------------------------
  // 7. Rebalanced Lv 73 Raid Boss Stats, Bulk Smoothing, Curated Moves & Enrage
  // -------------------------------------------------------------------------
  {
    Combatant boss;
    // Mewtwo: bHp=106 -> effHp=(106+95+1)/2=101 -> stdLv73Hp = 101+99 = 200
    // 3P Max HP = round(19.0 * 200 * 3) = 11400
    combatantForRaidBoss(boss, 150, 0, 0);
    ck(boss.level == 73 && boss.maxHp == 200 && boss.isRaidBoss && boss.raidTurn == 0,
       "Lv 73 Raid Boss Mewtwo smoothed HP matches server formula (effHp+99=200) and sets isRaidBoss");
    ck(raidStandardLv73Hp(356) == 167 && raidStandardLv73Hp(386) == 172 &&
       raidStandardLv73Hp(6) == 186 && raidBossMaxHp(150, 3) == 11400,
       "Smoothed stdLv73Hp (Dusclops=167, Deoxys=172, Charizard=186) & 3P MaxHP match server");

    // Verify ATK_TR=0, DEF_TR=15, SPD_TR=0, IV=16, offense->100, bulk->95, 0.65x Speed
    uint16_t lvIv = 73 + (16 * 73) / 100;  // 84
    uint16_t expSpA = (DEX_TBL[150].bSpA + 100 + 1) / 2 + lvIv + RAID_BOSS_ATK_TR;
    uint16_t expDef = (DEX_TBL[150].bDef + 95 + 1) / 2 + lvIv + RAID_BOSS_DEF_TR;
    uint16_t expSpD = (DEX_TBL[150].bSpD + 95 + 1) / 2 + lvIv + RAID_BOSS_DEF_TR;
    uint16_t expSpe = (uint16_t)((float)(DEX_TBL[150].bSpe + lvIv + RAID_BOSS_SPD_TR) * RAID_BOSS_SPD_MULT + 0.5f);
    ck(boss.base[SI_SPA] == expSpA && boss.base[SI_DEF] == expDef &&
       boss.base[SI_SPD] == expSpD && boss.base[SI_SPE] == expSpe,
       "Raid Boss applies ATK_TR=0, DEF_TR=15, bulk/offense smoothing, and 0.65x Speed");

    // Verify curated moveset across representative bosses: 4 valid moves, no >90 BP nukes,
    // no recharge/charge/heal/self-buff moves, slot 3 is a foe-targeting debuff,
    // and Psychic bosses (Mewtwo/Deoxys) carry non-Dark/non-Ghost coverage.
    static const int16_t sampleBosses[] = { 356, 181, 365, 6, 248, 376, 373, 144, 382, 150, 384, 386 };
    bool kitOk = true, psychCovOk = true;
    for (int16_t bd : sampleBosses) {
      Combatant b;
      combatantForRaidBoss(b, bd, 10000, 10000);
      for (int m = 0; m < MOVE_SLOTS; m++) {
        uint8_t mv = b.moves[m];
        if (!mv || mv >= MOVE_COUNT) { kitOk = false; break; }
        const MoveEntry &me = MOVE_TBL[mv];
        if (me.effect == EF_RECHARGE || me.effect == EF_CHARGE ||
            me.effect == EF_FIXED || me.effect == EF_FIXED_LVL || me.effect == EF_HEAL) kitOk = false;
        if (m < 3 && (me.cat == MC_STATUS || me.power > 90 || me.power < 40)) kitOk = false;
        if (m == 3 && !(me.cat == MC_STATUS && me.effect == EF_STAGE && me.target == TG_FOE)) kitOk = false;
      }
      if (bd == 150 || bd == 386) {
        uint8_t covType = MOVE_TBL[b.moves[2]].type;
        if (covType == T_DARK || covType == T_GHOST) psychCovOk = false;
      }
    }
    ck(kitOk, "All 12 representative Raid Bosses get 3 attacks (<=90 BP, no nukes) + 1 debuff move");
    ck(psychCovOk, "Psychic Raid Bosses (Mewtwo, Deoxys) carry non-Dark/non-Ghost coverage");

    // Verify RAID_BOSS_DMG_MULT & Turn-10 Enrage scaling (1.5x, 2.25x) + immunity/resist bypass
    Combatant normalMewtwo = boss;
    normalMewtwo.isRaidBoss = false;
    Pet defender; defender.begin(); defender.dbgHatchAs(143, false);  // Snorlax (Normal: 1.0x vs Psychic)
    defender.ageMinutes = 72UL * MINUTES_PER_LEVEL;
    Combatant defC; combatantFromPet(defC, defender);
    uint16_t dNorm = battleDamage(normalMewtwo, defC, MV_PSYCHIC, false, 236);
    boss.raidTurn = 9;
    uint16_t dT9 = battleDamage(boss, defC, MV_PSYCHIC, false, 236);
    uint16_t expT9 = (uint16_t)((float)dNorm * RAID_BOSS_DMG_MULT + 0.5f);
    boss.raidTurn = 10;
    uint16_t dT10 = battleDamage(boss, defC, MV_PSYCHIC, false, 236);
    uint16_t expT10 = (uint16_t)((float)dNorm * RAID_BOSS_DMG_MULT * 1.5f + 0.5f);
    boss.raidTurn = 11;
    uint16_t dT11 = battleDamage(boss, defC, MV_PSYCHIC, false, 236);
    uint16_t expT11 = (uint16_t)((float)dNorm * RAID_BOSS_DMG_MULT * 2.25f + 0.5f);
    ck(dT9 == expT9 && dT10 == expT10 && dT11 == expT11 && dT10 > dT9 && dT11 > dT10,
       "Turn-10 Enrage scales outgoing damage by 1.5x (T10) and 2.25x (T11)");

    // Immunity bypass (Dark vs Psychic: 0x -> 1.0x when Enraged), resistance bypass (Psychic vs Psychic: 0.5x -> 1.0x),
    // and super-effective preservation (Fighting vs Psychic: 2.0x preserved).
    boss.hp = boss.maxHp;  // ensure boss is not fainted before calling battleAct()
    Pet darkDef; darkDef.begin(); darkDef.dbgHatchAs(229, false); darkDef.ageMinutes = 72UL * MINUTES_PER_LEVEL;
    Combatant darkC; combatantFromPet(darkC, darkDef);
    boss.raidTurn = 9;
    uint16_t darkT9 = battleDamage(boss, darkC, MV_PSYCHIC, false, 236);
    boss.raidTurn = 10;
    uint16_t darkT10 = battleDamage(boss, darkC, MV_PSYCHIC, false, 236);
    TurnLog elg;
    battleAct(boss, darkC, MV_PSYCHIC, elg);
    ck(darkT9 == 0 && darkT10 > 0 && !elg.immune && elg.effPct == 100 && elg.damage > 0,
       "Turn-10 Enrage bypasses Dark immunity to Psychic (0x -> 1.0x neutral)");

    Pet psychDef; psychDef.begin(); psychDef.dbgHatchAs(65, false); psychDef.ageMinutes = 72UL * MINUTES_PER_LEVEL;
    Combatant psychC; combatantFromPet(psychC, psychDef);
    boss.raidTurn = 9;
    uint16_t resT9 = battleDamage(boss, psychC, MV_PSYCHIC, false, 236);
    boss.raidTurn = 10;
    uint16_t resT10 = battleDamage(boss, psychC, MV_PSYCHIC, false, 236);
    ck(resT10 >= resT9 * 2, "Turn-10 Enrage bypasses 0.5x resistance to 1.0x neutral (plus 1.5x ramp)");

    Pet fightDef; fightDef.begin(); fightDef.dbgHatchAs(68, false); fightDef.ageMinutes = 72UL * MINUTES_PER_LEVEL;
    Combatant fightC; combatantFromPet(fightC, fightDef);
    boss.raidTurn = 10;
    TurnLog selg;
    battleAct(boss, fightC, MV_PSYCHIC, selg);
    ck(selg.effPct == 200 && selg.damage > 0, "Turn-10 Enrage preserves 2.0x super-effective multiplier");

    // Raid Boss Burn chip scales off single-player Lv 73 HP (~25), not 11,400 shared HP (~712)
    combatantForRaidBoss(boss, 150, 11400, 11400);
    boss.ailment = AIL_BURN;
    TurnLog blg;
    battleEndTurn(boss, blg);
    ck(blg.damage == raidStandardLv73Hp(150) / 8 && blg.damage < 50,
       "Raid Boss Burn chip scales off single-player Lv 73 HP (prevents 600+/turn exploit)");

    combatantForRaidBoss(boss, 150, 8000, 11400);
    ck(boss.maxHp == 11400 && boss.hp == 8000,
       "Raid Boss honors shared group maxHp and remaining curHp");
  }

  // -------------------------------------------------------------------------
  // 8. Raid Retreat Attempt Consumption (0-Damage) & NVS Mid-Fight Reboot Guard
  // -------------------------------------------------------------------------
  {
    nvs().clear();
    socialLoad();
    gSocial.raid = SocialRaid();
    gSocial.raid.active = true;
    gSocial.raid.live = true;
    strcpy(gSocial.raid.weekendKey, "2026-02-06");
    gSocial.raid.bossDex = 150;
    gSocial.raid.maxHp = 2768;
    gSocial.raid.curHp = 2768;
    gSocial.raid.canFight = true;

    // 0-damage retreat must still consume Attempt 1, start 24h cooldown, and queue raid_dmg=0
    uint32_t tNow = 1770030000UL;
    ck(socialFinishRaidAttempt(0, tNow), "0-damage retreat queues SOC_EV_RAID_DMG");
    ck(gSocial.raid.attemptsUsed == 1 && !gSocial.raid.canFight &&
       gSocial.raid.cooldownLeft(tNow) == 86400UL && !gSocial.raid.fightReady(tNow) &&
       gSocial.queueCount == 1 && gSocial.queue[0].type == SOC_EV_RAID_DMG &&
       gSocial.queue[0].argA == 0 && !gSocial.raid.canClaim,
       "0-damage retreat consumes Attempt 1, starts 24h cooldown, and does not grant canClaim");

    // Mid-fight NVS reboot guard: commit on Turn 1, deal 250 dmg, simulate power-loss reload
    socialCommitRaidStart("2026-02-06");
    socialUpdateRaidCommittedDmg(250);
    // Wipe in-memory state and reload from NVS
    gSocial = SocialState();
    socialLoad();
    ck(gSocial.raidCommitted && gSocial.raidCommitDmg == 250 &&
       strcmp(gSocial.raidCommitWk, "2026-02-06") == 0,
       "NVS preserves committed raid attempt and accumulated damage across reboot");
    uint8_t qBefore = gSocial.queueCount;
    ck(socialRecoverCommittedRaid(tNow + 60) && !gSocial.raidCommitted &&
       gSocial.queueCount == qBefore + 1 &&
       gSocial.queue[gSocial.queueCount - 1].type == SOC_EV_RAID_DMG &&
       gSocial.queue[gSocial.queueCount - 1].argA == 250,
       "Boot recovery finalizes interrupted raid attempt with saved damage and clears NVS flag");
    // Reload again to confirm NVS flag was cleared
    gSocial = SocialState();
    socialLoad();
    ck(!gSocial.raidCommitted && !socialRecoverCommittedRaid(tNow + 120),
       "Committed NVS guard stays cleared after recovery (no duplicate attempts)");
  }

  // -------------------------------------------------------------------------
  // 9. 6/6 Full Party + Wild Catch (#280 Ralts) -> Atomic SD Box + NVS Migration
  // -------------------------------------------------------------------------
  {
    const char *sdPath = "/tmp/tamapoke_box_mig_test.bin";
    remove(sdPath);
    partySetBoxSdPath(nullptr);
    nvs().clear();

    // Seed a legacy NVS-backed save with 6/6 Party + 1 legacy Box mon (Eevee, OT: MIKE)
    Pet p; p.begin(); p.dbgHatchAs(6, false);
    party.begin();
    static const int16_t fullSix[6] = { 6, 127, 73, 350, 9, 60 };
    for (int i = 0; i < 6; i++) {
      PartyMon pm; pm.dex = fullSix[i]; pm.level = 50; pm.shiny = (i == 2);
      party.add(pm);
    }
    PartyMon legacyBoxMon = p.makeWildCaughtMon(133, false);
    party.boxAdd(legacyBoxMon, "MIKE");
    ck(party.isFull() && party.count() == 6 && !party.boxUsingSd() &&
       nvs().count("box") == 1,
       "Legacy save has 6/6 Party and 1 Box mon stored in NVS");

    // Mount SD Box storage -> one-time migration copies Box to /box.bin & reclaims NVS
    partySetBoxSdPath(sdPath);
    {
      Party pMig;
      pMig.begin();
      ck(pMig.boxUsingSd() && pMig.boxCount() == 1 &&
         pMig.box[0].dex == 133 && strcmp(pMig.boxOtAt(0), "MIKE") == 0 &&
         pMig.box[0].isWildUntrained(),
         "One-time NVS -> SD migration preserves legacy Box mon, wildUntrained flag, and OT");
      ck(nvs().count("box") == 0 && nvs().count("box_ot") == 0 &&
         nvs().count("box_lck") == 0,
         "Migration removes legacy box/box_ot/box_lck blobs from NVS to reclaim 165 entries");

      // Catch wild #280 RALTS while Party is 6/6 -> registers in Dex & saves atomically to SD
      PartyMon ralts = p.makeWildCaughtMon(280, false);
      ck(p.isRegistered(280) && pMig.boxAdd(ralts),
         "Wild #280 RALTS registers in Pokedex and adds to SD-backed Box with 6/6 Party");
    }

    // Simulate full ESP32 reboot (brand new Party object reloaded from NVS + SD /box.bin)
    {
      Party pBoot;
      pBoot.begin();
      ck(pBoot.count() == 6 && pBoot.boxUsingSd() && pBoot.boxCount() == 2 &&
         pBoot.box[0].dex == 133 && strcmp(pBoot.boxOtAt(0), "MIKE") == 0 &&
         pBoot.box[1].dex == 280 && pBoot.box[1].level == 1 &&
         pBoot.box[1].isWildUntrained() && !pBoot.boxIsLocked(1),
         "Reboot preserves 6/6 Party, migrated Eevee (OT: MIKE), and wild #280 RALTS in SD Box");

      // Wipe cleans up both SD file and RAM
      pBoot.boxWipeStorage();
    }
    {
      Party pWiped;
      pWiped.begin();
      ck(pWiped.boxCount() == 0, "boxWipeStorage cleanly clears SD /box.bin");
    }
    partySetBoxSdPath(nullptr);
    remove(sdPath);
  }

  // -------------------------------------------------------------------------
  // 10. IV Percentage Calculation & Light-Theme High-Contrast Color Tiers
  // -------------------------------------------------------------------------
  {
    ck(ivTotalPct(31, 31, 31, 31) == 100, "ivTotalPct(31,31,31,31) == 100%");
    ck(ivTotalPct(8, 8, 8, 8) == 26, "ivTotalPct(8,8,8,8) == 26%");
    ck(ivTotalPct(31, 24, 18, 29) == 82, "ivTotalPct(31,24,18,29) == 82%");
    ck(ivTotalPct(24, 24, 24, 24) == 77, "ivTotalPct(24,24,24,24) == 77%");
    ck(ivTotalPct(0, 0, 0, 0) == 0, "ivTotalPct(0,0,0,0) == 0%");

    // Individual IV color boundaries: 8..23 Black, 24..30 Deep Forest Green, 31 Rich Dark Gold
    ck(ivColor565(8) == IV_COL_STD && ivColor565(23) == IV_COL_STD,
       "ivColor565(8) and ivColor565(23) -> Black (IV_COL_STD)");
    ck(ivColor565(24) == IV_COL_HIGH && ivColor565(30) == IV_COL_HIGH,
       "ivColor565(24) and ivColor565(30) -> Deep Forest Green (IV_COL_HIGH)");
    ck(ivColor565(31) == IV_COL_PERFECT,
       "ivColor565(31) -> Rich Dark Gold (IV_COL_PERFECT)");

    // Total % color boundaries: <75 Black, 75..89 Deep Forest Green, >=90 Rich Dark Gold
    ck(ivPctColor565(74) == IV_COL_STD, "ivPctColor565(74) -> Black");
    ck(ivPctColor565(75) == IV_COL_HIGH && ivPctColor565(89) == IV_COL_HIGH,
       "ivPctColor565(75) and ivPctColor565(89) -> Deep Forest Green");
    ck(ivPctColor565(90) == IV_COL_PERFECT && ivPctColor565(100) == IV_COL_PERFECT,
       "ivPctColor565(90) and ivPctColor565(100) -> Rich Dark Gold");
  }

  printf("%s\n", bad ? "FAILURES" : "community_test passed");
  return bad ? 1 : 0;
}
