// QR codes (ISO/IEC 18004), as much as a Wi-Fi network needs: bytes, error correction L,
// up to version 13 (425 bytes).

#include "own.h"

#include <climits>
#include <cstdint>
#include <cstdlib>

namespace winakase::own {

namespace {

constexpr int kEcc[] = {7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26}; // per block, version 1 on
constexpr int kBlocks[] = {1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4};

using Grid = std::vector<std::vector<bool>>;

// Modules left for data and error correction.
int rawBits(int version) {
  int bits = (16 * version + 128) * version + 64;
  if (version >= 2) {
    const int align = version / 7 + 2;
    bits -= (25 * align - 10) * align - 55;
    if (version >= 7) bits -= 36;
  }
  return bits;
}

uint8_t multiply(uint8_t a, uint8_t b) { // in GF(256), modulo 0x11D
  int product = 0;
  for (int i = 7; i >= 0; i--) {
    product = (product << 1) ^ ((product >> 7) * 0x11D);
    product ^= ((b >> i) & 1) * a;
  }
  return uint8_t(product);
}

std::vector<uint8_t> correction(const std::vector<uint8_t>& data, int degree) {
  std::vector<uint8_t> divisor(size_t(degree), 0), rest(size_t(degree), 0);
  divisor.back() = 1;
  for (uint8_t i = 0, root = 1; i < degree; i++, root = multiply(root, 2)) {
    for (int j = 0; j < degree; j++) {
      divisor[size_t(j)] = multiply(divisor[size_t(j)], root);
      if (j + 1 < degree) divisor[size_t(j)] ^= divisor[size_t(j) + 1];
    }
  }
  for (const uint8_t byte : data) {
    const uint8_t factor = byte ^ rest.front();
    rest.erase(rest.begin());
    rest.push_back(0);
    for (size_t i = 0; i < rest.size(); i++) rest[i] ^= multiply(divisor[i], factor);
  }
  return rest;
}

struct Code {
  int version, size;
  Grid dark, fixed;

  explicit Code(int v) : version(v), size(v * 4 + 17), dark(size_t(size), std::vector<bool>(size_t(size))), fixed(dark) {
    for (int i = 0; i < size; i++) {
      set(6, i, i % 2 == 0);
      set(i, 6, i % 2 == 0);
    }
    for (const auto& [cx, cy] : {std::pair{3, 3}, std::pair{size - 4, 3}, std::pair{3, size - 4}})
      for (int dy = -4; dy <= 4; dy++)
        for (int dx = -4; dx <= 4; dx++) {
          const int ring = std::max(std::abs(dx), std::abs(dy)), x = cx + dx, y = cy + dy;
          if (x >= 0 && x < size && y >= 0 && y < size) set(x, y, ring != 2 && ring != 4);
        }
    std::vector<int> places;
    if (version > 1) {
      const int count = version / 7 + 2, step = (version * 8 + count * 3 + 5) / (count * 4 - 4) * 2;
      for (int i = 0, at = size - 7; i < count - 1; i++, at -= step) places.insert(places.begin(), at);
      places.insert(places.begin(), 6);
    }
    for (size_t i = 0; i < places.size(); i++)
      for (size_t j = 0; j < places.size(); j++) {
        const size_t last = places.size() - 1;
        if ((i == 0 && j == 0) || (i == 0 && j == last) || (i == last && j == 0)) continue;
        for (int dy = -2; dy <= 2; dy++)
          for (int dx = -2; dx <= 2; dx++) set(places[i] + dx, places[j] + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
      }
    format(0); // keeps its place
    if (version >= 7) {
      int rest = version;
      for (int i = 0; i < 12; i++) rest = (rest << 1) ^ ((rest >> 11) * 0x1F25);
      const long bits = long(version) << 12 | rest;
      for (int i = 0; i < 18; i++) {
        const int a = size - 11 + i % 3, b = i / 3;
        set(a, b, (bits >> i) & 1);
        set(b, a, (bits >> i) & 1);
      }
    }
  }

  void set(int x, int y, bool value) {
    dark[size_t(y)][size_t(x)] = value;
    fixed[size_t(y)][size_t(x)] = true;
  }

  void format(int mask) {
    const int data = 1 << 3 | mask; // 1: error correction L
    int rest = data;
    for (int i = 0; i < 10; i++) rest = (rest << 1) ^ ((rest >> 9) * 0x537);
    const int bits = (data << 10 | rest) ^ 0x5412;
    const auto bit = [bits](int i) { return bool((bits >> i) & 1); };
    for (int i = 0; i <= 5; i++) set(8, i, bit(i));
    set(8, 7, bit(6));
    set(8, 8, bit(7));
    set(7, 8, bit(8));
    for (int i = 9; i < 15; i++) set(14 - i, 8, bit(i));
    for (int i = 0; i < 8; i++) set(size - 1 - i, 8, bit(i));
    for (int i = 8; i < 15; i++) set(8, size - 15 + i, bit(i));
    set(8, size - 8, true);
  }

  void place(const std::vector<uint8_t>& words) {
    size_t i = 0;
    for (int right = size - 1; right >= 1; right -= 2) {
      if (right == 6) right = 5;
      for (int step = 0; step < size; step++)
        for (int j = 0; j < 2; j++) {
          const int x = right - j, y = ((right + 1) & 2) == 0 ? size - 1 - step : step;
          if (fixed[size_t(y)][size_t(x)] || i >= words.size() * 8) continue;
          dark[size_t(y)][size_t(x)] = (words[i / 8] >> (7 - i % 8)) & 1;
          i++;
        }
    }
  }

  void apply(int mask) { // twice takes it off again
    for (int y = 0; y < size; y++)
      for (int x = 0; x < size; x++) {
        bool flip = false;
        switch (mask) {
        case 0: flip = (x + y) % 2 == 0; break;
        case 1: flip = y % 2 == 0; break;
        case 2: flip = x % 3 == 0; break;
        case 3: flip = (x + y) % 3 == 0; break;
        case 4: flip = (x / 3 + y / 2) % 2 == 0; break;
        case 5: flip = x * y % 2 + x * y % 3 == 0; break;
        case 6: flip = (x * y % 2 + x * y % 3) % 2 == 0; break;
        case 7: flip = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
        }
        if (flip && !fixed[size_t(y)][size_t(x)]) dark[size_t(y)][size_t(x)] = !dark[size_t(y)][size_t(x)];
      }
  }

  // How hard it is to read: runs, blocks and an uneven share of dark.
  int penalty() const {
    int result = 0, count = 0;
    for (const bool across : {true, false})
      for (int a = 0; a < size; a++)
        for (int b = 0, run = 0; b < size; b++) {
          const auto at = [&](int k) { return bool(across ? dark[size_t(a)][size_t(k)] : dark[size_t(k)][size_t(a)]); };
          run = b && at(b) == at(b - 1) ? run + 1 : 1;
          if (run == 5) result += 3;
          else if (run > 5) result++;
        }
    for (int y = 0; y < size; y++)
      for (int x = 0; x < size; x++) {
        const bool c = dark[size_t(y)][size_t(x)];
        count += c;
        if (x + 1 < size && y + 1 < size && c == dark[size_t(y)][size_t(x) + 1] && c == dark[size_t(y) + 1][size_t(x)] && c == dark[size_t(y) + 1][size_t(x) + 1]) result += 3;
      }
    return result + std::abs(count * 20 - size * size * 10) / (size * size) * 10;
  }
};

} // namespace

std::vector<std::vector<bool>> qrCode(const std::string& text, int mask) {
  int version = 1, capacity = 0;
  for (;; version++) {
    if (version > int(std::size(kEcc))) return {};
    capacity = rawBits(version) / 8 - kEcc[version - 1] * kBlocks[version - 1];
    if (4 + (version < 10 ? 8 : 16) + int(text.size()) * 8 <= capacity * 8) break;
  }
  std::vector<bool> bits;
  const auto append = [&bits](unsigned value, int count) {
    for (int i = count - 1; i >= 0; i--) bits.push_back((value >> i) & 1);
  };
  append(4, 4);
  append(unsigned(text.size()), version < 10 ? 8 : 16);
  for (const char c : text) append(uint8_t(c), 8);
  append(0, std::min(4, capacity * 8 - int(bits.size())));
  append(0, (8 - int(bits.size() % 8)) % 8);
  for (uint8_t pad = 0xEC; int(bits.size()) < capacity * 8; pad ^= 0xEC ^ 0x11) append(pad, 8);
  std::vector<uint8_t> data(bits.size() / 8);
  for (size_t i = 0; i < bits.size(); i++) data[i / 8] |= uint8_t(bits[i] << (7 - i % 8));

  // In blocks, each with its own correction, a byte of each in turn.
  const int blocks = kBlocks[version - 1], ecc = kEcc[version - 1], raw = rawBits(version) / 8, shorter = blocks - raw % blocks, length = raw / blocks;
  std::vector<std::vector<uint8_t>> parts, fixes;
  for (int i = 0, at = 0; i < blocks; i++) {
    const int size = length - ecc + (i < shorter ? 0 : 1);
    parts.emplace_back(data.begin() + at, data.begin() + at + size);
    fixes.push_back(correction(parts.back(), ecc));
    at += size;
  }
  std::vector<uint8_t> words;
  for (size_t i = 0; i <= size_t(length - ecc); i++)
    for (const auto& part : parts) if (i < part.size()) words.push_back(part[i]);
  for (size_t i = 0; i < size_t(ecc); i++)
    for (const auto& fix : fixes) words.push_back(fix[i]);

  Code code(version);
  code.place(words);
  if (mask < 0) {
    int best = INT_MAX;
    for (int m = 0; m < 8; m++) {
      code.format(m);
      code.apply(m);
      if (const int p = code.penalty(); p < best) best = p, mask = m;
      code.apply(m);
    }
  }
  code.format(mask);
  code.apply(mask);
  return code.dark;
}

} // namespace winakase::own
