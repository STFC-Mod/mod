#pragma once

// The files of the Haven's Borg theme, built into the mod from assets/haven_borg.
// scripts/haven_theme/make_borg.py generates them; haven/theme_file.h reads them.

#include "haven/theme_file.h"

#include <span>

std::span<const HavenThemeFile> HavenBorgFiles();
