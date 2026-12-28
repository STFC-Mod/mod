#pragma once

// The popups of the Mod Settings pages, shown in the game's own message box: the help of a setting, the text box and
// the shortcut editor. One shows at a time, and the keyboard belongs to it until it has closed and every key is
// released: no shortcut runs and Escape does not leave Settings.

#include "game/ui.h"

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

// One of the game's buttons. `id` is what the dialog's click is called with.
struct ModDialogButton {
  std::string id, label;
  bool        primary = false;
  // Red, for what removes something.
  bool destructive = false;
};

struct ModDialog {
  std::string title;

  // A popup with a text: next to Close, a button when it has a label. Its action says what went wrong, which another
  // popup then shows.
  std::string                  text;
  std::string                  action_label;
  bool                         action_enabled = true;
  std::function<std::string()> action;

  // Or a popup with content of its own. `build` puts it on `body`, whose centre is the middle of the top edge of the
  // box's content, kModDialogWidth wide and `height` high; false when it cannot.
  std::function<bool(unity::Transform* body, il2cpp::Object* font)> build;
  float                                                             height = 0.0f;
  std::vector<ModDialogButton>                                      buttons;
  std::function<void(std::string_view id)>                          click;
  // The popup is gone, or never showed.
  std::function<void()> closed;
};

inline constexpr float kModDialogWidth = 740.0f;

// Opens `dialog` over the Settings screen that `row`, a component of one of its rows, is on. False when another is
// open or the game has no message box.
bool OpenModDialog(unity::Component* row, ModDialog dialog);
// Closes the popup as its X does.
void CloseModDialog();
// The content is built and takes keys: those that opened the popup are released.
bool ModDialogReady();
// Makes the box fit content `height` high.
void SetModDialogHeight(float height);
// The most height the screen has room for, once the content is being built.
float ModDialogMaxHeight();

// Looks up what the buttons need from the game. False when a callback cannot be made.
bool PrepareModDialogs();
// Fills the box in once it shows, follows Escape, and gives the keyboard back after the last popup.
void ModDialogFrame();
// Retires callbacks before the game tears down its UI.
void ResetModDialogs();

// --- Content ---

// Each is `size` large with its centre `position` from the centre of `parent`; null when it could not be made.
unity::GameObject* AddDialogPart(unity::Transform* parent, std::string_view name, unity::Vector2 size,
                                 unity::Vector2 position);
unity::Image*      AddDialogImage(unity::GameObject* object, unity::Color color);
unity::TMP_Text*   AddDialogText(unity::Transform* parent, std::string_view name, il2cpp::Object* font, float font_size,
                                 unity::Vector2 size, unity::Vector2 position, unity::TMP_Text::Alignment alignment);
// One of the game's buttons, only while a dialog is being built.
GenericButtonWidget* AddDialogButton(unity::Transform* parent, const ModDialogButton& button, unity::Vector2 size,
                                     unity::Vector2 position);
// Makes `part`, which has an image to click, a button without a look of its own. False when it could not be made.
bool MakeDialogPartButton(unity::GameObject* part, std::string_view id);
// The dialog's own button `id`, below the content; null when there is none.
GenericButtonWidget* ModDialogButtonOf(std::string_view id);
void                 SetDialogButtonText(GenericButtonWidget* button, std::string_view text);
// Moves `text` so that it starts `top` below the top of the body, as high as it needs and at least `least`. Returns
// where it ends.
float FitDialogText(unity::TMP_Text* text, float top, float least);

// Text that needs the player's attention, and other text.
inline constexpr unity::Color kDialogWarningColor{1.0f, 0.66f, 0.5f, 1.0f};
inline constexpr unity::Color kDialogTextColor{0.78f, 0.86f, 0.9f, 1.0f};
