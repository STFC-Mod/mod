#pragma once

// The files of the Haven's winter theme, built into the mod from assets/haven_winter.
// scripts/haven_theme/make_winter.py generates them; haven/theme_file.h reads them.

#include <cstdint>
#include <span>
#include <string_view>

struct HavenWinterFile {
  std::string_view         name; // with its extension
  std::span<const uint8_t> bytes;
};

std::span<const HavenWinterFile> HavenWinterFiles();
