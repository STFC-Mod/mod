#pragma once

// The game's language, for the mod's texts.

#include "translations.h"

#include "game/ui.h"

#include <il2cpp/il2cpp.h>

#include <string>
#include <string_view>
#include <utility>

// The language the player chose in the game.
inline LanguageManager::Language GameLanguage()
{
  auto* manager = LanguageManager::Existing();
  return manager ? manager->SelectedLanguage() : LanguageManager::Language::English;
}

// Has Translate answer in the game's language. The frame tick calls it; a hook that shows a text before the first
// frame calls it too.
inline void FollowGameLanguage()
{ translations::Use(static_cast<size_t>(std::to_underlying(GameLanguage()))); }

// One of the game's own texts, in capitals when asked, or the translation of `english` when the game's locale lacks it.
inline std::string GameText(std::string_view identifier, std::string_view category, std::string_view english,
                            bool capitals = true)
{
  const auto context = il2cpp::GcHandle::Strong(LocaleTextContext::New(identifier, category));
  auto*      words   = context.Get<LocaleTextContext>();
  // A text the locale lacks comes back as its identifier.
  const auto found = words ? il2cpp::ToUtf8(Localizer::Localise(words)) : std::string();
  if (found.empty() || found == identifier)
    return std::string(Translate(english));
  if (!capitals)
    return found;
  auto upper = il2cpp::ToUtf8(Localizer::Localise(words, false, 1));
  // The game's capitals leave this letter small.
  constexpr std::string_view kSharpS = "ß";
  for (size_t at = 0; (at = upper.find(kSharpS, at)) != std::string::npos; at += 2)
    upper.replace(at, kSharpS.size(), "SS");
  return upper;
}
