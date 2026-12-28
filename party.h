#pragma once
#include <Arduino.h>
#include <Preferences.h>

// The party: pets that finished their life and were kept, rather than being
// dissolved into a single Pokedex bit like every previous ending did.
//
// Only the two endings the player CHOOSES bank a pet -- farewell and release.
// A runaway does not: it is the game's one punishing outcome, and letting a
// neglected pet come back as a team member would take the sting out of it.
#define PARTY_SLOTS 6
// The box: storage beyond the six that fight. Deliberately a SEPARATE NVS key
// rather than a bigger party blob -- growing that blob would change its stride
// and the length-based migration in begin() cannot tell a stride change from a
// slot-count change, so an existing party would be read back misaligned. A new
// key is purely additive and cannot corrupt anything.
// 120 slots is a 3600-byte blob: under the ~4000-byte single-page NVS limit, and
// NVS rewrites a blob before erasing the old copy, so a save briefly needs twice
// that free. Going much higher means splitting the key or moving to the SD card.
#define BOX_SLOTS 120
#define MOVE_SLOTS 4    // the same four every trainer gets in the real games

// Bit 15 of PartyMon::medals marks a wild-caught base form that has never been
// raised (0 training, Lv.1). Living in the unused high bit keeps sizeof(PartyMon)
// at 30 bytes so existing party/box NVS blobs migrate with zero stride changes.
#define MON_FLAG_WILD_UNTRAINED 0x8000u

// A retired pet (or an untrained wild catch waiting in the box).
struct PartyMon {
  int16_t dex = 0;      // Pokedex number, 0 = empty slot
  uint16_t level = 1;   // frozen at the moment it was banked (1 for wild catch)
  uint16_t medals = 0;  // bits 0..7 = medals earned; bit 15 = MON_FLAG_WILD_UNTRAINED
  uint8_t ivAtk = 0, ivDef = 0, ivSpe = 0, ivHp = 0;
  uint8_t trAtk = 0, trDef = 0, trSpe = 0;
  uint8_t shiny = 0;
  char nick[12] = "";
  // Frozen with everything else: the moves you chose while it was alive are
  // what it fights with forever. 0 = empty slot (MOVE_TBL[0] is the "-" filler).
  // Appended at the END of the struct on purpose -- Party::begin() migrates
  // older, shorter blobs by length, and that only works if nothing moved.
  uint8_t moves[MOVE_SLOTS] = { 0, 0, 0, 0 };

  bool empty() const { return dex < 1; }
  bool isWildUntrained() const { return !empty() && (medals & MON_FLAG_WILD_UNTRAINED) != 0; }
};

#define OT_NAME_LEN 12  // trainer name tag preserved permanently across trades/evos

class Party {
public:
  PartyMon slots[PARTY_SLOTS];
  PartyMon box[BOX_SLOTS];
  // Purely additive parallel NVS arrays so sizeof(PartyMon) stays 30 bytes
  // and existing party/box blobs migrate with zero stride changes.
  char slotOt[PARTY_SLOTS][OT_NAME_LEN];
  char boxOt[BOX_SLOTS][OT_NAME_LEN];
  uint8_t boxLocked[(BOX_SLOTS + 7) / 8];  // 1 bit per Box slot locked in Outbox trade

  void begin();                 // load from NVS
  uint8_t count() const;
  bool isFull() const { return count() >= PARTY_SLOTS; }
  int firstFree() const;        // index of the first empty slot, -1 if full
  bool add(const PartyMon &m, const char *ot = nullptr);  // into the first free slot; false if full
  void replaceAt(uint8_t i, const PartyMon &m, const char *ot = nullptr);
  void releaseAt(uint8_t i);    // free a slot again
  void save();
  uint8_t boxCount() const;
  int boxFirstFree() const;
  bool boxAdd(const PartyMon &m, const char *ot = nullptr);     // into the first free box slot
  void boxReplaceAt(uint8_t i, const PartyMon &m, const char *ot = nullptr);
  void boxReleaseAt(uint8_t i);
  void boxCompact(bool persist = true);
  bool boxSave();
  bool boxUsingSd() const { return boxOnSd; }
  void boxWipeStorage();
  bool hasWildUntrainedInBox() const;
  // OT & trade-lock helpers
  const char *slotOtAt(uint8_t i) const { return i < PARTY_SLOTS ? slotOt[i] : ""; }
  const char *boxOtAt(uint8_t i) const { return i < BOX_SLOTS ? boxOt[i] : ""; }
  void setSlotOt(uint8_t i, const char *ot);
  void setBoxOt(uint8_t i, const char *ot);
  bool boxIsLocked(uint8_t i) const {
    return i < BOX_SLOTS && ((boxLocked[i >> 3] >> (i & 7)) & 1u) != 0;
  }
  void boxSetLocked(uint8_t i, bool locked);
  uint8_t boxLockedCount() const;
  // Swaps a party slot with a box slot. Either may be empty, so this doubles as
  // deposit and withdraw rather than needing three separate operations.
  void swapPartyBox(uint8_t partyIdx, uint8_t boxIdx);

  // combat stats of a party member, same formula as the live pet's
  uint16_t atkOf(const PartyMon &m) const;
  uint16_t defOf(const PartyMon &m) const;
  uint16_t speOf(const PartyMon &m) const;
  uint16_t vitOf(const PartyMon &m) const;
  uint16_t spaOf(const PartyMon &m) const;
  uint16_t spdOf(const PartyMon &m) const;

private:
  Preferences prefs;
  bool boxOnSd = false;
  bool boxLoadFromSd();
  bool boxSaveToSd();
  void boxLoadLegacyNvs();
};

extern Party party;

#ifndef ESP_PLATFORM
// Host-test hook: set a temp file path to exercise the exact atomic SD
// (/box.tmp -> flush -> rename + CRC16 + NVS migration) code path in unit tests.
void partySetBoxSdPath(const char *path);
#endif
