// The Haven's themes, selected by [graphics] haven_theme. Each has its own ground and sea, growth, fog with a storm in
// it, something that falls in front of the camera, and a cover on buildings, roads and rocks:
// - Winter: snow, ice, firs and decorated trees, a snowstorm and snowflakes.
// - Borg: dark panels, conduits and rows of lights, over dark depths where the sea was, machines and pylons
//   that throw sparks, lightning in a green haze, and plating that spreads over the buildings.
// - Bioluminescent: a night of dark growth in which threads, cells and rings glow, tall mushrooms and lantern plants, a
//   sea that lights up, mist in several colours, and swarms of fireflies over all of it.
// - Desert: red dunes that have buried old machines, the bare bed of a dried-out sea with its old coast, wrecks, worn
//   pillars of rock, dry shrubs and a sandstorm.
// The covers are painted on the game's own textures, on threads of their own, from the asset bundles the game has
// downloaded; the rest is built into the mod. Nothing on disk changes: a theme goes onto the game's objects while the
// Haven is open, and comes off when another is selected. The Haven's loading screen waits for it.

#include "config.h"
#include "features/features.h"
#include "file.h"
#include "haven/bioluminescent_files.h"
#include "haven/borg_files.h"
#include "haven/desert_files.h"
#include "haven/snow.h"
#include "haven/theme_file.h"
#include "haven/winter_files.h"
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

// How a material keeps moving.
enum class HavenMotion {
  kNone,
  kGlow, // glows by its texture, swelling and fading
};

// What changes on everything drawn with one of the game's materials. All names of the game's are in lower case.
struct HavenThemeMaterial {
  std::string_view                   name;
  std::span<const HavenThemeValue>   values;
  std::span<const HavenThemeTexture> textures;
  std::span<const HavenThemeMesh>    meshes;
  // The textures and meshes are only for when the material's own texture cannot be painted.
  bool        unpainted = false;
  HavenMotion motion    = HavenMotion::kNone;
  // Its meshes throw up sparks, or let light and spores rise.
  bool erupts = false;
};

// - Winter -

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

constexpr HavenThemeMaterial kHavenWinterMaterials[] = {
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

// - What the other themes share -

// A narrow sheen: the game's wide one turns black ground grey all over.
constexpr HavenThemeValue kHavenDarkStoneValues[] = {HavenNumber("_Smoothness", 0.55f)};
// The ground repeats each of its four tiles this often. The game's 6 to 16 times would make small plates of the cracks.
constexpr HavenThemeValue kHavenGroundValues[] = {
    HavenNumber("_Smoothness", 0.55f), HavenNumber("_Tile0", 5.7f), HavenNumber("_Tile1", 4.7f),
    HavenNumber("_Tile2", 4.1f),       HavenNumber("_Tile3", 6.3f),
};

// Custom/WaterLite can only slide a texture along, so a theme's sea is a surface of its own, right below: see HavenSea.
// While that is there, ShowHavenSea makes the game's water clear, and it draws no more than the edge where the sea
// meets the shore. Without it, the water has the sea's colour.
constexpr std::string_view kHavenWater        = "mat_pb_water";
constexpr std::string_view kHavenFog          = "cloud_2x2_soft_ab";
constexpr HavenThemeValue  kHavenClearWater[] = {HavenVector("_ShallowColor", {}), HavenVector("_DeepColor", {})};
constexpr auto HavenWaterValues(unity::Vector4 shallow, unity::Vector4 deep, unity::Vector4 edge, float strength)
{
  return std::array{
      HavenVector("_ShallowColor", shallow),
      HavenVector("_DeepColor", deep),
      HavenVector("_FoamColor", edge),
      HavenNumber("_FoamTiling", 900.0f),
      HavenNumber("_FoamSpeed", 0.009f),
      HavenNumber("_FoamIntensity", 0.0f),
      HavenNumber("_FoamContactWidth", 14.0f),
      HavenNumber("_FoamContactIntensity", strength),
      HavenNumber("_FoamContactSharpness", 1.5f),
      HavenNumber("_CrestIntensity", 0.0f),
      HavenNumber("_WaveSpeed", 0.3f),
  };
}
// The purple film over the ground that is still locked.
constexpr HavenThemeValue kHavenScorchValues[] = {HavenNumber("_Desaturate", 1.0f), HavenNumber("_ColorBoost", 0.35f),
                                                  HavenNumber("_Smoothness", 0.55f)};
// The sand around buildings and growth. Its colour multiplies the texture, and comes out as black as the ground.
constexpr HavenThemeValue kHavenDirtValues[] = {HavenVector("_DirtColor", {0.04f, 0.055f, 0.10f, 1.0f})};

// MoveHavenMaterials changes the strength.
constexpr HavenThemeValue kHavenGlowValues[] = {HavenVector("_EmissionColor", {1.0f, 1.0f, 1.0f, 1.0f}),
                                                HavenNumber("_EmissionStrength", 1.7f)};

// Each theme has two kinds of growth where winter has its trees: one for the crystals and flowers, and one for the
// trees.
struct HavenGrowthMeshes {
  std::array<HavenThemeMesh, std::size(kHavenCrystals)>    crystals;
  std::array<HavenThemeMesh, std::size(kHavenCrystalPits)> pits;
  std::array<HavenThemeMesh, std::size(kHavenFlowers)>     flowers;
  std::array<HavenThemeMesh, std::size(kHavenPurpleTrees)> purple_trees;
  std::array<HavenThemeMesh, std::size(kHavenGoldenTrees)> golden_trees;
};
// Winter has up to four models of a kind. A model keeps its number, the last character before the extension.
using HavenModels = std::array<std::string_view, 4>;
constexpr HavenGrowthMeshes HavenInPlaceOfTrees(const HavenModels& crystals, const HavenModels& trees)
{
  const auto in_place_of = []<size_t Count>(const HavenThemeMesh(&winter)[Count], const HavenModels& models) {
    std::array<HavenThemeMesh, Count> meshes{};
    for (size_t i = 0; i < Count; ++i) {
      meshes[i]      = winter[i];
      meshes[i].file = models[winter[i].file[winter[i].file.find('.') - 1] - '1'];
    }
    return meshes;
  };
  return {in_place_of(kHavenCrystals, crystals), in_place_of(kHavenCrystalPits, crystals),
          in_place_of(kHavenFlowers, crystals), in_place_of(kHavenPurpleTrees, trees),
          in_place_of(kHavenGoldenTrees, trees)};
}

// What every theme but winter changes.
struct HavenGrowthLook {
  std::span<const HavenThemeValue>   values; // of the glow
  std::span<const HavenThemeTexture> textures;
  HavenMotion                        motion = HavenMotion::kNone;
  bool                               erupts = false;
};
struct HavenChanges {
  std::span<const HavenThemeValue>   ground, stones, locked, dirt;
  std::span<const HavenThemeTexture> ground_textures;
  std::span<const HavenThemeTexture> locked_textures = {};
  std::span<const HavenThemeValue>   water;
  std::span<const HavenThemeTexture> water_textures;
  std::span<const HavenThemeValue>   fog;
  std::span<const HavenThemeTexture> fog_textures;
  const HavenGrowthMeshes&           meshes;
  HavenGrowthLook                    crystals, trees;
};
constexpr auto HavenMaterialsOf(const HavenChanges& to)
{
  const auto growth = [](std::string_view name, const HavenGrowthLook& look, std::span<const HavenThemeMesh> meshes) {
    return HavenThemeMaterial{name, look.values, look.textures, meshes, false, look.motion, look.erupts};
  };
  return std::array{
      HavenThemeMaterial{"mat_pb_ground", to.ground, to.ground_textures, {}, true},
      HavenThemeMaterial{"mat_pb_stones", to.stones, {}, {}, true},
      HavenThemeMaterial{kHavenWater, to.water, to.water_textures, {}},
      HavenThemeMaterial{"mat_pb_terraincorruption", to.locked, to.locked_textures, {}},
      HavenThemeMaterial{"buildingdirt_shared", to.dirt, {}, {}},
      HavenThemeMaterial{kHavenFog, to.fog, to.fog_textures, {}},
      growth("mat_pb_crystals", to.crystals, to.meshes.crystals),
      growth("mat_pb_ground_crystals", to.crystals, to.meshes.pits),
      HavenThemeMaterial{"mat_pb_ground_crystals_mask", {}, {}, kHavenPitMasks},
      growth("mat_pb_toxic_flower", to.crystals, to.meshes.flowers),
      growth("mat_pb_co_tree", to.trees, to.meshes.purple_trees),
      growth("mat_pb_env_tree_02", to.trees, to.meshes.golden_trees),
      HavenThemeMaterial{"mat_pb_env_mushroom", {}, {}, kHavenMushrooms, true},
      HavenThemeMaterial{"mat_pb_env_groundrocks", {}, {}, kHavenGroundRocks, true},
      HavenThemeMaterial{"mat_fx_crystals", kHavenNoGlow, {}, {}},
      HavenThemeMaterial{"fx_smoke_wispy_add_02", kHavenNoGlow, {}, {}},
  };
}

// - Borg -

constexpr HavenThemeTexture kHavenPlateTextures[]  = {{"_MainTex", "borg_ground.dds"}};
constexpr HavenThemeTexture kHavenDepthsTextures[] = {{"_FoamTex", "borg_depths.dds"}};
constexpr auto              kHavenDepthsValues =
    HavenWaterValues({0.01f, 0.05f, 0.03f, 1.0f}, {0.004f, 0.018f, 0.014f, 1.0f}, {0.10f, 0.90f, 0.25f, 1.0f}, 0.5f);
// As for the snow cloud, against the purple of the particles.
constexpr HavenThemeTexture kHavenHazeTextures[] = {{"_MainTex", "borg_haze.dds"}};
constexpr HavenThemeValue   kHavenHazeValues[]   = {HavenVector("_TintColor", {2.0f, 3.0f, 1.7f, 0.34f})};
constexpr HavenThemeTexture kHavenBorgTextures[] = {{"_MainTex", "borg.dds"},
                                                    {"_MSAETex", "borg_msae.dds"},
                                                    {"_BumpMap", "flat_normal.dds"}};
constexpr auto              kHavenBorgMeshes =
    HavenInPlaceOfTrees({"borg_node_1.mesh", "borg_node_2.mesh", "borg_node_3.mesh", "borg_node_2.mesh"},
                        {"borg_pylon_1.mesh", "borg_pylon_2.mesh", "borg_pylon_3.mesh", "borg_pylon_2.mesh"});
constexpr auto kHavenBorgMaterials =
    HavenMaterialsOf({.ground          = kHavenGroundValues,
                      .stones          = kHavenDarkStoneValues,
                      .locked          = kHavenScorchValues,
                      .dirt            = kHavenDirtValues,
                      .ground_textures = kHavenPlateTextures,
                      .water           = kHavenDepthsValues,
                      .water_textures  = kHavenDepthsTextures,
                      .fog             = kHavenHazeValues,
                      .fog_textures    = kHavenHazeTextures,
                      .meshes          = kHavenBorgMeshes,
                      .crystals        = {kHavenGlowValues, kHavenBorgTextures, HavenMotion::kGlow, true},
                      .trees           = {kHavenGlowValues, kHavenBorgTextures, HavenMotion::kGlow}});

// - Bioluminescent -

constexpr HavenThemeTexture kHavenMossTextures[] = {{"_MainTex", "moss_ground.dds"}};
// Dull: the sun on wet ground would turn it brown.
constexpr HavenThemeValue   kHavenMossValues[]      = {HavenNumber("_Smoothness", 0.12f), HavenNumber("_Tile0", 5.7f),
                                                       HavenNumber("_Tile1", 4.7f), HavenNumber("_Tile2", 4.1f),
                                                       HavenNumber("_Tile3", 6.3f)};
constexpr HavenThemeTexture kHavenGlowSeaTextures[] = {{"_FoamTex", "glow_sea.dds"}};
constexpr auto              kHavenGlowSeaValues =
    HavenWaterValues({0.01f, 0.09f, 0.15f, 1.0f}, {0.008f, 0.035f, 0.085f, 1.0f}, {0.10f, 0.80f, 0.85f, 1.0f}, 0.9f);
constexpr HavenThemeTexture kHavenMistTextures[]   = {{"_MainTex", "mist.dds"}};
constexpr HavenThemeValue   kHavenMistValues[]     = {HavenVector("_TintColor", {2.0f, 3.0f, 1.7f, 0.32f})};
constexpr HavenThemeValue   kHavenMossDirtValues[] = {HavenVector("_DirtColor", {0.035f, 0.06f, 0.20f, 1.0f})};
constexpr HavenThemeTexture kHavenPlantTextures[]  = {{"_MainTex", "glow_plants.dds"},
                                                      {"_MSAETex", "glow_plants_msae.dds"},
                                                      {"_BumpMap", "flat_normal.dds"}};
constexpr auto              kHavenPlantMeshes =
    HavenInPlaceOfTrees({"mushrooms_1.mesh", "mushrooms_2.mesh", "mushrooms_3.mesh", "mushrooms_2.mesh"},
                        {"fern_1.mesh", "fern_2.mesh", "fern_3.mesh", "fern_2.mesh"});
constexpr auto kHavenBioluminescentMaterials =
    HavenMaterialsOf({.ground          = kHavenMossValues,
                      .stones          = kHavenDarkStoneValues,
                      .locked          = kHavenScorchValues,
                      .dirt            = kHavenMossDirtValues,
                      .ground_textures = kHavenMossTextures,
                      .water           = kHavenGlowSeaValues,
                      .water_textures  = kHavenGlowSeaTextures,
                      .fog             = kHavenMistValues,
                      .fog_textures    = kHavenMistTextures,
                      .meshes          = kHavenPlantMeshes,
                      .crystals        = {kHavenGlowValues, kHavenPlantTextures, HavenMotion::kGlow, true},
                      .trees           = {kHavenGlowValues, kHavenPlantTextures, HavenMotion::kGlow, true}});

// - Desert -

constexpr HavenThemeTexture kHavenSandTextures[] = {{"_MainTex", "dunes.dds"}};
// Larger than the other themes' tiles, for dunes of a good size.
constexpr HavenThemeValue   kHavenSandValues[]     = {HavenNumber("_Smoothness", 0.10f), HavenNumber("_Tile0", 3.7f),
                                                      HavenNumber("_Tile1", 3.1f), HavenNumber("_Tile2", 2.9f),
                                                      HavenNumber("_Tile3", 4.3f)};
constexpr HavenThemeTexture kHavenSeabedTextures[] = {{"_FoamTex", "seabed.dds"}};
// Without the sea's own surface, the game's water is as brown as the bed.
constexpr HavenThemeValue kHavenSeabedValues[] = {
    HavenVector("_ShallowColor", {0.60f, 0.38f, 0.24f, 1.0f}),
    HavenVector("_DeepColor", {0.46f, 0.28f, 0.17f, 1.0f}),
    HavenVector("_FoamColor", {0.66f, 0.42f, 0.27f, 1.0f}),
    HavenNumber("_FoamTiling", 420.0f),
    HavenNumber("_FoamSpeed", 0.0f),
    HavenNumber("_FoamIntensity", 0.0f),
    HavenNumber("_FoamContactIntensity", 0.0f),
    HavenNumber("_CrestIntensity", 0.0f),
    HavenNumber("_WaveAmplitude", 0.0f),
    HavenNumber("_WaveSpeed", 0.0f),
    HavenVector("_ScrollSpeed1", {}),
    HavenVector("_ScrollSpeed2", {}),
    HavenNumber("_NormalStrength", 0.0f),
    HavenNumber("_SpecIntensity", 0.0f),
    HavenNumber("_ReflIntensity", 0.0f),
    HavenNumber("_FresnelMin", 0.0f),
    HavenNumber("_FresnelMax", 0.0f),
};
// The game gives each particle of its fog one of many colours, from purple to pink, and no tint makes sand of them all.
// The storm covers the locked ground instead, and ShowHavenFog hides the fog while it does. Without the storm, this is
// as close to sand as the fog gets.
constexpr HavenThemeValue kHavenDustValues[] = {HavenVector("_TintColor", {2.0f, 2.9f, 1.25f, 0.46f})};
constexpr HavenThemeValue kHavenNoFog        = HavenVector("_TintColor", {});
// The film has a texture of its own, which would be grey without its purple.
constexpr HavenThemeTexture kHavenSandFilmTextures[] = {{"_MainTex", "sand_film.dds"}};
constexpr HavenThemeValue   kHavenSandFilmValues[]   = {HavenNumber("_Smoothness", 0.10f),
                                                        HavenVector("_RimColor", {0.50f, 0.26f, 0.14f, 1.0f})};
constexpr HavenThemeValue   kHavenSandDirtValues[]   = {HavenVector("_DirtColor", {0.45f, 0.31f, 0.30f, 1.0f})};
constexpr HavenThemeTexture kHavenDesertTextures[]   = {{"_MainTex", "desert.dds"},
                                                        {"_MSAETex", "desert_msae.dds"},
                                                        {"_BumpMap", "flat_normal.dds"}};
constexpr auto              kHavenDesertMeshes =
    HavenInPlaceOfTrees({"wreck_1.mesh", "hoodoos_1.mesh", "wreck_2.mesh", "wreck_3.mesh"},
                        {"shrub_1.mesh", "shrub_2.mesh", "shrub_3.mesh", "hoodoos_2.mesh"});
constexpr auto kHavenDesertMaterials = HavenMaterialsOf({.ground          = kHavenSandValues,
                                                         .stones          = {},
                                                         .locked          = kHavenSandFilmValues,
                                                         .dirt            = kHavenSandDirtValues,
                                                         .ground_textures = kHavenSandTextures,
                                                         .locked_textures = kHavenSandFilmTextures,
                                                         .water           = kHavenSeabedValues,
                                                         .water_textures  = kHavenSeabedTextures,
                                                         .fog             = kHavenDustValues,
                                                         .fog_textures    = {},
                                                         .meshes          = kHavenDesertMeshes,
                                                         .crystals        = {{}, kHavenDesertTextures},
                                                         .trees           = {{}, kHavenDesertTextures}});

// - Looks -

// Flakes hang in front of the camera, in layers that fall at their own pace.
struct HavenFlakeLayer {
  int   flakes; // in an area one screen high and three wide
  float size;   // of a flake, as a share of the screen's height
  float speed;  // screens per second; below zero they rise
  float sway;
  float opacity;
};
constexpr std::array kHavenSnowflakes{
    HavenFlakeLayer{8, 0.034f, 0.060f, 0.020f, 0.95f},  HavenFlakeLayer{16, 0.025f, 0.047f, 0.016f, 0.90f},
    HavenFlakeLayer{30, 0.018f, 0.036f, 0.012f, 0.85f}, HavenFlakeLayer{54, 0.012f, 0.027f, 0.009f, 0.75f},
    HavenFlakeLayer{90, 0.008f, 0.020f, 0.006f, 0.65f},
};
// Small puffs: their colour, and how thick they are.
struct HavenPuffLook {
  unity::Vector3 color;
  float          opacity;
};
// Small lights, which change from one colour to another while they last.
struct HavenSparkLook {
  unity::Vector3 young, old;
};
// A line that the water has left on a dry bed as it sank.
struct HavenSeaStep {
  float level; // the bed below it has this shade, down to the next step
  float shade;
};
// A sea of something other than water, and what rises from it and from the growth.
struct HavenSeaLook {
  std::string_view                 texture;
  std::span<const HavenThemeValue> water;   // the material's, whose first two values are the colours without the sea
  float                            current; // how fast it flows, from 0 to 1. Zero keeps it still
  float                            swell;   // how much its brightness changes, from 0 to 1
  // The lines that the water has left on a dry bed as it sank, in place of a surface that flows: see CreateHavenSea.
  std::span<const HavenSeaStep> steps = {};
  // What lies on the bed at kHavenCrash.
  std::string_view crash = {};
  // Lightning in the fog, for an electric theme.
  std::string_view plasma = {};
  // At places in the sea: wisps, a light that comes and goes, and sparks thrown up with it.
  HavenPuffLook  wisps;
  unity::Vector3 light;
  float          light_opacity;
  HavenSparkLook drops{};
  // Over what erupts.
  unity::Vector3 vent_light{};
  HavenPuffLook  vent_puffs{};
  HavenSparkLook vent_sparks{};
  // Fireflies: swarms all over the base, the fog and the sea, and a few at each place in the sea and at the growth,
  // where the sparks float up rather than being thrown.
  bool fireflies = false;
  // Short flashes with sparks in place of all that floats, and lightning in the fog.
  bool electric = false;
};
constexpr HavenSeaLook kHavenDepths{.texture       = "borg_depths.dds",
                                    .water         = kHavenDepthsValues,
                                    .current       = 0.0f,
                                    .swell         = 0.35f,
                                    .plasma        = "borg_plasma.dds",
                                    .light         = {0.20f, 1.0f, 0.40f},
                                    .light_opacity = 0.50f,
                                    .drops         = {{0.95f, 1.0f, 0.90f}, {0.10f, 0.90f, 0.25f}},
                                    .vent_light    = {0.15f, 0.95f, 0.32f},
                                    .vent_sparks   = {{0.95f, 1.0f, 0.90f}, {0.10f, 0.90f, 0.25f}},
                                    .electric      = true};
constexpr HavenSeaLook kHavenGlowSea{.texture       = "glow_sea.dds",
                                     .water         = kHavenGlowSeaValues,
                                     .current       = 0.8f,
                                     .swell         = 0.45f,
                                     .wisps         = {{0.10f, 0.30f, 0.36f}, 0.18f},
                                     .light         = {0.15f, 0.90f, 0.85f},
                                     .light_opacity = 0.50f,
                                     .vent_light    = {0.10f, 0.70f, 0.75f},
                                     .vent_puffs    = {{0.10f, 0.28f, 0.34f}, 0.10f},
                                     .vent_sparks   = {{0.75f, 1.0f, 0.85f}, {0.20f, 0.60f, 1.0f}},
                                     .fireflies     = true};
// The water sank in stages. Each has left a dark line around the bed, which so shows the old coast, and the bed is
// darker the deeper it was. The first is the level of the sea.
constexpr HavenSeaStep kHavenSeabedSteps[] = {{-8.0f, 1.0f},   {-13.0f, 0.70f}, {-16.0f, 0.95f}, {-25.0f, 0.72f},
                                              {-28.0f, 0.92f}, {-41.0f, 0.74f}, {-44.0f, 0.88f}, {-66.0f, 0.80f}};
// Dry and still, with a little dust over it.
constexpr HavenSeaLook kHavenSeabed{.texture       = "seabed.dds",
                                    .water         = kHavenSeabedValues,
                                    .current       = 0.0f,
                                    .swell         = 0.0f,
                                    .steps         = kHavenSeabedSteps,
                                    .crash         = "crash.dds",
                                    .wisps         = {{0.66f, 0.45f, 0.29f}, 0.10f},
                                    .light_opacity = 0.0f};

struct HavenLook {
  std::span<const HavenThemeMaterial> materials;
  HavenCover                          cover;
  std::string_view                    cover_name; // for the log
  std::string_view                    flakes;
  std::span<const HavenFlakeLayer>    layers;
  std::string_view                    storm;
  float                               storm_speed; // units per second
  const HavenSeaLook*                 sea = nullptr;
  // How strongly everything mirrors the sky, whose light turns black ground grey.
  float reflections = 1.0f;
  // The storm is sheets of cloud that slide over each other, rather than swarms of flakes: see kHavenStormSheets.
  bool sheets = false;
};
constexpr HavenLook kHavenWinter{kHavenWinterMaterials, HavenCover::kSnow, "snow", "snowfall.dds",
                                 kHavenSnowflakes,      "snowstorm.dds",   750.0f};
// Lightning alone: nothing falls, and no storm drives through the haze.
constexpr HavenLook kHavenBorg{
    kHavenBorgMaterials, HavenCover::kPlating, "plating", {}, {}, {}, 0.0f, &kHavenDepths, 0.3f};
// Its fireflies are sprites, so nothing else drifts in front of the camera or through the mist.
constexpr HavenLook kHavenBioluminescent{
    kHavenBioluminescentMaterials, HavenCover::kMoss, "moss", {}, {}, {}, 0.0f, &kHavenGlowSea, 0.2f};
// Nothing falls in front of the camera: single grains would look like snow.
constexpr HavenLook kHavenDesert{
    kHavenDesertMaterials, HavenCover::kSand, "sand", {}, {}, "sandstorm.dds", 0.0f, &kHavenSeabed, 0.5f, true};

// Nothing for the game's own look.
const HavenLook* HavenLookFor(HavenStyle style)
{
  switch (style) {
    case HavenStyle::kWinter:
      return &kHavenWinter;
    case HavenStyle::kBorg:
      return &kHavenBorg;
    case HavenStyle::kBioluminescent:
      return &kHavenBioluminescent;
    case HavenStyle::kDesert:
      return &kHavenDesert;
    case HavenStyle::kDefault:
      break;
  }
  return nullptr;
}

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
  HavenMotion                  motion     = HavenMotion::kNone;
  bool                         glow_added = false; // it had none
};

// The top of something that erupts, such as a machine, and how far its foot reaches.
struct HavenVent {
  unity::Vector3 at{};
  float          size = 0.0f;
};

// What the game thread and the painting threads share.
struct HavenPainting {
  // Where the game may keep its bundles; fixed before the threads start.
  std::vector<std::filesystem::path> caches;
  // Also fixed.
  HavenCover       cover = HavenCover::kSnow;
  std::string_view cover_name;

  std::mutex              mutex;
  std::condition_variable changed;
  // From here on guarded by the mutex.
  bool                                   stop    = false;
  bool                                   scan    = true; // a thread must look for bundles
  bool                                   scanned = false;
  std::set<std::string>                  names; // what can be painted
  std::deque<std::string>                wanted;
  std::map<std::string, HavenThemeImage> done;
  std::shared_ptr<const HavenPainter>    painter;
  std::set<std::string>                  claimed; // painted or being painted
  std::set<std::string>                  failed;
  int                                    busy = 0; // threads that are searching or painting

  // Nothing asked for is still to come.
  bool Settled() const
  { return scanned && !scan && busy == 0 && wanted.empty() && done.empty(); }
};

struct HavenTheme {
  const HavenLook* look = nullptr; // nothing while the game's own look is selected
  // The theme's cover, such as snow, painted on the game's textures, by their names. An empty handle is still being
  // painted.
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
  // Those that are in the scene now.
  std::vector<HavenVent> vents;
  // Whether some of the growth on the locked ground has a mesh of the theme's.
  bool growth = false;
  // The renderers of its effects that are turned off.
  std::vector<il2cpp::GcHandle> hidden;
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

std::span<const uint8_t> HavenFileBytes(std::string_view name)
{
  for (const auto files : {HavenWinterFiles(), HavenBorgFiles(), HavenBioluminescentFiles(), HavenDesertFiles()})
    if (const auto file = std::ranges::find(files, name, &HavenThemeFile::name); file != files.end())
      return file->bytes;
  return {};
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

// Null without a name.
unity::Texture2D* HavenTexture(std::string_view file)
{
  if (file.empty())
    return nullptr;
  return KeptHavenAsset<unity::Texture2D>(haven_theme.textures[file], [&]() -> unity::Texture2D* {
    const auto image = ReadHavenThemeImage(HavenFileBytes(file));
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
    auto model = ReadHavenThemeModel(HavenFileBytes(mesh.file));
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
  repaint.motion = theme.motion;
  if (theme.motion == HavenMotion::kGlow) {
    auto* glow         = il2cpp::NewString("_EMISSION");
    repaint.glow_added = first ? first->glow_added : !material->IsKeywordEnabled(glow);
    material->SetKeyword(glow, true);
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

// The game adds " (Instance)" to the name of a material it copies for one object, and " (Clearable Instanced)" for the
// growth on the locked ground.
std::string HavenMaterialName(unity::Material* material)
{
  auto name = AsciiStrToLower(material->Name());
  name.resize(std::min(name.size(), name.find(" (")));
  return name;
}

// --- Painted snow and ash ---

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
std::shared_ptr<const HavenPainter> FindHavenPainter(const std::vector<std::filesystem::path>& caches, HavenCover cover)
{
  for (const auto& place : caches)
    for (const auto& cache : FindHavenCaches(place))
      if (auto painter = std::make_shared<const HavenPainter>(cache, cover); !painter->Names().empty())
        return painter;
  return nullptr;
}

void SearchHavenBundles(HavenPainting& painting, std::unique_lock<std::mutex>& lock)
{
  std::shared_ptr<const HavenPainter> painter;
  std::vector<std::string>            names;
  lock.unlock();
  try {
    painter = FindHavenPainter(painting.caches, painting.cover);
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
    spdlog::warn("[HavenTheme] no {} on buildings and roads yet: the game's downloaded textures are not in {}",
                 painting.cover_name, places);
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
    spdlog::warn("[HavenTheme] no {} on {}: {}", painting.cover_name, name, error.what());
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
        HavenPainter::Warm(painting->cover);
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
  haven_theme.painting             = std::make_shared<HavenPainting>();
  haven_theme.painting->caches     = HavenCaches();
  haven_theme.painting->cover      = haven_theme.look->cover;
  haven_theme.painting->cover_name = haven_theme.look->cover_name;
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

// Whether the game's texture `name` can be painted, or may turn out to. Asks for it the first time.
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
  // Every building has a number. Other textures are simply not among those that get painted.
  constexpr std::string_view kBuilding = "texture_pb_";
  if (name.starts_with(kBuilding) && name.size() > kBuilding.size() && name[kBuilding.size()] >= '0'
      && name[kBuilding.size()] <= '9' && haven_theme.missed.insert(name).second)
    haven_theme.search = true;
  return false;
}

// Puts painted textures on a material. Whether it has some, or may get some once they are painted.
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

// The materials already seen, and whether each wears painted textures.
using HavenSeen = std::unordered_map<unity::Material*, bool>;

// Puts the theme on a material. The row of the theme whose meshes go with it, or nothing.
const HavenThemeMaterial* ApplyHavenThemeTo(unity::Material* material, HavenSeen& painted)
{
  const auto name  = HavenMaterialName(material);
  const auto theme = std::ranges::find(haven_theme.look->materials, name, &HavenThemeMaterial::name);
  const bool known = theme != haven_theme.look->materials.end();
  // Many objects share a material.
  const auto [seen, first] = painted.try_emplace(material, false);
  if (first && (!known || theme->unpainted))
    seen->second = PaintHavenMaterial(material);
  if (!known)
    return nullptr;
  if (first)
    RepaintHavenMaterial(material, name, *theme);
  if (seen->second)
    return nullptr;
  if (first)
    for (const auto& [property, file] : theme->textures)
      if (auto* replacement = HavenTexture(file))
        SwapHavenAsset(material, property, replacement);
  return &*theme;
}

// What a row of the theme has in place of one of the game's meshes, or null. The theme's own meshes have no name, so
// one that is already in place finds nothing here.
unity::Mesh* HavenMeshInPlaceOf(const HavenThemeMaterial& theme, unity::Mesh* mesh)
{
  if (theme.meshes.empty() || !unity::Alive(mesh))
    return nullptr;
  const auto found = std::ranges::find(theme.meshes, AsciiStrToLower(mesh->Name()), &HavenThemeMesh::mesh);
  return found == theme.meshes.end() ? nullptr : HavenMesh(*found);
}

void ApplyHavenThemeTo(unity::Renderer* renderer, HavenSeen& painted)
{
  for (auto* material : il2cpp::Items(renderer->sharedMaterials())) {
    const auto* theme = unity::Alive(material) ? ApplyHavenThemeTo(material, painted) : nullptr;
    if (!theme || theme->meshes.empty())
      continue;
    auto* object = renderer->gameObject();
    auto* filter = object ? object->GetComponent<unity::MeshFilter>() : nullptr;
    if (!filter)
      continue;
    if (auto* replacement = HavenMeshInPlaceOf(*theme, filter->sharedMesh()))
      SwapHavenAsset(filter, "", replacement);
    if (!theme->erupts || !renderer->enabled() || !object->activeInHierarchy())
      continue;
    const auto [center, extents] = renderer->bounds();
    haven_theme.vents.push_back({{center.x, center.y + 0.9f * extents.y, center.z}, std::max(extents.x, extents.z)});
  }
}

// The populator of the ground that is still locked, or null.
PlanetaryClearablePopulator* HavenGrowthPopulator()
{
  auto* manager   = PlanetaryStarbaseManager::Existing();
  auto* populator = unity::Alive(manager) ? manager->clearablePopulator() : nullptr;
  return unity::Alive(populator) ? populator : nullptr;
}

void SetHavenGrowthMesh(ClearableBatchBuilder* builder, unity::Mesh* mesh)
{
  if (builder->mesh() != mesh)
    builder->SetMesh(mesh);
  for (auto* batch : il2cpp::Items(builder->batches()))
    if (batch && batch->mesh() != mesh)
      batch->SetMesh(mesh);
}

// The purple haze above the flowers, which no theme has a use for.
void HideHavenGrowthEffects(PlanetaryClearablePopulator* populator)
{
  auto* effects = populator->vfxRenderer();
  auto* root    = effects ? effects->runtimeRoot() : nullptr;
  if (!unity::Alive(root))
    return;
  auto& hidden = haven_theme.hidden;
  // The game gives effects back for others to use.
  std::erase_if(hidden, [&](const il2cpp::GcHandle& handle) {
    auto* renderer = handle.Get<unity::Renderer>();
    if (!unity::Alive(renderer))
      return true;
    if (renderer->gameObject()->transform()->IsChildOf(root->transform()))
      return false;
    renderer->SetEnabled(true);
    return true;
  });
  const bool first = hidden.empty();
  for (auto* renderer : il2cpp::Items(root->GetComponentsInChildren<unity::Renderer>(true)))
    if (renderer && renderer->enabled()) {
      renderer->SetEnabled(false);
      if (std::ranges::none_of(hidden, [&](const il2cpp::GcHandle& handle) { return handle.Get() == renderer; }))
        hidden.push_back(il2cpp::GcHandle::Weak(renderer));
    }
  if (first && !hidden.empty())
    spdlog::info("[HavenTheme] hid {} effects of the growth on the locked ground", hidden.size());
}

// The sand around buildings and growth, which the game also draws without objects.
void ApplyHavenThemeToDirt(HavenSeen& painted)
{
  auto* buildings = BuildingDirtRenderer::Instance();
  auto* populator = HavenGrowthPopulator();
  auto* growth    = populator ? populator->dirtRenderer() : nullptr;
  for (auto* material :
       {unity::Alive(buildings) ? buildings->dirtMaterial() : nullptr, growth ? growth->dirtMaterial() : nullptr})
    if (unity::Alive(material))
      ApplyHavenThemeTo(material, painted);
}

// The trees and flowers behind the fog. The game draws them without objects, so no renderer leads to them.
void ApplyHavenThemeToGrowth(HavenSeen& painted)
{
  auto* populator = HavenGrowthPopulator();
  if (!populator)
    return;
  HideHavenGrowthEffects(populator);

  auto* drawn  = populator->renderer();
  auto* growth = drawn ? drawn->builders() : nullptr;
  if (!growth)
    return;
  for (const auto& [mesh, builder] : growth->All()) {
    auto*       material = builder->material();
    const auto* theme    = unity::Alive(material) ? ApplyHavenThemeTo(material, painted) : nullptr;
    // The theme's meshes have only one part.
    auto* replacement = theme && builder->subMeshIndex() == 0 ? HavenMeshInPlaceOf(*theme, mesh) : nullptr;
    if (!replacement)
      continue;
    SetHavenGrowthMesh(builder, replacement);
    if (!std::exchange(haven_theme.growth, true))
      spdlog::info("[HavenTheme] replaced the growth on the locked ground");
  }
}

void ClearHavenGrowth()
{
  for (const auto& handle : haven_theme.hidden)
    if (auto* renderer = handle.Get<unity::Renderer>(); unity::Alive(renderer))
      renderer->SetEnabled(true);
  auto* populator = haven_theme.growth ? HavenGrowthPopulator() : nullptr;
  auto* drawn     = populator ? populator->renderer() : nullptr;
  auto* growth    = drawn ? drawn->builders() : nullptr;
  if (!growth)
    return;
  for (const auto& [mesh, builder] : growth->All())
    SetHavenGrowthMesh(builder, mesh);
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
  haven_theme.vents.clear();
  HavenSeen painted;
  for (auto* renderer : il2cpp::Items(root->GetComponentsInChildren<unity::Renderer>(true)))
    if (renderer)
      ApplyHavenThemeTo(renderer, painted);
  if (auto* fog = HavenFogRenderer())
    ApplyHavenThemeTo(fog, painted);
  ApplyHavenThemeToGrowth(painted);
  ApplyHavenThemeToDirt(painted);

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

// --- Weather ---

// Calm flakes fall in front of the camera. The storm drives over the ground, drawn with a copy of the fog's material so
// that it shows only where the fog does.

// A layer repeats after a little more than a screen, so that flakes leave the picture before they jump back.
constexpr float kHavenFlakeRepeat = 1.2f;
// The storm repeats across the ground in tiles this wide.
constexpr float kHavenStormTile  = 3000.0f;
constexpr int   kHavenStormTiles = 5;

// Sheets of cloud over the ground, from low to high. Each repeats its texture in tiles of its own size, and drives
// along at its own speed and a little off the storm's heading, so that the clouds they make together never look the
// same twice.
struct HavenStormSheet {
  float height, tile, speed, turn; // units, units, units per second, and radians
};
// The fog reaches this far from the origin.
constexpr float      kHavenSheetReach = 9000.0f;
constexpr std::array kHavenStormSheets{HavenStormSheet{70.0f, 3400.0f, 70.0f, 0.0f},
                                       HavenStormSheet{210.0f, 2500.0f, 120.0f, 0.35f},
                                       HavenStormSheet{380.0f, 4300.0f, 190.0f, -0.30f}};

// An arc of plasma with its glow on the ground. It strikes at a pace of its own, each time at another of its places.
struct HavenBolt {
  il2cpp::GcHandle              transform, material;
  std::array<unity::Vector3, 7> places{};
  float                         pause = 0.0f; // seconds from one strike to the next
  float                         start = 0.0f; // in strikes
};
constexpr int kHavenFogBolts = 12;

// The camera's directions in the world. `away` is forward, level with the ground. The Haven's camera never turns.
struct HavenView {
  unity::Vector3 right, up, forward, away;
};

// Sparks, small puffs, and wisps and lights over the sea, all in one mesh that changes with every
// frame.
constexpr int kHavenVentPuffs = 3, kHavenVentSparks = 7, kHavenVentSprites = 1 + kHavenVentPuffs + kHavenVentSparks;
// Swarms of fireflies. Most keep to the ground that is cleared last, where the mist is.
constexpr int kHavenSwarms = 44, kHavenOuterSwarms = 32, kHavenSwarmFlies = 10;
// Over the sea, some at every few places. At each plant, two, and one that floats up.
constexpr int kHavenSeaFlies = 3, kHavenSeaFlyPlaces = 5;
struct HavenSprites {
  il2cpp::GcHandle filter, mesh, vertices, colors;
  size_t           vents = 0; // it has room for
};

// Where the sea lights up and something rises from it: places by x and z, off the shore. The sea is the same in every
// Haven.
constexpr std::array<std::array<float, 2>, 70> kHavenSeaSpots{{
    {-4425.0f, -3775.0f}, {4325.0f, 2925.0f},   {4325.0f, 675.0f},   {4025.0f, 3825.0f},   {2125.0f, 4625.0f},
    {4125.0f, 2475.0f},   {4525.0f, 5125.0f},   {2825.0f, 5425.0f},  {5075.0f, 3675.0f},   {-2825.0f, 4275.0f},
    {5375.0f, 2875.0f},   {2975.0f, 4375.0f},   {4175.0f, 174.0f},   {3875.0f, 4825.0f},   {5375.0f, 4275.0f},
    {4525.0f, 4225.0f},   {5025.0f, 5225.0f},   {4825.0f, 2275.0f},  {-4325.0f, 3125.0f},  {5475.0f, 5275.0f},
    {-5225.0f, -4275.0f}, {-3125.0f, 4625.0f},  {2875.0f, 4825.0f},  {-4725.0f, 2925.0f},  {4625.0f, 1125.0f},
    {3375.0f, 4575.0f},   {4575.0f, 1925.0f},   {825.0f, 4325.0f},   {3975.0f, 5325.0f},   {-5425.0f, -4725.0f},
    {5025.0f, 5675.0f},   {-4375.0f, -4575.0f}, {3375.0f, 4125.0f},  {-3925.0f, -4175.0f}, {4725.0f, 3425.0f},
    {5675.0f, 3525.0f},   {2125.0f, 4175.0f},   {5075.0f, 1825.0f},  {475.0f, 4075.0f},    {3225.0f, 5625.0f},
    {4275.0f, 1475.0f},   {4025.0f, 4275.0f},   {3525.0f, 5125.0f},  {1575.0f, 4375.0f},   {5675.0f, 4775.0f},
    {3725.0f, 5675.0f},   {5275.0f, 2425.0f},   {-3425.0f, 4225.0f}, {-4275.0f, 2625.0f},  {4875.0f, 3025.0f},
    {2425.0f, 5125.0f},   {4075.0f, 1075.0f},   {4775.0f, 1525.0f},  {5125.0f, 4675.0f},   {4675.0f, 4725.0f},
    {-4725.0f, -4075.0f}, {4375.0f, 5575.0f},   {2575.0f, 4525.0f},  {-4875.0f, -4525.0f}, {4075.0f, 1875.0f},
    {4275.0f, 3375.0f},   {-4125.0f, 3675.0f},  {4775.0f, 725.0f},   {5225.0f, 3275.0f},   {5675.0f, 3975.0f},
    {4975.0f, 4125.0f},   {1175.0f, 4575.0f},   {4475.0f, 3775.0f},  {5625.0f, 5675.0f},   {-5425.0f, -3875.0f},
}};
constexpr float                                kHavenSeaLevel = -8.0f;

// Each place also lights up now and then, and may throw sparks, or has fireflies over it.
constexpr int kHavenSpotDrops = 9, kHavenSpotSprites = 2 + kHavenSpotDrops;

// The surface of the sea, moved by a flow map: every point of a grid pulls the texture along with the current there.
// That would tear the texture apart in time, so two layers of it take turns. Each starts afresh while only the other
// shows.
struct HavenSeaPoint {
  unity::Vector2 at, flow; // in widths of the texture; the flow is for one turn
  float          turn;     // how far ahead of others it is, in turns
};
struct HavenSea {
  il2cpp::GcHandle           mesh, uv, colors;
  std::vector<HavenSeaPoint> points; // each has a corner in the lower layer, and then all have one in the upper
};
constexpr float kHavenSeaTile = 3000.0f, kHavenSeaTurn = 15.0f; // seconds

struct HavenWeather {
  il2cpp::GcHandle                                      camera;
  std::array<il2cpp::GcHandle, kHavenSnowflakes.size()> layers;
  il2cpp::GcHandle                                      storm;
  il2cpp::GcHandle                                      storm_material;
  unity::Vector3                                        storm_heading{};
  il2cpp::GcHandle                                      sheets_mesh, sheets_uv;
  unity::Vector3                                        wind{}; // sideways, for the wisps
  std::vector<HavenBolt>                                bolts;
  bool                                                  fog_bolts = false; // created
  HavenView                                             view{};
  HavenSprites                                          sprites;
  HavenSea                                              sea;
  std::optional<float>                                  reflections; // the game's own, while the theme has its own
  // Everything created for the weather. Unity does not free meshes and materials with the objects that use them.
  std::vector<il2cpp::GcHandle> created;
  float                         time = 0.0f;
};
// Leaked for the same reason as the theme.
HavenWeather& haven_weather = *new HavenWeather;

unity::Vector3 HavenAdd(unity::Vector3 a, unity::Vector3 b)
{ return {a.x + b.x, a.y + b.y, a.z + b.z}; }

unity::Vector3 HavenUnit(unity::Vector3 v)
{ return v * (1.0f / std::max(std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z), 1e-6f)); }

unity::Vector3 HavenCross(unity::Vector3 a, unity::Vector3 b)
{ return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

HavenView HavenViewOf(unity::Transform* camera)
{
  const auto origin  = camera->TransformPoint({}) * -1.0f;
  const auto axis    = [&](unity::Vector3 local) { return HavenUnit(HavenAdd(camera->TransformPoint(local), origin)); };
  const auto forward = axis({0.0f, 0.0f, 1.0f});
  return {axis({1.0f, 0.0f, 0.0f}), axis({0.0f, 1.0f, 0.0f}), forward, HavenUnit({forward.x, 0.0f, forward.z})};
}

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

template <typename T> T* KeepHavenWeather(T* object)
{
  if (object)
    haven_weather.created.push_back(il2cpp::GcHandle::Strong(object));
  return object;
}

unity::Transform* CreateHavenWeatherObject(std::string_view name, const HavenThemeModel& model,
                                           unity::Material* material)
{
  auto* object   = KeepHavenWeather(unity::GameObject::Create(name));
  auto* mesh     = KeepHavenWeather(CreateHavenMesh(model));
  auto* filter   = object ? object->AddComponent<unity::MeshFilter>() : nullptr;
  auto* renderer = object ? object->AddComponent<unity::MeshRenderer>() : nullptr;
  if (!mesh || !filter || !renderer)
    return nullptr;
  filter->SetSharedMesh(mesh);
  renderer->SetSharedMaterial(material);
  return object->transform();
}

// Lets the sea's own surface show through the game's water, or gives the water the colour of that sea.
void ShowHavenSea(bool show)
{
  for (const auto& repaint : haven_theme.repaints)
    if (auto* material = repaint.material.Get<unity::Material>(); repaint.name == kHavenWater && unity::Alive(material))
      for (const auto& value :
           !show ? haven_theme.look->sea->water.first(2) : std::span<const HavenThemeValue>(kHavenClearWater))
        SetHavenValue(material, value);
}

// Hides the game's fog while sheets of cloud are in its place, or gives it the theme's colour.
void ShowHavenFog(bool show)
{
  for (const auto& repaint : haven_theme.repaints)
    if (auto* material = repaint.material.Get<unity::Material>(); repaint.name == kHavenFog && unity::Alive(material))
      SetHavenValue(material, show ? kHavenDustValues[0] : kHavenNoFog);
}

void ClearHavenWeather()
{
  // The fog may stay in view for longer than the storm.
  if (haven_theme.look && haven_theme.look->sheets)
    ShowHavenFog(true);
  // The water may stay in view for longer than the sea.
  if (haven_theme.look && haven_theme.look->sea)
    ShowHavenSea(false);
  // Another scene may have brought its own by now.
  if (haven_weather.reflections && unity::RenderSettings::ReflectionIntensity() == haven_theme.look->reflections)
    unity::RenderSettings::SetReflectionIntensity(*haven_weather.reflections);
  for (const auto& object : haven_weather.created)
    unity::Destroy(object.Get());
  const auto time    = haven_weather.time;
  haven_weather      = {};
  haven_weather.time = time;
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

void CreateHavenFlakes(unity::Transform* camera, unity::Texture* flakes)
{
  auto* shader = unity::Shader::Find("Sprites/Default");
  if (!shader) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[HavenTheme] no flakes in front of the camera: the game has no Sprites/Default shader");
    return;
  }
  std::minstd_rand random(1);
  const auto pick   = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
  const auto layers = haven_theme.look->layers;
  for (size_t i = 0; i < layers.size(); ++i) {
    const auto&     layer = layers[i];
    HavenThemeModel model;
    for (int flake = 0; flake < layer.flakes; ++flake) {
      const float x = pick(-1.5f, 1.5f), y = pick(0.0f, kHavenFlakeRepeat);
      const float turn = pick(0.0f, 2.0f * std::numbers::pi_v<float>), half = 0.5f * layer.size * pick(0.75f, 1.25f);
      const unity::Vector3 along{-std::sin(turn) * half, std::cos(turn) * half, 0.0f};
      const unity::Vector3 across{std::cos(turn) * half, std::sin(turn) * half, 0.0f};
      const int            cell = std::uniform_int_distribution(0, 15)(random);
      for (const float repeat : {0.0f, kHavenFlakeRepeat})
        AddHavenFlake(model, {x, y + repeat, 0.0f}, along, across, cell, 4);
    }
    auto* material = KeepHavenWeather(il2cpp::New<unity::Material>(shader));
    if (!material)
      return;
    material->SetTexture(il2cpp::NewString("_MainTex"), flakes);
    material->SetVector(il2cpp::NewString("_Color"), {1.0f, 1.0f, 1.0f, layer.opacity});
    auto* transform = CreateHavenWeatherObject("HavenFlakes", model, material);
    if (!transform)
      return;
    transform->SetParent(camera, false);
    haven_weather.layers[i] = il2cpp::GcHandle::Strong(transform);
  }
}

// A material of the weather in the fog follows the fog's own: the game updates that one as ground is cleared.
void FollowHavenFog(unity::Material* material, unity::Material* fog, unity::Texture* texture, float opacity)
{
  material->CopyPropertiesFrom(fog);
  material->SetTexture(il2cpp::NewString("_MainTex"), texture);
  // The shader doubles this. The other value fades the picture only right at the ground.
  material->SetVector(il2cpp::NewString("_TintColor"), {0.5f, 0.5f, 0.5f, 0.5f * opacity});
  material->SetFloat(il2cpp::NewString("_InvFade"), 0.2f);
}

// The way a sheet drives, by its turn from the storm's heading.
unity::Vector3 HavenSheetHeading(const HavenStormSheet& sheet)
{
  const auto  heading = HavenUnit({haven_weather.storm_heading.x, 0.0f, haven_weather.storm_heading.z});
  const float c = std::cos(sheet.turn), s = std::sin(sheet.turn);
  return {c * heading.x - s * heading.z, 0.0f, s * heading.x + c * heading.z};
}

// The storm as sheets of cloud. They stay where they are, and only their texture moves: see MoveHavenSheets. All are in
// one mesh, which keeps them in order from low to high.
unity::Transform* CreateHavenStormSheets(unity::Material* material)
{
  HavenThemeModel model;
  for (const auto& sheet : kHavenStormSheets)
    AddHavenFlake(model, {0.0f, sheet.height, 0.0f}, {0.0f, 0.0f, kHavenSheetReach}, {kHavenSheetReach, 0.0f, 0.0f}, 0,
                  1);
  auto* transform = CreateHavenWeatherObject("HavenStorm", model, material);
  auto* filter    = transform ? transform->gameObject()->GetComponent<unity::MeshFilter>() : nullptr;
  auto* mesh      = filter ? filter->sharedMesh() : nullptr;
  if (!mesh)
    return nullptr;
  mesh->MarkDynamic();
  haven_weather.sheets_mesh = il2cpp::GcHandle::Strong(mesh);
  haven_weather.sheets_uv   = il2cpp::GcHandle::Strong(unity::Mesh::NewUv(model.positions.size()));
  return transform;
}

void CreateHavenStorm(unity::Transform* camera, unity::Material* fog, unity::Texture* flakes)
{
  // Down and to the left across the screen, level with the ground.
  const auto [right, up, forward, away] = HavenViewOf(camera);
  const auto heading                    = HavenUnit(HavenAdd(right * -1.0f, away * -0.55f));
  const auto side                       = HavenUnit(HavenCross(heading, forward));
  haven_weather.storm_heading           = heading;

  auto* material = KeepHavenWeather(il2cpp::New<unity::Material>(fog));
  if (!material)
    return;
  haven_weather.storm_material = il2cpp::GcHandle::Strong(material);
  FollowHavenFog(material, fog, flakes, 1.0f);
  if (haven_theme.look->sheets) {
    if (auto* transform = CreateHavenStormSheets(material))
      haven_weather.storm = il2cpp::GcHandle::Strong(transform);
    return;
  }

  std::minstd_rand random(2);
  const auto pick = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
  HavenThemeModel model;
  for (int flake = 0; flake < 500; ++flake) {
    const unity::Vector3 at{pick(0.0f, kHavenStormTile), pick(40.0f, 450.0f), pick(0.0f, kHavenStormTile)};
    // One in six is a long gust of powder, the last cell of the texture.
    const bool gust   = flake % 6 == 0;
    const auto size   = pick(0.7f, 1.3f);
    const auto along  = heading * (size * (gust ? 330.0f : 42.0f));
    const auto across = side * (size * (gust ? 75.0f : 17.0f));
    for (int x = 0; x < kHavenStormTiles; ++x)
      for (int z = 0; z < kHavenStormTiles; ++z)
        AddHavenFlake(model, HavenAdd(at, {x * kHavenStormTile, 0.0f, z * kHavenStormTile}), along, across,
                      gust ? 3 : flake % 3, 2);
  }
  if (auto* transform = CreateHavenWeatherObject("HavenStorm", model, material))
    haven_weather.storm = il2cpp::GcHandle::Strong(transform);
}

// The current of the sea at a place: whirls along a slow stream, in units for one turn of its layers.
unity::Vector2 HavenSeaFlow(float x, float z)
{
  // Whirls from the slopes of smooth hills, so that nothing piles up or drains away.
  struct Hill {
    float x, z, start, strength;
  };
  constexpr Hill kHills[] = {{0.0021f, 0.0009f, 0.4f, 190.0f},
                             {-0.0011f, 0.0024f, 2.1f, 170.0f},
                             {0.0034f, -0.0027f, 4.0f, 90.0f},
                             {0.0043f, 0.0038f, 1.3f, 60.0f}};
  unity::Vector2 flow{-150.0f, -110.0f};
  for (const auto& hill : kHills) {
    const float slope = hill.strength * std::cos(hill.x * x + hill.z * z + hill.start) / std::hypot(hill.x, hill.z);
    flow.x += slope * hill.z;
    flow.y -= slope * hill.x;
  }
  return flow;
}

// The craft that crashed on the dry bed. Its picture is drawn for this very place: see make_desert.py.
void CreateHavenCrash(unity::Shader* shader)
{
  constexpr unity::Vector3 kHavenCrash{4700.0f, kHavenSeaLevel, 2450.0f};
  constexpr float          kHavenCrashReach = 1000.0f;
  auto*                    texture          = HavenTexture(haven_theme.look->sea->crash);
  auto*                    material = texture ? KeepHavenWeather(il2cpp::New<unity::Material>(shader)) : nullptr;
  if (!material)
    return;
  material->SetTexture(il2cpp::NewString("_MainTex"), texture);
  // Right after the bed.
  material->SetRenderQueue(2991);
  HavenThemeModel model;
  AddHavenFlake(model, kHavenCrash, {0.0f, 0.0f, kHavenCrashReach}, {kHavenCrashReach, 0.0f, 0.0f}, 0, 1);
  CreateHavenWeatherObject("HavenCrash", model, material);
}

void CreateHavenSea()
{
  auto* texture = HavenTexture(haven_theme.look->sea->texture);
  auto* shader  = unity::Shader::Find("Sprites/Default");
  if (!texture || !shader) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::warn("[HavenTheme] the sea does not flow: its {} is missing", texture ? "shader" : "texture");
    return;
  }
  // The game's water is a square this far from the origin on each side. The island covers its middle.
  constexpr float kReach = 5839.0f, kIsland = 3500.0f;
  constexpr int   kCells = 48;
  const auto      place  = [](int step) { return kReach * (2.0f * static_cast<float>(step) / kCells - 1.0f); };

  auto&           sea = haven_weather.sea;
  HavenThemeModel model;
  sea.points.clear();
  // The sheets of a dry bed lie below each other, and each covers those before it wherever the ground is lower still.
  const auto steps  = haven_theme.look->sea->steps;
  const int  layers = steps.empty() ? 2 : static_cast<int>(steps.size());
  for (int layer = 0; layer < layers; ++layer) {
    const float level = steps.empty() ? kHavenSeaLevel : steps[layer].level;
    const auto  first = static_cast<int32_t>(model.positions.size());
    for (int row = 0; row <= kCells; ++row)
      for (int column = 0; column <= kCells; ++column) {
        const float x = place(column), z = place(row);
        model.positions.push_back({x, level, z});
        model.normals.push_back({0.0f, 1.0f, 0.0f});
        model.tangents.push_back({1.0f, 0.0f, 0.0f, -1.0f});
        model.uv.push_back({x / kHavenSeaTile, z / kHavenSeaTile});
        if (layer == 0) {
          const auto flow = HavenSeaFlow(x, z) * haven_theme.look->sea->current;
          sea.points.push_back({{x / kHavenSeaTile, z / kHavenSeaTile},
                                {flow.x / kHavenSeaTile, flow.y / kHavenSeaTile},
                                0.25f * std::sin(0.0011f * x + 1.0f) * std::sin(0.0013f * z)});
        }
        if (row == kCells || column == kCells)
          continue;
        const auto inside = [&](int step) {
          return std::max(std::abs(place(step)), std::abs(place(step + 1))) < kIsland;
        };
        if (inside(row) && inside(column))
          continue;
        const int32_t corner = first + row * (kCells + 1) + column;
        for (const int32_t next : {0, kCells + 1, kCells + 2, 0, kCells + 2, 1})
          model.triangles.push_back(corner + next);
      }
  }
  auto* material = KeepHavenWeather(il2cpp::New<unity::Material>(shader));
  if (!material)
    return;
  material->SetTexture(il2cpp::NewString("_MainTex"), texture);
  // Before the game's water, which draws the shore over it.
  material->SetRenderQueue(2990);
  auto* transform = CreateHavenWeatherObject("HavenSea", model, material);
  auto* filter    = transform ? transform->gameObject()->GetComponent<unity::MeshFilter>() : nullptr;
  auto* mesh      = filter ? filter->sharedMesh() : nullptr;
  if (!mesh)
    return;
  if (steps.empty())
    mesh->MarkDynamic();
  sea.mesh     = il2cpp::GcHandle::Strong(mesh);
  auto* colors = unity::Mesh::NewColors(model.positions.size());
  if (!steps.empty()) {
    // Nothing moves here, and without the arrays MoveHavenSea leaves it alone.
    const size_t corners = model.positions.size() / steps.size();
    for (size_t i = 0; colors && i < model.positions.size(); ++i) {
      const auto shade  = static_cast<uint8_t>(255.0f * steps[i / corners].shade);
      colors->data()[i] = {shade, shade, shade, 255};
    }
    if (colors)
      mesh->SetColors(colors);
    CreateHavenCrash(shader);
    return;
  }
  sea.uv     = il2cpp::GcHandle::Strong(unity::Mesh::NewUv(model.positions.size()));
  sea.colors = il2cpp::GcHandle::Strong(colors);
}

// The mesh for what rises from the growth and the sea, with room for as much as erupts now.
void UpdateHavenSprites(unity::Transform* camera)
{
  auto& sprites = haven_weather.sprites;
  // A mesh has room for 65535 corners, four for each sprite. What is beyond that stays without sprites.
  constexpr size_t kOthers = kHavenSeaSpots.size() * kHavenSpotSprites + kHavenSwarms * kHavenSwarmFlies;
  constexpr size_t kMost   = (65535 / 4 - kOthers) / kHavenVentSprites;
  const auto       vents   = std::min(haven_theme.vents.size(), kMost);
  if (unity::Alive(sprites.mesh.Get()) && sprites.vents == vents)
    return;
  auto* texture = HavenTexture("sprites.dds");
  auto* shader  = unity::Shader::Find("Sprites/Default");
  if (!texture || !shader)
    return;
  haven_weather.view = HavenViewOf(camera);

  // The texture's cells: a glowing speck, and two puffs. MoveHavenSprites goes through them in
  // the same order.
  HavenThemeModel model;
  const auto      add = [&](int cell) { AddHavenFlake(model, {}, {}, {}, cell, 2); };
  for (size_t spot = 0; spot < kHavenSeaSpots.size(); ++spot) {
    add(1 + static_cast<int>(spot % 2));
    for (int sprite = 1; sprite < kHavenSpotSprites; ++sprite)
      add(0);
  }
  for (size_t vent = 0; vent < vents; ++vent) {
    add(haven_theme.look->sea->electric ? 0 : 1); // the glow at the top
    for (int puff = 0; puff < kHavenVentPuffs; ++puff)
      add(1 + puff % 2);
    for (int one = 0; one < kHavenVentSparks; ++one)
      add(0);
  }
  if (haven_theme.look->sea->fireflies)
    for (int fly = 0; fly < kHavenSwarms * kHavenSwarmFlies; ++fly)
      add(0);

  auto* mesh     = KeepHavenWeather(CreateHavenMesh(model));
  auto* material = unity::Alive(sprites.mesh.Get()) ? nullptr : KeepHavenWeather(il2cpp::New<unity::Material>(shader));
  if (!mesh)
    return;
  mesh->MarkDynamic();
  mesh->SetBounds({{}, {9000.0f, 3000.0f, 9000.0f}});
  if (material) {
    material->SetTexture(il2cpp::NewString("_MainTex"), texture);
    // The sea is drawn among the transparent things, and these have to come after it.
    material->SetRenderQueue(3102);
    auto* object   = KeepHavenWeather(unity::GameObject::Create("HavenEruptions"));
    auto* filter   = object ? object->AddComponent<unity::MeshFilter>() : nullptr;
    auto* renderer = object ? object->AddComponent<unity::MeshRenderer>() : nullptr;
    if (!filter || !renderer)
      return;
    renderer->SetSharedMaterial(material);
    filter->SetSharedMesh(mesh);
    sprites.filter = il2cpp::GcHandle::Strong(filter);
  } else if (auto* filter = sprites.filter.Get<unity::MeshFilter>(); unity::Alive(filter)) {
    filter->SetSharedMesh(mesh);
    unity::Destroy(sprites.mesh.Get());
  }
  sprites.mesh     = il2cpp::GcHandle::Strong(mesh);
  sprites.vertices = il2cpp::GcHandle::Strong(unity::Mesh::NewVertices(model.positions.size()));
  sprites.colors   = il2cpp::GcHandle::Strong(unity::Mesh::NewColors(model.positions.size()));
  sprites.vents    = vents;
}

// The lightning over the ground that is still locked. `fog` is the fog's material, or null while there is none.
void UpdateHavenFogBolts(unity::Transform* camera, unity::Material* fog)
{
  auto* plasma = HavenTexture(haven_theme.look->sea->plasma);
  if (!plasma)
    return;
  if (fog && !std::exchange(haven_weather.fog_bolts, true)) {
    const auto       view = HavenViewOf(camera);
    std::minstd_rand random(4);
    const auto pick = [&](float low, float high) { return std::uniform_real_distribution<float>(low, high)(random); };
    for (int i = 0; i < kHavenFogBolts; ++i) {
      HavenThemeModel model;
      const float     height = pick(380.0f, 560.0f);
      AddHavenFlake(model, {0.0f, 20.0f, 0.0f}, {0.0f, 0.0f, 520.0f}, {520.0f, 0.0f, 0.0f}, 3, 2);
      AddHavenFlake(model, view.up * height, view.up * height, view.right * (0.6f * height), i % 3, 2);
      HavenBolt bolt{.pause = pick(3.0f, 6.0f), .start = pick(0.0f, 12.0f)};
      for (auto& place : bolt.places)
        place = {pick(-3300.0f, 3300.0f), 0.0f, pick(-3300.0f, 3300.0f)};
      auto* material = KeepHavenWeather(il2cpp::New<unity::Material>(fog));
      if (!material)
        return;
      bolt.material   = il2cpp::GcHandle::Strong(material);
      auto* transform = CreateHavenWeatherObject("HavenPlasma", model, material);
      if (!transform)
        return;
      bolt.transform = il2cpp::GcHandle::Strong(transform);
      haven_weather.bolts.push_back(std::move(bolt));
    }
  }
  for (const auto& bolt : haven_weather.bolts) {
    auto* transform = bolt.transform.Get<unity::Transform>();
    if (!unity::Alive(transform))
      continue;
    transform->gameObject()->SetActive(fog != nullptr);
    if (fog)
      FollowHavenFog(bolt.material.Get<unity::Material>(), fog, plasma, 0.0f);
  }
}

// Creates what is missing: the game destroys the weather with the camera or the scene. Runs with the theme's check.
void UpdateHavenWeather()
{
  auto* flakes        = HavenTexture(haven_theme.look->flakes);
  auto* storm_texture = HavenTexture(haven_theme.look->storm);
  auto* camera        = flakes || storm_texture || haven_theme.look->sea ? HavenCamera() : nullptr;
  auto* component     = camera ? camera->As<unity::Component>() : nullptr;
  auto* transform     = component ? component->transform() : nullptr;
  if (!transform)
    return;
  if (haven_weather.camera.Get() != camera) {
    ClearHavenWeather();
    haven_weather.camera = il2cpp::GcHandle::Strong(camera);
    if (flakes)
      CreateHavenFlakes(transform, flakes);
    if (haven_theme.look->sea) {
      CreateHavenSea();
      haven_weather.wind = HavenViewOf(transform).right;
    }
  }

  auto* fog       = storm_texture || haven_theme.look->sea ? HavenFogRenderer() : nullptr;
  auto* object    = fog && fog->enabled() ? fog->gameObject() : nullptr;
  auto* materials = object && object->activeInHierarchy() ? fog->sharedMaterials() : nullptr;
  auto* material  = materials && materials->size() ? (*materials)[0] : nullptr;
  auto* storm     = haven_weather.storm.Get<unity::Transform>();
  // Without its mask the storm would cover the whole base.
  const bool masked = unity::Alive(material) && unity::Alive(material->GetTexture(il2cpp::NewString("_ClearMask")));
  if (unity::Alive(storm)) {
    storm->gameObject()->SetActive(masked);
    if (masked)
      FollowHavenFog(haven_weather.storm_material.Get<unity::Material>(), material, storm_texture, 1.0f);
  } else if (masked && storm_texture) {
    CreateHavenStorm(transform, material, storm_texture);
  }
  // Each time, as for the water below.
  if (haven_theme.look->sheets)
    ShowHavenFog(!masked || !unity::Alive(haven_weather.storm.Get()));
  if (haven_theme.look->sea) {
    // Each time, as the game may have loaded another copy of the water since.
    ShowHavenSea(unity::Alive(haven_weather.sea.mesh.Get()));
    UpdateHavenFogBolts(transform, masked ? material : nullptr);
    UpdateHavenSprites(transform);
  }
  if (const float wanted = haven_theme.look->reflections; wanted < 1.0f) {
    // The game sets its own again with a new scene.
    if (const float current = unity::RenderSettings::ReflectionIntensity(); current != wanted) {
      haven_weather.reflections = current;
      unity::RenderSettings::SetReflectionIntensity(wanted);
    }
  }
}

float HavenFraction(float value)
{ return value - std::floor(value); }

float HavenRamp(float low, float high, float value)
{
  const float t = std::clamp((value - low) / (high - low), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}

// How bright the flash below sparks is so many seconds after it began. It strikes twice: more often would be hard on
// the eyes.
float HavenStrike(float since)
{
  const auto flash = [&](float at) {
    return HavenRamp(at, at + 0.05f, since) * (1.0f - HavenRamp(at + 0.10f, at + 0.38f, since));
  };
  return std::max(flash(0.0f), 0.7f * flash(0.42f));
}

void MoveHavenBolts(float time)
{
  auto* tint = il2cpp::NewString("_TintColor");
  for (const auto& bolt : haven_weather.bolts) {
    auto* transform = bolt.transform.Get<unity::Transform>();
    if (!unity::Alive(transform))
      continue;
    // It swells and fades rather than flickers, which would be hard on the eyes, and once lights up again.
    const float strikes = time / bolt.pause + bolt.start;
    const float since   = HavenFraction(strikes) * bolt.pause;
    const auto  flash   = [&](float at) {
      return HavenRamp(at, at + 0.12f, since) * (1.0f - HavenRamp(at + 0.15f, at + 0.75f, since));
    };
    const float light = std::max(flash(0.0f), 0.6f * flash(0.55f));
    transform->SetLocalPosition(bolt.places[static_cast<size_t>(strikes) % bolt.places.size()]);
    bolt.material.Get<unity::Material>()->SetVector(tint, {0.6f, 0.6f, 0.6f, 0.5f * light});
  }
}

// Something from 0 to 1 that looks random, and is always the same for `seed`.
float HavenChance(float seed)
{ return HavenFraction(std::sin(seed * 12.9898f + 4.1f) * 4375.85f); }

// Drives the clouds of the storm along.
void MoveHavenSheets(float time)
{
  auto* mesh = haven_weather.sheets_mesh.Get<unity::Mesh>();
  auto* uv   = haven_weather.sheets_uv.Get<il2cpp::Array<unity::Vector2>>();
  if (!unity::Alive(mesh) || !uv)
    return;
  size_t corner = 0;
  for (const auto& sheet : kHavenStormSheets) {
    const auto  heading = HavenSheetHeading(sheet);
    const float driven  = HavenFraction(sheet.speed * time / sheet.tile);
    // The corners of a flake, in order.
    for (const auto [x, z] : {std::pair{-kHavenSheetReach, -kHavenSheetReach},
                              {-kHavenSheetReach, kHavenSheetReach},
                              {kHavenSheetReach, kHavenSheetReach},
                              {kHavenSheetReach, -kHavenSheetReach}})
      uv->data()[corner++] = {(x * heading.z - z * heading.x) / sheet.tile,
                              (x * heading.x + z * heading.z) / sheet.tile - driven};
  }
  mesh->SetUv(uv);
}

// Carries the sea along with its currents.
void MoveHavenSea(float time)
{
  const auto& sea    = haven_weather.sea;
  auto*       mesh   = sea.mesh.Get<unity::Mesh>();
  auto*       uv     = sea.uv.Get<il2cpp::Array<unity::Vector2>>();
  auto*       colors = sea.colors.Get<il2cpp::Array<unity::Color32>>();
  if (!unity::Alive(mesh) || !uv || !colors)
    return;
  const size_t count = sea.points.size();
  const float  swell = haven_theme.look->sea->swell;
  const bool   still = haven_theme.look->sea->current == 0.0f;
  for (size_t i = 0; i < count; ++i) {
    const auto& [at, flow, ahead] = sea.points[i];
    // Slow swells of light pass through.
    const float bright =
        1.0f - 0.5f * swell + 0.5f * swell * std::sin(0.45f * time + 5.0f * at.x + 3.0f * std::sin(4.0f * at.y));
    const auto shade = static_cast<uint8_t>(255.0f * bright);
    for (size_t layer = 0; layer < 2; ++layer) {
      const float turns = time / kHavenSeaTurn + ahead + 0.5f * static_cast<float>(layer);
      // Another part of the texture each turn, or the same picture would keep coming back.
      const float turn = std::floor(turns), age = turns - turn, moved = age - 0.5f;
      const float skip              = still ? 0.0f : turn + 0.5f * static_cast<float>(layer);
      uv->data()[layer * count + i] = {at.x - flow.x * moved + HavenFraction(0.37f * skip),
                                       at.y - flow.y * moved + HavenFraction(0.23f * skip)};
      // The lower layer always covers all. The upper one is gone when either of them starts afresh.
      const float shown                 = HavenRamp(0.0f, 1.0f, 1.0f - std::abs(2.0f * age - 1.0f));
      colors->data()[layer * count + i] = {shade, shade, shade,
                                           layer == 0 ? uint8_t{255} : static_cast<uint8_t>(255.0f * shown)};
    }
  }
  mesh->SetUv(uv);
  mesh->SetColors(colors);
}

// Moves what rises from the growth and from the sea.
void MoveHavenSprites(float time)
{
  auto* mesh     = haven_weather.sprites.mesh.Get<unity::Mesh>();
  auto* vertices = haven_weather.sprites.vertices.Get<il2cpp::Array<unity::Vector3>>();
  auto* colors   = haven_weather.sprites.colors.Get<il2cpp::Array<unity::Color32>>();
  if (!unity::Alive(mesh) || !vertices || !colors)
    return;
  const auto& view   = haven_weather.view;
  size_t      corner = 0;
  // Fills in the next picture, in the order of AddHavenFlake's corners. One without opacity takes no room.
  const auto lay = [&](unity::Vector3 at, unity::Vector3 right, unity::Vector3 up, unity::Vector3 color,
                       float opacity) {
    const auto  byte  = [](float value) { return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f); };
    const auto  shade = unity::Color32{byte(color.x), byte(color.y), byte(color.z), byte(opacity)};
    const float size  = opacity > 0.0f ? 1.0f : 0.0f;
    for (const auto [x, y] : {std::pair{-1.0f, -1.0f}, {-1.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, -1.0f}}) {
      vertices->data()[corner] = HavenAdd(at, HavenAdd(right * (x * size), up * (y * size)));
      colors->data()[corner++] = shade;
    }
  };
  const auto put = [&](unity::Vector3 at, float half, unity::Vector3 color, float opacity) {
    lay(at, view.right * half, view.up * half, color, opacity);
  };
  const auto& look  = *haven_theme.look->sea;
  const auto  spark = [](const HavenSparkLook& of, float age) {
    return HavenAdd(of.young * (1.0f - age), of.old * age);
  };

  // Sparks that fly off `from`, fall and go out, so many seconds after the discharge began.
  const auto throw_sparks = [&](unity::Vector3 from, float reach, const HavenSparkLook& colors, int count, float seed,
                                float since) {
    for (int i = 0; i < count; ++i) {
      const float own  = seed + 1.9f * static_cast<float>(i);
      const float life = 0.5f + 0.6f * HavenChance(own), age = (since - 0.12f * HavenChance(own + 0.2f)) / life;
      if (age <= 0.0f || age >= 1.0f) {
        put({}, 0.0f, {}, 0.0f);
        continue;
      }
      const float turn = 2.0f * std::numbers::pi_v<float> * HavenChance(own + 0.4f);
      const float away = reach * (0.35f + 0.65f * HavenChance(own + 0.6f));
      const float high = reach * (1.2f + 1.8f * HavenChance(own + 0.8f));
      // Fast at first. Drawn out along its way.
      const float gone = 1.0f - (1.0f - age) * (1.0f - age);
      const auto  at   = HavenAdd(
          from, {std::cos(turn) * away * gone, high * (1.6f * age - 1.9f * age * age), std::sin(turn) * away * gone});
      const auto  way  = HavenUnit({std::cos(turn) * away * 2.0f * (1.0f - age), high * (1.6f - 3.8f * age),
                                    std::sin(turn) * away * 2.0f * (1.0f - age)});
      const float half = 0.045f * reach + 3.0f;
      lay(at, HavenUnit(HavenCross(way, view.forward)) * half, way * (half * (3.5f - 2.0f * age)), spark(colors, age),
          1.0f - HavenRamp(0.6f, 1.0f, age));
    }
  };

  // A firefly that wanders within `reach` of a place, and slowly lights up and goes out again, at a pace of its own.
  const auto fly = [&](unity::Vector3 middle, float reach, float high, float half, float seed, float kind) {
    const float turn = 2.0f * std::numbers::pi_v<float>, pace = 0.22f + 0.30f * HavenChance(seed);
    const float a = turn * HavenChance(seed + 0.2f), b = turn * HavenChance(seed + 0.4f);
    const auto  at =
        HavenAdd(middle, {reach * (0.7f * std::sin(pace * time + a) + 0.3f * std::sin(2.3f * pace * time + b)),
                          high * (0.5f + 0.5f * std::sin(0.8f * pace * time + a + b)),
                          reach * (0.7f * std::cos(1.2f * pace * time + b) + 0.3f * std::sin(1.9f * pace * time + a))});
    const float light = HavenRamp(-0.1f, 0.9f, std::sin((0.5f + 0.7f * HavenChance(seed + 0.6f)) * time + b));
    // Yellow-green, but for the odd swarm.
    const auto color = kind < 0.8f ? unity::Vector3{0.80f, 0.95f, 0.35f} : unity::Vector3{0.30f, 0.90f, 0.85f};
    put(at, half * (0.7f + 0.6f * HavenChance(seed + 0.1f)), color, 0.8f * light);
  };

  for (size_t i = 0; i < kHavenSeaSpots.size(); ++i) {
    const auto [x, z] = kHavenSeaSpots[i];
    const auto spot   = static_cast<float>(i);
    // Each time a little further on.
    const auto around = [&](float round) {
      const float seed = spot * 1.37f + round * 0.61f;
      return unity::Vector3{x + 120.0f * (HavenChance(seed) - 0.5f), kHavenSeaLevel,
                            z + 120.0f * (HavenChance(seed + 0.5f) - 0.5f)};
    };
    if (look.electric) {
      const float pause = 5.0f + 8.0f * HavenChance(spot + 0.7f), strikes = time / pause + HavenChance(spot + 0.1f);
      const float strike = std::floor(strikes), since = (strikes - strike) * pause;
      const auto  from = around(strike);
      put({}, 0.0f, {}, 0.0f);
      lay(from, {90.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 90.0f}, look.light, look.light_opacity * HavenStrike(since));
      throw_sparks(from, 80.0f, look.drops, kHavenSpotDrops, spot * 3.1f + strike * 0.77f, since);
      continue;
    }
    const float wisps = time / 10.0f + HavenChance(spot + 0.3f), wisp = HavenFraction(wisps);
    const auto  drift = HavenAdd(haven_weather.wind * (-160.0f * wisp * wisp), {0.0f, 40.0f + 430.0f * wisp, 0.0f});
    put(HavenAdd(around(std::floor(wisps)), drift), 45.0f + 150.0f * wisp, look.wisps.color,
        look.wisps.opacity * HavenRamp(0.0f, 0.15f, wisp) * (1.0f - HavenRamp(0.4f, 1.0f, wisp)));

    // The sea lights up, and settles.
    const float bursts = time / (9.0f + 9.0f * HavenChance(spot + 0.7f)) + HavenChance(spot + 0.1f);
    const float burst = std::floor(bursts), length = 9.0f + 9.0f * HavenChance(spot + 0.7f);
    const float since = (bursts - burst) * length; // seconds
    const auto  from  = around(burst + 0.5f);
    const float power = 0.6f + 0.6f * HavenChance(spot * 0.7f + burst * 0.31f);
    lay(from, {95.0f * power, 0.0f, 0.0f}, {0.0f, 0.0f, 95.0f * power}, look.light,
        look.light_opacity * HavenRamp(0.0f, 0.5f, since) * (1.0f - HavenRamp(1.2f, 3.2f, since)));
    for (int drop = 0; drop < kHavenSpotDrops; ++drop) {
      if (!look.fireflies || i % kHavenSeaFlyPlaces || drop >= kHavenSeaFlies) {
        put({}, 0.0f, {}, 0.0f);
        continue;
      }
      fly({x, 30.0f, z}, 260.0f, 130.0f, 30.0f, spot * 3.1f + 1.9f * static_cast<float>(drop),
          HavenChance(spot + 0.9f));
    }
  }

  // While a plant is added or gone, until the mesh has room for the right number again.
  const auto& vents = haven_theme.vents;
  for (size_t i = 0; i < haven_weather.sprites.vents; ++i) {
    if (i >= vents.size()) {
      for (int sprite = 0; sprite < kHavenVentSprites; ++sprite)
        put({}, 0.0f, {}, 0.0f);
      continue;
    }
    const auto& [at, size] = vents[i];
    // By its place, so that it goes on as before when others come and go.
    const float self = HavenChance(0.0137f * at.x + 0.0071f * at.z);
    if (look.electric) {
      const float pause = 3.5f + 4.0f * self, strikes = time / pause + 7.0f * self, strike = std::floor(strikes);
      const float since = (strikes - strike) * pause, light = HavenStrike(since), seed = strike * 0.73f + 9.0f * self;
      put(at, 0.60f * size, look.vent_light, 0.30f + 0.30f * light);
      for (int puff = 0; puff < kHavenVentPuffs; ++puff)
        put({}, 0.0f, {}, 0.0f);
      throw_sparks(at, 0.7f * size, look.vent_sparks, kHavenVentSparks, seed, since);
      continue;
    }
    const float cycle  = HavenFraction(time / (8.0f + 5.0f * self) + 7.0f * self);
    const float active = HavenRamp(0.0f, 0.08f, cycle) * (1.0f - HavenRamp(0.50f, 0.75f, cycle));
    put(at, 0.55f * size, look.vent_light, 0.25f + 0.30f * active);
    for (int puff = 0; puff < kHavenVentPuffs; ++puff) {
      const float age = HavenFraction(time / 5.0f + self + static_cast<float>(puff) / kHavenVentPuffs);
      const auto  drift =
          HavenAdd(haven_weather.wind * (-0.7f * size * age * age), {0.0f, size * (0.15f + 2.4f * age), 0.0f});
      put(HavenAdd(at, drift), size * (0.20f + 0.50f * age), look.vent_puffs.color,
          look.vent_puffs.opacity * (1.0f + active) * HavenRamp(0.0f, 0.1f, age) * (1.0f - HavenRamp(0.4f, 1.0f, age)));
    }
    for (int one = 0; one < kHavenVentSparks; ++one) {
      if (one > 2) {
        put({}, 0.0f, {}, 0.0f);
        continue;
      }
      if (one > 0) {
        fly(HavenAdd(at, {0.0f, -0.8f * size, 0.0f}), 1.5f * size, 1.8f * size, 0.13f * size, 19.0f * self + 1.9f * one,
            HavenChance(self + 0.5f));
        continue;
      }
      // Slowly up, winding, and gone.
      const float throws = time / 6.5f + self;
      const float age = HavenFraction(throws), seed = std::floor(throws) * 0.73f + 9.0f * self;
      const float wind = 2.0f * std::numbers::pi_v<float> * HavenChance(seed) + 2.5f * age;
      const float away = size * age * (0.25f + 0.65f * HavenChance(seed + 0.4f));
      const float high = 3.0f + 1.4f * HavenChance(seed + 0.8f);
      put(HavenAdd(at, {std::cos(wind) * away, 0.7f * size * age * high, std::sin(wind) * away}), 0.10f * size,
          spark(look.vent_sparks, age), HavenRamp(0.0f, 0.2f, age) * (1.0f - HavenRamp(0.6f, 1.0f, age)));
    }
  }
  for (int swarm = 0; look.fireflies && swarm < kHavenSwarms; ++swarm) {
    const auto  own  = static_cast<float>(swarm);
    const float side = 2.0f * HavenChance(1.31f * own + 0.3f) - 1.0f;
    // The ground is a square that reaches 3600 units from the origin, and is cleared from the middle.
    unity::Vector3 middle{2300.0f * side, 60.0f, 2300.0f * (2.0f * HavenChance(1.31f * own + 0.7f) - 1.0f)};
    if (swarm < kHavenOuterSwarms) {
      const float away = (swarm % 2 ? 1.0f : -1.0f) * (2300.0f + 2000.0f * HavenChance(1.31f * own + 0.7f));
      middle =
          swarm % 4 < 2 ? unity::Vector3{away, 90.0f, 4000.0f * side} : unity::Vector3{4000.0f * side, 90.0f, away};
    }
    // The whole swarm moves about, too.
    middle = HavenAdd(
        middle, {260.0f * std::sin(0.07f * time + 2.4f * own), 0.0f, 260.0f * std::cos(0.05f * time + 1.7f * own)});
    const float reach = 150.0f + 190.0f * HavenChance(own + 0.45f);
    for (int one = 0; one < kHavenSwarmFlies; ++one)
      fly(middle, reach, 260.0f, 36.0f, 7.7f * own + 1.9f * static_cast<float>(one), HavenChance(own + 0.15f));
  }
  mesh->SetVertices(vertices);
  mesh->SetColors(colors);
}

void MoveHavenMaterials(float time)
{
  auto* strength = il2cpp::NewString("_EmissionStrength");
  for (const auto& repaint : haven_theme.repaints) {
    auto* material = repaint.motion == HavenMotion::kNone ? nullptr : repaint.material.Get<unity::Material>();
    if (!unity::Alive(material))
      continue;
    // Kinds of growth move apart from each other.
    const float phase = 0.37f * static_cast<float>(repaint.name.size());
    material->SetFloat(strength, 1.7f + 0.5f * std::sin(1.3f * time + 5.0f * phase));
  }
}

void MoveHavenWeather()
{
  auto* camera = haven_weather.camera.Get<unity::Camera>();
  if (!unity::Alive(camera))
    return;
  // Starts over once an hour, with a small jump: the movement gets coarser as the number grows.
  haven_weather.time = std::fmod(haven_weather.time + std::min(unity::Time::deltaTime(), 0.1f), 3600.0f);
  const float time   = haven_weather.time;

  // Right behind the near plane, where nothing in the Haven can come between.
  const float distance = std::max(camera->nearClipPlane() * 1.5f, 0.5f);
  const float height   = 2.0f * distance * std::tan(camera->fieldOfView() * std::numbers::pi_v<float> / 360.0f);
  for (size_t i = 0; i < haven_theme.look->layers.size(); ++i) {
    auto* transform = haven_weather.layers[i].Get<unity::Transform>();
    if (!unity::Alive(transform))
      continue;
    const auto& layer = haven_theme.look->layers[i];
    const float fall  = kHavenFlakeRepeat * HavenFraction(time * layer.speed / kHavenFlakeRepeat);
    const float sway  = layer.sway * std::sin(time * (0.35f + 0.07f * i) + 1.7f * i);
    transform->SetLocalScale({height, height, height});
    transform->SetLocalPosition(
        {sway * height, (-0.5f * kHavenFlakeRepeat - fall) * height, distance * (1.0f + 0.02f * i)});
  }
  if (auto* storm = haven_weather.storm.Get<unity::Transform>(); unity::Alive(storm) && !haven_theme.look->sheets) {
    // The tiles stay centred on the base's middle, which is the origin, to within half a tile.
    const auto at = [&](float heading) {
      const float tiles = heading * haven_theme.look->storm_speed * time / kHavenStormTile;
      return kHavenStormTile * (tiles - std::floor(tiles) - 0.5f - 0.5f * kHavenStormTiles);
    };
    storm->SetLocalPosition({at(haven_weather.storm_heading.x), 0.0f, at(haven_weather.storm_heading.z)});
  }
  MoveHavenSheets(time);
  MoveHavenBolts(time);
  if (haven_theme.look->sea) {
    MoveHavenSea(time);
    MoveHavenSprites(time);
  }
  MoveHavenMaterials(time);
}

// --- Theme ---

// Puts the game's look back and frees what the theme created.
void ClearHavenTheme()
{
  StopHavenPainting();
  ClearHavenWeather();
  ClearHavenGrowth();
  PruneHavenTheme();
  for (const auto& repaint : haven_theme.repaints) {
    auto* material = repaint.material.Get<unity::Material>();
    for (const auto& value : repaint.originals)
      SetHavenValue(material, value);
    if (repaint.glow_added)
      material->SetKeyword(il2cpp::NewString("_EMISSION"), false);
  }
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

// Follows the setting. Whether a theme is on.
bool FollowHavenThemeSetting()
{
  const auto* look = HavenLookFor(Config::Get().graphics.haven_theme);
  if (look != haven_theme.look) {
    ClearHavenTheme();
    haven_theme.look = look;
    if (look)
      StartHavenPainting();
  }
  return haven_theme.look;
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
  if (!FollowHavenThemeSetting())
    return;
  static bool inside = false;
  if (Hub::CurrentSection() != SectionID::Starbase_Planetary) {
    inside = false;
    if (haven_weather.camera.Get())
      ClearHavenWeather();
    return;
  }
  // Buildings stream in one by one, and a move or an upgrade loads new ones.
  static Throttle throttle(std::chrono::milliseconds(500));
  if (throttle.Due() || !inside) {
    if (auto* root = PlanetaryStarbaseManager::Visuals())
      ApplyHavenTheme(root, false);
    UpdateHavenWeather();
  }
  inside = true;
  MoveHavenWeather();
}
} // namespace

const Feature kHavenTheme{"HavenTheme", nullptr, nullptr, HavenThemeFrame};
const Feature kHavenThemeLoading{"HavenThemeLoading", &Config::Patches::haventhemeloadinghooks,
                                 InstallHavenThemeLoading};
