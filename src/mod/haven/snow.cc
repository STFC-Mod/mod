#include "haven/snow.h"

#include "haven/bundle.h"
#include "haven/texture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <fstream>
#include <functional>
#include <iterator>
#include <mutex>
#include <numbers>
#include <numeric>
#include <random>
#include <span>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace
{
namespace fs = std::filesystem;

// Bluer than it should look: the Haven's light is a warm yellow. scripts/haven_theme/make_winter.py uses the same.
constexpr std::array<float, 3> kSnow{0.79f, 0.86f, 1.0f};

constexpr std::string_view kGround = "text_pb_ground_diffuse";
constexpr std::string_view kStones = "text_pb_stones_diffuse", kStoneModels = "model_pb_env_stone_";
constexpr std::string_view kPlants = "texture_pb_plants_diff";
// Flat pictures lying on the ground, painted with grass or sand around the subject.
constexpr std::string_view kMushrooms = "texture_pb_env_mushroom_diff", kGroundRocks = "texture_pb_groundrock_diff";

using Mask = std::vector<float>;

float Smooth(float low, float high, float value)
{
  const float t = std::clamp((value - low) / (high - low), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

float Light(const std::array<float, 4>& texel)
{ return (texel[0] + texel[1] + texel[2]) / 3.0f; }

std::vector<uint8_t> ReadFile(const fs::path& path)
{
  std::ifstream file(path, std::ios::binary | std::ios::ate);
  const auto    size = file.tellg();
  if (!file || size < 0)
    throw std::runtime_error("the bundle cannot be read");
  std::vector<uint8_t> bytes(static_cast<size_t>(size));
  file.seekg(0);
  if (!file.read(reinterpret_cast<char*>(bytes.data()), size))
    throw std::runtime_error("the bundle cannot be read");
  return bytes;
}

// Every downloaded version of a bundle, oldest first.
std::vector<fs::path> Versions(const fs::path& bundle)
{
  std::vector<std::pair<fs::file_time_type, fs::path>> found;
  std::error_code                                      error;
  for (fs::directory_iterator folder(bundle, error), end; !error && folder != end; folder.increment(error)) {
    std::error_code missing;
    const auto      path = folder->path() / "__data";
    if (const auto time = fs::last_write_time(path, missing); !missing)
      found.emplace_back(time, path);
  }
  std::ranges::sort(found);
  std::vector<fs::path> paths;
  for (auto& [time, path] : found)
    paths.push_back(std::move(path));
  return paths;
}

// Not string(), which on Windows throws for names outside the system's code page.
std::string FileName(const fs::path& path)
{
  const auto text = path.filename().u8string();
  return {text.begin(), text.end()};
}

constexpr std::string_view kSuffix = "_textures";

// Whether a bundle of this name holds a building's textures.
bool IsBuilding(std::string_view name)
{ return name.starts_with("prefab_planetary_") && name.ends_with(kSuffix); }

bool HoldsBuildings(const fs::path& cache)
{
  std::error_code error;
  for (fs::directory_iterator folder(cache, error), end; !error && folder != end; folder.increment(error))
    if (IsBuilding(FileName(folder->path())))
      return true;
  return false;
}

// A Fourier transform in place, for a power of two of values.
void Transform(std::span<std::complex<float>> values)
{
  const size_t size = values.size();
  for (size_t i = 1, j = 0; i < size; ++i) {
    size_t bit = size >> 1;
    for (; j & bit; bit >>= 1)
      j ^= bit;
    j ^= bit;
    if (i < j)
      std::swap(values[i], values[j]);
  }
  std::vector<std::complex<float>> turns(size / 2);
  for (size_t i = 0; i < turns.size(); ++i)
    turns[i] = std::polar(1.0f, 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(size));
  for (size_t half = 1; half < size; half *= 2)
    for (size_t start = 0; start < size; start += 2 * half)
      for (size_t i = 0; i < half; ++i) {
        const auto a = values[start + i], turn = turns[i * (size / (2 * half))], b = values[start + i + half];
        // Spelled out: the operator also handles infinities, slowly.
        const std::complex<float> turned{b.real() * turn.real() - b.imag() * turn.imag(),
                                         b.real() * turn.imag() + b.imag() * turn.real()};
        values[start + i]        = a + turned;
        values[start + i + half] = a - turned;
      }
}

// Values with a random spectrum that favours broad shapes, the more so the higher `falloff`.
std::vector<float> MakeNoise(size_t size, float falloff)
{
  std::minstd_rand                      random(static_cast<uint32_t>(size + 1));
  std::uniform_real_distribution<float> angle(0.0f, 2.0f * std::numbers::pi_v<float>);
  std::vector<std::complex<float>>      field(size * size);
  for (size_t y = 0; y < size; ++y)
    for (size_t x = 0; x < size; ++x) {
      const auto  fx = static_cast<float>(std::min(x, size - x)), fy = static_cast<float>(std::min(y, size - y));
      const float radius  = std::hypot(fx, fy);
      field[y * size + x] = radius > 0.0f ? std::polar(std::pow(radius, -falloff), angle(random)) : 0.0f;
    }
  for (int pass = 0; pass < 2; ++pass) {
    for (size_t y = 0; y < size; ++y)
      Transform(std::span(field).subspan(y * size, size));
    for (size_t y = 0; y < size; ++y)
      for (size_t x = 0; x < y; ++x)
        std::swap(field[y * size + x], field[x * size + y]);
  }
  // Ranks instead of values spread them evenly.
  std::vector<uint32_t> order(field.size());
  std::iota(order.begin(), order.end(), 0u);
  std::ranges::sort(order, {}, [&](uint32_t i) { return field[i].real(); });
  std::vector<float> values(field.size());
  for (size_t rank = 0; rank < order.size(); ++rank)
    values[order[rank]] = static_cast<float>(rank) / static_cast<float>(order.size() - 1);
  return values;
}

// An even spread of values from 0 to 1 in soft shapes, which repeats at its edges.
struct Noise {
  size_t             size = 0;
  std::vector<float> values;
  // Each `seed` sees another part of it first.
  float At(size_t x, size_t y, size_t seed) const
  { return values[((y + seed * 197) & (size - 1)) * size + ((x + seed * 331) & (size - 1))]; }
};

// Made once. Threads that need the same one wait for it.
const Noise& NoiseOf(size_t size, bool fine)
{
  // Leaked on purpose: a painting thread may still run while the game exits.
  static auto&          mutex  = *new std::mutex;
  static auto&          noises = *new std::map<std::pair<size_t, bool>, Noise>;
  const std::lock_guard lock(mutex);
  auto&                 noise = noises[{size, fine}];
  if (noise.values.empty())
    noise = {size, MakeNoise(size, fine ? 0.9f : 1.6f)};
  return noise;
}

// How far each texel faces up, from 0 to 1. A texel that several faces use takes the least upward of them, so that a
// patch shared by a roof and a wall stays clean. Texels no face uses are 0.
Mask UpwardMask(const std::vector<const HavenBundleModel*>& models, size_t size)
{
  constexpr float kNone = 2.0f;
  const auto      span  = static_cast<float>(size);
  const auto      wrap  = static_cast<int64_t>(size) - 1;
  Mask            lowest(size * size, kNone);
  for (const auto* model : models)
    for (size_t i = 0; i + 2 < model->triangles.size(); i += 3) {
      const uint32_t corners[] = {model->triangles[i], model->triangles[i + 1], model->triangles[i + 2]};
      float          at[2][3], first[2], last[2];
      for (size_t k = 0; k < 2; ++k) {
        for (size_t corner = 0; corner < 3; ++corner)
          at[k][corner] = model->uv[corners[corner]][k];
        // A face may sit in a repeat of the texture.
        const float repeat = std::floor(std::ranges::min(at[k]) + 1e-4f);
        for (auto& value : at[k])
          value = (value - repeat) * span;
        first[k] = std::floor(std::ranges::min(at[k]) - 1.0f);
        last[k]  = std::ceil(std::ranges::max(at[k]) + 1.0f);
        for (auto& value : at[k])
          value -= 0.5f;
      }
      const auto& [x, y] = at;
      const float area   = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
      // The second test also refuses what is not a number.
      if (std::abs(area) < 1e-6f || !(last[0] - first[0] <= 2.0f * span && last[1] - first[1] <= 2.0f * span))
        continue;
      const float up[] = {model->up[corners[0]], model->up[corners[1]], model->up[corners[2]]};
      for (float py = first[1]; py < last[1]; ++py)
        for (float px = first[0]; px < last[0]; ++px) {
          const float u = ((px - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (py - y[0])) / area;
          const float v = ((x[1] - x[0]) * (py - y[0]) - (px - x[0]) * (y[1] - y[0])) / area;
          if (u < -0.01f || v < -0.01f || u + v > 1.01f)
            continue;
          auto& texel = lowest[static_cast<size_t>(static_cast<int64_t>(py) & wrap) * size
                               + static_cast<size_t>(static_cast<int64_t>(px) & wrap)];
          texel       = std::min(texel, up[0] + (up[1] - up[0]) * u + (up[2] - up[0]) * v);
        }
    }
  for (auto& value : lowest)
    value = value == kNone ? 0.0f : Smooth(0.35f, 0.8f, value);
  return lowest;
}

void Blur(Mask& mask, size_t size, float radius)
{
  const auto         reach = static_cast<int64_t>(std::ceil(radius * 3.0f));
  std::vector<float> weights;
  for (int64_t i = -reach; i <= reach; ++i)
    weights.push_back(std::exp(-0.5f * static_cast<float>(i * i) / (radius * radius)));
  const float total = std::accumulate(weights.begin(), weights.end(), 0.0f);
  const auto  last  = static_cast<int64_t>(size) - 1;
  Mask        from;
  // Each pass blurs along rows and turns the picture on its side.
  for (int pass = 0; pass < 2; ++pass) {
    from.swap(mask);
    mask.assign(size * size, 0.0f);
    for (int64_t y = 0; y <= last; ++y)
      for (int64_t x = 0; x <= last; ++x) {
        float sum = 0.0f;
        for (int64_t i = -reach; i <= reach; ++i)
          sum += weights[static_cast<size_t>(i + reach)]
                 * from[static_cast<size_t>(y * (last + 1) + std::clamp<int64_t>(x + i, 0, last))];
        mask[static_cast<size_t>(x * (last + 1) + y)] = sum / total;
      }
  }
}
} // namespace

std::vector<fs::path> FindHavenCaches(const fs::path& folder)
{
  if (folder.empty())
    return {};
  if (HoldsBuildings(folder))
    return {folder};
  std::vector<std::pair<fs::file_time_type, fs::path>> found;
  std::error_code                                      error;
  for (fs::directory_iterator inside(folder, error), end; !error && inside != end; inside.increment(error)) {
    std::error_code missing;
    if (HoldsBuildings(inside->path()))
      found.emplace_back(fs::last_write_time(inside->path(), missing), inside->path());
  }
  std::ranges::sort(found, std::greater{});
  std::vector<fs::path> caches;
  for (auto& [time, path] : found)
    caches.push_back(std::move(path));
  return caches;
}

HavenSnowPainter::HavenSnowPainter(const fs::path& cache)
{
  std::error_code error;
  for (fs::directory_iterator folder(cache, error), end; !error && folder != end; folder.increment(error)) {
    const auto name = FileName(folder->path());
    if (!IsBuilding(name))
      continue;
    Job job{.bundles = Versions(folder->path()), .building = true};
    for (auto& path : Versions(cache / (name.substr(0, name.size() - kSuffix.size()) + "_models_qlt4")))
      job.bundles.push_back(std::move(path));
    AddJob(std::move(job));
  }
  Job shared{.bundles = Versions(cache / "textures")};
  for (auto& path : Versions(cache / "meshes"))
    shared.bundles.push_back(std::move(path));
  AddJob(std::move(shared));
}

void HavenSnowPainter::AddJob(Job job)
{
  std::vector<std::string> names;
  for (const auto& path : job.bundles) {
    try {
      const auto bytes = ReadFile(path);
      for (auto& name : ReadHavenBundleTextureNames(bytes))
        names.push_back(std::move(name));
    } catch (const std::runtime_error&) {
      // One unreadable bundle must not stop the rest.
    }
  }
  for (const auto& name : names) {
    const std::string_view text = name;
    const bool             painted =
        job.building ? text.ends_with("_diff") || text.ends_with("_veg")
                           || (text.ends_with("_msae")
                               && std::ranges::contains(names, name.substr(0, name.size() - 5) + "_diff"))
                     : std::ranges::contains(std::array{kGround, kStones, kPlants, kMushrooms, kGroundRocks}, text);
    if (painted)
      job_of_[name] = jobs_.size();
  }
  jobs_.push_back(std::move(job));
}

std::vector<std::string> HavenSnowPainter::Names() const
{
  std::vector<std::string> names;
  for (const auto& [name, job] : job_of_)
    names.push_back(name);
  return names;
}

std::vector<std::string> HavenSnowPainter::Together(const std::string& name) const
{
  std::vector<std::string> names;
  for (const auto& [other, job] : job_of_)
    if (job == job_of_.at(name))
      names.push_back(other);
  return names;
}

void HavenSnowPainter::Warm()
{
  for (const size_t size : {512, 1024})
    for (const bool fine : {false, true})
      NoiseOf(size, fine);
}

std::vector<std::pair<std::string, HavenThemeImage>> HavenSnowPainter::Paint(const std::string& name) const
{
  const auto& job = jobs_[job_of_.at(name)];

  std::map<std::string, HavenBundleTexture> textures;
  std::vector<HavenBundleModel>             models;
  for (const auto& path : job.bundles) {
    auto bundle = ReadHavenBundle(ReadFile(path));
    // A newer version of a texture replaces an older one.
    for (auto& texture : bundle.textures)
      if (job_of_.contains(texture.name))
        textures[texture.name] = std::move(texture);
    std::ranges::move(bundle.models, std::back_inserter(models));
  }

  std::vector<std::pair<std::string, HavenThemeImage>> painted;

  const auto unpack = [](const HavenBundleTexture& texture) {
    auto picture = UnpackHavenTexture(texture.width, texture.height, texture.format, texture.data);
    if (!picture)
      throw std::runtime_error("the bundle's textures are not supported");
    return std::move(*picture);
  };
  // Covers a picture as far as `cover` says for each texel. The snow keeps a little of the shading below it.
  const auto cover_with_snow = [&](HavenPicture& picture, size_t seed, const auto& cover) {
    const auto& grain = NoiseOf(picture.size, true);
    for (size_t y = 0; y < picture.size; ++y)
      for (size_t x = 0; x < picture.size; ++x) {
        auto&       texel = picture.texels[y * picture.size + x];
        const float share = cover(x, y, texel);
        const float light = 0.88f + 0.08f * Light(texel) + 0.06f * grain.At(x, y, seed);
        for (size_t part = 0; part < 3; ++part)
          texel[part] += (std::min(kSnow[part] * light, 1.0f) - texel[part]) * share;
      }
  };
  // Snow on a textured model: its colours, and its MSAE map (metallic, smoothness, occlusion, emission).
  const auto snow_on = [&](const HavenBundleTexture& texture, size_t seed, const auto& wears) {
    auto                                 picture = unpack(texture);
    const auto                           size    = picture.size;
    std::vector<const HavenBundleModel*> own;
    for (const auto& model : models)
      if (wears(std::string_view(model.name)))
        own.push_back(&model);
    auto mask = UpwardMask(own, size);
    Blur(mask, size, static_cast<float>(size) / 512.0f);
    // Thin, uneven cover toward the edges of each patch. Roads stay readable under a dusting.
    const auto& edge = NoiseOf(size, false);
    const float most = texture.name.contains("asphalt") ? 0.6f : 0.95f;
    for (size_t y = 0; y < size; ++y)
      for (size_t x = 0; x < size; ++x)
        mask[y * size + x] = most * Smooth(0.15f, 0.75f, mask[y * size + x] * (0.6f + 0.6f * edge.At(x, y, seed)));

    if (texture.name.ends_with("_diff")) {
      const auto msae = textures.find(texture.name.substr(0, texture.name.size() - 5) + "_msae");
      if (msae != textures.end() && msae->second.width == texture.width && msae->second.height == texture.height) {
        auto surface = unpack(msae->second);
        for (size_t i = 0; i < mask.size(); ++i) {
          // Lit windows and signs keep their glow.
          mask[i] *= 1.0f - Smooth(0.05f, 0.25f, surface.texels[i][3]);
          surface.texels[i][0] *= 1.0f - mask[i];
        }
        painted.emplace_back(msae->first, PackHavenTexture(std::move(surface)));
      }
    }
    cover_with_snow(picture, seed, [&](size_t x, size_t y, const auto&) { return mask[y * size + x]; });
    painted.emplace_back(texture.name, PackHavenTexture(std::move(picture)));
  };
  // Snow by the picture alone, for what has no useful upward direction.
  const auto snow_over = [&](const HavenBundleTexture& texture, size_t seed, const auto& cover) {
    auto picture = unpack(texture);
    cover_with_snow(picture, seed, cover);
    painted.emplace_back(texture.name, PackHavenTexture(std::move(picture)));
  };
  const auto frost = [](float strength) {
    return
        [=](size_t, size_t, const auto& texel) { return strength * (0.5f + 0.5f * Smooth(0.1f, 0.6f, Light(texel))); };
  };

  size_t seed = 0;
  for (const auto& [texture_name, texture] : textures) {
    ++seed;
    if (texture_name == kGround) {
      // Four tiles, each repeated on its own. A little dirt shows through in places on two of them.
      const auto  half  = static_cast<size_t>(texture.width / 2);
      const auto& patch = NoiseOf(half, false);
      snow_over(texture, seed, [&](size_t x, size_t y, const auto&) {
        const bool  right = x >= half, top = y >= half;
        const float bare = right == top ? 0.0f : right ? 0.06f : 0.14f;
        if (bare == 0.0f)
          return 0.98f;
        return 0.80f + 0.18f * Smooth(bare - 0.1f, bare + 0.1f, patch.At(x % half, y % half, right ? 13 : 10));
      });
    } else if (texture_name == kMushrooms) {
      snow_over(texture, seed, [](size_t, size_t, const auto&) { return 0.95f; });
    } else if (texture_name == kGroundRocks) {
      // The sand around the rocks turns to snow.
      snow_over(texture, seed, [](size_t, size_t, const auto& texel) {
        return 0.2f + 0.75f * Smooth(0.08f, 0.2f, texel[0] - texel[2]);
      });
    } else if (texture_name == kPlants) {
      snow_over(texture, seed, frost(0.55f));
    } else if (texture_name == kStones) {
      snow_on(texture, seed, [](std::string_view model) { return model.starts_with(kStoneModels); });
    } else if (texture_name.ends_with("_veg")) {
      snow_over(texture, seed, frost(0.6f));
    } else if (texture_name.ends_with("_diff")) {
      snow_on(texture, seed,
              [](std::string_view model) { return !model.contains("_mask") && !model.contains("_veg"); });
    }
  }
  return painted;
}
