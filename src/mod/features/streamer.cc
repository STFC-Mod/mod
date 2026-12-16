// [ui] streamer_mode hides what would tell viewers where the player is or who they are: the system name and level in
// the HUD, shown as "Hidden", the player id, which keeps its first and last characters, and the names of bookmarks
// shared in chat, which keep their first letter. The game's Copy button still copies the whole id. Labels change the
// next time the game draws them; chat bookmarks when their message is built.

#include "config.h"
#include "features/features.h"
#include "features/streamer_text.h"

#include "game/hud.h"
#include "game/navigation.h"
#include "game/server.h"
#include "game/settings.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>

#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace
{
bool StreamerModeOn()
{ return Config::Get().ui.streamer_mode; }

// --- Labels ---

// The labels showing text of streamer mode's. Only compared, never called through: a label is read from its widget.
std::unordered_set<TextLocalizer*>& streamer_labels = *new std::unordered_set<TextLocalizer*>;

// Gives the label back to the game when streamer mode put text on it. Before the game draws it again.
void ReleaseStreamerLabel(TextLocalizer* label)
{
  if (label && streamer_labels.erase(label) != 0 && unity::Alive(label))
    label->ClearTextOverride();
}

void ShowStreamerText(TextLocalizer* label, const std::string& text)
{
  label->OverrideLocalizedText(il2cpp::NewString(text));
  streamer_labels.insert(label);
}

// --- Player id ---

std::string LocalPlayerId()
{
  auto* manager = UserProfileManager::Existing();
  auto* profile = manager ? manager->GetLocalUserProfile() : nullptr;
  return profile ? il2cpp::ToUtf8(profile->UserId()) : std::string();
}

// Masks the local player's id wherever the label shows it.
void MaskPlayerId(TextLocalizer* label)
{
  if (!unity::Alive(label) || !StreamerModeOn())
    return;
  const auto id = LocalPlayerId();
  if (id.empty())
    return;
  const auto text = il2cpp::ToUtf8(label->CurrentText());
  if (text.find(id) == std::string::npos)
    return;
  ShowStreamerText(label, ReplaceAll(text, id, MaskId(id)));
  static bool logged = false;
  if (!std::exchange(logged, true))
    spdlog::info("[StreamerMode] masking the player id");
}

void PlayerIdViewController_SetPlayerIdToText_Hook(auto original, PlayerIdViewController* _this, bool enabled)
{
  auto* label = _this->textLocalizer();
  ReleaseStreamerLabel(label);
  original(_this, enabled);
  MaskPlayerId(label);
}

// --- System name ---

// Stands in for the system's name and level in the HUD.
constexpr std::string_view kHiddenSystem = "Hidden";

// Every write of the HUD's system name labels goes through here.
void FactionInformation_SetSystemNameContext_Hook(auto original, FactionInformation* _this, LocaleTextContext* context,
                                                  il2cpp::Object* parameters)
{
  auto* names = _this->systemName();
  for (auto* name : il2cpp::Items(names))
    ReleaseStreamerLabel(name ? name->As<TextLocalizer>() : nullptr);
  original(_this, context, parameters);
  if (!StreamerModeOn())
    return;
  static bool logged = false;
  for (auto* name : il2cpp::Items(names))
    if (auto* label = name ? name->As<TextLocalizer>() : nullptr) {
      ShowStreamerText(label, std::string(kHiddenSystem));
      if (!std::exchange(logged, true))
        spdlog::info("[StreamerMode] hiding the system name");
    }
}

// --- Chat bookmarks ---

void BookmarkUtils_BeautifyBookmarkMessage_Hook(auto original, BookmarkMessage* message, Il2CppString* raw)
{
  original(message, raw);
  if (!message || !StreamerModeOn())
    return;
  const auto name   = il2cpp::ToUtf8(message->Name());
  const auto text   = il2cpp::ToUtf8(message->BeautifiedText());
  const auto hidden = ReplaceAll(text, name, FirstLetter(name));
  if (hidden == text)
    return;
  message->SetBeautifiedText(il2cpp::NewString(hidden));
  static bool logged = false;
  if (!std::exchange(logged, true))
    spdlog::info("[StreamerMode] shortening the names of bookmarks in chat");
}

bool InstallStreamerMode()
{
  il2cpp::HookSet hooks("StreamerMode");
  IL2CPP_STAGE(hooks, PlayerIdViewController::Class::Method<void(bool)>("SetPlayerIdToText"),
               PlayerIdViewController_SetPlayerIdToText_Hook);
  IL2CPP_STAGE(hooks, FactionInformation::Class::Method("SetSystemNameContext", 2),
               FactionInformation_SetSystemNameContext_Hook);
  IL2CPP_STAGE(hooks, BookmarkUtils::Class::Method("BeautifyBookmarkMessage", 2),
               BookmarkUtils_BeautifyBookmarkMessage_Hook);
  return hooks.Commit();
}
} // namespace

// The General page's player id row, drawn by settings.cc's hook on ButtonAndTextOptionWidget.SetWidgetData.
void StreamerReleaseSettingsValue(ButtonAndTextOptionWidget* widget)
{ ReleaseStreamerLabel(widget->valueLabel()); }
void StreamerMaskSettingsValue(ButtonAndTextOptionWidget* widget)
{ MaskPlayerId(widget->valueLabel()); }

const Feature kStreamerMode{"StreamerMode", &Config::Patches::streamermodehooks, InstallStreamerMode};
