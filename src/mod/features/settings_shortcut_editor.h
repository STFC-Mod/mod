#pragma once

// The panel of the Mod Settings pages where the player changes the keys of one shortcut.

#include "settings/catalog.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

// Opens the panel for `setting`, a shortcut, over the Settings screen that `row`, a component of one of its rows, is
// on, in `font`. False when a panel is open already or it cannot be built.
bool OpenShortcutEditor(unity::Component* row, il2cpp::Object* font, const mod_settings::Row& setting);
// Records keys, follows Escape, and closes the panel with the Settings screen.
void ShortcutEditorFrame();
