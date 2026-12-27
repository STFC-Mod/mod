#pragma once

// Reads the textures and models in the asset bundles the game has downloaded, without the game. Only what the Haven's
// snow needs: bundles compressed with LZ4 that describe their own types, as all of the Haven's do. Anything else, and
// a damaged file, throws std::runtime_error.

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

struct HavenBundleTexture {
  std::string name; // in lower case
  int32_t     width  = 0;
  int32_t     height = 0;
  int32_t     format = 0; // Unity's TextureFormat
  // Every mipmap, largest first, bottom row first.
  std::vector<uint8_t> data;
};

// A model as one object wears it.
struct HavenBundleModel {
  std::string name; // in lower case
  // How far each corner's normal points up in the prefab, from -1 to 1, and its texture coordinates.
  std::vector<float>                up        = {};
  std::vector<std::array<float, 2>> uv        = {};
  std::vector<uint32_t>             triangles = {};
};

struct HavenBundle {
  std::vector<HavenBundleTexture> textures;
  // Without those that have no normals or texture coordinates, or are packed in a way the Haven does not use.
  std::vector<HavenBundleModel> models;
};

HavenBundle ReadHavenBundle(std::span<const uint8_t> file);
// The names of its textures alone, in lower case.
std::vector<std::string> ReadHavenBundleTextureNames(std::span<const uint8_t> file);
