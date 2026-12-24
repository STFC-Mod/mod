#pragma once

// The mod's own texts in the game's language. Code keeps each text in English and looks it up here, so one without a
// translation shows in English. assets/translations/en.json lists every English text once under a key, and the file of
// each other language has its translation under the same key; the build makes one table of them. Game-free, so tests
// cover it. features/game_language.h follows the game's language. Game thread only.

#include <array>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>

namespace translations
{
// The languages of the table, in the order of the game's LanguageManager::Language.
inline constexpr std::array<std::string_view, 9> kLanguages{"en", "fr", "it", "de", "es", "ru", "pt", "ja", "ko"};

// Translates into a language of kLanguages from now on; any other index is English.
void Use(size_t language);
// Whether en.json lists the text.
bool Has(std::string_view english);

using Values = std::initializer_list<std::pair<std::string_view, std::string_view>>;

// `text` with each {{name}} replaced by its value. A value that itself holds "{{" stays as it is.
inline std::string Fill(std::string_view text, Values values)
{
  std::string result;
  for (auto open = text.find("{{"); open != text.npos; open = text.find("{{")) {
    const auto close = text.find("}}", open);
    if (close == text.npos)
      break;
    const auto name = text.substr(open + 2, close - open - 2);
    result += text.substr(0, open);
    for (const auto& [key, value] : values)
      if (key == name)
        result += value;
    text.remove_prefix(close + 2);
  }
  result += text;
  return result;
}
} // namespace translations

// `english` in the language in use, or itself when it has no translation. A translation lives as long as the mod.
std::string_view Translate(std::string_view english);
// The same with its {{name}} placeholders filled in.
std::string Translate(std::string_view english, translations::Values values);
