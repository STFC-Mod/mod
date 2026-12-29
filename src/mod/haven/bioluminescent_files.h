#pragma once

// The files of the Haven's bioluminescent theme, built into the mod from assets/haven_bioluminescent.
// scripts/haven_theme/make_bioluminescent.py generates them; haven/theme_file.h reads them.

#include "haven/theme_file.h"

#include <span>

std::span<const HavenThemeFile> HavenBioluminescentFiles();
