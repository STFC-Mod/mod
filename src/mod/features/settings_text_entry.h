#pragma once

// The Mod Settings pages' text box: a panel over the Settings screen where the player types a value. Built by the mod,
// because the game's own input popup belongs to screens that may not be loaded while Settings is open.

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

#include <functional>
#include <optional>
#include <string>

struct TextEntry {
  std::string title, value;
  // Without the box, the panel only shows `help` and its buttons; Enter then does nothing.
  bool has_box = true;
  // The names of the two buttons, and whether the one that saves can be pressed at all.
  std::string cancel_label = "Cancel", apply_label = "Apply";
  bool        can_apply = true;
  // Shown under the box until the text is refused.
  std::string help;
  // Why the text cannot be used; empty when it can. Not asked without a box.
  std::function<std::string(const std::string&)> refuse;
  // A third button, when it has a name, that fills the box: `fill` is called with true when the button is pressed and
  // then with false every frame, and the box takes any text it returns.
  std::string                                           fill_label;
  std::function<std::optional<std::string>(bool press)> fill;
  // Saves the text. False when it could not be saved, which leaves the panel open and shows `failed`.
  std::function<bool(const std::string&)> save;
  std::string failed = "The settings file could not be changed. Check that it can be written, then try again.";
};

// Looks up what the panel needs from the game. False when a callback cannot be made, so entries never open.
bool PrepareTextEntry();
// Opens the panel over the Settings screen that `row`, a component of one of its rows, is on, in `font`. False when
// one is open already or it cannot be built.
bool OpenTextEntry(unity::Component* row, il2cpp::Object* font, TextEntry entry);
// Follows the typed text and the Enter and Escape keys, and closes the panel with the Settings screen.
void TextEntryFrame();
