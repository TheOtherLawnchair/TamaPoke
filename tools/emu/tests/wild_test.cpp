// Unit tests for Interactive Biome Encounters, Explore Field Trips, Catching,
// Box-to-Active Raising, and Rebalanced Poke Ball Economy.
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "dex.h"
#include "moves.h"
#include "noart.h"
#include <cstdio>
#include <cmath>
#include <cstring>

uint32_t g_seed = 1337;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;
bool wasPressed = false;
static uint32_t g_ms = 1000;
uint32_t millis() { return g_ms; }
void sfxPlay(uint8_t) {}
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

static int bad = 0;
static void ck(bool ok, const char *w) {
  printf("%s  %s\n", ok ? "PASS" : "FAIL", w);
  if (!ok) bad++;
}

static bool nearF(float a, float b, float eps = 0.002f) {
  return fabsf(a - b) <= eps;
}

int main() {
  Pet pet;
  pet.begin();
  pet.chooseStarter(4);          // Charmander (Fire, Volcano home)
  pet.dbgHatchAs(4, false);

  // =========================================================================
  // 1. Wild Encounter Pool: base forms only, no evos/legendaries/spriteless,
  //    respects wildRegions & gRegionArt, 75/25 common/rare with clean fallback
  // =========================================================================
  {
    gRegionArt = 0xFFFF;
    pet.wildRegions = WILD_REGION_ALL_MASK;

    bool noBad = true;
    for (uint8_t b = 0; b < BIOME_COUNT; b++) {
      for (int k = 0; k < 60; k++) {
        int16_t sp = pet.rollWildSpecies(b);
        if (sp < 1 || sp > DEX_COUNT) { noBad = false; break; }
        const DexEntry &e = DEX_TBL[sp];
        if (e.rarity != R_COMUN && e.rarity != R_RARO) noBad = false;
        if (!matchesWildBiome(sp, b)) noBad = false;
        if (!speciesHasArt(sp)) noBad = false;
      }
    }
    ck(noBad, "wild pool only rolls eligible base non-legendary species with art in matching biome");

    // Explicit negative checks: evolution (Charizard #6), legendary (Mewtwo #150),
    // and every single spriteless species in noart.h (Unova + Pyroar + Alola)
    ck(!pet.isWildEligible(6, DEX_TBL[6].biome), "evolutions (Charizard) excluded from wild pool");
    ck(!pet.isWildEligible(150, DEX_TBL[150].biome), "legendaries (Mewtwo) excluded from wild pool");
    bool noArtExcluded = true;
    for (int i = 0; i < NO_ART_COUNT; i++) {
      int16_t d = NO_ART[i];
      if (pet.isWildEligible(d, DEX_TBL[d].biome)) noArtExcluded = false;
    }
    ck(noArtExcluded, "all spriteless species in noart.h excluded from wild pool");

    // Region filter: enable ONLY Kanto (bit 0) -> every roll is either 0 (if biome
    // has no Kanto base forms, e.g. Snow) or strictly in 1..151
    pet.wildRegions = (1u << 0);
    bool kantoOnly = true;
    int kantoHits = 0;
    for (uint8_t b = 0; b < BIOME_COUNT; b++) {
      for (int k = 0; k < 40; k++) {
        int16_t sp = pet.rollWildSpecies(b);
        if (sp == 0) continue;
        if (sp < 1 || sp > 151) { kantoOnly = false; break; }
        kantoHits++;
      }
    }
    ck(kantoOnly && kantoHits > 0, "wildRegions bitmask restricts spawns to checked regions only");

    // Cannot uncheck last enabled region
    ck(!pet.toggleWildRegion(0), "cannot uncheck the last enabled installed region");

    // Missing SD pack (gRegionArt excludes Kanto, only Johto installed) -> Kanto locked
    gRegionArt = (1u << 1);
    pet.wildRegions = WILD_REGION_ALL_MASK;
    ck(!pet.toggleWildRegion(0), "region without SD sprite pack is locked and cannot be toggled");
    bool johtoOnly = true;
    for (int k = 0; k < 40; k++) {
      int16_t sp = pet.rollWildSpecies(BIOME_MEADOW);
      if (sp < 152 || sp > 251) { johtoOnly = false; break; }
    }
    ck(johtoOnly, "missing SD sprite packs are automatically excluded from rolling");
    gRegionArt = 0xFFFF;
    pet.wildRegions = WILD_REGION_ALL_MASK;
  }

  // =========================================================================
  // 2. Triangular RTC Spawn Timer, Silent 10-Min Expiry, 60s Wake Grace,
  //    No Timer Manipulation on Travel, Active Despawn on Travel
  // =========================================================================
  {
    uint32_t minW = 999999, maxW = 0;
    uint64_t sumW = 0;
    const int N = 1000;
    for (int i = 0; i < N; i++) {
      uint32_t w = Pet::rollSpawnWaitSec();
      if (w < minW) minW = w;
      if (w > maxW) maxW = w;
      sumW += w;
    }
    double meanMin = (double)sumW / (double)N / 60.0;
    ck(minW >= 30u * 60u && maxW <= 90u * 60u && meanMin > 55.0 && meanMin < 65.0,
       "triangular spawn wait stays within 30-90 min and peaks near 60 min");

    const uint32_t T0 = 1767268800UL;   // 2026-01-01 12:00 UTC
    pet.nextSpawnEpoch = 0;
    pet.spawnEndEpoch = 0;
    pet.wildDex = 0;
    pet.updateWildSpawn(T0);
    uint32_t schedStart = pet.nextSpawnEpoch;
    uint32_t schedEnd = pet.spawnEndEpoch;
    ck(schedStart >= T0 + 30u * 60u && schedStart <= T0 + 90u * 60u &&
       schedEnd == schedStart + 600u,
       "initial schedule sets 30-90 min wait and 10-min (600s) active window");

    // Changing biome BEFORE spawn does NOT alter nextSpawnEpoch
    pet.energy = 100;
    ck(pet.travelToBiome(BIOME_MEADOW, T0 + 60), "travel to Meadow succeeds (-10 ENE)");
    ck(pet.energy == 90, "travel costs 10 ENE");
    ck(pet.nextSpawnEpoch == schedStart && pet.spawnEndEpoch == schedEnd,
       "changing biomes never resets, pauses, or accelerates nextSpawnEpoch");

    // Entering the active window spawns a wild Pokemon
    ck(pet.updateWildSpawn(schedStart + 10), "entering active window rolls a wild spawn");
    ck(pet.wildActive(schedStart + 10) && pet.wildDex >= 1, "wild Pokemon is active inside 10-min window");

    // Wake grace period: < 60s remaining extends spawnEndEpoch to now + 60
    uint32_t nearEnd = schedEnd - 15;
    pet.onScreenWake(nearEnd);
    ck(pet.spawnEndEpoch == nearEnd + 60u && pet.wildActive(nearEnd + 30),
       "60-second wake grace extends active encounter with <60s remaining");

    // Traveling away while wild is actively on screen despawns it and reschedules 30-90 min
    uint32_t travelT = nearEnd + 10;
    ck(pet.returnHome(travelT), "return home is free");
    ck(pet.energy == 90, "return home costs 0 ENE");
    ck(!pet.wildActive(travelT) && pet.wildDex == 0 &&
       pet.nextSpawnEpoch >= travelT + 30u * 60u &&
       pet.nextSpawnEpoch <= travelT + 90u * 60u,
       "traveling away while wild active despawns it and rolls next 30-90 min wait");

    // Silent 10-min expiry while screen is off
    uint32_t s2 = pet.nextSpawnEpoch, e2 = pet.spawnEndEpoch;
    pet.updateWildSpawn(e2 + 5);
    ck(pet.wildDex == 0 && pet.nextSpawnEpoch >= e2 + 30u * 60u &&
       pet.nextSpawnEpoch <= e2 + 90u * 60u,
       "missed 10-min window despawns silently and schedules next wait from despawn time");
  }

  // =========================================================================
  // 3. Dual-Type 3-Tier Habitat Affinity Matrix
  // =========================================================================
  {
    // Charmander (Fire): Volcano=Native, Beach=Hostile, Snow=Hostile, Graveyard=Hostile, Meadow=Neutral
    ck(biomeAffinity(4, BIOME_VOLCANO) == AFF_NATIVE, "Charmander (Fire) Native in Volcano");
    ck(biomeAffinity(4, BIOME_BEACH) == AFF_HOSTILE, "Charmander (Fire) Hostile in Beach");
    ck(biomeAffinity(4, BIOME_SNOW) == AFF_HOSTILE, "Charmander (Fire) Hostile in Snow");
    ck(biomeAffinity(4, BIOME_GRAVEYARD) == AFF_HOSTILE, "Charmander (Fire) Spooked/Hostile in Graveyard");
    ck(biomeAffinity(4, BIOME_MEADOW) == AFF_NEUTRAL, "Charmander (Fire) Neutral in Meadow");

    // Dual-type Native overrides Hostile:
    // Charizard (Fire/Flying): Meadow -> Flying is Native -> Native!
    ck(biomeAffinity(6, BIOME_MEADOW) == AFF_NATIVE, "Charizard (Fire/Flying) Native in Meadow");
    // Swampert (#260 Water/Ground): Beach -> Water is Native, Ground is Hostile -> Native wins!
    ck(biomeAffinity(260, BIOME_BEACH) == AFF_NATIVE, "Swampert (Water/Ground) Native overrides Hostile in Beach");
    // Gastly (#92 Ghost/Poison): Graveyard -> Ghost is Native -> Native (not Spooked)!
    ck(biomeAffinity(92, BIOME_GRAVEYARD) == AFF_NATIVE, "Gastly (Ghost/Poison) Native in Graveyard");
    // Bulbasaur (#1 Grass/Poison): Volcano -> Grass Hostile -> Hostile; Meadow -> Poison Native -> Native
    ck(biomeAffinity(1, BIOME_VOLCANO) == AFF_HOSTILE, "Bulbasaur (Grass/Poison) Hostile in Volcano");
    ck(biomeAffinity(1, BIOME_MEADOW) == AFF_NATIVE, "Bulbasaur (Grass/Poison) Native in Meadow");
    // Lapras (#131 Water/Ice): Snow -> Ice Native -> Native; Volcano -> both Hostile -> Hostile
    ck(biomeAffinity(131, BIOME_SNOW) == AFF_NATIVE, "Lapras (Water/Ice) Native in Snow");
    ck(biomeAffinity(131, BIOME_VOLCANO) == AFF_HOSTILE, "Lapras (Water/Ice) Hostile in Volcano");
    // Pikachu (#25 Electric): Mountain -> Hostile; Meadow -> Native; Forest -> Neutral
    ck(biomeAffinity(25, BIOME_MOUNTAIN) == AFF_HOSTILE, "Pikachu (Electric) Hostile in Mountain");
    ck(biomeAffinity(25, BIOME_MEADOW) == AFF_NATIVE, "Pikachu (Electric) Native in Meadow");
    ck(biomeAffinity(25, BIOME_FOREST) == AFF_NEUTRAL, "Pikachu (Electric) Neutral in Forest");
  }

  // =========================================================================
  // 4. Neutral/Hostile Modifiers, Restless Sleep, Overnight Auto-Return,
  //    Retreat on <=10 & 3-Strike Travel Lockout
  // =========================================================================
  {
    const uint32_t NOON = 1767268800UL;   // 12:00 UTC
    pet.dbgHatchAs(4, false);             // Charmander (Fire, Volcano home)
    pet.setClock(NOON);
    pet.setScreenOff(false);
    pet.bond = 10;
    pet.energy = 100; pet.fullness = 100; pet.joy = 100; pet.hygiene = 100;

    // Neutral biome (Meadow) daytime sleep: +4 ENE/min capped at 80
    pet.travelToBiome(BIOME_MEADOW, NOON);
    ck(pet.currentAffinity() == AFF_NEUTRAL, "Charmander in Meadow is Neutral");
    pet.energy = 70;
    pet.toggleLight();                    // manual daytime sleep (stays in Meadow!)
    ck(pet.isAway() && pet.sleeping, "manual daytime Light keeps pet in away biome");
    for (int i = 0; i < 5; i++) pet.dbgTick();
    ck(pet.energy == 80, "Neutral daytime sleep recovers +4/min capped at 80");
    pet.toggleLight();                    // wake up

    // Neutral retreat on <= 10 -> care mistake +1, bond -1, returns Home, retreatCount = 1
    uint8_t missBefore = pet.careMistakes;
    uint8_t bondBefore = pet.bond;
    pet.fullness = 10;
    pet.dbgTick();
    ck(!pet.isAway(), "stat <= 10 in Neutral biome immediately retreats Home");
    ck(pet.retreatCount == 1, "Neutral retreat increments retreatCount to 1/3");
    ck(pet.careMistakes == missBefore + 1 && pet.bond == bondBefore - 1,
       "retreat applies normal care slip-up (+1 mistake, -1 bond)");

    // Hostile biome (Snow): wild battle costs 15 ENE; Restless Sleep +3/min cap 60 & -0.5 JOY/min
    pet.fullness = 80; pet.energy = 80; pet.joy = 80; pet.hygiene = 80;
    pet.travelToBiome(BIOME_SNOW, NOON);
    ck(pet.currentAffinity() == AFF_HOSTILE && pet.wildBattleEneCost() == 15,
       "Hostile biome sets wild battle ENE cost to 15");
    pet.energy = 50;
    pet.joy = 12;
    pet.toggleLight();                    // Restless Sleep
    for (int i = 0; i < 4; i++) pet.dbgTick();  // 4 mins: ENE 50->60 (capped), JOY 12->10 -> retreat!
    ck(pet.energy <= 60, "Hostile Restless Sleep caps ENE at 60");
    ck(!pet.isAway() && pet.retreatCount == 2,
       "Hostile Restless Sleep -0.5 JOY/min triggers retreat at JOY <= 10 (strike 2/3)");

    // Overnight auto-sleep returns pet Home before sleeping
    pet.fullness = 80; pet.energy = 80; pet.joy = 80; pet.hygiene = 80;
    pet.travelToBiome(BIOME_SNOW, NOON);
    ck(pet.isAway(), "back in Hostile Snow before nightfall");
    pet.setClock(1767229200UL);           // 01:00 UTC (night window 00:00..06:00)
    pet.setScreenOff(true);               // triggers applyAutoSleep()
    ck(!pet.isAway() && pet.sleeping && pet.sleepAuto == SLEEP_AUTO,
       "overnight auto-sleep automatically returns pet Home before sleeping");
    pet.setScreenOff(false);
    pet.setClock(NOON);

    // 3rd strike locks out all away travel for life of this pet
    pet.fullness = 80; pet.energy = 80; pet.joy = 80; pet.hygiene = 80;
    pet.travelToBiome(BIOME_BEACH, NOON);
    pet.joy = 10;
    pet.dbgTick();
    ck(pet.retreatCount == 3 && pet.travelLocked(), "3rd retreat activates permanent travel lockout");
    pet.fullness = 100; pet.energy = 100; pet.joy = 100; pet.hygiene = 100;
    ck(!pet.travelToBiome(BIOME_MEADOW, NOON), "at 3/3 retreats pet refuses all away travel");
  }

  // =========================================================================
  // 5. Catch Probability Math, Ball Economy Limits & Box-to-Active Raising
  // =========================================================================
  {
    // Option 2 catch curve: Common 0.20 / Rare 0.06, Ball 1.0x / 2.0x / 3.5x, clamp 0.03..0.95
    // Common (Pidgey #16), full HP, no status, Poke Ball = 0.20
    ck(nearF(calcWildCatchProb(16, 100, 100, AIL_NONE, BALL_POKE), 0.20f),
       "catch prob: Common full HP Poke Ball = 0.20");
    // Common, 25% HP (2.5x), no status, Great Ball (2.0x) = 0.20 * 2.5 * 2.0 = 1.00 -> clamped 0.95
    ck(nearF(calcWildCatchProb(16, 25, 100, AIL_NONE, BALL_GREAT), 0.95f),
       "catch prob: Common 25% HP Great Ball clamps to 0.95");
    // Rare (Dratini #147), full HP, no status, Poke Ball = 0.06
    ck(nearF(calcWildCatchProb(147, 100, 100, AIL_NONE, BALL_POKE), 0.06f),
       "catch prob: Rare full HP Poke Ball = 0.06");
    // Rare, 10% HP (2.8x), no status, Ultra Ball (3.5x) = 0.06 * 2.8 * 3.5 = 0.588
    ck(nearF(calcWildCatchProb(147, 10, 100, AIL_NONE, BALL_ULTRA), 0.588f),
       "catch prob: Rare 10% HP Ultra Ball = 0.588");
    // Rare, 10% HP (2.8x), Sleep (2.0x), Ultra Ball (3.5x) = 1.176 -> clamped 0.95
    ck(nearF(calcWildCatchProb(147, 10, 100, AIL_SLEEP, BALL_ULTRA), 0.95f),
       "catch prob: non-Master high roll clamps to 0.95");
    // Rare, 50% HP (2.0x), Para (1.5x), Great Ball (2.0x) = 0.06 * 2 * 1.5 * 2.0 = 0.36
    ck(nearF(calcWildCatchProb(147, 50, 100, AIL_PARA, BALL_GREAT), 0.36f),
       "catch prob: Rare 50% HP + Para (1.5x) + Great Ball (2.0x) = 0.36");
    // Master Ball = guaranteed 1.0
    ck(nearF(calcWildCatchProb(147, 100, 100, AIL_NONE, BALL_MASTER), 1.0f),
       "catch prob: Master Ball is guaranteed 100%");

    // Ball caps & economy
    Pet econ;
    econ.factoryReset();
    econ.begin();
    ck(econ.balls[BALL_POKE] == 5 && econ.balls[BALL_GREAT] == 0 &&
       econ.balls[BALL_ULTRA] == 0 && econ.balls[BALL_MASTER] == 0,
       "fresh save starts with 5 Poke Balls and 0 Great/Ultra/Master");
    econ.chooseStarter(1);
    econ.dbgHatchAs(1, false);
    const uint32_t DAY1 = 1767268800UL;
    econ.setClock(DAY1);

    // First daily care -> +4 Poke Balls (5 -> 9), queued to home floating toast
    econ.caress();
    ck(econ.balls[BALL_POKE] == 9, "daily first care awards +4 Poke Balls");
    ck(econ.pendingBallToast.qty[BALL_POKE] == 4, "daily first care queues +4 Poke Ball floating toast");
    econ.caress();
    ck(econ.balls[BALL_POKE] == 9, "second care same day does not double-award Poke Balls");

    // Shared 2/day Gym ball drop cap (+2 Easy Gym, +1 Easy E4 / Hard Gym)
    econ.awardGymWinBalls(0, 0, false);   // Easy Gym -> +2 Poke (11), count=1
    ck(econ.lastGymBalls.qty[BALL_POKE] == 2 && econ.balls[BALL_POKE] == 11,
       "Easy Gym win awards +2 Poke Balls inline");
    econ.awardGymWinBalls(0, 8, false);   // Easy E4 -> +1 Great (1), count=2
    ck(econ.lastGymBalls.qty[BALL_GREAT] == 1 && econ.balls[BALL_GREAT] == 1,
       "Easy E4 win awards +1 Great Ball inline");
    econ.awardGymWinBalls(0, 0, true);    // Hard Gym -> blocked by shared 2/day cap!
    ck(econ.balls[BALL_POKE] == 11 && econ.balls[BALL_GREAT] == 1 && !econ.lastGymBalls.any(),
       "shared 2/day cap limits Easy Gym / Easy E4 / Hard Gym ball drops");

    // Hard Champion -> +1 Ultra (once/day) + +1 Master (one-time per region)
    econ.awardGymWinBalls(0, 12, true);
    ck(econ.balls[BALL_ULTRA] == 1 && econ.balls[BALL_MASTER] == 1 &&
       econ.lastGymBalls.qty[BALL_ULTRA] == 1 && econ.lastGymBalls.qty[BALL_MASTER] == 1,
       "Hard Champion awards +1 Ultra (daily) and +1 Master (one-time per region)");
    econ.awardGymWinBalls(0, 12, true);   // same day & same region -> neither repeats
    ck(econ.balls[BALL_ULTRA] == 1 && econ.balls[BALL_MASTER] == 1 && !econ.lastGymBalls.any(),
       "Hard Champion Ultra (same day) and Master (same region) do not repeat");

    // Minigame daily variety (>= 9 training pts, max 1 per game / 3 per day)
    // + daily +18 cap Great Ball (once/day, stacks with variety bonus!)
    econ.trainStrength(24);               // 24/3 = 8 raw gain (< 9) -> no balls
    ck(!econ.lastMinigameBalls.any() && econ.balls[BALL_POKE] == 11 && econ.balls[BALL_GREAT] == 1,
       "minigame raw gain < 9 awards no variety or cap balls");
    econ.trainStrength(27);               // Bag 27/3 = 9 raw gain -> +1 Poke variety (12), 0 Great
    ck(econ.lastMinigameBalls.qty[BALL_POKE] == 1 && econ.lastMinigameBalls.qty[BALL_GREAT] == 0 &&
       econ.balls[BALL_POKE] == 12 && econ.balls[BALL_GREAT] == 1,
       "Bag >= 9 awards +1 Poke Ball variety bonus (not Great Ball)");
    econ.trainStrength(36);               // Bag again same day (12 raw, <18) -> no second Bag variety
    ck(!econ.lastMinigameBalls.any() && econ.balls[BALL_POKE] == 12,
       "repeating Bag same day does not double-award variety Poke Ball");
    econ.trainSpeed(36);                  // Dodge 36/2 = 18 raw gain -> +1 Poke variety AND +1 Great cap!
    ck(econ.lastMinigameBalls.qty[BALL_POKE] == 1 && econ.lastMinigameBalls.qty[BALL_GREAT] == 1 &&
       econ.balls[BALL_POKE] == 13 && econ.balls[BALL_GREAT] == 2,
       "Dodge +18 stacks +1 Poke variety and +1 Great cap ball on the same run");
    econ.playResult(30);                  // Brace 30*3/5 = 18 raw gain -> +1 Poke variety (3rd game), NO 2nd Great
    ck(econ.lastMinigameBalls.qty[BALL_POKE] == 1 && econ.lastMinigameBalls.qty[BALL_GREAT] == 0 &&
       econ.balls[BALL_POKE] == 14 && econ.balls[BALL_GREAT] == 2,
       "Brace awards 3rd daily variety Poke Ball while Great +18 cap stays once/day");

    // Guaranteed Wild KO (+1 Poke) + 15% Rare Wild KO Great Ball
    {
      uint8_t wh = 0;
      BallReward wb;
      econ.setBalls(0, 0, 0, 0);
      econ.wildKoReward(16, wh, wb);      // Common Pidgey -> guaranteed +1 Poke, never Great
      ck(wb.qty[BALL_POKE] == 1 && wb.qty[BALL_GREAT] == 0 && econ.balls[BALL_POKE] == 1,
         "Common wild KO guarantees +1 Poke Ball and never drops Great Ball");
      int rarePokeHits = 0, rareGreatHits = 0;
      for (int i = 0; i < 80; i++) {
        econ.setBalls(0, 0, 0, 0);
        econ.wildKoReward(147, wh, wb);   // Rare Dratini
        if (wb.qty[BALL_POKE] == 1) rarePokeHits++;
        if (wb.qty[BALL_GREAT] == 1) rareGreatHits++;
      }
      ck(rarePokeHits == 80 && rareGreatHits >= 3 && rareGreatHits <= 28,
         "Rare wild KO gives 100% Poke Ball and ~15% Great Ball");
      econ.setBalls(14, 2, 1, 1);
    }

    // 3-hour healthy wellbeing Pickup (+1 Poke Ball every 180 healthy ticks, max 4/day)
    {
      econ.setBalls(5, 2, 1, 1);
      econ.pendingBallToast.clear();
      econ.activeBallToast.clear();
      econ.pickupDay = 0; econ.pickupCount = 0; econ.pickupHours = 0;
      econ.setClock(DAY1 + 10UL * 86400UL);
      econ.fullness = 90; econ.joy = 90; econ.energy = 90; econ.hygiene = 90;
      econ.sleeping = false; econ.awayBiome = -1;
      for (int h = 1; h <= 5; h++) {
        for (int m = 0; m < 180; m++) {
          econ.fullness = 90; econ.joy = 90; econ.energy = 90; econ.hygiene = 90;
          g_ms += PET_TICK_MS;
          econ.update(g_ms);
        }
      }
      // 5 x 3h = 15h healthy care in one day -> capped at 4 Pickups/day!
      // (Note: leveling up across Lv.10/Lv.25 may also trigger medals; check pickupCount directly!)
      ck(econ.pickupCount == 4, "3-hour wellbeing Pickup caps at 4/day");
      // Next RTC day resets Pickup cap
      econ.setClock(DAY1 + 11UL * 86400UL);
      econ.setBalls(5, 2, 1, 1);
      uint8_t pBefore = econ.balls[BALL_POKE];
      for (int m = 0; m < 180; m++) {
        econ.fullness = 90; econ.joy = 90; econ.energy = 90; econ.hygiene = 90;
        g_ms += PET_TICK_MS;
        econ.update(g_ms);
      }
      ck(econ.pickupCount == 1 && econ.balls[BALL_POKE] >= pBefore + 1,
         "3-hour wellbeing Pickup resets on new RTC day");
    }

    // Per-pet Medal (+2 Poke Balls per new medal, never double-awarded)
    {
      econ.dbgHatchAs(1, false);
      econ.setBalls(5, 0, 0, 0);
      econ.pendingBallToast.clear();
      econ.berryKnown = true;             // qualifies for MED_BERRY only
      econ.ageMinutes = 60;               // Lv.2 (not Lv.10 / not Fit)
      econ.weight = 10;
      econ.streak = 1;
      econ.bond = 10;
      econ.lastCareDay = (DAY1 + 11UL * 86400UL) / 86400; // isolate medal from daily care
      g_ms += PET_TICK_MS;
      econ.update(g_ms);                  // tick() runs checkMedals()
      ck(econ.hasMedal(MED_BERRY) && econ.balls[BALL_POKE] == 7,
         "earning a per-pet Medal awards +2 Poke Balls");
      g_ms += PET_TICK_MS;
      econ.update(g_ms);                  // same medal already owned -> no duplicate
      ck(econ.balls[BALL_POKE] == 7,
         "already-earned Medal does not double-award Poke Balls");
    }

    // Evolution reward (+3 Poke Balls + +1 Great Ball merged in pending toast)
    {
      econ.dbgHatchAs(1, false);          // Bulbasaur -> evolves to Ivysaur at Lv.16
      econ.setBalls(5, 0, 0, 0);
      econ.pendingBallToast.clear();
      econ.activeBallToast.clear();
      econ.ageMinutes = 20UL * MINUTES_PER_LEVEL;
      econ.fullness = 90; econ.joy = 90; econ.energy = 90; econ.hygiene = 90;
      ck(econ.canEvolveNow(), "Bulbasaur ready to evolve at Lv.20");
      econ.evolve();
      ck(econ.speciesId == 2 && econ.balls[BALL_POKE] == 8 && econ.balls[BALL_GREAT] == 1,
         "Evolution awards +3 Poke Balls and +1 Great Ball");
      ck(econ.pendingBallToast.qty[BALL_POKE] == 3 && econ.pendingBallToast.qty[BALL_GREAT] == 1,
         "Evolution queues merged +3 Poke + +1 Great floating toast");
      // Blocked while evolving / in menu -> stays pending; displays once canShow=true
      ck(!econ.pollBallToast(g_ms, false) && !econ.hasActiveBallToast(g_ms),
         "floating ball toast waits cleanly while blocked by animation/menu");
      ck(econ.pollBallToast(g_ms, true) && econ.hasActiveBallToast(g_ms) &&
         econ.activeBallToast.qty[BALL_POKE] == 3 && econ.activeBallToast.qty[BALL_GREAT] == 1,
         "floating ball toast activates once home screen is clear");
    }

    // 7-day Streak (+2 Ultra) & 30-day Streak (one-time +1 Master)
    econ.setBalls(5, 2, 1, 1);
    econ.streak = 6; econ.lastCareDay = (DAY1 + 11UL * 86400UL) / 86400;
    econ.setClock(DAY1 + 12UL * 86400UL);
    econ.caress();
    ck(econ.balls[BALL_ULTRA] == 3, "7-day streak milestone awards +2 Ultra Balls");
    econ.streak = 29; econ.lastCareDay = (DAY1 + 12UL * 86400UL) / 86400;
    econ.setClock(DAY1 + 13UL * 86400UL);
    econ.caress();
    ck(econ.balls[BALL_MASTER] == 2, "30-day streak awards one-time +1 Master Ball");

    // Proper Farewell (+2 Ultra) vs Early Retire (0 Ultra)
    econ.ageMinutes = FAREWELL_AGE_MIN + 60;
    econ.speciesId = 3;                   // Venusaur (final form) -> farewell earned
    uint8_t uBefore = econ.balls[BALL_ULTRA];
    econ.startFarewell();
    ck(econ.balls[BALL_ULTRA] == uBefore + 2, "proper farewell awards +2 Ultra Balls");
    econ.ceremony = CER_NONE;
    econ.dbgHatchAs(1, false);            // Lv.1 Bulbasaur -> early retire
    uBefore = econ.balls[BALL_ULTRA];
    econ.startRetire();
    ck(econ.balls[BALL_ULTRA] == uBefore, "early retire does NOT award Ultra Balls");
    econ.ceremony = CER_NONE;
    econ.dbgHatchAs(1, false);

    // Every 50 Pokedex registrations -> one-time +1 Master Ball
    uint8_t mBefore = econ.balls[BALL_MASTER];
    for (int16_t d = 1; d <= 50; d++) econ.registerWildSpecies(d, false);
    ck(econ.balls[BALL_MASTER] == mBefore + 1, "50 Pokedex registrations awards +1 Master Ball");

    // Ball caps enforced (30 / 30 / 20 / 10) + cap clamping & zero-add suppression
    econ.setBalls(28, 30, 20, 10);
    econ.pendingBallToast.clear();
    econ.activeBallToast.clear();
    uint8_t addedPartial = econ.addBalls(BALL_POKE, 4, true);
    ck(addedPartial == 2 && econ.balls[BALL_POKE] == 30 &&
       econ.pendingBallToast.qty[BALL_POKE] == 2 && econ.pendingBallToast.hitCap[BALL_POKE],
       "partial cap clamp reports exact actualAdded (+2) and flags MAX");
    econ.pendingBallToast.clear();
    uint8_t addedZero = econ.addBalls(BALL_POKE, 4, true);
    ck(addedZero == 0 && !econ.pendingBallToast.any(),
       "at-cap addBalls returns 0 and suppresses reward popup completely");
    econ.addBalls(BALL_GREAT, 99, false);
    econ.addBalls(BALL_ULTRA, 99, false);
    econ.addBalls(BALL_MASTER, 99, false);
    ck(econ.balls[BALL_POKE] == 30 && econ.balls[BALL_GREAT] == 30 &&
       econ.balls[BALL_ULTRA] == 20 && econ.balls[BALL_MASTER] == 10,
       "ball inventory caps enforced (30 / 30 / 20 / 10)");

    // Caught wild mon (Eevee #133, base form) -> Lv.1, 0 training, wildUntrained flag, IVs 8..31 (shiny floor 20)
    PartyMon wildM = econ.makeWildCaughtMon(133, true);
    ck(wildM.dex == 133 && wildM.level == 1 && wildM.trAtk == 0 && wildM.trDef == 0 &&
       wildM.trSpe == 0 && wildM.isWildUntrained() &&
       wildM.ivAtk >= 20 && wildM.ivDef >= 20 && wildM.ivSpe >= 20 && wildM.ivHp >= 20 &&
       econ.isRegistered(133) && econ.isShinyRegistered(133),
       "caught shiny wild mon is Lv.1, 0 training, wildUntrained, IVs >= 20, registered in Dex");

    // Box-to-Active Raising vs Frozen Retired Pet Protection
    PartyMon retiredM;
    retiredM.dex = 4; retiredM.level = 50; retiredM.medals = MED_LV10;  // NOT wildUntrained
    retiredM.ivAtk = retiredM.ivDef = retiredM.ivSpe = retiredM.ivHp = 22;

    // Cannot raise while active pet is alive (not egg)
    ck(!econ.raiseFromBox(wildM), "cannot raiseFromBox while a live pet is active");

    // Move to waiting egg (after starter already picked)
    econ.newEgg();
    ck(econ.isEgg() && !econ.awaitingStarter(), "new egg waiting after prior raising");
    ck(!retiredM.isWildUntrained() && !econ.raiseFromBox(retiredM),
       "frozen retired pets are strictly non-raisable via raiseFromBox");
    ck(econ.raiseFromBox(wildM), "wildUntrained Box base form raises cleanly into active slot");
    ck(!econ.isEgg() && !econ.frozen && econ.speciesId == 133 && econ.level() == 1 &&
       econ.shiny && econ.trAtk == 0 && econ.retreatCount == 0,
       "raised Box mon becomes non-frozen Lv.1 active pet with preserved IVs & shiny");
  }

  // =========================================================================
  // 6. Wild Spawn Rebalancing, Biome Caps, Secondary Typing, Anti-Sniper,
  //    Wild/Egg Exclusions & Interactive Split-Evolution Branches
  // =========================================================================
  {
    gRegionArt = 0xFFFF;
    pet.wildRegions = WILD_REGION_ALL_MASK;

    // 6a. Exact biome rare cap formula: min(biomeCap, 100*R/(2*C+R), 4*R)
    ck(nearF(calcWildRarePct(BIOME_MEADOW, 44, 12), 12.0f),
       "Meadow rare cap is 12%");
    ck(nearF(calcWildRarePct(BIOME_BEACH, 24, 7), 8.0f),
       "Beach rare cap is 8%");
    ck(nearF(calcWildRarePct(BIOME_FOREST, 26, 7), 8.0f),
       "Forest rare cap is 8%");
    ck(nearF(calcWildRarePct(BIOME_VOLCANO, 5, 2), 8.0f),
       "Volcano with 2 Rares caps at 4%*2 = 8% (below 12% biomeCap)");
    ck(nearF(calcWildRarePct(BIOME_VOLCANO, 10, 4), 12.0f),
       "Volcano with 4 Rares caps at 12% biomeCap");
    ck(nearF(calcWildRarePct(BIOME_MOUNTAIN, 10, 11), 12.0f),
       "Mountain rare cap is 12%");
    ck(nearF(calcWildRarePct(BIOME_SNOW, 4, 2), 8.0f),
       "Snow with 2 Rares caps at 4%*2 = 8%");
    ck(nearF(calcWildRarePct(BIOME_GRAVEYARD, 3, 2), 8.0f),
       "Graveyard with 2 Rares caps at 4%*2 = 8%");
    // Dynamic ratio below both caps: e.g. C=20, R=1 -> 100/(41) = 2.439% < 4%
    ck(nearF(calcWildRarePct(BIOME_MEADOW, 20, 1), 100.0f / 41.0f),
       "dynamic rare formula (100*R)/(2*C+R) wins when smaller than caps");
    // C==0 && R>0 sniper cap: min(biomeCap, 4*R)
    ck(nearF(calcWildRarePct(BIOME_SNOW, 0, 1), 4.0f),
       "anti-sniper cap with C=0, R=1 in Snow is strictly 4%");
    ck(nearF(calcWildRarePct(BIOME_GRAVEYARD, 0, 1), 4.0f),
       "anti-sniper cap with C=0, R=1 in Graveyard is strictly 4%");

    // 6b. Secondary-type crossover: Volcano/Snow/Graveyard ONLY
    ck(pet.isWildEligible(228, BIOME_VOLCANO),
       "secondary Fire adds Houndour (#228) to Volcano");
    ck(pet.isWildEligible(215, BIOME_SNOW) && pet.isWildEligible(131, BIOME_SNOW),
       "secondary Ice adds Sneasel (#215) and Lapras (#131) to Snow");
    ck(pet.isWildEligible(302, BIOME_GRAVEYARD),
       "secondary Ghost adds Sableye (#302) to Graveyard");
    // Meadow, Beach, Forest, Mountain stay strictly primary-type only
    // Gastly (#92 Ghost/Poison -> Graveyard primary, Poison secondary -> NOT Meadow)
    ck(!pet.isWildEligible(92, BIOME_MEADOW),
       "Meadow stays strictly primary-type only (Gastly secondary Poison excluded)");
    // Lotad (#270 Water/Grass -> Beach primary, Grass secondary -> NOT Forest)
    ck(!pet.isWildEligible(270, BIOME_FOREST),
       "Forest stays strictly primary-type only (Lotad secondary Grass excluded)");
    // Omanyte (#138 Rock/Water -> Beach override, Rock primary -> NOT Mountain)
    ck(!pet.isWildEligible(138, BIOME_MOUNTAIN),
       "Mountain stays strictly primary-type only (Omanyte stays Beach)");
    // Spheal (#363 Ice/Water -> Snow primary, Water secondary -> NOT Beach)
    ck(!pet.isWildEligible(363, BIOME_BEACH),
       "Beach stays strictly primary-type only (Spheal secondary Water excluded)");

    // 6c. Anti-sniper fallback (C == 0 && R > 0):
    // Kanto-only Snow has 0 Commons and 1 Rare (Lapras #131) -> ~4% Lapras, ~96% Kanto Meadow Commons
    {
      pet.wildRegions = (1u << 0);  // Kanto only
      int laprasHits = 0, meadowCommonHits = 0, otherHits = 0;
      const int TRIALS = 2000;
      for (int i = 0; i < TRIALS; i++) {
        int16_t sp = pet.rollWildSpecies(BIOME_SNOW);
        if (sp == 131) laprasHits++;
        else if (sp >= 1 && sp <= 151 && DEX_TBL[sp].rarity == R_COMUN &&
                 DEX_TBL[sp].biome == BIOME_MEADOW) meadowCommonHits++;
        else otherHits++;
      }
      ck(otherHits == 0 && laprasHits > 30 && laprasHits < 150 && meadowCommonHits > 1800,
         "Kanto-only Snow caps Lapras at ~4% and fills ~96% from Kanto Meadow Commons");
    }
    // Johto-only Graveyard has 0 Commons and 1 Rare (Misdreavus #200) -> ~4% Misdreavus, ~96% Johto Meadow Commons
    {
      pet.wildRegions = (1u << 1);  // Johto only
      int misHits = 0, meadowCommonHits = 0, otherHits = 0;
      const int TRIALS = 2000;
      for (int i = 0; i < TRIALS; i++) {
        int16_t sp = pet.rollWildSpecies(BIOME_GRAVEYARD);
        if (sp == 200) misHits++;
        else if (sp >= 152 && sp <= 251 && DEX_TBL[sp].rarity == R_COMUN &&
                 DEX_TBL[sp].biome == BIOME_MEADOW) meadowCommonHits++;
        else otherHits++;
      }
      ck(otherHits == 0 && misHits > 30 && misHits < 150 && meadowCommonHits > 1800,
         "Johto-only Graveyard caps Misdreavus at ~4% and fills ~96% from Johto Meadow Commons");
    }
    pet.wildRegions = WILD_REGION_ALL_MASK;

    // 6d. Wild exclusions: Starters, Babies, Legendaries, and all 8 split evolutions
    {
      static const int16_t STARTERS[] = {
        1, 4, 7, 152, 155, 158, 252, 255, 258,
        387, 390, 393, 495, 498, 501, 650, 653, 656, 722, 725, 728
      };
      static const int16_t BABIES[] = {
        172, 173, 174, 175, 236, 238, 239, 240, 298, 360,
        406, 433, 438, 439, 440, 446, 447, 458
      };
      static const int16_t SPLIT_BLOCKED[] = { 107, 237, 199, 186, 182, 268, 292, 368 };

      bool noStarterWild = true;
      for (int16_t d : STARTERS)
        for (uint8_t b = 0; b < BIOME_COUNT; b++)
          if (pet.isWildEligible(d, b)) noStarterWild = false;
      ck(noStarterWild, "all 21 Starters (Gen 1-7) are excluded from wild spawns");

      bool noBabyWild = true;
      for (int16_t d : BABIES)
        for (uint8_t b = 0; b < BIOME_COUNT; b++)
          if (pet.isWildEligible(d, b)) noBabyWild = false;
      ck(noBabyWild, "all 18 Baby Pokemon are excluded from wild spawns");

      bool noSplitWild = true;
      for (int16_t d : SPLIT_BLOCKED)
        for (uint8_t b = 0; b < BIOME_COUNT; b++)
          if (pet.isWildEligible(d, b)) noSplitWild = false;
      ck(noSplitWild, "all 8 leaking split evolutions (incl. Shedinja) never spawn wild");
    }

    // 6e. Egg pool cleanup: 7 split evos + Hitmonlee are R_EVO (never hatch);
    //     Tyrogue hatches from eggs; Shedinja stays hatchable from eggs
    {
      static const int16_t NO_EGG_SPLITS[] = { 106, 107, 237, 199, 186, 182, 268, 368 };
      bool allEvoOnly = true;
      for (int16_t d : NO_EGG_SPLITS)
        if (DEX_TBL[d].rarity != R_EVO) allEvoOnly = false;
      ck(allEvoOnly, "Hitmonlee/chan/top, Slowking, Politoed, Bellossom, Cascoon, Gorebyss are R_EVO");
      ck(DEX_TBL[236].rarity == R_COMUN && !pet.isWildEligible(236, BIOME_MEADOW),
         "Tyrogue (#236) stays egg-hatchable and egg-only");
      ck(DEX_TBL[292].rarity == R_RARO && !pet.isWildEligible(292, BIOME_FOREST) &&
         !pet.isWildEligible(292, BIOME_GRAVEYARD),
         "Shedinja (#292) stays egg-hatchable (R_RARO) while blocked from wild spawns");

      // Roll 600 eggs across ALL regions and verify none of the 8 evo-only splits hatch
      pet.region = REGION_ALL;
      bool badEgg = false;
      for (int i = 0; i < 600; i++) {
        int16_t e = pet.pickEggSpecies();
        for (int16_t d : NO_EGG_SPLITS)
          if (e == d) badEgg = true;
      }
      ck(!badEgg, "600 egg rolls never hatch any of the 8 evolution-only split forms");
    }

    // 6f. Interactive Split-Evolution Branches (all 7 families + SD pack gating + Cascoon->Dustox)
    {
      gRegionArt = 0xFFFF;
      int16_t opts[SPLIT_EVO_MAX];
      auto hasTarget = [&](uint8_t n, int16_t want) {
        for (uint8_t i = 0; i < n; i++) if (opts[i] == want) return true;
        return false;
      };

      uint8_t nEevee = pet.evoOptions(133, opts, SPLIT_EVO_MAX);
      ck(nEevee == 8 && hasTarget(nEevee, 134) && hasTarget(nEevee, 196) && hasTarget(nEevee, 700),
         "Eevee (#133) offers all 8 branches when all packs installed");

      uint8_t nTyr = pet.evoOptions(236, opts, SPLIT_EVO_MAX);
      ck(nTyr == 3 && hasTarget(nTyr, 106) && hasTarget(nTyr, 107) && hasTarget(nTyr, 237),
         "Tyrogue (#236) offers Hitmonlee, Hitmonchan, Hitmontop");

      uint8_t nSlow = pet.evoOptions(79, opts, SPLIT_EVO_MAX);
      ck(nSlow == 2 && hasTarget(nSlow, 80) && hasTarget(nSlow, 199),
         "Slowpoke (#79) offers Slowbro and Slowking");

      uint8_t nPoli = pet.evoOptions(61, opts, SPLIT_EVO_MAX);
      ck(nPoli == 2 && hasTarget(nPoli, 62) && hasTarget(nPoli, 186),
         "Poliwhirl (#61) offers Poliwrath and Politoed");

      uint8_t nGloom = pet.evoOptions(44, opts, SPLIT_EVO_MAX);
      ck(nGloom == 2 && hasTarget(nGloom, 45) && hasTarget(nGloom, 182),
         "Gloom (#44) offers Vileplume and Bellossom");

      uint8_t nWurm = pet.evoOptions(265, opts, SPLIT_EVO_MAX);
      ck(nWurm == 2 && hasTarget(nWurm, 266) && hasTarget(nWurm, 268),
         "Wurmple (#265) offers Silcoon and Cascoon");

      uint8_t nClam = pet.evoOptions(366, opts, SPLIT_EVO_MAX);
      ck(nClam == 2 && hasTarget(nClam, 367) && hasTarget(nClam, 368),
         "Clamperl (#366) offers Huntail and Gorebyss");

      // Verify Cascoon (#268) evolves into Dustox (#269) at Lv.10 (matching Silcoon->Beautifly)
      ck(DEX_TBL[268].evolvesTo == 269 && DEX_TBL[268].evolveLevel == DEX_TBL[266].evolveLevel,
         "Cascoon (#268) evolves into Dustox (#269) at the same level as Silcoon->Beautifly");

      // Sprite-pack filtering: Kanto-only pack installed
      gRegionArt = (1u << 0);
      nTyr = pet.evoOptions(236, opts, SPLIT_EVO_MAX);
      ck(nTyr == 2 && hasTarget(nTyr, 106) && hasTarget(nTyr, 107) && !hasTarget(nTyr, 237),
         "Kanto-only Tyrogue lists Hitmonlee & Hitmonchan and omits Johto's Hitmontop");
      nSlow = pet.evoOptions(79, opts, SPLIT_EVO_MAX);
      ck(nSlow == 1 && opts[0] == 80,
         "Kanto-only Slowpoke collapses cleanly to 1 branch (Slowbro)");
      gRegionArt = 0xFFFF;

      // Choosing an explicit split target preserves IVs/training/bond/nickname/shiny/moves
      // and awards +3 Poke Balls + +1 Great Ball
      Pet sp;
      sp.factoryReset();
      sp.begin();
      sp.dbgHatchAs(236, true);   // shiny Tyrogue
      sp.ivAtk = 29; sp.trAtk = 15; sp.bond = 42;
      sp.rename("ROCKY");
      sp.setBalls(5, 0, 0, 0);
      sp.ageMinutes = 25UL * MINUTES_PER_LEVEL;
      sp.fullness = sp.joy = sp.energy = sp.hygiene = 95;
      uint8_t mv0 = sp.moves[0];
      ck(sp.canEvolveNow(), "Tyrogue ready to evolve at Lv.25");
      // Invalid branch rejected cleanly
      sp.evolve(6);
      ck(sp.speciesId == 236, "evolve(invalidTarget) does not mutate species");
      // Chosen branch Hitmontop (#237) applied with all hooks preserved
      sp.evolve(237);
      ck(sp.speciesId == 237 && sp.shiny && sp.isRegistered(237) && sp.isShinyRegistered(237) &&
         sp.ivAtk == 29 && sp.trAtk == 15 && sp.bond == 42 &&
         strcmp(sp.nick, "ROCKY") == 0 && sp.moves[0] == mv0 &&
         sp.balls[BALL_POKE] == 8 && sp.balls[BALL_GREAT] == 1,
         "evolve(chosenTarget) evolves into chosen branch, keeps stats/nick/shiny, awards balls");
    }
  }

  printf("\n%s (%d failures)\n", bad ? "FAIL" : "ALL PASS", bad);
  return bad ? 1 : 0;
}
