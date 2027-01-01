// The Haven's winter theme, behind [graphics] use_haven_winter_theme: snowy ground, frozen water, firs and Christmas
// trees in place of the purple and golden growth, a snowstorm in place of the fog, falling snowflakes, and snow on
// buildings, roads and rocks. That last part is painted on the game's own textures, on threads of its own, from the
// asset bundles the game has downloaded; the rest comes from the optional haven.pak. The theme goes onto
// the game's objects while the Haven is open, and comes off when the setting is turned off. The Haven's loading screen
// waits for it.

#include "config.h"
#include "features/features.h"
#include "file.h"
#include "haven/pack.h"
#include "haven/snow.h"
#include "haven/theme_file.h"
#include "text.h"

#include "game/app.h"
#include "game/haven.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
// --- What changes ---

struct HavenThemeValue {
  std::string_view property;
  bool             vector = false;
  unity::Vector4   value{};
};
constexpr HavenThemeValue HavenNumber(std::string_view property, float value)
{ return {property, false, {value}}; }
constexpr HavenThemeValue HavenVector(std::string_view property, unity::Vector4 value)
{ return {property, true, value}; }

struct HavenThemeTexture {
  std::string_view property;
  std::string_view file;
};

// A mesh of the game, and the model that replaces it: moved to the mesh's middle and scaled to its width, which are in
// the mesh's own space. Without a file the mesh is hidden.
struct HavenThemeMesh {
  std::string_view mesh;
  std::string_view file;
  float            x = 0.0f, z = 0.0f, scale = 1.0f;
};

// What changes on everything drawn with one of the game's materials. All names of the game's are in lower case.
struct HavenThemeMaterial {
  std::string_view                   name;
  std::span<const HavenThemeValue>   values;
  std::span<const HavenThemeTexture> textures;
  std::span<const HavenThemeMesh>    meshes;
  // Only for when snow cannot be painted on the material's own texture.
  bool unpainted = false;
};

constexpr HavenThemeTexture kHavenGroundTextures[] = {{"_MainTex", "snow_ground.dds"}};

// Custom/WaterLite as ice. It draws its foam texture over the water near the shore; a huge foam range spreads that over
// all of it, which makes room for cracks and drifts.
constexpr HavenThemeTexture kHavenIceTextures[] = {{"_FoamTex", "ice.dds"}};
constexpr HavenThemeValue   kHavenIceValues[]   = {
    HavenVector("_ShallowColor", {0.62f, 0.80f, 0.95f, 1.0f}),
    HavenVector("_DeepColor", {0.34f, 0.56f, 0.80f, 1.0f}),
    HavenVector("_FoamColor", {0.90f, 0.95f, 1.0f, 1.0f}),
    HavenNumber("_FoamTiling", 1500.0f),
    HavenNumber("_FoamSpeed", 0.0f),
    HavenNumber("_FoamRange", 1000000.0f),
    HavenNumber("_FoamIntensity", 1.0f),
    HavenNumber("_FoamContactWidth", 12.0f),
    HavenNumber("_FoamContactIntensity", 1.3f),
    HavenNumber("_FoamContactSharpness", 1.5f),
    HavenNumber("_CrestIntensity", 0.0f),
    HavenNumber("_WaveAmplitude", 0.0f),
    HavenNumber("_WaveSpeed", 0.0f),
    HavenVector("_ScrollSpeed1", {}),
    HavenVector("_ScrollSpeed2", {}),
    HavenNumber("_NormalStrength", 0.03f),
    HavenNumber("_FresnelMin", 0.05f),
    HavenNumber("_FresnelMax", 0.35f),
    HavenNumber("_ReflIntensity", 1.2f),
};

// The fog's particles are purple, which the tint multiplies: this one drives every channel to white.
constexpr HavenThemeTexture kHavenFogTextures[] = {{"_MainTex", "snow_cloud.dds"}};
constexpr HavenThemeValue   kHavenFogValues[]   = {HavenVector("_TintColor", {6.0f, 9.0f, 5.0f, 0.30f})};

// Purple growth becomes Christmas trees, and the golden trees plain firs. The clearable trees and the golden ones share
// their meshes, but not their material.
constexpr HavenThemeTexture kHavenTreeTextures[] = {{"_MainTex", "christmas_tree.dds"},
                                                    {"_MSAETex", "christmas_tree_msae.dds"},
                                                    {"_BumpMap", "flat_normal.dds"}};
constexpr HavenThemeMesh    kHavenCrystals[]     = {
    {"model_pb_crystals_01", "christmas_tree_1.mesh", 0.0f, 0.0f, 27.7f},
    {"model_pb_crystals_02", "christmas_tree_2.mesh", 0.0f, 1.4f, 25.4f},
    {"model_pb_crystals_03", "christmas_tree_3.mesh", 1.5f, 8.0f, 31.3f},
    {"model_pb_crystals_04", "christmas_tree_4.mesh", -3.0f, 0.8f, 36.7f},
};
constexpr HavenThemeMesh kHavenCrystalPits[] = {
    {"model_pb_ground_crystal_01", "christmas_tree_2.mesh", -15.5f, 192.2f, 2834.0f},
    {"model_pb_ground_crystal_02", "christmas_tree_3.mesh", 75.9f, 269.4f, 2129.0f},
    {"model_pb_ground_crystal_03", "christmas_tree_4.mesh", 111.5f, 344.6f, 2101.0f},
};
constexpr HavenThemeMesh kHavenFlowers[] = {
    {"model_pb_toxicflower_01", "christmas_tree_1.mesh", -2.2f, 4.3f, 38.7f},
    {"model_pb_toxicflower_02", "christmas_tree_2.mesh", 6.5f, 3.0f, 31.5f},
    {"model_pb_toxicflower_03", "christmas_tree_3.mesh", -0.6f, 2.9f, 40.2f},
    {"model_pb_toxicflower_04", "christmas_tree_4.mesh", 3.1f, -1.8f, 43.8f},
};
constexpr HavenThemeMesh kHavenPurpleTrees[] = {
    {"model_pb_env_tree_02", "christmas_tree_1.mesh", 1.6f, 1.3f, 48.6f},
    {"model_pb_env_tree_03", "christmas_tree_4.mesh", -15.2f, 6.4f, 46.8f},
    {"model_pb_env_tree_04", "christmas_tree_3.mesh", 0.3f, -1.3f, 30.4f},
};
constexpr HavenThemeMesh kHavenGoldenTrees[] = {
    {"model_pb_env_tree_02", "fir_1.mesh", 1.6f, 1.3f, 48.6f},
    {"model_pb_env_tree_03", "fir_2.mesh", -15.2f, 6.4f, 46.8f},
    {"model_pb_env_tree_04", "fir_3.mesh", 0.3f, -1.3f, 30.4f},
};
// These cut holes in the ground for the crystal pits.
constexpr HavenThemeMesh kHavenPitMasks[] = {{"model_pb_ground_crystal_01_mask"},
                                             {"model_pb_ground_crystal_02_mask"},
                                             {"model_pb_ground_crystal_03_mask"}};
// Flat pictures of golden mushrooms and of rocks in sand, lying on the ground: the snow buries them.
constexpr HavenThemeMesh kHavenMushrooms[]   = {{"model_pb_env_mushroom_01"},
                                                {"model_pb_env_mushroom_02"},
                                                {"model_pb_env_mushroom_03"},
                                                {"model_pb_env_mushroom_04"}};
constexpr HavenThemeMesh kHavenGroundRocks[] = {{"model_pb_groundrock_01"},
                                                {"model_pb_groundrock_02"},
                                                {"model_pb_groundrock_03"},
                                                {"model_pb_groundrock_04"}};
// The glow and steam above the crystals, which add their colour to the picture.
constexpr HavenThemeValue kHavenNoGlow[] = {HavenVector("_Color", {})};

constexpr HavenThemeMaterial kHavenThemeMaterials[] = {
    {"mat_pb_ground", {}, kHavenGroundTextures, {}, true},
    {"mat_pb_water", kHavenIceValues, kHavenIceTextures, {}},
    {"cloud_2x2_soft_ab", kHavenFogValues, kHavenFogTextures, {}},
    {"mat_pb_crystals", {}, kHavenTreeTextures, kHavenCrystals},
    {"mat_pb_ground_crystals", {}, kHavenTreeTextures, kHavenCrystalPits},
    {"mat_pb_ground_crystals_mask", {}, {}, kHavenPitMasks},
    {"mat_pb_toxic_flower", {}, kHavenTreeTextures, kHavenFlowers},
    {"mat_pb_co_tree", {}, kHavenTreeTextures, kHavenPurpleTrees},
    {"mat_pb_env_tree_02", {}, kHavenTreeTextures, kHavenGoldenTrees},
    {"mat_pb_env_mushroom", {}, {}, kHavenMushrooms, true},
    {"mat_pb_env_groundrocks", {}, {}, kHavenGroundRocks, true},
    {"mat_fx_crystals", kHavenNoGlow, {}, {}},
    {"fx_smoke_wispy_add_02", kHavenNoGlow, {}, {}},
};

// --- State ---

// A texture of a material, or the mesh of a MeshFilter when `property` is empty, that is now the theme's.
struct HavenThemeSwap {
  il2cpp::GcHandle owner;
  std::string_view property;
  il2cpp::GcHandle original;
  il2cpp::GcHandle replacement;
};

// A material whose values are now the theme's, and what they were.
struct HavenThemeRepaint {
  il2cpp::GcHandle             material;
  std::string                  name;
  std::vector<HavenThemeValue> originals;
};

// What the game thread and the painting threads share.
struct HavenPainting {
  // Where the game may keep its bundles; fixed before the threads start.
  std::vector<std::filesystem::path> caches;

  std::mutex              mutex;
  std::condition_variable changed;
  // From here on guarded by the mutex.
  bool                                    stop    = false;
  bool                                    scan    = true; // a thread must look for bundles
  bool                                    scanned = false;
  std::set<std::string>                   names; // what can be painted
  std::deque<std::string>                 wanted;
  std::map<std::string, HavenThemeImage>  done;
  std::shared_ptr<const HavenSnowPainter> painter;
  std::set<std::string>                   claimed; // painted or being painted
  std::set<std::string>                   failed;
  int                                     busy = 0; // threads that are searching or painting

  // Nothing asked for is still to come.
  bool Settled() const
  { return scanned && !scan && busy == 0 && wanted.empty() && done.empty(); }
};

struct HavenTheme {
  bool on = false;
  // Snow painted on the game's textures, by their names. An empty handle is still being painted.
  std::shared_ptr<HavenPainting>          painting;
  std::map<std::string, il2cpp::GcHandle> painted;
  // Textures that were not found, and whether some have not been searched for again.
  std::set<std::string> missed;
  bool                  search = false;
  // Created when something first needs them.
  std::unordered_map<std::string_view, il2cpp::GcHandle>      textures;
  std::unordered_map<const HavenThemeMesh*, il2cpp::GcHandle> meshes;
  std::vector<HavenThemeSwap>                                 swaps;
  std::vector<HavenThemeRepaint>                              repaints;
  size_t                                                      reported_swaps = 0;
};
// Leaked on purpose: its GC handles must not be released by static destructors after the runtime is gone.
HavenTheme& haven_theme = *new HavenTheme;

// --- Files ---

unity::Mesh* CreateHavenMesh(const HavenThemeModel& model)
{
  static_assert(sizeof(unity::Vector2) == 8 && sizeof(unity::Vector3) == 12 && sizeof(unity::Vector4) == 16);
  const auto as = []<typename T>(const auto& values, T) {
    return std::span<const T>(reinterpret_cast<const T*>(values.data()), values.size());
  };
  return unity::Mesh::Create(as(model.positions, unity::Vector3{}), as(model.normals, unity::Vector3{}),
                             as(model.tangents, unity::Vector4{}), as(model.uv, unity::Vector2{}), model.triangles);
}

// The loaded asset behind `handle`, or the one `create` makes for it, which Unity then keeps while nothing uses it.
template <typename T> T* KeptHavenAsset(il2cpp::GcHandle& handle, auto create)
{
  if (auto* loaded = handle.Get<T>(); unity::Alive(loaded))
    return loaded;
  T* asset = create();
  if (!asset)
    return nullptr;
  asset->SetHideFlags(unity::kDontUnloadUnusedAsset);
  handle = il2cpp::GcHandle::Strong(asset);
  return asset;
}

unity::Texture2D* HavenTexture(std::string_view file)
{
  return KeptHavenAsset<unity::Texture2D>(haven_theme.textures[file], [&]() -> unity::Texture2D* {
    const auto image = ReadHavenThemeImage(HavenAssets().Read(file));
    return image ? unity::Texture2D::FromDxt(image->width, image->height, image->alpha, image->data.data(),
                                             image->data.size())
                 : nullptr;
  });
}

unity::Mesh* HavenMesh(const HavenThemeMesh& mesh)
{
  return KeptHavenAsset<unity::Mesh>(haven_theme.meshes[&mesh], [&]() -> unity::Mesh* {
    if (mesh.file.empty())
      return CreateHavenMesh({});
    auto model = ReadHavenThemeModel(HavenAssets().Read(mesh.file));
    if (!model)
      return nullptr;
    for (auto& [x, y, z] : model->positions) {
      x = x * mesh.scale + mesh.x;
      y = y * mesh.scale;
      z = z * mesh.scale + mesh.z;
    }
    return CreateHavenMesh(*model);
  });
}

// --- Swapping ---

unity::Asset* HavenSwapCurrent(Il2CppObject* owner, std::string_view property)
{
  if (property.empty())
    return static_cast<unity::MeshFilter*>(owner)->sharedMesh();
  auto* name     = il2cpp::NewString(property);
  auto* material = static_cast<unity::Material*>(owner);
  return material->HasProperty(name) ? material->GetTexture(name) : nullptr;
}

void SetHavenSwap(Il2CppObject* owner, std::string_view property, Il2CppObject* asset)
{
  if (property.empty())
    static_cast<unity::MeshFilter*>(owner)->SetSharedMesh(static_cast<unity::Mesh*>(asset));
  else
    static_cast<unity::Material*>(owner)->SetTexture(il2cpp::NewString(property), static_cast<unity::Texture*>(asset));
}

// Whether Unity must keep a swap's original while nothing uses it, for ClearHavenTheme to put back.
void KeepHavenOriginal(const HavenThemeSwap& swap, bool keep)
{
  auto* original = swap.original.Get<unity::Asset>();
  if (!unity::Alive(original))
    return;
  const auto flags = original->HideFlags();
  original->SetHideFlags(keep ? flags | unity::kDontUnloadUnusedAsset : flags & ~unity::kDontUnloadUnusedAsset);
}

void SwapHavenAsset(Il2CppObject* owner, std::string_view property, unity::Asset* replacement)
{
  Il2CppObject* original = HavenSwapCurrent(owner, property);
  if (!unity::Alive(original))
    return;
  if (original == replacement) {
    // Either done before, or the game copied a material that wears the theme. The copy's original is the first one's.
    const HavenThemeSwap* first = nullptr;
    for (const auto& swap : haven_theme.swaps) {
      if (swap.property != property || swap.replacement.Get() != replacement)
        continue;
      if (swap.owner.Get() == owner)
        return;
      first = &swap;
    }
    if (!first)
      return;
    original = first->original.Get();
  } else {
    SetHavenSwap(owner, property, replacement);
  }
  haven_theme.swaps.push_back({.owner       = il2cpp::GcHandle::Strong(owner),
                               .property    = property,
                               .original    = il2cpp::GcHandle::Strong(original),
                               .replacement = il2cpp::GcHandle::Strong(replacement)});
  KeepHavenOriginal(haven_theme.swaps.back(), true);
}

void SetHavenValue(unity::Material* material, const HavenThemeValue& value)
{
  auto* property = il2cpp::NewString(value.property);
  if (value.vector)
    material->SetVector(property, value.value);
  else
    material->SetFloat(property, value.value.x);
}

void RepaintHavenMaterial(unity::Material* material, const std::string& name, const HavenThemeMaterial& theme)
{
  if (theme.values.empty())
    return;
  const HavenThemeRepaint* first = nullptr;
  for (const auto& repaint : haven_theme.repaints) {
    if (repaint.material.Get() == material)
      return;
    // A second material of that name is the game's copy of the first, which may wear the theme already.
    if (repaint.name == name)
      first = &repaint;
  }
  HavenThemeRepaint repaint{.material = il2cpp::GcHandle::Strong(material), .name = name};
  if (first)
    repaint.originals = first->originals;
  for (const auto& value : theme.values) {
    auto* property = il2cpp::NewString(value.property);
    if (!material->HasProperty(property))
      continue;
    if (!first)
      repaint.originals.push_back(
          {.property = value.property,
           .vector   = value.vector,
           .value    = value.vector ? material->GetVector(property) : unity::Vector4{material->GetFloat(property)}});
    SetHavenValue(material, value);
  }
  haven_theme.repaints.push_back(std::move(repaint));
}

// Lets go of what the game has unloaded.
void PruneHavenTheme()
{
  std::erase_if(haven_theme.repaints,
                [](const HavenThemeRepaint& repaint) { return !unity::Alive(repaint.material.Get()); });
  const auto pruned = std::erase_if(haven_theme.swaps, [](const HavenThemeSwap& swap) {
    if (unity::Alive(swap.owner.Get()))
      return false;
    KeepHavenOriginal(swap, false);
    return true;
  });
  // Owners can share an original, so one that is still needed may just have been let go.
  if (pruned)
    for (const auto& swap : haven_theme.swaps)
      KeepHavenOriginal(swap, true);
}

// The game adds " (Instance)" to the name of a material it copies for one object.
std::string HavenMaterialName(unity::Material* material)
{
  auto name = AsciiStrToLower(material->Name());
  name.resize(std::min(name.size(), name.find(" (instance)")));
  return name;
}

// --- Painted snow ---

// Where the game's asset cache may be: where Unity says, or else around its default for the platform.
std::vector<std::filesystem::path> HavenCaches()
{
  using unity::Application;
  std::vector<std::filesystem::path> caches{File::FromUtf8(unity::Caching::DefaultPath()),
                                            File::FromUtf8(Application::TemporaryCachePath())};
#if _WIN32
  // The cache is in a folder of LocalLow/Unity named after the company and product, though not to the letter. The
  // player's data is in LocalLow/<company>/<product>.
  caches.push_back(File::FromUtf8(Application::PersistentDataPath()).parent_path().parent_path() / "Unity");
#else
  if (const char* home = std::getenv("HOME"))
    caches.push_back(std::filesystem::path(home) / "Library/Caches" / Application::Identifier());
#endif
  return caches;
}

// Looks for bundles in the first cache that has any.
std::shared_ptr<const HavenSnowPainter> FindHavenPainter(const std::vector<std::filesystem::path>& caches)
{
  for (const auto& place : caches)
    for (const auto& cache : FindHavenCaches(place))
      if (auto painter = std::make_shared<const HavenSnowPainter>(cache); !painter->Names().empty())
        return painter;
  return nullptr;
}

void SearchHavenBundles(HavenPainting& painting, std::unique_lock<std::mutex>& lock)
{
  std::shared_ptr<const HavenSnowPainter> painter;
  std::vector<std::string>                names;
  lock.unlock();
  try {
    painter = FindHavenPainter(painting.caches);
    if (painter)
      names = painter->Names();
  } catch (const std::exception& error) {
    spdlog::warn("[HavenTheme] cannot look for the game's textures: {}", error.what());
  }
  lock.lock();
  if (!painting.scanned && names.empty()) {
    std::string places;
    for (const auto& cache : painting.caches) {
      // Without what comes before, which names the player's account.
      const auto text = (cache.parent_path().filename() / cache.filename()).generic_u8string();
      places += fmt::format("{}\"{}\"", places.empty() ? "" : ", ", std::string(text.begin(), text.end()));
    }
    spdlog::warn("[HavenTheme] no snow on buildings and roads yet: the game's downloaded textures are not in {}",
                 places);
  }
  painting.painter = std::move(painter);
  painting.names   = {names.begin(), names.end()};
  painting.scanned = true;
  for (const auto& name : painting.failed)
    painting.names.erase(name);
}

void PaintNextHavenTexture(HavenPainting& painting, std::unique_lock<std::mutex>& lock)
{
  const auto name = std::move(painting.wanted.front());
  painting.wanted.pop_front();
  // Another thread may have painted it along with one that belongs with it.
  if (painting.claimed.contains(name) || !painting.names.contains(name))
    return;
  const auto painter  = painting.painter;
  const auto together = painter->Together(name);
  painting.claimed.insert(together.begin(), together.end());
  std::vector<std::pair<std::string, HavenThemeImage>> images;
  lock.unlock();
  try {
    images = painter->Paint(name);
  } catch (const std::exception& error) {
    spdlog::warn("[HavenTheme] no snow on {}: {}", name, error.what());
  }
  lock.lock();
  for (const auto& other : together)
    if (std::ranges::find(images, other, &std::pair<std::string, HavenThemeImage>::first) == images.end()) {
      painting.failed.insert(other);
      painting.names.erase(other);
    }
  for (auto& [painted, image] : images)
    painting.done.insert_or_assign(painted, std::move(image));
}

// A painting thread. It never touches the game.
void RunHavenPainting(std::shared_ptr<HavenPainting> painting)
{
  std::unique_lock lock(painting->mutex);
  while (true) {
    painting->changed.wait(
        lock, [&] { return painting->stop || painting->scan || (painting->scanned && !painting->wanted.empty()); });
    if (painting->stop)
      return;
    ++painting->busy;
    if (std::exchange(painting->scan, false)) {
      const bool first = !painting->scanned;
      SearchHavenBundles(*painting, lock);
      painting->changed.notify_all();
      if (first) {
        // Not counted as busy: a painting that needs this waits for it anyway.
        --painting->busy;
        lock.unlock();
        HavenSnowPainter::Warm();
        lock.lock();
        continue;
      }
    } else {
      PaintNextHavenTexture(*painting, lock);
    }
    --painting->busy;
  }
}

void StartHavenPainting()
{
  haven_theme.painting         = std::make_shared<HavenPainting>();
  haven_theme.painting->caches = HavenCaches();
  // Half the processor at most, and no more than is worth the memory.
  const auto threads = std::clamp(std::thread::hardware_concurrency() / 2, 1u, 4u);
  for (unsigned i = 0; i < threads; ++i)
    std::thread(RunHavenPainting, haven_theme.painting).detach();
}

void StopHavenPainting()
{
  if (!haven_theme.painting)
    return;
  {
    const std::lock_guard lock(haven_theme.painting->mutex);
    haven_theme.painting->stop = true;
  }
  haven_theme.painting->changed.notify_all();
  haven_theme.painting.reset();
}

// Turns what has been painted into textures: a few at a time, or all of it behind the loading screen.
void CollectHavenPaintings(bool loading)
{
  constexpr size_t                                     kMost = 8;
  std::vector<std::pair<std::string, HavenThemeImage>> images;
  {
    // The game downloads a building when it first shows it, which may be after the search for bundles.
    static Throttle       throttle(std::chrono::seconds(20));
    const std::lock_guard lock(haven_theme.painting->mutex);
    if (haven_theme.search && (throttle.Due() || loading)) {
      haven_theme.search         = false;
      haven_theme.painting->scan = true;
      haven_theme.painting->changed.notify_one();
    }
    auto& done = haven_theme.painting->done;
    while (!done.empty() && (loading || images.size() < kMost)) {
      auto first = done.extract(done.begin());
      images.emplace_back(first.key(), std::move(first.mapped()));
    }
  }
  for (const auto& [name, image] : images)
    KeptHavenAsset<unity::Texture2D>(haven_theme.painted[name], [&] {
      return unity::Texture2D::FromDxt(image.width, image.height, image.alpha, image.data.data(), image.data.size());
    });
}

// Whether the game's texture `name` can wear painted snow, or may turn out to. Asks for it the first time.
bool WantHavenPainting(const std::string& name)
{
  auto&                 painting = *haven_theme.painting;
  const std::lock_guard lock(painting.mutex);
  if (!painting.scanned)
    return true;
  if (painting.names.contains(name)) {
    if (haven_theme.painted.try_emplace(name).second) {
      painting.wanted.push_back(name);
      painting.changed.notify_one();
    }
    return true;
  }
  // Every building has a number. Other textures are simply not among those that get snow.
  constexpr std::string_view kBuilding = "texture_pb_";
  if (name.starts_with(kBuilding) && name.size() > kBuilding.size() && name[kBuilding.size()] >= '0'
      && name[kBuilding.size()] <= '9' && haven_theme.missed.insert(name).second)
    haven_theme.search = true;
  return false;
}

// Puts painted snow on a material. Whether it has some, or may get some once it is painted.
bool PaintHavenMaterial(unity::Material* material)
{
  bool painted = false;
  for (const std::string_view property : {"_MainTex", "_MSAETex"}) {
    auto* current = HavenSwapCurrent(material, property);
    if (!unity::Alive(current))
      continue;
    // The theme's own textures have no name. Swapping one for itself notes a material that the game copied.
    if (std::ranges::any_of(haven_theme.swaps,
                            [&](const HavenThemeSwap& swap) { return swap.replacement.Get() == current; })) {
      SwapHavenAsset(material, property, current);
      painted = true;
      continue;
    }
    const auto name = AsciiStrToLower(current->Name());
    if (!WantHavenPainting(name))
      continue;
    painted = true;
    if (const auto found = haven_theme.painted.find(name); found != haven_theme.painted.end())
      if (auto* texture = found->second.Get<unity::Texture2D>(); unity::Alive(texture))
        SwapHavenAsset(material, property, texture);
  }
  return painted;
}

// --- Applying ---

// `painted` says for each material already seen whether it wears painted snow.
void ApplyHavenThemeTo(unity::Renderer* renderer, std::unordered_map<unity::Material*, bool>& painted)
{
  for (auto* material : il2cpp::Items(renderer->sharedMaterials())) {
    if (!unity::Alive(material))
      continue;
    const auto  name  = HavenMaterialName(material);
    const auto* theme = std::ranges::find(kHavenThemeMaterials, name, &HavenThemeMaterial::name);
    const bool  known = theme != std::end(kHavenThemeMaterials);
    // Many objects share a material.
    const auto [seen, first] = painted.try_emplace(material, false);
    if (first && (!known || theme->unpainted))
      seen->second = PaintHavenMaterial(material);
    if (!known || seen->second)
      continue;
    if (!theme->meshes.empty()) {
      auto* object = renderer->gameObject();
      auto* filter = object ? object->GetComponent<unity::MeshFilter>() : nullptr;
      auto* mesh   = filter ? filter->sharedMesh() : nullptr;
      if (unity::Alive(mesh)) {
        // The theme's own meshes have no name, so one that is already in place matches nothing here.
        const auto found = std::ranges::find(theme->meshes, AsciiStrToLower(mesh->Name()), &HavenThemeMesh::mesh);
        if (auto* replacement = found == theme->meshes.end() ? nullptr : HavenMesh(*found))
          SwapHavenAsset(filter, "", replacement);
      }
    }
    if (!first)
      continue;
    RepaintHavenMaterial(material, name, *theme);
    for (const auto& [property, file] : theme->textures)
      if (auto* replacement = HavenTexture(file))
        SwapHavenAsset(material, property, replacement);
  }
}

unity::Renderer* HavenFogRenderer()
{
  auto* volume    = FogVolume::Instance();
  auto* particles = unity::Alive(volume) ? volume->fogParticleSystem() : nullptr;
  auto* object    = unity::Alive(particles) ? particles->gameObject() : nullptr;
  return object ? object->GetComponent<unity::Renderer>() : nullptr;
}

// Puts the theme on what the Haven has loaded so far. Whether nothing is left to paint for that.
bool ApplyHavenTheme(unity::GameObject* root, bool loading)
{
  PruneHavenTheme();
  CollectHavenPaintings(loading);
  std::unordered_map<unity::Material*, bool> painted;
  for (auto* renderer : il2cpp::Items(root->GetComponentsInChildren<unity::Renderer>(true)))
    if (renderer)
      ApplyHavenThemeTo(renderer, painted);
  if (auto* fog = HavenFogRenderer())
    ApplyHavenThemeTo(fog, painted);

  {
    const std::lock_guard lock(haven_theme.painting->mutex);
    if (haven_theme.search || !haven_theme.painting->Settled())
      return false;
  }
  if (haven_theme.swaps.size() > haven_theme.reported_swaps) {
    haven_theme.reported_swaps = haven_theme.swaps.size();
    const auto meshes          = std::ranges::count(haven_theme.swaps, std::string_view(), &HavenThemeSwap::property);
    spdlog::info("[HavenTheme] replaced {} textures and {} meshes, and changed {} materials",
                 haven_theme.swaps.size() - static_cast<size_t>(meshes), meshes, haven_theme.repaints.size());
  }
  return true;
}

// --- Moving snow ---

// Calm snowfall hangs in front of the camera, in layers that fall at their own pace. The snowstorm drives over the
// ground, drawn with a copy of the fog's material so that it shows only where the fog does.
struct HavenSnowLayer {
  int   flakes; // in an area one screen high and three wide
  float size;   // of a flake, as a share of the screen's height
  float speed;  // screens per second
  float sway;
  float opacity;
};
constexpr std::array kHavenSnowLayers{
    HavenSnowLayer{8, 0.034f, 0.060f, 0.020f, 0.95f},  HavenSnowLayer{16, 0.025f, 0.047f, 0.016f, 0.90f},
    HavenSnowLayer{30, 0.018f, 0.036f, 0.012f, 0.85f}, HavenSnowLayer{54, 0.012f, 0.027f, 0.009f, 0.75f},
    HavenSnowLayer{90, 0.008f, 0.020f, 0.006f, 0.65f},
};
// A layer repeats after a little more than a screen, so that flakes leave the picture before they jump back.
constexpr float kHavenSnowRepeat = 1.2f;
// The storm repeats across the ground in tiles this wide, and crosses it at this many units per second.
constexpr float kHavenStormTile  = 3000.0f;
constexpr int   kHavenStormTiles = 5;
constexpr float kHavenStormSpeed = 750.0f;

struct HavenSnow {
  il2cpp::GcHandle                                      camera;
  std::array<il2cpp::GcHandle, kHavenSnowLayers.size()> layers;
  il2cpp::GcHandle                                      storm;
  il2cpp::GcHandle                                      storm_material;
  unity::Vector3                                        storm_heading{};
  // Everything created for the snow. Unity does not free meshes and materials with the objects that use them.
  std::vector<il2cpp::GcHandle> created;
  float                         time = 0.0f;
};
// Leaked for the same reason as the theme.
HavenSnow& haven_snow = *new HavenSnow;

unity::Vector3 HavenAdd(unity::Vector3 a, unity::Vector3 b)
{ return {a.x + b.x, a.y + b.y, a.z + b.z}; }

unity::Vector3 HavenUnit(unity::Vector3 v)
{ return v * (1.0f / std::max(std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z), 1e-6f)); }

unity::Vector3 HavenCross(unity::Vector3 a, unity::Vector3 b)
{ return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

// Adds a flat picture: cell `cell` of a texture that holds `cells` by `cells`, reaching `along` and `across` from its
// middle.
void AddHavenFlake(HavenThemeModel& model, unity::Vector3 middle, unity::Vector3 along, unity::Vector3 across, int cell,
                   int cells)
{
  const auto  first = static_cast<int32_t>(model.positions.size());
  const float left = static_cast<float>(cell % cells), bottom = static_cast<float>(cell / cells);
  for (const auto [x, y] : {std::pair{0, 0}, {0, 1}, {1, 1}, {1, 0}}) {
    const auto at = HavenAdd(middle, HavenAdd(across * (x ? 1.0f : -1.0f), along * (y ? 1.0f : -1.0f)));
    model.positions.push_back({at.x, at.y, at.z});
    model.normals.push_back({0.0f, 0.0f, -1.0f});
    model.tangents.push_back({1.0f, 0.0f, 0.0f, -1.0f});
    model.uv.push_back({(left + x) / cells, (bottom + y) / cells});
  }
  for (const int32_t corner : {0, 1, 2, 0, 2, 3})
    model.triangles.push_back(first + corner);
}

template <typename T> T* KeepHavenSnow(T* object)
{
  if (object)
    haven_snow.created.push_back(il2cpp::GcHandle::Strong(object));
  return object;
}

unity::Transform* CreateHavenSnowObject(std::string_view name, const HavenThemeModel& model, unity::Material* material)
{
  auto* object   = KeepHavenSnow(unity::GameObject::Create(name));
  auto* mesh     = KeepHavenSnow(CreateHavenMesh(model));
  auto* filter   = object ? object->AddComponent<unity::MeshFilter>() : nullptr;
  auto* renderer = object ? object->AddComponent<unity::MeshRenderer>() : nullptr;
  if (!mesh || !filter || !renderer)
    return nullptr;
  filter->SetSharedMesh(mesh);
  renderer->SetSharedMaterial(material);
  return object->transform();
}

void ClearHavenSnow()
{
  for (const auto& object : haven_snow.created)
    unity::Destroy(object.Get());
  const auto time = haven_snow.time;
  haven_snow      = {};
  haven_snow.time = time;
}

// The camera that draws the Haven: of those that see the ground's layer in perspective, the one that sees furthest.
unity::Camera* HavenCamera()
{
  unity::Camera* best     = nullptr;
  float          furthest = 0.0f;
  for (auto* camera : il2cpp::Items(unity::Camera::All())) {
    if (!unity::Alive(camera) || (camera->cullingMask() & 1) == 0 || camera->orthographic())
      continue;
    if (const auto far_plane = camera->farClipPlane(); far_plane > furthest) {
      best     = camera;
      furthest = far_plane;
    }
  }
  return best;
}

void CreateHavenSnowfall(unity::Transform* camera, unity::Texture* flakes)
{
  auto* shader = unity::Shader::Find("Sprites/Default");
  if (!shader) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[HavenTheme] no snowfall: the game has no Sprites/Default shader");
    return;
  }
  std::minstd_rand random(1);
  const auto pick = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
  for (size_t i = 0; i < kHavenSnowLayers.size(); ++i) {
    const auto&     layer = kHavenSnowLayers[i];
    HavenThemeModel model;
    for (int flake = 0; flake < layer.flakes; ++flake) {
      const float x = pick(-1.5f, 1.5f), y = pick(0.0f, kHavenSnowRepeat);
      const float turn = pick(0.0f, 2.0f * std::numbers::pi_v<float>), half = 0.5f * layer.size * pick(0.75f, 1.25f);
      const unity::Vector3 along{-std::sin(turn) * half, std::cos(turn) * half, 0.0f};
      const unity::Vector3 across{std::cos(turn) * half, std::sin(turn) * half, 0.0f};
      const int            cell = std::uniform_int_distribution(0, 15)(random);
      for (const float repeat : {0.0f, kHavenSnowRepeat})
        AddHavenFlake(model, {x, y + repeat, 0.0f}, along, across, cell, 4);
    }
    auto* material = KeepHavenSnow(il2cpp::New<unity::Material>(shader));
    if (!material)
      return;
    material->SetTexture(il2cpp::NewString("_MainTex"), flakes);
    material->SetVector(il2cpp::NewString("_Color"), {1.0f, 1.0f, 1.0f, layer.opacity});
    auto* transform = CreateHavenSnowObject("HavenSnowfall", model, material);
    if (!transform)
      return;
    transform->SetParent(camera, false);
    haven_snow.layers[i] = il2cpp::GcHandle::Strong(transform);
  }
}

// The storm's material follows the fog's: the game updates that one as ground is cleared.
void UpdateHavenStormMaterial(unity::Material* fog, unity::Texture* flakes)
{
  auto* material = haven_snow.storm_material.Get<unity::Material>();
  material->CopyPropertiesFrom(fog);
  material->SetTexture(il2cpp::NewString("_MainTex"), flakes);
  // The shader doubles this. The other value fades the flakes only right at the ground.
  material->SetVector(il2cpp::NewString("_TintColor"), {0.5f, 0.5f, 0.5f, 0.5f});
  material->SetFloat(il2cpp::NewString("_InvFade"), 0.2f);
}

void CreateHavenStorm(unity::Transform* camera, unity::Material* fog, unity::Texture* flakes)
{
  // Down and to the left across the screen, level with the ground.
  const auto origin = camera->TransformPoint({}) * -1.0f;
  const auto axis   = [&](unity::Vector3 local) { return HavenUnit(HavenAdd(camera->TransformPoint(local), origin)); };
  const auto right = axis({1.0f, 0.0f, 0.0f}), forward = axis({0.0f, 0.0f, 1.0f});
  const auto away          = HavenUnit({forward.x, 0.0f, forward.z});
  const auto heading       = HavenUnit(HavenAdd(right * -1.0f, away * -0.55f));
  const auto side          = HavenUnit(HavenCross(heading, forward));
  haven_snow.storm_heading = heading;

  std::minstd_rand random(2);
  const auto pick = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
  HavenThemeModel model;
  for (int flake = 0; flake < 500; ++flake) {
    const unity::Vector3 at{pick(0.0f, kHavenStormTile), pick(40.0f, 450.0f), pick(0.0f, kHavenStormTile)};
    // One in six is a long gust of powder, the last cell of the texture.
    const bool gust  = flake % 6 == 0;
    const auto size  = pick(0.7f, 1.3f);
    const auto along = heading * (size * (gust ? 330.0f : 42.0f)), across = side * (size * (gust ? 75.0f : 17.0f));
    for (int x = 0; x < kHavenStormTiles; ++x)
      for (int z = 0; z < kHavenStormTiles; ++z)
        AddHavenFlake(model, HavenAdd(at, {x * kHavenStormTile, 0.0f, z * kHavenStormTile}), along, across,
                      gust ? 3 : flake % 3, 2);
  }
  auto* material = KeepHavenSnow(il2cpp::New<unity::Material>(fog));
  if (!material)
    return;
  haven_snow.storm_material = il2cpp::GcHandle::Strong(material);
  UpdateHavenStormMaterial(fog, flakes);
  if (auto* transform = CreateHavenSnowObject("HavenSnowstorm", model, material))
    haven_snow.storm = il2cpp::GcHandle::Strong(transform);
}

// Creates what is missing: the game destroys the snow with the camera or the scene. Runs with the theme's check.
void UpdateHavenSnow()
{
  auto* snowfall  = HavenTexture("snowfall.dds");
  auto* snowstorm = HavenTexture("snowstorm.dds");
  auto* camera    = snowfall || snowstorm ? HavenCamera() : nullptr;
  auto* component = camera ? camera->As<unity::Component>() : nullptr;
  auto* transform = component ? component->transform() : nullptr;
  if (!transform)
    return;
  if (haven_snow.camera.Get() != camera) {
    ClearHavenSnow();
    haven_snow.camera = il2cpp::GcHandle::Strong(camera);
    if (snowfall)
      CreateHavenSnowfall(transform, snowfall);
  }

  auto* fog       = snowstorm ? HavenFogRenderer() : nullptr;
  auto* object    = fog && fog->enabled() ? fog->gameObject() : nullptr;
  auto* materials = object && object->activeInHierarchy() ? fog->sharedMaterials() : nullptr;
  auto* material  = materials && materials->size() ? (*materials)[0] : nullptr;
  auto* storm     = haven_snow.storm.Get<unity::Transform>();
  // Without its mask the storm would cover the whole base.
  const bool masked = unity::Alive(material) && unity::Alive(material->GetTexture(il2cpp::NewString("_ClearMask")));
  if (unity::Alive(storm)) {
    storm->gameObject()->SetActive(masked);
    if (masked)
      UpdateHavenStormMaterial(material, snowstorm);
  } else if (masked) {
    CreateHavenStorm(transform, material, snowstorm);
  }
}

void MoveHavenSnow()
{
  auto* camera = haven_snow.camera.Get<unity::Camera>();
  if (!unity::Alive(camera))
    return;
  // Starts over once an hour, with a small jump: the movement gets coarser as the number grows.
  haven_snow.time  = std::fmod(haven_snow.time + std::min(unity::Time::deltaTime(), 0.1f), 3600.0f);
  const float time = haven_snow.time;

  // Right behind the near plane, where nothing in the Haven can come between.
  const float distance = std::max(camera->nearClipPlane() * 1.5f, 0.5f);
  const float height   = 2.0f * distance * std::tan(camera->fieldOfView() * std::numbers::pi_v<float> / 360.0f);
  for (size_t i = 0; i < kHavenSnowLayers.size(); ++i) {
    auto* transform = haven_snow.layers[i].Get<unity::Transform>();
    if (!unity::Alive(transform))
      continue;
    const auto& layer = kHavenSnowLayers[i];
    const float fall  = std::fmod(time * layer.speed, kHavenSnowRepeat);
    const float sway  = layer.sway * std::sin(time * (0.35f + 0.07f * i) + 1.7f * i);
    transform->SetLocalScale({height, height, height});
    transform->SetLocalPosition(
        {sway * height, (-0.5f * kHavenSnowRepeat - fall) * height, distance * (1.0f + 0.02f * i)});
  }
  if (auto* storm = haven_snow.storm.Get<unity::Transform>(); unity::Alive(storm)) {
    // The tiles stay centred on the base's middle, which is the origin, to within half a tile.
    const auto at = [&](float heading) {
      const float tiles = heading * kHavenStormSpeed * time / kHavenStormTile;
      return kHavenStormTile * (tiles - std::floor(tiles) - 0.5f - 0.5f * kHavenStormTiles);
    };
    storm->SetLocalPosition({at(haven_snow.storm_heading.x), 0.0f, at(haven_snow.storm_heading.z)});
  }
}

// --- Theme ---

// Puts the game's look back and frees what the theme created.
void ClearHavenTheme()
{
  StopHavenPainting();
  ClearHavenSnow();
  PruneHavenTheme();
  for (const auto& repaint : haven_theme.repaints)
    for (const auto& value : repaint.originals)
      SetHavenValue(repaint.material.Get<unity::Material>(), value);
  for (const auto& swap : haven_theme.swaps) {
    // The game may have given the owner another asset since.
    if (unity::Alive(swap.original.Get())
        && HavenSwapCurrent(swap.owner.Get(), swap.property) == swap.replacement.Get())
      SetHavenSwap(swap.owner.Get(), swap.property, swap.original.Get());
    KeepHavenOriginal(swap, false);
  }
  for (const auto& [file, texture] : haven_theme.textures)
    unity::Destroy(texture.Get());
  for (const auto& [name, texture] : haven_theme.painted)
    unity::Destroy(texture.Get());
  for (const auto& [row, mesh] : haven_theme.meshes)
    unity::Destroy(mesh.Get());
  haven_theme = {};
}

// Called only for an enabled theme on a Haven visit. A missing pack must
// never delay the game's loading screen. Check once per game session.
bool HavenPackReady()
{
  static const bool ready = [] {
    const auto path = File::Path("haven.pak");
    if (HavenAssets().Open(path))
      return true;
#if defined(_WIN32)
    if (path.has_parent_path() && HavenAssets().Open("haven.pak"))
      return true;
#endif
    spdlog::info("[HavenTheme] haven.pak missing or incompatible, using game visuals");
    return false;
  }();
  return ready;
}

// Follows the setting. Whether the theme is on.
bool FollowHavenThemeSetting()
{
  if (const bool on = Config::Get().graphics.use_haven_winter_theme && HavenPackReady(); on != haven_theme.on) {
    ClearHavenTheme();
    haven_theme.on = on;
    if (on)
      StartHavenPainting();
  }
  return haven_theme.on;
}

// --- Loading screen ---

// The roads are made ready here too, with or without the theme.

// The wait for the theme on one visit to the Haven.
struct HavenLoading {
  using Clock = std::chrono::steady_clock;
  Clock::time_point                first, last;
  std::optional<Clock::time_point> ready; // when the game was done
  bool                             over = false;
} haven_loading;

// Whether the loading screen has to wait for the theme. Called every frame once the game has loaded the Haven.
bool WaitForHavenTheme(unity::GameObject* root, HavenLoading::Clock::time_point now)
{
  // The game gives up on a section that loads for too long, after 30 seconds unless it is set otherwise. A Haven
  // without its theme is better than none.
  constexpr std::chrono::seconds kLongestWait(8), kLongestLoad(15);

  static Throttle throttle(std::chrono::milliseconds(100));
  const auto      waited = std::chrono::duration_cast<std::chrono::milliseconds>(now - *haven_loading.ready);
  if (throttle.Due() && ApplyHavenTheme(root, true)) {
    spdlog::info("[HavenTheme] the loading screen waited {} ms for the theme", waited.count());
    return false;
  }
  if (waited < kLongestWait && now - haven_loading.first < kLongestLoad)
    return true;
  spdlog::warn("[HavenTheme] the theme was not ready after {} ms; opening the Haven without all of it", waited.count());
  return false;
}

bool PlanetaryStarbaseManager_get_AreInitialVisualsReady_Hook(auto original, PlanetaryStarbaseManager* _this)
{
  const auto now   = HavenLoading::Clock::now();
  const bool ready = original(_this);
  // The game asks every frame while the Haven loads, so a gap means another visit. So does loading again.
  if (now - haven_loading.last > std::chrono::seconds(5) || (haven_loading.over && !ready))
    haven_loading = {.first = now};
  haven_loading.last = now;
  if (!ready)
    return false;
  if (haven_loading.over)
    return true;
  auto* root = PlanetaryStarbaseManager::Visuals();
  if (!root) {
    auto* loader = _this->prefabsLoader();
    root         = unity::Alive(loader) ? loader->gameObject() : nullptr;
  }
  if (!haven_loading.ready)
    haven_loading.ready = now;
  if (root && FollowHavenThemeSetting() && WaitForHavenTheme(root, now))
    return false;
  if (root)
    PrepareHavenRoads(root);
  haven_loading.over = true;
  return true;
}

bool InstallHavenThemeLoading()
{
  il2cpp::HookSet hooks("HavenThemeLoading");
  IL2CPP_STAGE(hooks, PlanetaryStarbaseManager::Class::Method("get_AreInitialVisualsReady"),
               PlanetaryStarbaseManager_get_AreInitialVisualsReady_Hook);
  return hooks.Commit();
}

// --- Frame ---

void HavenThemeFrame()
{
  static bool inside = false;
  if (!Config::Get().graphics.use_haven_winter_theme) {
    if (haven_theme.on)
      ClearHavenTheme();
    inside = false;
    return;
  }
  if (Hub::CurrentSection() != SectionID::Starbase_Planetary) {
    inside = false;
    if (haven_snow.camera.Get())
      ClearHavenSnow();
    return;
  }
  if (!FollowHavenThemeSetting())
    return;
  // Buildings stream in one by one, and a move or an upgrade loads new ones.
  static Throttle throttle(std::chrono::milliseconds(500));
  if (throttle.Due() || !inside) {
    if (auto* root = PlanetaryStarbaseManager::Visuals())
      ApplyHavenTheme(root, false);
    UpdateHavenSnow();
  }
  inside = true;
  MoveHavenSnow();
}
} // namespace

const Feature kHavenTheme{"HavenTheme", nullptr, nullptr, HavenThemeFrame};
const Feature kHavenThemeLoading{"HavenThemeLoading", &Config::Patches::haventhemeloadinghooks,
                                 InstallHavenThemeLoading};
