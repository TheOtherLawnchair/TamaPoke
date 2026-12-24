#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

// Compact, zero-heap ISO 18004 QR code encoder (Versions 1..4, Byte mode,
// Error Correction Level L, up to 78 ASCII/UTF-8 bytes). Used by the Wi-Fi
// setup screen to display scannable hotspot & setup-URL QR codes directly on
// the 466x466 AMOLED panel.

#define QR_MAX_SIZE 33

struct QrCode {
  uint8_t size = 0;                          // 21, 25, 29, or 33 (0 = error)
  uint8_t bits[(QR_MAX_SIZE * QR_MAX_SIZE + 7) / 8] = { 0 };

  bool get(int x, int y) const {
    if (x < 0 || y < 0 || x >= size || y >= size) return false;
    int idx = y * size + x;
    return ((bits[idx >> 3] >> (idx & 7)) & 1u) != 0;
  }
  void set(int x, int y, bool v) {
    if (x < 0 || y < 0 || x >= size || y >= size) return;
    int idx = y * size + x;
    if (v) bits[idx >> 3] |= (uint8_t)(1u << (idx & 7));
    else   bits[idx >> 3] &= (uint8_t)~(1u << (idx & 7));
  }
};

namespace qr_detail {

inline uint8_t gfMul(uint8_t a, uint8_t b) {
  uint8_t r = 0;
  for (int i = 0; i < 8; i++) {
    if (b & 1) r ^= a;
    bool hi = (a & 0x80) != 0;
    a <<= 1;
    if (hi) a ^= 0x1D;  // x^8 + x^4 + x^3 + x^2 + 1 (0x11D)
    b >>= 1;
  }
  return r;
}

inline void rsCompute(const uint8_t *data, int dataLen, uint8_t *ec, int ecLen) {
  uint8_t gen[21];
  memset(gen, 0, sizeof(gen));
  gen[0] = 1;
  uint8_t root = 1;
  for (int i = 0; i < ecLen; i++) {
    for (int j = i + 1; j >= 1; j--)
      gen[j] = (uint8_t)(gen[j] ^ gfMul(gen[j - 1], root));
    root = gfMul(root, 2);
  }
  memset(ec, 0, (size_t)ecLen);
  for (int i = 0; i < dataLen; i++) {
    uint8_t factor = (uint8_t)(data[i] ^ ec[0]);
    memmove(ec, ec + 1, (size_t)(ecLen - 1));
    ec[ecLen - 1] = 0;
    for (int j = 0; j < ecLen; j++)
      ec[j] = (uint8_t)(ec[j] ^ gfMul(gen[j + 1], factor));
  }
}

inline bool maskBit(int mask, int x, int y) {
  switch (mask) {
    case 0: return ((x + y) % 2) == 0;
    case 1: return (y % 2) == 0;
    case 2: return (x % 3) == 0;
    case 3: return ((x + y) % 3) == 0;
    case 4: return (((y / 2) + (x / 3)) % 2) == 0;
    case 5: return ((x * y) % 2 + (x * y) % 3) == 0;
    case 6: return ((((x * y) % 2) + ((x * y) % 3)) % 2) == 0;
    default: return ((((x + y) % 2) + ((x * y) % 3)) % 2) == 0;
  }
}

inline uint16_t formatBitsL(int mask) {
  // EC Level L = 01
  uint16_t data = (uint16_t)((1u << 3) | (mask & 7));
  uint16_t rem = data;
  for (int i = 0; i < 10; i++)
    rem = (uint16_t)((rem << 1) ^ ((rem >> 9) * 0x537));
  return (uint16_t)(((data << 10) | rem) ^ 0x5412);
}

inline void placeFormat(QrCode &qr, int mask) {
  uint16_t fmt = formatBitsL(mask);
  int s = qr.size;
  for (int i = 0; i <= 5; i++) qr.set(8, i, ((fmt >> i) & 1) != 0);
  qr.set(8, 7, ((fmt >> 6) & 1) != 0);
  qr.set(8, 8, ((fmt >> 7) & 1) != 0);
  qr.set(7, 8, ((fmt >> 8) & 1) != 0);
  for (int i = 9; i < 15; i++) qr.set(14 - i, 8, ((fmt >> i) & 1) != 0);

  for (int i = 0; i < 8; i++) qr.set(s - 1 - i, 8, ((fmt >> i) & 1) != 0);
  for (int i = 8; i < 15; i++) qr.set(8, s - 15 + i, ((fmt >> i) & 1) != 0);
  qr.set(8, s - 8, true);  // dark module
}

inline int penaltyScore(const QrCode &qr) {
  int s = qr.size, score = 0;
  // Adjacent runs in rows & cols
  for (int y = 0; y < s; y++) {
    int run = 1;
    for (int x = 1; x < s; x++) {
      if (qr.get(x, y) == qr.get(x - 1, y)) { run++; if (run == 5) score += 3; else if (run > 5) score += 1; }
      else run = 1;
    }
  }
  for (int x = 0; x < s; x++) {
    int run = 1;
    for (int y = 1; y < s; y++) {
      if (qr.get(x, y) == qr.get(x, y - 1)) { run++; if (run == 5) score += 3; else if (run > 5) score += 1; }
      else run = 1;
    }
  }
  // 2x2 blocks
  for (int y = 0; y < s - 1; y++)
    for (int x = 0; x < s - 1; x++) {
      bool c = qr.get(x, y);
      if (c == qr.get(x + 1, y) && c == qr.get(x, y + 1) && c == qr.get(x + 1, y + 1)) score += 3;
    }
  return score;
}

}  // namespace qr_detail

inline bool qrEncode(const char *text, QrCode &out) {
  out = QrCode();
  if (!text) return false;
  size_t len = strlen(text);
  // Version 1..4 EC Level L capacities (1 RS block each)
  static const uint8_t VER_SIZE[4]  = { 21, 25, 29, 33 };
  static const uint8_t VER_DATA[4]  = { 19, 34, 55, 80 };
  static const uint8_t VER_EC[4]    = {  7, 10, 15, 20 };
  static const uint8_t VER_ALIGN[4] = {  0, 18, 22, 26 };

  int ver = -1;
  for (int v = 0; v < 4; v++) {
    if (len + 2 <= VER_DATA[v]) { ver = v; break; }
  }
  if (ver < 0) return false;

  const int sz = VER_SIZE[ver];
  const int dataCw = VER_DATA[ver];
  const int ecCw = VER_EC[ver];
  out.size = (uint8_t)sz;

  // Build data bitstream: mode 0100 (4b) + len (8b) + payload + terminator (4b) + pad
  uint8_t cw[100];
  memset(cw, 0, sizeof(cw));
  int bitPos = 0;
  auto pushBits = [&](uint32_t val, int nbits) {
    for (int i = nbits - 1; i >= 0; i--) {
      if ((val >> i) & 1u) cw[bitPos >> 3] |= (uint8_t)(1u << (7 - (bitPos & 7)));
      bitPos++;
    }
  };
  pushBits(0x4, 4);
  pushBits((uint32_t)len, 8);
  for (size_t i = 0; i < len; i++) pushBits((uint8_t)text[i], 8);
  int remBits = dataCw * 8 - bitPos;
  pushBits(0, remBits < 4 ? remBits : 4);
  while (bitPos & 7) pushBits(0, 1);
  int padIdx = 0;
  while (bitPos < dataCw * 8) {
    pushBits((padIdx++ & 1) ? 0x11 : 0xEC, 8);
  }
  qr_detail::rsCompute(cw, dataCw, cw + dataCw, ecCw);

  // Build function-module reservation map & base function patterns
  QrCode func;
  func.size = (uint8_t)sz;
  QrCode base;
  base.size = (uint8_t)sz;

  auto setFunc = [&](int x, int y, bool dark) {
    if (x < 0 || y < 0 || x >= sz || y >= sz) return;
    func.set(x, y, true);
    base.set(x, y, dark);
  };
  auto drawFinder = [&](int cx, int cy) {
    for (int dy = -4; dy <= 4; dy++) {
      for (int dx = -4; dx <= 4; dx++) {
        int x = cx + dx, y = cy + dy;
        if (x < 0 || y < 0 || x >= sz || y >= sz) continue;
        int d = (dx < 0 ? -dx : dx);
        int dyA = (dy < 0 ? -dy : dy);
        if (dyA > d) d = dyA;
        bool dark = (d != 2 && d != 4);
        setFunc(x, y, dark);
      }
    }
  };
  drawFinder(3, 3);
  drawFinder(sz - 4, 3);
  drawFinder(3, sz - 4);

  // Timing patterns
  for (int i = 0; i < sz; i++) {
    if (!func.get(i, 6)) setFunc(i, 6, (i % 2) == 0);
    if (!func.get(6, i)) setFunc(6, i, (i % 2) == 0);
  }
  // Alignment pattern (Versions 2..4 have a single center at (VER_ALIGN, VER_ALIGN))
  if (VER_ALIGN[ver] > 0) {
    int ac = VER_ALIGN[ver];
    for (int dy = -2; dy <= 2; dy++) {
      for (int dx = -2; dx <= 2; dx++) {
        int d = (dx < 0 ? -dx : dx);
        int dyA = (dy < 0 ? -dy : dy);
        if (dyA > d) d = dyA;
        setFunc(ac + dx, ac + dy, d != 1);
      }
    }
  }
  // Reserve format info areas (and dark module)
  for (int i = 0; i <= 8; i++) {
    if (!func.get(8, i)) setFunc(8, i, false);
    if (!func.get(i, 8)) setFunc(i, 8, false);
  }
  for (int i = sz - 8; i < sz; i++) {
    if (!func.get(i, 8)) setFunc(i, 8, false);
    if (!func.get(8, i)) setFunc(8, i, false);
  }

  // Place data+EC bits in zigzag order
  const int totalBits = (dataCw + ecCw) * 8;
  int bi = 0;
  for (int right = sz - 1; right >= 1; right -= 2) {
    if (right == 6) right = 5;
    for (int vert = 0; vert < sz; vert++) {
      for (int j = 0; j < 2; j++) {
        int x = right - j;
        bool upward = (((right + 1) & 2) == 0);
        int y = upward ? (sz - 1 - vert) : vert;
        if (!func.get(x, y)) {
          bool dark = false;
          if (bi < totalBits) {
            dark = ((cw[bi >> 3] >> (7 - (bi & 7))) & 1u) != 0;
            bi++;
          }
          base.set(x, y, dark);
        }
      }
    }
  }

  // Pick best mask 0..7
  int bestScore = 0x7FFFFFFF;
  for (int m = 0; m < 8; m++) {
    QrCode cand = base;
    for (int y = 0; y < sz; y++)
      for (int x = 0; x < sz; x++)
        if (!func.get(x, y) && qr_detail::maskBit(m, x, y))
          cand.set(x, y, !cand.get(x, y));
    qr_detail::placeFormat(cand, m);
    int sc = qr_detail::penaltyScore(cand);
    if (sc < bestScore) {
      bestScore = sc;
      out = cand;
    }
  }
  return true;
}
