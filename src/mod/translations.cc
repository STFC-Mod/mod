// Looks texts up in the table the build makes from assets/translations.

#include "translations.h"

// Generated into the Zig build cache: kTranslatedTexts, a row for each text with a column for each of kLanguages. A
// text without a translation has a null there.
#include "embedded_translations.h"

#include <unordered_map>

namespace
{
static_assert(std::size(kTranslatedTexts[0]) == translations::kLanguages.size());

size_t translation_language = 0;

const char* const* FindTranslations(std::string_view english)
{
  static const auto rows = [] {
    std::unordered_map<std::string_view, const char* const*> map;
    for (const auto& row : kTranslatedTexts)
      map.emplace(row[0], row);
    return map;
  }();
  const auto found = rows.find(english);
  return found == rows.end() ? nullptr : found->second;
}
} // namespace

void translations::Use(size_t language)
{ translation_language = language < kLanguages.size() ? language : 0; }

bool translations::Has(std::string_view english)
{ return FindTranslations(english) != nullptr; }

std::string_view Translate(std::string_view english)
{
  const auto* row = translation_language == 0 ? nullptr : FindTranslations(english);
  return row && row[translation_language] ? row[translation_language] : english;
}

std::string Translate(std::string_view english, translations::Values values)
{ return translations::Fill(Translate(english), values); }
