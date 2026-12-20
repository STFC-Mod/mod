#pragma once

// Configurable shortcuts: the actions they trigger, parsing [shortcuts] from the settings file, and
// matching the parsed key chords against this frame's input.

#include <toml++/impl/forward_declarations.hpp>
#include <unity/input.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// What a shortcut does. Each [shortcuts] setting binds key chords to one action.
enum class Action : uint8_t {
#define SHORTCUT(action, ...) action,
#include "shortcuts.def"
#undef SHORTCUT
  kCount
};

// One key with its required modifiers, such as CTRL-SHIFT-F1.
struct KeyChord {
  unity::KeyCode key = unity::KeyCode::None;
  struct Modifier {
    std::string_view name;
    // SHIFT accepts either side; LSHIFT stores LeftShift twice.
    std::array<unity::KeyCode, 2> keys;
    std::string_view              hint;
  };
  // Points into the immutable modifier catalog; spelling, matching and badge text share one definition.
  std::vector<const Modifier*> modifiers;

  // Parses one chord. Unknown tokens are ignored; a chord without a non-modifier key has key == None. With two
  // keys, the last one counts.
  static KeyChord Parse(std::string_view text);

  // A key's name in the settings file, or empty for a key that cannot be bound.
  static std::string NameOf(unity::KeyCode key);

  // "CTRL-SHIFT-F1"
  std::string Text() const;
  // Compact form for the game's keybind badges: "^+F1".
  std::string Hint() const;

  // Pressed by the same keys, however each is written.
  bool SameAs(const KeyChord& other) const;
  // Pressing one of the two also triggers the other: CTRL-F1 fires under CTRL-SHIFT-F1, but F1 needs no modifier held.
  bool Overlaps(const KeyChord& other) const;

private:
  std::string key_name_;
};

namespace Shortcut
{
using Bindings = std::array<std::vector<KeyChord>, std::to_underlying(Action::kCount)>;

// Which [control] switches a shortcut needs: hotkeys_extended, or that and enable_experimental.
enum class Tier : uint8_t { kAlways, kExtended, kExperimental };

// One action's [shortcuts] setting.
struct Setting {
  Action action;
  // The TOML name and the default chords, as in the settings file.
  std::string_view key;
  std::string_view fallback;
  Tier             tier = Tier::kAlways;
  // Deprecated names that still bind it.
  std::array<std::string_view, 2> aliases = {};
};
const Setting& SettingOf(Action action);

// The valid chords of a setting, such as "CTRL-G|F8" and "NONE", and their text: "CTRL-G | F8", or empty for none.
std::vector<KeyChord> ParseChords(std::string_view text);
std::string           ChordsText(const std::vector<KeyChord>& chords);

// Parses [shortcuts] without changing live input. Records effective bindings and their sources in `parsed`.
Bindings Parse(const toml::table& config, toml::table& parsed, bool extended, bool experimental);
// Activates a complete set of bindings and releases keys owned by the previous set. Game thread only.
void Set(Bindings bindings) noexcept;
// Replaces the live chords of one action. Game thread only.
void Bind(Action action, std::vector<KeyChord> chords);
// The live chords of an action.
const std::vector<KeyChord>& ChordsOf(Action action);

// Any binding of `action` is held with its modifiers. A binding without modifiers needs none held; one with
// modifiers still fires when extra modifiers are held (CTRL-F1 fires under CTRL+SHIFT).
bool IsPressed(Action action);
// Any binding of `action` went down this frame with its modifiers held.
bool IsDown(Action action);
// Like IsDown, but ignores any key that also activates shared this frame.
bool IsDownExceptShared(Action action, Action shared);

// "CTRL-G | F8"
std::string Describe(Action action);
// The badge text of the first binding, or empty when unbound.
std::string Hint(Action action);
} // namespace Shortcut
