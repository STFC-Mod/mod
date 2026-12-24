#pragma once

// Unpacks and packs the block-compressed textures that the Haven's snow is painted on. Rows run bottom to top, as Unity
// keeps them.

#include "haven/theme_file.h"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// A square picture: red, green, blue and alpha from 0 to 1.
struct HavenPicture {
  size_t                            size   = 0;
  std::vector<std::array<float, 4>> texels = {};
};

// The largest mipmap of a square DXT1, DXT5 or BC7 texture with sides of a power of two, by Unity's TextureFormat.
// Nothing for any other.
std::optional<HavenPicture> UnpackHavenTexture(int32_t width, int32_t height, int32_t format,
                                               std::span<const uint8_t> data);

// As DXT1, or DXT5 when the picture has transparent parts, with every mipmap.
HavenThemeImage PackHavenTexture(HavenPicture picture);
