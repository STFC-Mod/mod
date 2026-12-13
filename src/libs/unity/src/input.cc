// Owns the per-frame keyboard snapshot and text-field focus.

#include <unity/input.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <utility>

namespace unity
{
namespace
{
  std::array<bool, 2> pending_navigation_mouse{};
  bool                input_held       = false;
  int32_t             text_focus_frame = -1;
  // On an idle frame anyKey is false and no key is asked about at all; otherwise each key is one internal call.
  // The optional members cache a read for the rest of the frame.
  struct Frame {
    int32_t             number   = -1;
    bool                any_held = false;
    bool                any_down = false;
    std::optional<bool> focused;
    std::optional<bool> modified;
    std::array<bool, 2> navigation_mouse{};
    // Indexed [down][key].
    std::array<std::array<std::optional<bool>, std::to_underlying(KeyCode::Max)>, 2> keys{};

    bool Read(KeyCode key, bool down)
    {
      const auto button = std::to_underlying(key) - std::to_underlying(KeyCode::Mouse3);
      if (button >= 0 && button < 2 && navigation_mouse[button])
        return true;
      if (!(down ? any_down : any_held))
        return false;
      auto& value = keys[down][std::to_underlying(key)];
      if (!value)
        value = down ? Input::GetKeyDown(key) : Input::GetKey(key);
      return *value;
    }
  } frame;

  // Use checked calls only when a callback needs to distinguish failed reads from empty selection.
  enum class FocusRead { Native, Checked };
  std::optional<bool> ReadInputFocus(EventSystem* event_system, FocusRead read = FocusRead::Native)
  {
    if (!event_system)
      return std::nullopt;
    const auto selected = read == FocusRead::Checked
                              ? event_system->TryCall<"get_currentSelectedGameObject", GameObject*>()
                              : il2cpp::CallResult<GameObject*>{true, event_system->currentSelectedGameObject()};
    if (!selected)
      return std::nullopt;
    if (!selected.value)
      return false;

    if (read == FocusRead::Native) {
      auto* field = selected.value->GetComponent<TMP_InputField>();
      return field && field->isFocused();
    }

    auto* type = TMP_InputField::Class::TypeObject();
    if (!type)
      return std::nullopt;
    const auto field = selected.value->TryCall<"GetComponent", TMP_InputField*>(type);
    if (!field)
      return std::nullopt;
    if (!field.value)
      return false;
    const auto focused = field.value->TryCall<"get_isFocused", bool>();
    return focused ? std::optional{focused.value} : std::nullopt;
  }
} // namespace

namespace Key
{
  void Poll()
  {
    // Without the frame count nothing is ever read: no key counts as pressed.
    const int32_t number = Time::frameCount();
    if (number < 0 || number == frame.number)
      return;
    frame                  = {.number = number, .any_held = Input::anyKey(), .any_down = Input::anyKeyDown()};
    frame.navigation_mouse = std::exchange(pending_navigation_mouse, {});
  }

  void QueueNavigationMouse(int32_t button)
  {
    if (button == 3 || button == 4)
      pending_navigation_mouse[button - 3] = true;
  }

  void ClearNavigationMouse()
  {
    pending_navigation_mouse = {};
    frame.navigation_mouse   = {};
  }

  bool Pressed(KeyCode key)
  { return frame.Read(key, false); }

  bool Down(KeyCode key)
  { return frame.Read(key, true); }

  bool IsModified()
  {
    constexpr std::array kModifiers{KeyCode::LeftAlt,      KeyCode::LeftControl,  KeyCode::LeftShift,
                                    KeyCode::RightAlt,     KeyCode::RightControl, KeyCode::RightShift,
                                    KeyCode::AltGr,        KeyCode::LeftCommand,  KeyCode::LeftWindows,
                                    KeyCode::RightCommand, KeyCode::RightWindows};
    if (!frame.modified)
      frame.modified = frame.any_held && std::ranges::any_of(kModifiers, Pressed);
    return *frame.modified;
  }

  bool AnyPressed()
  { return frame.any_held; }

  void HoldInput(bool held)
  { input_held = held; }

  bool IsInputHeld()
  { return input_held; }

  bool IsInputFocused()
  {
    if (input_held)
      return true;
    if (!frame.focused) {
      frame.focused = ReadInputFocus(EventSystem::current()).value_or(false);
      if (*frame.focused)
        text_focus_frame = frame.number;
    }
    return *frame.focused;
  }

  std::optional<bool> CheckInputFocus(int32_t frame_number)
  {
    if (frame_number < 0)
      return std::nullopt;
    if (input_held || text_focus_frame == frame_number)
      return true;
    const auto focused = ReadInputFocus(EventSystem::current(), FocusRead::Checked);
    if (focused.value_or(false))
      text_focus_frame = frame_number;
    return focused;
  }

  void ClearInputFocus()
  {
    auto* event_system = EventSystem::current();
    if (ReadInputFocus(event_system).value_or(false)) {
      text_focus_frame = Time::frameCount();
      event_system->SetSelectedGameObject(nullptr);
    }
    // Selection callbacks can focus another field. Re-read the actual focus on the next query this frame.
    frame.focused.reset();
  }
} // namespace Key
} // namespace unity
