#include "pet.h"
#include "avatars.h"
#include "dex.h"
#include "moves.h"
#include "noart.h"   // speciesHasArt(): the egg pool skips what cannot be drawn
#include "audio.h"

// Reads a blob that may be LONGER than the array we are reading it into.
//
// Preferences::getBytes reads the stored length FIRST and, if it exceeds the
// caller's buffer, logs and returns 0 WITHOUT COPYING ANYTHING:
//
//     if (len > maxLen) { log_e("not enough space in buffer"); return 0; }
//
// Growing the dex was always safe -- a short blob lands in the front of a bigger
// array and the rest keeps its zero initialiser, which is what every migration
// here relies on. SHRINKING was not: flashing a build with a smaller DEX_COUNT,
// GYM_REGIONS or REGION_COUNT over a newer save left dexReg, dexShinyReg, the
// badge arrays and eggByRegion entirely ZERO. The creature survived, being all
// scalars, while the Pokedex and every badge past Kanto quietly vanished --
// which from the player's side is their game rolling back.
//
// The PREFIX is the right thing to keep: dex bit n means the same species
// whatever the table grew to afterwards, and region n is the same region.
// Only the tail we have no room for is dropped, which is data about content
// this build does not have anyway.
//
// The emulator's Preferences stub used to truncate rather than refuse, so no
// test could see any of this -- see tools/emu/Preferences.h.
static void loadBlob(Preferences &p, const char *key, void *dst, size_t n) {
  size_t have = p.getBytesLength(key);
  if (!have) return;                       // absent: keep the initialiser
  if (have <= n) { p.getBytes(key, dst, n); return; }
  uint8_t *tmp = (uint8_t *)malloc(have);
  if (!tmp) return;                        // rather no read than a half one
  if (p.getBytes(key, tmp, have) == have) memcpy(dst, tmp, n);
  free(tmp);
}

// The jukebox's unlock rules, in TUNE_* order. Unsized on purpose: a positional
// table declared [TUNE_COUNT] would zero-fill a missing row into TRULE_FREE and
// quietly give the song away; the static_assert makes a new tune a compile error
// until somebody decides how it is earned.
static const TuneRule TUNE_RULES[] = {
  { TRULE_BADGES, 1 },      // TUNE_GYM: the theme you just fought to
  { TRULE_BADGES, 4 },      // TUNE_TRN
  { TRULE_BADGES, 8 },      // TUNE_WILD
  { TRULE_BADGES, 1 },      // TUNE_WIN: and the fanfare that followed
  { TRULE_FREE, 0 },        // TUNE_TITLE: the jukebox is never empty
  { TRULE_HATCH, 1 },       // TUNE_PALLET: where every journey starts
  { TRULE_GOODBYE, 0 },     // TUNE_LAVENDER: the town of farewells
  { TRULE_STREAK, 3 },      // TUNE_CENTER: looking after it, day after day
  { TRULE_FREE, 0 },        // TUNE_ROUTE1: unlocked from the start
};
static_assert(sizeof(TUNE_RULES) / sizeof(TUNE_RULES[0]) == TUNE_COUNT,
              "every song in music.h needs a rule in TUNE_RULES");

const TuneRule &tuneRule(uint8_t t) { return TUNE_RULES[t < TUNE_COUNT ? t : TUNE_TITLE]; }

bool Pet::tuneEarned(uint8_t t) const {
  if (t >= TUNE_COUNT) return false;
  const TuneRule &r = TUNE_RULES[t];
  switch (r.kind) {
    case TRULE_FREE:    return true;
    case TRULE_BADGES:  return badgeCount(false) + badgeCount(true) >= r.n;
    case TRULE_HATCH:   return registeredCount() >= r.n;
    case TRULE_GOODBYE: return lastEnd != CER_NONE;
    case TRULE_STREAK:  return bestStreak >= r.n;
  }
  return false;
}

uint16_t Pet::checkTunes(bool announce) {
  uint16_t fresh = 0;
  for (uint8_t t = 0; t < TUNE_COUNT; t++)
    if (!tuneUnlocked(t) && tuneEarned(t)) fresh |= (uint16_t)1 << t;
  if (!fresh) return 0;
  tunes |= fresh;
  pendingSave = true;
  if (announce) {
    for (uint8_t t = 0; t < TUNE_COUNT; t++)
      if ((fresh >> t) & 1) tuneToastId = t;
    tuneToastUntil = millis() + 4000;
  }
  return fresh;
}

void Pet::listenTick() {
  if (listenDay != today()) { listenDay = today(); listenMin = 0; }
  if (listenMin >= LISTEN_DAILY_MIN) return;   // the day's share is spent
  listenMin++;
  if (listenMin % LISTEN_EVERY == 0) joy = clamp100(joy + LISTEN_JOY);
}

void Pet::begin() {
  prefs.begin("tamapoke", false);
  opened = true;
  // Zeroed BEFORE the branch below, not inside load(): getBytes() leaves its
  // destination untouched when the key is missing, and the fresh-install path
  // returns without ever calling load(). Without this a begin() after a factory
  // reset keeps the old Pokedex alive in RAM -- the firmware reboots on WIPE so
  // it never showed there, but anything calling begin() twice would see it, and
  // Party::begin() already guards the same way for the same reason.
  memset(badgesX, 0, sizeof(badgesX));
  memset(badgesHardX, 0, sizeof(badgesHardX));
  memset(dexReg, 0, sizeof(dexReg));
  memset(dexShinyReg, 0, sizeof(dexShinyReg));
  for (int i = 0; i < REGION_COUNT; i++) eggByRegion[i] = 0;
  tunes = 0; listenMin = 0; listenDay = 0;
  wildRegions = WILD_REGION_ALL_MASK;
  nextSpawnEpoch = 0; spawnEndEpoch = 0;
  wildDex = 0; wildLevel = 1; wildShiny = false;
  awayBiome = -1; retreatCount = 0;
  drainAccumFood = drainAccumEne = drainAccumJoy = restlessJoyAccum = 0;
  balls[BALL_POKE] = 5; balls[BALL_GREAT] = 0;
  balls[BALL_ULTRA] = 0; balls[BALL_MASTER] = 0;
  gymBallDay = 0; gymBallCount = 0; trBallDay = 0; hcBallDay = 0;
  pickupDay = 0; pickupCount = 0; pickupHours = 0;
  mgVarDay = 0; mgVarMask = 0;
  masterFlags = 0;
  ot[0] = 0; endedOt[0] = 0;
  raidBlessed = false; eggRaidBlessed = false; eggGolden = false;
  raidWins = 0;
  pendingPostcardKind = 0; pendingPostcardDex = 0; pendingPostcardShiny = false;
  lastMinigameBalls.clear(); lastGymBalls.clear(); lastWildBalls.clear();
  pendingBallToast.clear(); activeBallToast.clear();
  ballToastStart = 0; ballToastUntil = 0;
  if (!prefs.getBool("init", false)) {
    prefs.putBool("init", true);
    newEgg();
  } else {
    load();
  }
  checkTunes(false);   // an older save earns what it already qualifies for, quietly
  checkMasterDexMilestones(false);
  lastTick = millis();
}

void Pet::newEgg() {
  ceremony = CER_NONE;
  neglectTicks = 0;
  weight = 0;
  speciesId = -1;
  prevSpeciesId = -1;
  ot[0] = 0;
  for (int i = 0; i < REGION_COUNT; i++) eggByRegion[i] = 0;
  bool rBls = raidBlessed;
  EggOdds odds = calcEggOdds(lastEnd == CER_FAREWELL, rBls,
                             lastEnd == CER_RUNAWAY,
                             registeredCount() >= 25, careBonus());
  eggTarget = pickEggSpecies();  // uses raidBlessed before we consume it below
  eggByRegion[region % REGION_COUNT] = eggTarget;
  starterPick = (registeredCount() == 0);  // first game: the player picks a starter
  eggShiny = (random(odds.shinyDenom) == 0);
  // Consume any banked Raid Blessing (max 1 charge). On Runaway, it neutralizes
  // the curse back to Normal without granting guaranteed31/golden visuals.
  eggRaidBlessed = odds.isRaidBlessed;
  eggGolden = odds.isGolden;
  if (!starterPick) raidBlessed = false;
  // The debt lands on the creature about to hatch, and is spent doing so --
  // it is a one-day penalty, not a running total that compounds each retire.
  evoPen = retirePending ? EVO_PENALTY_LEVELS : 0;
  retirePending = false;
  eggTaps = 0;
  fullness = 80;
  joy = 80;
  energy = 80;
  hygiene = 100;
  poops = 0;
  ageMinutes = 0;
  careMistakes = 0;
  mistakeCooldown = 0;
  sleeping = false;
  frozen = false;
  awayBiome = -1;
  retreatCount = 0;
  drainAccumFood = drainAccumEne = drainAccumJoy = restlessJoyAccum = 0;
  wildDex = 0;
  save();
}

// offline progression: time passed even though it was switched off, but with
// mercy -- the bars fall with a floor at 15 (comes back hungry, not dead),
// no mistakes or runaways while away
static uint8_t dropTo(uint8_t v, uint8_t d, uint8_t fl) {
  if (v <= fl) return v;
  return (v - fl > d) ? v - d : fl;
}

void Pet::setClock(uint32_t nowEpoch) {
  lastSeenEpoch = nowEpoch;
  if (nowEpoch) save();  // persists already: a power cut does not lose the reference
}

void Pet::syncClock(uint32_t nowEpoch) {
  uint32_t seen = prefs.getUInt("seen", 0);
  lastSeenEpoch = nowEpoch;
  if (nowEpoch == 0) return;
  uint32_t mins = (seen && nowEpoch > seen) ? (nowEpoch - seen) / 60 : 0;
  if (mins < 2 || ceremony != CER_NONE || starterPick) {
    save();  // first time, no time to apply or still choosing a starter
    return;
  }
  if (mins > 14UL * 24 * 60) mins = 14UL * 24 * 60;  // cap: 2 weeks

  // If offline crossed overnight night hours while away, automatically return
  // the creature home so overnight auto-sleep never causes hostile wipes.
  if (isAway()) {
    bool crossedNight = (mins >= 24UL * 60);
    for (uint32_t m = 0; !crossedNight && m < mins; m += 30) {
      uint32_t ep = seen + m * 60;
      int h = (int)((ep / 3600) % 24);
      if (NIGHT_START < NIGHT_END ? (h >= NIGHT_START && h < NIGHT_END)
                                  : (h >= NIGHT_START || h < NIGHT_END))
        crossedNight = true;
    }
    if (crossedNight) {
      awayBiome = -1;
      drainAccumFood = drainAccumEne = drainAccumJoy = restlessJoyAccum = 0;
      wildDex = 0;
    }
  }

  for (uint32_t i = 0; i < mins; i++) {
    ageMinutes++;
    if (isEgg()) {
      if (ageMinutes >= 3) hatch();  // hatches while you are away
      continue;
    }
    if (sleeping) {  // rest: falls slowly and with a floor, same as live
      energy = clamp100(energy + 6);
      if (ageMinutes % (2 * DRAIN_EVERY) == 0) {
        fullness = dropTo(fullness, 1, 30);
        joy = dropTo(joy, 1, 35);
      }
      if (ageMinutes % (3 * DRAIN_EVERY) == 0) hygiene = dropTo(hygiene, 1, 45);
      continue;
    }
    if (i % DRAIN_EVERY) continue;   // awake needs fall at 1/DRAIN_EVERY of the old rate
    fullness = dropTo(fullness, 2, 15);
    energy = dropTo(energy, 1, 15);
    hygiene = dropTo(hygiene, 1, 15);
    joy = dropTo(joy, 1, 15);
  }
  if (!isEgg()) {
    if (!sleeping) {  // does not get dirty while sleeping
      uint8_t p = poops + mins / (240 * DRAIN_EVERY);
      poops = p > 3 ? 3 : p;
    }
    // evolution is NOT applied offline: it is left ready and the user triggers it
    // by tapping the creature on return (so they see the transformation)
  }
  Serial.printf("offline: %u min applied (lv.%u)\n", mins, level());
  save();
}

void Pet::update(uint32_t nowMs) {
  // end of ceremony: the creature leaves and a new egg remains
  if (ceremony != CER_NONE && millis() > ceremonyUntil) {
    snapshotForParty();  // hand it over BEFORE newEgg() erases everything
    newEgg();
    return;
  }
  while (nowMs - lastTick >= PET_TICK_MS) {
    lastTick += PET_TICK_MS;
    tick();
  }
}

void Pet::tick() {
  checkTunes();   // first, so a song earned during a ceremony is not held back
  if (ceremony != CER_NONE) return;  // time stops at the farewell
  if (starterPick) return;  // the game does not start until a starter is chosen: if
                            // time ran here, the egg would hatch by itself after
                            // 3 min with the rolled species and the player's
                            // choice would be lost
  if (!frozen) ageMinutes++;   // a revived companion does not age

  if (isEgg()) {
    if (ageMinutes >= 3) hatch();  // if you do not touch it, it hatches by itself after 3 min
    return;
  }

  applyAutoSleep();   // put down at 21:00 still goes to bed at 22:00


  // sleep is rest: energy recovers and needs fall MUCH
  // slower than awake and with a floor (wakes up asking for some cuddling, not at
  // zero, with no mistakes or runaways). awake: food -2/min, hyg/joy -1/min.
  // Weight is still burned and rest counts toward DEF (see defTick).
  if (sleeping) {
    uint8_t aff = currentAffinity();
    if (!isAway() || aff == AFF_NATIVE) {
      energy = clamp100(energy + 6);
      if (weight > 0 && ageMinutes % 3 == 0) weight--;
      if (ageMinutes % (2 * DRAIN_EVERY) == 0) {  // ~4x slower than awake
        fullness = dropTo(fullness, 1, 30);
        joy = dropTo(joy, 1, 35);
      }
      if (ageMinutes % (3 * DRAIN_EVERY) == 0) hygiene = dropTo(hygiene, 1, 45);
      defTick(true);  // resting is also wellbeing: it counts toward DEF
    } else if (aff == AFF_NEUTRAL) {
      // Neutral daytime sleep: +4 ENE/min capped at 80, no passive DEF gain.
      if (energy < 80) energy = (energy + 4 > 80) ? 80 : (uint8_t)(energy + 4);
      if (weight > 0 && ageMinutes % 3 == 0) weight--;
      if (ageMinutes % (2 * DRAIN_EVERY) == 0) {
        fullness = dropTo(fullness, 1, 30);
        joy = dropTo(joy, 1, 35);
      }
      if (ageMinutes % (3 * DRAIN_EVERY) == 0) hygiene = dropTo(hygiene, 1, 45);
      checkAwayRetreat();
    } else {
      // Hostile daytime "Restless Sleep": +3 ENE/min capped at 60, -0.5 JOY/min
      // (no floor so you cannot camp indefinitely), no passive DEF gain.
      if (energy < 60) energy = (energy + 3 > 60) ? 60 : (uint8_t)(energy + 3);
      if (weight > 0 && ageMinutes % 3 == 0) weight--;
      if (ageMinutes % (2 * DRAIN_EVERY) == 0) fullness = dropTo(fullness, 1, 30);
      if (ageMinutes % (3 * DRAIN_EVERY) == 0) hygiene = dropTo(hygiene, 1, 45);
      if (++restlessJoyAccum >= 2) {
        restlessJoyAccum = 0;
        if (joy > 0) joy--;
      }
      checkAwayRetreat();
    }
    checkMedals();  // can still cross a level by age while asleep
    if (++ticksSinceSave >= 5) pendingSave = true;
    return;
  }

  if (ageMinutes % MINUTES_PER_LEVEL == 0) sfxPlay(SFX_LEVEL);  // levelled up (awake)

  // the needs drain once every DRAIN_EVERY ticks; weight, DEF and the checks
  // below keep their own per-tick pace
  uint8_t aff = currentAffinity();
  bool drainNow = (++drainPhase % DRAIN_EVERY) == 0;
  if (drainNow) {
    if (!isAway() || aff == AFF_NATIVE) {
      fullness = clamp100(fullness - 2);
      energy = clamp100(energy - 1);
    } else if (aff == AFF_NEUTRAL) {
      // Neutral away: 1.25x FOOD (2.5/step = 10/4), 1.5x ENE (1.5/step = 6/4)
      drainAccumFood += 10;
      uint8_t df = drainAccumFood / 4; drainAccumFood %= 4;
      fullness = clamp100(fullness - df);
      drainAccumEne += 6;
      uint8_t de = drainAccumEne / 4; drainAccumEne %= 4;
      energy = clamp100(energy - de);
    } else {
      // Hostile away: 1.5x FOOD (3.0 = 12/4), 2.0x ENE (2.0 = 8/4)
      // Graveyard Spooked: 1.0x FOOD (2.0 = 8/4), 1.25x ENE (1.25 = 5/4)
      bool spooked = (activeBiome() == BIOME_GRAVEYARD);
      drainAccumFood += spooked ? 8 : 12;
      uint8_t df = drainAccumFood / 4; drainAccumFood %= 4;
      fullness = clamp100(fullness - df);
      drainAccumEne += spooked ? 5 : 8;
      uint8_t de = drainAccumEne / 4; drainAccumEne %= 4;
      energy = clamp100(energy - de);
    }
    if (fullness > 40 && poops < 3 && random(100) < 15) poops++;

    hygiene = clamp100(hygiene - 1 - 4 * poops);
    // overweight makes it lazy: energy falls twice as fast
    if (weight > 50) energy = clamp100(energy - 1);
  }
  if (weight > 0 && ageMinutes % 3 == 0) weight--;

  if (!isAway() || aff == AFF_NATIVE) defTick(false);  // no passive DEF away in Neutral/Hostile
  if (musicOn) listenTick();   // awake only: the sleeping branch returned above

  if (drainNow) {
    int dJoy = -1;
    if (isAway() && aff == AFF_HOSTILE) {
      // Hostile away: 2.0x JOY (8/4); Graveyard Spooked: 2.5x JOY (10/4)
      bool spooked = (activeBiome() == BIOME_GRAVEYARD);
      drainAccumJoy += spooked ? 10 : 8;
      uint8_t dj = drainAccumJoy / 4; drainAccumJoy %= 4;
      dJoy = -(int)dj;
    }
    if (fullness < 30) dJoy -= 2;
    if (hygiene < 30) dJoy -= 2;
    joy = clamp100(joy + dJoy);
  }

  // Retreat check: any stat <= 10 while away in Neutral or Hostile biome
  // applies a care slip-up, retreats Home, and adds a strike (up to 3).
  if (mistakeCooldown > 0) mistakeCooldown--;
  if (!checkAwayRetreat()) {
    // Mistake: leaving a stat in the gutter counts as a care
    // error (with a cooldown so the same mistake is not counted every minute)
    if (lowestStat() <= 10 && mistakeCooldown == 0) {
      careMistakes++;
      mistakeCooldown = 60;
      if (bond > 1) bond--;  // the mistake cools the bond, but without wrecking it:
                             // at -3 every 30 min far more was lost than could be
                             // gained in a whole day and the bond got stuck
    }
  }

  checkMedals();  // the user triggers evolution (canEvolveNow + tap), not the tick
  checkLearnGates();

  // total neglect: with EVERYTHING at zero for 3 hours it becomes ready to run away;
  // it does NOT leave by itself, the user triggers it with the button (sad ending, witnessed)
  if (inTotalNeglect()) {
    if (neglectTicks < RUNAWAY_TICKS) neglectTicks++;
  } else {
    neglectTicks = 0;  // a single care saves it
  }

  // full cycle (final form + 7 days): the farewell does NOT fire by itself; it becomes
  // ready (canFarewellNow) and the user triggers it with the button, so they see it

  // periodic autosave: do NOT write to flash here (runs inside the loop,
  // while animating); only mark it and let the loop flush it when dimming
  if (++ticksSinceSave >= 5) pendingSave = true;
}

// Copies the creature into endedMon so it can be offered a party slot, since
// newEgg() is about to wipe every field. Only the two endings the player CHOSE
// qualify: a runaway ran off after an hour of total neglect, and letting it
// come back on the team would remove the cost from the one ending that has any.
// Brings a banked creature back as the live pet, frozen.
void Pet::reviveFrom(const PartyMon &m, const char *monOt) {
  if (m.empty()) return;
  ceremony = CER_NONE;
  neglectTicks = 0;
  speciesId = m.dex;
  prevSpeciesId = -1;
  eggTaps = 0;
  starterPick = false;
  eggRaidBlessed = false;
  eggGolden = false;
  shiny = m.shiny != 0;
  ivAtk = m.ivAtk; ivDef = m.ivDef; ivSpe = m.ivSpe; ivHp = m.ivHp;
  trAtk = m.trAtk; trDef = m.trDef; trSpe = m.trSpe;
  for (int i = 0; i < MOVE_SLOTS; i++) moves[i] = m.moves[i];
  // its banked level expressed as an age, so level() needs no special case
  ageMinutes = (uint32_t)(m.level ? m.level - 1 : 0) * MINUTES_PER_LEVEL;
  lastLearnLevel = level();     // do not replay every gate it already passed
  learnQCount = 0;
  medals = m.medals & ~MON_FLAG_WILD_UNTRAINED;
  careMistakes = 0;
  mistakeCooldown = 0;
  sleeping = false;
  awayBiome = -1;
  retreatCount = 0;
  drainAccumFood = drainAccumEne = drainAccumJoy = restlessJoyAccum = 0;
  bond = 0;
  bondToday = 0;
  berryKnown = false;
  weight = 0;
  fullness = joy = energy = 80;
  hygiene = 100;
  poops = 0;
  frozen = true;
  strncpy(nick, m.nick, sizeof(nick) - 1);
  nick[sizeof(nick) - 1] = 0;
  if (monOt && monOt[0]) {
    strncpy(ot, monOt, sizeof(ot) - 1);
    ot[sizeof(ot) - 1] = 0;
  } else {
    ot[0] = 0;
  }
  registerSpecies(speciesId);
  save();
}

void Pet::snapshotForParty() {
  endedKind = CER_NONE;
  endedOt[0] = 0;
  if (isEgg()) return;
  if (ceremony != CER_FAREWELL && ceremony != CER_RELEASE) return;
  // An EARLY retire gives the creature up for good -- it is not banked at all.
  // Retiring one that has EARNED its farewell still banks it, because that is
  // simply the farewell reached by another button. retirePending is still set
  // here: update() snapshots before newEgg() spends it, and that ordering is
  // what this depends on, so retire_test drives the real update() rather than
  // calling the two halves by hand.
  if (retireIsEarly()) return;
  endedMon = PartyMon();
  endedMon.dex = speciesId;
  endedMon.level = level();
  endedMon.medals = medals & ~MON_FLAG_WILD_UNTRAINED;
  endedMon.ivAtk = ivAtk;
  endedMon.ivDef = ivDef;
  endedMon.ivSpe = ivSpe;
  endedMon.ivHp = ivHp;
  endedMon.trAtk = trAtk;
  endedMon.trDef = trDef;
  endedMon.trSpe = trSpe;
  endedMon.shiny = shiny ? 1 : 0;
  for (int i = 0; i < MOVE_SLOTS; i++) endedMon.moves[i] = moves[i];  // frozen too
  strncpy(endedMon.nick, nick, sizeof(endedMon.nick) - 1);
  endedMon.nick[sizeof(endedMon.nick) - 1] = 0;
  strncpy(endedOt, ot, sizeof(endedOt) - 1);
  endedOt[sizeof(endedOt) - 1] = 0;
  endedKind = ceremony;
}

// flushes the pending periodic save (the loop calls it at a moment with no
// animation so the stall of the flash write is not visible)
void Pet::saveNow() { save(); }

void Pet::flushSave() {
  if (pendingSave) save();
}

// Calm forges defence: every hour of wellbeing (resting, or awake
// with everything >= 40) gives +1 DEF, up to the ceiling the IV allows.
//
// It used to ask for 12 h IN A ROW and ANY slip reset the counter to zero, besides
// not counting sleep. Simulating a whole life (3 days) that gave 1 point to the
// theoretically perfect player (one acting every minute for 72 h) and 0 to
// everyone else, including one who tends it every 15 min: food falls 2/min,
// so whoever does not check on the creature every half hour is ALWAYS below
// 40 and the counter never started. DEF was, in practice, untrainable.
// Now it accumulates instead of resetting: a mistake costs the bad minutes, not
// all the progress.
void Pet::defTick(bool resting) {
  if (!resting && lowestStat() < 40) return;
  if (++goodTicks < DEF_TRAIN_TICKS) return;
  goodTicks = 0;
  if (trDef < trMaxDef()) trDef++;
  // Wellbeing Pickup: every 3 hours of healthy care yields +1 Poke Ball (max 4/day).
  if (++pickupHours >= PICKUP_HOURS_PER_BALL) {
    pickupHours = 0;
    uint32_t d = today() ? today() : 1;
    if (pickupDay != d) {
      pickupDay = d;
      pickupCount = 0;
    }
    if (pickupCount < PICKUP_DAILY_CAP) {
      if (addBalls(BALL_POKE, 1, true) > 0) {
        pickupCount++;
        pendingSave = true;
      }
    }
  }
}

static const SplitEvo *findSplitEvo(int16_t dex) {
  for (uint8_t i = 0; i < SPLIT_EVO_COUNT; i++)
    if (SPLIT_EVO_TBL[i].from == dex) return &SPLIT_EVO_TBL[i];
  return nullptr;
}

uint8_t Pet::evoOptions(int16_t dex, int16_t *out, uint8_t maxOut) const {
  if (dex < 1 || dex > DEX_COUNT || !out || !maxOut) return 0;
  const SplitEvo *sp = findSplitEvo(dex);
  if (sp) {
    uint8_t n = 0;
    for (uint8_t i = 0; i < sp->count && n < maxOut; i++) {
      int16_t b = sp->to[i];
      if (b < 1 || b > DEX_COUNT) continue;
      if (!speciesHasArt(b)) continue;
      if (!regionAvailable(regionOfDex(b))) continue;
      out[n++] = b;
    }
    return n;
  }
  int16_t ev = DEX_TBL[dex].evolvesTo;
  if (ev >= 1 && ev <= DEX_COUNT) {
    out[0] = ev;
    return 1;
  }
  return 0;
}

static bool lineHasUnregRec(const Pet *p, int16_t cur, int depth) {
  if (cur < 1 || cur > DEX_COUNT || depth >= 6) return false;
  if (!p->isRegistered(cur)) return true;
  int16_t opts[SPLIT_EVO_MAX];
  uint8_t n = p->evoOptions(cur, opts, SPLIT_EVO_MAX);
  for (uint8_t i = 0; i < n; i++)
    if (lineHasUnregRec(p, opts[i], depth + 1)) return true;
  return false;
}

// are there unregistered members left in this base's evolutionary line?
bool Pet::lineHasUnregistered(int16_t base) const {
  return lineHasUnregRec(this, base, 0);
}

uint8_t Pet::eeveeOptions(int16_t *out) const {
  return evoOptions(DEX_EEVEE, out, EEVEE_EVO_COUNT);
}

uint8_t eggRarityFor(int16_t dex) {
  if (dex < 1 || dex > DEX_COUNT) return R_COMUN;
  switch (dex) {
    // Promoted Kanto Starters (3) + remaining Gen 2/3 Babies (7) -> Rare egg pool
    case 1: case 4: case 7:
    case 172: case 173: case 174: case 175: case 236: case 298: case 360:
      return R_RARO;
    default:
      return DEX_TBL[dex].rarity;
  }
}

uint8_t Pet::eggRarity() const {
  return (eggTarget >= 1 && eggTarget <= DEX_COUNT) ? eggRarityFor(eggTarget) : R_COMUN;
}

// picks the egg's species: rarity roll (improved by a full
// farewell, penalised by a runaway) and a bias toward incomplete lines
// Room for the candidate list. A whole rarity tier of a 386-species dex is far
// more than the 80 the Kanto-only build needed.
#define CAND_MAX 260

uint16_t gRegionArt = 0xFFFF;   // everything, until the SD narrows it

bool regionAvailable(uint8_t r) {
  if (r >= REGION_COUNT) return false;
  if (r == REGION_ALL) {                       // the mixed pool: any pack will do
    for (uint8_t i = 0; i < REGION_COUNT; i++)
      if (i != REGION_ALL && (gRegionArt & (uint16_t)(1u << i))) return true;
    return false;
  }
  return (gRegionArt & (uint16_t)(1u << r)) != 0;
}

uint8_t regionOfDex(int16_t d) {
  for (uint8_t i = 0; i < REGION_COUNT; i++) {
    if (i == REGION_ALL) continue;
    if (d >= REGIONS[i].lo && d <= REGIONS[i].hi) return i;
  }
  return REGION_ALL;
}

uint8_t nextAvailableRegion(uint8_t from) {
  for (uint8_t i = 1; i <= REGION_COUNT; i++) {
    uint8_t r = (uint8_t)((from + i) % REGION_COUNT);
    if (regionAvailable(r)) return r;
  }
  return from;                      // nothing available anywhere: stay put
}

// The region to actually hatch from. Normally the player's own, but a card can
// be swapped under a save: rather than rewrite their choice (which would lose
// it silently the moment they put the right card back), the CHOICE is kept and
// only the roll falls through to somewhere playable.
static uint8_t eggRegionFallback(uint8_t want) {
  if (regionAvailable(want)) return want;
  for (uint8_t i = 0; i < REGION_COUNT; i++)
    if (i != REGION_ALL && regionAvailable(i)) return i;
  return want;                      // no art anywhere: behave as we always did
}

EggOdds calcEggOdds(bool farewellBlessed, bool raidBlessed, bool runawayCursed,
                    bool dexGe25, int careBonus) {
  EggOdds o;
  if (careBonus < 0) careBonus = 0;
  // Runaway curse without Raid Blessing: common only, standard shiny odds.
  if (runawayCursed && !raidBlessed) {
    o.legTenths = 0;
    o.rareTenths = 0;
    int sb = 48 - careBonus;
    o.shinyDenom = sb < 8 ? 8 : sb;
    o.guaranteed31 = false;
    o.isGolden = false;
    o.isRaidBlessed = false;
    return o;
  }
  // Runaway curse WITH Raid Blessing: neutralizes curse back to Normal egg
  // (no guaranteed 31 IV, no golden shimmer).
  bool effectiveRaid = raidBlessed && !runawayCursed;
  bool effectiveFarewell = farewellBlessed && !runawayCursed;

  int legBase = 30;
  int rareBase = 270;
  int shinyBase = 48;
  if (effectiveFarewell && effectiveRaid) {
    // Golden Egg (Farewell + Raid Stacked): 35.0% Leg, 60.0% Rare, 5.0% Common, 1/16 Shiny, +1 31 IV
    legBase = 350;
    rareBase = 600;
    shinyBase = 16;
    o.guaranteed31 = true;
    o.isGolden = true;
    o.isRaidBlessed = true;
  } else if (effectiveFarewell) {
    // Farewell Blessed (Lv 73): 10.0% Leg, 45.0% Rare, 45.0% Common, 1/24 Shiny
    legBase = 100;
    rareBase = 450;
    shinyBase = 24;
  } else if (effectiveRaid) {
    // Raid Blessed Alone: 20.0% Leg, 70.0% Rare, 10.0% Common, 1/36 Shiny, +1 31 IV
    legBase = 200;
    rareBase = 700;
    shinyBase = 36;
    o.guaranteed31 = true;
    o.isRaidBlessed = true;
  }

  int leg = 0;
  int rare = 0;
  if (dexGe25) {
    leg = legBase + (careBonus / 3) * 10;
    rare = rareBase + careBonus * 10;
  } else {
    leg = 0;
    // Under 25 dex (Legendaries still locked): redirect locked Legendary odds
    // directly into Rare for Raid Blessed Alone (90/10) and Golden Eggs (95/5).
    // Normal and Farewell-Only keep their existing < 25 dex behavior.
    rare = (effectiveRaid ? (rareBase + legBase) : rareBase) + careBonus * 10;
  }
  if (leg > 1000) leg = 1000;
  if (leg + rare > 1000) rare = 1000 - leg;
  int sb = shinyBase - careBonus;
  o.legTenths = leg;
  o.rareTenths = rare;
  o.shinyDenom = sb < 8 ? 8 : sb;
  return o;
}

int16_t Pet::pickEggSpecies() {
  const uint8_t use = eggRegionFallback(region % REGION_COUNT);
  const RegionInfo &rg = REGIONS[use];
  // first game: classic starter -- from the chosen region, so a Johto run
  // starts with a Johto starter rather than a Kanto one
  if (registeredCount() == 0) {
    return rg.starters[random(rg.starterCount)];
  }

  EggOdds odds = calcEggOdds(lastEnd == CER_FAREWELL, raidBlessed,
                             lastEnd == CER_RUNAWAY,
                             registeredCount() >= 25, careBonus());
  uint8_t tier = R_COMUN;
  int r = random(1000);
  if (r < odds.legTenths) tier = R_LEGENDARIO;
  else if (r < odds.legTenths + odds.rareTenths) tier = R_RARO;

  // candidates of the tier with an incomplete line; if none, drop a tier;
  // if the tier's pokedex is complete, any of the tier will do
  for (int pass = 0; pass < 2; pass++) {
    for (int t = tier; t >= R_COMUN; t--) {
      int16_t cand[CAND_MAX];
      int n = 0;
      for (int16_t d = rg.lo; d <= rg.hi && n < CAND_MAX; d++) {
        if (eggRarityFor(d) != t) continue;
        if (pass == 0 && !lineHasUnregistered(d)) continue;
        // ALL spans every region, so filter per species: a missing Sinnoh pack
        // must not put a Sinnoh creature in a mixed egg.
        if (!regionAvailable(regionOfDex(d))) continue;
        // And a species with no art ANYWHERE never hatches, pack or no pack --
        // it would be a creature that can only ever draw as a number. It keeps
        // its dex slot; it is simply not something an egg can contain.
        if (!speciesHasArt(d)) continue;
        cand[n++] = d;
      }
      if (n > 0) return cand[random(n)];
    }
  }
  return rg.starters[random(rg.starterCount)];  // unreachable, just in case
}

// Rolls a species of a GIVEN tier inside a region. Used when the player changes
// region while an egg is waiting: the rarity they were granted is kept and only
// the region changes, so switching cannot be farmed for a legendary.
int16_t Pet::rollInRegion(uint8_t r, uint8_t tier) {
  const RegionInfo &rg = REGIONS[eggRegionFallback(r % REGION_COUNT)];
  for (int t = tier; t >= R_COMUN; t--) {
    int16_t cand[CAND_MAX];
    int n = 0;
    for (int16_t d = rg.lo; d <= rg.hi && n < CAND_MAX; d++)
      if (eggRarityFor(d) == t && regionAvailable(regionOfDex(d)) &&
          speciesHasArt(d)) cand[n++] = d;
    if (n) return cand[random(n)];
  }
  return rg.starters[0];      // a region with nothing in it cannot happen
}

// Changing region swaps the WAITING egg to that region's creature.
//
// Without this the setting would look broken: you would pick Johto and still
// hatch a Rattata, because the species is rolled when the egg appears and not
// when it cracks. Two rules stop it becoming a re-roll button:
//
//   1. The rarity tier is kept. Only which species of that tier changes, so
//      toggling can never be farmed for a legendary.
//   2. Each region's answer is REMEMBERED for this egg. Switching back shows
//      the same creature again, so there is nothing to gain by flipping.
//
// A hatched creature is untouched -- this only ever moves an egg.
void Pet::setRegion(uint8_t r) {
  r %= REGION_COUNT;
  // The sprite pack is a real gate, not a hint: without it the region is not
  // selectable at all. The chooser still SHOWS it, greyed and with a reason --
  // hiding it outright is how Johto and Hoenn once came to look absent when
  // they were built and reachable all along.
  if (!regionAvailable(r)) return;
  if (r == region) return;
  uint8_t old = region;
  region = r;
  if (isEgg() && eggTarget >= 1) {
    if (old < REGION_COUNT) eggByRegion[old] = eggTarget;
    int16_t known = eggByRegion[r];
    eggTarget = known >= 1 ? known : rollInRegion(r, eggRarity());
    eggByRegion[r] = eggTarget;
  }
  save();
}

void Pet::registerSpecies(int16_t dex) {
  if (dex < 1 || dex > DEX_COUNT) return;
  dexReg[(dex - 1) >> 3] |= (1 << ((dex - 1) & 7));
  if (shiny) dexShinyReg[(dex - 1) >> 3] |= (1 << ((dex - 1) & 7));
  checkMasterDexMilestones(true);
}

void Pet::registerWildSpecies(int16_t dex, bool isShiny) {
  if (dex < 1 || dex > DEX_COUNT) return;
  dexReg[(dex - 1) >> 3] |= (1 << ((dex - 1) & 7));
  if (isShiny) dexShinyReg[(dex - 1) >> 3] |= (1 << ((dex - 1) & 7));
  checkMasterDexMilestones(true);
  checkTunes(true);
}

// streak and bond improve the egg roll (0..~14)
int Pet::careBonus() const {
  int s = streak > 30 ? 30 : streak;
  return s / 3 + bond / 25;
}

// first care of the day: advances the streak and strengthens the bond
void Pet::registerCare() {
  if (isEgg() || ceremony != CER_NONE) return;
  uint32_t d = today();
  if (d == 0 || d == lastCareDay) return;  // no clock, or already counted today
  if (lastCareDay == 0 || d == lastCareDay + 1) {
    streak++;
  } else {
    streak = 1;        // there was a gap of days
    lastMilestone = 0;
  }
  lastCareDay = d;
  bondToday = 0;
  if (streak > bestStreak) bestStreak = streak;
  bond = clamp100(bond + 4);
  uint16_t ms = (streak >= 100) ? 100 : (streak >= 30) ? 30
              : (streak >= 7)   ? 7   : (streak >= 3)  ? 3 : 0;
  if (ms > lastMilestone) {
    lastMilestone = ms;
    milestoneUntil = millis() + 4500;
  }
  // Poke Ball economy: +4 Poke Balls on daily first care, +2 Ultra Balls on
  // 7-day streak milestones, and one-time +1 Master Ball on 30-day streak.
  addBalls(BALL_POKE, 4, true);
  if (streak > 0 && (streak % 7) == 0) addBalls(BALL_ULTRA, 2, true);
  if (streak >= 30 && !(masterFlags & (1u << 7))) {
    masterFlags |= (1u << 7);
    addBalls(BALL_MASTER, 1, true);
  }
  checkMedals();
  save();
}

void Pet::addBond(uint8_t amt) {
  if (bondToday >= 20) return;  // daily cap: bond cannot be farmed
  bond = clamp100(bond + amt);
  bondToday += amt;
}

void Pet::checkMedals() {
  if (isEgg()) return;
  uint16_t before = medals;
  if (level() >= 10) medals |= MED_LV10;
  if (level() >= 25) medals |= MED_LV25;
  if (level() >= 50) medals |= MED_LV50;
  if (berryKnown) medals |= MED_BERRY;
  if (streak >= 7) medals |= MED_STREAK7;
  if (bond >= 100) medals |= MED_BOND;
  if (DEX_TBL[speciesId].evolvesTo == 0) medals |= MED_FINAL;
  if (weight == 0 && level() >= 5 && careMistakes == 0) medals |= MED_FIT;
  uint16_t gained = medals & ~before;
  if (gained) {
    uint8_t nNew = 0;
    for (uint16_t m = gained; m; m &= (m - 1)) { totalMedals++; nNew++; }
    newMedal = gained;
    medalUntil = millis() + 4000;
    // +2 Poke Balls for each newly earned per-pet medal.
    addBalls(BALL_POKE, (uint8_t)(nNew * 2), true);
    if (!sleeping) sfxPlay(SFX_MEDAL);
    save();
  }
}

void Pet::rename(const char *name) {
  strncpy(nick, name, sizeof(nick) - 1);
  nick[sizeof(nick) - 1] = 0;
  save();
}

// The IV contribution (IV x level / 100) is exactly that of the 3rd generation
// games onward: a perfect IV is worth +31 at level 100. The rest of
// the formula is TamaPoke's (flat base + level) and not the games': with
// the canonical x level/100 on the base, a newborn creature would show
// single-digit stats, which on a pet screen looks like an error.
static uint16_t calcStat(uint8_t base, uint8_t iv, uint8_t lvl, uint8_t tr) {
  return (uint16_t)base + lvl + (uint16_t)iv * lvl / 100 + tr;
}

uint16_t Pet::atkStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bAtk, ivAtk, level(), trAtk);
}
uint16_t Pet::defStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bDef, ivDef, level(), trDef);
}
uint16_t Pet::speStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bSpe, ivSpe, level(), trSpe);
}
// vitality is not trained (nothing raises it), so it carries a fixed +10
// instead of training, like the +Level+10 of HP in the games
uint16_t Pet::vitStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bHp, ivHp, level(), 10);
}
// Special reuses the physical IV and training against the species' special base
// stat, which is what keeps Alakazam (50 Atk / 135 SpA) a real attacker without
// adding IVs or migrating saves.
uint16_t Pet::spaStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bSpA, ivAtk, level(), trAtk);
}
uint16_t Pet::spdStat() const {
  return isEgg() ? 0 : calcStat(DEX_TBL[speciesId].bSpD, ivDef, level(), trDef);
}

// ---------- moves ----------

uint8_t Pet::moveCount() const {
  uint8_t n = 0;
  for (int i = 0; i < MOVE_SLOTS; i++)
    if (moves[i]) n++;
  return n;
}

bool Pet::knowsMove(uint8_t mv) const {
  if (!mv) return false;
  for (int i = 0; i < MOVE_SLOTS; i++)
    if (moves[i] == mv) return true;
  return false;
}

// Picks a sensible default set, best first.
//
// NOT "the newest four": 1907 of the 2281 learnset entries sit at level 0 and
// another 237 at level 1, so for most species level orders nothing and taking
// the last four in table order is arbitrary -- it handed a level 100 Charizard
// GROWL and LEER. So score instead: attacks over status, stronger over weaker,
// STAB ahead of equal power, and a bonus for the handful of moves that really
// are gated behind a level, since those are meant to be upgrades.
// TMs unlock at one level, for everything.
//
// This replaced a power/2 curve, which was impossible for a player to predict
// (SURF at 45, ROCK SLIDE at 37) and dribbled unlocks out one at a time so none
// of them felt like anything. A single number is explainable in one sentence and
// lands on a seam the game already has: the first five leaders sit at 14-43, so
// you fight the early ladder on what your species actually learns, and TMs
// arrive as you enter the back half. A creature retires at 73 and caps at 100.
//
// It only works because dex_moves.py now carries the cheap early attacks --
// SCRATCH, PECK, POISON STING, BUBBLE and the rest. Without those, gating TMs
// this hard would leave young creatures with nothing at all, which is exactly
// what the power/2 version was papering over.
#define TM_LEVEL 40

static uint8_t tmLevelFor(const MoveEntry &m) {
  (void)m;
  return TM_LEVEL;
}

// THE single answer, used by relearnFromLevel(), by the STAB fallback and by
// the move picker in the sketch. Three call sites once had three opinions.
uint8_t moveUnlockLevel(int16_t dex, uint8_t idx) {
  uint8_t at = learnLevel(dex, idx);
  if (at > 0) return at;                 // a real level-up move
  uint8_t mv = learnMove(dex, idx);
  if (!mv || mv >= MOVE_COUNT) return 255;
  return tmLevelFor(MOVE_TBL[mv]);       // a TM: no natural level, so the gate
}

void Pet::relearnFromLevel() {
  for (int i = 0; i < MOVE_SLOTS; i++) moves[i] = 0;
  if (isEgg()) return;
  const DexEntry &d = DEX_TBL[speciesId];
  uint8_t lvl = level(), n = learnCount(speciesId);
  int16_t score[MOVE_SLOTS] = { 0, 0, 0, 0 };
  // Two passes. Level-up moves (level >= 1) are what a creature grows into, so
  // they fill the set first; TMs (level 0, no gate) only top up the slots left
  // over. Without this a just-hatched pet opens with FIRE BLAST and SOLAR BEAM,
  // because every TM is legal at level 1.
  for (int pass = 0; pass < 2; pass++) {
  bool tmPass = (pass == 1);
  for (uint8_t i = 0; i < n; i++) {
    uint8_t at = learnLevel(speciesId, i);
    if (at > lvl) continue;
    if (tmPass != (at == 0)) continue;
    uint8_t mv = learnMove(speciesId, i);
    if (!mv || mv >= MOVE_COUNT || knowsMove(mv)) continue;
    const MoveEntry &m = MOVE_TBL[mv];
    // A TM carries no level requirement in the data, which is true of the games
    // but wrong here: with only one or two level-up moves early on, the spare
    // slots were filled with the strongest TMs in the table and a NEWBORN opened
    // with SURF, BLIZZARD and OUTRAGE. That, not the damage formula, is why a
    // level 1 Squirtle could beat Brock.
    //
    // So a TM is gated by its own power: roughly power/2, which puts the 40s
    // around level 20 and the 110s out past 50 where a creature is genuinely
    // built. Level-up moves are untouched -- they already have real gates.
    if (tmPass && lvl < tmLevelFor(m)) continue;
    int16_t sc = (m.cat == MC_STATUS) ? 10 : (int16_t)m.power + 20;
    // STAB outweighs raw power, or every species defaults to the same two
    // generic sledgehammers and the roster loses its identity.
    if (m.cat != MC_STATUS && (m.type == d.type1 || m.type == d.type2)) sc += 40;
    if (m.effect == EF_RECHARGE) sc -= 35;   // a free turn for the opponent
    if (m.effect == EF_RECOIL) sc -= 20;
    sc += at;
    if (sc < 1) sc = 1;
    int slot = -1;
    for (int s = 0; s < MOVE_SLOTS; s++)
      if (sc > score[s]) { slot = s; break; }
    if (slot < 0) continue;
    for (int s = MOVE_SLOTS - 1; s > slot; s--) {
      score[s] = score[s - 1];
      moves[s] = moves[s - 1];
    }
    score[slot] = sc;
    moves[slot] = mv;
  }
  if (moveCount() >= MOVE_SLOTS) break;   // level-up moves already filled it
  }
  // Guarantee one same-type move. Machamp's only Fighting options are weak or
  // recoil-laden, so pure scoring left it with four generic attacks and nothing
  // that reads as a Machamp. If the set came out with no STAB, the weakest slot
  // gives way to the best same-type attack the species can actually learn.
  for (int i = 0; i < MOVE_SLOTS; i++) {
    if (!moves[i]) continue;
    const MoveEntry &m = MOVE_TBL[moves[i]];
    if (m.cat != MC_STATUS && (m.type == d.type1 || m.type == d.type2)) return;
  }
  uint8_t best = 0;
  int16_t bestSc = 0;
  for (uint8_t i = 0; i < n; i++) {
    uint8_t at = learnLevel(speciesId, i);
    if (at > lvl) continue;
    uint8_t mv = learnMove(speciesId, i);
    if (!mv || mv >= MOVE_COUNT) continue;
    const MoveEntry &m = MOVE_TBL[mv];
    if (m.cat == MC_STATUS || (m.type != d.type1 && m.type != d.type2)) continue;
    // The same TM gate as above. This fallback used to ignore it, which is how
    // a level 1 Squirtle ended up holding SURF: it had no Water move, so the
    // guarantee reached past every check and handed it the best one in the
    // table. A creature with no STAB it can legally use simply has none yet.
    if (at == 0 && lvl < tmLevelFor(m)) continue;
    int16_t sc = (int16_t)m.power;
    if (m.effect == EF_RECHARGE) sc -= 35;
    if (m.effect == EF_RECOIL) sc -= 20;
    if (sc > bestSc) { bestSc = sc; best = mv; }
  }
  if (best) moves[MOVE_SLOTS - 1] = best;
}

// Queues every level-up move unlocked since the last check. A free slot is
// filled silently -- the games do not ask when there is room either -- and only
// a full moveset produces an offer the player has to answer.
void Pet::checkLearnGates() {
  if (isEgg() || ceremony != CER_NONE) return;
  uint8_t lvl = level();
  if (lvl <= lastLearnLevel) return;
  uint8_t n = learnCount(speciesId);
  for (uint8_t i = 0; i < n; i++) {
    uint8_t at = learnLevel(speciesId, i);
    if (at == 0 || at <= lastLearnLevel || at > lvl) continue;  // 0 = TM, no gate
    uint8_t mv = learnMove(speciesId, i);
    if (!mv || mv >= MOVE_COUNT || knowsMove(mv)) continue;
    int freeSlot = -1;
    for (int s = 0; s < MOVE_SLOTS; s++)
      if (!moves[s]) { freeSlot = s; break; }
    if (freeSlot >= 0) { moves[freeSlot] = mv; continue; }
    if (learnQCount >= sizeof(learnQueue)) continue;
    bool dup = false;
    for (uint8_t q = 0; q < learnQCount; q++)
      if (learnQueue[q] == mv) dup = true;
    if (!dup) learnQueue[learnQCount++] = mv;
  }
  lastLearnLevel = lvl;
  pendingSave = true;
}

static void popLearn(uint8_t *q, uint8_t &n) {
  if (!n) return;
  for (uint8_t i = 0; i + 1 < n; i++) q[i] = q[i + 1];
  q[--n] = 0;
}

void Pet::acceptLearn(uint8_t slot) {
  if (!learnQCount || slot >= MOVE_SLOTS) return;
  moves[slot] = learnQueue[0];
  popLearn(learnQueue, learnQCount);
  save();
}

void Pet::declineLearn() {
  popLearn(learnQueue, learnQCount);
  save();
}

uint8_t Pet::pendingLearnables(uint8_t *out, uint8_t max) const {
  if (isEgg() || !out || !max) return 0;
  uint8_t lvl = level(), n = learnCount(speciesId), w = 0;
  for (uint8_t i = 0; i < n && w < max; i++) {
    if (learnLevel(speciesId, i) > lvl) break;
    uint8_t mv = learnMove(speciesId, i);
    if (knowsMove(mv)) continue;
    bool dup = false;                     // do not offer the same move twice
    for (uint8_t j = 0; j < w; j++)
      if (out[j] == mv) { dup = true; break; }
    if (!dup) out[w++] = mv;
  }
  return w;
}

// IV roll: 8-31. The floor at 8 is deliberate -- in the games a 0 is
// possible because you can breed hundreds of eggs, here each raising lasts 3 days
// and a throwaway individual would be a disproportionate punishment. The streak and
// bond of the PREVIOUS creature push the roll: caring well improves the litter.
uint8_t Pet::rollIV(int bonus) const {
  int v = 8 + (int)random(24) + bonus / 2;  // bonus 0..14 -> +0..7
  return (uint8_t)(v > 31 ? 31 : v);
}

// Saves with the old genes system (90-110%): converted to the range of the
// IV rolled today (8-31) so nobody loses out with the
// update. gene 0 = previous pet, genes included.
uint8_t Pet::ivFromGene(uint8_t gene) const {
  if (gene == 0) return rollIV(0);
  if (gene < 90) gene = 90;
  if (gene > 110) gene = 110;
  return 8 + (uint8_t)(((uint16_t)(gene - 90) * 23) / 20);
}

void Pet::rollIVs() {
  int bonus = careBonus();
  ivAtk = rollIV(bonus);
  ivDef = rollIV(bonus);
  ivSpe = rollIV(bonus);
  ivHp = rollIV(bonus);
  // legendaries are born with 3 of 4 perfect IVs, as in the games
  if (speciesId >= 1 && speciesId <= DEX_COUNT && DEX_TBL[speciesId].rarity == R_LEGENDARIO) {
    uint8_t *p[4] = { &ivAtk, &ivDef, &ivSpe, &ivHp };
    for (int k = 3; k > 0; k--) {  // shuffle to choose which 3
      int j = random(k + 1);
      uint8_t *t = p[k]; p[k] = p[j]; p[j] = t;
    }
    for (int k = 0; k < 3; k++) *p[k] = 31;
  }
  // in the 2nd generation shiny WAS a specific DV pattern: a shiny was never
  // mediocre. Here it translates to a floor of 20 on every IV.
  if (shiny) {
    if (ivAtk < 20) ivAtk = 20;
    if (ivDef < 20) ivDef = 20;
    if (ivSpe < 20) ivSpe = 20;
    if (ivHp < 20) ivHp = 20;
  }
}

uint16_t Pet::registeredCount() const {
  uint16_t n = 0;
  for (int i = 1; i <= DEX_COUNT; i++)
    if (isRegistered(i)) n++;
  return n;
}

// final form that has completed its cycle (7 days): ready to say goodbye. The
// farewell is triggered by the user with the button (it does not fire by itself, so they see it)
bool Pet::canFarewellNow() const {
  if (frozen) return false;     // a companion cannot be lost; that is the point
  return !isEgg() && !sleeping && ceremony == CER_NONE &&
         DEX_TBL[speciesId].evolvesTo == 0 && ageMinutes >= FAREWELL_AGE_MIN;
}

// total neglect for 1h: ready to run away. The user triggers it with the
// button (sad ending); caring for it for a single tick saves it (neglectTicks resets)
bool Pet::canRunawayNow() const {
  if (frozen) return false;
  // inTotalNeglect() as well as the counter, and NOT just the counter. The
  // sleeping branch of tick() returns before the neglect block, so neglectTicks
  // is frozen rather than cleared for the whole night: a creature that went to
  // bed at zero woke with energy back at 100 and was still one tap from
  // leaving, until the next tick 60 s later cleared it. That tap is a caress --
  // the button is drawn over the creature -- so the window really was reachable
  // and it cost somebody a DRAGONAIR.
  return !isEgg() && !sleeping && ceremony == CER_NONE &&
         neglectTicks >= RUNAWAY_TICKS && inTotalNeglect();
}

bool Pet::canRetireNow() const {
  if (frozen) return false;     // a companion is never given up
  return !isEgg() && !sleeping && ceremony == CER_NONE && !starterPick;
}

// The ceremony is the same one; only the debt differs. Marked BEFORE the
// ceremony starts and spent by newEgg(), so a reset mid-ceremony loses the
// penalty rather than applying it to a creature that never got retired.
void Pet::startRetire() {
  if (!canRetireNow()) return;
  retirePending = !canFarewellNow();
  save();
  startFarewell();
  // An early retire is NOT the good ending and must not pay like one.
  // startFarewell() sets lastEnd = CER_FAREWELL, which blesses the next egg --
  // rare 27% -> 45%, legendary 3% -> 10%, shiny 1/48 -> 1/24. Combined with the
  // creature no longer being banked, that made retiring early a pure SHINY FARM:
  // retire, check the egg, retire again, with nothing accumulating to regret.
  // Neutral instead, exactly like a release. The ceremony on screen is still the
  // farewell -- this was a choice the player made, not a neglected creature
  // walking out -- but the reward is not.
  if (retirePending) {
    lastEnd = CER_RELEASE;
    save();
  }
}

void Pet::startFarewell() {
  if (isEgg() || ceremony != CER_NONE) return;
  lastEnd = CER_FAREWELL;
  ceremony = CER_FAREWELL;
  ceremonyUntil = millis() + CEREMONY_MS;
  heartUntil = ceremonyUntil;  // hearts throughout the farewell
  if (!retirePending) addBalls(BALL_ULTRA, 2);  // proper farewell only
  sfxPlay(SFX_BYE);
  save();
}

void Pet::startRunaway() {
  if (isEgg() || ceremony != CER_NONE) return;
  lastEnd = CER_RUNAWAY;
  ceremony = CER_RUNAWAY;
  ceremonyUntil = millis() + CEREMONY_MS;
  sfxPlay(SFX_BYE);
  save();
}

void Pet::release() {
  if (isEgg() || ceremony != CER_NONE) return;
  lastEnd = CER_RELEASE;
  ceremony = CER_RELEASE;
  ceremonyUntil = millis() + CEREMONY_MS;
  heartUntil = ceremonyUntil;
  sfxPlay(SFX_BYE);
  save();
}

void Pet::hatch() {
  speciesId = eggTarget;
  shiny = eggShiny;
  // the individual's IVs (each raising is unique). They are rolled BEFORE resetting the
  // bond on purpose: the careBonus that pushes them is the previous creature's.
  rollIVs();
  // Raid-Blessed / Golden Egg: +1 guaranteed perfect 31 IV.
  if (eggRaidBlessed) {
    uint8_t *ivs[4] = { &ivAtk, &ivDef, &ivSpe, &ivHp };
    uint8_t *non31[4];
    int n = 0;
    for (int k = 0; k < 4; k++) if (*ivs[k] < 31) non31[n++] = ivs[k];
    if (n > 0) *non31[random(n)] = 31;
  }
  eggRaidBlessed = false;
  eggGolden = false;
  trAtk = trDef = trSpe = 0;
  goodTicks = 0;
  berryKnown = false;
  bond = 0;          // bond, medals and name belong to the individual
  bondToday = 0;
  medals = 0;
  newMedal = 0;
  nick[0] = 0;
  ot[0] = 0;
  awayBiome = -1;
  retreatCount = 0;
  drainAccumFood = drainAccumEne = drainAccumJoy = restlessJoyAccum = 0;
  registerSpecies(speciesId);  // raised = registered in the pokedex
  if (shiny) {
    pendingPostcardKind = 1;
    pendingPostcardDex = speciesId;
    pendingPostcardShiny = true;
  }
  // Start empty: checkLearnGates() fills the level-1 moves. Seeding from TMs
  // instead would hand a newborn FIRE BLAST, which no level 1 creature knows.
  for (int i = 0; i < MOVE_SLOTS; i++) moves[i] = 0;
  learnQCount = 0;
  lastLearnLevel = 0;
  checkLearnGates();
  checkMedals();     // in case it is born already in final form (legendary)
  sfxPlay(SFX_HATCH);
  save();
}

// are the conditions for evolving met? Each mistake delays
// evolution by 1 level, and it must also be well cared for at that moment
// (no stat below 40). It does NOT evolve by itself: the user triggers it by
// tapping the creature (evolve()), so they see the transformation.
bool Pet::canEvolveNow() const {
  if (frozen) return false;     // frozen at the form it was banked in
  if (isEgg() || sleeping || ceremony != CER_NONE) return false;
  const DexEntry &d = DEX_TBL[speciesId];
  if (d.evolvesTo == 0) return false;
  // evoPen is the day owed for retiring the PREVIOUS creature early. It rides
  // on the same threshold careMistakes already moves, so there is one rule for
  // "this creature evolves later" rather than two that can disagree.
  return level() >= (uint16_t)(d.evolveLevel + careMistakes + evoPen) &&
         lowestStat() >= 40;
}

void Pet::evolve(int16_t chosenTarget) {
  if (!canEvolveNow()) return;
  const DexEntry &d = DEX_TBL[speciesId];
  int16_t opts[SPLIT_EVO_MAX];
  uint8_t n = evoOptions(speciesId, opts, SPLIT_EVO_MAX);
  int16_t next = d.evolvesTo;
  if (chosenTarget > 0) {
    bool valid = false;
    for (uint8_t i = 0; i < n; i++)
      if (opts[i] == chosenTarget) { valid = true; break; }
    if (!valid && n == 0 && chosenTarget == d.evolvesTo) valid = true;
    if (!valid) return;
    next = chosenTarget;
  } else if (n > 1) {
    // Fallback when invoked without an explicit UI choice (serial EVOLVE / tests):
    // prefer an unregistered available branch, else pick uniformly among available.
    int16_t fresh[SPLIT_EVO_MAX];
    uint8_t m = 0;
    for (uint8_t i = 0; i < n; i++)
      if (!isRegistered(opts[i])) fresh[m++] = opts[i];
    next = m ? fresh[random(m)] : opts[random(n)];
  } else if (n == 1) {
    next = opts[0];
  }
  prevSpeciesId = speciesId;
  speciesId = next;
  if (awayBiome == (int8_t)homeBiome()) awayBiome = -1;
  registerSpecies(speciesId);
  // Curated milestone postcard on reaching a final-form evolution.
  if (speciesId >= 1 && speciesId <= DEX_COUNT && DEX_TBL[speciesId].evolvesTo == 0) {
    pendingPostcardKind = 2;
    pendingPostcardDex = speciesId;
    pendingPostcardShiny = shiny;
  }
  // Evolution reward: +3 Poke Balls and +1 Great Ball (queued for post-anim toast).
  addBalls(BALL_POKE, 3, true);
  addBalls(BALL_GREAT, 1, true);
  checkLearnGates();   // the new form may gate a move at this very level
  sfxPlay(SFX_EVOLVE);
  evolveUntil = millis() + EVOLVE_ANIM_MS;
  save();
}

void Pet::feed() {
  feedBerry(0);
}

void Pet::feedBerry(uint8_t color) {
  if (ceremony != CER_NONE) return;
  if (isEgg() || sleeping) return;
  if (lovesBerry(color)) {
    fullness = clamp100(fullness + 35);
    joy = clamp100(joy + 10);
    heartUntil = millis() + HEART_MS;  // "loves it!"
    berryKnown = true;                 // discovered: shown on the card
    addBond(2);
  } else {
    fullness = clamp100(fullness + 25);
  }
  eatUntil = millis() + EAT_ANIM_MS;
  registerCare();
  save();
}

void Pet::feedCandy() {
  if (ceremony != CER_NONE) return;
  if (isEgg() || sleeping) return;
  fullness = clamp100(fullness + 10);
  joy = clamp100(joy + 12);
  weight = clamp100(weight + 12);  // treats take their toll
  eatUntil = millis() + EAT_ANIM_MS;
  registerCare();
  save();
}

uint8_t Pet::playResult(uint8_t score) {
  if (ceremony != CER_NONE || isEgg()) return 0;
  // The ball game is DEFENCE's trainer now. It used to train SPEED, which was
  // moved to its own reaction test to stop playing being a stat grind -- and
  // that left DEF with no active trainer at all, only the slow passive tick.
  // Keeping the ball on the defensive stat fits it: you are stopping something
  // from getting past you.
  uint8_t before = trDef;
  uint16_t g16 = (uint16_t)score * 3 / 5;   // 5 points = 3 training points
  uint8_t rawGain = g16 > 18 ? 18 : (uint8_t)g16;   // the same per-session ceiling as the bag
  uint8_t gain = rawGain;
  uint16_t v = (uint16_t)trDef + gain;
  trDef = v > trMaxDef() ? trMaxDef() : (uint8_t)v;
  gain = trDef - before;
  joy = clamp100(joy + 5 + (score > 15 ? 30 : score * 2));
  energy = dropTo(energy, 10 + score / 2, 5);
  fullness = dropTo(fullness, 5, 5);
  int burn = (int)weight - score * 2;  // exercise burns weight
  weight = burn > 0 ? burn : 0;
  if (score >= 5) heartUntil = millis() + HEART_MS;
  if (score > gameHi) gameHi = score;  // new record
  // Training bonds, and it scales with the session: a token effort is worth the
  // base, a full one is worth more. The daily cap in addBond() still stops it
  // being farmed -- this changes how fast a good session gets there, not the
  // ceiling.
  addBond((uint8_t)(2 + gain / 6));
  registerCare();
  awardMinigameBalls(MG_BRACE, rawGain);
  save();
  return gain;
}

// training bag: the hits train strength. Returns the gain.
uint8_t Pet::rewardTraining(uint8_t amount, uint8_t &which) {
  which = 0;
  if (ceremony != CER_NONE || isEgg() || !amount) return 0;
  // Only the stats with headroom are candidates.
  uint8_t room[3], n = 0;
  if (trAtk < trMaxAtk()) room[n++] = 0;
  if (trDef < trMaxDef()) room[n++] = 1;
  if (trSpe < trMaxSpe()) room[n++] = 2;
  if (!n) return 0;                     // nothing left to train
  which = room[random(n)];
  uint8_t before, capped;
  switch (which) {
    case 0: before = trAtk; capped = trMaxAtk(); trAtk = (uint8_t)min<uint16_t>(before + amount, capped); amount = trAtk - before; break;
    case 1: before = trDef; capped = trMaxDef(); trDef = (uint8_t)min<uint16_t>(before + amount, capped); amount = trDef - before; break;
    default: before = trSpe; capped = trMaxSpe(); trSpe = (uint8_t)min<uint16_t>(before + amount, capped); amount = trSpe - before; break;
  }
  // The IV-bound ceiling is never crossed: a mediocre individual not reaching
  // as far is the whole point of trMaxFor().
  save();
  return amount;
}

uint8_t Pet::trainSpeed(uint16_t hits) {
  if (ceremony != CER_NONE || isEgg()) return 0;
  uint16_t g16 = hits / 2;          // ~2 reactions = 1 point
  uint8_t rawGain = g16 > 18 ? 18 : (uint8_t)g16;  // same per-session ceiling as the bag
  uint8_t gain = rawGain;
  uint8_t before = trSpe;
  uint8_t v = trSpe + gain;
  trSpe = v > trMaxSpe() ? trMaxSpe() : v;   // the IV sets the ceiling
  gain = trSpe - before;
  energy = dropTo(energy, 10, 5);
  fullness = dropTo(fullness, 4, 5);
  int burn = (int)weight - hits / 2;
  weight = burn > 0 ? burn : 0;
  joy = clamp100(joy + 4);
  if (hits > spdHi) spdHi = hits;
  // Training bonds, and it scales with the session: a token effort is worth the
  // base, a full one is worth more. The daily cap in addBond() still stops it
  // being farmed -- this changes how fast a good session gets there, not the
  // ceiling.
  addBond((uint8_t)(2 + gain / 6));
  registerCare();
  awardMinigameBalls(MG_DODGE, rawGain);
  save();
  return gain;
}

uint8_t Pet::trainStrength(uint16_t hits) {
  if (ceremony != CER_NONE || isEgg()) return 0;
  uint16_t g16 = hits / 3;          // 3 points = 1 training point
  uint8_t rawGain = g16 > 18 ? 18 : (uint8_t)g16;  // per-session cap: ATK is forged slowly
  uint8_t gain = rawGain;
  uint8_t before = trAtk;
  uint8_t v = trAtk + gain;
  trAtk = v > trMaxAtk() ? trMaxAtk() : v;  // the IV sets the ceiling
  gain = trAtk - before;            // what actually went up (it may hit the cap)
  energy = dropTo(energy, 12, 5);   // tires
  fullness = dropTo(fullness, 5, 5);
  int burn = (int)weight - hits / 3;  // also burns weight
  weight = burn > 0 ? burn : 0;
  joy = clamp100(joy + 6);
  if (hits >= 20) heartUntil = millis() + HEART_MS;
  if (hits > strHi) strHi = hits;   // record de golpes
  // Training bonds, and it scales with the session: a token effort is worth the
  // base, a full one is worth more. The daily cap in addBond() still stops it
  // being farmed -- this changes how fast a good session gets there, not the
  // ceiling.
  addBond((uint8_t)(2 + gain / 6));
  registerCare();
  awardMinigameBalls(MG_BAG, rawGain);
  save();
  return gain;
}

void Pet::play() {
  if (ceremony != CER_NONE) return;
  if (isEgg() || sleeping) return;
  joy = clamp100(joy + 25);
  energy = clamp100(energy - 10);
  fullness = clamp100(fullness - 5);
  heartUntil = millis() + HEART_MS;
  addBond(2);
  registerCare();
  save();
}

// The hour off the RTC, the same source the scene uses. With no clock at all
// there is no night, so a board that has never been set never auto-sleeps.
bool Pet::isNightHour() const {
  if (!lastSeenEpoch) return false;
  int h = (int)((lastSeenEpoch / 3600) % 24);
  // The window may or may not cross midnight, and it must keep working either
  // way: with NIGHT_START 0 the old `h >= START || h < END` was true for every
  // hour of the day, which put the creature to sleep the moment the screen went
  // off at noon. sleep_test catches it, and did.
  if (NIGHT_START < NIGHT_END) return h >= NIGHT_START && h < NIGHT_END;
  return h >= NIGHT_START || h < NIGHT_END;
}

// Auto-sleep needs the screen off AND the night hours, and is re-checked every
// tick rather than only on the button, so a device put down at 21:00 nods off
// at 22:00 and gets up at 06:00 without anyone touching it.
//
// Both halves earn their place. Screen-off alone paused the game whenever you
// put the device down, and the creature is meant to get hungry during the day.
// The hour alone sent it to bed while you were still playing with it.
//
// Only what this put to sleep is woken by it: a creature the player sent to bed
// with the light button stays there until the player says otherwise.
void Pet::applyAutoSleep() {
  if (isEgg() || ceremony != CER_NONE) return;
  bool night = isNightHour();
  if (screenIsOff && night && !sleeping && sleepAuto != SLEEP_PLAYER) {
    // Overnight auto-sleep returns the pet Home first so overnight sleep never
    // causes accidental hostile wipes.
    if (isAway()) {
      awayBiome = -1;
      drainAccumFood = drainAccumEne = drainAccumJoy = restlessJoyAccum = 0;
      wildDex = 0;
    }
    sleeping = true;
    sleepAuto = SLEEP_AUTO;
    pendingSave = true;
  }
  // NOTHING wakes it here, and that is the whole point. Waking at 06:00 would
  // reopen the hole this exists to close: from the sleep floors, food is empty
  // by 06:15 and every stat by 07:40, so anyone who sleeps past eight would
  // find the creature ready to run away again. It sleeps until YOU are up,
  // which is the screen coming back on.
  if (!night && sleepAuto == SLEEP_PLAYER) sleepAuto = SLEEP_NONE;  // a new day
}

void Pet::setScreenOff(bool off) {
  screenIsOff = off;
  // Coming back to the device is what wakes it -- only if the device is what
  // put it to sleep. A creature sent to bed with the light stays there.
  if (!off && sleeping && sleepAuto == SLEEP_AUTO) {
    sleeping = false;
    sleepAuto = SLEEP_NONE;
  }
  applyAutoSleep();
  save();
}

void Pet::toggleLight() {
  if (ceremony != CER_NONE) return;
  if (isEgg()) return;
  sleeping = !sleeping;
  // The player's hand beats the clock until morning: waking it at 23:00 must
  // not be undone a minute later by the auto-sleep, and neither must putting
  // it to bed early.
  sleepAuto = SLEEP_PLAYER;
  save();
}

void Pet::clean() {
  if (ceremony != CER_NONE) return;
  poops = 0;
  hygiene = 100;
  addBond(1);
  registerCare();
  save();
}

void Pet::caress() {
  if (ceremony != CER_NONE) return;
  if (isEgg() || sleeping) return;
  joy = clamp100(joy + 5);
  heartUntil = millis() + HEART_MS;
  addBond(1);
  registerCare();
}

void Pet::eggTap() {
  if (!isEgg()) return;
  if (++eggTaps >= 3) hatch();
  else save();
}

PetMood Pet::mood() const {
  if (sleeping) return MOOD_SLEEPING;
  if (eating()) return MOOD_EATING;
  if (lowestStat() < 25) return MOOD_SAD;
  return MOOD_HAPPY;
}

void Pet::save() {
  // A Pet nobody opened is a scratch object -- the battle's opponent, a test
  // fixture, anything built to be read and thrown away. It shares the single
  // NVS namespace with the real creature, so letting it write means it
  // OVERWRITES the player's pet. See the note on `opened` in pet.h.
  if (!opened) return;
  ticksSinceSave = 0;
  pendingSave = false;
  prefs.putUChar("full", fullness);
  prefs.putUChar("joy", joy);
  prefs.putUChar("ene", energy);
  prefs.putUChar("hyg", hygiene);
  prefs.putUChar("poop", poops);
  prefs.putUChar("wgt", weight);
  prefs.putUChar("ivat", ivAtk);
  prefs.putUChar("ivdf", ivDef);
  prefs.putUChar("ivsp", ivSpe);
  prefs.putUChar("ivhp", ivHp);
  prefs.putUChar("tatk", trAtk);
  prefs.putUChar("tdef", trDef);
  prefs.putUChar("tspe", trSpe);
  prefs.putBytes("mvs", moves, sizeof(moves));
  prefs.putUChar("mvlv", lastLearnLevel);
  prefs.putUChar("avtr", avatar);
  prefs.putUChar("reg", region);
  prefs.putBytes("badgX", badgesX, sizeof(badgesX));
  prefs.putBytes("badhX", badgesHardX, sizeof(badgesHardX));
  prefs.putBytes("eggR", eggByRegion, sizeof(eggByRegion));
  prefs.putString("tnam", trainerName);
  prefs.putString("onam", ownerName);
  prefs.putBool("froz", frozen);
  prefs.putUShort("badg", badges);
  prefs.putUShort("badh", badgesHard);
  prefs.putBool("bk", berryKnown);
  prefs.putBool("shy", shiny);
  prefs.putBool("eshy", eggShiny);
  prefs.putBool("stpk", starterPick);
  prefs.putUChar("evop", evoPen);
  prefs.putUChar("slpa", sleepAuto);
  prefs.putBool("rtpn", retirePending);
  prefs.putBytes("dexsh", dexShinyReg, sizeof(dexShinyReg));
  prefs.putUInt("age", ageMinutes);
  prefs.putShort("dexn", speciesId);
  prefs.putShort("eggT2", eggTarget);
  prefs.putUChar("crack", eggTaps);
  prefs.putUChar("mist", careMistakes);
  prefs.putBool("sleep", sleeping);
  prefs.putUChar("lend", lastEnd);
  if (lastSeenEpoch) prefs.putUInt("seen", lastSeenEpoch);
  prefs.putBytes("dexreg", dexReg, sizeof(dexReg));
  prefs.putUShort("strk", streak);
  prefs.putUShort("bstrk", bestStreak);
  prefs.putUInt("cday", lastCareDay);
  prefs.putUShort("tune", tunes);
  prefs.putUChar("lsnm", listenMin);
  prefs.putUInt("lsnd", listenDay);
  prefs.putUChar("bond", bond);
  prefs.putUShort("medal", medals);
  prefs.putUShort("tmedal", totalMedals);
  prefs.putUShort("mstone", lastMilestone);
  prefs.putUShort("ghi", gameHi);
  prefs.putUShort("shi", strHi);
  prefs.putUShort("qhi", spdHi);
  prefs.putString("nick", nick);
  prefs.putUShort("wreg", wildRegions);
  prefs.putUInt("wspn", nextSpawnEpoch);
  prefs.putUInt("wend", spawnEndEpoch);
  prefs.putShort("wdex", wildDex);
  prefs.putUChar("wlvl", wildLevel);
  prefs.putBool("wshy", wildShiny);
  prefs.putChar("abio", awayBiome);
  prefs.putUChar("rtrt", retreatCount);
  prefs.putBytes("balls", balls, sizeof(balls));
  prefs.putUInt("gbday", gymBallDay);
  prefs.putUChar("gbcnt", gymBallCount);
  prefs.putUInt("tbday", trBallDay);
  prefs.putUInt("hcday", hcBallDay);
  prefs.putUInt("pkday", pickupDay);
  prefs.putUChar("pkcnt", pickupCount);
  prefs.putUChar("pkhr", pickupHours);
  prefs.putUInt("mgday", mgVarDay);
  prefs.putUChar("mgmsk", mgVarMask);
  prefs.putUInt("mflg", masterFlags);
  prefs.putString("pet_ot", ot);
  prefs.putBool("rbls", raidBlessed);
  prefs.putBool("erbl", eggRaidBlessed);
  prefs.putBool("egld", eggGolden);
  prefs.putUShort("rwin", raidWins);
}

void Pet::load() {
  fullness = prefs.getUChar("full", 80);
  joy = prefs.getUChar("joy", 80);
  energy = prefs.getUChar("ene", 80);
  hygiene = prefs.getUChar("hyg", 100);
  poops = prefs.getUChar("poop", 0);
  weight = prefs.getUChar("wgt", 0);
  if (prefs.isKey("ivat")) {
    ivAtk = prefs.getUChar("ivat", 16);
    ivDef = prefs.getUChar("ivdf", 16);
    ivSpe = prefs.getUChar("ivsp", 16);
    ivHp = prefs.getUChar("ivhp", 16);
  } else {
    // migration from the genes (90-110%) to IVs (8-31) preserving relative
    // quality: whoever had a top gene keeps a top IV. The vitality IV
    // did not exist, it is rolled now.
    ivAtk = ivFromGene(prefs.getUChar("gatk", 0));
    ivDef = ivFromGene(prefs.getUChar("gdef", 0));
    ivSpe = ivFromGene(prefs.getUChar("gspe", 0));
    ivHp = rollIV(0);
  }
  trAtk = prefs.getUChar("tatk", 0);
  trDef = prefs.getUChar("tdef", 0);
  trSpe = prefs.getUChar("tspe", 0);
  // an old save may carry training above the new ceiling
  if (trAtk > trMaxAtk()) trAtk = trMaxAtk();
  if (trDef > trMaxDef()) trDef = trMaxDef();
  if (trSpe > trMaxSpe()) trSpe = trMaxSpe();
  berryKnown = prefs.getBool("bk", false);
  shiny = prefs.getBool("shy", false);
  eggShiny = prefs.getBool("eshy", false);
  starterPick = prefs.getBool("stpk", false);
  evoPen = prefs.getUChar("evop", 0);
  sleepAuto = prefs.getUChar("slpa", SLEEP_NONE);
  retirePending = prefs.getBool("rtpn", false);
  loadBlob(prefs, "dexsh", dexShinyReg, sizeof(dexShinyReg));
  ageMinutes = prefs.getUInt("age", 0);
  if (prefs.isKey("dexn")) {
    speciesId = prefs.getShort("dexn", -1);
    eggTarget = prefs.getShort("eggT2", 4);
  } else {
    // migration from the version with flash indices (0-8)
    static const uint8_t OLD2DEX[9] = { 4, 5, 6, 1, 2, 3, 7, 8, 9 };
    int8_t old = prefs.getChar("spec", -1);
    speciesId = (old >= 0 && old < 9) ? OLD2DEX[old] : -1;
    int8_t oldT = prefs.getChar("eggT", 0);
    eggTarget = (oldT >= 0 && oldT < 9) ? OLD2DEX[oldT] : 4;
  }
  eggTaps = prefs.getUChar("crack", 0);
  careMistakes = prefs.getUChar("mist", 0);
  sleeping = prefs.getBool("sleep", false);
  lastEnd = prefs.getUChar("lend", CER_NONE);
  loadBlob(prefs, "dexreg", dexReg, sizeof(dexReg));
  streak = prefs.getUShort("strk", 0);
  bestStreak = prefs.getUShort("bstrk", 0);
  lastCareDay = prefs.getUInt("cday", 0);
  tunes = prefs.getUShort("tune", 0);   // absent before the jukebox: nothing yet
  listenMin = prefs.getUChar("lsnm", 0);
  listenDay = prefs.getUInt("lsnd", 0);
  bond = prefs.getUChar("bond", 0);
  medals = prefs.getUShort("medal", 0);
  totalMedals = prefs.getUShort("tmedal", 0);
  lastMilestone = prefs.getUShort("mstone", 0);
  gameHi = prefs.getUShort("ghi", 0);
  strHi = prefs.getUShort("shi", 0);
  spdHi = prefs.getUShort("qhi", 0);
  prefs.getString("nick", nick, sizeof(nick));
  // Moves load last: relearnFromLevel() needs speciesId and ageMinutes, both of
  // which are read above. A save from before moves existed has no "mvs" key and
  // leaves the array zeroed, so an established pet is handed the moveset it
  // should already have rather than walking into a battle knowing nothing.
  loadBlob(prefs, "mvs", moves, sizeof(moves));
  for (int i = 0; i < MOVE_SLOTS; i++)
    if (moves[i] >= MOVE_COUNT) moves[i] = 0;   // never index MOVE_TBL with junk
  lastLearnLevel = prefs.getUChar("mvlv", 0);
  frozen = prefs.getBool("froz", false);
  avatar = prefs.getUChar("avtr", 0);
  // Absent on a Kanto-only save, which leaves both arrays zeroed -- exactly
  // "no Johto or Hoenn badges yet".
  loadBlob(prefs, "badgX", badgesX, sizeof(badgesX));
  loadBlob(prefs, "badhX", badgesHardX, sizeof(badgesHardX));
  region = prefs.getUChar("reg", REGION_ALL);
  if (region >= REGION_COUNT) region = REGION_ALL;
  // A save from the Kanto-only build has neither key; getBytes leaves the
  // array at its zeroed initialiser, which is exactly "nothing remembered".
  loadBlob(prefs, "eggR", eggByRegion, sizeof(eggByRegion));
  prefs.getString("tnam", trainerName, sizeof(trainerName));
  prefs.getString("onam", ownerName, sizeof(ownerName));
  if (avatar >= AVATAR_COUNT) avatar = 0;   // a save from when there were four
  badges = prefs.getUShort("badg", 0);
  badgesHard = prefs.getUShort("badh", 0);
  wildRegions = prefs.getUShort("wreg", WILD_REGION_ALL_MASK) & WILD_REGION_ALL_MASK;
  nextSpawnEpoch = prefs.getUInt("wspn", 0);
  spawnEndEpoch = prefs.getUInt("wend", 0);
  wildDex = prefs.getShort("wdex", 0);
  if (wildDex < 0 || wildDex > DEX_COUNT) wildDex = 0;
  wildLevel = prefs.getUChar("wlvl", 1);
  if (wildLevel < 1) wildLevel = 1;
  if (wildLevel > 75) wildLevel = 75;
  wildShiny = prefs.getBool("wshy", false);
  awayBiome = prefs.getChar("abio", -1);
  if (awayBiome < -1 || awayBiome >= BIOME_COUNT) awayBiome = -1;
  retreatCount = prefs.getUChar("rtrt", 0);
  if (retreatCount > MAX_RETREATS) retreatCount = MAX_RETREATS;
  if (prefs.isKey("balls")) loadBlob(prefs, "balls", balls, sizeof(balls));
  for (uint8_t i = 0; i < BALL_COUNT; i++)
    if (balls[i] > BALL_CAP[i]) balls[i] = BALL_CAP[i];
  gymBallDay = prefs.getUInt("gbday", 0);
  gymBallCount = prefs.getUChar("gbcnt", 0);
  trBallDay = prefs.getUInt("tbday", 0);
  hcBallDay = prefs.getUInt("hcday", 0);
  pickupDay = prefs.getUInt("pkday", 0);
  pickupCount = prefs.getUChar("pkcnt", 0);
  if (pickupCount > PICKUP_DAILY_CAP) pickupCount = PICKUP_DAILY_CAP;
  pickupHours = prefs.getUChar("pkhr", 0);
  if (pickupHours >= PICKUP_HOURS_PER_BALL) pickupHours = 0;
  mgVarDay = prefs.getUInt("mgday", 0);
  mgVarMask = prefs.getUChar("mgmsk", 0) & 0x07;
  masterFlags = prefs.getUInt("mflg", 0);
  ot[0] = 0;
  prefs.getString("pet_ot", ot, sizeof(ot));
  ot[sizeof(ot) - 1] = 0;
  raidBlessed = prefs.getBool("rbls", false);
  eggRaidBlessed = prefs.getBool("erbl", false);
  eggGolden = prefs.getBool("egld", false);
  raidWins = prefs.getUShort("rwin", 0);
  if (!isEgg() && moveCount() == 0 && lastLearnLevel == 0) {
    // save from before moves existed: hand it the set it should already have
    // rather than a queue of every gate it ever passed
    relearnFromLevel();
    lastLearnLevel = level();
  }
  learnQCount = 0;      // rebuilt from lastLearnLevel by the next tick
  checkLearnGates();
  // seeding: the current pet counts as raised (old saves)
  if (speciesId >= 1) registerSpecies(speciesId);
}

// ---------------------------------------------------------------------------
// Interactive Biome Encounters, Explore Field Trips & Poke Ball Economy
// ---------------------------------------------------------------------------

static bool typeIsNativeToBiome(uint8_t biome, uint8_t t) {
  if (t >= TYPE_COUNT) return false;
  switch (biome) {
    case BIOME_MEADOW:
      return t == T_NORMAL || t == T_ELECTRIC || t == T_FIGHTING ||
             t == T_POISON || t == T_PSYCHIC || t == T_FAIRY || t == T_FLYING;
    case BIOME_BEACH:
      return t == T_WATER || t == T_DRAGON;
    case BIOME_FOREST:
      return t == T_GRASS || t == T_BUG || t == T_DARK;
    case BIOME_VOLCANO:
      return t == T_FIRE;
    case BIOME_MOUNTAIN:
      return t == T_ROCK || t == T_GROUND || t == T_STEEL;
    case BIOME_SNOW:
      return t == T_ICE;
    case BIOME_GRAVEYARD:
      return t == T_GHOST || t == T_DARK || t == T_PSYCHIC;
    default: return false;
  }
}

static bool typeIsHostileToBiome(uint8_t biome, uint8_t t) {
  if (t >= TYPE_COUNT) return false;
  switch (biome) {
    case BIOME_MEADOW:    return false;
    case BIOME_BEACH:     return t == T_FIRE || t == T_GROUND || t == T_ROCK;
    case BIOME_FOREST:    return false;
    case BIOME_VOLCANO:   return t == T_ICE || t == T_WATER || t == T_GRASS || t == T_BUG;
    case BIOME_MOUNTAIN:  return t == T_ELECTRIC || t == T_GRASS || t == T_BUG;
    case BIOME_SNOW:      return t == T_FIRE || t == T_GRASS || t == T_BUG ||
                                 t == T_DRAGON || t == T_GROUND;
    case BIOME_GRAVEYARD: return !typeIsNativeToBiome(BIOME_GRAVEYARD, t);
    default: return false;
  }
}

uint8_t biomeAffinity(int16_t dex, uint8_t biome) {
  if (dex < 1 || dex > DEX_COUNT || biome >= BIOME_COUNT) return AFF_NEUTRAL;
  const DexEntry &e = DEX_TBL[dex];
  if (typeIsNativeToBiome(biome, e.type1) || typeIsNativeToBiome(biome, e.type2))
    return AFF_NATIVE;
  if (typeIsHostileToBiome(biome, e.type1) || typeIsHostileToBiome(biome, e.type2))
    return AFF_HOSTILE;
  return AFF_NEUTRAL;
}

float calcWildCatchProb(int16_t dex, uint16_t curHp, uint16_t maxHp,
                        uint8_t ailment, uint8_t ballType) {
  if (ballType == BALL_MASTER) return 1.0f;
  // Option 2 catch curve: Common 0.20 / Rare 0.06 with steeper ball tiers
  // (Poke 1.0x, Great 2.0x, Ultra 3.5x), HP 1.0x..3.0x, Status 1.5x/2.0x.
  float base = (dex >= 1 && dex <= DEX_COUNT && DEX_TBL[dex].rarity == R_RARO)
                   ? 0.06f : 0.20f;
  float hpFrac = 1.0f;
  if (maxHp > 0) {
    hpFrac = (float)(curHp > maxHp ? maxHp : curHp) / (float)maxHp;
    if (hpFrac < 0.0f) hpFrac = 0.0f;
  }
  float hpFactor = 1.0f + 2.0f * (1.0f - hpFrac);
  float statusFactor = 1.0f;
  if (ailment == AIL_SLEEP || ailment == AIL_FREEZE) statusFactor = 2.0f;
  else if (ailment == AIL_PARA || ailment == AIL_BURN || ailment == AIL_POISON)
    statusFactor = 1.5f;
  float ballFactor = 1.0f;
  if (ballType == BALL_GREAT) ballFactor = 2.0f;
  else if (ballType == BALL_ULTRA) ballFactor = 3.5f;
  float p = base * hpFactor * statusFactor * ballFactor;
  if (p < 0.03f) p = 0.03f;
  if (p > 0.95f) p = 0.95f;
  return p;
}

uint16_t Pet::effectiveWildRegions() const {
  return (uint16_t)(wildRegions & gRegionArt & WILD_REGION_ALL_MASK);
}

bool Pet::toggleWildRegion(uint8_t r) {
  if (r >= REGION_ALL || !regionAvailable(r)) return false;
  uint16_t bit = (uint16_t)(1u << r);
  if (wildRegions & bit) {
    // Prevent disabling the last installed+enabled region.
    uint16_t eff = effectiveWildRegions();
    if ((eff & ~bit) == 0) return false;
    wildRegions &= ~bit;
  } else {
    wildRegions |= bit;
  }
  save();
  return true;
}

bool isWildExcludedSpecies(int16_t dex) {
  // Egg-only canonical starters (Gen 1-7), baby Pokemon (Gen 2-4), and
  // Shedinja (#292, stays egg-hatchable while blocked from wild spawns).
  // Evolutions (including all 7 other split evolutions) and Legendaries are
  // already excluded by R_EVO / R_LEGENDARIO in DEX_TBL.
  static const int16_t WILD_EXCL[] = {
    // Starters (Gen 1-7)
    1, 4, 7,
    152, 155, 158,
    252, 255, 258,
    387, 390, 393,
    495, 498, 501,
    650, 653, 656,
    722, 725, 728,
    // Baby Pokemon (Gen 2-4)
    172, 173, 174, 175,
    236, 238, 239, 240,
    298, 360,
    406, 433, 438, 439, 440, 446, 447, 458,
    // Split-evo special case kept egg-hatchable
    292
  };
  for (size_t i = 0; i < sizeof(WILD_EXCL) / sizeof(WILD_EXCL[0]); i++)
    if (WILD_EXCL[i] == dex) return true;
  return false;
}

bool matchesWildBiome(int16_t dex, uint8_t biome) {
  if (dex < 1 || dex > DEX_COUNT || biome >= BIOME_COUNT) return false;
  const DexEntry &e = DEX_TBL[dex];
  if (e.biome == biome) return true;
  // Secondary-type crossover for tiny biomes ONLY (Volcano, Snow, Graveyard).
  // Meadow, Beach, Forest, and Mountain stay strictly primary-type only.
  if (biome == BIOME_VOLCANO && e.type2 == T_FIRE) return true;
  if (biome == BIOME_SNOW && e.type2 == T_ICE) return true;
  if (biome == BIOME_GRAVEYARD && e.type2 == T_GHOST) return true;
  return false;
}

float calcWildRarePct(uint8_t biome, int commonCount, int rareCount) {
  if (biome >= BIOME_COUNT || rareCount <= 0) return 0.0f;
  static const float BIOME_CAP[BIOME_COUNT] = {
    12.0f,  // Meadow
     8.0f,  // Beach
     8.0f,  // Forest
    12.0f,  // Volcano (capped to 4%*R -> 8% with 2 Rares)
    12.0f,  // Mountain
    12.0f,  // Snow (capped to 4%*R -> 8% with 2 Rares)
    12.0f   // Graveyard (capped to 4%*R -> 8% with 2 Rares)
  };
  float pct = BIOME_CAP[biome];
  float cap4 = 4.0f * (float)rareCount;
  if (cap4 < pct) pct = cap4;
  if (commonCount > 0) {
    float dyn = (100.0f * (float)rareCount) / (2.0f * (float)commonCount + (float)rareCount);
    if (dyn < pct) pct = dyn;
  }
  return pct;
}

bool Pet::isWildEligible(int16_t dex, uint8_t biome) const {
  if (dex < 1 || dex > DEX_COUNT || biome >= BIOME_COUNT) return false;
  const DexEntry &e = DEX_TBL[dex];
  if (e.rarity != R_COMUN && e.rarity != R_RARO) return false;
  if (isWildExcludedSpecies(dex)) return false;
  if (!matchesWildBiome(dex, biome)) return false;
  if (!speciesHasArt(dex)) return false;
  uint8_t rg = regionOfDex(dex);
  if (rg >= REGION_ALL) return false;
  if ((effectiveWildRegions() & (uint16_t)(1u << rg)) == 0) return false;
  return true;
}

int16_t Pet::rollWildSpecies(uint8_t biome) const {
  if (biome >= BIOME_COUNT) return 0;
  int16_t com[CAND_MAX], rar[CAND_MAX];
  int nC = 0, nR = 0;
  for (int16_t d = 1; d <= DEX_COUNT; d++) {
    if (!isWildEligible(d, biome)) continue;
    if (DEX_TBL[d].rarity == R_COMUN) {
      if (nC < CAND_MAX) com[nC++] = d;
    } else if (DEX_TBL[d].rarity == R_RARO) {
      if (nR < CAND_MAX) rar[nR++] = d;
    }
  }
  if (nC > 0 && nR == 0) return com[random(nC)];
  if (nC > 0 && nR > 0) {
    float rarePct = calcWildRarePct(biome, nC, nR);
    uint32_t rareThresh = (uint32_t)(rarePct * 100.0f + 0.5f);
    return ((uint32_t)random(10000) < rareThresh) ? rar[random(nR)] : com[random(nC)];
  }
  // nC == 0: gather fallback Common pool from Meadow Commons across enabled
  // regions (or any enabled-region Common if Meadow also has none).
  int16_t fbCom[CAND_MAX];
  int nFb = 0;
  for (int16_t d = 1; d <= DEX_COUNT; d++) {
    if (DEX_TBL[d].rarity == R_COMUN && isWildEligible(d, BIOME_MEADOW)) {
      if (nFb < CAND_MAX) fbCom[nFb++] = d;
    }
  }
  if (nFb == 0) {
    uint16_t eff = effectiveWildRegions();
    for (int16_t d = 1; d <= DEX_COUNT; d++) {
      if (DEX_TBL[d].rarity != R_COMUN) continue;
      if (isWildExcludedSpecies(d) || !speciesHasArt(d)) continue;
      uint8_t rg = regionOfDex(d);
      if (rg >= REGION_ALL || !(eff & (uint16_t)(1u << rg))) continue;
      if (nFb < CAND_MAX) fbCom[nFb++] = d;
    }
  }
  if (!nR && !nFb) return 0;
  if (!nR) return fbCom[random(nFb)];
  // Anti-sniper cap (C == 0 && R > 0): never fall back to 100% Rare.
  float rarePct = calcWildRarePct(biome, 0, nR);
  uint32_t rareThresh = (uint32_t)(rarePct * 100.0f + 0.5f);
  if ((uint32_t)random(10000) < rareThresh) return rar[random(nR)];
  if (nFb > 0) return fbCom[random(nFb)];
  return 0;
}

uint32_t Pet::rollSpawnWaitSec() {
  uint32_t offsetMin = 30u + (uint32_t)random(31) + (uint32_t)random(31);
  return offsetMin * 60u;
}

bool Pet::wildSuppressed() const {
  return isEgg() || sleeping || ceremony != CER_NONE || starterPick ||
         wantEvolveButton() || wantFarewellButton() || canRunawayNow();
}

bool Pet::wildActive(uint32_t nowEpoch) const {
  if (wildDex < 1 || wildDex > DEX_COUNT) return false;
  if (wildSuppressed()) return false;
  if (nowEpoch == 0) return spawnEndEpoch == 0;  // debug spawn without RTC
  return nowEpoch >= nextSpawnEpoch && nowEpoch < spawnEndEpoch;
}

void Pet::scheduleNextWild(uint32_t fromEpoch) {
  wildDex = 0;
  wildLevel = 1;
  wildShiny = false;
  if (fromEpoch == 0) {
    nextSpawnEpoch = 0;
    spawnEndEpoch = 0;
    return;
  }
  nextSpawnEpoch = fromEpoch + rollSpawnWaitSec();
  spawnEndEpoch = nextSpawnEpoch + WILD_WINDOW_SEC;
}

bool Pet::updateWildSpawn(uint32_t nowEpoch) {
  if (nowEpoch == 0) return false;
  // First-time schedule or clock moved far backward (>2h before scheduled start)
  // or far forward (>14 days past end): schedule fresh from now.
  if (nextSpawnEpoch == 0 || spawnEndEpoch < nextSpawnEpoch ||
      nowEpoch + 7200UL < nextSpawnEpoch ||
      (nowEpoch > spawnEndEpoch && nowEpoch - spawnEndEpoch > 14UL * 86400UL)) {
    scheduleNextWild(nowEpoch);
    pendingSave = true;
    return false;
  }
  // Silent expiry on RTC clock (works identically with screen on or off).
  if (nowEpoch >= spawnEndEpoch) {
    uint32_t base = spawnEndEpoch;
    wildDex = 0;
    wildLevel = 1;
    wildShiny = false;
    // Roll subsequent triangular waits from the despawn time until we land on
    // a future or currently-open window.
    for (int guard = 0; guard < 512; guard++) {
      uint32_t nxt = base + rollSpawnWaitSec();
      uint32_t end = nxt + WILD_WINDOW_SEC;
      if (nowEpoch < end) {
        nextSpawnEpoch = nxt;
        spawnEndEpoch = end;
        break;
      }
      base = end;
      if (guard == 511) {
        nextSpawnEpoch = nowEpoch + rollSpawnWaitSec();
        spawnEndEpoch = nextSpawnEpoch + WILD_WINDOW_SEC;
      }
    }
    pendingSave = true;
  }
  if (nowEpoch >= nextSpawnEpoch && nowEpoch < spawnEndEpoch) {
    if (wildDex == 0 && !wildSuppressed()) {
      int16_t sp = rollWildSpecies(activeBiome());
      if (sp >= 1) {
        wildDex = sp;
        int lvl = (int)level() + (int)random(7) - 4;
        if (lvl < 1) lvl = 1;
        if (lvl > 75) lvl = 75;
        wildLevel = (uint8_t)lvl;
        wildShiny = (random(WILD_SHINY_DENOM) == 0);
        pendingSave = true;
        return true;
      }
    }
  }
  return false;
}

void Pet::onScreenWake(uint32_t nowEpoch) {
  if (nowEpoch == 0) return;
  updateWildSpawn(nowEpoch);
  if (wildActive(nowEpoch) && spawnEndEpoch > nowEpoch &&
      (spawnEndEpoch - nowEpoch) < WILD_GRACE_SEC) {
    spawnEndEpoch = nowEpoch + WILD_GRACE_SEC;
    save();
  }
}

void Pet::clearWildSpawn(uint32_t nowEpoch) {
  scheduleNextWild(nowEpoch);
  save();
}

bool Pet::forceWildSpawn(int16_t dex, int8_t shinyOverride, uint32_t nowEpoch) {
  if (isEgg() || ceremony != CER_NONE) return false;
  if (dex <= 0) dex = rollWildSpecies(activeBiome());
  if (dex < 1 || dex > DEX_COUNT) return false;
  wildDex = dex;
  int lvl = (int)level() + (int)random(7) - 4;
  if (lvl < 1) lvl = 1;
  if (lvl > 75) lvl = 75;
  wildLevel = (uint8_t)lvl;
  wildShiny = (shinyOverride >= 0) ? (shinyOverride != 0)
                                   : (random(WILD_SHINY_DENOM) == 0);
  if (nowEpoch > 0) {
    nextSpawnEpoch = nowEpoch;
    spawnEndEpoch = nowEpoch + WILD_WINDOW_SEC;
  } else {
    nextSpawnEpoch = 0;
    spawnEndEpoch = 0;
  }
  save();
  return true;
}

bool Pet::travelToBiome(uint8_t biome, uint32_t nowEpoch) {
  if (isEgg() || sleeping || ceremony != CER_NONE || biome >= BIOME_COUNT) return false;
  if (biome == homeBiome()) return returnHome(nowEpoch);
  if (biome == activeBiome()) return false;
  if (travelLocked()) return false;
  if (energy < 10) return false;
  energy -= 10;
  // Traveling away while a wild spawn is active despawns it and rolls the next
  // 30-90 min wait; otherwise leave nextSpawnEpoch completely untouched.
  if (wildDex >= 1 && (nowEpoch == 0 || (nowEpoch >= nextSpawnEpoch && nowEpoch < spawnEndEpoch))) {
    scheduleNextWild(nowEpoch);
  }
  awayBiome = (int8_t)biome;
  drainAccumFood = drainAccumEne = drainAccumJoy = restlessJoyAccum = 0;
  save();
  return true;
}

bool Pet::returnHome(uint32_t nowEpoch) {
  if (!isAway()) return false;
  if (wildDex >= 1 && (nowEpoch == 0 || (nowEpoch >= nextSpawnEpoch && nowEpoch < spawnEndEpoch))) {
    scheduleNextWild(nowEpoch);
  }
  awayBiome = -1;
  drainAccumFood = drainAccumEne = drainAccumJoy = restlessJoyAccum = 0;
  save();
  return true;
}

bool Pet::checkAwayRetreat() {
  if (!isAway()) return false;
  uint8_t aff = currentAffinity();
  if (aff == AFF_NATIVE) return false;
  if (lowestStat() > 10) return false;
  // Normal care slip-up (+1 evolution delay, -1 bond), retreat Home, +1 strike.
  careMistakes++;
  mistakeCooldown = 60;
  if (bond > 1) bond--;
  if (retreatCount < MAX_RETREATS) retreatCount++;
  awayBiome = -1;
  drainAccumFood = drainAccumEne = drainAccumJoy = restlessJoyAccum = 0;
  if (sleeping) {
    sleeping = false;
    sleepAuto = SLEEP_NONE;
  }
  if (wildDex >= 1) scheduleNextWild(lastSeenEpoch);
  retreatToastUntil = millis() + 4500;
  save();
  return true;
}

PartyMon Pet::makeWildCaughtMon(int16_t dex, bool isShiny) {
  PartyMon m;
  if (dex < 1 || dex > DEX_COUNT) return m;
  m.dex = dex;
  m.level = 1;
  m.medals = MON_FLAG_WILD_UNTRAINED;
  // Fresh standard IVs (8..31, shiny floor 20, NO streak/bond bonus).
  m.ivAtk = rollIV(0);
  m.ivDef = rollIV(0);
  m.ivSpe = rollIV(0);
  m.ivHp = rollIV(0);
  if (isShiny) {
    if (m.ivAtk < 20) m.ivAtk = 20;
    if (m.ivDef < 20) m.ivDef = 20;
    if (m.ivSpe < 20) m.ivSpe = 20;
    if (m.ivHp < 20) m.ivHp = 20;
  }
  m.trAtk = m.trDef = m.trSpe = 0;
  m.shiny = isShiny ? 1 : 0;
  m.nick[0] = 0;
  // Scratch Pet (opened == false -> never touches NVS) to fill legal Lv.1 moves.
  Pet tmp;
  tmp.speciesId = dex;
  tmp.ageMinutes = 0;
  tmp.lastLearnLevel = 0;
  tmp.checkLearnGates();
  if (tmp.moveCount() == 0) tmp.relearnFromLevel();
  for (int i = 0; i < MOVE_SLOTS; i++) m.moves[i] = tmp.moves[i];
  registerWildSpecies(dex, isShiny);
  if (isShiny) {
    pendingPostcardKind = 1;
    pendingPostcardDex = dex;
    pendingPostcardShiny = true;
  }
  save();
  return m;
}

bool Pet::raiseFromBox(const PartyMon &m, const char *monOt) {
  if (!isEgg() || awaitingStarter()) return false;
  if (!m.isWildUntrained()) return false;
  if (m.dex < 1 || m.dex > DEX_COUNT || DEX_TBL[m.dex].rarity == R_EVO) return false;
  // Refund a pending Raid Blessing if the player chose to raise a Box mon
  // instead of hatching their blessed waiting egg.
  if (eggRaidBlessed) raidBlessed = true;
  eggRaidBlessed = false;
  eggGolden = false;
  ceremony = CER_NONE;
  neglectTicks = 0;
  weight = 0;
  frozen = false;
  speciesId = m.dex;
  prevSpeciesId = -1;
  eggTaps = 0;
  starterPick = false;
  shiny = m.shiny != 0;
  ivAtk = m.ivAtk; ivDef = m.ivDef; ivSpe = m.ivSpe; ivHp = m.ivHp;
  trAtk = 0; trDef = 0; trSpe = 0;
  ageMinutes = 0;
  careMistakes = 0;
  mistakeCooldown = 0;
  sleeping = false;
  sleepAuto = SLEEP_NONE;
  awayBiome = -1;
  retreatCount = 0;
  drainAccumFood = drainAccumEne = drainAccumJoy = restlessJoyAccum = 0;
  goodTicks = 0;
  berryKnown = false;
  bond = 0;
  bondToday = 0;
  medals = 0;
  newMedal = 0;
  fullness = 80; joy = 80; energy = 80; hygiene = 100; poops = 0;
  strncpy(nick, m.nick, sizeof(nick) - 1);
  nick[sizeof(nick) - 1] = 0;
  if (monOt && monOt[0]) {
    strncpy(ot, monOt, sizeof(ot) - 1);
    ot[sizeof(ot) - 1] = 0;
  } else {
    ot[0] = 0;
  }
  for (int i = 0; i < MOVE_SLOTS; i++) moves[i] = 0;
  learnQCount = 0;
  lastLearnLevel = 0;
  checkLearnGates();
  if (moveCount() == 0) relearnFromLevel();
  registerWildSpecies(speciesId, shiny);
  checkMedals();
  sfxPlay(SFX_HATCH);
  save();
  return true;
}

void Pet::grantRaidVictory() {
  raidBlessed = true;
  raidWins++;
  addBalls(BALL_ULTRA, 3, true);
  save();
}

void Pet::applyPlaydateReward(bool &ballAdded) {
  ballAdded = false;
  if (isEgg() || ceremony != CER_NONE) return;
  joy = clamp100(joy + 10);
  addBond(1);
  heartUntil = millis() + HEART_MS;
  ballAdded = (addBalls(BALL_POKE, 1, true) > 0);
  save();
}

void Pet::applyCarePackage(uint8_t kind, uint8_t ballType, uint8_t &ballAddedOut) {
  ballAddedOut = 0;
  if (kind == 0) {
    // Cheer: +15 JOY, +2 Bond
    if (!isEgg() && ceremony == CER_NONE) {
      joy = clamp100(joy + 15);
      addBond(2);
      heartUntil = millis() + HEART_MS;
    }
  } else if (kind == 1) {
    // Gourmet Berry Treat: +30 FOOD, +5 JOY, 0 weight gain
    if (!isEgg() && ceremony == CER_NONE) {
      fullness = clamp100(fullness + 30);
      joy = clamp100(joy + 5);
      heartUntil = millis() + HEART_MS;
    }
  } else if (kind == 2 && ballType < BALL_COUNT) {
    ballAddedOut = addBalls(ballType, 1, true);
  }
  save();
}

void Pet::applyIncomingCheer() {
  if (isEgg() || ceremony != CER_NONE) return;
  joy = clamp100(joy + 5);
  addBond(1);
  heartUntil = millis() + HEART_MS;
  save();
}

uint8_t Pet::wildKoReward(int16_t foeDex, uint8_t &which, BallReward &ballsOut) {
  which = 0;
  ballsOut.clear();
  lastWildBalls.clear();
  if (ceremony != CER_NONE || isEgg()) return 0;
  uint8_t amt = 1 + (uint8_t)random(2);  // +1 or +2 training points
  uint8_t gained = 0;
  bool isRare = false;
  if (foeDex >= 1 && foeDex <= DEX_COUNT) {
    const DexEntry &e = DEX_TBL[foeDex];
    isRare = (e.rarity == R_RARO);
    uint8_t sHp = e.bHp;
    uint8_t sAtk = e.bAtk > e.bSpA ? e.bAtk : e.bSpA;
    uint8_t sDef = e.bDef > e.bSpD ? e.bDef : e.bSpD;
    uint8_t sSpe = e.bSpe;
    if (sHp >= sAtk && sHp >= sDef && sHp >= sSpe) {
      gained = rewardTraining(amt, which);
    } else {
      if (sAtk >= sDef && sAtk >= sSpe) which = 0;
      else if (sDef >= sSpe) which = 1;
      else which = 2;
      uint8_t before, capped;
      switch (which) {
        case 0: before = trAtk; capped = trMaxAtk(); trAtk = (uint8_t)min<uint16_t>(before + amt, capped); gained = trAtk - before; break;
        case 1: before = trDef; capped = trMaxDef(); trDef = (uint8_t)min<uint16_t>(before + amt, capped); gained = trDef - before; break;
        default: before = trSpe; capped = trMaxSpe(); trSpe = (uint8_t)min<uint16_t>(before + amt, capped); gained = trSpe - before; break;
      }
    }
  }
  // Guaranteed +1 Poke Ball on every wild KO, plus 15% chance of +1 Great Ball
  // when knocking out a Rare wild species. Displayed inline on battle win.
  addBalls(BALL_POKE, 1, false, &ballsOut);
  if (isRare && random(100) < 15) {
    addBalls(BALL_GREAT, 1, false, &ballsOut);
  }
  lastWildBalls = ballsOut;
  save();
  return gained;
}

void Pet::queueBallReward(const BallReward &r) {
  for (uint8_t i = 0; i < BALL_COUNT; i++) {
    if (r.qty[i] > 0) pendingBallToast.add(i, r.qty[i], r.hitCap[i]);
  }
}

bool Pet::pollBallToast(uint32_t now, bool canShow) {
  if (activeBallToast.any() && now >= ballToastUntil) {
    activeBallToast.clear();
  }
  if (!canShow || activeBallToast.any() || !pendingBallToast.any()) return false;
  activeBallToast = pendingBallToast;
  pendingBallToast.clear();
  ballToastStart = now;
  ballToastUntil = now + BALL_TOAST_MS;
  return true;
}

uint8_t Pet::addBalls(uint8_t type, uint8_t qty, bool toast, BallReward *inlineOut) {
  if (type >= BALL_COUNT || !qty) return 0;
  uint8_t before = balls[type];
  uint16_t v = (uint16_t)before + qty;
  balls[type] = v > BALL_CAP[type] ? BALL_CAP[type] : (uint8_t)v;
  uint8_t added = balls[type] - before;
  if (added == 0) return 0;
  bool atCap = (balls[type] == BALL_CAP[type]);
  if (inlineOut) inlineOut->add(type, added, atCap);
  if (toast) pendingBallToast.add(type, added, atCap);
  return added;
}

bool Pet::useBall(uint8_t type) {
  if (type >= BALL_COUNT || balls[type] == 0) return false;
  balls[type]--;
  save();
  return true;
}

void Pet::setBalls(uint8_t poke, uint8_t great, uint8_t ultra, uint8_t master) {
  balls[BALL_POKE] = poke > BALL_CAP[BALL_POKE] ? BALL_CAP[BALL_POKE] : poke;
  balls[BALL_GREAT] = great > BALL_CAP[BALL_GREAT] ? BALL_CAP[BALL_GREAT] : great;
  balls[BALL_ULTRA] = ultra > BALL_CAP[BALL_ULTRA] ? BALL_CAP[BALL_ULTRA] : ultra;
  balls[BALL_MASTER] = master > BALL_CAP[BALL_MASTER] ? BALL_CAP[BALL_MASTER] : master;
  save();
}

void Pet::awardGymWinBalls(uint8_t regionIdx, uint8_t trainerIdx, bool hard) {
  lastGymBalls.clear();
  uint32_t d = today() ? today() : 1;
  if (gymBallDay != d) {
    gymBallDay = d;
    gymBallCount = 0;
  }
  if (!hard) {
    // Easy Gym (0..7): +2 Poke Balls; Easy E4/Champ (8..12): +1 Great Ball
    // (shared 2/day Gym ball payout cap). Displayed inline on the win screen.
    if (gymBallCount < 2) {
      uint8_t bt = (trainerIdx <= 7) ? BALL_POKE : BALL_GREAT;
      uint8_t amt = (trainerIdx <= 7) ? 2 : 1;
      if (addBalls(bt, amt, false, &lastGymBalls) > 0) gymBallCount++;
    }
  } else {
    // Hard Gym (0..7): +1 Great Ball (counts toward shared 2/day Gym cap)
    if (trainerIdx <= 7 && gymBallCount < 2) {
      if (addBalls(BALL_GREAT, 1, false, &lastGymBalls) > 0) gymBallCount++;
    }
    // Hard Champion (12): +1 Ultra Ball once/day + one-time Master Ball per region
    if (trainerIdx == 12) {
      if (hcBallDay != d) {
        if (addBalls(BALL_ULTRA, 1, false, &lastGymBalls) > 0) hcBallDay = d;
      }
      if (regionIdx < REGION_ALL) {
        uint32_t bit = 1u << regionIdx;
        if (!(masterFlags & bit)) {
          masterFlags |= bit;
          addBalls(BALL_MASTER, 1, false, &lastGymBalls);
        }
      }
    }
  }
  save();
}

void Pet::awardMinigameBalls(uint8_t mgId, uint8_t rawGain) {
  lastMinigameBalls.clear();
  uint32_t d = today() ? today() : 1;
  if (mgVarDay != d) {
    mgVarDay = d;
    mgVarMask = 0;
  }
  // Daily minigame variety bonus: +1 Poke Ball on the first completion of each
  // training minigame (Bag / Dodge / Brace) per day with >= 9 training points.
  if (mgId < MG_COUNT && rawGain >= MG_VARIETY_MIN_GAIN) {
    uint8_t bit = (uint8_t)(1u << mgId);
    if (!(mgVarMask & bit)) {
      if (addBalls(BALL_POKE, 1, false, &lastMinigameBalls) > 0) {
        mgVarMask |= bit;
      }
    }
  }
  // Daily +18 training cap bonus: +1 Great Ball once per day (stacks with variety).
  if (rawGain >= MG_GREAT_CAP_GAIN && trBallDay != d) {
    if (addBalls(BALL_GREAT, 1, false, &lastMinigameBalls) > 0) {
      trBallDay = d;
    }
  }
}

void Pet::checkMasterDexMilestones(bool toast) {
  if (!opened) return;
  uint16_t cnt = registeredCount();
  uint8_t tiers = (uint8_t)(cnt / 50);
  if (tiers > 16) tiers = 16;
  for (uint8_t k = 1; k <= tiers; k++) {
    uint32_t bit = 1u << (7u + k);
    if (!(masterFlags & bit)) {
      masterFlags |= bit;
      addBalls(BALL_MASTER, 1, toast);
      pendingSave = true;
    }
  }
}
