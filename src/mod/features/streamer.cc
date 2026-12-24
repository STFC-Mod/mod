// [ui] streamer_mode hides what would tell viewers where the player is or who they are, as far as its options are on:
// streamer_hide_system shows the system name and level in the HUD as "Hidden", streamer_hide_player_id keeps the first
// and last characters of the player id, and streamer_hide_bookmarks keeps the first letter of the names of bookmarks
// shared in chat. The game's Copy button still copies the whole id. Existing chat bookmarks refresh when the settings
// change. The fourth option, streamer_keep_chat_closed, is in chat.cc.

#include "config.h"
#include "features/features.h"
#include "features/streamer_text.h"
#include "translations.h"

#include "game/chat.h"
#include "game/hud.h"
#include "game/navigation.h"
#include "game/server.h"
#include "game/settings.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/tracker.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
// Whether streamer mode is on, and with it one of its options.
bool StreamerHides(bool Config::Ui::* option)
{
  const auto& ui = Config::Get().ui;
  return ui.streamer_mode && ui.*option;
}

struct TrackedBookmarkMessage {
  il2cpp::GcHandle message;
  std::string     original_text;
};
std::vector<TrackedBookmarkMessage>& bookmark_messages = *new std::vector<TrackedBookmarkMessage>;

bool ApplyBookmarkPrivacy(BookmarkMessage* message, std::string_view original_text, bool enabled)
{
  auto text = std::string(original_text);
  if (enabled) {
    const auto name = il2cpp::ToUtf8(message->Name());
    text            = ReplaceAll(original_text, name, FirstLetter(name));
  }
  if (text == il2cpp::ToUtf8(message->BeautifiedText()))
    return false;
  message->SetBeautifiedText(il2cpp::NewString(text));
  return text != original_text;
}

void RememberBookmarkMessage(BookmarkMessage* message, std::string original_text)
{
  const auto found = std::ranges::find_if(bookmark_messages, [message](const auto& entry) {
    return entry.message.Get() == reinterpret_cast<Il2CppObject*>(message);
  });
  if (found != bookmark_messages.end()) {
    found->original_text = std::move(original_text);
    return;
  }
  if (bookmark_messages.size() % 64 == 63)
    std::erase_if(bookmark_messages, [](const auto& entry) { return !entry.message.Get(); });
  bookmark_messages.push_back(
      {il2cpp::GcHandle::Weak(reinterpret_cast<Il2CppObject*>(message)), std::move(original_text)});
}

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
  if (!unity::Alive(label) || !StreamerHides(&Config::Ui::streamer_hide_player_id))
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
  if (!StreamerHides(&Config::Ui::streamer_hide_system))
    return;
  static bool logged = false;
  for (auto* name : il2cpp::Items(names))
    if (auto* label = name ? name->As<TextLocalizer>() : nullptr) {
      ShowStreamerText(label, std::string(Translate(kHiddenSystem)));
      if (!std::exchange(logged, true))
        spdlog::info("[StreamerMode] hiding the system name");
    }
}

// --- Chat bookmarks ---

void BookmarkUtils_BeautifyBookmarkMessage_Hook(auto original, BookmarkMessage* message, Il2CppString* raw)
{
  original(message, raw);
  if (!message)
    return;
  const auto full_text = il2cpp::ToUtf8(message->BeautifiedText());
  RememberBookmarkMessage(message, full_text);
  if (ApplyBookmarkPrivacy(message, full_text, StreamerHides(&Config::Ui::streamer_hide_bookmarks))) {
    static bool logged = false;
    if (!std::exchange(logged, true))
      spdlog::info("[StreamerMode] shortening the names of bookmarks in chat");
  }
}

void StreamerModeFrame()
{
  static std::optional<bool> previously_hidden;
  const bool                 hide = StreamerHides(&Config::Ui::streamer_hide_bookmarks);
  if (!previously_hidden) {
    previously_hidden = hide;
    return;
  }
  if (*previously_hidden == hide)
    return;
  previously_hidden = hide;

  std::erase_if(bookmark_messages, [](const auto& entry) { return !entry.message.Get(); });
  for (const auto& entry : bookmark_messages)
    if (auto* message = entry.message.Get<BookmarkMessage>())
      ApplyBookmarkPrivacy(message, entry.original_text, hide);

  for (auto* widget : unity::Instances<ChatMessageWidget>())
    if (unity::Alive(widget))
      widget->SetWidgetData();
}

bool InstallStreamerMode()
{
  unity::Track<ChatMessageWidget>("OnDidBindContext", "OnAboutToReleaseContext");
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

const Feature kStreamerMode{"StreamerMode", &Config::Patches::streamermodehooks, InstallStreamerMode,
                            StreamerModeFrame};
