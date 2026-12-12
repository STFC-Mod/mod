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
  bool                input_held = false;
  // On an idle frame anyKey is false and no key is asked about at all; otherwise each key is one internal call.
  // The optional members cache a read for the rest of the frame.
  struct Frame {
    int32_t             number         = -1;
    bool                any_held       = false;
    bool                any_down       = false;
    bool                text_submitted = false;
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

  bool InputFocused(EventSystem* event_system)
  {
    auto* selected = event_system ? event_system->currentSelectedGameObject() : nullptr;
    auto* field    = selected ? selected->GetComponent<TMP_InputField>() : nullptr;
    return field && field->isFocused();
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
    if (!frame.focused)
      frame.focused = InputFocused(EventSystem::current());
    return *frame.focused;
  }

  void TextSubmitted()
  {
    // The native input action can run before the legacy keyboard snapshot sees Enter.
    frame.text_submitted = true;
  }

  bool CanConfirm()
  {
    if (frame.number < 0 || input_held || frame.text_submitted || frame.focused.value_or(false))
      return false;

    // A field may have gained focus since the shortcut poll. A failed read must not approve a purchase.
    auto* event_system = EventSystem::current();
    if (!event_system)
      return false;
    const auto selected = event_system->TryCall<"get_currentSelectedGameObject", GameObject*>();
    if (!selected || !selected.value)
      return selected.succeeded;
    auto* type = TMP_InputField::Class::TypeObject();
    if (!type)
      return false;
    const auto field = selected.value->TryCall<"GetComponent", TMP_InputField*>(type);
    if (!field || !field.value)
      return field.succeeded;
    const auto focused = field.value->TryCall<"get_isFocused", bool>();
    if (focused && focused.value)
      frame.focused = true;
    return focused && !focused.value;
  }

  void ClearInputFocus()
  {
    auto* event_system = EventSystem::current();
    if (InputFocused(event_system))
      event_system->SetSelectedGameObject(nullptr);
    // Selection callbacks can focus another field. Re-read the actual focus on the next query this frame.
    frame.focused.reset();
  }
} // namespace Key
} // namespace unity
