#pragma once

// The panels the Mod Settings pages open over the Settings screen: the text box and the shortcut editor. Built by the
// mod, because the game has no popup of its own that they fit in. One panel shows at a time, and the keyboard belongs
// to it until it has closed and every key is released.

#include <il2cpp/il2cpp.h>
#include <unity/ui.h>

#include <string_view>

struct GameSettingsViewController;

// Called with the identifier of the panel's button that was clicked.
using ModPanelClick = void (*)(std::string_view button);

class ModPanel
{
public:
  // Starts an empty panel, not shown yet, over the Settings screen that `row`, a component of one of its rows, is on.
  // Its parts go on the transform returned. Null when another panel is open or the panel cannot be made.
  unity::Transform* Build(unity::Component* row, std::string_view name, unity::Vector2 size, ModPanelClick click);
  // Shows the panel and takes the keyboard. Clicks and keys wait until those that opened it are released.
  void Show();
  // Also drops a panel that could not be finished.
  void Close();

  // The panel and the Settings screen under it are still there.
  bool Alive() const;
  // Once a frame: whether the panel takes keys yet.
  bool Ready();

private:
  il2cpp::GcHandle root_, settings_;
};

// What ModPanel does with the keyboard, for a popup of the game's own over `settings`: take it, unless a panel or popup
// has it; ask once a frame whether keys are for the popup yet; and give it up, which ModPanelsFrame completes.
bool TakeModPanelKeys(GameSettingsViewController* settings);
bool ModPanelKeysReady();
void DropModPanelKeys();

// Looks up what the buttons need from the game. False when a callback cannot be made, so panels never open.
bool PrepareModPanels();
// Gives the keyboard back after the last panel.
void ModPanelsFrame();

// --- Parts ---

// Each is `size` large with its centre `position` from the centre of `parent`; null when it could not be made.
unity::GameObject* AddPanelPart(unity::Transform* parent, std::string_view name, unity::Vector2 size,
                                unity::Vector2 position);
unity::Image*      AddPanelImage(unity::GameObject* object, unity::Color color);
unity::TMP_Text*   AddPanelText(unity::Transform* parent, std::string_view name, il2cpp::Object* font, float font_size,
                                unity::Vector2 size, unity::Vector2 position, unity::TMP_Text::Alignment alignment);
// A button that calls the panel's click with `identifier`.
unity::Button* AddPanelButton(unity::Transform* parent, std::string_view identifier, std::string_view title,
                              il2cpp::Object* font, unity::Vector2 size, unity::Vector2 position);

// Text that needs the player's attention, and other text.
inline constexpr unity::Color kPanelWarningColor{1.0f, 0.66f, 0.5f, 1.0f};
inline constexpr unity::Color kPanelTextColor{0.78f, 0.86f, 0.9f, 1.0f};
