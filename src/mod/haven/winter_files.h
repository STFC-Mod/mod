#pragma once

// Reference assets embedded only in the Haven test fixture.
// scripts/haven_theme/make_winter.py generates them; haven/theme_file.h reads them.

#include <cstdint>
#include <span>
#include <string_view>

struct HavenWinterFile {
  std::string_view         name; // with its extension
  std::span<const uint8_t> bytes;
};

std::span<const HavenWinterFile> HavenWinterFiles();
