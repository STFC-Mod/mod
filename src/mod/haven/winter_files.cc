#include "haven/winter_files.h"

// #embed is C23. Clang, the project's only compiler, takes it in C++ as an extension.
#pragma clang diagnostic ignored "-Wc23-extensions"

namespace
{
// clang-format off
constexpr uint8_t kChristmasTreeDds[] = {
#embed "../../../assets/haven_winter/christmas_tree.dds"
};
constexpr uint8_t kChristmasTree1Mesh[] = {
#embed "../../../assets/haven_winter/christmas_tree_1.mesh"
};
constexpr uint8_t kChristmasTree2Mesh[] = {
#embed "../../../assets/haven_winter/christmas_tree_2.mesh"
};
constexpr uint8_t kChristmasTree3Mesh[] = {
#embed "../../../assets/haven_winter/christmas_tree_3.mesh"
};
constexpr uint8_t kChristmasTree4Mesh[] = {
#embed "../../../assets/haven_winter/christmas_tree_4.mesh"
};
constexpr uint8_t kChristmasTreeMsaeDds[] = {
#embed "../../../assets/haven_winter/christmas_tree_msae.dds"
};
constexpr uint8_t kFir1Mesh[] = {
#embed "../../../assets/haven_winter/fir_1.mesh"
};
constexpr uint8_t kFir2Mesh[] = {
#embed "../../../assets/haven_winter/fir_2.mesh"
};
constexpr uint8_t kFir3Mesh[] = {
#embed "../../../assets/haven_winter/fir_3.mesh"
};
constexpr uint8_t kFlatNormalDds[] = {
#embed "../../../assets/haven_winter/flat_normal.dds"
};
constexpr uint8_t kIceDds[] = {
#embed "../../../assets/haven_winter/ice.dds"
};
constexpr uint8_t kSnowCloudDds[] = {
#embed "../../../assets/haven_winter/snow_cloud.dds"
};
constexpr uint8_t kSnowGroundDds[] = {
#embed "../../../assets/haven_winter/snow_ground.dds"
};
constexpr uint8_t kSnowfallDds[] = {
#embed "../../../assets/haven_winter/snowfall.dds"
};
constexpr uint8_t kSnowstormDds[] = {
#embed "../../../assets/haven_winter/snowstorm.dds"
};
// clang-format on

constexpr HavenWinterFile kHavenWinterFiles[] = {
    {"christmas_tree.dds", kChristmasTreeDds},
    {"christmas_tree_1.mesh", kChristmasTree1Mesh},
    {"christmas_tree_2.mesh", kChristmasTree2Mesh},
    {"christmas_tree_3.mesh", kChristmasTree3Mesh},
    {"christmas_tree_4.mesh", kChristmasTree4Mesh},
    {"christmas_tree_msae.dds", kChristmasTreeMsaeDds},
    {"fir_1.mesh", kFir1Mesh},
    {"fir_2.mesh", kFir2Mesh},
    {"fir_3.mesh", kFir3Mesh},
    {"flat_normal.dds", kFlatNormalDds},
    {"ice.dds", kIceDds},
    {"snow_cloud.dds", kSnowCloudDds},
    {"snow_ground.dds", kSnowGroundDds},
    {"snowfall.dds", kSnowfallDds},
    {"snowstorm.dds", kSnowstormDds},
};
} // namespace

std::span<const HavenWinterFile> HavenWinterFiles()
{ return kHavenWinterFiles; }
