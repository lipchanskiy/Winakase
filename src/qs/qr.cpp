// Reads QR codes (ISO/IEC 18004) for omarchy-capture-qr. Windows only reads them from a
// camera it drives itself, not from a picture.

#include "qr.h"

#include <QPointF>
#include <QStringDecoder>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <optional>
#include <vector>

namespace winakase::qs::qr {
namespace {

using Bytes = std::vector<uint8_t>;

struct Bits { // a picture, dark is 1
  int w = 0, h = 0;
  Bytes dark;
  bool at(int x, int y) const { return x >= 0 && y >= 0 && x < w && y < h && dark[size_t(y) * w + x]; }
};

struct Matrix {
  int size = 0;
  Bytes dark;
  uint8_t at(int row, int col) const { return dark[size_t(row) * size + col]; }
};

// ---------------------------------------------------------------- the code's contents

struct Field { // GF(256) over x^8+x^4+x^3+x^2+1
  std::array<uint8_t, 512> exp{};
  std::array<int, 256> log{};
  Field() {
    int x = 1;
    for (int i = 0; i < 255; i++) {
      exp[i] = exp[i + 255] = uint8_t(x);
      log[x] = i;
      x = x << 1 ^ (x & 0x80 ? 0x11d : 0);
    }
  }
  uint8_t mul(uint8_t a, uint8_t b) const { return a && b ? exp[log[a] + log[b]] : 0; }
  uint8_t div(uint8_t a, uint8_t b) const { return a ? exp[log[a] + 255 - log[b]] : 0; }
};
const Field& field() {
  static const Field f;
  return f;
}

// Reed-Solomon: puts right up to parity / 2 wrong bytes.
bool repair(Bytes& block, int parity) {
  const Field& f = field();
  const int n = int(block.size());
  const auto syndromes = [&](Bytes& s) {
    bool clean = true;
    for (int i = 0; i < parity; i++) {
      uint8_t sum = 0;
      for (const uint8_t b : block) sum = f.mul(sum, f.exp[i]) ^ b;
      s[i] = sum;
      clean &= !sum;
    }
    return clean;
  };
  Bytes s(parity);
  if (syndromes(s)) return true;
  // Berlekamp-Massey: the polynomial whose roots are where the errors are.
  Bytes sigma(parity + 1), before(parity + 1);
  sigma[0] = before[0] = 1;
  int length = 0, shift = 1;
  uint8_t last = 1;
  for (int i = 0; i < parity; i++) {
    uint8_t d = s[i];
    for (int j = 1; j <= length; j++) d ^= f.mul(sigma[j], s[i - j]);
    if (!d) {
      shift++;
      continue;
    }
    const Bytes old = sigma;
    const uint8_t factor = f.div(d, last);
    for (int j = 0; j + shift <= parity; j++) sigma[j + shift] ^= f.mul(factor, before[j]);
    if (2 * length <= i) {
      length = i + 1 - length;
      before = old;
      last = d;
      shift = 1;
    } else shift++;
  }
  if (length * 2 > parity) return false;
  Bytes omega(parity);
  for (int i = 0; i < parity; i++)
    for (int j = 0; j <= std::min(i, length); j++) omega[i] ^= f.mul(sigma[j], s[i - j]);
  int found = 0;
  for (int place = 0; place < n; place++) { // counted from the end
    const int inverse = (255 - place % 255) % 255;
    uint8_t value = 0, slope = 0, top = 0;
    for (int j = 0; j <= length; j++) {
      const uint8_t term = f.mul(sigma[j], f.exp[j * inverse % 255]);
      value ^= term;
      if (j & 1) slope ^= term; // times x, which the numerator makes up for
    }
    if (value) continue;
    if (!slope) return false;
    for (int j = 0; j < parity; j++) top ^= f.mul(omega[j], f.exp[j * inverse % 255]);
    block[n - 1 - place] ^= f.div(top, slope);
    found++;
  }
  return found == length && syndromes(s);
}

constexpr uint8_t kParity[4][41] = { // correction bytes of a block, for L M Q H
    {0, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
    {0, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {0, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30}};
constexpr uint8_t kBlocks[4][41] = {
    {0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25},
    {0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
    {0, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
    {0, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81}};

std::vector<int> alignments(int version) {
  if (version == 1) return {};
  const int count = version / 7 + 2, step = version == 32 ? 26 : (version * 4 + count * 2 + 1) / (count * 2 - 2) * 2;
  std::vector<int> at{6};
  for (int i = count - 2; i >= 0; i--) at.push_back(version * 4 + 10 - i * step);
  return at;
}

// Modules that say nothing: finders, timing, alignment, format and version.
Bytes reserved(int version) {
  const int n = version * 4 + 17;
  Bytes out(size_t(n) * n);
  const auto fill = [&](int row, int col, int h, int w) {
    for (int r = std::max(0, row); r < std::min(n, row + h); r++)
      for (int c = std::max(0, col); c < std::min(n, col + w); c++) out[size_t(r) * n + c] = 1;
  };
  fill(0, 0, 9, 9);
  fill(0, n - 8, 9, 8);
  fill(n - 8, 0, 8, 9);
  fill(6, 0, 1, n);
  fill(0, 6, n, 1);
  const auto at = alignments(version);
  for (const int r : at)
    for (const int c : at)
      if (!((r == 6 && (c == 6 || c == n - 7)) || (r == n - 7 && c == 6))) fill(r - 2, c - 2, 5, 5);
  if (version >= 7) fill(0, n - 11, 6, 3), fill(n - 11, 0, 3, 6);
  return out;
}

// The level (0 L, 1 M, 2 Q, 3 H) and the mask, from whichever copy is nearer to a real one.
std::optional<std::pair<int, int>> format(const Matrix& m) {
  static constexpr int row[15] = {8, 8, 8, 8, 8, 8, 8, 8, 7, 5, 4, 3, 2, 1, 0}, col[15] = {0, 1, 2, 3, 4, 5, 7, 8, 8, 8, 8, 8, 8, 8, 8};
  int one = 0, two = 0;
  for (int i = 0; i < 15; i++) {
    one = one << 1 | m.at(row[i], col[i]);
    two = two << 1 | (i < 7 ? m.at(m.size - 1 - i, 8) : m.at(8, m.size - 15 + i));
  }
  int best = 4, value = -1;
  for (int data = 0; data < 32; data++) {
    int rest = data;
    for (int i = 0; i < 10; i++) rest = rest << 1 ^ (rest >> 9) * 0x537;
    const int word = (data << 10 | rest) ^ 0x5412;
    for (const int read : {one, two})
      if (const int wrong = std::popcount(unsigned(read ^ word)); wrong < best) best = wrong, value = data;
  }
  if (value < 0) return {};
  static constexpr int level[4] = {1, 0, 3, 2};
  return std::pair{level[value >> 3], value & 7};
}

bool masked(int mask, int r, int c) {
  switch (mask) {
  case 0: return (r + c) % 2 == 0;
  case 1: return r % 2 == 0;
  case 2: return c % 3 == 0;
  case 3: return (r + c) % 3 == 0;
  case 4: return (r / 2 + c / 3) % 2 == 0;
  case 5: return r * c % 2 + r * c % 3 == 0;
  case 6: return (r * c % 2 + r * c % 3) % 2 == 0;
  default: return ((r + c) % 2 + r * c % 3) % 2 == 0;
  }
}

QString text(const Bytes& data, int version) {
  size_t at = 0;
  const size_t end = data.size() * 8;
  const auto take = [&](int bits) {
    int v = 0;
    for (; bits > 0; bits--, at++) v = v << 1 | (at < end ? data[at / 8] >> (7 - at % 8) & 1 : 0);
    return v;
  };
  const int size = version < 10 ? 0 : version < 27 ? 1 : 2;
  QString out;
  QByteArray raw; // neighbouring byte parts are one text
  int charset = 0;
  const auto flush = [&] {
    if (raw.isEmpty()) return;
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString decoded = utf8(raw);
    out += charset == 26 || !utf8.hasError() ? decoded : QString::fromLatin1(raw);
    raw.clear();
  };
  while (at + 4 <= end) {
    const int mode = take(4);
    if (!mode) break;
    if (mode == 4) {
      const int n = take(size ? 16 : 8);
      if (at + size_t(n) * 8 > end) return {};
      for (int i = 0; i < n; i++) raw += char(take(8));
      continue;
    }
    flush();
    if (mode == 7) {
      const int first = take(8);
      charset = !(first & 0x80) ? first : !(first & 0x40) ? (first & 0x3f) << 8 | take(8) : (first & 0x1f) << 16 | take(16);
    } else if (mode == 1) {
      int n = take(10 + size * 2);
      for (; n > 0 && at < end; n -= 3) out += QString::number(take(n >= 3 ? 10 : n == 2 ? 7 : 4)).rightJustified(std::min(n, 3), QLatin1Char('0'));
    } else if (mode == 2) {
      static constexpr char set[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
      int n = take(9 + size * 2);
      for (; n > 0 && at < end; n -= 2) {
        const int v = take(n >= 2 ? 11 : 6);
        if (v >= (n >= 2 ? 45 * 45 : 45)) return {};
        if (n >= 2) out += QLatin1Char(set[v / 45]);
        out += QLatin1Char(set[v % 45]);
      }
    } else if (mode == 8) {
      QByteArray sjis;
      for (int n = take(8 + size * 2); n > 0 && at < end; n--) {
        const int v = take(13), word = (v / 0xc0 << 8 | v % 0xc0) + (v / 0xc0 < 0x1f ? 0x8140 : 0xc140);
        sjis += char(word >> 8);
        sjis += char(word);
      }
      out += QStringDecoder("Shift_JIS")(sjis);
    } else if (mode == 5) {} // GS1: only says how to read it
    else if (mode == 9) take(8);
    else if (mode == 3) take(16);
    else return {};
  }
  flush();
  return out;
}

QString decode(const Matrix& m) {
  const int version = (m.size - 17) / 4;
  const auto form = format(m);
  if (!form) return {};
  const auto [level, mask] = *form;
  const Bytes skip = reserved(version);
  Bytes all;
  int bits = 0, value = 0;
  bool up = true;
  for (int right = m.size - 1; right > 0; right -= 2, up = !up) {
    if (right == 6) right--;
    for (int i = 0; i < m.size; i++) {
      const int r = up ? m.size - 1 - i : i;
      for (const int c : {right, right - 1}) {
        if (skip[size_t(r) * m.size + c]) continue;
        value = value << 1 | (m.at(r, c) ^ int(masked(mask, r, c)));
        if (++bits % 8 == 0) all.push_back(uint8_t(value)), value = 0;
      }
    }
  }
  // Blocks are laid out byte by byte in turns; the later ones may be a byte longer.
  const int blocks = kBlocks[level][version], parity = kParity[level][version], total = int(all.size());
  const int shortOnes = blocks - total % blocks, data = total / blocks - parity;
  std::vector<Bytes> parts(blocks);
  size_t at = 0;
  for (int i = 0; i <= data; i++)
    for (int b = 0; b < blocks; b++)
      if (i < data || b >= shortOnes) parts[b].push_back(all[at++]);
  for (int i = 0; i < parity; i++)
    for (auto& part : parts) part.push_back(all[at++]);
  Bytes said;
  for (auto& part : parts) {
    if (!repair(part, parity)) return {};
    said.insert(said.end(), part.begin(), part.end() - parity);
  }
  return text(said, version);
}

// ---------------------------------------------------------------- finding it

struct Finder {
  double x, y, module;
  int seen = 1;
};

// The middle of a 1:1:3:1:1 run through x,y in the direction dx,dy, and its module's size.
std::optional<std::pair<double, double>> cross(const Bits& b, int x, int y, int dx, int dy, double module) {
  if (!b.at(x, y)) return {};
  int run[5]{};
  const int most = int(module * 5) + 2;
  int back = 0, on = 1;
  for (int k = 2; k >= 0; k--)
    for (; b.at(x - (back + 1) * dx, y - (back + 1) * dy) == (k % 2 == 0) && run[k] < most; back++) {
      const int px = x - (back + 1) * dx, py = y - (back + 1) * dy;
      if (px < 0 || py < 0 || px >= b.w || py >= b.h) break;
      run[k]++;
    }
  const int half = run[2];
  run[2]++;
  for (int k = 2; k < 5; k++)
    for (; b.at(x + on * dx, y + on * dy) == (k % 2 == 0) && run[k] < most; on++) {
      const int px = x + on * dx, py = y + on * dy;
      if (px >= b.w || py >= b.h) break;
      run[k]++;
    }
  const double unit = (run[0] + run[1] + run[2] + run[3] + run[4]) / 7.0, slack = std::max(unit * 0.6, 1.0);
  for (int k = 0; k < 5; k++)
    if (!run[k] || std::abs(run[k] - unit * (k == 2 ? 3 : 1)) > slack * (k == 2 ? 2 : 1)) return {};
  return std::pair{(dx ? x : y) - half + (run[2] - 1) / 2.0, unit};
}

std::vector<Finder> finders(const Bits& b) {
  std::vector<Finder> found;
  for (int y = 0; y < b.h; y++) {
    int start[6]{}, count = 0; // where the last runs began
    for (int x = 0; x <= b.w; x++) {
      if (x < b.w && x > 0 && b.at(x, y) == b.at(x - 1, y)) continue;
      if (x == 0) {
        start[5] = 0;
        count = 1;
        continue;
      }
      if (count >= 5 && b.at(x - 1, y)) {
        const double unit = (x - start[1]) / 7.0, slack = std::max(unit * 0.6, 1.0);
        const int run[5] = {start[2] - start[1], start[3] - start[2], start[4] - start[3], start[5] - start[4], x - start[5]};
        bool fits = unit >= 1;
        for (int k = 0; k < 5; k++) fits &= std::abs(run[k] - unit * (k == 2 ? 3 : 1)) <= slack * (k == 2 ? 2 : 1);
        if (fits) {
          const double cx = (start[3] + start[4] - 1) / 2.0;
          if (const auto v = cross(b, int(std::lround(cx)), y, 0, 1, unit))
            if (const auto h = cross(b, int(std::lround(cx)), int(std::lround(v->first)), 1, 0, unit)) {
              const Finder f{h->first, v->first, (h->second + v->second) / 2};
              const auto same = std::find_if(found.begin(), found.end(), [&](const Finder& o) { return std::hypot(o.x - f.x, o.y - f.y) < o.module * 2; });
              if (same == found.end()) found.push_back(f);
              else {
                same->x += (f.x - same->x) / ++same->seen;
                same->y += (f.y - same->y) / same->seen;
                same->module += (f.module - same->module) / same->seen;
              }
            }
        }
      }
      if (x == b.w) break;
      std::copy(start + 1, start + 6, start);
      start[5] = x;
      count++;
    }
  }
  std::sort(found.begin(), found.end(), [](const Finder& a, const Finder& c) { return a.seen > c.seen; });
  if (found.size() > 12) found.resize(12);
  return found;
}

// The modules, read at their middles between three finders; the fourth corner follows from them.
Matrix sample(const Bits& b, QPointF corner, QPointF right, QPointF below, int size) {
  Matrix m{size, Bytes(size_t(size) * size)};
  const double across = size - 7;
  const QPointF col = (right - corner) / across, row = (below - corner) / across;
  for (int r = 0; r < size; r++)
    for (int c = 0; c < size; c++) {
      const QPointF p = corner + col * (c - 3) + row * (r - 3);
      m.dark[size_t(r) * size + c] = b.at(int(std::lround(p.x())), int(std::lround(p.y())));
    }
  return m;
}

QString find(const Bits& b) {
  const auto all = finders(b);
  for (const Finder& a : all)
    for (const Finder& r : all)
      for (const Finder& d : all) {
        if (&a == &r || &a == &d || &r == &d) continue;
        const QPointF corner(a.x, a.y), u(r.x - a.x, r.y - a.y), v(d.x - a.x, d.y - a.y);
        const double lu = std::hypot(u.x(), u.y()), lv = std::hypot(v.x(), v.y()), turn = u.x() * v.y() - u.y() * v.x();
        // Two equal sides and a right angle, the right way round (a mirrored one isn't ours).
        if (turn <= 0 || std::abs(lu - lv) > 0.2 * lu || turn < 0.9 * lu * lv) continue;
        const double module = (a.module + r.module + d.module) / 3;
        if (std::max({a.module, r.module, d.module}) > 1.6 * std::min({a.module, r.module, d.module})) continue;
        // Across a turned code the runs are longer than its modules.
        const double lean = std::max(std::abs(u.x()), std::abs(u.y())) / lu;
        const int guess = int(std::lround(((lu + lv) / 2 / (module * lean) + 7 - 17) / 4));
        for (const int step : {0, 1, -1, 2, -2}) {
          const int version = guess + step;
          if (version < 1 || version > 40) continue;
          if (const QString said = decode(sample(b, corner, {r.x, r.y}, {d.x, d.y}, version * 4 + 17)); !said.isEmpty()) return said;
        }
      }
  return {};
}

} // namespace

QString read(const QImage& picture) {
  if (picture.isNull()) return {};
  QImage image = picture.convertToFormat(QImage::Format_ARGB32);
  if (std::max(image.width(), image.height()) > 4000) image = image.scaled(4000, 4000, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  // Modules of a pixel or two are found better at a larger size.
  for (const int zoom : {1, 3}) {
    if (zoom > 1 && std::max(image.width(), image.height()) > 1200) break;
    const QImage gray = image.scaled(image.size() * zoom, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_Grayscale8);
    std::array<double, 256> count{};
    for (int y = 0; y < gray.height(); y++)
      for (int x = 0; x < gray.width(); x++) count[gray.constScanLine(y)[x]]++;
    // Otsu: the level that tells dark from light best.
    double total = double(gray.width()) * gray.height(), sum = 0, below = 0, under = 0, best = -1;
    for (int i = 0; i < 256; i++) sum += i * count[i];
    int level = 127;
    for (int i = 0; i < 255; i++) {
      under += count[i];
      below += i * count[i];
      if (!under || under == total) continue;
      const double apart = below / under - (sum - below) / (total - under), score = under * (total - under) * apart * apart;
      if (score > best) best = score, level = i;
    }
    for (const bool lightOnDark : {false, true}) {
      Bits b{gray.width(), gray.height(), Bytes(size_t(gray.width()) * gray.height())};
      for (int y = 0; y < b.h; y++)
        for (int x = 0; x < b.w; x++) b.dark[size_t(y) * b.w + x] = (gray.constScanLine(y)[x] <= level) != lightOnDark;
      if (const QString said = find(b); !said.isEmpty()) return said;
    }
  }
  return {};
}

} // namespace winakase::qs::qr
