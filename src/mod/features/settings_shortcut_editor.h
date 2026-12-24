#pragma once

// The popup of the Mod Settings pages where the player changes the keys of one shortcut.

#include "settings/catalog.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

// Opens the popup for `setting`, a shortcut, over the Settings screen that `row`, a component of one of its rows, is
// on. False when another is open.
bool OpenShortcutEditor(unity::Component* row, const mod_settings::Row& setting);
// Records keys and follows Escape.
void ShortcutEditorFrame();
