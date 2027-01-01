// Chat: the shortcuts that open it and switch channel; [ui] disable_galaxy_chat and disable_veil_chat, which grey
// out those tabs in full-screen chat, keep the chat preview off them, and drop their messages from the preview;
// [ui] show_player_title, which can hide the title row under each sender's name; and [ui] default_chat_width and
// auto_open_chat, which size side chat and open alliance side chat once per login, unless [ui] streamer_mode and
// streamer_keep_chat_closed keep it closed.
// [ui] hide_broadcast_button hides the alliance broadcast button in side chat.
// [audio] alert_private_message and [ui] notify_private_message independently control sound and desktop alerts.
// [ui] private_message_hide_sender and private_message_hide_message control previews outside streamer mode.

#include "config.h"
#include "features/chat_startup.h"
#include "features/desktop_notifications_mac.h"
#include "features/features.h"
#include "features/notification_audio.h"
#include "features/private_message_audio.h"
#include "file.h"
#include "mod.h"
#include "shortcuts.h"

#include "game/app.h"
#include "game/chat.h"
#include "game/server.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/tracker.h>
#include <unity/ui.h>

#include <chrono>
#include <unordered_map>
#include <utility>

namespace
{
// --- Private message alerts ---

struct PrivateMessageDelivery {
  private_message_audio::Message message;
  private_message_audio::Preview preview;
  il2cpp::GcHandle               source;
};

// Frames and live resets release weak handles. A message queued after the last frame must not
// free its handle during Windows static teardown, when the game runtime may already be gone.
auto&                       private_message_inbox = *new private_message_audio::Inbox<PrivateMessageDelivery>;
private_message_audio::Gate private_message_gate;

private_message_audio::Preview PrivateMessagePreview()
{
  const auto& ui = Config::Get().ui;
  return private_message_audio::VisibleFields(ui.notify_private_message, ui.streamer_mode || File::Streamer(),
                                              ui.private_message_hide_sender, ui.private_message_hide_message);
}

void ChatService_HandleMessageReceived_Hook(auto original, ChatService* _this, ChatMessage* message)
{
  const auto ticket = private_message_inbox.Capture();
  auto       owner  = il2cpp::GcHandle::Strong(message);
  // Snapshot the receiving service's account before native dispatch can change its session.
  auto account = il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(_this->CachedLocalUserId()));
  original(_this, message);
  if (!owner || !account)
    return;
  // Native receive processing fills in the sender profile used by IsMuted.
  auto*      received   = owner.Get<ChatMessage>();
  const auto is_private = received->TryIsPrivate();
  if (!is_private || !is_private.value)
    return;
  const auto muted        = received->TryIsMuted();
  const auto sender       = received->TrySenderId();
  auto       sender_owner = il2cpp::GcHandle::Strong(sender ? reinterpret_cast<Il2CppObject*>(sender.value) : nullptr);
  const auto id           = received->TryMessageId();
  auto       id_owner     = il2cpp::GcHandle::Strong(id ? reinterpret_cast<Il2CppObject*>(id.value) : nullptr);
  if (!muted || !sender_owner || !id_owner)
    return;
  private_message_audio::Message metadata{il2cpp::ToUtf8(reinterpret_cast<Il2CppString*>(id_owner.Get())),
                                          il2cpp::ToUtf8(reinterpret_cast<Il2CppString*>(sender_owner.Get())),
                                          il2cpp::ToUtf8(reinterpret_cast<Il2CppString*>(account.Get())), muted.value};
  il2cpp::GcHandle               source;
  if ((ticket.preview.sender || ticket.preview.text) && !metadata.muted
      && metadata.sender != metadata.receiving_account)
    source = il2cpp::GcHandle::Weak(received);
  private_message_inbox.Push(ticket.epoch, {std::move(metadata), ticket.preview, std::move(source)});
}

#if _WIN32 || __APPLE__
void NotifyPrivateMessage(const PrivateMessageDelivery& delivery)
{
  auto       preview = PrivateMessagePreview();
  auto       source  = il2cpp::GcHandle::Strong(delivery.source.Get());
  auto*      model   = source.Get<ChatMessage>();
  const auto read    = [](il2cpp::CallResult<Il2CppString*> result) {
    return result && result.value ? il2cpp::ToUtf8(result.value) : std::string{};
  };
  // A collected or reused message can still trigger a generic notification.
  if (!model || read(model->TryMessageId()) != delivery.message.id
      || read(model->TrySenderId()) != delivery.message.sender)
    preview = {};
  private_message_audio::Notify(
      delivery.message, delivery.preview, preview, [&] { return read(model->TrySenderName()); },
      [&] { return read(model->TryText()); },
      [](const auto& title, const auto& body) {
        if (ModReloading())
          return;
#if _WIN32
        ShowWindowsNotification(title, body);
#else
        EmitMacDesktopNotification(title, body);
#endif
      });
}
#endif

void PrivateMessageAudioFrame()
{
#if __APPLE__
  if (Config::Get().ui.notify_private_message)
    InitializeMacDesktopNotifications();
#endif
  auto messages = private_message_inbox.Take(PrivateMessagePreview());
  if (messages.empty())
    return;
  auto* manager = UserProfileManager::Existing();
  auto  profile = il2cpp::GcHandle::Strong(manager ? manager->GetLocalUserProfile() : nullptr);
  if (!profile)
    return;
  const auto local_user = il2cpp::ToUtf8(profile.Get<UserProfile>()->UserId());
  const auto sound      = Config::Get().audio.alert_private_message;
  const bool desktop    = Config::Get().ui.notify_private_message;
  for (const auto& delivery : messages) {
    if (ModReloading())
      return;
    if (!private_message_gate.Observe(delivery.message, local_user, desktop || sound != NotificationSound::kNone))
      continue;
    if (sound != NotificationSound::kNone)
      PlayNotificationSound(sound);
#if _WIN32 || __APPLE__
    if (desktop)
      NotifyPrivateMessage(delivery);
#endif
  }
}

void ResetPrivateMessageAudio()
{
  private_message_inbox.Reset();
#if __APPLE__
  mac_banners::Invalidate();
#endif
}

bool InstallPrivateMessageAudio()
{
  private_message_inbox.Reset(PrivateMessagePreview());
  il2cpp::HookSet hooks("PrivateMessageAudio");
  IL2CPP_STAGE(hooks, ChatService::Class::Method<void(ChatMessage*)>("HandleMessageReceived"),
               ChatService_HandleMessageReceived_Hook);
  return hooks.Commit();
}

// --- Side chat on login ---
//
// Both options act once per login: the width while side chat is open, and the open once the station and chat have
// settled. Login and AppInit start the next login over.

il2cpp::GcHandle  chat_preview; // Weak: the preview the hooks last saw.
ChatStartup::Gate chat_startup;
bool              chat_width_applied = false;

void ResetChat()
{
  chat_preview.Reset();
  chat_startup       = {};
  chat_width_applied = false;
}

// Streamer mode can keep side chat closed: it would show the alliance's messages on stream.
bool AutoOpenChat(const Config::Ui& ui)
{ return ui.auto_open_chat && !(ui.streamer_mode && ui.streamer_keep_chat_closed); }

void ObserveChatPreview(ChatPreviewController* preview)
{
  if (!AutoOpenChat(Config::Get().ui) || chat_preview.Get() == preview)
    return;
  chat_preview             = il2cpp::GcHandle::Weak(preview);
  chat_startup.ready_since = -1;
}

void ChatFrame()
{
  const auto& ui           = Config::Get().ui;
  const bool  custom_width = ui.default_chat_width > 0;
  if (!AutoOpenChat(ui) && !custom_width)
    return;
  auto* sections = Hub::Sections();
  if (!sections)
    return;
  const auto section = sections->CurrentSection();
  if (section == SectionID::Login || section == SectionID::AppInit) {
    chat_startup       = {};
    chat_width_applied = false;
    // The preview may initialize while the section is still Login or AppInit. Keep its weak handle: clearing it
    // here can lose the only AboutToShow it gets. A destroyed preview reads as null.
    return;
  }
  if ((!AutoOpenChat(ui) || chat_startup.completed) && (!custom_width || chat_width_applied))
    return;
  auto* chat = ChatManager::Existing();
  if (!chat)
    return;
  const bool side_open = chat->IsSideChatOpen();
  // Once per login; after that, resizing is left to the player.
  if (side_open && custom_width && !chat_width_applied) {
    auto* screens = ScreenManager::Existing();
    if (auto* frames = screens ? screens->frameManager() : nullptr) {
      frames->ResizeSideFrame(ui.default_chat_width);
      chat_width_applied = true;
    }
  }
  if (!AutoOpenChat(ui) || chat_startup.completed)
    return;
  auto*      preview = chat_preview.Get<ChatPreviewController>();
  const bool station = section == SectionID::Starbase_Interior || section == SectionID::Starbase_Exterior;
  // The preview sets section completion after its visibility refresh.
  const bool   ready = station && preview && preview->isSectionChangedCompleted() && chat->isContextInitialised()
                       && chat->IsSideChatAllowed();
  const double now   = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  if (chat_startup.Tick(ready, side_open || Hub::IsInChat(), now)) {
    spdlog::info("[Chat] readiness settled; opening alliance side chat");
    chat->OpenChannel(ChatChannelCategory::Alliance, ChatViewMode::Side);
  }
}

// --- Disabled channels ---

// Tab positions in both the full-screen chat and the preview. Cadet chat, first, and veil chat, after galaxy,
// only exist for some players and shift the tabs after them; a missing veil tab is -1.
struct ChatTabs {
  int32_t galaxy   = 0;
  int32_t veil     = -1;
  int32_t alliance = 1;

  static ChatTabs Current()
  {
    auto* chat = ChatManager::Instance();
    if (!chat)
      return {};
    const int32_t galaxy = chat->CanSeeNewbieChat() ? 1 : 0;
    const bool    veil   = chat->CanSeeRegionalChat();
    return {.galaxy = galaxy, .veil = veil ? galaxy + 1 : -1, .alliance = galaxy + (veil ? 2 : 1)};
  }

  // Whether `index` is a tab the settings disable.
  bool Disabled(int32_t index) const
  {
    const auto& ui = Config::Get().ui;
    return (ui.disable_galaxy_chat && index == galaxy) || (ui.disable_veil_chat && veil != -1 && index == veil);
  }
};

void FullScreenChatViewController_AboutToShow_Hook(auto original, FullScreenChatViewController* _this)
{
  original(_this);
  const auto& ui = Config::Get().ui;
  if (!ui.disable_galaxy_chat && !ui.disable_veil_chat)
    return;

  auto*      tab_bar_view = _this->categoriesTabBarViewController();
  auto*      tab_bar      = tab_bar_view ? tab_bar_view->tabBar() : nullptr;
  auto*      buttons      = tab_bar ? tab_bar->data() : nullptr;
  const auto tabs         = ChatTabs::Current();
  for (const auto index : {tabs.galaxy, tabs.veil})
    if (auto* button = tabs.Disabled(index) ? il2cpp::At(buttons, index) : nullptr)
      static_cast<GenericButtonContext*>(button)->SetInteractable(false);
}

// Selecting a disabled tab (with the keyboard, say) does nothing.
void FullScreenChatViewController_OnDidChangeSelectedTab_Hook(auto original, FullScreenChatViewController* _this,
                                                              int32_t index, void* tab)
{
  if (!ChatTabs::Current().Disabled(index))
    original(_this, index, tab);
}

// Lines the preview's scroller up with the alliance panel.
void FocusAlliance(ChatPreviewController* preview, int32_t alliance)
{
  if (auto* scroller = preview->swipeScroller(); scroller && scroller->currentContentIndex() != alliance)
    scroller->FocusOnInstantly(alliance);
}

void ChatPreviewController_AboutToShow_Hook(auto original, ChatPreviewController* _this)
{
  original(_this);
  ObserveChatPreview(_this);
  // The preview reopens on the last panel; move off it only if that channel is disabled.
  auto*      scroller = _this->swipeScroller();
  const auto tabs     = ChatTabs::Current();
  if (scroller && tabs.Disabled(scroller->currentContentIndex())) {
    _this->SetFocusedPanel(ChatChannelCategory::Alliance);
    FocusAlliance(_this, tabs.alliance);
  }
}

void ChatPreviewController_OnPanelFocused_Hook(auto original, ChatPreviewController* _this, int32_t index)
{
  ObserveChatPreview(_this);
  const auto tabs = ChatTabs::Current();
  if (!tabs.Disabled(index))
    return original(_this, index);
  // Swiped onto a disabled channel: focus alliance before the game handles the change, then line the scroller up.
  _this->SetFocusedPanel(ChatChannelCategory::Alliance);
  original(_this, tabs.alliance);
  FocusAlliance(_this, tabs.alliance);
}

void ChatPreviewController_OnGlobalMessageReceived_Hook(auto original, ChatPreviewController* _this, void* message)
{
  if (!Config::Get().ui.disable_galaxy_chat)
    original(_this, message);
}

void ChatPreviewController_OnRegionalMessageReceived_Hook(auto original, ChatPreviewController* _this, void* message)
{
  if (!Config::Get().ui.disable_veil_chat)
    original(_this, message);
}

// --- Broadcast button ---

// The game hides the button itself when broadcasting is unavailable, as for members who may not broadcast. Side chat
// and full-screen chat share this view, so the view mode tells them apart.
bool ChatMessageListLocalViewController_get_IsBroadcastAvailable_Hook(auto                                original,
                                                                      ChatMessageListLocalViewController* _this)
{
  if (Config::Get().ui.hide_broadcast_button)
    if (auto* chat = ChatManager::Existing(); chat && chat->ViewMode() == ChatViewMode::Side)
      return false;
  return original(_this);
}

// --- Player titles ---
//
// Only chat rows lose their title: the same profile widget appears on other screens.

struct ChatTitleLayout {
  il2cpp::GcHandle element;
  bool             original_ignore = false;
};
std::unordered_map<unity::LayoutElement*, ChatTitleLayout> chat_title_layouts;

void RestoreChatTitleLayout(UserProfileWidget* profile)
{
  auto*      title     = profile ? profile->playerTitleWidget() : nullptr;
  auto*      container = title ? title->container() : nullptr;
  auto*      element   = container ? container->GetComponent<unity::LayoutElement>() : nullptr;
  const auto saved     = chat_title_layouts.find(element);
  if (saved == chat_title_layouts.end())
    return;
  if (saved->second.element.Get() == element)
    element->SetIgnoreLayout(saved->second.original_ignore);
  chat_title_layouts.erase(saved);
}

void HideChatTitle(UserProfileWidget* profile)
{
  auto* title     = profile ? profile->playerTitleWidget() : nullptr;
  auto* transform = title ? profile->transform() : nullptr;
  auto* row       = transform ? transform->FindInParents<ChatMessageWidget>() : nullptr;
  if (!row) {
    RestoreChatTitleLayout(profile);
    return;
  }
  if (auto* object = title->gameObject())
    object->SetActive(false);
  // The serialized container reserves height even when its title child is hidden. A nested native bind may
  // reactivate it, so also exclude its LayoutElement until titles are enabled again.
  if (auto* container = title->container()) {
    if (auto* element = container->GetComponent<unity::LayoutElement>()) {
      std::erase_if(chat_title_layouts, [](const auto& item) { return !item.second.element.Get(); });
      if (!chat_title_layouts.contains(element))
        chat_title_layouts.emplace(element, ChatTitleLayout{il2cpp::GcHandle::Weak(element), element->ignoreLayout()});
      element->SetIgnoreLayout(true);
    }
    container->SetActive(false);
  }
  // The virtualized list measures the complete message row, not just the inner profile. Update its cached size
  // immediately and schedule the normal layout pass as well.
  auto* object = row->gameObject();
  if (auto* rect = object ? object->GetComponent<unity::RectTransform>() : nullptr) {
    unity::LayoutRebuilder::ForceRebuildLayoutImmediate(rect);
    unity::LayoutRebuilder::MarkLayoutForRebuild(rect);
  }
}

// The game shows the title again on every update, so it is hidden after each one.
void UserProfileWidget_UpdatePlayerTitle_Hook(auto original, UserProfileWidget* _this)
{
  if (Config::Get().ui.show_player_title)
    RestoreChatTitleLayout(_this);
  original(_this);
  if (!Config::Get().ui.show_player_title)
    HideChatTitle(_this);
}

// SetWidgetData and OnDidBindContext both bind a title from the title widget's side; one hook serves both.
void PlayerTitleWidget_Bind_Hook(auto original, PlayerTitleWidget* _this)
{
  if (Config::Get().ui.show_player_title)
    if (auto* transform = _this->transform())
      RestoreChatTitleLayout(transform->FindInParents<UserProfileWidget>());
  original(_this);
  if (Config::Get().ui.show_player_title)
    return;
  if (auto* transform = _this->transform())
    HideChatTitle(transform->FindInParents<UserProfileWidget>());
}

bool InstallChat()
{
  il2cpp::HookSet hooks("Chat");
  IL2CPP_STAGE(hooks, FullScreenChatViewController::Class::Method("AboutToShow"),
               FullScreenChatViewController_AboutToShow_Hook);
  IL2CPP_STAGE(hooks, FullScreenChatViewController::Class::Method("OnDidChangeSelectedTab"),
               FullScreenChatViewController_OnDidChangeSelectedTab_Hook);
  IL2CPP_STAGE(hooks, ChatPreviewController::Class::Method("AboutToShow"), ChatPreviewController_AboutToShow_Hook);
  IL2CPP_STAGE(hooks, ChatPreviewController::Class::Method("OnPanelFocused"),
               ChatPreviewController_OnPanelFocused_Hook);
  IL2CPP_STAGE(hooks, ChatPreviewController::Class::Method("OnGlobalMessageReceived"),
               ChatPreviewController_OnGlobalMessageReceived_Hook);
  IL2CPP_STAGE(hooks, ChatPreviewController::Class::Method("OnRegionalMessageReceived"),
               ChatPreviewController_OnRegionalMessageReceived_Hook);
  IL2CPP_STAGE(hooks, ChatMessageListLocalViewController::Class::Method("get_IsBroadcastAvailable"),
               ChatMessageListLocalViewController_get_IsBroadcastAvailable_Hook);
  return hooks.Commit();
}

// The feature is the update hook. The bind paths only catch titles bound without an update, so each goes in as
// a set of its own, and the feature does not depend on them.
bool InstallChatTitles()
{
  const auto      update = UserProfileWidget::Class::Method("UpdatePlayerTitle", 0);
  il2cpp::HookSet hooks("ChatTitles");
  IL2CPP_STAGE(hooks, update, UserProfileWidget_UpdatePlayerTitle_Hook);
  const bool installed = hooks.Commit();
  const auto set_data  = PlayerTitleWidget::Class::Method("SetWidgetData", 0);
  const auto bind      = PlayerTitleWidget::Class::Method("OnDidBindContext", 0);
  if (!set_data || !bind)
    return installed;
  // Both, or one of them and the update, often branch to one shared body, which SPUD patches in their place. One
  // detour on it covers them all; a second would chain on it and run the hook twice, once with a receiver of the
  // wrong class.
  void* const update_body = il2cpp::DetourTarget(update);
  void* const set_body    = il2cpp::DetourTarget(set_data);
  void* const bind_body   = il2cpp::DetourTarget(bind);
  if (set_body != update_body) {
    il2cpp::HookSet set_hooks("ChatTitles");
    IL2CPP_STAGE(set_hooks, set_data, PlayerTitleWidget_Bind_Hook);
    set_hooks.Commit();
  }
  if (bind_body != update_body && bind_body != set_body) {
    il2cpp::HookSet bind_hooks("ChatTitles");
    IL2CPP_STAGE(bind_hooks, bind, PlayerTitleWidget_Bind_Hook);
    bind_hooks.Commit();
  }
  return installed;
}
} // namespace

void OpenChatShortcut()
{
  const bool side = Shortcut::IsDown(Action::kShowChatSide1) || Shortcut::IsDown(Action::kShowChatSide2);
  if (!side && !Shortcut::IsDown(Action::kShowChat))
    return;
  auto* chat = ChatManager::Instance();
  if (!chat)
    return;

  // With side chat already open, the shortcut focuses its input instead.
  if (chat->IsSideChatOpen()) {
    auto* view = unity::Newest<FullScreenChatViewController>();
    auto* list = view ? view->messageList() : nullptr;
    if (auto* input = list ? list->inputField() : nullptr)
      input->ActivateInputField();
  } else {
    chat->OpenChannel(ChatChannelCategory::Alliance, side ? ChatViewMode::Side : ChatViewMode::Fullscreen);
  }
}

bool ChatChannelShortcuts()
{
  auto* chat = ChatManager::Instance();
  if (!chat)
    return false;
  for (const auto [shortcut, channel] : {std::pair{Action::kSelectChatGlobal, ChatChannelCategory::Global},
                                         std::pair{Action::kSelectChatAlliance, ChatChannelCategory::Alliance},
                                         std::pair{Action::kSelectChatPrivate, ChatChannelCategory::Private}}) {
    if (Shortcut::IsDown(shortcut)) {
      chat->OpenChannel(channel);
      return true;
    }
  }
  return false;
}

const Feature kChat{"Chat", &Config::Patches::chatpatches, InstallChat, ChatFrame, ResetChat};
const Feature kChatTitles{"ChatTitles", &Config::Patches::chattitledisplayhooks, InstallChatTitles};
const Feature kPrivateMessageAudio{"PrivateMessageAudio", &Config::Patches::chatpatches, InstallPrivateMessageAudio,
                                   PrivateMessageAudioFrame, ResetPrivateMessageAudio};
