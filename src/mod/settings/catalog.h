#pragma once

// The in-game Mod Settings pages: every row, the setting it shows and how a change is applied and saved. Game-free,
// so tests check it against the settings reader; features/settings.cc builds the native rows from it. Pages and rows
// hold their texts in English, for Translate; what a function returns to be shown is translated already.

#include "config.h"
#include "shortcuts.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace mod_settings
{
// When a change takes effect.
enum class Timing : uint8_t {
  kLive,
  // The affected screen shows it once reopened.
  kReopen,
  // After the next restart.
  kRestart,
};

// An on/off setting.
struct Toggle {
  bool& (*field)(Config&);
};

// A number shown as a slider over a convenient range. Values outside the range stay until the slider is moved.
struct Number {
  double (*read)(const Config&);
  void (*write)(Config&, double);
  float slider_min, slider_max, step;
  // Integer settings are written as TOML integers.
  bool             whole;
  std::string_view unit;
  // The range a typed value must be in, which can be wider than the slider's. Zero is allowed only when the slider
  // reaches it.
  double minimum, maximum;
  // What the slider shows at zero instead of the number; empty for the number.
  std::string_view zero = {};
};

// One of a fixed set of values, written to TOML by name.
struct Choice {
  std::vector<std::string_view> labels;
  // The TOML name of each choice, in the same order.
  std::vector<std::string_view> values;
  int (*read)(const Config&);
  void (*write)(Config&, int);
};

// Text typed into the text box, such as a list of ship names.
struct Text {
  // Why a typed text cannot be used; empty when it can.
  std::string (*refuse)(std::string_view text);
  // Copies the setting from one set of settings to another.
  void (*copy)(Config& to, const Config& from);
  // What the row shows while the setting is blank.
  std::string_view blank;
  // The text is the path of an image, which the text box can also pick with the system's file dialog.
  bool image = false;
  // The text a blank setting stands for, shown in its place, in the text box too. Null when there is none.
  std::string (*fallback)() = nullptr;
};

// One name of a setting that lists some of a fixed set of names, shown as its own on/off row.
struct ListItem {
  std::string_view name;
  bool (*has)(const Config&, std::string_view name);
  // The whole setting with `name` switched on or off.
  std::string (*with)(const Config&, std::string_view name, bool on);
  void (*copy)(Config& to, const Config& from);
};

// The key chords of one shortcut, changed in the shortcut editor.
struct Keys {
  Action action;
};

// Read-only text, such as where the settings file is.
struct Info {
  std::string (*text)();
};

// A button beside a text, such as the one that saves the settings.
struct Button {
  std::string_view label;
  std::string (*text)();
  // Whether there is anything for it to do.
  bool (*ready)();
  // False when the settings file could not be changed.
  bool (*press)();
};

// Opens a folder in the system's file browser. Set by features/settings.cc; null in tests.
inline void (*open_folder)(const std::filesystem::path& folder) = nullptr;

struct Page {
  // Also the page's title; unique among pages.
  std::string_view title;
  // The page it opens from; empty for the Mod Settings page itself.
  std::string_view parent;
};

struct Row {
  std::string_view page;
  // The TOML setting; empty for Info and Button rows.
  std::string_view                                                         section, key;
  std::string_view                                                         label, help;
  Timing                                                                   timing = Timing::kLive;
  std::variant<Toggle, Number, Choice, Text, ListItem, Keys, Info, Button> control;
  // The setting only takes effect with [control] enable_experimental on.
  bool experimental = false;

  // Unique among rows: "mod.graphics.zoom", "mod.ui.disabled_banner_types.Victory" for one name of a list, or
  // "mod.info.<label>" for Info and Button rows.
  std::string Id() const;
  // The translated label, marked when the change waits for a restart.
  std::string DisplayLabel() const;
};

// The title of the Mod Settings page itself.
inline constexpr std::string_view kRootTitle = "Mod Settings";

// Pages in display order, each after its parent.
std::span<const Page> Pages();
// Rows in display order. The first is [control] save_settings, shown on the Mod Settings page itself.
std::span<const Row> Rows();
const Row*           FindRow(std::string_view id);
// Whether every word of `query` is in the setting's name, help, page, TOML name or keys, in English or translated.
bool RowMatches(const Row& row, std::string_view query);
// The settings that match `query`, in display order. None for a query without words.
std::vector<const Row*> SearchRows(std::string_view query);

// The value a row shows. ToggleValue also answers for a ListItem.
bool        ToggleValue(const Row& row);
double      NumberValue(const Row& row);
int         ChoiceValue(const Row& row);
std::string TextValue(const Row& row);
// The text as the text box starts with it, and as the row shows it: what a blank setting stands for, if anything.
std::string TypedText(const Row& row);
std::string ShownText(const Row& row);
// A shortcut's keys: "CTRL-G | F8", "None", or "Off" while its group of shortcuts is.
std::string KeysText(const Row& row);
// Why a shortcut cannot be changed, as its group of shortcuts is off; empty when it can.
std::string_view KeysOff(const Row& row);
// Why no shortcut works at the moment; empty when they do.
std::string_view ShortcutsOff();

// How many changes are not in the settings file: "Unsaved changes: 3", or "All changes saved".
std::string UnsavedText();

// Changes a row's setting as the player asked, saving it when [control] save_settings is on. False, with nothing
// changed, when the settings file cannot take the value. Game thread.
bool SetToggle(const Row& row, bool value);
bool SetNumber(const Row& row, double value);
// As SetNumber, without snapping to the slider's step; `value` comes from ParseNumber.
bool SetExactNumber(const Row& row, double value);
bool SetChoice(const Row& row, int index);
bool SetText(const Row& row, std::string_view text);
// No chords leaves the shortcut without keys.
bool SetKeys(const Row& row, const std::vector<KeyChord>& chords);

// Whether the row has the mod's default, and puts it back as a change the player asked for. Info and Button rows have
// none.
bool IsDefault(const Row& row);
bool ResetRow(const Row& row);
// What the row's help shows: what the setting does, its default, when a change takes effect and its TOML name.
std::string RowDetails(const Row& row);

// A number snapped to its slider step and kept to float precision, as it is written to TOML.
double Snap(const Number& number, double value);
struct ParsedNumber {
  double value = 0.0;
  // Why the text is not a value for the setting; empty when it is.
  std::string error;
};
// Reads a typed value, with or without its unit.
ParsedNumber ParseNumber(const Number& number, std::string_view text);
// The value exactly, as the text box starts with it, and the values it takes: "From 0 to 0.99.".
std::string NumberText(const Number& number, double value);
std::string NumberLimits(const Number& number);
// The value as a slider label shows it: "0.6", "350", "1250 ms".
std::string FormatNumber(const Number& number, double value);
} // namespace mod_settings
