#pragma once

// The search box the mod adds to screens that lack one.

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

// The RectTransform of a component; null when it has none.
unity::RectTransform* SearchRectOf(il2cpp::Object* component);
// The first text below `transform` or its nearest ancestor that has one, for the box to take its font from.
unity::TMP_Text* SearchFontSource(unity::Transform* transform);
// Builds a search box under `parent`, out of any layout: a grey frame around a dark field, with a "Search"
// placeholder, in the font of the nearest text. Built rather than copied from a game screen, so it does not depend on
// which screens have been opened. The caller places it. Null on failure, with `failure` saying why.
unity::TMP_InputField* CreateSearchBox(unity::RectTransform* parent, const char*& failure);
// Focuses `box`, as clicking it would.
void ActivateModSearchBox(unity::TMP_InputField* box);
