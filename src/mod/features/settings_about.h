#pragma once

// The popup about the mod: its version and history, the people behind it, and links to its Discord server and GitHub
// repository.

#include <unity/ui.h>

// The mod logo, or null when it cannot be decoded.
unity::Sprite* ModLogoSprite();

// Opens the popup over the Settings screen that `row`, a component of one of its rows, is on. False when another is
// open.
bool OpenModAbout(unity::Component* row);
// Follows the Escape key.
void ModAboutFrame();
