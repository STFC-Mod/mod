#pragma once

// Reads the textures and models of the Haven's themes, without touching the game. A texture is a DDS file as
// image editors write it: DXT1 or DXT5, with every mipmap. A model is "HVM1", the number of corners and of triangle
// indices, all positions, normals, tangents and texture coordinates as floats, and the indices, which run clockwise
// seen from the front. Numbers are 32 bits, little-endian and without gaps.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

// A file built into the mod.
struct HavenThemeFile {
  std::string_view         name; // with its extension
  std::span<const uint8_t> bytes;
};

struct HavenThemeImage {
  int32_t width  = 0;
  int32_t height = 0;
  // DXT5 rather than DXT1.
  bool alpha = false;
  // Every mipmap, largest first, bottom row first as Unity keeps them.
  std::vector<uint8_t> data = {};
};

// Mirrors the first `rows` rows of a 4x4 block top to bottom. A mipmap less than 4 pixels high fills only those.
inline void FlipHavenThemeBlock(uint8_t* block, bool alpha, int32_t rows)
{
  if (alpha) {
    // Two end points, then 12 bits of indices for each row.
    uint64_t indices = 0;
    std::memcpy(&indices, block + 2, 6);
    uint64_t flipped = indices;
    for (int32_t row = 0; row < rows; ++row) {
      const auto bits = (indices >> (12 * row)) & 0xFFF;
      const auto to   = 12 * (rows - 1 - row);
      flipped         = (flipped & ~(uint64_t{0xFFF} << to)) | (bits << to);
    }
    std::memcpy(block + 2, &flipped, 6);
    block += 8;
  }
  // Two colours, then a byte of indices for each row.
  std::reverse(block + 4, block + 4 + rows);
}

// Nothing for a file that is not such a texture, is cut short, or lacks mipmaps.
inline std::optional<HavenThemeImage> ReadHavenThemeImage(std::span<const uint8_t> file)
{
  constexpr size_t  kHeaderSize = 128;
  constexpr int32_t kLargest    = 4096;
  if (file.size() < kHeaderSize || std::memcmp(file.data(), "DDS ", 4) != 0)
    return std::nullopt;
  const auto word = [&](size_t offset) {
    int32_t value = 0;
    std::memcpy(&value, file.data() + offset, sizeof(value));
    return value;
  };
  HavenThemeImage image{.width = word(16), .height = word(12)};
  const auto      power_of_two = [](int32_t size) { return size >= 4 && size <= kLargest && (size & (size - 1)) == 0; };
  if (!power_of_two(image.width) || !power_of_two(image.height))
    return std::nullopt;
  if (std::memcmp(file.data() + 84, "DXT5", 4) == 0)
    image.alpha = true;
  else if (std::memcmp(file.data() + 84, "DXT1", 4) != 0)
    return std::nullopt;

  const size_t block_size = image.alpha ? 16 : 8;
  auto         rest       = file.subspan(kHeaderSize);
  int32_t      levels     = 0;
  for (int32_t width = image.width, height = image.height;;
       width = std::max(width / 2, 1), height = std::max(height / 2, 1)) {
    ++levels;
    const auto   rows = static_cast<size_t>((height + 3) / 4);
    const size_t row  = static_cast<size_t>((width + 3) / 4) * block_size;
    if (rest.size() < rows * row)
      return std::nullopt;
    for (size_t y = rows; y-- > 0;) {
      const auto start = image.data.size();
      image.data.insert(image.data.end(), rest.begin() + y * row, rest.begin() + (y + 1) * row);
      for (size_t x = start; x < image.data.size(); x += block_size)
        FlipHavenThemeBlock(image.data.data() + x, image.alpha, std::min(height, 4));
    }
    rest = rest.subspan(rows * row);
    if (width == 1 && height == 1)
      break;
  }
  return word(28) == levels ? std::optional(std::move(image)) : std::nullopt;
}

struct HavenThemeModel {
  // One of each for every corner.
  std::vector<std::array<float, 3>> positions, normals;
  std::vector<std::array<float, 4>> tangents;
  std::vector<std::array<float, 2>> uv;
  std::vector<int32_t>              triangles;
};

// Nothing for a file that is not a model, is not exactly as long as it says, or has a triangle without its corners.
inline std::optional<HavenThemeModel> ReadHavenThemeModel(std::span<const uint8_t> file)
{
  constexpr size_t  kHeaderSize  = 12;
  constexpr int32_t kMostCorners = 65535;
  constexpr int32_t kMostIndices = 3 * 65535;
  if (file.size() < kHeaderSize || std::memcmp(file.data(), "HVM1", 4) != 0)
    return std::nullopt;
  int32_t corners = 0, indices = 0;
  std::memcpy(&corners, file.data() + 4, 4);
  std::memcpy(&indices, file.data() + 8, 4);
  if (corners < 0 || corners > kMostCorners || indices < 0 || indices > kMostIndices || indices % 3 != 0)
    return std::nullopt;
  // Three, three, four and two floats for each corner.
  if (file.size() != kHeaderSize + static_cast<size_t>(corners) * 48 + static_cast<size_t>(indices) * 4)
    return std::nullopt;

  HavenThemeModel model;
  auto            rest = file.subspan(kHeaderSize);
  const auto      take = [&](auto& values, int32_t count) {
    values.resize(static_cast<size_t>(count));
    const auto bytes = values.size() * sizeof(values[0]);
    if (bytes)
      std::memcpy(values.data(), rest.data(), bytes);
    rest = rest.subspan(bytes);
  };
  take(model.positions, corners);
  take(model.normals, corners);
  take(model.tangents, corners);
  take(model.uv, corners);
  take(model.triangles, indices);
  if (std::ranges::any_of(model.triangles, [&](int32_t index) { return index < 0 || index >= corners; }))
    return std::nullopt;
  return model;
}
