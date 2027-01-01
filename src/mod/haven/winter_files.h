#pragma once

// The files of the Haven's winter theme, built into the mod from assets/haven_winter.
// scripts/haven_theme/make_winter.py generates them; haven/theme_file.h reads them.

#include "haven/theme_file.h"

#include <span>

std::span<const HavenThemeFile> HavenWinterFiles();
