#pragma once
#include <Arduino.h>
#include "pet.h"
#include "party.h"
#include "moves.h"

// Turn resolution. Deliberately free of any UI or hardware so the whole thing
// can be simulated headlessly -- see tools/emu.
//
// Integer maths only, like types.h: no floats anywhere on the MCU.

// --- Tunable Weekend Raid Boss Balance Constants ---
// Single source of truth shared by battle.cpp, firmware UI, and tools/raid_sim.cpp.
// Keep RAID_HP_MULT, RAID_BOSS_HP_IV, and RAID_BULK_BASELINE in sync with
// server/app/raid_pool.py.
#ifndef RAID_BOSS_LEVEL
#define RAID_BOSS_LEVEL      73
#endif
#ifndef RAID_BOSS_IV
#define RAID_BOSS_IV         16
#endif
#ifndef RAID_BOSS_HP_IV
#define RAID_BOSS_HP_IV      22       // stdLv73Hp = effHp + 73 + (22*73)/100 + 10 = effHp + 99
#endif
#ifndef RAID_BOSS_ATK_TR
#define RAID_BOSS_ATK_TR      0       // zero offensive training
#endif
#ifndef RAID_BOSS_DEF_TR
#define RAID_BOSS_DEF_TR     15       // light defensive training so counters don't shred 400+/turn
#endif
#ifndef RAID_BOSS_SPD_TR
#define RAID_BOSS_SPD_TR      0       // zero speed training
#endif
#ifndef RAID_BOSS_SPD_MULT
#define RAID_BOSS_SPD_MULT   0.65f    // heavy speed penalty so fast/trained players act first
#endif
#ifndef RAID_BOSS_DMG_MULT
#define RAID_BOSS_DMG_MULT   0.65f    // outgoing boss damage scalar for Turns 1..9
#endif
#ifndef RAID_HP_MULT
#define RAID_HP_MULT        19.00f    // shared HP = round(RAID_HP_MULT * stdLv73Hp * members)
#endif
#ifndef RAID_OFF_BASELINE
#define RAID_OFF_BASELINE    100      // offense smoothing anchor: (base + 100 + 1) / 2
#endif
#ifndef RAID_BULK_BASELINE
#define RAID_BULK_BASELINE    95      // HP/DEF/SpD smoothing anchor: (base + 95 + 1) / 2
#endif
#ifndef RAID_ENRAGE_TURN
#define RAID_ENRAGE_TURN      10      // full turn number when Boss Enrage activates
#endif
#ifndef RAID_ENRAGE_STEP
#define RAID_ENRAGE_STEP     1.50f    // multiplicative damage ramp per enraged turn (1.5^(turn-9))
#endif

enum : uint8_t { SI_ATK = 0, SI_DEF, SI_SPA, SI_SPD, SI_SPE, SI_COUNT };

// A creature as it exists inside a battle. Built from the live pet or from a
// banked party member; nothing here is ever written back, which is what keeps
// ailments battle-only.
struct Combatant {
  int16_t dex = 0;
  uint8_t level = 1;
  uint16_t maxHp = 1, hp = 1;
  uint16_t base[SI_COUNT] = { 1, 1, 1, 1, 1 };  // before stat stages
  uint8_t moves[MOVE_SLOTS] = { 0, 0, 0, 0 };
  int8_t stage[SI_COUNT] = { 0, 0, 0, 0, 0 };   // -6..+6
  uint8_t ailment = AIL_NONE;
  uint8_t ailTurns = 0;      // sleep/freeze countdown
  uint8_t confuseTurns = 0;  // confusion runs alongside a real ailment
  bool recharge = false;     // EF_RECHARGE spent this creature's next turn
  uint8_t charging = 0;      // EF_CHARGE move already wound up
  bool shiny = false;        // which sprite variant to stream
  bool isRaidBoss = false;   // applies RAID_BOSS_DMG_MULT + Turn-10 Enrage
  uint8_t raidTurn = 0;      // 1-indexed raid attempt turn counter (Enrage at >= 10)
  char name[12] = "";

  bool fainted() const { return hp == 0; }
  bool raidEnraged() const { return isRaidBoss && raidTurn >= RAID_ENRAGE_TURN; }
};

void combatantFromPet(Combatant &c, const Pet &p);
void combatantFromParty(Combatant &c, const PartyMon &m);
uint16_t raidStandardLv73Hp(int16_t bossDex);
uint16_t raidBossMaxHp(int16_t bossDex, uint8_t activeMembers);
float raidEnrageMult(uint8_t raidTurn);
void combatantForRaidBoss(Combatant &c, int16_t bossDex, uint16_t curHp, uint16_t maxHp);

// What one action did, so the UI can narrate it without recomputing anything.
struct TurnLog {
  uint8_t move = 0;
  uint16_t damage = 0;
  uint16_t effPct = 100;   // type effectiveness, percent
  uint8_t hits = 0;        // >1 for EF_MULTI
  uint8_t inflicted = AIL_NONE;
  int8_t stageDelta = 0;   // for EF_STAGE, so the UI can say "rose sharply"
  uint8_t stageMask = 0;
  bool missed = false;
  bool crit = false;
  bool immune = false;     // type chart says it does nothing
  bool skipped = false;    // asleep, frozen, fully paralysed or recharging
  bool hurtSelf = false;   // confusion
  bool charged = false;    // spent the turn winding up
  bool healed = false;
  bool targetFainted = false;
};

uint16_t stagedStat(uint16_t base, int8_t stage);
uint16_t battleDamage(const Combatant &atk, const Combatant &def, uint8_t mv,
                      bool crit, uint8_t roll);

// True if `a` using `ma` acts before `b` using `mb`. Priority first, then the
// staged speed, and paralysis halves it.
bool battleMovesFirst(const Combatant &a, uint8_t ma,
                      const Combatant &b, uint8_t mb);

// One creature's action. Applies damage, ailments, stat stages and recoil.
void battleAct(Combatant &atk, Combatant &def, uint8_t mv, TurnLog &log);

// Burn and poison chip damage, applied to one creature after both have acted.
void battleEndTurn(Combatant &c, TurnLog &log);

// Picks the attacker's move. `smart` is what separates hard mode from easy:
// easy picks uniformly at random, hard reads the type chart, accuracy, whether
// a move kills this turn, and whether a status or a stat boost is worth the
// turn it costs.
uint8_t aiChooseMove(const Combatant &self, const Combatant &foe, bool smart);
