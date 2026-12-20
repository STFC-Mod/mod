// Owns the shortcut catalog from shortcuts.def: parsing [shortcuts] into key chords, the live bindings, and
// matching them against this frame's input.

#include "shortcuts.h"

#include "text.h"

#include <spdlog/spdlog.h>
#include <toml++/toml.h>
#include <unity/input.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
// --- Key names ---

// A key name from the settings file, and its keybind badge text when that differs from the name. The badge font
// has few glyphs, so long names are shortened and the symbols the modifier notation uses are spelled out.
struct KeyName {
  std::string_view name;
  unity::KeyCode   key;
  std::string_view hint = {};
};

constexpr KeyName kKeys[] = {
    {"END", unity::KeyCode::End},
    {"HOME", unity::KeyCode::Home, "HM"},
    {"PGDOWN", unity::KeyCode::PageDown, "PD"},
    {"PGUP", unity::KeyCode::PageUp, "PU"},
    {"DOWN", unity::KeyCode::DownArrow, "DN"},
    {"LEFT", unity::KeyCode::LeftArrow, "LT"},
    {"RIGHT", unity::KeyCode::RightArrow, "RT"},
    {"UP", unity::KeyCode::UpArrow},
    {"BACKSPACE", unity::KeyCode::Backspace, "BS"},
    {"BREAK", unity::KeyCode::Break},
    {"CAPS", unity::KeyCode::CapsLock},
    {"CLEAR", unity::KeyCode::Clear},
    {"DELETE", unity::KeyCode::Delete, "DEL"},
    {"ESCAPE", unity::KeyCode::Escape, "ESC"},
    {"HELP", unity::KeyCode::Help},
    {"INSERT", unity::KeyCode::Insert},
    {"MENU", unity::KeyCode::Menu},
    {"PAUSE", unity::KeyCode::Pause},
    {"PRINT", unity::KeyCode::Print},
    {"RETURN", unity::KeyCode::Return, "ENT"},
    {"SCROLL", unity::KeyCode::ScrollLock},
    {"SYSREQ", unity::KeyCode::SysReq},
    {"TAB", unity::KeyCode::Tab},
    {"MOUSE0", unity::KeyCode::Mouse0, "M0"},
    {"MOUSE1", unity::KeyCode::Mouse1, "M1"},
    {"MOUSE2", unity::KeyCode::Mouse2, "M2"},
    {"MOUSE3", unity::KeyCode::Mouse3, "M3"},
    {"MOUSE4", unity::KeyCode::Mouse4, "M4"},
    {"MOUSE5", unity::KeyCode::Mouse5, "M5"},
    {"MOUSE6", unity::KeyCode::Mouse6, "M6"},
    {"SPACE", unity::KeyCode::Space, "SPC"},
    // Chords are split on '-', so the minus key needs a name.
    {"MINUS", unity::KeyCode::Minus, "-"},
    {"_", unity::KeyCode::Underscore},
    {",", unity::KeyCode::Comma},
    {";", unity::KeyCode::Semicolon},
    {":", unity::KeyCode::Colon},
    {"!", unity::KeyCode::Exclaim, "EXC"},
    {"?", unity::KeyCode::Question},
    {".", unity::KeyCode::Period},
    {"'", unity::KeyCode::Quote},
    {"(", unity::KeyCode::LeftParen},
    {")", unity::KeyCode::RightParen},
    {"[", unity::KeyCode::LeftBracket},
    {"]", unity::KeyCode::RightBracket},
    {"{", unity::KeyCode::LeftCurlyBracket},
    {"}", unity::KeyCode::RightCurlyBracket},
    {"@", unity::KeyCode::At},
    {"*", unity::KeyCode::Asterisk},
    {"/", unity::KeyCode::Slash},
    {"\"", unity::KeyCode::DoubleQuote},
    {"\\", unity::KeyCode::Backslash},
    {"&", unity::KeyCode::Ampersand},
    {"#", unity::KeyCode::Hash, "HSH"},
    {"%", unity::KeyCode::Percent},
    {"`", unity::KeyCode::BackQuote},
    {"^", unity::KeyCode::Caret, "CAR"},
    {"+", unity::KeyCode::Plus, "PLS"},
    {"<", unity::KeyCode::Less},
    {"=", unity::KeyCode::Equals},
    {">", unity::KeyCode::Greater},
    {"~", unity::KeyCode::Tilde},
    {"$", unity::KeyCode::Dollar},
    {"NUMLOCK", unity::KeyCode::Numlock},
    {"KEYDIVIDE", unity::KeyCode::KeypadDivide},
    {"KEYENTER", unity::KeyCode::KeypadEnter},
    {"KEYEQUAL", unity::KeyCode::KeypadEquals},
    {"KEYMINUS", unity::KeyCode::KeypadMinus},
    {"KEYMULTI", unity::KeyCode::KeypadMultiply},
    {"KEYPERIOD", unity::KeyCode::KeypadPeriod},
    {"KEYPLUS", unity::KeyCode::KeypadPlus},
};

// Modifier names. The unsided ones match either side of the keyboard. Badges use AutoHotkey's ASCII notation.
constexpr KeyChord::Modifier kModifiers[] = {
    {"SHIFT", {unity::KeyCode::LeftShift, unity::KeyCode::RightShift}, "+"},
    {"CTRL", {unity::KeyCode::LeftControl, unity::KeyCode::RightControl}, "^"},
    {"ALT", {unity::KeyCode::LeftAlt, unity::KeyCode::RightAlt}, "!"},
    {"APPLE", {unity::KeyCode::LeftApple, unity::KeyCode::RightApple}, "#"},
    {"CMD", {unity::KeyCode::LeftCommand, unity::KeyCode::RightCommand}, "#"},
    {"WIN", {unity::KeyCode::LeftWindows, unity::KeyCode::RightWindows}, "#"},
    {"LSHIFT", {unity::KeyCode::LeftShift, unity::KeyCode::LeftShift}, "<+"},
    {"RSHIFT", {unity::KeyCode::RightShift, unity::KeyCode::RightShift}, ">+"},
    {"LCTRL", {unity::KeyCode::LeftControl, unity::KeyCode::LeftControl}, "<^"},
    {"RCTRL", {unity::KeyCode::RightControl, unity::KeyCode::RightControl}, ">^"},
    {"LALT", {unity::KeyCode::LeftAlt, unity::KeyCode::LeftAlt}, "<!"},
    {"RALT", {unity::KeyCode::RightAlt, unity::KeyCode::RightAlt}, ">!"},
    {"ALTGR", {unity::KeyCode::AltGr, unity::KeyCode::AltGr}, "!"},
    {"LAPPLE", {unity::KeyCode::LeftApple, unity::KeyCode::LeftApple}, "<#"},
    {"LCOM", {unity::KeyCode::LeftCommand, unity::KeyCode::LeftCommand}, "<#"},
    {"LWIN", {unity::KeyCode::LeftWindows, unity::KeyCode::LeftWindows}, "<#"},
    {"RAPPLE", {unity::KeyCode::RightApple, unity::KeyCode::RightApple}, ">#"},
    {"RCOM", {unity::KeyCode::RightCommand, unity::KeyCode::RightCommand}, ">#"},
    {"RWIN", {unity::KeyCode::RightWindows, unity::KeyCode::RightWindows}, ">#"},
};

// Unity assigns contiguous codes to letters, digits, function keys and keypad digits.
struct KeyRange {
  std::string_view prefix;
  int32_t          first, last;
  unity::KeyCode   key;
};
constexpr KeyRange kKeyRanges[] = {{"F", 1, 15, unity::KeyCode::F1}, {"KEY", 0, 9, unity::KeyCode::Keypad0}};

std::optional<KeyName> FindKey(std::string_view name)
{
  if (name.size() == 1) {
    const char c = name[0];
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
      return KeyName{name, static_cast<unity::KeyCode>(c >= 'A' ? c + ('a' - 'A') : c)};
  }
  for (const auto& range : kKeyRanges) {
    if (!name.starts_with(range.prefix))
      continue;
    const auto digits       = name.substr(range.prefix.size());
    int32_t    number       = 0;
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), number);
    if (error == std::errc{} && end == digits.data() + digits.size() && number >= range.first && number <= range.last
        && digits == std::to_string(number))
      return KeyName{name, static_cast<unity::KeyCode>(std::to_underlying(range.key) + number - range.first)};
  }
  const auto it = std::ranges::find(kKeys, name, &KeyName::name);
  return it == std::end(kKeys) ? std::nullopt : std::optional(*it);
}

// Holding the keys of `chord` also holds every modifier that `needed` asks for; LSHIFT counts as SHIFT.
bool HoldsModifiersOf(const KeyChord& chord, const KeyChord& needed)
{
  return std::ranges::all_of(needed.modifiers, [&chord](const auto* modifier) {
    return std::ranges::any_of(chord.modifiers, [modifier](const auto* held) {
      return std::ranges::all_of(held->keys,
                                 [modifier](unity::KeyCode key) { return std::ranges::contains(modifier->keys, key); });
    });
  });
}

// --- Matching ---

// The live bindings, replaced whole by Set. Game thread only, like the input they are matched against.
Shortcut::Bindings bindings;

// Keys that completed a binding with modifiers, until released. A plain binding on the same key waits for the
// release, so letting go of CTRL before PGUP does not turn a held CTRL-PGUP into PGUP. At most one entry per key.
std::vector<unity::KeyCode> used_keys;

bool ModifiersHeld(const KeyChord& chord)
{
  return std::ranges::all_of(
      chord.modifiers, [](const auto* modifier) { return std::ranges::any_of(modifier->keys, unity::Key::Pressed); });
}

template <bool (*KeyState)(unity::KeyCode)> bool ChordMatches(const KeyChord& chord)
{
  if (chord.key == unity::KeyCode::None || !KeyState(chord.key))
    return false;
  if (chord.modifiers.empty())
    return !unity::Key::IsModified() && !std::ranges::contains(used_keys, chord.key);
  return ModifiersHeld(chord);
}

template <bool (*KeyState)(unity::KeyCode)> bool Matches(Action action, Action shared = Action::kCount)
{
  // Pruned on every match, not only when a plain chord's key is down: the dispatch matches every frame, so a key
  // released and pressed again between two of its checks is not mistaken for one still held.
  std::erase_if(used_keys, [](unity::KeyCode used) { return !unity::Key::Pressed(used); });
  for (const auto& chord : Shortcut::ChordsOf(action)) {
    if (!ChordMatches<KeyState>(chord))
      continue;
    if (shared != Action::kCount && std::ranges::any_of(Shortcut::ChordsOf(shared), [&](const KeyChord& other) {
          return other.key == chord.key && ChordMatches<KeyState>(other);
        }))
      continue;
    if (!chord.modifiers.empty() && !std::ranges::contains(used_keys, chord.key))
      used_keys.push_back(chord.key);
    return true;
  }
  return false;
}

// --- Settings ---

using Shortcut::Setting;
using Shortcut::Tier;

// In the order of Action, which is also that of the debug log; the TOML output is sorted by key anyway.
constexpr Setting kSettings[] = {
#define SHORTCUT(action, ...) {Action::action, __VA_ARGS__},
#include "shortcuts.def"
#undef SHORTCUT
};
static_assert(std::size(kSettings) == std::to_underlying(Action::kCount));

// Binds every chord in `value` ("CTRL-G|F8"). Reports whether any was valid.
bool BindChords(std::vector<KeyChord>& chords, std::string_view key, std::string_view value)
{
  bool bound = false;
  for (const auto& text : StrSplit(value, '|')) {
    if (auto chord = KeyChord::Parse(text); chord.key != unity::KeyCode::None) {
      chords.push_back(std::move(chord));
      bound = true;
    } else {
      spdlog::warn("invalid config value shortcuts.{}: '{}'; ignoring the chord '{}'", key, value, text);
    }
  }
  return bound;
}

// Binds one [shortcuts] setting into `chords`, and records the binding and where it came from (default, config or
// alias:<key>) for the vars file.
void BindSetting(const toml::table* shortcuts, toml::table& effective, toml::table& sources, const Setting& setting,
                 std::vector<KeyChord>& chords)
{
  // The setting itself, else the first deprecated alias present, else the default.
  std::string_view  key  = setting.key;
  const toml::node* node = shortcuts ? shortcuts->get(key) : nullptr;
  for (const auto alias : setting.aliases) {
    const auto* alias_node = shortcuts && !alias.empty() ? shortcuts->get(alias) : nullptr;
    if (!alias_node)
      continue;
    if (node) {
      spdlog::warn("deprecated config value shortcuts.{}; ignored because shortcuts.{} is set", alias, setting.key);
      continue;
    }
    spdlog::warn("deprecated config value shortcuts.{}; use shortcuts.{}", alias, setting.key);
    key  = alias;
    node = alias_node;
    break;
  }
  const std::optional<std::string> configured = node ? node->value<std::string>() : std::nullopt;
  if (node && !configured)
    spdlog::warn("invalid config value shortcuts.{}: not a string; using the default {}", key, setting.fallback);
  std::string label = !configured ? "default" : key == setting.key ? "config" : std::format("alias:{}", key);

  const auto record = [&](std::string value, std::string source) {
    spdlog::debug("config shortcuts.{} = {}", setting.key, value);
    effective.insert_or_assign(setting.key, std::move(value));
    sources.insert_or_assign(setting.key, std::move(source));
  };

  // An explicit empty string disables the binding, just like NONE.
  const auto value = AsciiStrToUpper(StripAsciiWhitespace(configured.value_or(std::string(setting.fallback))));
  if (value.empty() || value == "NONE")
    return record("NONE", label);

  // Only a configured value can fail here: tests/shortcut_defaults.toml pins every default to a valid chord.
  if (!BindChords(chords, key, value)) {
    spdlog::warn("invalid config value shortcuts.{}: '{}'; using the default {}", key, value, setting.fallback);
    BindChords(chords, setting.key, setting.fallback);
    label = "default";
  }
  record(Shortcut::ChordsText(chords), label);
}
} // namespace

KeyChord KeyChord::Parse(std::string_view text)
{
  KeyChord chord;
  for (auto& token : StrSplit(AsciiStrToUpper(text), '-')) {
    if (const auto* modifier = std::ranges::find(kModifiers, token, &KeyChord::Modifier::name);
        modifier != std::end(kModifiers)) {
      chord.modifiers.push_back(modifier);
    } else if (const auto key = FindKey(token)) {
      // A chord has one key; a later one replaces an earlier one, so the text shows what is bound.
      chord.key       = key->key;
      chord.key_name_ = std::move(token);
    }
  }
  return chord;
}

std::string KeyChord::NameOf(unity::KeyCode key)
{
  const auto code = std::to_underlying(key);
  if ((key >= unity::KeyCode::A && key <= unity::KeyCode::Z)
      || (key >= unity::KeyCode::Alpha0 && key <= unity::KeyCode::Alpha9))
    return AsciiStrToUpper(std::string(1, static_cast<char>(code)));
  for (const auto& range : kKeyRanges)
    if (const auto offset = code - std::to_underlying(range.key); offset >= 0 && offset <= range.last - range.first)
      return std::format("{}{}", range.prefix, range.first + offset);
  const auto it = std::ranges::find(kKeys, key, &KeyName::key);
  return it == std::end(kKeys) ? std::string{} : std::string(it->name);
}

std::string KeyChord::Text() const
{
  std::string text;
  for (const auto* modifier : modifiers) {
    text += modifier->name;
    text += '-';
  }
  text += key_name_;
  if (key_name_.empty() && !text.empty())
    text.pop_back();
  return text;
}

std::string KeyChord::Hint() const
{
  std::string hint;
  for (const auto* modifier : modifiers)
    hint += modifier->hint;
  const auto key = FindKey(key_name_);
  hint += key && !key->hint.empty() ? key->hint : std::string_view(key_name_);
  return hint;
}

bool KeyChord::SameAs(const KeyChord& other) const
{ return key == other.key && HoldsModifiersOf(*this, other) && HoldsModifiersOf(other, *this); }

bool KeyChord::Overlaps(const KeyChord& other) const
{
  return key == other.key && modifiers.empty() == other.modifiers.empty()
         && (HoldsModifiersOf(*this, other) || HoldsModifiersOf(other, *this));
}

namespace Shortcut
{
const Setting& SettingOf(Action action)
{ return kSettings[std::to_underlying(action)]; }

std::vector<KeyChord> ParseChords(std::string_view text)
{
  std::vector<KeyChord> chords;
  for (const auto& piece : StrSplit(text, '|'))
    if (auto chord = KeyChord::Parse(piece); chord.key != unity::KeyCode::None)
      chords.push_back(std::move(chord));
  return chords;
}

std::string ChordsText(const std::vector<KeyChord>& chords)
{
  std::string text;
  for (const auto& chord : chords)
    text += (text.empty() ? "" : " | ") + chord.Text();
  return text;
}

Bindings Parse(const toml::table& config, toml::table& parsed, bool extended, bool experimental)
{
  Bindings    result;
  const auto* shortcuts = config["shortcuts"].as_table();
  auto&       effective = *parsed.emplace<toml::table>("shortcuts").first->second.as_table();
  auto&       sources   = *parsed.emplace<toml::table>("shortcuts_source").first->second.as_table();

  // A shortcut whose tier is off stays unbound and is left out of the vars file.
  for (const auto& setting : kSettings) {
    if (setting.tier == Tier::kExtended && !extended)
      continue;
    if (setting.tier == Tier::kExperimental && !(extended && experimental))
      continue;
    BindSetting(shortcuts, effective, sources, setting, result[std::to_underlying(setting.action)]);
  }
  // Keep the player's existing View binding until the mining cycle is explicitly bound or disabled.
  if (!shortcuts || !shortcuts->contains("cycle_mining_preview")) {
    result[std::to_underlying(Action::kCycleMiningPreview)] = result[std::to_underlying(Action::kActionView)];
    if (shortcuts && shortcuts->contains("action_view")) {
      effective.insert_or_assign("cycle_mining_preview", effective["action_view"].value_or(std::string("NONE")));
      sources.insert_or_assign("cycle_mining_preview", "inherited:action_view");
    }
  }
  return result;
}

void Set(Bindings next) noexcept
{
  bindings = std::move(next);
  used_keys.clear();
}

void Bind(Action action, std::vector<KeyChord> chords)
{
  bindings[std::to_underlying(action)] = std::move(chords);
  used_keys.clear();
}

const std::vector<KeyChord>& ChordsOf(Action action)
{ return bindings[std::to_underlying(action)]; }

bool IsPressed(Action action)
{ return Matches<unity::Key::Pressed>(action); }

bool IsDown(Action action)
{ return Matches<unity::Key::Down>(action); }

bool IsDownExceptShared(Action action, Action shared)
{ return Matches<unity::Key::Down>(action, shared); }

std::string Describe(Action action)
{ return ChordsText(ChordsOf(action)); }

std::string Hint(Action action)
{
  // The game's badges have room for one binding.
  const auto& chords = ChordsOf(action);
  return chords.empty() ? std::string{} : chords.front().Hint();
}
} // namespace Shortcut
