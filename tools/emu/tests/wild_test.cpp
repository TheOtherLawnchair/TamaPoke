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
uint32_t millis() { return 1000; }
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
        if (e.biome != b) noBad = false;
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
    // Common (Pidgey #16), full HP, no status, Poke Ball = 0.50
    ck(nearF(calcWildCatchProb(16, 100, 100, AIL_NONE, BALL_POKE), 0.50f),
       "catch prob: Common full HP Poke Ball = 0.50");
    // Rare (Dratini #147), full HP, no status, Poke Ball = 0.18
    ck(nearF(calcWildCatchProb(147, 100, 100, AIL_NONE, BALL_POKE), 0.18f),
       "catch prob: Rare full HP Poke Ball = 0.18");
    // Rare, 50% HP (2.0x), Sleep (2.0x), Great Ball (1.5x) = 0.18 * 2 * 2 * 1.5 = 1.08 -> clamped 0.95
    ck(nearF(calcWildCatchProb(147, 50, 100, AIL_SLEEP, BALL_GREAT), 0.95f),
       "catch prob: non-Master high roll clamps to 0.95");
    // Rare, 50% HP (2.0x), Para (1.5x), Poke Ball (1.0x) = 0.18 * 2 * 1.5 * 1.0 = 0.54
    ck(nearF(calcWildCatchProb(147, 50, 100, AIL_PARA, BALL_POKE), 0.54f),
       "catch prob: status 1.5x (Para) + 50% HP 2.0x = 0.54");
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

    // First daily care -> +2 Poke Balls (5 -> 7)
    econ.caress();
    ck(econ.balls[BALL_POKE] == 7, "daily first care awards +2 Poke Balls");
    econ.caress();
    ck(econ.balls[BALL_POKE] == 7, "second care same day does not double-award Poke Balls");

    // Shared 2/day Gym ball drop cap
    econ.awardGymWinBalls(0, 0, false);   // Easy Gym -> +1 Poke (8), count=1
    econ.awardGymWinBalls(0, 8, false);   // Easy E4 -> +1 Great (1), count=2
    econ.awardGymWinBalls(0, 0, true);    // Hard Gym -> blocked by shared 2/day cap!
    ck(econ.balls[BALL_POKE] == 8 && econ.balls[BALL_GREAT] == 1,
       "shared 2/day cap limits Easy Gym / Easy E4 / Hard Gym ball drops");

    // Hard Champion -> +1 Ultra (once/day) + +1 Master (one-time per region)
    econ.awardGymWinBalls(0, 12, true);
    ck(econ.balls[BALL_ULTRA] == 1 && econ.balls[BALL_MASTER] == 1,
       "Hard Champion awards +1 Ultra (daily) and +1 Master (one-time per region)");
    econ.awardGymWinBalls(0, 12, true);   // same day & same region -> neither repeats
    ck(econ.balls[BALL_ULTRA] == 1 && econ.balls[BALL_MASTER] == 1,
       "Hard Champion Ultra (same day) and Master (same region) do not repeat");

    // Training +10 threshold Great Ball (once/day)
    econ.trainStrength(27);               // 27/3 = 9 raw gain (< 10) -> no Great Ball yet
    ck(econ.balls[BALL_GREAT] == 1, "training gain < 10 does not award Great Ball");
    econ.trainStrength(30);               // 30/3 = 10 raw gain -> +1 Great (2)
    ck(econ.balls[BALL_GREAT] == 2, "hitting +10 training gain awards +1 Great Ball");
    econ.trainSpeed(20);                  // 20/2 = 10 same day -> no second Great Ball
    ck(econ.balls[BALL_GREAT] == 2, "training Great Ball is limited to once/day");

    // 7-day Streak (+2 Ultra) & 30-day Streak (one-time +1 Master)
    econ.streak = 6; econ.lastCareDay = DAY1 / 86400;
    econ.setClock(DAY1 + 86400UL);        // day 2 -> streak becomes 7
    econ.caress();
    ck(econ.balls[BALL_ULTRA] == 3, "7-day streak milestone awards +2 Ultra Balls");
    econ.streak = 29; econ.lastCareDay = (DAY1 + 86400UL) / 86400;
    econ.setClock(DAY1 + 2UL * 86400UL);  // day 3 -> streak becomes 30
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

    // Ball caps enforced
    econ.addBalls(BALL_POKE, 99, false);
    econ.addBalls(BALL_GREAT, 99, false);
    econ.addBalls(BALL_ULTRA, 99, false);
    econ.addBalls(BALL_MASTER, 99, false);
    ck(econ.balls[BALL_POKE] == 25 && econ.balls[BALL_GREAT] == 15 &&
       econ.balls[BALL_ULTRA] == 10 && econ.balls[BALL_MASTER] == 3,
       "ball inventory caps enforced (25 / 15 / 10 / 3)");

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

  printf("\n%s (%d failures)\n", bad ? "FAIL" : "ALL PASS", bad);
  return bad ? 1 : 0;
}
