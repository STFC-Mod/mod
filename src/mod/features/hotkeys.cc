// The order the mod's keyboard shortcuts are handled in, each frame from the frame tick in mod.cc, and the hotkey
// switches: the mode toggles, restart and quit, Escape, and the shortcuts that change a setting. The other
// shortcuts live with their features: screens.cc, fleet_actions.cc, chat.cc, camera.cc.

#include "config.h"
#include "features/features.h"
#include "shortcuts.h"

#include "game/app.h"
#include "game/chat.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <unity/input.h>

#include <chrono>
#include <optional>

#if _WIN32
#include <Windows.h>
#endif

namespace
{
// The frame tick dispatches shortcuts whether or not this feature installed; this says whether it did.
bool                                                 hotkeys_installed = false;
std::optional<std::chrono::steady_clock::time_point> hotkeys_escape_first_press;
il2cpp::GcHandle                                     suspended_tutorial_mask;
std::optional<bool>                                  suspended_tutorial_active;
std::optional<bool>                                  suspended_tutorial_input;
std::optional<bool>                                  suspended_touch_block;
bool                                                 settings_input_requested = false;
bool                                                 settings_input_entered   = false;
int                                                  settings_input_wait      = 0;

void RestoreTutorialInput()
{
  auto* object = suspended_tutorial_mask.Get<unity::GameObject>();
  suspended_tutorial_mask.Reset();
  if (unity::Alive(object))
    object->SetActive(true);
  if (suspended_tutorial_active) {
    TutorialManager::SetActive(*suspended_tutorial_active);
    suspended_tutorial_active.reset();
  }
  if (suspended_tutorial_input) {
    TutorialManager::SetBlockingInput(*suspended_tutorial_input);
    suspended_tutorial_input.reset();
  }
  if (suspended_touch_block) {
    TouchKit::SetBlockTouch(*suspended_touch_block);
    suspended_touch_block.reset();
  }
}

void ReleaseSettingsInput()
{
  if (!suspended_tutorial_active)
    suspended_tutorial_active = TutorialManager::Active();
  TutorialManager::SetActive(false);
  if (!suspended_tutorial_input)
    suspended_tutorial_input = TutorialManager::BlockingInput();
  TutorialManager::SetBlockingInput(false);
  if (!suspended_touch_block)
    suspended_touch_block = TouchKit::BlockTouch();
  TouchKit::SetBlockTouch(false);
}

void ResetHotkeys()
{
  RestoreTutorialInput();
  settings_input_requested = false;
  settings_input_entered   = false;
  settings_input_wait      = 0;
  hotkeys_escape_first_press.reset();
}

void SettingsTutorialInputFrame()
{
  if (Hub::CurrentSection() != SectionID::GameSettings) {
    if (settings_input_entered || (settings_input_requested && --settings_input_wait == 0)) {
      RestoreTutorialInput();
      settings_input_requested = false;
      settings_input_entered   = false;
    }
    return;
  }
  settings_input_entered = true;
  ReleaseSettingsInput();
  if (suspended_tutorial_mask)
    return;

  auto* manager    = Hub::Class::Get<"TutorialManager", TutorialManager*>();
  auto* loader     = manager ? manager->loadAndShow() : nullptr;
  auto* controller = loader ? loader->Controller() : nullptr;
  auto* object     = unity::ActiveAndEnabled(controller) ? controller->gameObject() : nullptr;
  if (!object)
    return;

  suspended_tutorial_mask = il2cpp::GcHandle::Strong(object);
  object->SetActive(false);
}

// --- Setting shortcuts ---

template <auto Section, auto Setting> void ToggleSetting()
{
  auto& section    = Config::Get().*Section;
  section.*Setting = !(section.*Setting);
}

template <spdlog::level::level_enum Level> void SetLogLevel()
{
  spdlog::set_level(Level);
  spdlog::flush_on(Level);
}

struct SettingShortcut {
  Action shortcut;
  void (*run)();
  // Held shortcuts repeat every frame while the keys are down; the rest fire once per press.
  bool held = false;
};

// Shortcuts that change a setting. The game sees their keys too. The first pressed one runs.
constexpr SettingShortcut kSettingShortcuts[] = {
    {Action::kUiScaleUp, [] { AdjustUiScale(true); }, true},
    {Action::kUiScaleDown, [] { AdjustUiScale(false); }, true},
    {Action::kUiShipScaleUp, [] { AdjustUiShipScale(true); }, true},
    {Action::kUiShipScaleDown, [] { AdjustUiShipScale(false); }, true},
    {Action::kUiViewerScaleUp, [] { AdjustUiViewerScale(true); }, true},
    {Action::kUiViewerScaleDown, [] { AdjustUiViewerScale(false); }, true},
    {Action::kToggleSmartWarp, ToggleSmartWarp},
    {Action::kToggleAutoConfirmInstantWarp, CycleInstantWarpConfirmation},
    {Action::kTogglePreviewLocate, ToggleSetting<&Config::ui, &Config::Ui::disable_preview_locate>},
    {Action::kTogglePreviewRecall, ToggleSetting<&Config::ui, &Config::Ui::disable_preview_recall>},
    {Action::kToggleCargoDefault, ToggleSetting<&Config::ui, &Config::Ui::show_cargo_default>},
    {Action::kToggleCargoPlayer, ToggleSetting<&Config::ui, &Config::Ui::show_player_cargo>},
    {Action::kToggleCargoStation, ToggleSetting<&Config::ui, &Config::Ui::show_station_cargo>},
    {Action::kToggleCargoHostile, ToggleSetting<&Config::ui, &Config::Ui::show_hostile_cargo>},
    {Action::kToggleCargoArmada, ToggleSetting<&Config::ui, &Config::Ui::show_armada_cargo>},
    {Action::kLogLevelOff, SetLogLevel<spdlog::level::off>},
    {Action::kLogLevelError, SetLogLevel<spdlog::level::err>},
    {Action::kLogLevelWarn, SetLogLevel<spdlog::level::warn>},
    {Action::kLogLevelInfo, SetLogLevel<spdlog::level::info>},
    {Action::kLogLevelDebug, SetLogLevel<spdlog::level::debug>},
    {Action::kLogLevelTrace, SetLogLevel<spdlog::level::trace>},
    {Action::kReloadSettings, [] { Config::Reload(); }},
};

void SettingShortcuts()
{
  for (const auto& setting : kSettingShortcuts) {
    if (setting.held ? Shortcut::IsPressed(setting.shortcut) : Shortcut::IsDown(setting.shortcut)) {
      setting.run();
      return;
    }
  }
}

// --- Escape exit ---

// With disable_escape_exit, Escape no longer reaches the game's exit prompt. disable_escape_exit_timer > 0 lets
// a double tap within that many milliseconds through. Returns true when Escape is swallowed.
bool SwallowEscape()
{
  const auto& config = Config::Get();
  if (!config.ui.disable_escape_exit || !unity::Key::Pressed(unity::KeyCode::Escape))
    return false;
  // A held key stays swallowed; only distinct presses count towards a double tap.
  if (config.ui.disable_escape_exit_timer <= 0 || !unity::Key::Down(unity::KeyCode::Escape))
    return true;

  const auto now = std::chrono::steady_clock::now();
  if (!hotkeys_escape_first_press
      || now - *hotkeys_escape_first_press > std::chrono::milliseconds(config.ui.disable_escape_exit_timer)) {
    hotkeys_escape_first_press = now;
    return true;
  }
  // Consume the pair so a quick third press starts a new one.
  hotkeys_escape_first_press.reset();
  return false;
}

// --- Popup confirmation ---

int32_t chat_submit_frame = -1;

// Popup confirmation has its own input action, independent of the game's configurable shortcuts.
void KeyboardConfirmHandler_OnConfirmPerformed_Hook(auto original, KeyboardConfirmHandler* _this,
                                                    unity::InputActionCallbackContext context)
{
  const int32_t frame = unity::Time::frameCount();
  // The original invokes the popup click. A chat submit still owns its Enter after TMP clears focus.
  if (frame >= 0 && frame != chat_submit_frame && !unity::Key::IsInputFocused(frame))
    original(_this, context);
}

void ChatMessageListLocalViewController_OnSubmit_Hook(auto original, ChatMessageListLocalViewController* _this,
                                                      Il2CppString* text)
{
  // TMP deactivates the field after emitting submit. The popup can receive the same Enter after that.
  chat_submit_frame = unity::Time::frameCount();
  original(_this, text);
}

bool InstallKeyboardConfirm()
{
  il2cpp::HookSet hooks("KeyboardConfirm");
  IL2CPP_STAGE(hooks,
               KeyboardConfirmHandler::Class::Method<void(unity::InputActionCallbackContext)>("OnConfirmPerformed"),
               KeyboardConfirmHandler_OnConfirmPerformed_Hook);
  IL2CPP_STAGE(hooks, ChatMessageListLocalViewController::Class::Method<void(Il2CppString*)>("OnSubmit"),
               ChatMessageListLocalViewController_OnSubmit_Hook);
  return hooks.Commit();
}

// --- Scopely hotkeys ---

// With Scopely hotkeys off, the game never registers its own input actions, so its shortcuts cannot fire.
void ShortcutsManager_InitializeActions_Hook(auto original, ShortcutsManager* _this)
{
  if (Config::Get().control.use_scopely_hotkeys)
    original(_this);
}

bool TutorialManager_get_IsBlockingInput_Hook(auto original)
{
  // A screen opened directly by a mod shortcut is not one of the tutorial's highlighted controls. Let Settings
  // receive pointer input while it is open, then restore the tutorial's normal restriction as soon as it closes.
  return settings_input_requested || Hub::CurrentSection() == SectionID::GameSettings ? false : original();
}

bool InstallHotkeys()
{
  il2cpp::HookSet hooks("Hotkeys");
  IL2CPP_STAGE(hooks, ShortcutsManager::Class::Method("InitializeActions"), ShortcutsManager_InitializeActions_Hook);
  IL2CPP_STAGE(hooks, TutorialManager::Class::StaticMethod<bool()>("get_IsBlockingInput"),
               TutorialManager_get_IsBlockingInput_Hook);
  // The badges only make sense when the game's own input actions are under the mod's control.
  if (hooks.Commit())
    InstallKeybindBadges();
  InstallFleetActions();
  // The dispatch itself needs no hook: the frame tick runs it. The hint badges and pre-scan cargo are extras whose
  // own sets report themselves.
  hotkeys_installed = true;
  return true;
}
} // namespace

void PrepareSettingsInput()
{
  ReleaseSettingsInput();
  settings_input_requested = true;
  settings_input_entered   = false;
  settings_input_wait      = 300;
}

bool HandleShortcuts()
{
  if (!hotkeys_installed)
    return false;
  RetireFleetReplay();
  auto& config = Config::Get();

  // A panel of the mod's has the keyboard, and may be recording any key. Escape closes the panel, not the screen.
  if (unity::Key::IsInputHeld()) {
    if (!unity::Key::Pressed(unity::KeyCode::Escape))
      return false;
    unity::Key::ClearInputFocus();
    return true;
  }

  if (Shortcut::IsDown(Action::kDisableHotKeys)) {
    HideKeybindBadges();
    config.control.hotkeys_enabled = false;
    spdlog::warn("[Hotkeys] mod hotkeys off");
    return true;
  }
  if (Shortcut::IsDown(Action::kEnableHotKeys)) {
    config.control.hotkeys_enabled = true;
    spdlog::warn("[Hotkeys] mod hotkeys on");
    return true;
  }

  if (PressAwaitedButton())
    return true;

  // Switched off, or with Scopely's (the game's own) hotkeys, the mod leaves the keys to the game. Returning true
  // here would skip the game's ScreenManager.Update, which also runs the back button, orientation and the rest of
  // the UI's per-frame work.
  if (!config.control.hotkeys_enabled || config.control.use_scopely_hotkeys)
    return false;

  // Keys typed into a text field (chat, search) are text, not shortcuts.
  const bool typing = unity::Key::IsInputFocused();
  if (!typing && Shortcut::IsDown(Action::kToggleShortcutHints) && ToggleKeybindBadges())
    return true;

  if (!typing && Shortcut::IsDown(Action::kRestart)) {
    spdlog::info("[Hotkeys] clearing the localisation cache and restarting");
    LanguageManager::ClearCache();
    if (auto* app = Hub::App())
      app->Reload();
    return true;
  }
  if (!typing && Shortcut::IsDown(Action::kQuit)) {
    // On Windows the process ends here: TerminateProcess does not return.
#if _WIN32
    TerminateProcess(GetCurrentProcess(), 1);
#else
    if (auto* app = Hub::App())
      app->Quit();
#endif
    return true;
  }

  if (!typing && SpeedupShortcuts())
    return true;

  if (SelectShipShortcuts())
    return true;

  // The game only clears a focused text field from its back button; Escape should too.
  const bool in_chat = Hub::IsInChat();
  if (unity::Key::Pressed(unity::KeyCode::Escape) && (typing || in_chat)) {
    unity::Key::ClearInputFocus();
    return true;
  }

  if (in_chat) {
    if (ChatChannelShortcuts())
      return true;
  } else if (!typing) {
    if (FleetShortcuts())
      return true;
    OpenChatShortcut();
    if (ScreenShortcuts())
      return true;
    SettingShortcuts();
  }

  return FleetActionShortcuts() || SwallowEscape();
}

const Feature kHotkeys{"Hotkeys", &Config::Patches::hotkeyhooks, InstallHotkeys, SettingsTutorialInputFrame,
                       ResetHotkeys};
const Feature kKeyboardConfirm{"KeyboardConfirm", &Config::Patches::hotkeyhooks, InstallKeyboardConfirm};
