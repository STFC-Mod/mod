#pragma once

// The files of the Haven's desert theme, built into the mod from assets/haven_desert.
// scripts/haven_theme/make_desert.py generates them; haven/theme_file.h reads them.

#include "haven/theme_file.h"

#include <span>

std::span<const HavenThemeFile> HavenDesertFiles();
