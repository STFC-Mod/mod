#include "haven/bioluminescent_files.h"

// #embed is C23. Clang, the project's only compiler, takes it in C++ as an extension.
#pragma clang diagnostic ignored "-Wc23-extensions"

namespace
{
// clang-format off
constexpr uint8_t kFern1Mesh[] = {
#embed "../../../assets/haven_bioluminescent/fern_1.mesh"
};
constexpr uint8_t kFern2Mesh[] = {
#embed "../../../assets/haven_bioluminescent/fern_2.mesh"
};
constexpr uint8_t kFern3Mesh[] = {
#embed "../../../assets/haven_bioluminescent/fern_3.mesh"
};
constexpr uint8_t kGlowPlantsDds[] = {
#embed "../../../assets/haven_bioluminescent/glow_plants.dds"
};
constexpr uint8_t kGlowPlantsMsaeDds[] = {
#embed "../../../assets/haven_bioluminescent/glow_plants_msae.dds"
};
constexpr uint8_t kGlowSeaDds[] = {
#embed "../../../assets/haven_bioluminescent/glow_sea.dds"
};
constexpr uint8_t kMistDds[] = {
#embed "../../../assets/haven_bioluminescent/mist.dds"
};
constexpr uint8_t kMossGroundDds[] = {
#embed "../../../assets/haven_bioluminescent/moss_ground.dds"
};
constexpr uint8_t kMushrooms1Mesh[] = {
#embed "../../../assets/haven_bioluminescent/mushrooms_1.mesh"
};
constexpr uint8_t kMushrooms2Mesh[] = {
#embed "../../../assets/haven_bioluminescent/mushrooms_2.mesh"
};
constexpr uint8_t kMushrooms3Mesh[] = {
#embed "../../../assets/haven_bioluminescent/mushrooms_3.mesh"
};
// clang-format on

constexpr HavenThemeFile kHavenBioluminescentFiles[] = {
    {"fern_1.mesh", kFern1Mesh},
    {"fern_2.mesh", kFern2Mesh},
    {"fern_3.mesh", kFern3Mesh},
    {"glow_plants.dds", kGlowPlantsDds},
    {"glow_plants_msae.dds", kGlowPlantsMsaeDds},
    {"glow_sea.dds", kGlowSeaDds},
    {"mist.dds", kMistDds},
    {"moss_ground.dds", kMossGroundDds},
    {"mushrooms_1.mesh", kMushrooms1Mesh},
    {"mushrooms_2.mesh", kMushrooms2Mesh},
    {"mushrooms_3.mesh", kMushrooms3Mesh},
};
} // namespace

std::span<const HavenThemeFile> HavenBioluminescentFiles()
{ return kHavenBioluminescentFiles; }
