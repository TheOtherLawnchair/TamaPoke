// Headless Weekend Co-op Raid Balance Simulator.
// Compiles directly against the REAL battle.cpp, pet.cpp, party.cpp, dex.h,
// moves.h, and types.h (zero mocked combat math).
//
// Build & run:
//   g++ -std=c++17 -O2 -w -Itools/emu -I. -o /tmp/raid_sim \
//     tools/raid_sim.cpp battle.cpp pet.cpp party.cpp i18n.cpp && /tmp/raid_sim
#include "Arduino.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include "battle.h"
#include "dex.h"
#include "moves.h"
#include "types.h"
#include <cstdio>
#include <cstring>
#include <cmath>

uint32_t g_seed = 0x5A1D2026u;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
void FakeESP::restart() { exit(0); }
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }
uint32_t millis() { return 1000; }
void sfxPlay(uint8_t) {}

struct BossCase {
  int16_t dex;
  const char *tier;
  int16_t counters[3];
  int16_t neutralBad[3];
};

static const BossCase BOSSES[] = {
  // Format: { bossDex, tier, strongCounters[3], neutralOrSlightlyDisadv[3] }
  // Lower/Mid-offense Final Forms
  { 356, "Mid Final",  {  94, 229, 248 }, {  68, 130, 149 } },  // Dusclops (Ghost)
  { 181, "Mid Final",  { 260, 330, 248 }, {  68, 282,   9 } },  // Ampharos (Electric)
  { 365, "Mid Final",  {  68, 181, 257 }, { 130, 282,   6 } },  // Walrein (Ice/Water)
  // High-offense Final Forms
  {   6, "High Final", { 248, 260, 142 }, {  68, 282,   3 } },  // Charizard (Fire/Flying)
  { 248, "High Final", {  68, 260, 257 }, { 130, 181,   6 } },  // Tyranitar (Rock/Dark)
  { 376, "High Final", {   6, 260, 229 }, { 130, 181, 282 } },  // Metagross (Steel/Psychic)
  { 373, "High Final", { 131, 365, 149 }, { 181, 282,   3 } },  // Salamence (Dragon/Flying)
  // Legendaries & Mythicals
  { 144, "Legendary",  { 248,   6, 181 }, {  68, 282,   3 } },  // Articuno (Ice/Flying)
  { 382, "Legendary",  { 181, 254,   3 }, {  68, 282,   6 } },  // Kyogre (Water)
  { 150, "Legendary",  { 248, 229, 212 }, { 130, 181,  68 } },  // Mewtwo (Psychic)
  { 384, "Legendary",  { 131, 365, 376 }, { 181, 282,   3 } },  // Rayquaza (Dragon/Flying)
  { 386, "Legendary",  { 248, 229, 212 }, { 130, 181,  68 } },  // Deoxys (Psychic)
};

static Combatant buildPlayerMon(int16_t dex, uint8_t lvl, uint8_t iv, uint8_t tr) {
  Pet p;
  p.speciesId = dex;
  p.ageMinutes = (uint32_t)(lvl > 0 ? lvl - 1 : 0) * MINUTES_PER_LEVEL;
  p.ivAtk = p.ivDef = p.ivSpe = p.ivHp = iv;
  uint8_t cap = Pet::trMaxFor(iv);
  p.trAtk = p.trDef = p.trSpe = (tr > cap ? cap : tr);
  p.relearnFromLevel();
  Combatant c;
  combatantFromPet(c, p);
  return c;
}

// Sensible player move selector: picks the highest expected-damage attack
// (damage * accuracy), falling back to aiChooseMove if all slots are status.
static uint8_t playerChooseMove(const Combatant &you, const Combatant &boss) {
  uint8_t best = 0;
  int32_t bestSc = -1;
  for (int i = 0; i < MOVE_SLOTS; i++) {
    uint8_t mv = you.moves[i];
    if (!mv || mv >= MOVE_COUNT) continue;
    const MoveEntry &m = MOVE_TBL[mv];
    if (m.cat == MC_STATUS) continue;
    uint16_t dmg = battleDamage(you, boss, mv, false, 236);
    uint8_t acc = m.acc ? m.acc : 100;
    int32_t sc = (int32_t)dmg * acc / 100;
    if (m.effect == EF_RECHARGE) sc = sc * 3 / 4;
    if (m.effect == EF_CHARGE) sc = sc * 2 / 3;
    if (sc > bestSc) { bestSc = sc; best = mv; }
  }
  return best ? best : aiChooseMove(you, boss, true);
}

struct SimStats {
  uint16_t bossMaxHp = 0;
  double avgTurns = 0.0;
  double zeroDmgPct = 0.0;
  double maxBossHitPct = 0.0;
  double avgMaxBossHitPct = 0.0;
  double avgDmg = 0.0;
  double pctBossHp = 0.0;
  double estAttempts = 0.0;
};

static SimStats runSquadSim(int16_t bossDex, const int16_t team[3],
                            uint8_t lvl, uint8_t iv, uint8_t tr, int trials) {
  SimStats st;
  uint16_t maxHp = raidBossMaxHp(bossDex, 3);
  st.bossMaxHp = maxHp;

  double sumTurns = 0.0, sumDmg = 0.0, sumMaxHit = 0.0;
  int zeroWipes = 0;
  double peakHitPct = 0.0;

  for (int t = 0; t < trials; t++) {
    Combatant boss;
    combatantForRaidBoss(boss, bossDex, maxHp, maxHp);
    Combatant squad[3];
    for (int i = 0; i < 3; i++) squad[i] = buildPlayerMon(team[i], lvl, iv, tr);

    int at = 0;
    int turns = 0;
    double fightPeakHit = 0.0;

    while (at < 3 && !boss.fainted() && turns < 100) {
      Combatant &you = squad[at];
      if (boss.raidTurn < 255) boss.raidTurn++;
      uint8_t pmv = playerChooseMove(you, boss);
      uint8_t bmv = aiChooseMove(boss, you, true);

      bool youFirst = battleMovesFirst(you, pmv, boss, bmv);
      Combatant *a = youFirst ? &you : &boss;
      Combatant *b = youFirst ? &boss : &you;
      uint8_t ma = youFirst ? pmv : bmv;
      uint8_t mb = youFirst ? bmv : pmv;

      TurnLog lg;
      uint16_t hpBefore = you.hp;
      battleAct(*a, *b, ma, lg);
      if (a == &boss && lg.damage > 0) {
        double pct = 100.0 * (double)lg.damage / (double)you.maxHp;
        if (pct > fightPeakHit) fightPeakHit = pct;
        if (pct > peakHitPct) peakHitPct = pct;
      }
      if (!b->fainted()) {
        battleAct(*b, *a, mb, lg);
        if (b == &boss && lg.damage > 0) {
          double pct = 100.0 * (double)lg.damage / (double)you.maxHp;
          if (pct > fightPeakHit) fightPeakHit = pct;
          if (pct > peakHitPct) peakHitPct = pct;
        }
      }
      (void)hpBefore;
      if (!you.fainted() && !boss.fainted()) {
        battleEndTurn(you, lg);
        battleEndTurn(boss, lg);
      }
      turns++;
      if (you.fainted()) at++;
    }

    uint32_t dealt = maxHp - boss.hp;
    if (dealt == 0) zeroWipes++;
    sumTurns += turns;
    sumDmg += dealt;
    sumMaxHit += fightPeakHit;
  }

  st.avgTurns = sumTurns / trials;
  st.zeroDmgPct = 100.0 * (double)zeroWipes / trials;
  st.maxBossHitPct = peakHitPct;
  st.avgMaxBossHitPct = sumMaxHit / trials;
  st.avgDmg = sumDmg / trials;
  st.pctBossHp = 100.0 * st.avgDmg / (double)maxHp;
  st.estAttempts = st.pctBossHp > 0.01 ? (100.0 / st.pctBossHp) : 999.0;
  return st;
}

static void printSquadTable(const char *title, int mode) {
  printf("\n### %s\n\n", title);
  printf("| Boss | Tier | 3P Max HP | Avg Turns | 0-Dmg Wipes | Max Boss Hit (AvgPeak/Peak) | Avg Dmg | %% 3P HP/Att | Est. Atts |\n");
  printf("| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |\n");

  double totTurns = 0, totZero = 0, totAvgPeak = 0, totPct = 0, totAtt = 0;
  int n = (int)(sizeof(BOSSES) / sizeof(BOSSES[0]));

  for (int i = 0; i < n; i++) {
    const BossCase &bc = BOSSES[i];
    SimStats s;
    if (mode == 0)      s = runSquadSim(bc.dex, bc.counters,   50, 18, 25, 50);
    else if (mode == 1) s = runSquadSim(bc.dex, bc.counters,   73, 22, 50, 50);
    else                s = runSquadSim(bc.dex, bc.neutralBad, 73, 22, 50, 50);

    printf("| %-10s | %-10s | %4u | %5.1f | %4.0f%% | %4.0f%% / %4.0f%% | %5.0f | %5.1f%% | %4.1f |\n",
           DEX_TBL[bc.dex].name, bc.tier, (unsigned)s.bossMaxHp,
           s.avgTurns, s.zeroDmgPct, s.avgMaxBossHitPct, s.maxBossHitPct,
           s.avgDmg, s.pctBossHp, s.estAttempts);
    totTurns += s.avgTurns;
    totZero += s.zeroDmgPct;
    totAvgPeak += s.avgMaxBossHitPct;
    totPct += s.pctBossHp;
    totAtt += s.estAttempts;
  }
  printf("| **AVERAGE** | **12 Bosses** | — | **%.1f** | **%.1f%%** | **%.0f%%** | — | **%.1f%%** | **%.1f** |\n",
         totTurns / n, totZero / n, totAvgPeak / n, totPct / n, totAtt / n);
}

int main() {
  printf("Raid Balance Simulator — Real battle.cpp Engine (50 fights x 12 bosses x 3 squads = 1,800 fights)\n");
  printf("Constants: LV=%d IV=%d ATK_TR=%d DEF_TR=%d SPD_TR=%d SPD_MULT=%.2f DMG_MULT=%.2f HP_MULT=%.2f OFF_BASE=%d BULK_BASE=%d ENRAGE_T=%d(x%.2f)\n\n",
         RAID_BOSS_LEVEL, RAID_BOSS_IV, RAID_BOSS_ATK_TR, RAID_BOSS_DEF_TR, RAID_BOSS_SPD_TR,
         (double)RAID_BOSS_SPD_MULT, (double)RAID_BOSS_DMG_MULT,
         (double)RAID_HP_MULT, RAID_OFF_BASELINE, RAID_BULK_BASELINE,
         RAID_ENRAGE_TURN, (double)RAID_ENRAGE_STEP);

  printf("### Curated Boss Movesets & Effective Stats\n\n");
  printf("| Boss | ATK | DEF | SpA | SpD | SPE | Moves (BP) |\n");
  printf("| :--- | :-: | :-: | :-: | :-: | :-: | :--- |\n");
  for (size_t i = 0; i < sizeof(BOSSES) / sizeof(BOSSES[0]); i++) {
    Combatant b;
    uint16_t mhp = raidBossMaxHp(BOSSES[i].dex, 3);
    combatantForRaidBoss(b, BOSSES[i].dex, mhp, mhp);
    printf("| %-10s | %3u | %3u | %3u | %3u | %3u | ",
           b.name, b.base[SI_ATK], b.base[SI_DEF], b.base[SI_SPA], b.base[SI_SPD], b.base[SI_SPE]);
    for (int m = 0; m < MOVE_SLOTS; m++) {
      const MoveEntry &me = MOVE_TBL[b.moves[m]];
      if (m) printf(", ");
      if (me.cat == MC_STATUS) printf("%s (STAT)", me.name);
      else printf("%s (%u)", me.name, (unsigned)me.power);
    }
    printf(" |\n");
  }

  printSquadTable("Squad 1: Mid-Game Counters (3x Lv 50, IV 18, tr 25)", 0);
  printSquadTable("Squad 2: Target Counters (3x Lv 73, IV 22, tr 50)", 1);
  printSquadTable("Squad 3: Neutral / Bad Matchup (3x Lv 73, IV 22, tr 50)", 2);
  return 0;
}
