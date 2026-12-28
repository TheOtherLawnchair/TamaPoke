#include "party.h"
#include <stdlib.h>
#include <string.h>
#include "dex.h"
#include "sdmon.h"
#ifdef ESP_PLATFORM
#include <FS.h>
#include <SD_MMC.h>
#else
#include <cstdio>
#endif

Party party;

// Versioned atomic microSD Box container ("TPBX" v1 + CRC16).
// Moving the 5 KB Box (3600 B box + 1440 B box_ot + 15 B box_lck) off ESP32's
// 20 KB NVS partition immediately frees 165 NVS entries (plus 115 update-headroom
// entries) so Wi-Fi + Pet + Social + Party stay comfortably under 55% NVS usage
// and wild catches can never fail silently with ESP_ERR_NVS_NOT_ENOUGH_SPACE.
static const uint8_t BOX_SD_VER = 1;
static const size_t BOX_SD_HDR = 8;
static const size_t BOX_SD_PAYLOAD =
    sizeof(PartyMon) * BOX_SLOTS + OT_NAME_LEN * BOX_SLOTS + ((BOX_SLOTS + 7) / 8);
static const size_t BOX_SD_TOTAL = BOX_SD_HDR + BOX_SD_PAYLOAD + 2;

static uint16_t boxCrc16(const uint8_t *p, size_t n) {
  uint16_t c = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    c ^= (uint16_t)p[i] << 8;
    for (int b = 0; b < 8; b++)
      c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
  }
  return c;
}

#ifndef ESP_PLATFORM
static char gHostBoxSdPath[256] = "";
void partySetBoxSdPath(const char *path) {
  if (!path || !path[0]) { gHostBoxSdPath[0] = 0; return; }
  strncpy(gHostBoxSdPath, path, sizeof(gHostBoxSdPath) - 1);
  gHostBoxSdPath[sizeof(gHostBoxSdPath) - 1] = 0;
}
#endif

static bool boxSdAvailable() {
#ifdef ESP_PLATFORM
  return sdReady;
#else
  return gHostBoxSdPath[0] != 0;
#endif
}

bool Party::boxLoadFromSd() {
  if (!boxSdAvailable()) return false;
  uint8_t *buf = (uint8_t *)malloc(BOX_SD_TOTAL);
  if (!buf) { Serial.println("boxLoad SD: OOM"); return false; }
  size_t got = 0;
#ifdef ESP_PLATFORM
  File f = SD_MMC.open("/box.bin", FILE_READ);
  if (!f) { free(buf); return false; }
  if ((size_t)f.size() != BOX_SD_TOTAL) {
    Serial.printf("boxLoad SD: bad size %u (want %u)\n", (unsigned)f.size(), (unsigned)BOX_SD_TOTAL);
    f.close(); free(buf); return false;
  }
  got = f.read(buf, BOX_SD_TOTAL);
  f.close();
#else
  FILE *f = fopen(gHostBoxSdPath, "rb");
  if (!f) { free(buf); return false; }
  got = fread(buf, 1, BOX_SD_TOTAL, f);
  fclose(f);
#endif
  if (got != BOX_SD_TOTAL || memcmp(buf, "TPBX", 4) != 0 || buf[4] != BOX_SD_VER) {
    Serial.printf("boxLoad SD: invalid header/len (%u/%u)\n", (unsigned)got, (unsigned)BOX_SD_TOTAL);
    free(buf);
    return false;
  }
  uint16_t slotsStored = (uint16_t)buf[6] | ((uint16_t)buf[7] << 8);
  uint16_t crcWant = (uint16_t)buf[BOX_SD_TOTAL - 2] | ((uint16_t)buf[BOX_SD_TOTAL - 1] << 8);
  uint16_t crcGot = boxCrc16(buf, BOX_SD_TOTAL - 2);
  if (slotsStored != BOX_SLOTS || crcGot != crcWant) {
    Serial.printf("boxLoad SD: CRC/slot mismatch (slots=%u crc=%04X/%04X)\n",
                  (unsigned)slotsStored, (unsigned)crcGot, (unsigned)crcWant);
    free(buf);
    return false;
  }
  size_t off = BOX_SD_HDR;
  memcpy(box, buf + off, sizeof(box)); off += sizeof(box);
  memcpy(boxOt, buf + off, sizeof(boxOt)); off += sizeof(boxOt);
  memcpy(boxLocked, buf + off, sizeof(boxLocked));
  free(buf);
  return true;
}

bool Party::boxSaveToSd() {
  if (!boxSdAvailable()) return false;
  uint8_t *buf = (uint8_t *)malloc(BOX_SD_TOTAL);
  if (!buf) { Serial.println("boxSave SD FAILED: OOM"); return false; }
  buf[0] = 'T'; buf[1] = 'P'; buf[2] = 'B'; buf[3] = 'X';
  buf[4] = BOX_SD_VER; buf[5] = 0;
  buf[6] = (uint8_t)(BOX_SLOTS & 0xFF);
  buf[7] = (uint8_t)(BOX_SLOTS >> 8);
  size_t off = BOX_SD_HDR;
  memcpy(buf + off, box, sizeof(box)); off += sizeof(box);
  memcpy(buf + off, boxOt, sizeof(boxOt)); off += sizeof(boxOt);
  memcpy(buf + off, boxLocked, sizeof(boxLocked)); off += sizeof(boxLocked);
  uint16_t crc = boxCrc16(buf, off);
  buf[off++] = (uint8_t)(crc & 0xFF);
  buf[off++] = (uint8_t)(crc >> 8);

  bool ok = false;
#ifdef ESP_PLATFORM
  File f = SD_MMC.open("/box.tmp", FILE_WRITE);
  if (!f) {
    Serial.println("boxSave SD FAILED: open /box.tmp");
    free(buf);
    return false;
  }
  size_t wrote = f.write(buf, BOX_SD_TOTAL);
  f.flush();
  f.close();
  if (wrote != BOX_SD_TOTAL) {
    Serial.printf("boxSave SD FAILED: short write (%u/%u)\n", (unsigned)wrote, (unsigned)BOX_SD_TOTAL);
    SD_MMC.remove("/box.tmp");
    free(buf);
    return false;
  }
  if (SD_MMC.exists("/box.bin")) SD_MMC.remove("/box.bin");
  ok = SD_MMC.rename("/box.tmp", "/box.bin");
  if (!ok) Serial.println("boxSave SD FAILED: rename /box.tmp -> /box.bin");
#else
  char tmpPath[272];
  snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", gHostBoxSdPath);
  FILE *f = fopen(tmpPath, "wb");
  if (!f) { free(buf); return false; }
  size_t wrote = fwrite(buf, 1, BOX_SD_TOTAL, f);
  fflush(f);
  fclose(f);
  if (wrote != BOX_SD_TOTAL) {
    remove(tmpPath);
    free(buf);
    return false;
  }
  remove(gHostBoxSdPath);
  ok = (rename(tmpPath, gHostBoxSdPath) == 0);
#endif
  free(buf);
  return ok;
}

void Party::boxLoadLegacyNvs() {
  for (auto &s : box) s = PartyMon();
  memset(boxOt, 0, sizeof(boxOt));
  memset(boxLocked, 0, sizeof(boxLocked));
  size_t boxStored = prefs.getBytesLength("box");
  if (boxStored == sizeof(box)) {
    prefs.getBytes("box", box, sizeof(box));
  } else if (boxStored > sizeof(box) && boxStored % sizeof(PartyMon) == 0) {
    uint8_t *tmp = (uint8_t *)malloc(boxStored);
    if (tmp) {
      if (prefs.getBytes("box", tmp, boxStored) == boxStored)
        memcpy(box, tmp, sizeof(box));
      free(tmp);
    }
  } else if (boxStored && boxStored < sizeof(box) &&
             boxStored % sizeof(PartyMon) == 0) {
    prefs.getBytes("box", box, boxStored);
    if (!boxSdAvailable()) boxSave();
  }
  if (prefs.getBytesLength("box_ot") == sizeof(boxOt)) {
    prefs.getBytes("box_ot", boxOt, sizeof(boxOt));
  }
  if (prefs.getBytesLength("box_lck") == sizeof(boxLocked)) {
    prefs.getBytes("box_lck", boxLocked, sizeof(boxLocked));
  }
}

void Party::boxWipeStorage() {
  for (auto &s : box) s = PartyMon();
  memset(boxOt, 0, sizeof(boxOt));
  memset(boxLocked, 0, sizeof(boxLocked));
  prefs.remove("box");
  prefs.remove("box_ot");
  prefs.remove("box_lck");
#ifdef ESP_PLATFORM
  if (sdReady) {
    if (SD_MMC.exists("/box.bin")) SD_MMC.remove("/box.bin");
    if (SD_MMC.exists("/box.tmp")) SD_MMC.remove("/box.tmp");
  }
#else
  if (gHostBoxSdPath[0]) {
    remove(gHostBoxSdPath);
    char tmpPath[272];
    snprintf(tmpPath, sizeof(tmpPath), "%s.tmp", gHostBoxSdPath);
    remove(tmpPath);
  }
#endif
}

// Same NVS namespace as the pet on purpose: WIPE (Pet::factoryReset) calls
// clear() on it, and a factory reset that left the party behind would be a lie.
void Party::begin() {
  // Start from empty: getBytes() leaves the destination untouched when the key
  // is missing, so without this a reload after a wipe would keep showing the
  // old party out of RAM.
  for (auto &s : slots) s = PartyMon();
  memset(slotOt, 0, sizeof(slotOt));
  memset(boxOt, 0, sizeof(boxOt));
  memset(boxLocked, 0, sizeof(boxLocked));
  prefs.begin("tamapoke", false);
  // The blob is raw structs, so growing PartyMon (moves[] was appended in v1.9)
  // changes its stride. Reading an older, shorter blob straight into the new
  // array would land slot 1 onward at the wrong offset and quietly invent a
  // party out of misaligned bytes -- and the dex-range check below would not
  // reliably catch it, since a stray byte is often a valid Pokedex number.
  // So migrate by length: copy each old record into the front of the new one
  // and leave moves[] zeroed for the learnset to fill in.
  size_t stored = prefs.getBytesLength("party");
  if (stored == sizeof(slots)) {
    prefs.getBytes("party", slots, sizeof(slots));
  } else if (stored > sizeof(slots) && stored % sizeof(PartyMon) == 0) {
    // A blob from a build with MORE SLOTS at our own stride. Only this case is
    // unambiguous: stored/sizeof(PartyMon) records, each laid out as we lay them
    // out, so the first PARTY_SLOTS of them are ours to keep. Anything else that
    // is merely "too long" could equally be the same slot count at a BIGGER
    // stride, where a prefix read would land slot 1 at the wrong offset and
    // invent a party out of misaligned bytes -- so that is left empty instead.
    //
    // getBytes copies NOTHING when the stored blob exceeds the buffer, so this
    // has to go through a temporary of the stored size.
    uint8_t *tmp = (uint8_t *)malloc(stored);
    if (tmp) {
      if (prefs.getBytes("party", tmp, stored) == stored)
        memcpy(slots, tmp, sizeof(slots));
      free(tmp);
    }
  } else if (stored && stored % PARTY_SLOTS == 0 && stored < sizeof(slots)) {
    size_t oldStride = stored / PARTY_SLOTS;
    uint8_t old[sizeof(slots)];
    prefs.getBytes("party", old, stored);
    for (int i = 0; i < PARTY_SLOTS; i++)
      memcpy(&slots[i], old + i * oldStride, oldStride);
    save();   // rewrite in the current layout so this only happens once
  }
  // a blob written by an older/newer build could hold nonsense; drop anything
  // that is not a real Pokedex number rather than indexing DEX_TBL with it
  for (auto &s : slots) {
    if (s.dex < 1 || s.dex > DEX_COUNT) s.dex = 0;
    s.nick[sizeof(s.nick) - 1] = 0;
  }
  // Box loading: prefer atomic microSD /box.bin when SD is mounted so the 5 KB
  // Box blobs stay off ESP32's 20 KB NVS partition. On first boot with SD,
  // migrate any legacy NVS Box entries atomically to /box.bin and reclaim NVS.
  boxOnSd = false;
  for (auto &s : box) s = PartyMon();
  if (boxSdAvailable()) {
    if (boxLoadFromSd()) {
      boxOnSd = true;
      // Reclaim any lingering legacy NVS box keys if present.
      if (prefs.isKey("box")) prefs.remove("box");
      if (prefs.isKey("box_ot")) prefs.remove("box_ot");
      if (prefs.isKey("box_lck")) prefs.remove("box_lck");
    } else {
      bool hadLegacy = prefs.isKey("box") || prefs.isKey("box_ot") || prefs.isKey("box_lck");
      boxLoadLegacyNvs();
      // Sanitize before persisting migrated file
      for (auto &s : box) {
        if (s.dex < 1 || s.dex > DEX_COUNT) s.dex = 0;
        s.nick[sizeof(s.nick) - 1] = 0;
      }
      if (boxSaveToSd()) {
        boxOnSd = true;
        if (hadLegacy) {
          prefs.remove("box");
          prefs.remove("box_ot");
          prefs.remove("box_lck");
          Serial.printf("party: migrated Box (%u mons) from NVS to SD /box.bin\n",
                        (unsigned)boxCount());
        }
      } else {
        Serial.println("party: SD box init failed; falling back to NVS");
      }
    }
  } else {
    boxLoadLegacyNvs();
  }
  for (auto &s : box) {
    if (s.dex < 1 || s.dex > DEX_COUNT) s.dex = 0;
    s.nick[sizeof(s.nick) - 1] = 0;
  }
  // Additive party OT blob: absent on older saves, leaving every OT empty.
  if (prefs.getBytesLength("party_ot") == sizeof(slotOt)) {
    prefs.getBytes("party_ot", slotOt, sizeof(slotOt));
  }
  for (int i = 0; i < PARTY_SLOTS; i++) {
    slotOt[i][OT_NAME_LEN - 1] = 0;
    if (slots[i].empty()) slotOt[i][0] = 0;
  }
  for (int i = 0; i < BOX_SLOTS; i++) {
    boxOt[i][OT_NAME_LEN - 1] = 0;
    if (box[i].empty()) {
      boxOt[i][0] = 0;
      boxLocked[i >> 3] &= ~(uint8_t)(1u << (i & 7));
    }
  }
}

static void copyOtStr(char dst[OT_NAME_LEN], const char *src) {
  if (!src || !src[0]) { dst[0] = 0; return; }
  strncpy(dst, src, OT_NAME_LEN - 1);
  dst[OT_NAME_LEN - 1] = 0;
}

void Party::setSlotOt(uint8_t i, const char *ot) {
  if (i >= PARTY_SLOTS) return;
  copyOtStr(slotOt[i], ot);
  save();
}

void Party::setBoxOt(uint8_t i, const char *ot) {
  if (i >= BOX_SLOTS) return;
  copyOtStr(boxOt[i], ot);
  boxSave();
}

void Party::boxSetLocked(uint8_t i, bool locked) {
  if (i >= BOX_SLOTS) return;
  if (locked && !box[i].empty()) boxLocked[i >> 3] |= (uint8_t)(1u << (i & 7));
  else boxLocked[i >> 3] &= ~(uint8_t)(1u << (i & 7));
  boxSave();
}

uint8_t Party::boxLockedCount() const {
  uint8_t n = 0;
  for (uint8_t i = 0; i < BOX_SLOTS; i++)
    if (!box[i].empty() && boxIsLocked(i)) n++;
  return n;
}

void Party::save() {
  size_t w1 = prefs.putBytes("party", slots, sizeof(slots));
  size_t w2 = prefs.putBytes("party_ot", slotOt, sizeof(slotOt));
  if (w1 != sizeof(slots) || w2 != sizeof(slotOt)) {
    Serial.printf("NVS party save FAILED: party=%u/%u party_ot=%u/%u\n",
                  (unsigned)w1, (unsigned)sizeof(slots),
                  (unsigned)w2, (unsigned)sizeof(slotOt));
  }
}

bool Party::boxSave() {
  if (boxOnSd && boxSdAvailable()) {
    return boxSaveToSd();
  }
  size_t w1 = prefs.putBytes("box", box, sizeof(box));
  size_t w2 = prefs.putBytes("box_ot", boxOt, sizeof(boxOt));
  size_t w3 = prefs.putBytes("box_lck", boxLocked, sizeof(boxLocked));
  if (w1 != sizeof(box) || w2 != sizeof(boxOt) || w3 != sizeof(boxLocked)) {
    Serial.printf("NVS boxSave FAILED: box=%u/%u box_ot=%u/%u box_lck=%u/%u\n",
                  (unsigned)w1, (unsigned)sizeof(box),
                  (unsigned)w2, (unsigned)sizeof(boxOt),
                  (unsigned)w3, (unsigned)sizeof(boxLocked));
    return false;
  }
  return true;
}

uint8_t Party::boxCount() const {
  uint8_t n = 0;
  for (auto &s : box)
    if (!s.empty()) n++;
  return n;
}

int Party::boxFirstFree() const {
  for (int i = 0; i < BOX_SLOTS; i++)
    if (box[i].empty()) return i;
  return -1;
}

bool Party::boxAdd(const PartyMon &m, const char *ot) {
  int i = boxFirstFree();
  if (i < 0) return false;
  box[i] = m;
  copyOtStr(boxOt[i], ot);
  boxLocked[i >> 3] &= ~(uint8_t)(1u << (i & 7));
  if (!boxSave()) {
    Serial.printf("boxAdd: persist FAILED for slot %d dex=%d\n", i, (int)m.dex);
  }
  return true;
}

void Party::boxReplaceAt(uint8_t i, const PartyMon &m, const char *ot) {
  if (i >= BOX_SLOTS) return;
  box[i] = m;
  copyOtStr(boxOt[i], ot);
  boxLocked[i >> 3] &= ~(uint8_t)(1u << (i & 7));
  boxSave();
}

void Party::boxReleaseAt(uint8_t i) {
  if (i >= BOX_SLOTS) return;
  if (boxIsLocked(i)) return;
  box[i] = PartyMon();
  boxOt[i][0] = 0;
  boxLocked[i >> 3] &= ~(uint8_t)(1u << (i & 7));
  boxSave();
}

void Party::boxCompact(bool persist) {
  int dst = 0;
  bool moved = false;
  for (int src = 0; src < BOX_SLOTS; src++) {
    if (box[src].empty()) continue;
    if (src != dst) {
      box[dst] = box[src];
      memcpy(boxOt[dst], boxOt[src], OT_NAME_LEN);
      bool lck = boxIsLocked((uint8_t)src);
      if (lck) boxLocked[dst >> 3] |= (uint8_t)(1u << (dst & 7));
      else boxLocked[dst >> 3] &= ~(uint8_t)(1u << (dst & 7));
      box[src] = PartyMon();
      boxOt[src][0] = 0;
      boxLocked[src >> 3] &= ~(uint8_t)(1u << (src & 7));
      moved = true;
    }
    dst++;
  }
  if (moved && persist) boxSave();
}

bool Party::hasWildUntrainedInBox() const {
  for (int i = 0; i < BOX_SLOTS; i++)
    if (box[i].isWildUntrained() && !boxIsLocked((uint8_t)i)) return true;
  return false;
}

void Party::swapPartyBox(uint8_t partyIdx, uint8_t boxIdx) {
  if (partyIdx >= PARTY_SLOTS || boxIdx >= BOX_SLOTS) return;
  if (boxIsLocked(boxIdx)) return;  // locked in Outbox trade
  PartyMon t = slots[partyIdx];
  slots[partyIdx] = box[boxIdx];
  box[boxIdx] = t;
  char otTmp[OT_NAME_LEN];
  memcpy(otTmp, slotOt[partyIdx], OT_NAME_LEN);
  memcpy(slotOt[partyIdx], boxOt[boxIdx], OT_NAME_LEN);
  memcpy(boxOt[boxIdx], otTmp, OT_NAME_LEN);
  save();
  boxSave();
}

uint8_t Party::count() const {
  uint8_t n = 0;
  for (auto &s : slots)
    if (!s.empty()) n++;
  return n;
}

int Party::firstFree() const {
  for (int i = 0; i < PARTY_SLOTS; i++)
    if (slots[i].empty()) return i;
  return -1;
}

bool Party::add(const PartyMon &m, const char *ot) {
  int i = firstFree();
  if (i < 0) return false;
  slots[i] = m;
  copyOtStr(slotOt[i], ot);
  save();
  return true;
}

void Party::replaceAt(uint8_t i, const PartyMon &m, const char *ot) {
  if (i >= PARTY_SLOTS) return;
  slots[i] = m;
  copyOtStr(slotOt[i], ot);
  save();
}

void Party::releaseAt(uint8_t i) {
  if (i >= PARTY_SLOTS) return;
  slots[i] = PartyMon();
  slotOt[i][0] = 0;
  save();
}

// Mirrors calcStat() in pet.cpp: base + level + IV contribution + training.
// Kept in step with it by hand; there is no shared home for it that both the
// live pet and a frozen party member could use without dragging Pet in here.
static uint16_t calcStat(uint8_t base, uint8_t iv, uint16_t lvl, uint8_t tr) {
  return (uint16_t)base + lvl + (uint32_t)iv * lvl / 100 + tr;
}

uint16_t Party::atkOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bAtk, m.ivAtk, m.level, m.trAtk);
}
uint16_t Party::defOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bDef, m.ivDef, m.level, m.trDef);
}
uint16_t Party::speOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bSpe, m.ivSpe, m.level, m.trSpe);
}
uint16_t Party::vitOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bHp, m.ivHp, m.level, 10);
}
// Special reuses the physical IV and training, same rule as Pet::spaStat().
uint16_t Party::spaOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bSpA, m.ivAtk, m.level, m.trAtk);
}
uint16_t Party::spdOf(const PartyMon &m) const {
  return m.empty() ? 0 : calcStat(DEX_TBL[m.dex].bSpD, m.ivDef, m.level, m.trDef);
}
