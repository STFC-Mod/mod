#pragma once

// The popup of the Mod Settings pages where the player picks the pinned ships and their order.

#include <unity/core.h>

#include <string>
#include <string_view>

// Opens the editor over the Settings screen that `row`, a component of one of its rows, is on. False when another
// popup is open.
bool OpenPinnedShipsEditor(unity::Component* row);
// Follows the typed text and the arrow, Enter and Escape keys.
void PinnedShipsEditorFrame();
// The pins as the row shows them: "3 pinned", or `blank` without any.
std::string PinnedShipsSummary(std::string_view blank);
