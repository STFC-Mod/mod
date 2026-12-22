#include "haven/texture.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace
{
using Texel  = std::array<uint8_t, 4>;
using Block  = std::array<Texel, 16>;
using Colour = std::array<float, 3>;

constexpr int32_t kDxt1 = 10, kDxt5 = 12, kBc7 = 25;

// --- DXT ---

Texel Expand565(uint32_t packed)
{
  const auto red = packed >> 11, green = (packed >> 5) & 63, blue = packed & 31;
  return {static_cast<uint8_t>(red << 3 | red >> 2), static_cast<uint8_t>(green << 2 | green >> 4),
          static_cast<uint8_t>(blue << 3 | blue >> 2), 255};
}

// The four colours of a block. DXT5 has no transparent one.
std::array<Texel, 4> DxtPalette(uint32_t first, uint32_t second, bool dxt1)
{
  std::array<Texel, 4> palette{Expand565(first), Expand565(second), Texel{0, 0, 0, 255}, Texel{0, 0, 0, 255}};
  const bool           transparent = dxt1 && first <= second;
  for (size_t i = 0; i < 3; ++i) {
    const int a = palette[0][i], b = palette[1][i];
    palette[2][i] = static_cast<uint8_t>(transparent ? (a + b) / 2 : (2 * a + b) / 3);
    palette[3][i] = static_cast<uint8_t>(transparent ? 0 : (a + 2 * b) / 3);
  }
  if (transparent)
    palette[3][3] = 0;
  return palette;
}

void UnpackDxtColours(const uint8_t* from, bool dxt1, Block& block)
{
  const auto palette = DxtPalette(from[0] | from[1] << 8, from[2] | from[3] << 8, dxt1);
  for (size_t i = 0; i < 16; ++i)
    block[i] = palette[(from[4 + i / 4] >> (2 * (i % 4))) & 3];
}

std::array<uint8_t, 8> DxtAlphas(int first, int second)
{
  std::array<uint8_t, 8> alphas{static_cast<uint8_t>(first), static_cast<uint8_t>(second)};
  const int              steps = first > second ? 7 : 5;
  for (int i = 1; i < steps; ++i)
    alphas[static_cast<size_t>(i + 1)] = static_cast<uint8_t>(((steps - i) * first + i * second) / steps);
  if (steps == 5)
    alphas[7] = 255;
  return alphas;
}

void UnpackDxtAlpha(const uint8_t* from, Block& block)
{
  const auto alphas  = DxtAlphas(from[0], from[1]);
  uint64_t   indices = 0;
  for (size_t i = 0; i < 6; ++i)
    indices |= uint64_t{from[2 + i]} << (8 * i);
  for (size_t i = 0; i < 16; ++i)
    block[i][3] = alphas[(indices >> (3 * i)) & 7];
}

// --- BC7 ---

struct Bc7Mode {
  int subsets, partition_bits, rotation_bits, selector_bits, colour_bits, alpha_bits, end_bits, shared_bits, index_bits,
      second_index_bits;
};
constexpr Bc7Mode kBc7Modes[8] = {
    {3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, {2, 6, 0, 0, 6, 0, 0, 1, 3, 0}, {3, 6, 0, 0, 5, 0, 0, 0, 2, 0},
    {2, 6, 0, 0, 7, 0, 1, 0, 2, 0}, {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, {1, 0, 2, 0, 7, 8, 0, 0, 2, 2},
    {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, {2, 6, 0, 0, 5, 5, 1, 0, 2, 0},
};

// Which of two parts each texel belongs to, one bit each.
constexpr uint16_t kBc7Halves[64] = {
    0xCCCC, 0x8888, 0xEEEE, 0xECC8, 0xC880, 0xFEEC, 0xFEC8, 0xEC80, 0xC800, 0xFFEC, 0xFE80, 0xE800, 0xFFE8,
    0xFF00, 0xFFF0, 0xF000, 0xF710, 0x008E, 0x7100, 0x08CE, 0x008C, 0x7310, 0x3100, 0x8CCE, 0x088C, 0x3110,
    0x6666, 0x366C, 0x17E8, 0x0FF0, 0x718E, 0x399C, 0xAAAA, 0xF0F0, 0x5A5A, 0x33CC, 0x3C3C, 0x55AA, 0x9696,
    0xA55A, 0x73CE, 0x13C8, 0x324C, 0x3BDC, 0x6996, 0xC33C, 0x9966, 0x0660, 0x0272, 0x04E4, 0x4E40, 0x2720,
    0xC936, 0x936C, 0x39C6, 0x639C, 0x9336, 0x9CC6, 0x817E, 0xE718, 0xCCF0, 0x0FCC, 0x7744, 0xEE22,
};
// Which of three, two bits each.
constexpr uint32_t kBc7Thirds[64] = {
    0xAA685050, 0x6A5A5040, 0x5A5A4200, 0x5450A0A8, 0xA5A50000, 0xA0A05050, 0x5555A0A0, 0x5A5A5050,
    0xAA550000, 0xAA555500, 0xAAAA5500, 0x90909090, 0x94949494, 0xA4A4A4A4, 0xA9A59450, 0x2A0A4250,
    0xA5945040, 0x0A425054, 0xA5A5A500, 0x55A0A0A0, 0xA8A85454, 0x6A6A4040, 0xA4A45000, 0x1A1A0500,
    0x0050A4A4, 0xAAA59090, 0x14696914, 0x69691400, 0xA08585A0, 0xAA821414, 0x50A4A450, 0x6A5A0200,
    0xA9A58000, 0x5090A0A8, 0xA8A09050, 0x24242424, 0x00AA5500, 0x24924924, 0x24499224, 0x50A50A50,
    0x500AA550, 0xAAAA4444, 0x66660000, 0xA5A0A5A0, 0x50A050A0, 0x69286928, 0x44AAAA44, 0x66666600,
    0xAA444444, 0x54A854A8, 0x95809580, 0x96969600, 0xA85454A8, 0x80959580, 0xAA141414, 0x96960000,
    0xAAAA1414, 0xA05050A0, 0xA0A5A5A0, 0x96000000, 0x40804080, 0xA9A8A9A8, 0xAAAAAA44, 0x2A4A5254,
};
// The texel of the second part, and of the second and third of three, whose index is one bit shorter.
constexpr uint8_t kBc7HalfAnchors[64]     = {15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
                                             15, 2,  8,  2,  2,  8,  8,  15, 2,  8,  2,  2,  8,  8,  2,  2,
                                             15, 15, 6,  8,  2,  8,  15, 15, 2,  8,  2,  2,  2,  15, 15, 6,
                                             6,  2,  6,  8,  15, 15, 2,  2,  15, 15, 15, 15, 15, 2,  2,  15};
constexpr uint8_t kBc7ThirdAnchors[2][64] = {
    {3,  3,  15, 15, 8, 3,  15, 15, 8,  8,  6, 6,  6, 5,  3, 3,  3,  3,  8,  15, 3,  3,
     6,  10, 5,  8,  8, 6,  8,  5,  15, 15, 8, 15, 3, 5,  6, 10, 8,  15, 15, 3,  15, 5,
     15, 15, 15, 15, 3, 15, 5,  5,  5,  8,  5, 10, 5, 10, 8, 13, 15, 12, 3,  3},
    {15, 8, 8, 3,  15, 15, 3,  8,  15, 15, 15, 15, 15, 15, 15, 8,  15, 8,  15, 3,  15, 8,
     15, 8, 3, 15, 6,  10, 15, 15, 10, 8,  15, 3,  15, 10, 10, 8,  9,  10, 6,  15, 8,  15,
     3,  6, 6, 8,  15, 3,  15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3,  15, 15, 8}};

int Bc7Weight(int index, int bits)
{
  constexpr int kTwo[]   = {0, 21, 43, 64};
  constexpr int kThree[] = {0, 9, 18, 27, 37, 46, 55, 64};
  constexpr int kFour[]  = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
  return bits == 2 ? kTwo[index] : bits == 3 ? kThree[index] : kFour[index];
}

void UnpackBc7(const uint8_t* from, Block& block)
{
  size_t     at   = 0;
  const auto bits = [&](int count) {
    int value = 0;
    for (int i = 0; i < count; ++i, ++at)
      value |= ((from[at / 8] >> (at % 8)) & 1) << i;
    return value;
  };
  size_t number = 0;
  while (number < 8 && bits(1) == 0)
    ++number;
  if (number == 8) {
    block.fill({});
    return;
  }
  const auto& mode      = kBc7Modes[number];
  const auto  partition = static_cast<size_t>(bits(mode.partition_bits));
  const int   rotation = bits(mode.rotation_bits), selector = bits(mode.selector_bits);
  const int   ends = mode.subsets * 2;

  int end_points[6][4];
  for (int part = 0; part < 4; ++part)
    for (int end = 0; end < ends; ++end)
      end_points[end][part] = part < 3 ? bits(mode.colour_bits) : mode.alpha_bits ? bits(mode.alpha_bits) : 255;
  // An extra lowest bit, for each end point or for both of a part.
  int extra[6] = {};
  if (mode.end_bits)
    for (int end = 0; end < ends; ++end)
      extra[end] = bits(1);
  else if (mode.shared_bits)
    for (int end = 0; end < ends; end += 2)
      extra[end] = extra[end + 1] = bits(1);
  const int extra_bits = mode.end_bits | mode.shared_bits;
  for (int end = 0; end < ends; ++end) {
    for (int part = 0; part < (mode.alpha_bits ? 4 : 3); ++part) {
      const int size  = (part < 3 ? mode.colour_bits : mode.alpha_bits) + extra_bits;
      int       value = extra_bits ? end_points[end][part] << 1 | extra[end] : end_points[end][part];
      value <<= 8 - size;
      end_points[end][part] = value | value >> size;
    }
  }

  std::array<int, 16> subsets{}, indices{}, second{};
  for (size_t i = 0; i < 16; ++i) {
    if (mode.subsets == 2)
      subsets[i] = (kBc7Halves[partition] >> i) & 1;
    else if (mode.subsets == 3)
      subsets[i] = (kBc7Thirds[partition] >> (2 * i)) & 3;
  }
  for (size_t i = 0; i < 16; ++i) {
    const bool anchor =
        i == 0 || (mode.subsets == 2 && i == kBc7HalfAnchors[partition])
        || (mode.subsets == 3 && (i == kBc7ThirdAnchors[0][partition] || i == kBc7ThirdAnchors[1][partition]));
    indices[i] = bits(mode.index_bits - (anchor ? 1 : 0));
  }
  if (mode.second_index_bits)
    for (size_t i = 0; i < 16; ++i)
      second[i] = bits(mode.second_index_bits - (i == 0 ? 1 : 0));

  for (size_t i = 0; i < 16; ++i) {
    const auto* low    = end_points[subsets[i] * 2];
    const auto* high   = end_points[subsets[i] * 2 + 1];
    int         colour = Bc7Weight(indices[i], mode.index_bits), alpha = colour;
    if (mode.second_index_bits) {
      alpha = Bc7Weight(second[i], mode.second_index_bits);
      if (selector)
        std::swap(colour, alpha);
    }
    for (size_t part = 0; part < 4; ++part) {
      const int weight = part < 3 ? colour : alpha;
      block[i][part]   = static_cast<uint8_t>(((64 - weight) * low[part] + weight * high[part] + 32) >> 6);
    }
    if (rotation)
      std::swap(block[i][3], block[i][static_cast<size_t>(rotation - 1)]);
  }
}

// --- Packing ---

uint32_t Pack565(const Colour& colour)
{
  const auto part = [](float value, float most) {
    return static_cast<uint32_t>(std::clamp(value / 255.0f, 0.0f, 1.0f) * most + 0.5f);
  };
  return part(colour[0], 31.0f) << 11 | part(colour[1], 63.0f) << 5 | part(colour[2], 31.0f);
}

struct DxtFit {
  uint32_t first = 0, second = 0, indices = 0;
  int      error = 0;
};

// The best use of two end colours, in the order that means four colours.
DxtFit FitDxt(const Block& block, const Colour& low, const Colour& high)
{
  DxtFit fit{.first = Pack565(high), .second = Pack565(low)};
  if (fit.first < fit.second)
    std::swap(fit.first, fit.second);
  const auto palette = DxtPalette(fit.first, fit.second, false);
  // Equal colours would mean three and a transparent one, which the first index never uses.
  const uint32_t choices = fit.first == fit.second ? 1 : 4;
  for (size_t i = 0; i < 16; ++i) {
    int      best   = 1 << 30;
    uint32_t chosen = 0;
    for (uint32_t choice = 0; choice < choices; ++choice) {
      int error = 0;
      for (size_t part = 0; part < 3; ++part) {
        const int off = block[i][part] - palette[choice][part];
        error += off * off;
      }
      if (error < best) {
        best   = error;
        chosen = choice;
      }
    }
    fit.error += best;
    fit.indices |= chosen << (2 * i);
  }
  return fit;
}

void PackDxtColours(const Block& block, uint8_t* to)
{
  Colour mean{}, low, high;
  low.fill(255.0f);
  high.fill(0.0f);
  for (const auto& texel : block)
    for (size_t part = 0; part < 3; ++part) {
      mean[part] += texel[part] / 16.0f;
      low[part]  = std::min<float>(low[part], texel[part]);
      high[part] = std::max<float>(high[part], texel[part]);
    }
  // The line the colours lie along: their spread, turned toward its longest direction.
  float spread[3][3] = {};
  for (const auto& texel : block)
    for (size_t a = 0; a < 3; ++a)
      for (size_t b = 0; b < 3; ++b)
        spread[a][b] += (texel[a] - mean[a]) * (texel[b] - mean[b]);
  Colour axis{high[0] - low[0], high[1] - low[1], high[2] - low[2]};
  for (int round = 0; round < 6; ++round) {
    Colour next{};
    float  longest = 0.0f;
    for (size_t a = 0; a < 3; ++a) {
      for (size_t b = 0; b < 3; ++b)
        next[a] += spread[a][b] * axis[b];
      longest = std::max(longest, std::abs(next[a]));
    }
    if (longest < 1e-3f)
      break;
    for (size_t a = 0; a < 3; ++a)
      axis[a] = next[a] / longest;
  }
  const float length = axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2];
  float       least = 0.0f, most = 0.0f;
  if (length > 1e-6f)
    for (const auto& texel : block) {
      float along = 0.0f;
      for (size_t part = 0; part < 3; ++part)
        along += (texel[part] - mean[part]) * axis[part] / length;
      least = std::min(least, along);
      most  = std::max(most, along);
    }
  for (size_t part = 0; part < 3; ++part) {
    low[part]  = mean[part] + axis[part] * least;
    high[part] = mean[part] + axis[part] * most;
  }

  auto best = FitDxt(block, low, high);
  // Moves the ends to where the chosen indices fit best, while that helps.
  for (int round = 0; round < 2 && best.error > 0 && best.first != best.second; ++round) {
    constexpr float kShare[] = {1.0f, 0.0f, 2.0f / 3.0f, 1.0f / 3.0f};
    float           aa = 0.0f, ab = 0.0f, bb = 0.0f;
    Colour          a{}, b{};
    for (size_t i = 0; i < 16; ++i) {
      const float share = kShare[(best.indices >> (2 * i)) & 3], rest = 1.0f - share;
      aa += share * share;
      ab += share * rest;
      bb += rest * rest;
      for (size_t part = 0; part < 3; ++part) {
        a[part] += share * block[i][part];
        b[part] += rest * block[i][part];
      }
    }
    const float scale = aa * bb - ab * ab;
    if (std::abs(scale) < 1e-4f)
      break;
    for (size_t part = 0; part < 3; ++part) {
      high[part] = (a[part] * bb - b[part] * ab) / scale;
      low[part]  = (b[part] * aa - a[part] * ab) / scale;
    }
    const auto next = FitDxt(block, low, high);
    if (next.error >= best.error)
      break;
    best = next;
  }
  const uint32_t words[] = {best.first | best.second << 16, best.indices};
  for (size_t i = 0; i < 8; ++i)
    to[i] = static_cast<uint8_t>(words[i / 4] >> (8 * (i % 4)));
}

void PackDxtAlpha(const Block& block, uint8_t* to)
{
  const auto [low, high] = std::ranges::minmax(block, {}, [](const Texel& texel) { return texel[3]; });
  to[0]                  = high[3];
  to[1]                  = low[3];
  const auto alphas      = DxtAlphas(high[3], low[3]);
  uint64_t   indices     = 0;
  for (size_t i = 0; i < 16; ++i) {
    size_t chosen = 0;
    for (size_t choice = 1; choice < 8; ++choice)
      if (std::abs(block[i][3] - alphas[choice]) < std::abs(block[i][3] - alphas[chosen]))
        chosen = choice;
    indices |= uint64_t{chosen} << (3 * i);
  }
  for (size_t i = 0; i < 6; ++i)
    to[2 + i] = static_cast<uint8_t>(indices >> (8 * i));
}

HavenPicture HalfSize(const HavenPicture& picture)
{
  HavenPicture half{.size = picture.size / 2};
  half.texels.resize(half.size * half.size);
  for (size_t y = 0; y < half.size; ++y)
    for (size_t x = 0; x < half.size; ++x)
      for (size_t part = 0; part < 4; ++part) {
        const auto at = [&](size_t dx, size_t dy) {
          return picture.texels[(2 * y + dy) * picture.size + 2 * x + dx][part];
        };
        half.texels[y * half.size + x][part] = (at(0, 0) + at(1, 0) + at(0, 1) + at(1, 1)) / 4.0f;
      }
  return half;
}
} // namespace

std::optional<HavenPicture> UnpackHavenTexture(int32_t width, int32_t height, int32_t format,
                                               std::span<const uint8_t> data)
{
  if (width != height || width < 4 || width > 4096 || (width & (width - 1)) != 0
      || (format != kDxt1 && format != kDxt5 && format != kBc7))
    return std::nullopt;
  HavenPicture picture{.size = static_cast<size_t>(width)};
  const size_t blocks = picture.size / 4, block_size = format == kDxt1 ? 8 : 16;
  if (data.size() < blocks * blocks * block_size)
    return std::nullopt;
  picture.texels.resize(picture.size * picture.size);
  Block block;
  for (size_t i = 0; i < blocks * blocks; ++i) {
    const auto* from = data.data() + i * block_size;
    if (format == kBc7) {
      UnpackBc7(from, block);
    } else {
      UnpackDxtColours(from + (format == kDxt5 ? 8 : 0), format == kDxt1, block);
      if (format == kDxt5)
        UnpackDxtAlpha(from, block);
    }
    for (size_t texel = 0; texel < 16; ++texel) {
      auto& to = picture.texels[(i / blocks * 4 + texel / 4) * picture.size + i % blocks * 4 + texel % 4];
      for (size_t part = 0; part < 4; ++part)
        to[part] = block[texel][part] / 255.0f;
    }
  }
  return picture;
}

HavenThemeImage PackHavenTexture(HavenPicture picture)
{
  const auto      size = static_cast<int32_t>(picture.size);
  HavenThemeImage image{.width  = size,
                        .height = size,
                        .alpha =
                            std::ranges::any_of(picture.texels, [](const auto& texel) { return texel[3] < 0.99f; })};
  const size_t    block_size = image.alpha ? 16 : 8;
  for (;; picture = HalfSize(picture)) {
    const size_t blocks = (picture.size + 3) / 4, start = image.data.size();
    image.data.resize(start + blocks * blocks * block_size);
    for (size_t i = 0; i < blocks * blocks; ++i) {
      Block block;
      for (size_t texel = 0; texel < 16; ++texel) {
        // The smallest mipmaps are smaller than a block, which repeats their edge.
        const size_t x = std::min(i % blocks * 4 + texel % 4, picture.size - 1);
        const size_t y = std::min(i / blocks * 4 + texel / 4, picture.size - 1);
        for (size_t part = 0; part < 4; ++part)
          block[texel][part] =
              static_cast<uint8_t>(std::clamp(picture.texels[y * picture.size + x][part], 0.0f, 1.0f) * 255.0f + 0.5f);
      }
      auto* to = image.data.data() + start + i * block_size;
      if (image.alpha)
        PackDxtAlpha(block, to);
      PackDxtColours(block, to + (image.alpha ? 8 : 0));
    }
    if (picture.size <= 1)
      return image;
  }
}
