// The endless dodge run. What is pinned here is the RULES, driven through
// spdStep() and spdTap() themselves: a row you stay in costs a heart, three
// hearts end the run, invulnerability prevents cheap double-hits, golden orbs
// pay bonus points, difficulty escalates smoothly with dodges, every spawned
// row is dodgeable, and the reward goes through the real trainer from POINTS.
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"
#include "party.h"
#include <cstdio>
#include <cstdlib>
uint32_t g_seed=55; FakeSerial Serial; FakeESP ESP; FakeWire Wire;
volatile int g_touchX=0,g_touchY=0; volatile bool g_touchDown=false;
void FakeESP::restart(){exit(0);}
int FakeSerial::available(){return 0;}
String FakeSerial::readStringUntil(char){return String("");}
void setup(); void loop(); void render();
void startSpeedGame(); void spdStep(uint32_t now); void spdTap(int16_t,int16_t);
void spdSpawnRow(uint32_t now); void leaveSpeed();
float spdSpeed(); uint32_t spdInterval();
extern Pet pet;
struct SpdRow { float y; uint8_t mask; int8_t orb; bool live; bool done; bool orbDone; };
extern SpdRow spdRows[];
extern float spdPetX;
extern uint8_t spdLane, spdStreak, spdMisses;
extern uint16_t spdPts, spdHits;
extern uint32_t spdStunUntil, spdInvulnUntil, spdOverUntil, spdNextSpawn;
extern bool spdOpen;

static int bad=0;
static void ck(bool ok,const char*w){printf("%s  %s\n",ok?"PASS":"FAIL",w); if(!ok)bad++;}

#define MAXROWS 8
static const int CX_ = 233, DX = 95;
static int laneX(int l){ return CX_ + (l - 1) * DX; }

static uint32_t T;                      // the test's own clock
static void fresh(){
  startSpeedGame();
  T = millis();
  for (int i = 0; i < MAXROWS; i++) spdRows[i].live = false;
  spdNextSpawn = T + 100000;            // no random rows: the test places its own
}
static void put(int slot, float y, uint8_t mask, int8_t orb = -1){
  spdRows[slot] = { y, mask, orb, true, false, false };
}
static void run(int ms){ for (int t = 0; t < ms; t += 40) { T += 40; spdStep(T); } }
static void goLane(int l){ spdLane = l; spdPetX = laneX(l); }

int main(){
  setup();
  pet.dbgHatchAs(6, false);
  pet.ivAtk = pet.ivDef = pet.ivSpe = pet.ivHp = 31;
  pet.trAtk = pet.trDef = pet.trSpe = 0;

  // --- staying in a blocked lane costs 1 heart, stuns briefly, and grants invuln
  fresh(); goLane(1); put(0, 200, 0b010);
  run(1500);
  ck(spdPts == 0 && spdHits == 0, "a row that hits the pet is not a point");
  ck(spdMisses == 1 && spdStreak == 0 && !spdOverUntil, "it costs 1 heart and resets streak");
  ck(spdInvulnUntil > spdStunUntil, "invulnerability outlasts the brief hit-stun");

  // --- leaving the lane dodges the same row
  fresh(); goLane(0); put(0, 200, 0b010);
  run(1500);
  ck(spdPts == 2 && spdHits == 1, "the same row from another lane is dodged for 2 points");

  // --- golden orb pickup in an open lane pays +5 on top of the dodge
  fresh(); goLane(0); put(0, 200, 0b010, 0);
  run(1500);
  ck(spdPts == 7 && spdHits == 1, "grabbing a golden orb adds +5 bonus points");

  // --- invulnerability absorbs a back-to-back row (no cheap double heart loss)
  fresh(); goLane(1); put(0, 200, 0b010); put(1, 140, 0b010);
  run(2000);
  ck(spdHits == 0 && spdPts == 0, "neither row of a back-to-back pair paid");
  ck(spdMisses == 1, "invulnerability absorbs the second row without losing a second heart");

  // --- 3 separate crashes end the endless run and bank training
  fresh(); goLane(1); spdPts = 20;
  uint8_t speBefore = pet.trSpe;
  for (int h = 0; h < 3; h++) {
    spdInvulnUntil = 0; spdStunUntil = 0;
    put(0, 240, 0b010);
    run(1000);
  }
  ck(spdMisses == 3 && spdOverUntil > 0, "losing all 3 hearts ends the endless run");
  ck(pet.trSpe == speBefore + 10, "ending the run banks training through trainSpeed()");

  // --- taps: thirds of the panel, ignored while stunned, allowed during invuln
  fresh();
  spdTap(100, 300);  ck(spdLane == 0, "a tap on the left third picks lane 0");
  spdTap(233, 300);  ck(spdLane == 1, "the middle third picks lane 1");
  spdTap(380, 300);  ck(spdLane == 2, "the right third picks lane 2");
  uint8_t before = spdLane;
  spdStunUntil = millis() + 100000;
  spdTap(100, 300);
  ck(spdLane == before, "taps are ignored while the pet is briefly stunned");
  spdStunUntil = 0; spdInvulnUntil = millis() + 100000;
  spdTap(100, 300);
  ck(spdLane == 0, "taps work again during post-stun invulnerability");

  // --- a clean streak pays more (bonus +1 per 5 dodges, up to +4)
  fresh(); goLane(0);
  for (int k = 0; k < 12; k++) { put(0, 200, 0b010); run(1400); for (int i=0;i<MAXROWS;i++) spdRows[i].live=false; }
  // dodges 0..4: +0 (5*2=10); 5..9: +1 (5*3=15); 10..11: +2 (2*4=8) => 33
  ck(spdHits == 12, "twelve clean rows are twelve dodges");
  ck(spdPts == 33, "streak bonus ramps +1 every 5 dodges");

  // --- difficulty escalates smoothly as dodges increase
  fresh();
  float v0 = spdSpeed(); uint32_t i0 = spdInterval();
  spdHits = 20;
  float v20 = spdSpeed(); uint32_t i20 = spdInterval();
  spdHits = 60;
  float v60 = spdSpeed(); uint32_t i60 = spdInterval();
  ck(v0 < v20 && v20 < v60, "boulder speed climbs monotonically with dodges");
  ck(i0 > i20 + 100 && i20 > i60 + 50, "spawn interval tightens monotonically with dodges");

  // --- every row spawned is dodgeable, orb is always in an open lane, no 0<->2 walls at speed
  {
    bool ok = true;
    fresh(); spdHits = 20;
    int prevOnly = -1;
    for (int n = 0; n < 600; n++) {
      for (int i = 0; i < MAXROWS; i++) spdRows[i].live = false;
      spdSpawnRow(T);
      SpdRow r = {};
      for (int i = 0; i < MAXROWS; i++) if (spdRows[i].live) r = spdRows[i];
      if (r.mask == 7 || r.mask == 0) { ok = false; break; }
      if (r.orb >= 0 && (r.mask & (1 << r.orb))) { ok = false; break; }
      int openCount = 0, only = -1;
      for (int l = 0; l < 3; l++) if (!(r.mask & (1 << l))) { openCount++; only = l; }
      if (openCount == 1) {
        if (prevOnly >= 0 && abs(only - prevOnly) == 2) { ok = false; break; }
        prevOnly = only;
      } else prevOnly = -1;
    }
    ck(ok, "600 spawned rows are fair: 1-2 rocks, orb in open lane, no 0<->2 teleport walls");
  }

  // --- leaving early banks POINTS through the real trainer, capped at 18
  pet.trSpe = 0;
  fresh(); spdPts = 20; spdHits = 3;
  uint8_t b = pet.trSpe;
  leaveSpeed();
  ck(pet.trSpe == b + 10, "leaving banks spdPts/2 training, not the dodge count");
  ck(!spdOpen, "and closes the game");
  startSpeedGame(); spdPts = 900; b = pet.trSpe;
  leaveSpeed();
  ck(pet.trSpe - b <= 18, "a huge score is still capped at 18 per session");

  printf(bad ? "FAILED %d\n" : "all good\n", bad);
  return bad ? 1 : 0;
}
