#pragma once

// The Mod Settings pages' text box: a popup where the player types a value.

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>

struct TextEntry {
  std::string title, value;
  // Shown under the box until the text is refused.
  std::string help;
  // Why the text cannot be used; empty when it can.
  std::function<std::string(const std::string&)> refuse;
  // A third button, when it has a name, that fills the box: `fill` is called with true when the button is pressed and
  // then with false every frame, and the box takes any text it returns.
  std::string                                           fill_label;
  std::function<std::optional<std::string>(bool press)> fill;
  // Saves the text. False when it could not be saved, which leaves the popup open.
  std::function<bool(const std::string&)> save;
};

// Opens the popup over the Settings screen that `row`, a component of one of its rows, is on. False when another is
// open.
bool OpenTextEntry(unity::Component* row, TextEntry entry);
// Follows the typed text and the Enter and Escape keys.
void TextEntryFrame();
// The text box's input, the dialog's width and 64 high with its centre `y` below the top of `parent`, while a dialog
// is being built. Null when it could not be made.
unity::TMP_InputField* AddTextEntryInput(unity::Transform* parent, il2cpp::Object* font, float y,
                                         std::string_view placeholder = {});
