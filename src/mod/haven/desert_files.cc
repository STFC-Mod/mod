#include "haven/desert_files.h"

// #embed is C23. Clang, the project's only compiler, takes it in C++ as an extension.
#pragma clang diagnostic ignored "-Wc23-extensions"

namespace
{
// clang-format off
constexpr uint8_t kCrashDds[] = {
#embed "../../../assets/haven_desert/crash.dds"
};
constexpr uint8_t kDesertDds[] = {
#embed "../../../assets/haven_desert/desert.dds"
};
constexpr uint8_t kDesertMsaeDds[] = {
#embed "../../../assets/haven_desert/desert_msae.dds"
};
constexpr uint8_t kDunesDds[] = {
#embed "../../../assets/haven_desert/dunes.dds"
};
constexpr uint8_t kHoodoos1Mesh[] = {
#embed "../../../assets/haven_desert/hoodoos_1.mesh"
};
constexpr uint8_t kHoodoos2Mesh[] = {
#embed "../../../assets/haven_desert/hoodoos_2.mesh"
};
constexpr uint8_t kSandFilmDds[] = {
#embed "../../../assets/haven_desert/sand_film.dds"
};
constexpr uint8_t kSandstormDds[] = {
#embed "../../../assets/haven_desert/sandstorm.dds"
};
constexpr uint8_t kSeabedDds[] = {
#embed "../../../assets/haven_desert/seabed.dds"
};
constexpr uint8_t kShrub1Mesh[] = {
#embed "../../../assets/haven_desert/shrub_1.mesh"
};
constexpr uint8_t kShrub2Mesh[] = {
#embed "../../../assets/haven_desert/shrub_2.mesh"
};
constexpr uint8_t kShrub3Mesh[] = {
#embed "../../../assets/haven_desert/shrub_3.mesh"
};
constexpr uint8_t kWreck1Mesh[] = {
#embed "../../../assets/haven_desert/wreck_1.mesh"
};
constexpr uint8_t kWreck2Mesh[] = {
#embed "../../../assets/haven_desert/wreck_2.mesh"
};
constexpr uint8_t kWreck3Mesh[] = {
#embed "../../../assets/haven_desert/wreck_3.mesh"
};
// clang-format on

constexpr HavenThemeFile kHavenDesertFiles[] = {
    {"crash.dds", kCrashDds},        {"desert.dds", kDesertDds},        {"desert_msae.dds", kDesertMsaeDds},
    {"dunes.dds", kDunesDds},        {"hoodoos_1.mesh", kHoodoos1Mesh}, {"hoodoos_2.mesh", kHoodoos2Mesh},
    {"sand_film.dds", kSandFilmDds}, {"sandstorm.dds", kSandstormDds},  {"seabed.dds", kSeabedDds},
    {"shrub_1.mesh", kShrub1Mesh},   {"shrub_2.mesh", kShrub2Mesh},     {"shrub_3.mesh", kShrub3Mesh},
    {"wreck_1.mesh", kWreck1Mesh},   {"wreck_2.mesh", kWreck2Mesh},     {"wreck_3.mesh", kWreck3Mesh},
};
} // namespace

std::span<const HavenThemeFile> HavenDesertFiles()
{ return kHavenDesertFiles; }
