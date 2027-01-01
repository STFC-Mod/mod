#include "haven/borg_files.h"

// #embed is C23. Clang, the project's only compiler, takes it in C++ as an extension.
#pragma clang diagnostic ignored "-Wc23-extensions"

namespace
{
// clang-format off
constexpr uint8_t kBorgDds[] = {
#embed "../../../assets/haven_borg/borg.dds"
};
constexpr uint8_t kBorgDepthsDds[] = {
#embed "../../../assets/haven_borg/borg_depths.dds"
};
constexpr uint8_t kBorgGroundDds[] = {
#embed "../../../assets/haven_borg/borg_ground.dds"
};
constexpr uint8_t kBorgHazeDds[] = {
#embed "../../../assets/haven_borg/borg_haze.dds"
};
constexpr uint8_t kBorgMsaeDds[] = {
#embed "../../../assets/haven_borg/borg_msae.dds"
};
constexpr uint8_t kBorgNode1Mesh[] = {
#embed "../../../assets/haven_borg/borg_node_1.mesh"
};
constexpr uint8_t kBorgNode2Mesh[] = {
#embed "../../../assets/haven_borg/borg_node_2.mesh"
};
constexpr uint8_t kBorgNode3Mesh[] = {
#embed "../../../assets/haven_borg/borg_node_3.mesh"
};
constexpr uint8_t kBorgPlasmaDds[] = {
#embed "../../../assets/haven_borg/borg_plasma.dds"
};
constexpr uint8_t kBorgPylon1Mesh[] = {
#embed "../../../assets/haven_borg/borg_pylon_1.mesh"
};
constexpr uint8_t kBorgPylon2Mesh[] = {
#embed "../../../assets/haven_borg/borg_pylon_2.mesh"
};
constexpr uint8_t kBorgPylon3Mesh[] = {
#embed "../../../assets/haven_borg/borg_pylon_3.mesh"
};
constexpr uint8_t kSpritesDds[] = {
#embed "../../../assets/haven_borg/sprites.dds"
};
// clang-format on

constexpr HavenThemeFile kHavenBorgFiles[] = {
    {"borg.dds", kBorgDds},
    {"borg_depths.dds", kBorgDepthsDds},
    {"borg_ground.dds", kBorgGroundDds},
    {"borg_haze.dds", kBorgHazeDds},
    {"borg_msae.dds", kBorgMsaeDds},
    {"borg_node_1.mesh", kBorgNode1Mesh},
    {"borg_node_2.mesh", kBorgNode2Mesh},
    {"borg_node_3.mesh", kBorgNode3Mesh},
    {"borg_plasma.dds", kBorgPlasmaDds},
    {"borg_pylon_1.mesh", kBorgPylon1Mesh},
    {"borg_pylon_2.mesh", kBorgPylon2Mesh},
    {"borg_pylon_3.mesh", kBorgPylon3Mesh},
    {"sprites.dds", kSpritesDds},
};
} // namespace

std::span<const HavenThemeFile> HavenBorgFiles()
{ return kHavenBorgFiles; }
